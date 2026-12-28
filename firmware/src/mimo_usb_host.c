#include "mimo_usb_host.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "deck_config.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mission_state.h"
#include "ui_cockpit.h"
#include "ui_framebuffer.h"
#include "usb/usb_host.h"
#include "usb_uart_bridge.h"
#include "usbip_server.h"

static const char *TAG = "mimo_usb";

#define VID_DISPLAYLINK  0x17E9
#define VID_E2I_TOUCH    0x1AC7   // Real Mimo 720-S: e2i Technology, Inc. USB Touchpanel (1ac7:0001)
#define VID_EGALAX       0x0EEF   // Fallback for eGalax-based Mimo variants
#define DL_BULK_BUF_SZ   8192

// Resistive touch filter parameters (calibrated & latency-tuned on real Mimo 720-S e2i 1ac7:0001)
#define TCH_PRESS_CONFIRM_MS     20
#define TCH_PRESS_MIN_SAMPLES     2
#define TCH_RELEASE_DEBOUNCE_MS  45
#define TCH_MAX_JUMP_PX          70.0f
#define TCH_EMA_ALPHA            0.55f
#define TCH_ACTION_COOLDOWN_MS  160

typedef struct {
    int x;
    int y;
} touch_pt_t;

typedef enum {
    TCH_TYPE_NONE = 0,
    TCH_TYPE_E2I,      // 1ac7:0001 (6-byte packet, 0..32767)
    TCH_TYPE_EGALAX    // 0eef:*    (5-byte packet, 0..2047)
} touch_hw_type_t;

typedef struct {
    bool in_contact;
    bool confirmed;
    int64_t first_down_ms;
    int64_t last_seen_ms;
    int64_t last_fired_ms;
    int sample_count;
    float ema_x;
    float ema_y;
} touch_filter_t;

// DisplayLink DL-1x5 standard channel key (public udlfb / libdlo handshake)
static const uint8_t DL_STD_KEY[16] = {
    0x57, 0xCD, 0xDC, 0xA7, 0x1C, 0x88, 0x5E, 0x15,
    0x60, 0xFE, 0xC6, 0x97, 0x16, 0x3D, 0x47, 0xF2
};

// Exact Linux kernel udlfb LFSR16 encoder for DisplayLink DL-120/DL-125 timing registers
static uint16_t dl_lfsr16(uint16_t actual_count)
{
    uint32_t lv = 0xFFFF;
    while (actual_count--) {
        lv = ((lv << 1) | (((lv >> 15) ^ (lv >> 4) ^ (lv >> 2) ^ (lv >> 1)) & 1)) & 0xFFFF;
    }
    return (uint16_t)lv;
}

static size_t dl_wr_reg(uint8_t *buf, size_t pos, uint8_t reg, uint8_t val)
{
    buf[pos++] = 0xAF;
    buf[pos++] = 0x20;
    buf[pos++] = reg;
    buf[pos++] = val;
    return pos;
}

static size_t dl_wr_reg16_be(uint8_t *buf, size_t pos, uint8_t reg, uint16_t val)
{
    pos = dl_wr_reg(buf, pos, reg, (uint8_t)(val >> 8));
    pos = dl_wr_reg(buf, pos, (uint8_t)(reg + 1), (uint8_t)(val & 0xFF));
    return pos;
}

static size_t dl_wr_reg16_le(uint8_t *buf, size_t pos, uint8_t reg, uint16_t val)
{
    pos = dl_wr_reg(buf, pos, reg, (uint8_t)(val & 0xFF));
    pos = dl_wr_reg(buf, pos, (uint8_t)(reg + 1), (uint8_t)(val >> 8));
    return pos;
}

// Fast zero-overflow RGB565 software brightness scaling (10..100%)
static inline uint16_t scale_rgb565(uint16_t px, uint8_t pct)
{
    if (pct >= 100 || px == 0) return px;
    uint32_t r = ((px >> 11) & 0x1F) * pct / 100;
    uint32_t g = ((px >> 5) & 0x3F) * pct / 100;
    uint32_t b = (px & 0x1F) * pct / 100;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static usb_host_client_handle_t s_client = NULL;
static SemaphoreHandle_t s_tx_lock = NULL;
static SemaphoreHandle_t s_xfer_done = NULL;
static QueueHandle_t s_touch_q = NULL;
static volatile TaskHandle_t s_ui_task = NULL;

// DisplayLink device state
static usb_device_handle_t s_dl_dev = NULL;
static uint8_t s_dl_addr = 0;
static uint8_t s_dl_ep_out = 0;
static uint16_t s_dl_pid = 0;
static usb_transfer_t *s_dl_bulk_xfer = NULL;
static usb_transfer_t *s_dl_ctrl_xfer = NULL;
static volatile bool s_dl_need_init = false;
static volatile bool s_dl_ready = false;
static volatile bool s_dl_blanked = false;
static int s_dl_init_retries = 0;
static uint8_t s_last_bright = 100;
static uint32_t s_frames_sent = 0;

// Touchscreen device state (e2i 1ac7:0001 primary, eGalax 0eef:* fallback)
static usb_device_handle_t s_tch_dev = NULL;
static uint8_t s_tch_addr = 0;
static uint8_t s_tch_ep_in = 0;
static uint16_t s_tch_mps = 8;
static uint16_t s_tch_pid = 0;
static touch_hw_type_t s_tch_type = TCH_TYPE_NONE;
static usb_transfer_t *s_tch_xfer = NULL;
static usb_transfer_t *s_tch_ctrl_xfer = NULL;
static volatile bool s_tch_need_init = false;
static volatile bool s_tch_ready = false;
static volatile bool s_tch_xfer_inflight = false;
static volatile bool s_tch_need_resubmit = false;
static volatile bool s_tch_need_clear_halt = false;
static uint32_t s_touch_events = 0;
static touch_filter_t s_tf = {0};

static void sync_xfer_cb(usb_transfer_t *xfer)
{
    (void)xfer;
    if (s_xfer_done) xSemaphoreGive(s_xfer_done);
}

static esp_err_t dl_send_bulk(const uint8_t *data, size_t len)
{
    if (!s_dl_dev || !s_dl_bulk_xfer || !s_dl_ep_out || len == 0 || len > DL_BULK_BUF_SZ) {
        return ESP_ERR_INVALID_STATE;
    }
    memcpy(s_dl_bulk_xfer->data_buffer, data, len);
    s_dl_bulk_xfer->num_bytes = len;
    s_dl_bulk_xfer->device_handle = s_dl_dev;
    s_dl_bulk_xfer->bEndpointAddress = s_dl_ep_out;
    s_dl_bulk_xfer->callback = sync_xfer_cb;
    s_dl_bulk_xfer->timeout_ms = 1000;

    xSemaphoreTake(s_xfer_done, 0);
    esp_err_t err = usb_host_transfer_submit(s_dl_bulk_xfer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "dl_send_bulk submit err=%s len=%u ep=0x%02X", esp_err_to_name(err), (unsigned)len, s_dl_ep_out);
        return err;
    }
    if (xSemaphoreTake(s_xfer_done, pdMS_TO_TICKS(1200)) != pdTRUE) {
        ESP_LOGE(TAG, "dl_send_bulk timeout len=%u", (unsigned)len);
        return ESP_ERR_TIMEOUT;
    }
    if (s_dl_bulk_xfer->status != USB_TRANSFER_STATUS_COMPLETED) {
        ESP_LOGE(TAG, "dl_send_bulk xfer status=%d actual=%d", (int)s_dl_bulk_xfer->status, s_dl_bulk_xfer->actual_num_bytes);
        return ESP_FAIL;
    }
    return ESP_OK;
}

static void dl_probe_edid_header(void)
{
    if (!s_dl_dev || !s_dl_ctrl_xfer) return;
    uint8_t edid8[8] = {0};
    for (int i = 0; i < 8; i++) {
        usb_setup_packet_t *setup = (usb_setup_packet_t *)s_dl_ctrl_xfer->data_buffer;
        setup->bmRequestType = 0xC0;
        setup->bRequest = 0x02;
        setup->wValue = (uint16_t)(i << 8);
        setup->wIndex = 0x00A1;
        setup->wLength = 2;

        s_dl_ctrl_xfer->device_handle = s_dl_dev;
        s_dl_ctrl_xfer->bEndpointAddress = 0x00;
        s_dl_ctrl_xfer->num_bytes = sizeof(usb_setup_packet_t) + 2;
        s_dl_ctrl_xfer->callback = sync_xfer_cb;
        s_dl_ctrl_xfer->timeout_ms = 400;

        xSemaphoreTake(s_xfer_done, 0);
        if (usb_host_transfer_submit_control(s_client, s_dl_ctrl_xfer) == ESP_OK &&
            xSemaphoreTake(s_xfer_done, pdMS_TO_TICKS(500)) == pdTRUE &&
            s_dl_ctrl_xfer->status == USB_TRANSFER_STATUS_COMPLETED &&
            s_dl_ctrl_xfer->actual_num_bytes >= (int)(sizeof(usb_setup_packet_t) + 2)) {
            edid8[i] = s_dl_ctrl_xfer->data_buffer[sizeof(usb_setup_packet_t) + 1];
        } else {
            return;
        }
    }
    if (edid8[0] == 0x00 && edid8[1] == 0xFF && edid8[2] == 0xFF && edid8[7] == 0x00) {
        ESP_LOGI(TAG, "DisplayLink EDID header verified (NAV MIMO 800x480@61.88Hz)");
        mission_state_push_log("[USB] DisplayLink EDID verified (800x480@61.88Hz)");
    }
}

static esp_err_t dl_send_modeset(void)
{
    // Program EXACT Linux kernel drivers/gpu/drm/udl/udl_modeset.c sequence
    // for Mimo 720-S (17e9:401a, NAV MIMO 7094766) EDID timing:
    // 800x480 @ 61.881 Hz: 33.00 MHz, HSync=128, HBack=88, HFront=40 (HTotal=1056)
    //                      VSync=3,   VBack=21, VFront=1  (VTotal=505)
    uint8_t cmd[256];
    size_t pos = 0;
    const uint16_t hdisplay = 800, vdisplay = 480;
    const uint16_t hsync_start = 800 + 40;      // 840
    const uint16_t hsync_end   = 840 + 128;     // 968
    const uint16_t htotal      = 968 + 88;      // 1056
    const uint16_t vsync_start = 480 + 1;       // 481
    const uint16_t vsync_end   = 481 + 3;       // 484
    const uint16_t vtotal      = 484 + 21;      // 505

    const uint16_t reg01 = htotal - hsync_start;         // 216
    const uint16_t reg03 = reg01 + hdisplay;             // 1016
    const uint16_t reg05 = vtotal - vsync_start;         // 24
    const uint16_t reg07 = reg05 + vdisplay;             // 504
    const uint16_t reg09 = htotal - 1;                   // 1055
    const uint16_t reg0b = 1;                            // libdlo hardcodes hsync start = 1
    const uint16_t reg0d = hsync_end - hsync_start + 1;  // 129
    const uint16_t reg0f = hdisplay;                     // 800
    const uint16_t reg11 = vtotal;                       // 505 (exact udl_modeset.c)
    const uint16_t reg13 = 0;                            // libdlo hardcodes vsync start = 0
    const uint16_t reg15 = vsync_end - vsync_start;      // 3   (exact udl_modeset.c)
    const uint16_t reg17 = vdisplay;                     // 480
    const uint16_t reg1b = 33000 / 5;                    // 6600 (33.00 MHz / 5 kHz)
    const uint32_t base8 = (uint32_t)2 * hdisplay * vdisplay; // 0x0BB800

    pos = dl_wr_reg(cmd, pos, 0xFF, 0x00);               // UDL_VIDREG_LOCK
    pos = dl_wr_reg(cmd, pos, 0x00, 0x00);               // UDL_COLORDEPTH_16BPP
    pos = dl_wr_reg(cmd, pos, 0x20, 0x00);               // Base16 = 0x000000
    pos = dl_wr_reg(cmd, pos, 0x21, 0x00);
    pos = dl_wr_reg(cmd, pos, 0x22, 0x00);
    pos = dl_wr_reg(cmd, pos, 0x26, (uint8_t)((base8 >> 16) & 0xFF)); // Base8 = 0x0BB800
    pos = dl_wr_reg(cmd, pos, 0x27, (uint8_t)((base8 >> 8) & 0xFF));
    pos = dl_wr_reg(cmd, pos, 0x28, (uint8_t)(base8 & 0xFF));
    pos = dl_wr_reg16_be(cmd, pos, 0x01, dl_lfsr16(reg01));
    pos = dl_wr_reg16_be(cmd, pos, 0x03, dl_lfsr16(reg03));
    pos = dl_wr_reg16_be(cmd, pos, 0x05, dl_lfsr16(reg05));
    pos = dl_wr_reg16_be(cmd, pos, 0x07, dl_lfsr16(reg07));
    pos = dl_wr_reg16_be(cmd, pos, 0x09, dl_lfsr16(reg09));
    pos = dl_wr_reg16_be(cmd, pos, 0x0B, dl_lfsr16(reg0b));
    pos = dl_wr_reg16_be(cmd, pos, 0x0D, dl_lfsr16(reg0d));
    pos = dl_wr_reg16_be(cmd, pos, 0x0F, reg0f);
    pos = dl_wr_reg16_be(cmd, pos, 0x11, dl_lfsr16(reg11));
    pos = dl_wr_reg16_be(cmd, pos, 0x13, dl_lfsr16(reg13));
    pos = dl_wr_reg16_be(cmd, pos, 0x15, dl_lfsr16(reg15));
    pos = dl_wr_reg16_be(cmd, pos, 0x17, reg17);
    pos = dl_wr_reg16_le(cmd, pos, 0x1B, reg1b);
    pos = dl_wr_reg(cmd, pos, 0x1F, 0x00);               // UDL_BLANKMODE_ON
    pos = dl_wr_reg(cmd, pos, 0xFF, 0xFF);               // UDL_VIDREG_UNLOCK
    // udl_dummy_render(): commits modeset on DL-1x5 (exact Linux udl_modeset.c)
    cmd[pos++] = 0xAF;
    cmd[pos++] = 0x6A;
    cmd[pos++] = 0x00; cmd[pos++] = 0x00; cmd[pos++] = 0x00;
    cmd[pos++] = 0x01;
    cmd[pos++] = 0x00; cmd[pos++] = 0x00; cmd[pos++] = 0x00;

    return dl_send_bulk(cmd, pos);
}

static esp_err_t dl_init_device(void)
{
    if (!s_dl_dev || !s_dl_ctrl_xfer) return ESP_ERR_INVALID_STATE;

    // 1. Vendor control transfer: SET_CHANNEL (0x12) with 16-byte standard key
    usb_setup_packet_t *setup = (usb_setup_packet_t *)s_dl_ctrl_xfer->data_buffer;
    setup->bmRequestType = 0x40;
    setup->bRequest = 0x12;
    setup->wValue = 0x0000;
    setup->wIndex = 0x0000;
    setup->wLength = sizeof(DL_STD_KEY);
    memcpy(s_dl_ctrl_xfer->data_buffer + sizeof(usb_setup_packet_t), DL_STD_KEY, sizeof(DL_STD_KEY));

    s_dl_ctrl_xfer->device_handle = s_dl_dev;
    s_dl_ctrl_xfer->bEndpointAddress = 0x00;
    s_dl_ctrl_xfer->num_bytes = sizeof(usb_setup_packet_t) + sizeof(DL_STD_KEY);
    s_dl_ctrl_xfer->callback = sync_xfer_cb;
    s_dl_ctrl_xfer->timeout_ms = 1000;

    xSemaphoreTake(s_xfer_done, 0);
    esp_err_t err = usb_host_transfer_submit_control(s_client, s_dl_ctrl_xfer);
    if (err == ESP_OK) {
        xSemaphoreTake(s_xfer_done, pdMS_TO_TICKS(1000));
    }
    ESP_LOGI(TAG, "DL SET_CHANNEL err=%s status=%d actual=%d",
             esp_err_to_name(err), (int)s_dl_ctrl_xfer->status, s_dl_ctrl_xfer->actual_num_bytes);

    dl_probe_edid_header();

    err = dl_send_modeset();
    if (err == ESP_OK) {
        s_dl_ready = true;
        s_dl_blanked = false;
        ESP_LOGI(TAG, "Mimo 720s DisplayLink 800x480@61.88Hz ready (PID 0x%04X)", s_dl_pid);
        mission_state_push_log("[USB] Mimo 720s DisplayLink 800x480@61.88Hz ready!");
    } else {
        ESP_LOGW(TAG, "DisplayLink init bulk failed: %s", esp_err_to_name(err));
        mission_state_push_log("[USB] DisplayLink init failed (check 5V power)");
    }
    return err;
}

void mimo_usb_set_blank(bool blank)
{
    if (!s_dl_ready || !s_dl_dev || s_dl_blanked == blank) return;
    xSemaphoreTake(s_tx_lock, portMAX_DELAY);
    if (s_dl_ready && s_dl_dev) {
        esp_err_t err;
        if (blank) {
            uint8_t cmd[32];
            size_t pos = 0;
            pos = dl_wr_reg(cmd, pos, 0xFF, 0x00);
            pos = dl_wr_reg(cmd, pos, 0x1F, 0x07); // UDL_BLANKMODE_POWERDOWN
            pos = dl_wr_reg(cmd, pos, 0xFF, 0xFF);
            cmd[pos++] = 0xAF;
            cmd[pos++] = 0x6A;
            cmd[pos++] = 0x00; cmd[pos++] = 0x00; cmd[pos++] = 0x00;
            cmd[pos++] = 0x01;
            cmd[pos++] = 0x00; cmd[pos++] = 0x00; cmd[pos++] = 0x00;
            err = dl_send_bulk(cmd, pos);
        } else {
            // Waking from UDL_BLANKMODE_POWERDOWN (0x07) requires full modeset per Linux udl_proto.h
            err = dl_send_modeset();
        }
        if (err == ESP_OK) {
            s_dl_blanked = blank;
            ESP_LOGI(TAG, "Mimo 720s display %s", blank ? "SLEEP (DPMS powerdown)" : "WAKE (modeset restored)");
        }
    }
    xSemaphoreGive(s_tx_lock);
}

// Apply 5-point affine calibration matrix + optional flip/swap + resistive debounce/EMA filter
static void process_touch_sample(bool down, float norm_x, float norm_y)
{
    int64_t now = esp_timer_get_time() / 1000;

    if (!down) {
        if (s_tf.in_contact && (now - s_tf.last_seen_ms) >= TCH_RELEASE_DEBOUNCE_MS) {
            s_tf.in_contact = false;
            s_tf.confirmed = false;
            s_tf.sample_count = 0;
        }
        return;
    }

    // If contact gap exceeded release debounce, start a fresh touch gesture
    if (s_tf.in_contact && (now - s_tf.last_seen_ms) >= TCH_RELEASE_DEBOUNCE_MS) {
        s_tf.in_contact = false;
        s_tf.confirmed = false;
        s_tf.sample_count = 0;
    }

    deck_config_t cfg;
    deck_config_get(&cfg);

    if (cfg.touch_swap_xy) {
        float tmp = norm_x; norm_x = norm_y; norm_y = tmp;
    }
    if (cfg.touch_flip_x) norm_x = 1.0f - norm_x;
    if (cfg.touch_flip_y) norm_y = 1.0f - norm_y;

    float mx = cfg.touch_cal[0] * norm_x + cfg.touch_cal[1] * norm_y + cfg.touch_cal[2];
    float my = cfg.touch_cal[3] * norm_x + cfg.touch_cal[4] * norm_y + cfg.touch_cal[5];
    float px = mx * (float)UI_WIDTH;
    float py = my * (float)UI_HEIGHT;
    if (px < 0.0f) px = 0.0f;
    if (px > (float)(UI_WIDTH - 1)) px = (float)(UI_WIDTH - 1);
    if (py < 0.0f) py = 0.0f;
    if (py > (float)(UI_HEIGHT - 1)) py = (float)(UI_HEIGHT - 1);

    if (!s_tf.in_contact) {
        s_tf.in_contact = true;
        s_tf.confirmed = false;
        s_tf.first_down_ms = now;
        s_tf.last_seen_ms = now;
        s_tf.sample_count = 1;
        s_tf.ema_x = px;
        s_tf.ema_y = py;
        return;
    }

    // Spike rejection: ignore sudden ADC jump > 70px during resistive contact chatter
    float dx = px - s_tf.ema_x;
    float dy = py - s_tf.ema_y;
    if (sqrtf(dx * dx + dy * dy) > TCH_MAX_JUMP_PX && s_tf.sample_count >= 2) {
        s_tf.last_seen_ms = now;
        return;
    }

    // Smooth coordinate with EMA (alpha = 0.45)
    s_tf.ema_x = TCH_EMA_ALPHA * px + (1.0f - TCH_EMA_ALPHA) * s_tf.ema_x;
    s_tf.ema_y = TCH_EMA_ALPHA * py + (1.0f - TCH_EMA_ALPHA) * s_tf.ema_y;
    s_tf.sample_count++;
    s_tf.last_seen_ms = now;

    // Confirm press only after >= 3 stable samples AND >= 35 ms hold (blocks light brushes)
    if (!s_tf.confirmed &&
        s_tf.sample_count >= TCH_PRESS_MIN_SAMPLES &&
        (now - s_tf.first_down_ms) >= TCH_PRESS_CONFIRM_MS &&
        (now - s_tf.last_fired_ms) >= TCH_ACTION_COOLDOWN_MS) {
        s_tf.confirmed = true;
        s_tf.last_fired_ms = now;
        s_touch_events++;
        touch_pt_t pt = {
            .x = (int)(s_tf.ema_x + 0.5f),
            .y = (int)(s_tf.ema_y + 0.5f),
        };
        ESP_LOGI(TAG, "Touch TAP #%lu -> (%d, %d)", (unsigned long)s_touch_events, pt.x, pt.y);
        if (s_touch_q) {
            xQueueSend(s_touch_q, &pt, 0);
        }
        if (s_ui_task) {
            xTaskNotifyGive((TaskHandle_t)s_ui_task);
        }
    }
}

static void touch_in_cb(usb_transfer_t *xfer)
{
    s_tch_xfer_inflight = false;
    if (!s_tch_ready || !s_tch_dev) return;

    if (xfer->status == USB_TRANSFER_STATUS_COMPLETED) {
        const uint8_t *p = xfer->data_buffer;
        if (s_tch_type == TCH_TYPE_E2I && xfer->actual_num_bytes >= 6) {
            // Exact Linux kernel drivers/input/touchscreen/usbtouchscreen.c e2i_read_data()
            int hdr = ((int)p[0] << 8) | p[1];
            int press = hdr - 0xA000;
            bool down = (press > 0);
            int raw_x = ((int)p[2] << 8) | p[3];
            int raw_y = ((int)p[4] << 8) | p[5];
            process_touch_sample(down, (float)raw_x / 32767.0f, (float)raw_y / 32767.0f);
        } else if (s_tch_type == TCH_TYPE_EGALAX && xfer->actual_num_bytes >= 5) {
            bool down = ((p[0] & 0x80) && (p[0] & 0x01));
            int raw_x = ((p[1] & 0x0F) << 7) | (p[2] & 0x7F);
            int raw_y = ((p[3] & 0x0F) << 7) | (p[4] & 0x7F);
            process_touch_sample(down, (float)raw_x / 2047.0f, (float)raw_y / 2047.0f);
        }
        esp_err_t err = usb_host_transfer_submit(xfer);
        if (err == ESP_OK) {
            s_tch_xfer_inflight = true;
        } else {
            ESP_LOGW(TAG, "Touch resubmit err=%s (will retry)", esp_err_to_name(err));
            s_tch_need_resubmit = true;
        }
    } else if (xfer->status == USB_TRANSFER_STATUS_STALL) {
        ESP_LOGW(TAG, "Touch EP 0x%02X STALL (Hub glitch?) -> scheduling clear-halt recovery", s_tch_ep_in);
        s_tch_need_clear_halt = true;
        s_tch_need_resubmit = true;
    } else if (xfer->status != USB_TRANSFER_STATUS_NO_DEVICE &&
               xfer->status != USB_TRANSFER_STATUS_CANCELED) {
        ESP_LOGW(TAG, "Touch xfer status=%d (Hub transient) -> scheduling auto-resubmit", (int)xfer->status);
        s_tch_need_resubmit = true;
    }
}

static void e2i_init_device(void)
{
    if (!s_tch_dev || !s_tch_ctrl_xfer) return;
    // Exact Linux usbtouchscreen.c e2i_init():
    // usb_control_msg(..., bRequest=0x01, bmRequestType=0x02, wValue=0x0000, wIndex=0x0081, NULL, 0)
    // (Standard CLEAR_FEATURE ENDPOINT_HALT on EP 0x81)
    usb_setup_packet_t *setup = (usb_setup_packet_t *)s_tch_ctrl_xfer->data_buffer;
    setup->bmRequestType = 0x02;
    setup->bRequest = 0x01;
    setup->wValue = 0x0000;
    setup->wIndex = 0x0081;
    setup->wLength = 0;

    s_tch_ctrl_xfer->device_handle = s_tch_dev;
    s_tch_ctrl_xfer->bEndpointAddress = 0x00;
    s_tch_ctrl_xfer->num_bytes = sizeof(usb_setup_packet_t);
    s_tch_ctrl_xfer->callback = sync_xfer_cb;
    s_tch_ctrl_xfer->timeout_ms = 1000;

    xSemaphoreTake(s_xfer_done, 0);
    esp_err_t err = usb_host_transfer_submit_control(s_client, s_tch_ctrl_xfer);
    if (err == ESP_OK) {
        xSemaphoreTake(s_xfer_done, pdMS_TO_TICKS(1000));
    }
    ESP_LOGI(TAG, "e2i_init (CLEAR_FEATURE EP 0x81) err=%s status=%d",
             esp_err_to_name(err), (int)s_tch_ctrl_xfer->status);
}

static void inspect_and_attach_device(uint8_t dev_addr)
{
    usb_device_handle_t dev = NULL;
    if (usb_host_device_open(s_client, dev_addr, &dev) != ESP_OK) return;

    const usb_device_desc_t *dd = NULL;
    if (usb_host_get_device_descriptor(dev, &dd) != ESP_OK || !dd) {
        usb_host_device_close(s_client, dev);
        return;
    }

    const usb_config_desc_t *cfg = NULL;
    if (usb_host_get_active_config_descriptor(dev, &cfg) != ESP_OK || !cfg) {
        ESP_LOGW(TAG, "USB device addr=%u VID=0x%04X PID=0x%04X has no active cfg",
                 dev_addr, dd->idVendor, dd->idProduct);
        usb_host_device_close(s_client, dev);
        return;
    }

    ESP_LOGI(TAG, "USB device attached addr=%u VID=0x%04X PID=0x%04X cfg_len=%u num_if=%u",
             dev_addr, dd->idVendor, dd->idProduct,
             (unsigned)cfg->wTotalLength, (unsigned)cfg->bNumInterfaces);
    {
        int doff = 0;
        const usb_standard_desc_t *d = (const usb_standard_desc_t *)cfg;
        while ((d = usb_parse_next_descriptor(d, cfg->wTotalLength, &doff)) != NULL) {
            if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_INTERFACE) {
                const usb_intf_desc_t *intf = (const usb_intf_desc_t *)d;
                ESP_LOGI(TAG, "  IF %u alt=%u eps=%u cls=0x%02X sub=0x%02X proto=0x%02X",
                         intf->bInterfaceNumber, intf->bAlternateSetting, intf->bNumEndpoints,
                         intf->bInterfaceClass, intf->bInterfaceSubClass, intf->bInterfaceProtocol);
            } else if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_ENDPOINT) {
                const usb_ep_desc_t *ep = (const usb_ep_desc_t *)d;
                ESP_LOGI(TAG, "    EP 0x%02X attr=0x%02X mps=%u intv=%u",
                         ep->bEndpointAddress, ep->bmAttributes, ep->wMaxPacketSize, ep->bInterval);
            }
        }
    }
    char ulog[80];
    snprintf(ulog, sizeof(ulog), "[USB] Attached addr=%u VID=0x%04X PID=0x%04X",
             dev_addr, dd->idVendor, dd->idProduct);
    mission_state_push_log(ulog);

    if (dd->idVendor == VID_DISPLAYLINK && !s_dl_dev) {
        uint8_t ep_out = 0;
        int offset = 0;
        const usb_standard_desc_t *d = (const usb_standard_desc_t *)cfg;
        while ((d = usb_parse_next_descriptor(d, cfg->wTotalLength, &offset)) != NULL) {
            if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_ENDPOINT) {
                const usb_ep_desc_t *ep = (const usb_ep_desc_t *)d;
                if ((ep->bmAttributes & USB_BM_ATTRIBUTES_XFERTYPE_MASK) == USB_BM_ATTRIBUTES_XFER_BULK &&
                    !(ep->bEndpointAddress & 0x80)) {
                    ep_out = ep->bEndpointAddress;
                    break;
                }
            }
        }
        esp_err_t cl_err = ep_out ? usb_host_interface_claim(s_client, dev, 0, 0) : ESP_ERR_NOT_FOUND;
        ESP_LOGI(TAG, "DisplayLink attach: ep_out=0x%02X claim=%s", ep_out, esp_err_to_name(cl_err));
        if (ep_out && cl_err == ESP_OK) {
            s_dl_dev = dev;
            s_dl_addr = dev_addr;
            s_dl_ep_out = ep_out;
            s_dl_pid = dd->idProduct;
            if (!s_dl_bulk_xfer) usb_host_transfer_alloc(DL_BULK_BUF_SZ, 0, &s_dl_bulk_xfer);
            if (!s_dl_ctrl_xfer) usb_host_transfer_alloc(64, 0, &s_dl_ctrl_xfer);
            // Defer blocking control/bulk init to mimo_init_task so usb_cli never deadlocks!
            s_dl_init_retries = 0;
            s_dl_need_init = true;
            return;
        }
    } else if ((dd->idVendor == VID_E2I_TOUCH || dd->idVendor == VID_EGALAX) && !s_tch_dev) {
        uint8_t ep_in = 0;
        uint16_t mps = 8;
        int offset = 0;
        const usb_standard_desc_t *d = (const usb_standard_desc_t *)cfg;
        while ((d = usb_parse_next_descriptor(d, cfg->wTotalLength, &offset)) != NULL) {
            if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_ENDPOINT) {
                const usb_ep_desc_t *ep = (const usb_ep_desc_t *)d;
                if (((ep->bmAttributes & USB_BM_ATTRIBUTES_XFERTYPE_MASK) == USB_BM_ATTRIBUTES_XFER_INT ||
                     (ep->bmAttributes & USB_BM_ATTRIBUTES_XFERTYPE_MASK) == USB_BM_ATTRIBUTES_XFER_BULK) &&
                    (ep->bEndpointAddress & 0x80)) {
                    ep_in = ep->bEndpointAddress;
                    mps = ep->wMaxPacketSize;
                    break;
                }
            }
        }
        esp_err_t cl_err = ep_in ? usb_host_interface_claim(s_client, dev, 0, 0) : ESP_ERR_NOT_FOUND;
        ESP_LOGI(TAG, "Touch attach: ep_in=0x%02X mps=%u claim=%s", ep_in, mps, esp_err_to_name(cl_err));
        if (ep_in && cl_err == ESP_OK) {
            s_tch_dev = dev;
            s_tch_addr = dev_addr;
            s_tch_ep_in = ep_in;
            s_tch_mps = mps;
            s_tch_pid = dd->idProduct;
            s_tch_type = (dd->idVendor == VID_E2I_TOUCH) ? TCH_TYPE_E2I : TCH_TYPE_EGALAX;
            memset(&s_tf, 0, sizeof(s_tf));
            if (!s_tch_ctrl_xfer) usb_host_transfer_alloc(32, 0, &s_tch_ctrl_xfer);
            if (!s_tch_xfer) usb_host_transfer_alloc(mps < 16 ? 16 : mps, 0, &s_tch_xfer);
            // Defer e2i_init control transfer to mimo_init_task so usb_cli never deadlocks!
            s_tch_need_init = true;
            return;
        }
    } else if (dd->bDeviceClass != 0x09) {
        // Extra USB device plugged into USB Hub (ignore USB Hubs class 0x09)
        deck_config_t dcfg;
        deck_config_get(&dcfg);

        uart_chip_type_t uchip = UART_CHIP_NONE;
        uint8_t uintf = 0, uin = 0, uout = 0;
        uint16_t umps = 64;
        bool is_uart = usb_uart_is_supported_device(dd, cfg, &uchip, &uintf, &uin, &uout, &umps);

        if (is_uart && !dcfg.usbip_force) {
            if (usb_uart_attach(s_client, dev, dd->idVendor, dd->idProduct, uchip, uintf, uin, uout, umps) == ESP_OK) {
                ESP_LOGI(TAG, "Attached USB-UART device VID=0x%04X PID=0x%04X (Mimo Console + TCP :2323)",
                         dd->idVendor, dd->idProduct);
                return;
            }
        }
        // Generic USB device (USB Token, SmartCard, iPhone, HID, or UART in USB/IP mode) -> USB/IP :3240
        if (usbip_attach_device(s_client, dev, dev_addr, dd, cfg) == ESP_OK) {
            ESP_LOGI(TAG, "Exported USB device VID=0x%04X PID=0x%04X on USB/IP :3240",
                     dd->idVendor, dd->idProduct);
            return;
        }
    }

    usb_host_device_close(s_client, dev);
}

static void client_event_cb(const usb_host_client_event_msg_t *msg, void *arg)
{
    (void)arg;
    if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
        inspect_and_attach_device(msg->new_dev.address);
    } else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE) {
        if (msg->dev_gone.dev_hdl == s_dl_dev) {
            xSemaphoreTake(s_tx_lock, portMAX_DELAY);
            s_dl_ready = false;
            s_dl_blanked = false;
            usb_host_interface_release(s_client, s_dl_dev, 0);
            usb_host_device_close(s_client, s_dl_dev);
            if (s_dl_bulk_xfer) { usb_host_transfer_free(s_dl_bulk_xfer); s_dl_bulk_xfer = NULL; }
            s_dl_dev = NULL;
            s_dl_addr = 0;
            s_dl_ep_out = 0;
            xSemaphoreGive(s_tx_lock);
            ESP_LOGW(TAG, "Mimo 720s Display disconnected");
            mission_state_push_log("[USB] Mimo 720s Display disconnected");
        } else if (msg->dev_gone.dev_hdl == s_tch_dev) {
            s_tch_ready = false;
            s_tch_xfer_inflight = false;
            s_tch_need_resubmit = false;
            s_tch_need_clear_halt = false;
            s_tch_type = TCH_TYPE_NONE;
            usb_host_interface_release(s_client, s_tch_dev, 0);
            usb_host_device_close(s_client, s_tch_dev);
            s_tch_dev = NULL;
            s_tch_addr = 0;
            s_tch_ep_in = 0;
            ESP_LOGW(TAG, "Mimo 720s Touch disconnected");
        } else if (usb_uart_owns_device(msg->dev_gone.dev_hdl)) {
            usb_uart_detach(msg->dev_gone.dev_hdl);
        } else if (usbip_owns_device(msg->dev_gone.dev_hdl)) {
            usbip_detach_device(msg->dev_gone.dev_hdl);
        }
    }
}

static void usb_lib_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t flags = 0;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
    }
}

static void usb_client_task(void *arg)
{
    (void)arg;
    usb_host_client_config_t cfg = {
        .is_synchronous = false,
        .max_num_event_msg = 16,
        .async = {
            .client_event_callback = client_event_cb,
            .callback_arg = NULL,
        },
    };
    if (usb_host_client_register(&cfg, &s_client) != ESP_OK) {
        ESP_LOGE(TAG, "usb_host_client_register failed");
        vTaskDelete(NULL);
        return;
    }

    // Scan any devices that finished enumerating on a multi-level Hub before client registered
    uint8_t addrs[16] = {0};
    int num_devs = 0;
    if (usb_host_device_addr_list_fill(16, addrs, &num_devs) == ESP_OK && num_devs > 0) {
        ESP_LOGI(TAG, "Initial USB scan found %d device(s)", num_devs);
        for (int i = 0; i < num_devs; i++) {
            inspect_and_attach_device(addrs[i]);
        }
    }

    for (;;) {
        usb_host_client_handle_events(s_client, portMAX_DELAY);
    }
}

static void mimo_init_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (s_dl_need_init && s_dl_dev) {
            s_dl_need_init = false;
            // Give 2-level USB Hub + DisplayLink power/enumeration time to settle
            vTaskDelay(pdMS_TO_TICKS(s_dl_init_retries == 0 ? 180 : 450));
            xSemaphoreTake(s_tx_lock, portMAX_DELAY);
            if (s_dl_dev) {
                if (s_dl_init_retries > 0 && s_dl_ep_out) {
                    usb_host_endpoint_clear(s_dl_dev, s_dl_ep_out);
                }
                esp_err_t derr = dl_init_device();
                if (derr != ESP_OK && s_dl_init_retries < 5) {
                    s_dl_init_retries++;
                    s_dl_need_init = true;
                    ESP_LOGW(TAG, "DisplayLink init retry %d/5 (2-tier Hub settle)...", s_dl_init_retries);
                }
            }
            xSemaphoreGive(s_tx_lock);
        }
        if (s_tch_need_init && s_tch_dev) {
            s_tch_need_init = false;
            xSemaphoreTake(s_tx_lock, portMAX_DELAY);
            if (s_tch_type == TCH_TYPE_E2I) {
                e2i_init_device();
            }
            s_tch_ready = true;
            s_tch_need_resubmit = false;
            s_tch_need_clear_halt = false;
            if (s_tch_xfer && s_tch_dev) {
                s_tch_xfer->device_handle = s_tch_dev;
                s_tch_xfer->bEndpointAddress = s_tch_ep_in;
                s_tch_xfer->num_bytes = s_tch_mps;
                s_tch_xfer->callback = touch_in_cb;
                s_tch_xfer->timeout_ms = 0;
                esp_err_t terr = usb_host_transfer_submit(s_tch_xfer);
                s_tch_xfer_inflight = (terr == ESP_OK);
                if (terr != ESP_OK) s_tch_need_resubmit = true;
                ESP_LOGI(TAG, "Touch initial submit ep=0x%02X mps=%u -> %s",
                         s_tch_ep_in, s_tch_mps, esp_err_to_name(terr));
            }
            xSemaphoreGive(s_tx_lock);
            const char *tname = (s_tch_type == TCH_TYPE_E2I) ? "e2i 1ac7:0001" : "eGalax";
            ESP_LOGI(TAG, "Mimo 720s Touch (%s) ready (PID 0x%04X, EP 0x%02X)", tname, s_tch_pid, s_tch_ep_in);
            char ulog[80];
            snprintf(ulog, sizeof(ulog), "[USB] Mimo Touch (%s) + 5pt Calib ready!", tname);
            mission_state_push_log(ulog);
        }
        // Self-healing Touch watchdog: auto-recover from transient 2-tier Hub errors / STALLs
        if (s_tch_ready && s_tch_dev && (s_tch_need_resubmit || !s_tch_xfer_inflight)) {
            s_tch_need_resubmit = false;
            vTaskDelay(pdMS_TO_TICKS(60));
            xSemaphoreTake(s_tx_lock, portMAX_DELAY);
            if (s_tch_ready && s_tch_dev && !s_tch_xfer_inflight) {
                if (s_tch_need_clear_halt) {
                    s_tch_need_clear_halt = false;
                    usb_host_endpoint_clear(s_tch_dev, s_tch_ep_in);
                    if (s_tch_type == TCH_TYPE_E2I) e2i_init_device();
                }
                s_tch_xfer->device_handle = s_tch_dev;
                s_tch_xfer->bEndpointAddress = s_tch_ep_in;
                s_tch_xfer->num_bytes = s_tch_mps;
                s_tch_xfer->callback = touch_in_cb;
                s_tch_xfer->timeout_ms = 0;
                esp_err_t terr = usb_host_transfer_submit(s_tch_xfer);
                s_tch_xfer_inflight = (terr == ESP_OK);
                if (terr != ESP_OK) s_tch_need_resubmit = true;
                ESP_LOGI(TAG, "Touch auto-recovery submit -> %s", esp_err_to_name(terr));
            }
            xSemaphoreGive(s_tx_lock);
        }
        static int hb = 0;
        if (++hb >= 100) {
            hb = 0;
            ESP_LOGD(TAG, "USB heartbeat: dl=%d (ep=0x%02X) tch=%d frames=%lu touch_ev=%lu",
                     (int)s_dl_ready, s_dl_ep_out, (int)s_tch_ready,
                     (unsigned long)s_frames_sent, (unsigned long)s_touch_events);
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

esp_err_t mimo_usb_host_start(void)
{
    esp_log_level_set("USBH", ESP_LOG_WARN);
    esp_log_level_set("HUB", ESP_LOG_WARN);
    esp_log_level_set("EXT_HUB", ESP_LOG_WARN);
    esp_log_level_set("EXT_PORT", ESP_LOG_WARN);
    esp_log_level_set("ENUM", ESP_LOG_WARN);

    s_tx_lock = xSemaphoreCreateMutex();
    s_xfer_done = xSemaphoreCreateBinary();
    s_touch_q = xQueueCreate(8, sizeof(touch_pt_t));

    usb_host_config_t host_cfg = {
        .skip_phy_setup = false,
        .intr_flags = ESP_INTR_FLAG_LEVEL1,
    };
    esp_err_t err = usb_host_install(&host_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "usb_host_install failed: %s", esp_err_to_name(err));
        return err;
    }

    xTaskCreatePinnedToCore(usb_lib_task, "usb_lib", 4096, NULL, 10, NULL, 1);
    xTaskCreatePinnedToCore(usb_client_task, "usb_cli", 6144, NULL, 9, NULL, 1);
    xTaskCreatePinnedToCore(mimo_init_task, "mimo_init", 4096, NULL, 5, NULL, 1);
    ESP_LOGI(TAG, "USB Host started (Hub enabled for Mimo 720s 17e9:401a + 1ac7:0001)");
    return ESP_OK;
}

void mimo_usb_set_ui_task(void *task_handle)
{
    s_ui_task = (TaskHandle_t)task_handle;
}

bool mimo_usb_pop_touch(int *x, int *y)
{
    if (!s_touch_q) return false;
    touch_pt_t pt;
    if (xQueueReceive(s_touch_q, &pt, 0) == pdTRUE) {
        if (x) *x = pt.x;
        if (y) *y = pt.y;
        return true;
    }
    return false;
}

void mimo_usb_get_status(mimo_usb_status_t *out)
{
    if (!out) return;
    out->display_connected = s_dl_ready;
    out->touch_connected = s_tch_ready;
    out->display_blanked = s_dl_blanked;
    out->display_pid = s_dl_pid;
    out->touch_pid = s_tch_pid;
    out->frames_sent = s_frames_sent;
    out->touch_events = s_touch_events;
}

// Exact DisplayLink DL-1x5 RLX16 encoder (0xAF 0x6B) matching Linux udl_transfer.c & Pico_USB_Disp
static size_t dl_compress_span_rlx16(uint32_t dev_addr, const uint16_t *pixels,
                                     uint32_t count, uint8_t bright, uint8_t *out)
{
    const uint16_t *pixel = pixels;
    const uint16_t *const pixel_end = pixels + count;
    uint8_t *cmd = out;

    while (pixel < pixel_end) {
        uint8_t *raw_pixels_count_byte;
        uint8_t *cmd_pixels_count_byte;
        const uint16_t *raw_pixel_start;
        const uint16_t *cmd_pixel_start;
        const uint16_t *cmd_pixel_end;

        *cmd++ = 0xAF;
        *cmd++ = 0x6B;
        *cmd++ = (uint8_t)(dev_addr >> 16);
        *cmd++ = (uint8_t)(dev_addr >> 8);
        *cmd++ = (uint8_t)dev_addr;

        cmd_pixels_count_byte = cmd++;
        cmd_pixel_start = pixel;
        raw_pixels_count_byte = cmd++;
        raw_pixel_start = pixel;

        uint32_t remain = (uint32_t)(pixel_end - pixel);
        cmd_pixel_end = pixel + (remain > 256 ? 256 : remain);

        while (pixel < cmd_pixel_end) {
            const uint16_t *const repeating_pixel = pixel;
            uint16_t raw_v = *pixel;
            uint16_t v = scale_rgb565(raw_v, bright);
            *cmd++ = (uint8_t)(v >> 8);
            *cmd++ = (uint8_t)v;
            pixel++;

            if ((pixel < cmd_pixel_end) && (*pixel == raw_v)) {
                *raw_pixels_count_byte = (uint8_t)((repeating_pixel - raw_pixel_start) + 1);
                while ((pixel < cmd_pixel_end) && (*pixel == raw_v)) {
                    pixel++;
                }
                *cmd++ = (uint8_t)((pixel - repeating_pixel) - 1);
                raw_pixel_start = pixel;
                raw_pixels_count_byte = cmd++;
            }
        }

        if (pixel > raw_pixel_start) {
            *raw_pixels_count_byte = (uint8_t)(pixel - raw_pixel_start);
        } else {
            cmd--;
        }
        *cmd_pixels_count_byte = (uint8_t)(pixel - cmd_pixel_start);
        dev_addr += (uint32_t)(pixel - cmd_pixel_start) * 2;
    }
    return (size_t)(cmd - out);
}

// Encode changed scanlines into DisplayLink DL-1x5 RLX16 (0xAF 0x6B) with software brightness scaling
void mimo_usb_flush_framebuffer(bool force_full)
{
    if (!s_dl_ready || !s_dl_dev || s_dl_blanked) return;

    uint16_t *cur = ui_fb_get_draw_buf();
    uint16_t *prev = ui_fb_get_prev_buf();
    if (!cur || !prev) return;

    deck_config_t cfg;
    deck_config_get(&cfg);
    uint8_t bright = cfg.brightness_pct;
    if (bright < 10) bright = 10;
    if (bright > 100) bright = 100;
    if (bright != s_last_bright) {
        s_last_bright = bright;
        force_full = true;
    }

    static uint8_t *s_pkt = NULL;
    static uint8_t *s_line = NULL;
    if (!s_pkt) {
        s_pkt = heap_caps_malloc(DL_BULK_BUF_SZ, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_pkt) return;
    }
    if (!s_line) {
        s_line = heap_caps_malloc(UI_WIDTH * 3 + 64, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_line) return;
    }

    xSemaphoreTake(s_tx_lock, portMAX_DELAY);
    if (!s_dl_ready || s_dl_blanked) {
        xSemaphoreGive(s_tx_lock);
        return;
    }

    size_t pos = 0;
    bool any_dirty = false;

    for (int y = 0; y < UI_HEIGHT; y++) {
        uint16_t *row_cur = &cur[y * UI_WIDTH];
        uint16_t *row_prev = &prev[y * UI_WIDTH];

        if (!force_full && memcmp(row_cur, row_prev, UI_WIDTH * sizeof(uint16_t)) == 0) {
            continue;
        }
        any_dirty = true;

        uint32_t fb_addr = (uint32_t)(y * UI_WIDTH) * 2;
        size_t n = dl_compress_span_rlx16(fb_addr, row_cur, UI_WIDTH, bright, s_line);

        if (pos + n + 4 >= DL_BULK_BUF_SZ) {
            if (dl_send_bulk(s_pkt, pos) != ESP_OK) {
                xSemaphoreGive(s_tx_lock);
                return;
            }
            pos = 0;
            taskYIELD();
        }
        memcpy(s_pkt + pos, s_line, n);
        pos += n;
    }

    if (pos > 0) {
        s_pkt[pos++] = 0xAF;
        s_pkt[pos++] = 0xA0; // DL-1x5 flush command (matches Pico_USB_Disp dl_flush)
        dl_send_bulk(s_pkt, pos);
    }
    if (any_dirty) {
        ui_fb_commit_prev();
        s_frames_sent++;
        if (s_frames_sent <= 3 || (s_frames_sent % 20 == 0)) {
            ESP_LOGI(TAG, "DL frame #%lu sent (force=%d, last_chunk=%u)",
                     (unsigned long)s_frames_sent, (int)force_full, (unsigned)pos);
        }
    }
    xSemaphoreGive(s_tx_lock);
}
