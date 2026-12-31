// Universal USB-UART Host Bridge ported from esp32s3-wifi-flasher-box v1.5.0 (usb_vcp_host.c)
// Supports: CP210x, CH340/CH341 (exact Linux divisor), FTDI (per-MPS 2B status strip),
//           PL2303 (H/HX/HXA/HXD/TA/G), and USB CDC-ACM (Espressif 303A:*, CH343, CH9102, etc.)
#include "usb_uart_bridge.h"

#include <errno.h>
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

static const char *TAG = "usb_uart";

#define VID_CP210X  0x10C4
#define VID_CH34X   0x1A86
#define VID_FTDI    0x0403
#define VID_PL2303  0x067B

#define OUT_XFER_SIZE  1024
#define IN_XFER_SIZE   512
#define CTRL_XFER_SIZE (sizeof(usb_setup_packet_t) + 64)

static SemaphoreHandle_t s_lock = NULL;
static SemaphoreHandle_t s_ctrl_mutex = NULL;
static SemaphoreHandle_t s_ctrl_sem = NULL;
static SemaphoreHandle_t s_out_mutex = NULL;
static SemaphoreHandle_t s_out_sem = NULL;

// 32 KB continuous PSRAM monitor ring buffer (exact Flasher Box v1.5.0 design)
static char *s_mon_ring = NULL;
static size_t s_mon_head = 0;
static size_t s_mon_len = 0;
static uint32_t s_mon_seq = 1;
static int s_ansi_st = 0;
static volatile bool s_paused = false;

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
static volatile bool s_gone = false;
static volatile bool s_need_init = false;
static volatile bool s_ctrl_done = false;
static volatile bool s_out_done = false;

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

static void mon_push_bytes(const uint8_t *buf, size_t len)
{
    if (!len || !s_mon_ring || !s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    for (size_t i = 0; i < len; i++) {
        uint8_t c = buf[i];
        // Cleanly strip ANSI CSI/OSC escape sequences so Web terminal stays readable
        if (s_ansi_st == 0) {
            if (c == 0x1B) { s_ansi_st = 1; continue; }
        } else if (s_ansi_st == 1) {
            if (c == '[') { s_ansi_st = 2; continue; }
            if (c == ']') { s_ansi_st = 3; continue; }
            s_ansi_st = 0;
            continue;
        } else if (s_ansi_st == 2) {
            if (c >= 0x40 && c <= 0x7E) s_ansi_st = 0;
            continue;
        } else if (s_ansi_st == 3) {
            if (c == 0x07 || c == '\\') s_ansi_st = 0;
            continue;
        }

        if (c == '\r') continue;
        if (c < 0x20 && c != '\n' && c != '\t') continue;
        if (c == 0x7F) continue;

        s_mon_ring[s_mon_head] = (char)c;
        s_mon_head = (s_mon_head + 1) % UART_MON_RING_SIZE;
        if (s_mon_len < UART_MON_RING_SIZE) s_mon_len++;
        s_mon_seq++;
    }
    xSemaphoreGive(s_lock);
}

static void mon_push_str(const char *s)
{
    if (!s) return;
    mon_push_bytes((const uint8_t *)s, strlen(s));
}

static void ctrl_cb(usb_transfer_t *xfer)
{
    (void)xfer;
    s_ctrl_done = true;
    if (s_ctrl_sem) xSemaphoreGive(s_ctrl_sem);
}

static void tx_out_cb(usb_transfer_t *xfer)
{
    (void)xfer;
    s_out_done = true;
    if (s_out_sem) xSemaphoreGive(s_out_sem);
}

static esp_err_t ctrl_request(uint8_t bmReqType, uint8_t bReq, uint16_t wVal, uint16_t wIdx,
                              uint16_t wLen, const uint8_t *tx_data)
{
    if (!s_ctrl_mutex || wLen > 64) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_ctrl_mutex, portMAX_DELAY);
    if (!s_dev || s_gone || !s_ctrl_xfer || !s_client) {
        xSemaphoreGive(s_ctrl_mutex);
        return ESP_ERR_INVALID_STATE;
    }

    usb_setup_packet_t *s = (usb_setup_packet_t *)s_ctrl_xfer->data_buffer;
    s->bmRequestType = bmReqType;
    s->bRequest = bReq;
    s->wValue = wVal;
    s->wIndex = wIdx;
    s->wLength = wLen;
    if (!(bmReqType & 0x80) && wLen > 0 && tx_data) {
        memcpy(s_ctrl_xfer->data_buffer + sizeof(usb_setup_packet_t), tx_data, wLen);
    }

    s_ctrl_xfer->device_handle = s_dev;
    s_ctrl_xfer->bEndpointAddress = 0x00;
    s_ctrl_xfer->num_bytes = sizeof(usb_setup_packet_t) + wLen;
    s_ctrl_xfer->callback = ctrl_cb;
    s_ctrl_xfer->timeout_ms = 1000;
    s_ctrl_done = false;
    xSemaphoreTake(s_ctrl_sem, 0);

    esp_err_t err = usb_host_transfer_submit_control(s_client, s_ctrl_xfer);
    if (err == ESP_OK) {
        if (xSemaphoreTake(s_ctrl_sem, pdMS_TO_TICKS(1200)) != pdTRUE) {
            err = ESP_ERR_TIMEOUT;
        } else if (s_ctrl_xfer->status != USB_TRANSFER_STATUS_COMPLETED) {
            err = ESP_FAIL;
        }
    }
    xSemaphoreGive(s_ctrl_mutex);
    return err;
}

esp_err_t usb_uart_set_baudrate(uint32_t baud)
{
    if (baud == 0) return ESP_ERR_INVALID_ARG;
    s_baud = baud;
    if (!s_dev || s_gone) return ESP_OK;

    esp_err_t err = ESP_ERR_NOT_SUPPORTED;
    switch (s_chip) {
    case UART_CHIP_CDC_ACM:
    case UART_CHIP_PL2303: {
        uint8_t lc[7] = {
            (uint8_t)(baud & 0xFF), (uint8_t)((baud >> 8) & 0xFF),
            (uint8_t)((baud >> 16) & 0xFF), (uint8_t)((baud >> 24) & 0xFF),
            0, 0, 8 // 1 stop, no parity, 8 data bits
        };
        err = ctrl_request(0x21, 0x20, 0x0000, (s_chip == UART_CHIP_PL2303) ? 0 : s_intf, sizeof(lc), lc);
        break;
    }
    case UART_CHIP_CH34X: {
        // Exact Linux ch341_get_divisor() formula (from Flasher Box v1.5.0)
        uint32_t a;
        uint8_t b;
        if (baud == 921600) {
            a = 0xF3; b = 0x87;
        } else if (baud >= 23529) {
            a = 256u - (6000000u + baud / 2u) / baud;
            b = 0x83;
        } else {
            a = 256u - (750000u + baud / 2u) / baud;
            b = 0x82;
        }
        uint16_t wIdx = (uint16_t)(((a & 0xFFu) << 8) | b);
        err = ctrl_request(0x40, 0x9A, 0x1312, wIdx, 0, NULL);
        if (err == ESP_OK) ctrl_request(0x40, 0x9A, 0x0F2C, 0x0008, 0, NULL);
        break;
    }
    case UART_CHIP_CP210X: {
        uint8_t b[4] = {
            (uint8_t)(baud & 0xFF), (uint8_t)((baud >> 8) & 0xFF),
            (uint8_t)((baud >> 16) & 0xFF), (uint8_t)((baud >> 24) & 0xFF),
        };
        err = ctrl_request(0x41, 0x1E, 0x0000, s_intf, sizeof(b), b);
        break;
    }
    case UART_CHIP_FTDI: {
        uint16_t val = (uint16_t)(3000000u / baud);
        if (baud == 115200) val = 0x001A;
        else if (baud == 230400) val = 0x000D;
        else if (baud == 460800) val = 0x4006;
        else if (baud == 921600) val = 0x8003;
        err = ctrl_request(0x40, 0x03, val, (uint16_t)(s_intf + 1u), 0, NULL);
        break;
    }
    default:
        break;
    }
    ESP_LOGI(TAG, "Set %s baud=%lu -> %s", chip_name_str(s_chip), (unsigned long)baud, esp_err_to_name(err));
    char msg[64];
    snprintf(msg, sizeof(msg), "\n[UART] Baudrate -> %lu bps\n", (unsigned long)baud);
    mon_push_str(msg);
    return err;
}

esp_err_t usb_uart_set_dtr_rts(bool dtr, bool rts)
{
    if (!s_dev || s_gone) return ESP_ERR_INVALID_STATE;
    switch (s_chip) {
    case UART_CHIP_CDC_ACM:
    case UART_CHIP_PL2303: {
        uint16_t val = (uint16_t)((dtr ? 0x01u : 0) | (rts ? 0x02u : 0));
        return ctrl_request(0x21, 0x22, val, (s_chip == UART_CHIP_PL2303) ? 0 : s_intf, 0, NULL);
    }
    case UART_CHIP_CH34X: {
        uint16_t val = (uint16_t)((~(uint8_t)((dtr ? (1u << 5) : 0) | (rts ? (1u << 6) : 0))) & 0xFFu);
        return ctrl_request(0x40, 0xA4, val, 0, 0, NULL);
    }
    case UART_CHIP_CP210X: {
        uint16_t val = (uint16_t)(0x0300u | (dtr ? 0x01u : 0) | (rts ? 0x02u : 0));
        return ctrl_request(0x41, 0x07, val, s_intf, 0, NULL);
    }
    case UART_CHIP_FTDI: {
        uint16_t val = (uint16_t)(0x0300u | (dtr ? 0x01u : 0) | (rts ? 0x02u : 0));
        return ctrl_request(0x40, 0x01, val, (uint16_t)(s_intf + 1u), 0, NULL);
    }
    default:
        return ESP_ERR_NOT_SUPPORTED;
    }
}

static void init_uart_chip(void)
{
    if (!s_dev || s_gone) return;
    switch (s_chip) {
    case UART_CHIP_CP210X:
        ctrl_request(0x41, 0x00, 0x0001, s_intf, 0, NULL); // IFC_ENABLE
        ctrl_request(0x41, 0x03, 0x0800, s_intf, 0, NULL); // 8N1
        break;
    case UART_CHIP_CH34X:
        ctrl_request(0x40, 0xA1, 0x0000, 0x0000, 0, NULL);
        ctrl_request(0x40, 0x9A, 0x2518, 0x00C3, 0, NULL);
        break;
    case UART_CHIP_FTDI:
        ctrl_request(0x40, 0x00, 0x0000, (uint16_t)(s_intf + 1u), 0, NULL); // RESET
        ctrl_request(0x40, 0x04, 0x0008, (uint16_t)(s_intf + 1u), 0, NULL); // 8N1
        break;
    case UART_CHIP_PL2303:
        // Proven Flasher Box v1.5.0 PL2303 init (compatible with H/HX/HXA/HXD/TA/G)
        ctrl_request(0x40, 0x01, 0x0000, 0x0000, 0, NULL);
        ctrl_request(0x40, 0x01, 0x0001, 0x0000, 0, NULL);
        ctrl_request(0x40, 0x01, 0x0002, 0x0044, 0, NULL);
        break;
    case UART_CHIP_CDC_ACM:
    default:
        break;
    }
    usb_uart_set_baudrate(s_baud);
    usb_uart_set_dtr_rts(true, true);
}

static void ingest_rx_bytes(const uint8_t *buf, size_t len)
{
    if (len == 0) return;
    s_rx_bytes += (uint32_t)len;

    // Forward raw stream to connected TCP :2323 client (Mac / Zorin / PuTTY Raw)
    int cli = s_tcp_client;
    if (cli >= 0) {
        send(cli, buf, len, MSG_DONTWAIT);
    }

    if (!s_paused) {
        mon_push_bytes(buf, len);
    }
}

static void rx_in_cb(usb_transfer_t *xfer)
{
    if (!s_ready || !s_dev || s_gone) return;
    if (xfer->status == USB_TRANSFER_STATUS_COMPLETED && xfer->actual_num_bytes > 0) {
        const uint8_t *buf = xfer->data_buffer;
        size_t got = (size_t)xfer->actual_num_bytes;
        if (s_chip == UART_CHIP_FTDI) {
            // FTDI prepends 2 modem-status bytes per MPS (64B) packet
            size_t mps = s_mps ? s_mps : 64;
            for (size_t off = 0; off < got; off += mps) {
                size_t chunk = (got - off) < mps ? (got - off) : mps;
                if (chunk > 2) ingest_rx_bytes(buf + off + 2, chunk - 2);
            }
        } else {
            ingest_rx_bytes(buf, got);
        }
    }
    if (s_ready && s_dev && !s_gone && xfer->status == USB_TRANSFER_STATUS_COMPLETED) {
        usb_host_transfer_submit(xfer);
    }
}

// Synchronous Bulk OUT write (ported from Flasher Box v1.5.0 — zero dropped bytes!)
esp_err_t usb_uart_write_sync(const uint8_t *data, size_t len, uint32_t timeout_ms)
{
    if (!data || len == 0) return ESP_OK;
    if (!s_out_mutex) return ESP_ERR_INVALID_STATE;
    xSemaphoreTake(s_out_mutex, portMAX_DELAY);
    if (!s_ready || !s_dev || s_gone || !s_tx_xfer || !s_ep_out) {
        xSemaphoreGive(s_out_mutex);
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = ESP_OK;
    size_t off = 0;
    while (off < len && err == ESP_OK) {
        if (!s_ready || !s_dev || s_gone) { err = ESP_ERR_INVALID_STATE; break; }
        size_t chunk = len - off;
        if (chunk > OUT_XFER_SIZE) chunk = OUT_XFER_SIZE;
        memcpy(s_tx_xfer->data_buffer, data + off, chunk);
        s_tx_xfer->device_handle = s_dev;
        s_tx_xfer->bEndpointAddress = s_ep_out;
        s_tx_xfer->num_bytes = chunk;
        s_tx_xfer->callback = tx_out_cb;
        s_tx_xfer->timeout_ms = timeout_ms;
        s_out_done = false;
        xSemaphoreTake(s_out_sem, 0);

        err = usb_host_transfer_submit(s_tx_xfer);
        if (err == ESP_OK) {
            if (xSemaphoreTake(s_out_sem, pdMS_TO_TICKS(timeout_ms + 200)) != pdTRUE) {
                err = ESP_ERR_TIMEOUT;
            } else if (s_tx_xfer->status != USB_TRANSFER_STATUS_COMPLETED) {
                err = ESP_FAIL;
            } else {
                s_tx_bytes += (uint32_t)chunk;
            }
        }
        off += chunk;
    }
    xSemaphoreGive(s_out_mutex);
    return err;
}

void usb_uart_send_raw(const uint8_t *data, size_t len)
{
    usb_uart_write_sync(data, len, 1000);
}

void usb_uart_send_line(const char *line)
{
    if (!line) return;
    size_t len = strlen(line);
    if (len > 0) usb_uart_write_sync((const uint8_t *)line, len, 1500);
    usb_uart_write_sync((const uint8_t *)"\r\n", 2, 1000);
}

static void uart_worker_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (s_need_init && s_dev && !s_gone) {
            s_need_init = false;
            init_uart_chip();
            s_ready = true;
            if (s_rx_xfer && s_dev && s_ep_in && !s_gone) {
                size_t xlen = s_mps ? s_mps : 64;
                if (xlen > IN_XFER_SIZE) xlen = IN_XFER_SIZE;
                s_rx_xfer->device_handle = s_dev;
                s_rx_xfer->bEndpointAddress = s_ep_in;
                s_rx_xfer->num_bytes = xlen;
                s_rx_xfer->callback = rx_in_cb;
                s_rx_xfer->timeout_ms = 0;
                usb_host_transfer_submit(s_rx_xfer);
            }
            char msg[96];
            snprintf(msg, sizeof(msg), "[UART] Connected %s (%04X:%04X) @ %lu bps\n",
                     chip_name_str(s_chip), s_vid, s_pid, (unsigned long)s_baud);
            mission_state_push_log(msg);
            mon_push_str(msg);
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

static void uart_tcp_server_task(void *arg)
{
    (void)arg;
    int srv = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (srv < 0) { vTaskDelete(NULL); return; }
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

    uint8_t buf[256];
    for (;;) {
        struct sockaddr_in caddr;
        socklen_t clen = sizeof(caddr);
        int cli = accept(srv, (struct sockaddr *)&caddr, &clen);
        if (cli < 0) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
        int nodelay = 1;
        setsockopt(cli, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
        s_tcp_client = cli;
        ESP_LOGI(TAG, "TCP Serial client connected");
        for (;;) {
            int n = recv(cli, buf, sizeof(buf), 0);
            if (n <= 0) break;
            usb_uart_write_sync(buf, (size_t)n, 1000);
        }
        s_tcp_client = -1;
        close(cli);
        ESP_LOGI(TAG, "TCP Serial client disconnected");
    }
}

esp_err_t usb_uart_bridge_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_ctrl_mutex = xSemaphoreCreateMutex();
    s_ctrl_sem = xSemaphoreCreateBinary();
    s_out_mutex = xSemaphoreCreateMutex();
    s_out_sem = xSemaphoreCreateBinary();
    s_mon_ring = heap_caps_calloc(1, UART_MON_RING_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_mon_ring) s_mon_ring = calloc(1, UART_MON_RING_SIZE);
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
                        mps = ep->wMaxPacketSize & 0x07FF;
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
    s_gone = false;
    s_vid = vid;
    s_pid = pid;
    s_chip = chip;
    s_intf = intf;
    s_ep_in = ep_in;
    s_ep_out = ep_out;
    s_mps = mps ? mps : 64;
    s_rx_bytes = 0;
    s_tx_bytes = 0;

    if (!s_ctrl_xfer) usb_host_transfer_alloc(CTRL_XFER_SIZE, 0, &s_ctrl_xfer);
    if (!s_rx_xfer)   usb_host_transfer_alloc(IN_XFER_SIZE, 0, &s_rx_xfer);
    if (!s_tx_xfer)   usb_host_transfer_alloc(OUT_XFER_SIZE, 0, &s_tx_xfer);

    s_need_init = true;
    return ESP_OK;
}

void usb_uart_detach(usb_device_handle_t dev)
{
    if (!dev || dev != s_dev) return;
    s_gone = true;
    s_ready = false;
    s_need_init = false;
    usb_host_interface_release(s_client, s_dev, s_intf);
    usb_host_device_close(s_client, s_dev);
    s_dev = NULL;
    s_chip = UART_CHIP_NONE;
    s_ep_in = 0;
    s_ep_out = 0;
    mon_push_str("\n[UART] Device disconnected\n");
    ESP_LOGW(TAG, "USB-UART detached");
}

bool usb_uart_owns_device(usb_device_handle_t dev)
{
    return (dev != NULL && dev == s_dev);
}

void usb_uart_clear_log(void)
{
    if (!s_lock) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_mon_head = 0;
    s_mon_len = 0;
    s_ansi_st = 0;
    s_mon_seq++;
    xSemaphoreGive(s_lock);
}

void usb_uart_set_paused(bool paused)
{
    s_paused = paused;
    s_mon_seq++;
}

bool usb_uart_is_paused(void)
{
    return s_paused;
}

uint32_t usb_uart_get_log_version(void)
{
    return s_mon_seq;
}

size_t usb_uart_get_monitor_log(char *out, size_t max_len, uint32_t *seq_out)
{
    if (!out || max_len == 0) return 0;
    out[0] = '\0';
    if (!s_lock || !s_mon_ring) return 0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (seq_out) *seq_out = s_mon_seq;
    size_t n = s_mon_len;
    if (n >= max_len) n = max_len - 1;
    size_t start = (s_mon_head + UART_MON_RING_SIZE - n) % UART_MON_RING_SIZE;
    size_t first = UART_MON_RING_SIZE - start;
    if (first > n) first = n;
    memcpy(out, s_mon_ring + start, first);
    if (n > first) memcpy(out + first, s_mon_ring, n - first);
    out[n] = '\0';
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
