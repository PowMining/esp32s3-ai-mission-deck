#include "usbip_server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mission_state.h"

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

#define USBIP_MAX_XFER_LEN     4096
#define USBIP_MAX_INTFS        8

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
static uint32_t s_urbs = 0;

static void xfer_cb(usb_transfer_t *x)
{
    (void)x;
    if (s_xfer_done) xSemaphoreGive(s_xfer_done);
}

static bool recv_exact(int sock, void *buf, size_t len)
{
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < len) {
        int r = recv(sock, p + got, len - got, 0);
        if (r <= 0) return false;
        got += (size_t)r;
    }
    return true;
}

static bool send_exact(int sock, const void *buf, size_t len)
{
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

static bool handle_op_devlist(int sock)
{
    uint8_t hdr[12] = {0};
    pack_be16(hdr + 0, USBIP_VERSION);
    pack_be16(hdr + 2, OP_REP_DEVLIST);
    pack_be32(hdr + 4, 0); // status OK

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool has_dev = (s_dev != NULL);
    pack_be32(hdr + 8, has_dev ? 1 : 0);
    if (!has_dev) {
        xSemaphoreGive(s_lock);
        return send_exact(sock, hdr, sizeof(hdr));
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

    return send_exact(sock, hdr, sizeof(hdr)) &&
           send_exact(sock, dev_blk, sizeof(dev_blk)) &&
           (nif == 0 || send_exact(sock, if_blk, (size_t)nif * 4));
}

static bool handle_op_import(int sock)
{
    char busid[32] = {0};
    if (!recv_exact(sock, busid, sizeof(busid))) return false;

    uint8_t hdr[8] = {0};
    pack_be16(hdr + 0, USBIP_VERSION);
    pack_be16(hdr + 2, OP_REP_IMPORT);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    char expected[32];
    snprintf(expected, sizeof(expected), "1-%u", (unsigned)s_addr);
    if (!s_dev || strcmp(busid, expected) != 0) {
        pack_be32(hdr + 4, 1); // error
        xSemaphoreGive(s_lock);
        send_exact(sock, hdr, sizeof(hdr));
        return false;
    }

    pack_be32(hdr + 4, 0); // OK
    uint8_t dev_blk[312];
    build_usbip_dev_info(dev_blk);
    s_attached = true;
    xSemaphoreGive(s_lock);

    if (!send_exact(sock, hdr, sizeof(hdr)) || !send_exact(sock, dev_blk, sizeof(dev_blk))) {
        s_attached = false;
        return false;
    }
    ESP_LOGI(TAG, "USB/IP client attached to busid %s (VID=0x%04X PID=0x%04X)",
             busid, s_dd.idVendor, s_dd.idProduct);
    mission_state_push_log("[USB/IP] Remote client attached!");
    return true;
}

static void run_urb_loop(int sock)
{
    uint8_t *io_buf = heap_caps_malloc(USBIP_MAX_XFER_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!io_buf) return;

    uint8_t req[48];
    uint8_t rep[48];

    while (s_dev && recv_exact(sock, req, sizeof(req))) {
        uint32_t cmd = read_be32(req + 0);
        uint32_t seq = read_be32(req + 4);
        uint32_t dir = read_be32(req + 12);
        uint32_t ep  = read_be32(req + 16);

        if (cmd == USBIP_CMD_UNLINK) {
            memset(rep, 0, sizeof(rep));
            pack_be32(rep + 0, USBIP_RET_UNLINK);
            pack_be32(rep + 4, seq);
            pack_be32(rep + 20, 0); // status 0
            if (!send_exact(sock, rep, sizeof(rep))) break;
            continue;
        }
        if (cmd != USBIP_CMD_SUBMIT) break;

        uint32_t buf_len = read_be32(req + 24);
        const uint8_t *setup8 = req + 40;

        if (buf_len > USBIP_MAX_XFER_LEN) {
            // Drain oversized OUT payload if any and return EOVERFLOW
            if (dir == USBIP_DIR_OUT) {
                uint32_t rem = buf_len;
                while (rem > 0) {
                    size_t chunk = rem > USBIP_MAX_XFER_LEN ? USBIP_MAX_XFER_LEN : rem;
                    if (!recv_exact(sock, io_buf, chunk)) goto done;
                    rem -= (uint32_t)chunk;
                }
            }
            memset(rep, 0, sizeof(rep));
            pack_be32(rep + 0, USBIP_RET_SUBMIT);
            pack_be32(rep + 4, seq);
            pack_be32(rep + 20, (uint32_t)-75); // -EOVERFLOW
            if (!send_exact(sock, rep, sizeof(rep))) break;
            continue;
        }

        if (dir == USBIP_DIR_OUT && buf_len > 0) {
            if (!recv_exact(sock, io_buf, buf_len)) break;
        }

        int32_t usbip_status = -19; // -ENODEV
        uint32_t actual_len = 0;

        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (s_dev && s_xfer && s_client) {
            if (ep == 0) {
                // Control transfer on EP0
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
                        usbip_status = -32; // -EPIPE
                    } else {
                        usbip_status = -71; // -EPROTO
                    }
                } else {
                    usbip_status = -110; // -ETIMEDOUT
                }
            } else {
                // Bulk / Interrupt transfer on EP 1..15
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

        if (!send_exact(sock, rep, sizeof(rep))) break;
        if (dir == USBIP_DIR_IN && actual_len > 0) {
            if (!send_exact(sock, io_buf, actual_len)) break;
        }
    }

done:
    free(io_buf);
    s_attached = false;
    ESP_LOGI(TAG, "USB/IP client disconnected");
}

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
    ESP_LOGI(TAG, "USB/IP v1.1.1 Server listening on TCP :%d", USBIP_TCP_PORT);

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

        uint8_t op_hdr[8];
        if (recv_exact(cli, op_hdr, sizeof(op_hdr))) {
            uint16_t code = (uint16_t)(((uint16_t)op_hdr[2] << 8) | op_hdr[3]);
            if (code == OP_REQ_DEVLIST) {
                handle_op_devlist(cli);
            } else if (code == OP_REQ_IMPORT) {
                if (handle_op_import(cli)) {
                    run_urb_loop(cli);
                }
            }
        }
        close(cli);
    }
}

esp_err_t usbip_server_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_xfer_done = xSemaphoreCreateBinary();
    xTaskCreatePinnedToCore(usbip_tcp_task, "usbip_srv", 4096, NULL, 4, NULL, 0);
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
    out->vid = s_dev ? s_dd.idVendor : 0;
    out->pid = s_dev ? s_dd.idProduct : 0;
    out->dev_addr = s_addr;
    out->urbs_handled = s_urbs;
}
