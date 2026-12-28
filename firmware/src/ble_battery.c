#include "ble_battery.h"

#include <stdio.h>
#include <string.h>

#include "deck_config.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nvs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "wifi_portal.h"

void ble_store_config_init(void);

static const char *TAG = "ble_mgr";
#define NVS_BLE_NS "zdeck_ble"

// Standard Bluetooth SIG UUIDs
#define UUID_SVC_BATTERY       0x180F
#define UUID_CHR_BATTERY_LVL   0x2A19
#define UUID_CHR_BATT_DETAIL   0xFF10
#define UUID_DSC_PRES_FMT      0x2904

static const uint8_t BATT_PRES_FMT[7] = {0x04, 0x00, 0xAD, 0x27, 0x01, 0x00, 0x00};

#define UUID_SVC_DEV_INFO      0x180A
#define UUID_CHR_MFG_NAME      0x2A29
#define UUID_CHR_MODEL_NUM     0x2A24
#define UUID_CHR_FW_REV        0x2A26
#define UUID_CHR_PNP_ID        0x2A50

#define UUID_SVC_HID           0x1812
#define UUID_CHR_HID_INFO      0x2A4A
#define UUID_CHR_REPORT_MAP    0x2A4B
#define UUID_CHR_HID_CTRL_PT   0x2A4C
#define UUID_CHR_HID_REPORT    0x2A4D
#define UUID_CHR_PROTOCOL_MODE 0x2A4E
#define UUID_CHR_BOOT_KB_IN    0x2A22
#define UUID_CHR_BOOT_MS_IN    0x2A33
#define UUID_DSC_CCCD          0x2902
#define UUID_DSC_REPORT_REF    0x2908

static const uint8_t HID_INFO_VAL[4]   = {0x11, 0x01, 0x00, 0x02};
static const uint8_t HID_PNP_ID[7]     = {0x02, 0xE5, 0x02, 0x01, 0x00, 0x10, 0x01};
static const uint8_t HID_REPORT_REF[2] = {0x01, 0x01};
static const uint8_t HID_REPORT_MAP[]  = {
    0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x01,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08,
    0x09, 0xE9, 0x81, 0x02, 0xC0
};

// Compact Flash-only USB HID Usage ID (0x04..0x38) -> ASCII LUT (unshifted / shifted)
static const char HID_ASCII_LO[53] =
    "abcdefghijklmnopqrstuvwxyz1234567890\n\x1b\b\t -=[]\\#;'`,./";
static const char HID_ASCII_HI[53] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\n\x1b\b\t _+{}|~:\"~<>?";

// Shared BLE state (strictly 1 connection at a time: Peripheral Battery OR Central HID Host)
static char s_dev_name[32] = "Zorin-Deck";
static uint8_t s_own_addr_type = 0;
static uint8_t s_batt_pct = 0;
static uint16_t s_batt_mv = 0;
static bool s_batt_present = false;
static uint8_t s_hid_proto_mode = 1;

static uint16_t s_periph_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_batt_val_handle = 0;
static uint16_t s_detail_val_handle = 0;
static uint16_t s_hid_rep_handle = 0;
static bool s_notify_batt = false;
static bool s_notify_detail = false;

static volatile bool s_hs_synced = false;
static volatile ble_auto_mode_t s_mode = BLE_MODE_OFF;

// BLE HID Host (Central) state — 100% static, zero heap malloc!
#define HID_MAX_SUBS 6
typedef struct {
    uint16_t val_hdl;
    uint16_t end_hdl;
    uint16_t cccd_hdl;
    uint16_t uuid16;
} hid_sub_t;

static uint16_t s_hid_conn = BLE_HS_CONN_HANDLE_NONE;
static volatile bool s_hid_scanning = false;
static volatile bool s_hid_pair_any = false;
static bool s_hid_has_bonded = false;
static ble_addr_t s_bonded_addr = {0};
static char s_bonded_name[24] = {0};
static char s_connecting_name[24] = {0};

static uint16_t s_hid_svc_start = 0;
static uint16_t s_hid_svc_end = 0;
static hid_sub_t s_hid_subs[HID_MAX_SUBS];
static int s_hid_sub_count = 0;
static int s_hid_disc_idx = 0;
static uint8_t s_prev_keys[6] = {0};

// Static 16-event HID queue (no dynamic allocation)
#define HID_Q_LEN 16
static portMUX_TYPE s_q_mux = portMUX_INITIALIZER_UNLOCKED;
static ble_hid_event_t s_hid_q[HID_Q_LEN];
static int s_q_head = 0;
static int s_q_tail = 0;

static void start_advertising(void);
static void start_hid_scan(bool pair_any);

static void hid_q_push(const ble_hid_event_t *ev)
{
    portENTER_CRITICAL(&s_q_mux);
    int next = (s_q_head + 1) % HID_Q_LEN;
    if (next != s_q_tail) {
        s_hid_q[s_q_head] = *ev;
        s_q_head = next;
    }
    portEXIT_CRITICAL(&s_q_mux);
}

bool ble_hid_pop_event(ble_hid_event_t *out)
{
    if (!out) return false;
    bool ok = false;
    portENTER_CRITICAL(&s_q_mux);
    if (s_q_tail != s_q_head) {
        *out = s_hid_q[s_q_tail];
        s_q_tail = (s_q_tail + 1) % HID_Q_LEN;
        ok = true;
    }
    portEXIT_CRITICAL(&s_q_mux);
    return ok;
}

static void nvs_load_bonded_hid(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_BLE_NS, NVS_READONLY, &h) != ESP_OK) return;
    uint8_t valid = 0;
    size_t sz = sizeof(s_bonded_addr);
    if (nvs_get_u8(h, "hid_ok", &valid) == ESP_OK && valid == 1 &&
        nvs_get_blob(h, "hid_addr", &s_bonded_addr, &sz) == ESP_OK &&
        sz == sizeof(s_bonded_addr)) {
        s_hid_has_bonded = true;
        size_t nl = sizeof(s_bonded_name);
        if (nvs_get_str(h, "hid_name", s_bonded_name, &nl) != ESP_OK || !s_bonded_name[0]) {
            snprintf(s_bonded_name, sizeof(s_bonded_name), "BLE HID");
        }
        ESP_LOGI(TAG, "Loaded bonded BLE HID '%s' (%02X:%02X:%02X:%02X:%02X:%02X)",
                 s_bonded_name,
                 s_bonded_addr.val[5], s_bonded_addr.val[4], s_bonded_addr.val[3],
                 s_bonded_addr.val[2], s_bonded_addr.val[1], s_bonded_addr.val[0]);
    }
    nvs_close(h);
}

static void nvs_save_bonded_hid(const ble_addr_t *addr, const char *name)
{
    s_bonded_addr = *addr;
    s_hid_has_bonded = true;
    snprintf(s_bonded_name, sizeof(s_bonded_name), "%s", (name && name[0]) ? name : "BLE HID");

    nvs_handle_t h;
    if (nvs_open(NVS_BLE_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "hid_ok", 1);
        nvs_set_blob(h, "hid_addr", &s_bonded_addr, sizeof(s_bonded_addr));
        nvs_set_str(h, "hid_name", s_bonded_name);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void nvs_clear_bonded_hid(void)
{
    if (s_hid_has_bonded) {
        ble_store_util_delete_peer(&s_bonded_addr);
    }
    s_hid_has_bonded = false;
    memset(&s_bonded_addr, 0, sizeof(s_bonded_addr));
    s_bonded_name[0] = '\0';

    nvs_handle_t h;
    if (nvs_open(NVS_BLE_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
}

// ---------------------------------------------------------------------------
// Peripheral GATT Services (0x180F Battery + 0x1812 Consumer HID + 0x180A DevInfo)

static int gatt_batt_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                               struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_DSC) {
        return os_mbuf_append(ctxt->om, BATT_PRES_FMT, sizeof(BATT_PRES_FMT)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    uint16_t uuid16 = ble_uuid_u16(ctxt->chr->uuid);
    if (uuid16 == UUID_CHR_BATTERY_LVL) {
        return os_mbuf_append(ctxt->om, &s_batt_pct, sizeof(s_batt_pct)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (uuid16 == UUID_CHR_BATT_DETAIL) {
        char buf[48];
        if (s_batt_present) snprintf(buf, sizeof(buf), "%.2fV %u%% (3S)", (float)s_batt_mv / 1000.0f, (unsigned)s_batt_pct);
        else snprintf(buf, sizeof(buf), "NO_SENSOR (USB/5V)");
        return os_mbuf_append(ctxt->om, buf, (uint16_t)strlen(buf)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    return BLE_ATT_ERR_UNLIKELY;
}

static int gatt_devinfo_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                  struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    uint16_t uuid16 = ble_uuid_u16(ctxt->chr->uuid);
    if (uuid16 == UUID_CHR_PNP_ID) {
        return os_mbuf_append(ctxt->om, HID_PNP_ID, sizeof(HID_PNP_ID)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    const char *val = "";
    switch (uuid16) {
    case UUID_CHR_MFG_NAME:  val = "Zorin Mission Deck"; break;
    case UUID_CHR_MODEL_NUM: val = "ESP32-S3-3S-Deck"; break;
    case UUID_CHR_FW_REV:    val = DECK_FW_VERSION; break;
    default: return BLE_ATT_ERR_UNLIKELY;
    }
    return os_mbuf_append(ctxt->om, val, (uint16_t)strlen(val)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int gatt_hid_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle; (void)attr_handle; (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_DSC) {
        return os_mbuf_append(ctxt->om, HID_REPORT_REF, sizeof(HID_REPORT_REF)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    uint16_t uuid16 = ble_uuid_u16(ctxt->chr->uuid);
    switch (uuid16) {
    case UUID_CHR_HID_INFO:
        return os_mbuf_append(ctxt->om, HID_INFO_VAL, sizeof(HID_INFO_VAL)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    case UUID_CHR_REPORT_MAP:
        return os_mbuf_append(ctxt->om, HID_REPORT_MAP, sizeof(HID_REPORT_MAP)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    case UUID_CHR_HID_REPORT: {
        uint8_t zero = 0;
        return os_mbuf_append(ctxt->om, &zero, 1) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    case UUID_CHR_PROTOCOL_MODE:
        if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR && OS_MBUF_PKTLEN(ctxt->om) >= 1) {
            ble_hs_mbuf_to_flat(ctxt->om, &s_hid_proto_mode, 1, NULL);
            return 0;
        }
        return os_mbuf_append(ctxt->om, &s_hid_proto_mode, 1) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    case UUID_CHR_HID_CTRL_PT:
        return 0;
    default:
        return BLE_ATT_ERR_UNLIKELY;
    }
}

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(UUID_SVC_BATTERY),
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = BLE_UUID16_DECLARE(UUID_CHR_BATTERY_LVL),
                .access_cb = gatt_batt_access_cb,
                .val_handle = &s_batt_val_handle,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_READ_ENC,
                .descriptors = (struct ble_gatt_dsc_def[]) {
                    { .uuid = BLE_UUID16_DECLARE(UUID_DSC_PRES_FMT), .att_flags = BLE_ATT_F_READ, .access_cb = gatt_batt_access_cb },
                    { 0 }
                },
            },
            {
                .uuid = BLE_UUID16_DECLARE(UUID_CHR_BATT_DETAIL),
                .access_cb = gatt_batt_access_cb,
                .val_handle = &s_detail_val_handle,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
            },
            { 0 }
        },
    },
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(UUID_SVC_HID),
        .characteristics = (struct ble_gatt_chr_def[]) {
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_HID_INFO), .access_cb = gatt_hid_access_cb, .flags = BLE_GATT_CHR_F_READ },
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_REPORT_MAP), .access_cb = gatt_hid_access_cb, .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC },
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_HID_CTRL_PT), .access_cb = gatt_hid_access_cb, .flags = BLE_GATT_CHR_F_WRITE_NO_RSP },
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_PROTOCOL_MODE), .access_cb = gatt_hid_access_cb, .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE_NO_RSP },
            {
                .uuid = BLE_UUID16_DECLARE(UUID_CHR_HID_REPORT),
                .access_cb = gatt_hid_access_cb,
                .val_handle = &s_hid_rep_handle,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_READ_ENC,
                .descriptors = (struct ble_gatt_dsc_def[]) {
                    { .uuid = BLE_UUID16_DECLARE(UUID_DSC_REPORT_REF), .att_flags = BLE_ATT_F_READ, .access_cb = gatt_hid_access_cb },
                    { 0 }
                },
            },
            { 0 }
        },
    },
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(UUID_SVC_DEV_INFO),
        .characteristics = (struct ble_gatt_chr_def[]) {
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_MFG_NAME), .access_cb = gatt_devinfo_access_cb, .flags = BLE_GATT_CHR_F_READ },
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_MODEL_NUM), .access_cb = gatt_devinfo_access_cb, .flags = BLE_GATT_CHR_F_READ },
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_FW_REV), .access_cb = gatt_devinfo_access_cb, .flags = BLE_GATT_CHR_F_READ },
            { .uuid = BLE_UUID16_DECLARE(UUID_CHR_PNP_ID), .access_cb = gatt_devinfo_access_cb, .flags = BLE_GATT_CHR_F_READ },
            { 0 }
        },
    },
    { 0 }
};

// ---------------------------------------------------------------------------
// BLE HID Host (Central) GATT Client Discovery & Report Parser

static void parse_keyboard_report(const uint8_t *buf, int len)
{
    if (len < 8) return;
    // If 9-byte report with Report ID prefix, skip byte 0
    if (len >= 9 && buf[1] == 0 && buf[2] == 0 && buf[0] <= 4) {
        buf++;
    }
    uint8_t mods = buf[0];
    const uint8_t *keys = &buf[2];
    bool shift = (mods & 0x22) != 0;
    bool ctrl  = (mods & 0x11) != 0;

    for (int i = 0; i < 6; i++) {
        uint8_t k = keys[i];
        if (k == 0 || k == 1) continue;
        bool was_down = false;
        for (int j = 0; j < 6; j++) {
            if (s_prev_keys[j] == k) { was_down = true; break; }
        }
        if (was_down) continue;

        uint8_t out_key = 0;
        if (ctrl && k == 0x06) out_key = BLE_KEY_CTRL_C;
        else if (ctrl && k == 0x0F) out_key = BLE_KEY_CTRL_L;
        else if (ctrl && k == 0x10) out_key = BLE_KEY_CTRL_M;
        else if (ctrl && k == 0x13) out_key = BLE_KEY_CTRL_P;
        else if (ctrl && k == 0x1A) out_key = BLE_KEY_CTRL_W;
        else if (k >= 0x04 && k <= 0x38) {
            out_key = (uint8_t)(shift ? HID_ASCII_HI[k - 0x04] : HID_ASCII_LO[k - 0x04]);
        } else if (k >= 0x3A && k <= 0x3E) {
            out_key = (uint8_t)(BLE_KEY_F1 + (k - 0x3A));
        } else if (k == 0x4F) out_key = BLE_KEY_RIGHT;
        else if (k == 0x50) out_key = BLE_KEY_LEFT;
        else if (k == 0x51) out_key = BLE_KEY_DOWN;
        else if (k == 0x52) out_key = BLE_KEY_UP;
        else if (k == 0x58) out_key = BLE_KEY_ENTER; // Keypad Enter

        if (out_key) {
            ble_hid_event_t ev = { .type = BLE_HID_EV_KEY, .key = out_key, .mods = mods };
            hid_q_push(&ev);
        }
    }
    memcpy(s_prev_keys, keys, 6);
}

static void parse_mouse_report(const uint8_t *buf, int len)
{
    if (len < 3) return;
    ble_hid_event_t ev = {
        .type = BLE_HID_EV_MOUSE,
        .buttons = buf[0] & 0x07,
        .dx = (int8_t)buf[1],
        .dy = (int8_t)buf[2],
    };
    hid_q_push(&ev);
}

static void subscribe_next_cccd(uint16_t conn_handle);

static int on_dsc_disc_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                          uint16_t chr_val_handle, const struct ble_gatt_dsc *dsc, void *arg)
{
    (void)chr_val_handle; (void)arg;
    if (error->status == 0 && dsc) {
        if (ble_uuid_u16(&dsc->uuid.u) == UUID_DSC_CCCD && s_hid_disc_idx < s_hid_sub_count) {
            s_hid_subs[s_hid_disc_idx].cccd_hdl = dsc->handle;
        }
        return 0;
    }
    if (s_hid_disc_idx < s_hid_sub_count && s_hid_subs[s_hid_disc_idx].cccd_hdl) {
        uint8_t val[2] = {0x01, 0x00};
        ble_gattc_write_flat(conn_handle, s_hid_subs[s_hid_disc_idx].cccd_hdl, val, sizeof(val), NULL, NULL);
    }
    s_hid_disc_idx++;
    subscribe_next_cccd(conn_handle);
    return 0;
}

static void subscribe_next_cccd(uint16_t conn_handle)
{
    while (s_hid_disc_idx < s_hid_sub_count) {
        hid_sub_t *s = &s_hid_subs[s_hid_disc_idx];
        if (s->val_hdl < s->end_hdl) {
            int rc = ble_gattc_disc_all_dscs(conn_handle, s->val_hdl, s->end_hdl, on_dsc_disc_cb, NULL);
            if (rc == 0) return;
        }
        s_hid_disc_idx++;
    }
    ESP_LOGI(TAG, "BLE HID Host ready (%d report endpoints subscribed for '%s')", s_hid_sub_count, s_bonded_name);
}

static int on_chr_disc_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                          const struct ble_gatt_chr *chr, void *arg)
{
    (void)arg;
    if (error->status == 0 && chr) {
        uint16_t u16 = ble_uuid_u16(&chr->uuid.u);
        if ((chr->properties & BLE_GATT_CHR_PROP_NOTIFY) &&
            (u16 == UUID_CHR_HID_REPORT || u16 == UUID_CHR_BOOT_KB_IN || u16 == UUID_CHR_BOOT_MS_IN)) {
            if (s_hid_sub_count > 0) {
                s_hid_subs[s_hid_sub_count - 1].end_hdl = chr->def_handle - 1;
            }
            if (s_hid_sub_count < HID_MAX_SUBS) {
                s_hid_subs[s_hid_sub_count].val_hdl = chr->val_handle;
                s_hid_subs[s_hid_sub_count].end_hdl = s_hid_svc_end;
                s_hid_subs[s_hid_sub_count].cccd_hdl = 0;
                s_hid_subs[s_hid_sub_count].uuid16 = u16;
                s_hid_sub_count++;
            }
        }
        return 0;
    }
    s_hid_disc_idx = 0;
    subscribe_next_cccd(conn_handle);
    return 0;
}

static int on_svc_disc_cb(uint16_t conn_handle, const struct ble_gatt_error *error,
                          const struct ble_gatt_svc *service, void *arg)
{
    (void)arg;
    if (error->status == 0 && service) {
        s_hid_svc_start = service->start_handle;
        s_hid_svc_end = service->end_handle;
        return 0;
    }
    if (s_hid_svc_start && s_hid_svc_end > s_hid_svc_start) {
        s_hid_sub_count = 0;
        ble_gattc_disc_all_chrs(conn_handle, s_hid_svc_start, s_hid_svc_end, on_chr_disc_cb, NULL);
    }
    return 0;
}

static int central_gap_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
        if (s_mode != BLE_MODE_HID_HOST || s_hid_conn != BLE_HS_CONN_HANDLE_NONE) return 0;

        bool match = false;
        char pname[24] = {0};

        // 1. Direct MAC address match FIRST (works even on ADV_DIRECT_IND with 0-byte payload!)
        if (!s_hid_pair_any && s_hid_has_bonded &&
            memcmp(event->disc.addr.val, s_bonded_addr.val, 6) == 0) {
            match = true;
        }

        struct ble_hs_adv_fields f;
        if (event->disc.length_data > 0 &&
            ble_hs_adv_parse_fields(&f, event->disc.data, event->disc.length_data) == 0) {
            if (f.name && f.name_len > 0) {
                int nl = f.name_len < 23 ? f.name_len : 23;
                memcpy(pname, f.name, nl);
                pname[nl] = '\0';
            }
            // 2. Fallback name match for custom BLE keyboards using rotating RPA addresses
            if (!match && !s_hid_pair_any && s_hid_has_bonded &&
                pname[0] && s_bonded_name[0] && strcmp(pname, s_bonded_name) == 0) {
                match = true;
            }
            if (!match && s_hid_pair_any) {
                for (int i = 0; i < f.num_uuids16; i++) {
                    if (ble_uuid_u16(&f.uuids16[i].u) == UUID_SVC_HID) { match = true; break; }
                }
                if (f.appearance_is_present &&
                    (f.appearance == 0x03C0 || f.appearance == 0x03C1 || f.appearance == 0x03C2)) {
                    match = true;
                }
            }
        }
        if (!match) return 0;

        ble_gap_disc_cancel();
        s_hid_scanning = false;
        snprintf(s_connecting_name, sizeof(s_connecting_name), "%s",
                 pname[0] ? pname : (s_bonded_name[0] ? s_bonded_name : "BLE Keyboard"));
        ESP_LOGI(TAG, "Connecting to BLE HID '%s'...", s_connecting_name);

        struct ble_gap_conn_params cp = {
            .scan_itvl = 0x0010, .scan_window = 0x0010,
            .itvl_min = 12, .itvl_max = 24, .latency = 0, .supervision_timeout = 400,
            .min_ce_len = 0, .max_ce_len = 0,
        };
        int rc = ble_gap_connect(s_own_addr_type, &event->disc.addr, 10000, &cp, central_gap_cb, NULL);
        if (rc != 0) {
            ESP_LOGW(TAG, "ble_gap_connect rc=%d", rc);
        }
        return 0;
    }

    case BLE_GAP_EVENT_DISC_COMPLETE:
        s_hid_scanning = false;
        s_hid_pair_any = false;
        if (s_hid_conn == BLE_HS_CONN_HANDLE_NONE && s_mode == BLE_MODE_HID_HOST) {
            wifi_portal_set_ble_coex(false);
        }
        return 0;

    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_hid_conn = event->connect.conn_handle;
            s_hid_pair_any = false;
            memset(s_prev_keys, 0, sizeof(s_prev_keys));
            struct ble_gap_conn_desc desc;
            if (ble_gap_conn_find(s_hid_conn, &desc) == 0) {
                nvs_save_bonded_hid(&desc.peer_id_addr, s_connecting_name);
            }
            ESP_LOGI(TAG, "BLE HID '%s' connected (hdl=%u) -> securing & discovering 0x1812",
                     s_bonded_name, (unsigned)s_hid_conn);
            ble_gap_security_initiate(s_hid_conn);
            s_hid_svc_start = s_hid_svc_end = 0;
            ble_gattc_disc_svc_by_uuid(s_hid_conn, BLE_UUID16_DECLARE(UUID_SVC_HID), on_svc_disc_cb, NULL);
        } else {
            s_hid_conn = BLE_HS_CONN_HANDLE_NONE;
            wifi_portal_set_ble_coex(false);
        }
        return 0;

    case BLE_GAP_EVENT_ENC_CHANGE:
        if (event->enc_change.status == 0 && s_hid_conn != BLE_HS_CONN_HANDLE_NONE && s_hid_sub_count == 0) {
            s_hid_svc_start = s_hid_svc_end = 0;
            ble_gattc_disc_svc_by_uuid(s_hid_conn, BLE_UUID16_DECLARE(UUID_SVC_HID), on_svc_disc_cb, NULL);
        }
        return 0;

    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        struct ble_gap_conn_desc desc;
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }

    case BLE_GAP_EVENT_NOTIFY_RX: {
        uint8_t buf[16];
        uint16_t len = OS_MBUF_PKTLEN(event->notify_rx.om);
        if (len > sizeof(buf)) len = sizeof(buf);
        ble_hs_mbuf_to_flat(event->notify_rx.om, buf, len, NULL);

        uint16_t u16 = UUID_CHR_HID_REPORT;
        for (int i = 0; i < s_hid_sub_count; i++) {
            if (s_hid_subs[i].val_hdl == event->notify_rx.attr_handle) {
                u16 = s_hid_subs[i].uuid16;
                break;
            }
        }
        if (u16 == UUID_CHR_BOOT_MS_IN || (len >= 3 && len <= 5)) {
            parse_mouse_report(buf, (int)len);
        } else if (len >= 8) {
            parse_keyboard_report(buf, (int)len);
        }
        return 0;
    }

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "BLE HID '%s' disconnected (reason=%d)", s_bonded_name, event->disconnect.reason);
        s_hid_conn = BLE_HS_CONN_HANDLE_NONE;
        s_hid_sub_count = 0;
        memset(s_prev_keys, 0, sizeof(s_prev_keys));
        if (s_mode == BLE_MODE_HID_HOST && s_hid_has_bonded) {
            start_hid_scan(false);
        } else {
            wifi_portal_set_ble_coex(false);
        }
        return 0;

    default:
        return 0;
    }
}

static void start_hid_scan(bool pair_any)
{
    if (!s_hs_synced || s_mode != BLE_MODE_HID_HOST) return;
    if (s_hid_conn != BLE_HS_CONN_HANDLE_NONE) return;
    if (!pair_any && !s_hid_has_bonded) return;

    ble_gap_disc_cancel();
    s_hid_pair_any = pair_any;
    s_hid_scanning = true;
    wifi_portal_set_ble_coex(true);

    struct ble_gap_disc_params dp = {
        .itvl = BLE_GAP_SCAN_ITVL_MS(60),
        .window = BLE_GAP_SCAN_WIN_MS(30),
        .filter_policy = BLE_HCI_SCAN_FILT_NO_WL,
        .limited = 0,
        .passive = 0, // Active scan receives scan-response names for RPA keyboards too!
        .filter_duplicates = 1,
    };
    int rc = ble_gap_disc(s_own_addr_type, pair_any ? 20000 : 6000, &dp, central_gap_cb, NULL);
    if (rc != 0) {
        s_hid_scanning = false;
        ESP_LOGW(TAG, "ble_gap_disc rc=%d", rc);
    } else {
        ESP_LOGI(TAG, "BLE HID scan started (%s)", pair_any ? "PAIR ANY 20s" : "RECONNECT BONDED 6s");
    }
}

void ble_hid_reconnect_tick(void)
{
    if (!s_hs_synced || s_mode != BLE_MODE_HID_HOST) return;
    if (!s_hid_has_bonded || s_hid_conn != BLE_HS_CONN_HANDLE_NONE || s_hid_scanning) return;
    start_hid_scan(false);
}

// ---------------------------------------------------------------------------
// Peripheral GAP Callback & Advertising (Headless Battery Service)

static int periph_gap_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_periph_conn = event->connect.conn_handle;
            ESP_LOGI(TAG, "BLE phone connected (hdl=%u)", (unsigned)s_periph_conn);
            ble_gap_security_initiate(s_periph_conn);
        } else {
            s_periph_conn = BLE_HS_CONN_HANDLE_NONE;
            if (s_mode == BLE_MODE_PERIPH_BATT) start_advertising();
        }
        return 0;

    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        struct ble_gap_conn_desc desc;
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }

    case BLE_GAP_EVENT_DISCONNECT:
        s_periph_conn = BLE_HS_CONN_HANDLE_NONE;
        s_notify_batt = false;
        s_notify_detail = false;
        if (s_mode == BLE_MODE_PERIPH_BATT) start_advertising();
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == s_batt_val_handle) {
            s_notify_batt = event->subscribe.cur_notify != 0;
            if (s_notify_batt && s_periph_conn != BLE_HS_CONN_HANDLE_NONE) {
                struct os_mbuf *om = ble_hs_mbuf_from_flat(&s_batt_pct, sizeof(s_batt_pct));
                if (om) ble_gatts_notify_custom(s_periph_conn, s_batt_val_handle, om);
            }
        } else if (event->subscribe.attr_handle == s_detail_val_handle) {
            s_notify_detail = event->subscribe.cur_notify != 0;
        }
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (s_mode == BLE_MODE_PERIPH_BATT) start_advertising();
        return 0;

    default:
        return 0;
    }
}

static void start_advertising(void)
{
    if (!s_hs_synced || s_mode != BLE_MODE_PERIPH_BATT) return;
    struct ble_hs_adv_fields fields;
    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.appearance = 0x0180;
    fields.appearance_is_present = 1;

    static const ble_uuid16_t adv_uuids[] = {
        BLE_UUID16_INIT(UUID_SVC_HID),
        BLE_UUID16_INIT(UUID_SVC_BATTERY),
    };
    fields.uuids16 = (ble_uuid16_t *)adv_uuids;
    fields.num_uuids16 = 2;
    fields.uuids16_is_complete = 1;
    fields.name = (uint8_t *)s_dev_name;
    fields.name_len = (uint8_t)strlen(s_dev_name);
    fields.name_is_complete = 1;

    if (ble_gap_adv_set_fields(&fields) != 0) return;

    struct ble_hs_adv_fields rsp;
    memset(&rsp, 0, sizeof(rsp));
    rsp.tx_pwr_lvl_is_present = 1;
    rsp.tx_pwr_lvl = BLE_HS_ADV_TX_PWR_LVL_AUTO;
    ble_gap_adv_rsp_set_fields(&rsp);

    struct ble_gap_adv_params adv_params;
    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    adv_params.itvl_min = BLE_GAP_ADV_ITVL_MS(150);
    adv_params.itvl_max = BLE_GAP_ADV_ITVL_MS(220);

    ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &adv_params, periph_gap_cb, NULL);
}

// ---------------------------------------------------------------------------
// Unified Auto-Mode Switcher & Public API

static void apply_mode_locked(ble_auto_mode_t new_mode)
{
    if (!s_hs_synced) return;

    // Tear down any previous activity cleanly (strictly 1 role at a time!)
    ble_gap_adv_stop();
    ble_gap_disc_cancel();
    s_hid_scanning = false;

    if (new_mode != BLE_MODE_PERIPH_BATT && s_periph_conn != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(s_periph_conn, BLE_ERR_REM_USER_CONN_TERM);
    }
    if (new_mode != BLE_MODE_HID_HOST && s_hid_conn != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(s_hid_conn, BLE_ERR_REM_USER_CONN_TERM);
    }

    if (new_mode == BLE_MODE_PERIPH_BATT) {
        wifi_portal_set_ble_coex(true);
        start_advertising();
        ESP_LOGI(TAG, "BLE Auto-Mode -> PERIPHERAL BATTERY (%s)", s_dev_name);
    } else if (new_mode == BLE_MODE_HID_HOST) {
        if (s_hid_has_bonded) {
            start_hid_scan(false);
        } else {
            wifi_portal_set_ble_coex(false);
        }
        ESP_LOGI(TAG, "BLE Auto-Mode -> HID HOST (Keyboard/Mouse)");
    } else {
        wifi_portal_set_ble_coex(false);
        ESP_LOGI(TAG, "BLE Auto-Mode -> OFF");
    }
}

void ble_set_auto_mode(ble_auto_mode_t mode)
{
    if (s_mode == mode) return;
    s_mode = mode;
    apply_mode_locked(mode);
}

void ble_battery_set_enabled(bool enable)
{
    ble_set_auto_mode(enable ? BLE_MODE_PERIPH_BATT : BLE_MODE_OFF);
}

void ble_hid_start_pair_scan(void)
{
    s_mode = BLE_MODE_HID_HOST;
    if (!s_hs_synced) return;
    ble_gap_adv_stop();
    if (s_periph_conn != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(s_periph_conn, BLE_ERR_REM_USER_CONN_TERM);
    }
    if (s_hid_conn != BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_terminate(s_hid_conn, BLE_ERR_REM_USER_CONN_TERM);
    }
    start_hid_scan(true);
}

void ble_hid_forget_and_pair(void)
{
    nvs_clear_bonded_hid();
    ble_hid_start_pair_scan();
}

static void ble_on_sync(void)
{
    if (ble_hs_util_ensure_addr(0) != 0) return;
    if (ble_hs_id_infer_auto(0, &s_own_addr_type) != 0) return;
    s_hs_synced = true;
    nvs_load_bonded_hid();
    apply_mode_locked(s_mode);
}

static void ble_on_reset(int reason)
{
    ESP_LOGW(TAG, "NimBLE reset reason=%d", reason);
}

static void nimble_host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t ble_battery_start(void)
{
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_BT);
    snprintf(s_dev_name, sizeof(s_dev_name), "Zorin-Deck-%02X%02X", mac[4], mac[5]);

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        return err;
    }

    ble_hs_cfg.sync_cb = ble_on_sync;
    ble_hs_cfg.reset_cb = ble_on_reset;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    ble_svc_gap_device_name_set(s_dev_name);
    ble_svc_gap_device_appearance_set(0x0180);

    int rc = ble_gatts_count_cfg(s_gatt_svcs);
    if (rc == 0) rc = ble_gatts_add_svcs(s_gatt_svcs);
    if (rc != 0) return ESP_FAIL;

    ble_store_config_init();
    nimble_port_freertos_init(nimble_host_task);
    return ESP_OK;
}

void ble_battery_update(uint8_t percent, uint16_t voltage_mv, bool present)
{
    if (percent > 100) percent = 100;
    s_batt_pct = percent;
    s_batt_mv = voltage_mv;
    s_batt_present = present;

    if (s_periph_conn == BLE_HS_CONN_HANDLE_NONE) return;
    if (s_notify_batt && s_batt_val_handle) {
        struct os_mbuf *om = ble_hs_mbuf_from_flat(&s_batt_pct, sizeof(s_batt_pct));
        if (om) ble_gatts_notify_custom(s_periph_conn, s_batt_val_handle, om);
    }
    if (s_notify_detail && s_detail_val_handle) {
        char buf[48];
        if (s_batt_present) snprintf(buf, sizeof(buf), "%.2fV %u%% (3S)", (float)s_batt_mv / 1000.0f, (unsigned)s_batt_pct);
        else snprintf(buf, sizeof(buf), "NO_SENSOR (USB/5V)");
        struct os_mbuf *om = ble_hs_mbuf_from_flat(buf, strlen(buf));
        if (om) ble_gatts_notify_custom(s_periph_conn, s_detail_val_handle, om);
    }
}

void ble_battery_get_status(bool *connected, bool *active, char *dev_name, size_t name_len)
{
    if (connected) *connected = (s_periph_conn != BLE_HS_CONN_HANDLE_NONE) || (s_hid_conn != BLE_HS_CONN_HANDLE_NONE);
    if (active) *active = (s_mode != BLE_MODE_OFF);
    if (dev_name && name_len > 0) snprintf(dev_name, name_len, "%s", s_dev_name);
}

void ble_hid_get_status(ble_hid_status_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->mode = s_mode;
    out->periph_connected = (s_periph_conn != BLE_HS_CONN_HANDLE_NONE);
    out->hid_connected = (s_hid_conn != BLE_HS_CONN_HANDLE_NONE);
    out->hid_scanning = s_hid_scanning;
    out->hid_has_bonded = s_hid_has_bonded;
    snprintf(out->dev_name, sizeof(out->dev_name), "%s", s_dev_name);
    snprintf(out->hid_peer_name, sizeof(out->hid_peer_name), "%s", s_bonded_name);
}
