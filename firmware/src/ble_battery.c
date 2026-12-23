#include "ble_battery.h"

#include <stdio.h>
#include <string.h>

#include "deck_config.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "wifi_portal.h"

void ble_store_config_init(void);

static const char *TAG = "ble_batt";

// Standard Bluetooth SIG UUIDs
#define UUID_SVC_BATTERY       0x180F
#define UUID_CHR_BATTERY_LVL   0x2A19
#define UUID_CHR_BATT_DETAIL   0xFF10
#define UUID_DSC_PRES_FMT      0x2904

// Characteristic Presentation Format for Battery Level (uint8, percentage 0x27AD)
static const uint8_t BATT_PRES_FMT[7] = {0x04, 0x00, 0xAD, 0x27, 0x01, 0x00, 0x00};

#define UUID_SVC_DEV_INFO      0x180A
#define UUID_CHR_MFG_NAME      0x2A29
#define UUID_CHR_MODEL_NUM     0x2A24
#define UUID_CHR_FW_REV        0x2A26
#define UUID_CHR_PNP_ID        0x2A50

// HID over GATT (0x1812) makes Zorin-Deck appear natively in iPhone & Android
// Settings -> Bluetooth AND exposes 3S Battery % in native Battery Widgets!
// Using Consumer Control (Usage Page 0x0C) keeps the phone's on-screen keyboard working.
#define UUID_SVC_HID           0x1812
#define UUID_CHR_HID_INFO      0x2A4A
#define UUID_CHR_REPORT_MAP    0x2A4B
#define UUID_CHR_HID_CTRL_PT   0x2A4C
#define UUID_CHR_HID_REPORT    0x2A4D
#define UUID_CHR_PROTOCOL_MODE 0x2A4E
#define UUID_DSC_REPORT_REF    0x2908

static const uint8_t HID_INFO_VAL[4] = {0x11, 0x01, 0x00, 0x02}; // USB HID v1.11, normally connectable
static const uint8_t HID_PNP_ID[7]   = {0x02, 0xE5, 0x02, 0x01, 0x00, 0x10, 0x01};
static const uint8_t HID_REPORT_REF[2] = {0x01, 0x01}; // Report ID 1, Input
static const uint8_t HID_REPORT_MAP[] = {
    0x05, 0x0C,       // Usage Page (Consumer)
    0x09, 0x01,       // Usage (Consumer Control)
    0xA1, 0x01,       // Collection (Application)
    0x85, 0x01,       //   Report ID (1)
    0x15, 0x00,       //   Logical Minimum (0)
    0x25, 0x01,       //   Logical Maximum (1)
    0x75, 0x01,       //   Report Size (1)
    0x95, 0x08,       //   Report Count (8)
    0x09, 0xE9,       //   Usage (Volume Increment)
    0x81, 0x02,       //   Input (Data,Var,Abs)
    0xC0              // End Collection
};

static char s_dev_name[32] = "Zorin-Deck";
static uint8_t s_own_addr_type = 0;
static uint8_t s_batt_pct = 0;
static uint16_t s_batt_mv = 0;
static bool s_batt_present = false;
static uint8_t s_hid_proto_mode = 1; // Report Protocol
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_batt_val_handle = 0;
static uint16_t s_detail_val_handle = 0;
static uint16_t s_hid_rep_handle = 0;
static bool s_notify_batt = false;
static bool s_notify_detail = false;
static volatile bool s_hs_synced = false;
static volatile bool s_ble_enabled = false;

static void start_advertising(void);

static int gatt_batt_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                               struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_DSC) {
        int rc = os_mbuf_append(ctxt->om, BATT_PRES_FMT, sizeof(BATT_PRES_FMT));
        return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    uint16_t uuid16 = ble_uuid_u16(ctxt->chr->uuid);
    if (uuid16 == UUID_CHR_BATTERY_LVL) {
        int rc = os_mbuf_append(ctxt->om, &s_batt_pct, sizeof(s_batt_pct));
        return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    if (uuid16 == UUID_CHR_BATT_DETAIL) {
        char buf[48];
        if (s_batt_present) {
            snprintf(buf, sizeof(buf), "%.2fV %u%% (3S)", (float)s_batt_mv / 1000.0f, (unsigned)s_batt_pct);
        } else {
            snprintf(buf, sizeof(buf), "NO_SENSOR (USB/5V)");
        }
        int rc = os_mbuf_append(ctxt->om, buf, (uint16_t)strlen(buf));
        return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    return BLE_ATT_ERR_UNLIKELY;
}

static int gatt_devinfo_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                                  struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    uint16_t uuid16 = ble_uuid_u16(ctxt->chr->uuid);
    if (uuid16 == UUID_CHR_PNP_ID) {
        int rc = os_mbuf_append(ctxt->om, HID_PNP_ID, sizeof(HID_PNP_ID));
        return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    const char *val = "";
    switch (uuid16) {
    case UUID_CHR_MFG_NAME:  val = "Zorin Mission Deck"; break;
    case UUID_CHR_MODEL_NUM: val = "ESP32-S3-3S-Deck"; break;
    case UUID_CHR_FW_REV:    val = DECK_FW_VERSION; break;
    default: return BLE_ATT_ERR_UNLIKELY;
    }
    int rc = os_mbuf_append(ctxt->om, val, (uint16_t)strlen(val));
    return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int gatt_hid_access_cb(uint16_t conn_handle, uint16_t attr_handle,
                              struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_DSC) {
        int rc = os_mbuf_append(ctxt->om, HID_REPORT_REF, sizeof(HID_REPORT_REF));
        return rc == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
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
        if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
            if (OS_MBUF_PKTLEN(ctxt->om) >= 1) {
                ble_hs_mbuf_to_flat(ctxt->om, &s_hid_proto_mode, 1, NULL);
            }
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
                    {
                        .uuid = BLE_UUID16_DECLARE(UUID_DSC_PRES_FMT),
                        .att_flags = BLE_ATT_F_READ,
                        .access_cb = gatt_batt_access_cb,
                    },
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
            {
                .uuid = BLE_UUID16_DECLARE(UUID_CHR_HID_INFO),
                .access_cb = gatt_hid_access_cb,
                .flags = BLE_GATT_CHR_F_READ,
            },
            {
                .uuid = BLE_UUID16_DECLARE(UUID_CHR_REPORT_MAP),
                .access_cb = gatt_hid_access_cb,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC,
            },
            {
                .uuid = BLE_UUID16_DECLARE(UUID_CHR_HID_CTRL_PT),
                .access_cb = gatt_hid_access_cb,
                .flags = BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = BLE_UUID16_DECLARE(UUID_CHR_PROTOCOL_MODE),
                .access_cb = gatt_hid_access_cb,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = BLE_UUID16_DECLARE(UUID_CHR_HID_REPORT),
                .access_cb = gatt_hid_access_cb,
                .val_handle = &s_hid_rep_handle,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_READ_ENC,
                .descriptors = (struct ble_gatt_dsc_def[]) {
                    {
                        .uuid = BLE_UUID16_DECLARE(UUID_DSC_REPORT_REF),
                        .att_flags = BLE_ATT_F_READ,
                        .access_cb = gatt_hid_access_cb,
                    },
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
            {
                .uuid = BLE_UUID16_DECLARE(UUID_CHR_MFG_NAME),
                .access_cb = gatt_devinfo_access_cb,
                .flags = BLE_GATT_CHR_F_READ,
            },
            {
                .uuid = BLE_UUID16_DECLARE(UUID_CHR_MODEL_NUM),
                .access_cb = gatt_devinfo_access_cb,
                .flags = BLE_GATT_CHR_F_READ,
            },
            {
                .uuid = BLE_UUID16_DECLARE(UUID_CHR_FW_REV),
                .access_cb = gatt_devinfo_access_cb,
                .flags = BLE_GATT_CHR_F_READ,
            },
            {
                .uuid = BLE_UUID16_DECLARE(UUID_CHR_PNP_ID),
                .access_cb = gatt_devinfo_access_cb,
                .flags = BLE_GATT_CHR_F_READ,
            },
            { 0 }
        },
    },
    { 0 }
};

static int gap_event_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn_handle = event->connect.conn_handle;
            ESP_LOGI(TAG, "BLE phone connected (handle=%u), initiating encrypted pairing...", (unsigned)s_conn_handle);
            // iOS Batteries Widget requires an encrypted/bonded HID connection to display 0x180F %
            ble_gap_security_initiate(s_conn_handle);
        } else {
            s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
            if (s_ble_enabled) start_advertising();
        }
        return 0;

    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI(TAG, "BLE encryption changed status=%d", event->enc_change.status);
        return 0;

    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        struct ble_gap_conn_desc desc;
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "BLE phone disconnected (reason=%d)", event->disconnect.reason);
        s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        s_notify_batt = false;
        s_notify_detail = false;
        if (s_ble_enabled) start_advertising();
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == s_batt_val_handle) {
            s_notify_batt = event->subscribe.cur_notify != 0;
            if (s_notify_batt && s_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
                struct os_mbuf *om = ble_hs_mbuf_from_flat(&s_batt_pct, sizeof(s_batt_pct));
                if (om) ble_gatts_notify_custom(s_conn_handle, s_batt_val_handle, om);
            }
        } else if (event->subscribe.attr_handle == s_detail_val_handle) {
            s_notify_detail = event->subscribe.cur_notify != 0;
        }
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (s_ble_enabled) start_advertising();
        return 0;

    default:
        return 0;
    }
}

static void start_advertising(void)
{
    // Primary ADV packet (29 bytes <= 31B max): Flags(3) + Appearance(4) + UUIDs(6) + Name(<=17)
    struct ble_hs_adv_fields fields;
    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.appearance = 0x0180; // Generic Remote Control (Consumer HID)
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

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGW(TAG, "ble_gap_adv_set_fields rc=%d", rc);
        return;
    }

    struct ble_hs_adv_fields rsp;
    memset(&rsp, 0, sizeof(rsp));
    rsp.tx_pwr_lvl_is_present = 1;
    rsp.tx_pwr_lvl = BLE_HS_ADV_TX_PWR_LVL_AUTO;
    ble_gap_adv_rsp_set_fields(&rsp);

    struct ble_gap_adv_params adv_params;
    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    // Fast 150-220ms interval so iPhone/Android Bluetooth Settings discovers immediately!
    adv_params.itvl_min = BLE_GAP_ADV_ITVL_MS(150);
    adv_params.itvl_max = BLE_GAP_ADV_ITVL_MS(220);

    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &adv_params, gap_event_cb, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY) {
        ESP_LOGW(TAG, "ble_gap_adv_start rc=%d", rc);
    }
}

static void ble_on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_hs_util_ensure_addr failed: %d", rc);
        return;
    }
    rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_hs_id_infer_auto failed: %d", rc);
        return;
    }
    s_hs_synced = true;
    if (s_ble_enabled) {
        wifi_portal_set_ble_coex(true);
        start_advertising();
        ESP_LOGI(TAG, "BLE HID+Battery (0x1812/0x180F) advertising as '%s'", s_dev_name);
    } else {
        ESP_LOGI(TAG, "BLE '%s' standing by (OFF in Settings)", s_dev_name);
    }
}

void ble_battery_set_enabled(bool enable)
{
    if (s_ble_enabled == enable) return;
    s_ble_enabled = enable;
    if (!s_hs_synced) return;

    if (enable) {
        wifi_portal_set_ble_coex(true);
        start_advertising();
        ESP_LOGI(TAG, "BLE '%s' ENABLED (0x1812 HID + 0x180F Battery)", s_dev_name);
    } else {
        ble_gap_adv_stop();
        if (s_conn_handle != BLE_HS_CONN_HANDLE_NONE) {
            ble_gap_terminate(s_conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        }
        wifi_portal_set_ble_coex(false);
        ESP_LOGI(TAG, "BLE PAUSED (100%% Wi-Fi/Display priority)");
    }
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
    // Enable Just-Works BLE pairing/bonding for native iOS/Android HID+Battery connection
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
    if (rc == 0) {
        rc = ble_gatts_add_svcs(s_gatt_svcs);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_add_svcs failed: %d", rc);
        return ESP_FAIL;
    }

    // Initialize NimBLE NVS bond key store (required for iOS/Android BLE pairing!)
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

    if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE) return;

    if (s_notify_batt && s_batt_val_handle) {
        struct os_mbuf *om = ble_hs_mbuf_from_flat(&s_batt_pct, sizeof(s_batt_pct));
        if (om) {
            ble_gatts_notify_custom(s_conn_handle, s_batt_val_handle, om);
        }
    }
    if (s_notify_detail && s_detail_val_handle) {
        char buf[48];
        if (s_batt_present) {
            snprintf(buf, sizeof(buf), "%.2fV %u%% (3S)", (float)s_batt_mv / 1000.0f, (unsigned)s_batt_pct);
        } else {
            snprintf(buf, sizeof(buf), "NO_SENSOR (USB/5V)");
        }
        struct os_mbuf *om = ble_hs_mbuf_from_flat(buf, strlen(buf));
        if (om) {
            ble_gatts_notify_custom(s_conn_handle, s_detail_val_handle, om);
        }
    }
}

void ble_battery_get_status(bool *connected, bool *active, char *dev_name, size_t name_len)
{
    if (connected) *connected = (s_conn_handle != BLE_HS_CONN_HANDLE_NONE);
    if (active) *active = s_ble_enabled;
    if (dev_name && name_len > 0) snprintf(dev_name, name_len, "%s", s_dev_name);
}
