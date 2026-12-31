#include <stdio.h>

#include "battery_mon.h"
#include "ble_battery.h"
#include "cloud_sync.h"
#include "deck_config.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mimo_usb_host.h"
#include "mission_state.h"
#include "remote_term.h"
#include "ui_cockpit.h"
#include "ui_framebuffer.h"
#include "usb_uart_bridge.h"
#include "web_server.h"
#include "wifi_portal.h"

static const char *TAG = "main";
static volatile TaskHandle_t s_ui_task_hdl = NULL;
static volatile int s_pending_boot_ev = 0;

void deck_clear_caches(bool include_uart)
{
    mission_state_clear_logs();
    web_server_clear_sessions();
    if (include_uart) {
        usb_uart_clear_log();
        remote_term_clear();
    }
    size_t int_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    size_t ps_free  = heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    ESP_LOGI(TAG, "Clear cache (%s): int_free=%u KB, psram_free=%u KB",
             include_uart ? "FULL" : "SOFT",
             (unsigned)(int_free / 1024),
             (unsigned)(ps_free / 1024));
}

// Onboard BOOT button (GPIO 0, active LOW):
// Runs on Core 0 with zero NVS/HTTP calls (only posts atomic event to 8KB ui_display_task!).
// - Short click (40ms..1.5s): switch tab (or wake screen)
// - Hold 5.0s (fires immediately!): force Web: ON
// - Hold 10.0s (fires immediately!): force Wi-Fi AP Mode ON + Web: ON
static void boot_btn_task(void *arg)
{
    (void)arg;
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << GPIO_NUM_0),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);

    bool pressed = false;
    bool fired_5s = false;
    bool fired_10s = false;
    int64_t down_ms = 0;

    for (;;) {
        bool low = (gpio_get_level(GPIO_NUM_0) == 0);
        int64_t now = esp_timer_get_time() / 1000;

        if (low && !pressed) {
            pressed = true;
            fired_5s = false;
            fired_10s = false;
            down_ms = now;
        } else if (low && pressed && !fired_5s && (now - down_ms) >= 5000) {
            fired_5s = true;
            s_pending_boot_ev = 2; // Hold 5s -> Web: ON
            if (s_ui_task_hdl) xTaskNotifyGive((TaskHandle_t)s_ui_task_hdl);
        } else if (low && pressed && !fired_10s && (now - down_ms) >= 10000) {
            fired_10s = true;
            s_pending_boot_ev = 3; // Hold 10s -> AP Mode ON + Web: ON
            if (s_ui_task_hdl) xTaskNotifyGive((TaskHandle_t)s_ui_task_hdl);
        } else if (!low && pressed) {
            int64_t held = now - down_ms;
            pressed = false;
            if (!fired_5s && !fired_10s && held >= 40 && held <= 1500) {
                s_pending_boot_ev = 1; // Short click -> Switch Tab / Wake
                if (s_ui_task_hdl) xTaskNotifyGive((TaskHandle_t)s_ui_task_hdl);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }
}

static void ui_display_task(void *arg)
{
    (void)arg;
    s_ui_task_hdl = xTaskGetCurrentTaskHandle();
    mimo_usb_set_ui_task(s_ui_task_hdl);

    uint32_t last_ver = 0;
    uint32_t last_uart_ver = 0;
    uint32_t last_rterm_ver = 0;
    bool was_connected = false;
    bool was_dimmed = false;
    bool term_session_armed = false;
    int no_mimo_ticks = 0;
    int mimo_on_ticks = 0;
    int tick = 0;
    int64_t last_wdog_ms = 0;
    int64_t last_soft_clean_ms = 0;

    for (;;) {
        bool touched = false;
        int bev = s_pending_boot_ev;
        if (bev != 0) {
            s_pending_boot_ev = 0;
            ui_cockpit_handle_boot_btn(bev);
            touched = true;
        }
        int tx = 0, ty = 0;
        while (mimo_usb_pop_touch(&tx, &ty)) {
            ui_cockpit_handle_touch(tx, ty);
            touched = true;
        }
        ble_hid_event_t hev;
        while (ble_hid_pop_event(&hev)) {
            ui_cockpit_handle_hid(&hev);
            touched = true;
        }

        mimo_usb_status_t ms = {0};
        mimo_usb_get_status(&ms);
        bool just_plugged = ms.display_connected && !was_connected;
        bool just_unplugged = !ms.display_connected && was_connected;
        was_connected = ms.display_connected;

        // Smooth Plug/Unplug State Machine (HW_MODE_DISPLAY <-> HW_MODE_HEADLESS)
        if (ms.display_connected) {
            no_mimo_ticks = 0;
            if (mimo_on_ticks < 120) mimo_on_ticks++;
            // Auto-stop Web Server 15s after Mimo display connects unless user forced Web: ON
            if (mimo_on_ticks >= 100 && !ui_cockpit_web_forced() && web_server_is_running()) {
                web_server_stop();
            }
            // Activate remote_term once user opens the Term tab, keep alive while switching tabs
            if (ui_cockpit_is_term_tab()) {
                term_session_armed = true;
            }
            remote_term_set_active(term_session_armed);

            // BLE in Display Mode: HID Host if enabled, else OFF (0% scanning overhead)
            deck_config_t bcfg;
            deck_config_get(&bcfg);
            if (bcfg.ble_enabled) {
                ble_set_auto_mode(BLE_MODE_HID_HOST);
                if ((tick % 80) == 15) {
                    ble_hid_reconnect_tick();
                }
            } else {
                ble_set_auto_mode(BLE_MODE_OFF);
            }
        } else {
            mimo_on_ticks = 0;
            if (just_unplugged || no_mimo_ticks == 20) {
                // Unplugged -> cleanly tear down remote terminal sockets & free RAM
                term_session_armed = false;
                remote_term_set_active(false);
            }
            if (!web_server_is_running()) {
                web_server_start();
            }
            if (no_mimo_ticks < 30) no_mimo_ticks++;
            if (no_mimo_ticks >= 24) {
                // Headless >3.5s -> enable BLE 3S Battery widget (0x180F)
                ble_set_auto_mode(BLE_MODE_PERIPH_BATT);
            }
        }

        // Anti-Crash Heap Watchdog (every 5s) + Periodic 15-min Soft Cache Clean
        int64_t now_ms = esp_timer_get_time() / 1000;
        if (now_ms - last_wdog_ms >= 5000) {
            last_wdog_ms = now_ms;
            size_t int_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            if (int_free < 14336) {
                ESP_LOGW(TAG, "Low internal DRAM (%u B < 14 KB) -> auto clear cache!", (unsigned)int_free);
                deck_clear_caches(false);
            }
        }
        if (now_ms - last_soft_clean_ms >= 900000LL) {
            last_soft_clean_ms = now_ms;
            deck_clear_caches(false);
        }

        bool dim_before = ui_cockpit_is_dimmed();
        bool just_woke = was_dimmed && !dim_before;

        uint32_t ver = mission_state_get_version();
        uint32_t uver = usb_uart_get_log_version();
        uint32_t rver = remote_term_get_version();
        int redraw_mod = ui_cockpit_is_term_tab() ? 3 : 8;
        if (touched || ver != last_ver || uver != last_uart_ver || rver != last_rterm_ver ||
            just_plugged || just_woke || (tick % redraw_mod == 0)) {
            last_ver = ver;
            last_uart_ver = uver;
            last_rterm_ver = rver;
            ui_cockpit_render();
            bool dim_after = ui_cockpit_is_dimmed();
            if (dim_before && !dim_after) {
                just_woke = true;
            }
            was_dimmed = dim_after;
            bool force_full = just_plugged || just_woke || ui_cockpit_consume_full_redraw();
            if (ms.display_connected) {
                mimo_usb_flush_framebuffer(force_full);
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
    ESP_LOGI(TAG, "=== ESP32-S3 Zorin AI Mission Deck %s (reset=%d) ===",
             DECK_FW_VERSION, (int)esp_reset_reason());

    ESP_ERROR_CHECK(wifi_portal_start());
    deck_config_init();
    mission_state_init();
    if (!ui_fb_init()) {
        ESP_LOGE(TAG, "PSRAM framebuffer init failed!");
    }
    ui_cockpit_init();

    // Start USB Host FIRST on Core 1 so Mimo 720-S DMA & interrupts initialize cleanly
    ESP_ERROR_CHECK(usb_uart_bridge_start());
    ESP_ERROR_CHECK(remote_term_start());
    ESP_ERROR_CHECK(mimo_usb_host_start());
    ESP_ERROR_CHECK(web_server_start());
    ESP_ERROR_CHECK(cloud_sync_start());

    // Start 3S ADC monitor (GPIO 2) & NimBLE Battery/HID Service
    if (ble_battery_start() != ESP_OK) {
        ESP_LOGW(TAG, "BLE Service failed to start (continuing without BLE)");
    }
    if (battery_mon_start() != ESP_OK) {
        ESP_LOGW(TAG, "Battery ADC monitor failed to start");
    }

    xTaskCreatePinnedToCore(ui_display_task, "ui_disp", 8192, NULL, 4, NULL, 1);
    xTaskCreatePinnedToCore(boot_btn_task, "boot_btn", 3072, NULL, 5, NULL, 0);

    ESP_LOGI(TAG, "Ready! Open http://zorin-deck.local/ or http://192.168.4.1/");
}
