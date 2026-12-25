#include <stdio.h>

#include "battery_mon.h"
#include "ble_battery.h"
#include "cloud_sync.h"
#include "deck_config.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mimo_usb_host.h"
#include "mission_state.h"
#include "ui_cockpit.h"
#include "ui_framebuffer.h"
#include "usb_uart_bridge.h"
#include "usbip_server.h"
#include "web_server.h"
#include "wifi_portal.h"

static const char *TAG = "main";

static void ui_display_task(void *arg)
{
    (void)arg;
    mimo_usb_set_ui_task(xTaskGetCurrentTaskHandle());

    uint32_t last_ver = 0;
    uint32_t last_uart_ver = 0;
    bool was_connected = false;
    bool was_dimmed = false;
    int no_mimo_ticks = 0;
    int mimo_on_ticks = 0;
    int tick = 0;

    for (;;) {
        bool touched = false;
        int tx = 0, ty = 0;
        while (mimo_usb_pop_touch(&tx, &ty)) {
            ui_cockpit_handle_touch(tx, ty);
            touched = true;
        }

        mimo_usb_status_t ms = {0};
        mimo_usb_get_status(&ms);
        bool just_plugged = ms.display_connected && !was_connected;
        was_connected = ms.display_connected;

        // Auto-stop Web Server 15s after Mimo display connects (saves ~12 KB internal DRAM),
        // unless user manually toggled Web: ON in Settings. Auto-restart if display disconnects.
        if (ms.display_connected) {
            if (mimo_on_ticks < 120) mimo_on_ticks++;
            if (mimo_on_ticks >= 100 && !ui_cockpit_web_forced() && web_server_is_running()) {
                web_server_stop();
            }
        } else {
            mimo_on_ticks = 0;
            if (!web_server_is_running()) {
                web_server_start();
            }
        }

        // BLE control: follow user toggle in Settings (BLE: ON/OFF).
        // When Mimo display is NOT connected for >4s, also allow BLE for standalone battery check.
        deck_config_t bcfg;
        deck_config_get(&bcfg);
        if (bcfg.ble_enabled) {
            ble_battery_set_enabled(true);
        } else if (ms.display_connected) {
            no_mimo_ticks = 0;
            ble_battery_set_enabled(false);
        } else {
            if (no_mimo_ticks < 30) no_mimo_ticks++;
            if (no_mimo_ticks >= 27) {
                ble_battery_set_enabled(true);
            }
        }

        bool dim_before = ui_cockpit_is_dimmed();
        bool just_woke = was_dimmed && !dim_before;

        uint32_t ver = mission_state_get_version();
        uint32_t uver = usb_uart_get_log_version();
        if (touched || ver != last_ver || uver != last_uart_ver || just_plugged || just_woke || (tick % 8 == 0)) {
            last_ver = ver;
            last_uart_ver = uver;
            ui_cockpit_render();
            // Also detect auto-wake triggered inside ui_cockpit_render() (e.g., incoming approval popup)
            bool dim_after = ui_cockpit_is_dimmed();
            if (dim_before && !dim_after) {
                just_woke = true;
            }
            was_dimmed = dim_after;
            if (ms.display_connected) {
                mimo_usb_flush_framebuffer(just_plugged || just_woke);
            }
        } else {
            was_dimmed = dim_before;
        }
        tick++;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(150));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== ESP32-S3 Zorin AI Mission Deck %s ===", DECK_FW_VERSION);

    ESP_ERROR_CHECK(wifi_portal_start());
    deck_config_init();
    mission_state_init();
    if (!ui_fb_init()) {
        ESP_LOGE(TAG, "PSRAM framebuffer init failed!");
    }
    ui_cockpit_init();

    // Start USB Host FIRST on Core 1 so Mimo 720-S DMA & interrupts initialize cleanly
    ESP_ERROR_CHECK(usb_uart_bridge_start());
    ESP_ERROR_CHECK(usbip_server_start());
    ESP_ERROR_CHECK(mimo_usb_host_start());
    ESP_ERROR_CHECK(web_server_start());
    ESP_ERROR_CHECK(cloud_sync_start());

    // Start 3S ADC monitor (GPIO 4) & NimBLE Battery Service (0x180F)
    if (ble_battery_start() != ESP_OK) {
        ESP_LOGW(TAG, "BLE Battery Service failed to start (continuing without BLE)");
    }
    if (battery_mon_start() != ESP_OK) {
        ESP_LOGW(TAG, "Battery ADC monitor failed to start");
    }

    xTaskCreatePinnedToCore(ui_display_task, "ui_disp", 8192, NULL, 4, NULL, 1);

    ESP_LOGI(TAG, "Ready! Open http://zorin-deck.local/ or http://192.168.4.1/");
}
