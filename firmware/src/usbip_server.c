#include "usbip_server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "deck_config.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_tls.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mission_state.h"
#include "wifi_portal.h"

static const char *TAG = "usbip";

// Standard Linux USB/IP v1.1.1 protocol constants
#define USBIP_VERSION          0x0111
#define OP_REQ_DEVLIST         0x8005
#define OP_REP_DEVLIST         0x0005
#define OP_REQ_IMPORT          0x8003
#define OP_REP_IMPORT          0x0003
#define USBIP_CMD_SUBMIT       0x0001
#define USBIP_CMD_UNLINK       0x0002
#define USBIP_RET_SUBMIT       0x0003
#define USBIP_RET_UNLINK       0x0004
#define USBIP_DIR_OUT          0
#define USBIP_DIR_IN           1

#define USBIP_MAX_XFER_LEN     16384
#define USBIP_MAX_INTFS        8

typedef struct {
    bool (*recv_exact)(void *ctx, void *buf, size_t len);
    bool (*send_exact)(void *ctx, const void *buf, size_t len);
    void *ctx;
} usbip_io_t;

typedef struct {
    uint8_t num;
    uint8_t cls;
    uint8_t sub;
    uint8_t proto;
    bool claimed;
} usbip_intf_t;

static SemaphoreHandle_t s_lock = NULL;
static SemaphoreHandle_t s_xfer_done = NULL;

static usb_host_client_handle_t s_client = NULL;
static usb_device_handle_t s_dev = NULL;
static uint8_t s_addr = 0;
static usb_device_desc_t s_dd = {0};
static uint8_t s_cfg_val = 1;
static uint8_t s_num_intfs = 0;
static usbip_intf_t s_intfs[USBIP_MAX_INTFS];
static usb_transfer_t *s_xfer = NULL;
static volatile bool s_attached = false;
static volatile bool s_remote_online = false;
static uint32_t s_urbs = 0;

static void xfer_cb(usb_transfer_t *x)
{
    (void)x;
    if (s_xfer_done) xSemaphoreGive(s_xfer_done);
}

static bool tcp_recv_exact(void *ctx, void *buf, size_t len)
{
    int sock = *(int *)ctx;
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < len) {
        int r = recv(sock, p + got, len - got, 0);
        if (r <= 0) return false;
        got += (size_t)r;
    }
    return true;
}

static bool tcp_send_exact(void *ctx, const void *buf, size_t len)
{
    int sock = *(int *)ctx;
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    while (sent < len) {
        int r = send(sock, p + sent, len - sent, 0);
        if (r <= 0) return false;
        sent += (size_t)r;
    }
    return true;
}

static void pack_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}

static void pack_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)((v >> 16) & 0xFF);
    p[2] = (uint8_t)((v >> 8) & 0xFF);
    p[3] = (uint8_t)(v & 0xFF);
}

static uint32_t read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

// Serialize 312-byte USB/IP device descriptor block (path[256] + busid[32] + 24B metadata)
static void build_usbip_dev_info(uint8_t *out312)
{
    memset(out312, 0, 312);
    snprintf((char *)out312, 256, "/sys/devices/platform/esp32s3-usb/1-%u", (unsigned)s_addr);
    snprintf((char *)(out312 + 256), 32, "1-%u", (unsigned)s_addr);
    uint8_t *m = out312 + 288;
    pack_be32(m + 0, 1);                  // busnum = 1
    pack_be32(m + 4, s_addr);             // devnum
    pack_be32(m + 8, 2);                  // speed = USB_SPEED_FULL (2)
    pack_be16(m + 12, s_dd.idVendor);
    pack_be16(m + 14, s_dd.idProduct);
    pack_be16(m + 16, s_dd.bcdDevice);
    m[18] = s_dd.bDeviceClass;
    m[19] = s_dd.bDeviceSubClass;
    m[20] = s_dd.bDeviceProtocol;
    m[21] = s_cfg_val;
    m[22] = s_dd.bNumConfigurations;
    m[23] = s_num_intfs;
}

static bool handle_op_devlist(usbip_io_t *io)
{
    uint8_t hdr[12] = {0};
    pack_be16(hdr + 0, USBIP_VERSION);
    pack_be16(hdr + 2, OP_REP_DEVLIST);
    pack_be32(hdr + 4, 0);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool has_dev = (s_dev != NULL);
    pack_be32(hdr + 8, has_dev ? 1 : 0);
    if (!has_dev) {
        xSemaphoreGive(s_lock);
        return io->send_exact(io->ctx, hdr, sizeof(hdr));
    }

    uint8_t dev_blk[312];
    build_usbip_dev_info(dev_blk);
    uint8_t if_blk[USBIP_MAX_INTFS * 4];
    int nif = s_num_intfs;
    for (int i = 0; i < nif; i++) {
        if_blk[i * 4 + 0] = s_intfs[i].cls;
        if_blk[i * 4 + 1] = s_intfs[i].sub;
        if_blk[i * 4 + 2] = s_intfs[i].proto;
        if_blk[i * 4 + 3] = 0;
    }
    xSemaphoreGive(s_lock);

    return io->send_exact(io->ctx, hdr, sizeof(hdr)) &&
           io->send_exact(io->ctx, dev_blk, sizeof(dev_blk)) &&
           (nif == 0 || io->send_exact(io->ctx, if_blk, (size_t)nif * 4));
}

static bool handle_op_import(usbip_io_t *io)
{
    char busid[32] = {0};
    if (!io->recv_exact(io->ctx, busid, sizeof(busid))) return false;

    uint8_t hdr[8] = {0};
    pack_be16(hdr + 0, USBIP_VERSION);
    pack_be16(hdr + 2, OP_REP_IMPORT);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    char expected[32];
    snprintf(expected, sizeof(expected), "1-%u", (unsigned)s_addr);
    if (!s_dev || strcmp(busid, expected) != 0) {
        pack_be32(hdr + 4, 1);
        xSemaphoreGive(s_lock);
        io->send_exact(io->ctx, hdr, sizeof(hdr));
        return false;
    }

    pack_be32(hdr + 4, 0);
    uint8_t dev_blk[312];
    build_usbip_dev_info(dev_blk);
    s_attached = true;
    xSemaphoreGive(s_lock);

    if (!io->send_exact(io->ctx, hdr, sizeof(hdr)) || !io->send_exact(io->ctx, dev_blk, sizeof(dev_blk))) {
        s_attached = false;
        return false;
    }
    ESP_LOGI(TAG, "USB/IP client attached to busid %s (VID=0x%04X PID=0x%04X)",
             busid, s_dd.idVendor, s_dd.idProduct);
    mission_state_push_log("[USB/IP] Remote client attached!");
    return true;
}

static void run_urb_loop(usbip_io_t *io)
{
    uint8_t *io_buf = heap_caps_malloc(USBIP_MAX_XFER_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!io_buf) return;

    uint8_t req[48];
    uint8_t rep[48];

    while (s_dev && io->recv_exact(io->ctx, req, sizeof(req))) {
        uint32_t cmd = read_be32(req + 0);
        uint32_t seq = read_be32(req + 4);
        uint32_t dir = read_be32(req + 12);
        uint32_t ep  = read_be32(req + 16);

        if (cmd == USBIP_CMD_UNLINK) {
            memset(rep, 0, sizeof(rep));
            pack_be32(rep + 0, USBIP_RET_UNLINK);
            pack_be32(rep + 4, seq);
            pack_be32(rep + 20, 0);
            if (!io->send_exact(io->ctx, rep, sizeof(rep))) break;
            continue;
        }
        if (cmd != USBIP_CMD_SUBMIT) break;

        uint32_t buf_len = read_be32(req + 24);
        const uint8_t *setup8 = req + 40;

        if (buf_len > USBIP_MAX_XFER_LEN) {
            if (dir == USBIP_DIR_OUT) {
                uint32_t rem = buf_len;
                while (rem > 0) {
                    size_t chunk = rem > USBIP_MAX_XFER_LEN ? USBIP_MAX_XFER_LEN : rem;
                    if (!io->recv_exact(io->ctx, io_buf, chunk)) goto done;
                    rem -= (uint32_t)chunk;
                }
            }
            memset(rep, 0, sizeof(rep));
            pack_be32(rep + 0, USBIP_RET_SUBMIT);
            pack_be32(rep + 4, seq);
            pack_be32(rep + 20, (uint32_t)-75);
            if (!io->send_exact(io->ctx, rep, sizeof(rep))) break;
            continue;
        }

        if (dir == USBIP_DIR_OUT && buf_len > 0) {
            if (!io->recv_exact(io->ctx, io_buf, buf_len)) break;
        }

        int32_t usbip_status = -19;
        uint32_t actual_len = 0;

        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_dev && s_xfer && s_client) {
            if (ep == 0) {
                memcpy(s_xfer->data_buffer, setup8, 8);
                if (dir == USBIP_DIR_OUT && buf_len > 0) {
                    memcpy(s_xfer->data_buffer + 8, io_buf, buf_len);
                }
                s_xfer->device_handle = s_dev;
                s_xfer->bEndpointAddress = 0x00;
                s_xfer->num_bytes = 8 + buf_len;
                s_xfer->callback = xfer_cb;
                s_xfer->timeout_ms = 2000;

                xSemaphoreTake(s_xfer_done, 0);
                esp_err_t err = usb_host_transfer_submit_control(s_client, s_xfer);
                if (err == ESP_OK && xSemaphoreTake(s_xfer_done, pdMS_TO_TICKS(2200)) == pdTRUE) {
                    if (s_xfer->status == USB_TRANSFER_STATUS_COMPLETED) {
                        usbip_status = 0;
                        actual_len = s_xfer->actual_num_bytes >= 8 ? (uint32_t)(s_xfer->actual_num_bytes - 8) : 0;
                        if (dir == USBIP_DIR_IN && actual_len > 0) {
                            if (actual_len > buf_len) actual_len = buf_len;
                            memcpy(io_buf, s_xfer->data_buffer + 8, actual_len);
                        }
                    } else if (s_xfer->status == USB_TRANSFER_STATUS_STALL) {
                        usbip_status = -32;
                    } else {
                        usbip_status = -71;
                    }
                } else {
                    usbip_status = -110;
                }
            } else {
                uint8_t ep_addr = (uint8_t)(ep | (dir == USBIP_DIR_IN ? 0x80 : 0x00));
                if (dir == USBIP_DIR_OUT && buf_len > 0) {
                    memcpy(s_xfer->data_buffer, io_buf, buf_len);
                }
                s_xfer->device_handle = s_dev;
                s_xfer->bEndpointAddress = ep_addr;
                s_xfer->num_bytes = buf_len;
                s_xfer->callback = xfer_cb;
                s_xfer->timeout_ms = 1500;

                xSemaphoreTake(s_xfer_done, 0);
                esp_err_t err = usb_host_transfer_submit(s_xfer);
                if (err == ESP_OK && xSemaphoreTake(s_xfer_done, pdMS_TO_TICKS(1700)) == pdTRUE) {
                    if (s_xfer->status == USB_TRANSFER_STATUS_COMPLETED) {
                        usbip_status = 0;
                        actual_len = (uint32_t)s_xfer->actual_num_bytes;
                        if (dir == USBIP_DIR_IN && actual_len > 0) {
                            if (actual_len > buf_len) actual_len = buf_len;
                            memcpy(io_buf, s_xfer->data_buffer, actual_len);
                        }
                    } else if (s_xfer->status == USB_TRANSFER_STATUS_STALL) {
                        usbip_status = -32;
                    } else if (s_xfer->status == USB_TRANSFER_STATUS_TIMED_OUT) {
                        usbip_status = -110;
                    } else {
                        usbip_status = -71;
                    }
                } else {
                    usbip_status = -110;
                }
            }
            s_urbs++;
        }
        xSemaphoreGive(s_lock);

        memset(rep, 0, sizeof(rep));
        pack_be32(rep + 0, USBIP_RET_SUBMIT);
        pack_be32(rep + 4, seq);
        pack_be32(rep + 20, (uint32_t)usbip_status);
        pack_be32(rep + 24, actual_len);

        if (!io->send_exact(io->ctx, rep, sizeof(rep))) break;
        if (dir == USBIP_DIR_IN && actual_len > 0) {
            if (!io->send_exact(io->ctx, io_buf, actual_len)) break;
        }
    }

done:
    free(io_buf);
    s_attached = false;
    ESP_LOGI(TAG, "USB/IP session ended");
}

static void handle_usbip_session(usbip_io_t *io)
{
    uint8_t op_hdr[8];
    if (io->recv_exact(io->ctx, op_hdr, sizeof(op_hdr))) {
        uint16_t code = (uint16_t)(((uint16_t)op_hdr[2] << 8) | op_hdr[3]);
        if (code == OP_REQ_DEVLIST) {
            handle_op_devlist(io);
        } else if (code == OP_REQ_IMPORT) {
            if (handle_op_import(io)) {
                run_urb_loop(io);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Local LAN TCP :3240 Server
static void usbip_tcp_task(void *arg)
{
    (void)arg;
    int srv = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (srv < 0) {
        vTaskDelete(NULL);
        return;
    }
    int opt = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(USBIP_TCP_PORT);

    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(srv, 2) != 0) {
        close(srv);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "USB/IP v1.1.1 Local Server listening on TCP :%d", USBIP_TCP_PORT);

    for (;;) {
        struct sockaddr_in caddr;
        socklen_t clen = sizeof(caddr);
        int cli = accept(srv, (struct sockaddr *)&caddr, &clen);
        if (cli < 0) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        int nodelay = 1;
        setsockopt(cli, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));

        usbip_io_t io = { .recv_exact = tcp_recv_exact, .send_exact = tcp_send_exact, .ctx = &cli };
        handle_usbip_session(&io);
        close(cli);
    }
}

// ---------------------------------------------------------------------------
// Remote Reverse USB/IP over TLS WebSocket (wss://<relay_url>/ws/usbip)
// Allows Zorin to run `usbip attach -r 127.0.0.1 -b 1-X` from ANYWHERE via Cloudflare Tunnel!
#define WS_RX_CAP 8192

typedef struct {
    esp_tls_t *tls;
    uint8_t *rx_buf;
    size_t rx_head;
    size_t rx_tail;
    bool session_open;
    bool conn_dead;
} ws_tunnel_ctx_t;

static bool tls_write_all(esp_tls_t *tls, const uint8_t *data, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        ssize_t r = esp_tls_conn_write(tls, data + sent, len - sent);
        if (r > 0) {
            sent += (size_t)r;
        } else if (r == ESP_TLS_ERR_SSL_WANT_WRITE || r == ESP_TLS_ERR_SSL_WANT_READ) {
            vTaskDelay(pdMS_TO_TICKS(5));
        } else {
            return false;
        }
    }
    return true;
}

static bool tls_read_all(esp_tls_t *tls, uint8_t *buf, size_t len)
{
    size_t got = 0;
    while (got < len) {
        ssize_t r = esp_tls_conn_read(tls, buf + got, len - got);
        if (r > 0) {
            got += (size_t)r;
        } else if (r == ESP_TLS_ERR_SSL_WANT_READ || r == ESP_TLS_ERR_SSL_WANT_WRITE) {
            vTaskDelay(pdMS_TO_TICKS(5));
        } else {
            return false;
        }
    }
    return true;
}

// Client->Server WebSocket frames MUST be masked per RFC 6455
static bool ws_send_client_frame(esp_tls_t *tls, uint8_t opcode, uint8_t prefix, bool has_prefix,
                                 const uint8_t *data, size_t len)
{
    size_t plen = len + (has_prefix ? 1 : 0);
    uint8_t hdr[14];
    size_t hlen = 0;
    hdr[hlen++] = (uint8_t)(0x80 | (opcode & 0x0F));
    if (plen < 126) {
        hdr[hlen++] = (uint8_t)(0x80 | plen);
    } else {
        hdr[hlen++] = (uint8_t)(0x80 | 126);
        hdr[hlen++] = (uint8_t)(plen >> 8);
        hdr[hlen++] = (uint8_t)(plen & 0xFF);
    }
    uint32_t r = esp_random();
    uint8_t mask[4] = { (uint8_t)r, (uint8_t)(r >> 8), (uint8_t)(r >> 16), (uint8_t)(r >> 24) };
    memcpy(hdr + hlen, mask, 4);
    hlen += 4;

    if (!tls_write_all(tls, hdr, hlen)) return false;

    uint8_t chunk[256];
    size_t idx = 0;
    if (has_prefix) {
        uint8_t b = prefix ^ mask[0];
        if (!tls_write_all(tls, &b, 1)) return false;
        idx = 1;
    }
    size_t off = 0;
    while (off < len) {
        size_t n = (len - off) > sizeof(chunk) ? sizeof(chunk) : (len - off);
        for (size_t i = 0; i < n; i++) {
            chunk[i] = data[off + i] ^ mask[(idx + i) & 3];
        }
        if (!tls_write_all(tls, chunk, n)) return false;
        off += n;
        idx += n;
    }
    return true;
}

static bool ws_read_next_frame(ws_tunnel_ctx_t *w)
{
    uint8_t hdr[2];
    if (!tls_read_all(w->tls, hdr, 2)) {
        w->conn_dead = true;
        return false;
    }
    uint8_t opcode = hdr[0] & 0x0F;
    bool masked = (hdr[1] & 0x80) != 0;
    size_t plen = hdr[1] & 0x7F;
    if (plen == 126) {
        uint8_t ext[2];
        if (!tls_read_all(w->tls, ext, 2)) { w->conn_dead = true; return false; }
        plen = ((size_t)ext[0] << 8) | ext[1];
    } else if (plen == 127) {
        uint8_t ext[8];
        if (!tls_read_all(w->tls, ext, 8)) { w->conn_dead = true; return false; }
        plen = ((size_t)ext[6] << 8) | ext[7];
    }
    uint8_t mask[4] = {0};
    if (masked && !tls_read_all(w->tls, mask, 4)) { w->conn_dead = true; return false; }

    if (plen == 0) return true;
    uint8_t *tmp = heap_caps_malloc(plen, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!tmp) { w->conn_dead = true; return false; }
    if (!tls_read_all(w->tls, tmp, plen)) {
        free(tmp);
        w->conn_dead = true;
        return false;
    }
    if (masked) {
        for (size_t i = 0; i < plen; i++) tmp[i] ^= mask[i & 3];
    }

    if (opcode == 0x08) {
        free(tmp);
        w->conn_dead = true;
        return false;
    }
    if (opcode == 0x09) {
        // Respond to server PING with PONG
        ws_send_client_frame(w->tls, 0x0A, 0, false, tmp, plen);
        free(tmp);
        return true;
    }
    if (opcode == 0x02 && plen >= 1) {
        uint8_t mtype = tmp[0];
        if (mtype == 0x01) {
            w->session_open = true;
            w->rx_head = w->rx_tail = 0;
        } else if (mtype == 0x03) {
            w->session_open = false;
        } else if (mtype == 0x02 && plen > 1) {
            size_t dlen = plen - 1;
            if (w->rx_tail + dlen > WS_RX_CAP) {
                size_t avail = w->rx_tail - w->rx_head;
                memmove(w->rx_buf, w->rx_buf + w->rx_head, avail);
                w->rx_head = 0;
                w->rx_tail = avail;
            }
            if (w->rx_tail + dlen <= WS_RX_CAP) {
                memcpy(w->rx_buf + w->rx_tail, tmp + 1, dlen);
                w->rx_tail += dlen;
            }
        }
    }
    free(tmp);
    return true;
}

static bool ws_io_recv_exact(void *ctx, void *buf, size_t len)
{
    ws_tunnel_ctx_t *w = (ws_tunnel_ctx_t *)ctx;
    uint8_t *dst = (uint8_t *)buf;
    size_t got = 0;
    while (got < len) {
        size_t avail = w->rx_tail - w->rx_head;
        if (avail > 0) {
            size_t take = (len - got) < avail ? (len - got) : avail;
            memcpy(dst + got, w->rx_buf + w->rx_head, take);
            w->rx_head += take;
            got += take;
            if (w->rx_head == w->rx_tail) w->rx_head = w->rx_tail = 0;
            continue;
        }
        if (!w->session_open || w->conn_dead) return false;
        if (!ws_read_next_frame(w)) return false;
    }
    return true;
}

static bool ws_io_send_exact(void *ctx, const void *buf, size_t len)
{
    ws_tunnel_ctx_t *w = (ws_tunnel_ctx_t *)ctx;
    if (w->conn_dead) return false;
    bool ok = ws_send_client_frame(w->tls, 0x02, 0x02, true, (const uint8_t *)buf, len);
    if (!ok) w->conn_dead = true;
    return ok;
}

static void usbip_remote_task(void *arg)
{
    (void)arg;
    uint8_t *rx_buf = heap_caps_malloc(WS_RX_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!rx_buf) {
        vTaskDelete(NULL);
        return;
    }

    for (;;) {
        deck_config_t cfg;
        deck_config_get(&cfg);
        wifi_portal_status_t w;
        wifi_portal_get_status(&w);

        // Only maintain remote WSS USB/IP tunnel when an extra USB device is plugged in
        // AND Cloud/Tunnel URL is configured!
        if (!s_dev || !w.sta_connected || !cfg.cloud_mode || strncmp(cfg.relay_url, "https://", 8) != 0) {
            s_remote_online = false;
            vTaskDelay(pdMS_TO_TICKS(1500));
            continue;
        }

        // Parse host from https://deck.example.com
        char host[96] = {0};
        const char *hstart = cfg.relay_url + 8;
        const char *hend = strchr(hstart, '/');
        size_t hlen = hend ? (size_t)(hend - hstart) : strlen(hstart);
        if (hlen == 0 || hlen >= sizeof(host)) {
            vTaskDelay(pdMS_TO_TICKS(3000));
            continue;
        }
        memcpy(host, hstart, hlen);
        host[hlen] = '\0';

        esp_tls_cfg_t tcfg = {
            .crt_bundle_attach = esp_crt_bundle_attach,
            .timeout_ms = 30000,
        };
        esp_tls_t *tls = esp_tls_init();
        if (!tls || esp_tls_conn_new_sync(host, (int)strlen(host), 443, &tcfg, tls) != 1) {
            if (tls) esp_tls_conn_destroy(tls);
            s_remote_online = false;
            vTaskDelay(pdMS_TO_TICKS(4000));
            continue;
        }

        // Send RFC 6455 WebSocket upgrade request to /ws/usbip with Bearer token
        char req[512];
        int rlen = snprintf(req, sizeof(req),
                            "GET /ws/usbip HTTP/1.1\r\n"
                            "Host: %s\r\n"
                            "Upgrade: websocket\r\n"
                            "Connection: Upgrade\r\n"
                            "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                            "Sec-WebSocket-Version: 13\r\n"
                            "%s%s%s\r\n",
                            host,
                            cfg.api_token[0] ? "Authorization: Bearer " : "",
                            cfg.api_token[0] ? cfg.api_token : "",
                            cfg.api_token[0] ? "\r\n" : "");
        bool ok = tls_write_all(tls, (const uint8_t *)req, (size_t)rlen);
        char resp[256] = {0};
        size_t rpos = 0;
        while (ok && rpos < sizeof(resp) - 1) {
            uint8_t ch;
            if (!tls_read_all(tls, &ch, 1)) { ok = false; break; }
            resp[rpos++] = (char)ch;
            if (rpos >= 4 && memcmp(resp + rpos - 4, "\r\n\r\n", 4) == 0) break;
        }

        if (!ok || strstr(resp, " 101 ") == NULL) {
            ESP_LOGW(TAG, "Remote USB/IP WSS upgrade failed");
            esp_tls_conn_destroy(tls);
            s_remote_online = false;
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        s_remote_online = true;
        ESP_LOGI(TAG, "Remote USB/IP WSS tunnel ONLINE -> wss://%s/ws/usbip", host);
        mission_state_push_log("[USB/IP] Remote Tunnel ONLINE (127.0.0.1:3240)");

        ws_tunnel_ctx_t wctx = {
            .tls = tls,
            .rx_buf = rx_buf,
            .rx_head = 0,
            .rx_tail = 0,
            .session_open = false,
            .conn_dead = false,
        };
        usbip_io_t io = { .recv_exact = ws_io_recv_exact, .send_exact = ws_io_send_exact, .ctx = &wctx };

        while (s_dev && !wctx.conn_dead) {
            if (!wctx.session_open) {
                if (!ws_read_next_frame(&wctx)) break;
                continue;
            }
            handle_usbip_session(&io);
            if (!wctx.conn_dead) {
                ws_send_client_frame(tls, 0x02, 0x03, true, NULL, 0); // CLOSE session
            }
            wctx.session_open = false;
        }

        s_remote_online = false;
        esp_tls_conn_destroy(tls);
        ESP_LOGW(TAG, "Remote USB/IP WSS tunnel closed");
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

esp_err_t usbip_server_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_xfer_done = xSemaphoreCreateBinary();
    xTaskCreatePinnedToCore(usbip_tcp_task, "usbip_srv", 4096, NULL, 4, NULL, 0);
    xTaskCreatePinnedToCore(usbip_remote_task, "usbip_wss", 5120, NULL, 3, NULL, 0);
    return ESP_OK;
}

esp_err_t usbip_attach_device(usb_host_client_handle_t client, usb_device_handle_t dev,
                              uint8_t dev_addr, const usb_device_desc_t *dd,
                              const usb_config_desc_t *cfg)
{
    if (!client || !dev || !dd || !cfg) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_dev) {
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_STATE;
    }

    s_client = client;
    s_dev = dev;
    s_addr = dev_addr;
    s_dd = *dd;
    s_cfg_val = cfg->bConfigurationValue;
    s_num_intfs = 0;
    s_urbs = 0;

    int off = 0;
    const usb_standard_desc_t *d = (const usb_standard_desc_t *)cfg;
    while ((d = usb_parse_next_descriptor(d, cfg->wTotalLength, &off)) != NULL) {
        if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_INTERFACE && s_num_intfs < USBIP_MAX_INTFS) {
            const usb_intf_desc_t *intf = (const usb_intf_desc_t *)d;
            if (intf->bAlternateSetting != 0) continue;
            usbip_intf_t *slot = &s_intfs[s_num_intfs++];
            slot->num = intf->bInterfaceNumber;
            slot->cls = intf->bInterfaceClass;
            slot->sub = intf->bInterfaceSubClass;
            slot->proto = intf->bInterfaceProtocol;
            slot->claimed = (usb_host_interface_claim(client, dev, intf->bInterfaceNumber, 0) == ESP_OK);
        }
    }

    if (!s_xfer) {
        usb_host_transfer_alloc(USBIP_MAX_XFER_LEN + 16, 0, &s_xfer);
    }
    xSemaphoreGive(s_lock);

    char msg[96];
    snprintf(msg, sizeof(msg), "[USB/IP] Exported 1-%u (%04X:%04X) on :3240",
             (unsigned)dev_addr, dd->idVendor, dd->idProduct);
    ESP_LOGI(TAG, "%s", msg);
    mission_state_push_log(msg);
    return ESP_OK;
}

void usbip_detach_device(usb_device_handle_t dev)
{
    if (!dev || !s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (dev == s_dev) {
        s_attached = false;
        for (int i = 0; i < s_num_intfs; i++) {
            if (s_intfs[i].claimed) {
                usb_host_interface_release(s_client, s_dev, s_intfs[i].num);
            }
        }
        usb_host_device_close(s_client, s_dev);
        s_dev = NULL;
        s_addr = 0;
        s_num_intfs = 0;
        ESP_LOGW(TAG, "USB/IP device detached");
    }
    xSemaphoreGive(s_lock);
}

bool usbip_owns_device(usb_device_handle_t dev)
{
    return (dev != NULL && dev == s_dev);
}

void usbip_get_status(usbip_status_t *out)
{
    if (!out) return;
    out->device_exported = (s_dev != NULL);
    out->client_attached = s_attached;
    out->remote_tunnel_online = s_remote_online;
    out->vid = s_dev ? s_dd.idVendor : 0;
    out->pid = s_dev ? s_dd.idProduct : 0;
    out->dev_addr = s_addr;
    out->urbs_handled = s_urbs;
}
