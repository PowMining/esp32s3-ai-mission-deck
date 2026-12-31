#include "usb_uart_bridge.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mission_state.h"

static const char *TAG = "usb_uart";

#define VID_CP210X  0x10C4
#define VID_CH34X   0x1A86
#define VID_FTDI    0x0403
#define VID_PL2303  0x067B

static SemaphoreHandle_t s_lock = NULL;
static SemaphoreHandle_t s_ctrl_done = NULL;

// PSRAM line ring buffer for Mimo 720-S live terminal
static char (*s_lines)[UART_LOG_LINE_LEN] = NULL;
static int s_line_head = 0;
static int s_line_count = 0;
static char s_cur_line[UART_LOG_LINE_LEN];
static int s_cur_pos = 0;
static volatile bool s_paused = false;
static volatile uint32_t s_log_ver = 1;

// Active USB-UART device state
static usb_host_client_handle_t s_client = NULL;
static usb_device_handle_t s_dev = NULL;
static uart_chip_type_t s_chip = UART_CHIP_NONE;
static uint16_t s_vid = 0, s_pid = 0;
static uint8_t s_intf = 0, s_ep_in = 0, s_ep_out = 0;
static uint16_t s_mps = 64;
static uint32_t s_baud = 115200;
static uint32_t s_rx_bytes = 0, s_tx_bytes = 0;
static volatile bool s_ready = false;
static volatile bool s_need_init = false;
static volatile bool s_need_baud = false;

static usb_transfer_t *s_rx_xfer = NULL;
static usb_transfer_t *s_tx_xfer = NULL;
static usb_transfer_t *s_ctrl_xfer = NULL;

// TCP Serial Bridge (:2323)
static volatile int s_tcp_client = -1;

static const char *chip_name_str(uart_chip_type_t c)
{
    switch (c) {
    case UART_CHIP_CP210X:  return "CP210x";
    case UART_CHIP_CH34X:   return "CH34x";
    case UART_CHIP_FTDI:    return "FTDI";
    case UART_CHIP_PL2303:  return "PL2303";
    case UART_CHIP_CDC_ACM: return "USB-CDC";
    default:                return "None";
    }
}

static void ctrl_cb(usb_transfer_t *xfer)
{
    (void)xfer;
    if (s_ctrl_done) xSemaphoreGive(s_ctrl_done);
}

static esp_err_t send_ctrl(uint8_t bmReqType, uint8_t bReq, uint16_t wVal, uint16_t wIdx,
                           const uint8_t *data, uint16_t len)
{
    if (!s_dev || !s_ctrl_xfer || !s_client || len > 32) return ESP_ERR_INVALID_STATE;
    usb_setup_packet_t *s = (usb_setup_packet_t *)s_ctrl_xfer->data_buffer;
    s->bmRequestType = bmReqType;
    s->bRequest = bReq;
    s->wValue = wVal;
    s->wIndex = wIdx;
    s->wLength = len;
    if (data && len > 0) {
        memcpy(s_ctrl_xfer->data_buffer + sizeof(usb_setup_packet_t), data, len);
    }
    s_ctrl_xfer->device_handle = s_dev;
    s_ctrl_xfer->bEndpointAddress = 0x00;
    s_ctrl_xfer->num_bytes = sizeof(usb_setup_packet_t) + len;
    s_ctrl_xfer->callback = ctrl_cb;
    s_ctrl_xfer->timeout_ms = 500;

    xSemaphoreTake(s_ctrl_done, 0);
    esp_err_t err = usb_host_transfer_submit_control(s_client, s_ctrl_xfer);
    if (err == ESP_OK) {
        xSemaphoreTake(s_ctrl_done, pdMS_TO_TICKS(600));
    }
    return err;
}

static void configure_uart_chip(uint32_t baud)
{
    if (!s_dev) return;
    if (s_chip == UART_CHIP_CP210X) {
        send_ctrl(0x41, 0x00, 0x0001, s_intf, NULL, 0); // IFC_ENABLE
        uint8_t b[4] = {
            (uint8_t)(baud & 0xFF), (uint8_t)((baud >> 8) & 0xFF),
            (uint8_t)((baud >> 16) & 0xFF), (uint8_t)((baud >> 24) & 0xFF)
        };
        send_ctrl(0x41, 0x1E, 0x0000, s_intf, b, 4);    // SET_BAUDRATE
        send_ctrl(0x41, 0x03, 0x0800, s_intf, NULL, 0); // 8N1
        send_ctrl(0x41, 0x07, 0x0303, s_intf, NULL, 0); // DTR/RTS on
    } else if (s_chip == UART_CHIP_CH34X) {
        send_ctrl(0x40, 0xA1, 0x0000, 0x0000, NULL, 0); // SERIAL_INIT
        // CH340 baudrate divisor (standard 9600 / 57600 / 115200 / 460800 / 921600)
        uint16_t wval = 0x1312, widx = 0xCC03; // 115200 default
        if (baud == 9600)        { wval = 0x1312; widx = 0xB202; }
        else if (baud == 57600)  { wval = 0x1312; widx = 0x9803; }
        else if (baud == 460800) { wval = 0x1312; widx = 0xF306; }
        else if (baud == 921600) { wval = 0x1312; widx = 0xF307; }
        send_ctrl(0x40, 0x9A, wval, widx, NULL, 0);
        send_ctrl(0x40, 0x9A, 0x2518, 0x00C3, NULL, 0); // 8N1
        send_ctrl(0x40, 0xA4, 0xFF9F, 0x0000, NULL, 0); // DTR/RTS
    } else if (s_chip == UART_CHIP_FTDI) {
        send_ctrl(0x40, 0x00, 0x0000, s_intf + 1, NULL, 0); // Reset
        uint32_t div = 3000000 / (baud ? baud : 115200);
        send_ctrl(0x40, 0x03, (uint16_t)(div & 0x3FFF), s_intf + 1, NULL, 0);
        send_ctrl(0x40, 0x04, 0x0008, s_intf + 1, NULL, 0); // 8N1
    } else if (s_chip == UART_CHIP_PL2303) {
        // Linux kernel drivers/usb/serial/pl2303.c standard HX/HXA/HXD init sequence
        uint8_t dummy[1] = {0};
        send_ctrl(0xC0, 0x01, 0x8484, 0x0000, dummy, 1);
        send_ctrl(0x40, 0x01, 0x0404, 0x0000, NULL, 0);
        send_ctrl(0xC0, 0x01, 0x8484, 0x0000, dummy, 1);
        send_ctrl(0xC0, 0x01, 0x8383, 0x0000, dummy, 1);
        send_ctrl(0xC0, 0x01, 0x8484, 0x0000, dummy, 1);
        send_ctrl(0x40, 0x01, 0x0404, 0x0001, NULL, 0);
        send_ctrl(0xC0, 0x01, 0x8484, 0x0000, dummy, 1);
        send_ctrl(0xC0, 0x01, 0x8383, 0x0000, dummy, 1);
        send_ctrl(0x40, 0x01, 0x0000, 0x0001, NULL, 0);
        send_ctrl(0x40, 0x01, 0x0001, 0x0000, NULL, 0);
        send_ctrl(0x40, 0x01, 0x0002, 0x0044, NULL, 0);
        send_ctrl(0x40, 0x01, 0x0008, 0x0000, NULL, 0);
        send_ctrl(0x40, 0x01, 0x0009, 0x0000, NULL, 0);
        uint8_t lc[7] = {
            (uint8_t)(baud & 0xFF), (uint8_t)((baud >> 8) & 0xFF),
            (uint8_t)((baud >> 16) & 0xFF), (uint8_t)((baud >> 24) & 0xFF),
            0x00, 0x00, 0x08 // 1 stop, no parity, 8 data bits
        };
        send_ctrl(0x21, 0x20, 0x0000, 0x0000, lc, 7);   // SET_LINE_CODING
        send_ctrl(0x21, 0x22, 0x0003, 0x0000, NULL, 0); // DTR + RTS ON
    } else if (s_chip == UART_CHIP_CDC_ACM) {
        uint8_t lc[7] = {
            (uint8_t)(baud & 0xFF), (uint8_t)((baud >> 8) & 0xFF),
            (uint8_t)((baud >> 16) & 0xFF), (uint8_t)((baud >> 24) & 0xFF),
            0x00, 0x00, 0x08 // 1 stop, no parity, 8 data bits
        };
        send_ctrl(0x21, 0x20, 0x0000, 0, lc, 7);       // SET_LINE_CODING
        send_ctrl(0x21, 0x22, 0x0003, 0, NULL, 0);     // SET_CONTROL_LINE_STATE (DTR+RTS)
    }
    ESP_LOGI(TAG, "Configured %s at %lu bps", chip_name_str(s_chip), (unsigned long)baud);
}

static void push_line_locked(const char *line)
{
    if (!s_lines) return;
    snprintf(s_lines[s_line_head], UART_LOG_LINE_LEN, "%s", line);
    s_line_head = (s_line_head + 1) % UART_LOG_MAX_LINES;
    if (s_line_count < UART_LOG_MAX_LINES) s_line_count++;
    s_log_ver++;
}

static void ingest_rx_bytes(const uint8_t *buf, int len)
{
    if (len <= 0) return;
    // Strip FTDI 2-byte modem status header if present
    if (s_chip == UART_CHIP_FTDI) {
        if (len <= 2) return;
        buf += 2;
        len -= 2;
    }
    s_rx_bytes += (uint32_t)len;

    // Forward raw stream to connected TCP :2323 client (Zorin / Mac)
    int cli = s_tcp_client;
    if (cli >= 0) {
        send(cli, buf, (size_t)len, MSG_DONTWAIT);
    }

    if (s_paused || !s_lines) return;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool in_esc = false;
    for (int i = 0; i < len; i++) {
        uint8_t c = buf[i];
        if (c == 0x1B) { in_esc = true; continue; }
        if (in_esc) {
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) in_esc = false;
            continue;
        }
        if (c == '\r') continue;
        if (c == '\n') {
            s_cur_line[s_cur_pos] = '\0';
            if (s_cur_pos > 0) push_line_locked(s_cur_line);
            s_cur_pos = 0;
            s_cur_line[0] = '\0';
        } else if (c == 0x08 || c == 0x7F) {
            if (s_cur_pos > 0) {
                s_cur_pos--;
                s_cur_line[s_cur_pos] = '\0';
                s_log_ver++;
            }
        } else if (c >= 0x20 && c < 0x7F) {
            if (s_cur_pos < UART_LOG_LINE_LEN - 1) {
                s_cur_line[s_cur_pos++] = (char)c;
                s_cur_line[s_cur_pos] = '\0';
                s_log_ver++;
            } else {
                s_cur_line[s_cur_pos] = '\0';
                push_line_locked(s_cur_line);
                s_cur_pos = 0;
                s_cur_line[s_cur_pos++] = (char)c;
                s_cur_line[s_cur_pos] = '\0';
                s_log_ver++;
            }
        }
    }
    xSemaphoreGive(s_lock);
}

static void rx_in_cb(usb_transfer_t *xfer)
{
    if (!s_ready || !s_dev) return;
    if (xfer->status == USB_TRANSFER_STATUS_COMPLETED && xfer->actual_num_bytes > 0) {
        ingest_rx_bytes(xfer->data_buffer, xfer->actual_num_bytes);
    }
    if (s_ready && s_dev && xfer->status == USB_TRANSFER_STATUS_COMPLETED) {
        usb_host_transfer_submit(xfer);
    }
}

static void tx_out_cb(usb_transfer_t *xfer)
{
    (void)xfer;
}

static void usb_uart_tx(const uint8_t *data, size_t len)
{
    if (!s_ready || !s_dev || !s_tx_xfer || !s_ep_out || len == 0) return;
    if (len > 64) len = 64;
    memcpy(s_tx_xfer->data_buffer, data, len);
    s_tx_xfer->device_handle = s_dev;
    s_tx_xfer->bEndpointAddress = s_ep_out;
    s_tx_xfer->num_bytes = len;
    s_tx_xfer->callback = tx_out_cb;
    s_tx_xfer->timeout_ms = 500;
    if (usb_host_transfer_submit(s_tx_xfer) == ESP_OK) {
        s_tx_bytes += (uint32_t)len;
    }
}

void usb_uart_send_raw(const uint8_t *data, size_t len)
{
    if (!data || len == 0) return;
    size_t off = 0;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > 64) chunk = 64;
        usb_uart_tx(data + off, chunk);
        off += chunk;
        if (off < len) vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void usb_uart_send_line(const char *line)
{
    if (!line) return;
    size_t len = strlen(line);
    char echo[UART_LOG_LINE_LEN];
    snprintf(echo, sizeof(echo), "> %s", line);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    push_line_locked(echo);
    xSemaphoreGive(s_lock);

    if (!s_ready || !s_dev || !s_ep_out) return;
    char out[72];
    if (len > 60) len = 60;
    memcpy(out, line, len);
    out[len++] = '\r';
    out[len++] = '\n';
    usb_uart_tx((const uint8_t *)out, len);
}

static void uart_worker_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (s_need_init && s_dev) {
            s_need_init = false;
            configure_uart_chip(s_baud);
            s_ready = true;
            if (s_rx_xfer && s_dev && s_ep_in) {
                s_rx_xfer->device_handle = s_dev;
                s_rx_xfer->bEndpointAddress = s_ep_in;
                s_rx_xfer->num_bytes = s_mps < 64 ? 64 : s_mps;
                s_rx_xfer->callback = rx_in_cb;
                s_rx_xfer->timeout_ms = 0;
                usb_host_transfer_submit(s_rx_xfer);
            }
            char msg[96];
            snprintf(msg, sizeof(msg), "[UART] Connected %s (%04X:%04X) @ %lu bps",
                     chip_name_str(s_chip), s_vid, s_pid, (unsigned long)s_baud);
            mission_state_push_log(msg);
            xSemaphoreTake(s_lock, portMAX_DELAY);
            push_line_locked(msg);
            xSemaphoreGive(s_lock);
        }
        if (s_need_baud && s_ready && s_dev) {
            s_need_baud = false;
            configure_uart_chip(s_baud);
            char msg[64];
            snprintf(msg, sizeof(msg), "[UART] Baudrate -> %lu bps", (unsigned long)s_baud);
            xSemaphoreTake(s_lock, portMAX_DELAY);
            push_line_locked(msg);
            xSemaphoreGive(s_lock);
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

static void uart_tcp_server_task(void *arg)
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
    addr.sin_port = htons(UART_TCP_PORT);

    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(srv, 1) != 0) {
        close(srv);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "TCP Serial Bridge listening on port %d", UART_TCP_PORT);

    uint8_t buf[64];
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
        s_tcp_client = cli;
        ESP_LOGI(TAG, "TCP Serial client connected");

        for (;;) {
            int n = recv(cli, buf, sizeof(buf), 0);
            if (n <= 0) break;
            usb_uart_tx(buf, (size_t)n);
        }
        s_tcp_client = -1;
        close(cli);
        ESP_LOGI(TAG, "TCP Serial client disconnected");
    }
}

esp_err_t usb_uart_bridge_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_ctrl_done = xSemaphoreCreateBinary();
    s_lines = heap_caps_calloc(UART_LOG_MAX_LINES, UART_LOG_LINE_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_lines) {
        s_lines = calloc(UART_LOG_MAX_LINES, UART_LOG_LINE_LEN);
    }
    xTaskCreatePinnedToCore(uart_worker_task, "uart_wrk", 3072, NULL, 4, NULL, 1);
    xTaskCreatePinnedToCore(uart_tcp_server_task, "uart_tcp", 3072, NULL, 3, NULL, 0);
    return ESP_OK;
}

bool usb_uart_is_supported_device(const usb_device_desc_t *dd, const usb_config_desc_t *cfg,
                                  uart_chip_type_t *out_chip, uint8_t *out_intf,
                                  uint8_t *out_ep_in, uint8_t *out_ep_out, uint16_t *out_mps)
{
    if (!dd || !cfg) return false;
    uart_chip_type_t chip = UART_CHIP_NONE;
    if (dd->idVendor == VID_CP210X) chip = UART_CHIP_CP210X;
    else if (dd->idVendor == VID_CH34X) chip = UART_CHIP_CH34X;
    else if (dd->idVendor == VID_FTDI) chip = UART_CHIP_FTDI;
    else if (dd->idVendor == VID_PL2303) chip = UART_CHIP_PL2303;
    else if (dd->bDeviceClass == 0x02) chip = UART_CHIP_CDC_ACM;

    uint8_t cur_if = 0, best_if = 0, ep_in = 0, ep_out = 0;
    uint16_t mps = 64;
    bool found_cdc_data = false;

    int off = 0;
    const usb_standard_desc_t *d = (const usb_standard_desc_t *)cfg;
    while ((d = usb_parse_next_descriptor(d, cfg->wTotalLength, &off)) != NULL) {
        if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_INTERFACE) {
            const usb_intf_desc_t *intf = (const usb_intf_desc_t *)d;
            cur_if = intf->bInterfaceNumber;
            if (intf->bInterfaceClass == 0x0A) {
                found_cdc_data = true;
                if (chip == UART_CHIP_NONE) chip = UART_CHIP_CDC_ACM;
                ep_in = 0; ep_out = 0;
            }
        } else if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_ENDPOINT) {
            const usb_ep_desc_t *ep = (const usb_ep_desc_t *)d;
            if ((ep->bmAttributes & USB_BM_ATTRIBUTES_XFERTYPE_MASK) == USB_BM_ATTRIBUTES_XFER_BULK) {
                if (ep->bEndpointAddress & 0x80) {
                    if (!ep_in || found_cdc_data) {
                        ep_in = ep->bEndpointAddress;
                        mps = ep->wMaxPacketSize;
                        best_if = cur_if;
                    }
                } else {
                    if (!ep_out || found_cdc_data) {
                        ep_out = ep->bEndpointAddress;
                    }
                }
            }
        }
    }

    if (chip == UART_CHIP_NONE || !ep_in) return false;
    if (out_chip) *out_chip = chip;
    if (out_intf) *out_intf = best_if;
    if (out_ep_in) *out_ep_in = ep_in;
    if (out_ep_out) *out_ep_out = ep_out;
    if (out_mps) *out_mps = mps ? mps : 64;
    return true;
}

esp_err_t usb_uart_attach(usb_host_client_handle_t client, usb_device_handle_t dev,
                          uint16_t vid, uint16_t pid, uart_chip_type_t chip,
                          uint8_t intf, uint8_t ep_in, uint8_t ep_out, uint16_t mps)
{
    if (s_dev) return ESP_ERR_INVALID_STATE;
    esp_err_t err = usb_host_interface_claim(client, dev, intf, 0);
    if (err != ESP_OK) return err;

    s_client = client;
    s_dev = dev;
    s_vid = vid;
    s_pid = pid;
    s_chip = chip;
    s_intf = intf;
    s_ep_in = ep_in;
    s_ep_out = ep_out;
    s_mps = mps;
    s_rx_bytes = 0;
    s_tx_bytes = 0;

    if (!s_ctrl_xfer) usb_host_transfer_alloc(64, 0, &s_ctrl_xfer);
    if (!s_rx_xfer)   usb_host_transfer_alloc(mps < 64 ? 64 : mps, 0, &s_rx_xfer);
    if (!s_tx_xfer)   usb_host_transfer_alloc(64, 0, &s_tx_xfer);

    s_need_init = true;
    return ESP_OK;
}

void usb_uart_detach(usb_device_handle_t dev)
{
    if (!dev || dev != s_dev) return;
    s_ready = false;
    s_need_init = false;
    usb_host_interface_release(s_client, s_dev, s_intf);
    usb_host_device_close(s_client, s_dev);
    s_dev = NULL;
    s_chip = UART_CHIP_NONE;
    s_ep_in = 0;
    s_ep_out = 0;
    ESP_LOGW(TAG, "USB-UART detached");
}

bool usb_uart_owns_device(usb_device_handle_t dev)
{
    return (dev != NULL && dev == s_dev);
}

void usb_uart_set_baudrate(uint32_t baud)
{
    s_baud = baud;
    if (s_ready && s_dev) s_need_baud = true;
}

void usb_uart_clear_log(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_line_head = 0;
    s_line_count = 0;
    s_cur_pos = 0;
    s_log_ver++;
    xSemaphoreGive(s_lock);
}

void usb_uart_set_paused(bool paused)
{
    s_paused = paused;
    s_log_ver++;
}

bool usb_uart_is_paused(void)
{
    return s_paused;
}

uint32_t usb_uart_get_log_version(void)
{
    return s_log_ver;
}

int usb_uart_copy_recent_lines(char dst[][UART_LOG_LINE_LEN], int max_lines)
{
    if (!s_lock || !s_lines || max_lines <= 0) return 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    int has_cur = (s_cur_pos > 0) ? 1 : 0;
    int want = max_lines - has_cur;
    if (want < 0) want = 0;
    int n = s_line_count < want ? s_line_count : want;
    int start = (s_line_head - n + UART_LOG_MAX_LINES) % UART_LOG_MAX_LINES;
    for (int i = 0; i < n; i++) {
        memcpy(dst[i], s_lines[(start + i) % UART_LOG_MAX_LINES], UART_LOG_LINE_LEN);
    }
    if (has_cur && n < max_lines) {
        snprintf(dst[n], UART_LOG_LINE_LEN, "%s", s_cur_line);
        n++;
    }
    xSemaphoreGive(s_lock);
    return n;
}

void usb_uart_get_status(usb_uart_status_t *out)
{
    if (!out) return;
    out->connected = s_ready;
    out->chip = s_chip;
    out->vid = s_vid;
    out->pid = s_pid;
    out->baudrate = s_baud;
    out->rx_bytes = s_rx_bytes;
    out->tx_bytes = s_tx_bytes;
    out->tcp_client_connected = (s_tcp_client >= 0);
    snprintf(out->chip_name, sizeof(out->chip_name), "%s", chip_name_str(s_chip));
}
