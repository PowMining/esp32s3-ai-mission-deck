#include "remote_term.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>

#include "deck_config.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_tls.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "wifi_portal.h"

static const char *TAG = "rem_term";

#define TX_QUEUE_CAP 512

static SemaphoreHandle_t s_lock = NULL;
static char (*s_lines)[REMOTE_TERM_LINE_LEN] = NULL;
static int s_line_head = 0;
static int s_line_count = 0;
static char s_cur_line[REMOTE_TERM_LINE_LEN];
static int s_cur_pos = 0;
static int s_ansi_state = 0; // 0=normal, 1=ESC, 2=CSI, 3=OSC

static uint8_t s_tx_buf[TX_QUEUE_CAP];
static int s_tx_head = 0;
static int s_tx_tail = 0;

// PSRAM I/O scratch buffers (0 bytes of internal DRAM & 0 bytes of stack!)
#define WS_REQ_CAP  512
#define WS_RESP_CAP 2048
#define IO_RX_CAP   256
#define IO_TX_CAP   128
static char *s_ws_req = NULL;
static char *s_ws_resp = NULL;
static uint8_t *s_io_rx = NULL;
static uint8_t *s_io_tx = NULL;

static volatile bool s_active = false;
static volatile bool s_reconnect_req = false;
static volatile bool s_connected = false;
static volatile bool s_paused = false;
static volatile uint32_t s_ver = 1;
static volatile uint32_t s_rx_bytes = 0;
static volatile uint32_t s_tx_bytes = 0;
static volatile uint32_t s_flasher_baud = 115200;
static volatile uint32_t s_pending_baud = 0;
static uint8_t s_cur_mode = 0;
static char s_target[64] = "";
static char s_state_msg[48] = "Idle";

static void set_state_msg(const char *msg)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (strcmp(s_state_msg, msg) != 0) {
        snprintf(s_state_msg, sizeof(s_state_msg), "%s", msg);
        s_ver++;
    }
    xSemaphoreGive(s_lock);
}

static void push_line_locked(const char *line)
{
    if (!s_lines) return;
    snprintf(s_lines[s_line_head], REMOTE_TERM_LINE_LEN, "%s", line);
    s_line_head = (s_line_head + 1) % REMOTE_TERM_MAX_LINES;
    if (s_line_count < REMOTE_TERM_MAX_LINES) s_line_count++;
    s_ver++;
}

static void push_sys_line(const char *line)
{
    if (!s_lock || !s_lines) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_cur_pos > 0) {
        s_cur_line[s_cur_pos] = '\0';
        push_line_locked(s_cur_line);
        s_cur_pos = 0;
    }
    push_line_locked(line);
    xSemaphoreGive(s_lock);
}

static void ingest_bytes(const uint8_t *buf, int len)
{
    if (len <= 0 || !s_lock || !s_lines) return;
    s_rx_bytes += (uint32_t)len;
    if (s_paused) return;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (int i = 0; i < len; i++) {
        uint8_t c = buf[i];
        if (s_ansi_state == 0) {
            if (c == 0x1B) { s_ansi_state = 1; continue; }
        } else if (s_ansi_state == 1) {
            if (c == '[') { s_ansi_state = 2; continue; }
            if (c == ']') { s_ansi_state = 3; continue; }
            s_ansi_state = 0;
            continue;
        } else if (s_ansi_state == 2) {
            if (c >= 0x40 && c <= 0x7E) s_ansi_state = 0;
            continue;
        } else if (s_ansi_state == 3) {
            if (c == 0x07 || c == '\\') s_ansi_state = 0;
            continue;
        }

        if (c == '\r') {
            continue;
        } else if (c == '\n') {
            s_cur_line[s_cur_pos] = '\0';
            push_line_locked(s_cur_line);
            s_cur_pos = 0;
        } else if (c == 0x08 || c == 0x7F) {
            if (s_cur_pos > 0) {
                s_cur_pos--;
                s_cur_line[s_cur_pos] = '\0';
                s_ver++;
            }
        } else if (c == '\t') {
            for (int k = 0; k < 2 && s_cur_pos < REMOTE_TERM_LINE_LEN - 1; k++) {
                s_cur_line[s_cur_pos++] = ' ';
            }
            s_cur_line[s_cur_pos] = '\0';
            s_ver++;
        } else if (c >= 0x20 && c < 0x7F) {
            if (s_cur_pos < REMOTE_TERM_LINE_LEN - 1) {
                s_cur_line[s_cur_pos++] = (char)c;
                s_cur_line[s_cur_pos] = '\0';
                s_ver++;
            } else {
                s_cur_line[s_cur_pos] = '\0';
                push_line_locked(s_cur_line);
                s_cur_pos = 0;
                s_cur_line[s_cur_pos++] = (char)c;
                s_cur_line[s_cur_pos] = '\0';
                s_ver++;
            }
        }
    }
    xSemaphoreGive(s_lock);
}

static int tx_pop(uint8_t *out, int max_len)
{
    if (!s_lock) return 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int n = 0;
    while (n < max_len && s_tx_tail != s_tx_head) {
        out[n++] = s_tx_buf[s_tx_tail];
        s_tx_tail = (s_tx_tail + 1) % TX_QUEUE_CAP;
    }
    xSemaphoreGive(s_lock);
    return n;
}

static void tx_flush_queue(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_tx_head = 0;
    s_tx_tail = 0;
    xSemaphoreGive(s_lock);
}

static bool parse_host_port(const char *url, uint16_t default_port,
                            char *host_out, size_t host_len, uint16_t *port_out, bool *is_tls)
{
    if (!url || !url[0]) return false;
    const char *p = url;
    bool tls = false;
    if (strncmp(p, "https://", 8) == 0) { p += 8; tls = true; }
    else if (strncmp(p, "wss://", 6) == 0) { p += 6; tls = true; }
    else if (strncmp(p, "http://", 7) == 0) { p += 7; }
    else if (strncmp(p, "ws://", 5) == 0) { p += 5; }

    const char *slash = strchr(p, '/');
    size_t hlen = slash ? (size_t)(slash - p) : strlen(p);
    if (hlen == 0 || hlen >= host_len) return false;

    char tmp[128];
    if (hlen >= sizeof(tmp)) hlen = sizeof(tmp) - 1;
    memcpy(tmp, p, hlen);
    tmp[hlen] = '\0';

    uint16_t port = tls ? 443 : default_port;
    char *colon = strrchr(tmp, ':');
    if (colon) {
        *colon = '\0';
        int pv = atoi(colon + 1);
        if (pv > 0 && pv <= 65535) port = (uint16_t)pv;
    }
    size_t copy_len = strlen(tmp);
    if (copy_len >= host_len) copy_len = host_len - 1;
    memcpy(host_out, tmp, copy_len);
    host_out[copy_len] = '\0';
    if (port_out) *port_out = port;
    if (is_tls) *is_tls = tls;
    return host_out[0] != '\0';
}

static int tcp_connect_timeout(const char *host, uint16_t port, int timeout_ms)
{
    struct addrinfo hints = {0};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    char port_str[8];
    snprintf(port_str, sizeof(port_str), "%u", (unsigned)port);
    struct addrinfo *res = NULL;
    if (getaddrinfo(host, port_str, &hints, &res) != 0 || !res) {
        return -1;
    }

    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return -1;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    int rc = connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);

    if (rc != 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (rc != 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(fd, &wfds);
        struct timeval tv = {
            .tv_sec = timeout_ms / 1000,
            .tv_usec = (timeout_ms % 1000) * 1000,
        };
        if (select(fd + 1, NULL, &wfds, NULL, &tv) <= 0) {
            close(fd);
            return -1;
        }
        int so_err = 0;
        socklen_t slen = sizeof(so_err);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &slen) != 0 || so_err != 0) {
            close(fd);
            return -1;
        }
    }

    fcntl(fd, F_SETFL, flags);
    int nodelay = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
    struct timeval rtv = { .tv_sec = 0, .tv_usec = 60000 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rtv, sizeof(rtv));
    return fd;
}

static void apply_flasher_baud_http(const char *ip, uint32_t baud)
{
    if (!ip || !ip[0] || baud == 0) return;
    char url[96];
    snprintf(url, sizeof(url), "http://%s/api/serial/baud", ip);
    char body[48];
    snprintf(body, sizeof(body), "{\"baud\":%lu}", (unsigned long)baud);

    esp_http_client_config_t hc = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 2000,
    };
    esp_http_client_handle_t cli = esp_http_client_init(&hc);
    if (!cli) return;
    esp_http_client_set_header(cli, "Content-Type", "application/json");
    esp_http_client_set_post_field(cli, body, strlen(body));
    esp_err_t err = esp_http_client_perform(cli);
    esp_http_client_cleanup(cli);

    char msg[64];
    if (err == ESP_OK) {
        s_flasher_baud = baud;
        snprintf(msg, sizeof(msg), "[Flasher] Baud -> %lu bps", (unsigned long)baud);
    } else {
        snprintf(msg, sizeof(msg), "[Flasher] Baud change failed (%s)", esp_err_to_name(err));
    }
    push_sys_line(msg);
}

// ---------- Mode 0: Flasher Box TCP :2323 ----------
static void run_flasher_session(const deck_config_t *cfg)
{
    if (!cfg->flasher_ip[0]) {
        snprintf(s_target, sizeof(s_target), "Not set");
        set_state_msg("Tap IP box to set Flasher IP");
        vTaskDelay(pdMS_TO_TICKS(500));
        return;
    }

    char host[48];
    uint16_t port = REMOTE_TERM_TCP_PORT;
    bool tls = false;
    if (!parse_host_port(cfg->flasher_ip, REMOTE_TERM_TCP_PORT, host, sizeof(host), &port, &tls)) {
        set_state_msg("Invalid Flasher IP");
        vTaskDelay(pdMS_TO_TICKS(800));
        return;
    }

    snprintf(s_target, sizeof(s_target), "%.55s:%u", host, (unsigned)port);
    set_state_msg("Connecting Flasher...");

    int fd = tcp_connect_timeout(host, port, 3000);
    if (fd < 0) {
        set_state_msg("Flasher offline (retrying)");
        for (int i = 0; i < 25 && s_active && !s_reconnect_req; i++) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        return;
    }

    s_connected = true;
    set_state_msg("Connected");
    char msg[80];
    snprintf(msg, sizeof(msg), "[Flasher] Connected %s:%u", host, (unsigned)port);
    push_sys_line(msg);
    ESP_LOGI(TAG, "%s", msg);

    while (s_active && !s_reconnect_req) {
        if (s_pending_baud != 0) {
            uint32_t b = s_pending_baud;
            s_pending_baud = 0;
            apply_flasher_baud_http(host, b);
        }

        int tn = tx_pop(s_io_tx, IO_TX_CAP);
        if (tn > 0) {
            int wn = send(fd, s_io_tx, (size_t)tn, 0);
            if (wn < 0) break;
            s_tx_bytes += (uint32_t)wn;
        }

        int rn = recv(fd, s_io_rx, IO_RX_CAP, 0);
        if (rn > 0) {
            ingest_bytes(s_io_rx, rn);
        } else if (rn == 0) {
            break;
        } else if (errno != EAGAIN && errno != EWOULDBLOCK) {
            break;
        }
    }

    close(fd);
    s_connected = false;
    set_state_msg("Disconnected");
}

// ---------- Mode 1: Zorin PTY WebSocket (/ws/terminal) ----------
typedef struct {
    bool is_tls;
    int fd;
    esp_tls_t *tls;
} ws_link_t;

static int ws_write_all(ws_link_t *w, const uint8_t *buf, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        int n = w->is_tls
                    ? esp_tls_conn_write(w->tls, buf + sent, len - sent)
                    : send(w->fd, buf + sent, len - sent, 0);
        if (w->is_tls && (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE)) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (n <= 0) return -1;
        sent += (size_t)n;
    }
    return (int)sent;
}

static int ws_read_some(ws_link_t *w, uint8_t *buf, size_t len)
{
    if (w->is_tls) {
        // Only call esp_tls_conn_read() when mbedTLS already has buffered bytes OR select() says readable!
        // Otherwise mbedtls_net_recv_timeout returns MBEDTLS_ERR_SSL_TIMEOUT (-0x6800) with errno=0!
        ssize_t avail = esp_tls_get_bytes_avail(w->tls);
        if (avail <= 0) {
            int sockfd = -1;
            if (esp_tls_get_conn_sockfd(w->tls, &sockfd) != ESP_OK || sockfd < 0) return -1;
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(sockfd, &rfds);
            struct timeval tv = { .tv_sec = 0, .tv_usec = 50000 };
            int sel = select(sockfd + 1, &rfds, NULL, NULL, &tv);
            if (sel == 0) return 0; // Idle timeout (normal!)
            if (sel < 0) return -1;
        }
        int n = esp_tls_conn_read(w->tls, (char *)buf, len);
        if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE || n == -0x6800) return 0;
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
            return -1;
        }
        if (n == 0) return -1; // Clean TLS peer close
        return n;
    } else {
        int n = recv(w->fd, buf, len, 0);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return 0;
        if (n == 0) return -1;
        return n;
    }
}

static bool ws_read_exact(ws_link_t *w, uint8_t *buf, size_t len, int max_loops)
{
    size_t got = 0;
    int loops = 0;
    while (got < len && s_active && !s_reconnect_req && loops < max_loops) {
        int n = ws_read_some(w, buf + got, len - got);
        if (n < 0) return false;
        if (n > 0) {
            got += (size_t)n;
            loops = 0;
        } else {
            loops++;
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    return got == len;
}

static int ws_send_frame(ws_link_t *w, uint8_t opcode, const uint8_t *payload, size_t len)
{
    uint8_t hdr[14];
    size_t hlen = 0;
    hdr[hlen++] = (uint8_t)(0x80 | (opcode & 0x0F));
    if (len < 126) {
        hdr[hlen++] = (uint8_t)(0x80 | len);
    } else if (len < 65536) {
        hdr[hlen++] = 0x80 | 126;
        hdr[hlen++] = (uint8_t)((len >> 8) & 0xFF);
        hdr[hlen++] = (uint8_t)(len & 0xFF);
    } else {
        return -1;
    }
    uint32_t rnd = esp_random();
    uint8_t mask[4] = {
        (uint8_t)(rnd & 0xFF), (uint8_t)((rnd >> 8) & 0xFF),
        (uint8_t)((rnd >> 16) & 0xFF), (uint8_t)((rnd >> 24) & 0xFF),
    };
    memcpy(hdr + hlen, mask, 4);
    hlen += 4;

    if (ws_write_all(w, hdr, hlen) < 0) return -1;
    if (len == 0) return 0;

    uint8_t tmp[128];
    size_t off = 0;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > sizeof(tmp)) chunk = sizeof(tmp);
        for (size_t i = 0; i < chunk; i++) {
            tmp[i] = payload[off + i] ^ mask[(off + i) & 3];
        }
        if (ws_write_all(w, tmp, chunk) < 0) return -1;
        off += chunk;
    }
    return (int)len;
}

static void run_zorin_pty_session(const deck_config_t *cfg)
{
    if (!s_ws_req || !s_ws_resp || !s_io_rx || !s_io_tx) {
        set_state_msg("Buffer alloc error");
        vTaskDelay(pdMS_TO_TICKS(1000));
        return;
    }

    char host[96] = {0};
    uint16_t port = 8787;
    bool is_tls = false;
    ws_link_t link = { .is_tls = false, .fd = -1, .tls = NULL };

    // Smart LAN-First: if lan_url is configured, try fast plain TCP (600ms) first!
    // Uses 0 TLS RAM & ~5ms latency on home LAN; seamlessly falls back to Cloud WSS when remote.
    bool connected_sock = false;
    if (cfg->lan_url[0]) {
        char lhost[96];
        uint16_t lport = 8787;
        bool ltls = false;
        if (parse_host_port(cfg->lan_url, 8787, lhost, sizeof(lhost), &lport, &ltls) && !ltls) {
            snprintf(s_target, sizeof(s_target), "%.55s:%u", lhost, (unsigned)lport);
            set_state_msg("Trying Zorin LAN...");
            int lfd = tcp_connect_timeout(lhost, lport, 600);
            if (lfd >= 0) {
                snprintf(host, sizeof(host), "%s", lhost);
                port = lport;
                is_tls = false;
                link.is_tls = false;
                link.fd = lfd;
                connected_sock = true;
            }
        }
    }

    if (!connected_sock && cfg->cloud_mode && cfg->relay_url[0]) {
        if (!parse_host_port(cfg->relay_url, 443, host, sizeof(host), &port, &is_tls)) {
            set_state_msg("Invalid Cloud URL");
            vTaskDelay(pdMS_TO_TICKS(800));
            return;
        }
        snprintf(s_target, sizeof(s_target), "%.55s:%u", host, (unsigned)port);
        set_state_msg("Connecting Cloud PTY...");
        link.is_tls = is_tls;
        if (is_tls) {
            esp_tls_cfg_t tcfg = {
                .crt_bundle_attach = esp_crt_bundle_attach,
                .timeout_ms = 5000,
            };
            link.tls = esp_tls_init();
            if (!link.tls || esp_tls_conn_new_sync(host, (int)strlen(host), port, &tcfg, link.tls) <= 0) {
                if (link.tls) esp_tls_conn_destroy(link.tls);
                set_state_msg("Zorin TLS failed (retrying)");
                for (int i = 0; i < 30 && s_active && !s_reconnect_req; i++) vTaskDelay(pdMS_TO_TICKS(100));
                return;
            }
            int sockfd = -1;
            if (esp_tls_get_conn_sockfd(link.tls, &sockfd) == ESP_OK && sockfd >= 0) {
                struct timeval rtv = { .tv_sec = 0, .tv_usec = 60000 };
                setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &rtv, sizeof(rtv));
            }
            connected_sock = true;
        } else {
            link.fd = tcp_connect_timeout(host, port, 3000);
            if (link.fd >= 0) connected_sock = true;
        }
    }

    if (!connected_sock) {
        if (!cfg->lan_url[0] && !cfg->relay_url[0]) {
            snprintf(s_target, sizeof(s_target), "No Zorin URL");
            set_state_msg("Configure Zorin URL in Web");
        } else {
            set_state_msg("Zorin offline (retrying)");
        }
        for (int i = 0; i < 30 && s_active && !s_reconnect_req; i++) vTaskDelay(pdMS_TO_TICKS(100));
        return;
    }

    // Send RFC 6455 HTTP Upgrade request (omit :443 for standard HTTPS/Cloudflare Host header)
    char host_hdr[112];
    if ((is_tls && port == 443) || (!is_tls && port == 80)) {
        snprintf(host_hdr, sizeof(host_hdr), "%s", host);
    } else {
        snprintf(host_hdr, sizeof(host_hdr), "%s:%u", host, (unsigned)port);
    }
    int rlen = snprintf(s_ws_req, WS_REQ_CAP,
                        "GET /ws/terminal HTTP/1.1\r\n"
                        "Host: %s\r\n"
                        "Upgrade: websocket\r\n"
                        "Connection: Upgrade\r\n"
                        "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                        "Sec-WebSocket-Version: 13\r\n"
                        "%s%s%s"
                        "\r\n",
                        host_hdr,
                        cfg->api_token[0] ? "Authorization: Bearer " : "",
                        cfg->api_token[0] ? cfg->api_token : "",
                        cfg->api_token[0] ? "\r\n" : "");

    // Read HTTP Upgrade response 1 byte at a time until \r\n\r\n (handles 700B+ Cloudflare headers!)
    bool hs_ok = false;
    bool hdr_done = false;
    s_ws_resp[0] = '\0';
    if (ws_write_all(&link, (const uint8_t *)s_ws_req, (size_t)rlen) > 0) {
        size_t rpos = 0;
        int idle = 0;
        uint8_t tail[4] = {0, 0, 0, 0};
        while (idle < 120 && s_active && !s_reconnect_req) {
            uint8_t ch = 0;
            int n = ws_read_some(&link, &ch, 1);
            if (n < 0) break;
            if (n > 0) {
                idle = 0;
                if (rpos < WS_RESP_CAP - 1) {
                    s_ws_resp[rpos++] = (char)ch;
                    s_ws_resp[rpos] = '\0';
                }
                tail[0] = tail[1]; tail[1] = tail[2]; tail[2] = tail[3]; tail[3] = ch;
                if (tail[0] == '\r' && tail[1] == '\n' && tail[2] == '\r' && tail[3] == '\n') {
                    hdr_done = true;
                    hs_ok = (strstr(s_ws_resp, " 101 ") != NULL);
                    break;
                }
            } else {
                idle++;
            }
        }
    }
    (void)hdr_done;

    if (!hs_ok) {
        if (link.is_tls) esp_tls_conn_destroy(link.tls);
        else close(link.fd);
        if (strstr(s_ws_resp, " 401 ")) set_state_msg("PTY Auth 401 (Check Token)");
        else set_state_msg("PTY handshake failed");
        ESP_LOGW(TAG, "PTY handshake failed: %.80s", s_ws_resp);
        for (int i = 0; i < 30 && s_active && !s_reconnect_req; i++) vTaskDelay(pdMS_TO_TICKS(100));
        return;
    }

    s_connected = true;
    set_state_msg(is_tls ? "Zorin Cloud PTY" : "Zorin LAN PTY");
    char msg[112];
    snprintf(msg, sizeof(msg), "[Zorin PTY] Connected %.63s (%s)", s_target, is_tls ? "WSS" : "WS");
    push_sys_line(msg);
    ESP_LOGI(TAG, "%s", msg);

    while (s_active && !s_reconnect_req) {
        int tn = tx_pop(s_io_tx, IO_TX_CAP);
        if (tn > 0) {
            if (ws_send_frame(&link, 0x01, s_io_tx, (size_t)tn) < 0) break;
            s_tx_bytes += (uint32_t)tn;
        }

        uint8_t b0 = 0;
        int n0 = ws_read_some(&link, &b0, 1);
        if (n0 < 0) break;
        if (n0 == 0) continue;

        uint8_t b1 = 0;
        if (!ws_read_exact(&link, &b1, 1, 40)) break;

        uint8_t opcode = b0 & 0x0F;
        bool masked = (b1 & 0x80) != 0;
        uint64_t plen = b1 & 0x7F;
        if (plen == 126) {
            uint8_t ext[2];
            if (!ws_read_exact(&link, ext, 2, 40)) break;
            plen = ((uint64_t)ext[0] << 8) | ext[1];
        } else if (plen == 127) {
            uint8_t ext[8];
            if (!ws_read_exact(&link, ext, 8, 40)) break;
            plen = 0;
            for (int i = 0; i < 8; i++) plen = (plen << 8) | ext[i];
        }
        uint8_t mkey[4] = {0};
        if (masked && !ws_read_exact(&link, mkey, 4, 40)) break;

        if (opcode == 0x08) { // CLOSE
            break;
        }

        uint64_t rem = plen;
        uint64_t off = 0;
        bool io_err = false;
        while (rem > 0) {
            size_t chunk = rem > IO_RX_CAP ? IO_RX_CAP : (size_t)rem;
            if (!ws_read_exact(&link, s_io_rx, chunk, 60)) {
                io_err = true;
                break;
            }
            if (masked) {
                for (size_t i = 0; i < chunk; i++) s_io_rx[i] ^= mkey[(off + i) & 3];
            }
            if (opcode == 0x01 || opcode == 0x02 || opcode == 0x00) {
                ingest_bytes(s_io_rx, (int)chunk);
            } else if (opcode == 0x09 && off == 0) {
                // Respond to server PING with PONG
                ws_send_frame(&link, 0x0A, s_io_rx, chunk > 64 ? 64 : chunk);
            }
            rem -= chunk;
            off += chunk;
        }
        if (io_err) break;
    }

    if (link.is_tls) esp_tls_conn_destroy(link.tls);
    else close(link.fd);
    s_connected = false;
    set_state_msg("Disconnected");
}

static void remote_term_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (!s_active) {
            s_connected = false;
            set_state_msg("Idle (Headless)");
            vTaskDelay(pdMS_TO_TICKS(250));
            continue;
        }

        wifi_portal_status_t ws = {0};
        wifi_portal_get_status(&ws);
        if (!ws.sta_connected) {
            s_connected = false;
            set_state_msg("Waiting for Wi-Fi...");
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        s_reconnect_req = false;
        deck_config_t cfg;
        deck_config_get(&cfg);
        s_cur_mode = cfg.term_mode;

        if (cfg.term_mode == 0) {
            run_flasher_session(&cfg);
        } else {
            run_zorin_pty_session(&cfg);
        }

        vTaskDelay(pdMS_TO_TICKS(250));
    }
}

esp_err_t remote_term_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_lines = heap_caps_calloc(REMOTE_TERM_MAX_LINES, REMOTE_TERM_LINE_LEN,
                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_lines) {
        s_lines = calloc(REMOTE_TERM_MAX_LINES, REMOTE_TERM_LINE_LEN);
    }
    s_ws_req  = heap_caps_calloc(1, WS_REQ_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_ws_resp = heap_caps_calloc(1, WS_RESP_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_io_rx   = heap_caps_calloc(1, IO_RX_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_io_tx   = heap_caps_calloc(1, IO_TX_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    // 9216B stack so mbedTLS TLS 1.3 handshake + CRT bundle verify has generous headroom!
    xTaskCreatePinnedToCore(remote_term_task, "rem_term", 9216, NULL, 3, NULL, 0);
    return ESP_OK;
}

void remote_term_set_active(bool active)
{
    if (s_active == active) return;
    s_active = active;
    if (!active) {
        s_reconnect_req = true;
        tx_flush_queue();
    }
    s_ver++;
}

void remote_term_reconnect(void)
{
    s_reconnect_req = true;
    s_ver++;
}

void remote_term_clear(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_line_head = 0;
    s_line_count = 0;
    s_cur_pos = 0;
    s_cur_line[0] = '\0';
    s_ansi_state = 0;
    s_ver++;
    xSemaphoreGive(s_lock);
}

void remote_term_set_paused(bool paused)
{
    s_paused = paused;
    s_ver++;
}

bool remote_term_is_paused(void)
{
    return s_paused;
}

void remote_term_send_raw(const uint8_t *data, size_t len)
{
    if (!s_lock || !data || len == 0) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (size_t i = 0; i < len; i++) {
        int next = (s_tx_head + 1) % TX_QUEUE_CAP;
        if (next == s_tx_tail) break;
        s_tx_buf[s_tx_head] = data[i];
        s_tx_head = next;
    }
    xSemaphoreGive(s_lock);
}

void remote_term_send_line(const char *line)
{
    if (!line) return;
    size_t len = strlen(line);
    if (len > 0) remote_term_send_raw((const uint8_t *)line, len);
    const uint8_t cr = '\r';
    remote_term_send_raw(&cr, 1);
}

void remote_term_set_flasher_baud(uint32_t baud)
{
    s_pending_baud = baud;
}

uint32_t remote_term_get_version(void)
{
    return s_ver;
}

int remote_term_copy_recent_lines(char dst[][REMOTE_TERM_LINE_LEN], int max_lines)
{
    if (!s_lock || !s_lines || max_lines <= 0) return 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int has_cur = (s_cur_pos > 0) ? 1 : 0;
    int avail = s_line_count;
    int want_hist = max_lines - has_cur;
    if (want_hist < 0) want_hist = 0;
    int n = avail < want_hist ? avail : want_hist;
    int start = (s_line_head - n + REMOTE_TERM_MAX_LINES) % REMOTE_TERM_MAX_LINES;
    for (int i = 0; i < n; i++) {
        memcpy(dst[i], s_lines[(start + i) % REMOTE_TERM_MAX_LINES], REMOTE_TERM_LINE_LEN);
    }
    if (has_cur && n < max_lines) {
        snprintf(dst[n], REMOTE_TERM_LINE_LEN, "%s", s_cur_line);
        n++;
    }
    xSemaphoreGive(s_lock);
    return n;
}

void remote_term_get_status(remote_term_status_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->active = s_active;
    out->mode = s_cur_mode;
    out->connected = s_connected;
    out->rx_bytes = s_rx_bytes;
    out->tx_bytes = s_tx_bytes;
    out->flasher_baud = s_flasher_baud;
    if (s_lock) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        snprintf(out->target, sizeof(out->target), "%s", s_target);
        snprintf(out->state_msg, sizeof(out->state_msg), "%s", s_state_msg);
        xSemaphoreGive(s_lock);
    }
}
