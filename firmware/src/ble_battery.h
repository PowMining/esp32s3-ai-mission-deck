#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

typedef enum {
    BLE_MODE_OFF = 0,
    BLE_MODE_PERIPH_BATT,   // Headless (no Mimo display): advertise 0x180F Battery % to phone
    BLE_MODE_HID_HOST,      // Display connected: connect to BLE HID Keyboard / Mouse
} ble_auto_mode_t;

typedef enum {
    BLE_HID_EV_KEY = 1,     // Printable ASCII char or special keycode
    BLE_HID_EV_MOUSE = 2,   // Relative mouse delta (dx, dy) + button bitmask
} ble_hid_ev_type_t;

// Special non-ASCII keycodes delivered in ble_hid_event_t.key
#define BLE_KEY_ENTER      0x0A
#define BLE_KEY_BACKSPACE  0x08
#define BLE_KEY_TAB        0x09
#define BLE_KEY_ESC        0x1B
#define BLE_KEY_F1         0x81
#define BLE_KEY_F2         0x82
#define BLE_KEY_F3         0x83
#define BLE_KEY_F4         0x84
#define BLE_KEY_F5         0x85
#define BLE_KEY_UP         0x90
#define BLE_KEY_DOWN       0x91
#define BLE_KEY_LEFT       0x92
#define BLE_KEY_RIGHT      0x93
#define BLE_KEY_CTRL_C     0x03
#define BLE_KEY_CTRL_L     0x0C
#define BLE_KEY_CTRL_M     0x0D
#define BLE_KEY_CTRL_P     0x10
#define BLE_KEY_CTRL_W     0x17

typedef struct {
    ble_hid_ev_type_t type;
    uint8_t key;        // ASCII or BLE_KEY_*
    uint8_t mods;       // HID modifier bitmask (0x01/0x10=Ctrl, 0x02/0x20=Shift, 0x04/0x40=Alt)
    int8_t dx;          // Mouse delta X
    int8_t dy;          // Mouse delta Y
    uint8_t buttons;    // Mouse buttons (bit 0 = Left, bit 1 = Right)
} ble_hid_event_t;

typedef struct {
    ble_auto_mode_t mode;
    bool periph_connected;
    bool hid_connected;
    bool hid_scanning;
    bool hid_has_bonded;
    char dev_name[32];
    char hid_peer_name[24];
} ble_hid_status_t;

esp_err_t ble_battery_start(void);
void ble_battery_set_enabled(bool enable); // Legacy wrapper -> PERIPH_BATT or OFF
void ble_set_auto_mode(ble_auto_mode_t mode);
void ble_hid_reconnect_tick(void);         // Periodic auto-reconnect to bonded KB/Mouse
void ble_hid_start_pair_scan(void);        // Trigger 20s active BLE HID Keyboard/Mouse pairing
void ble_hid_forget_and_pair(void);        // Disconnect + clear bonded KB/Mouse + start fresh scan
bool ble_hid_pop_event(ble_hid_event_t *out);
void ble_battery_update(uint8_t percent, uint16_t voltage_mv, bool present);
void ble_battery_get_status(bool *connected, bool *active, char *dev_name, size_t name_len);
void ble_hid_get_status(ble_hid_status_t *out);
