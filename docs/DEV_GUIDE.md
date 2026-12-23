# Hướng dẫn phát triển tiếp (`docs/DEV_GUIDE.md`)

Tài liệu kỹ thuật dành cho lập trình viên / đối tác muốn pull mã nguồn về tùy biến giao diện, thêm tính năng mới hoặc hỗ trợ thêm nền tảng AI Agent khác.

---

## 1. Kiến trúc tổng thể & Phân bổ tài nguyên ESP32-S3-N16R8

ESP32-S3-N16R8 có **2 nhân CPU (Core 0 & Core 1)**, **320 KB RAM nội (Internal DRAM)**, **8 MB Octal PSRAM** và **16 MB QIO Flash**.

Để màn hình USB DisplayLink (`800×480 RGB565`), Wi-Fi HTTPS và Bluetooth BLE chạy song song **không bao giờ bị nghẽn hoặc thiếu RAM**, dự án áp dụng quy tắc phân tách nghiêm ngặt:

- **Core 1 (Display & USB Host Priority):**
  - `usb_lib`, `usb_cli`, `mimo_init` (`mimo_usb_host.c`): quản lý USB Host + External Hub nội bộ của Mimo 720-S.
  - `ui_disp` (`main.c`): xử lý chạm (`s_touch_q` + `xTaskNotifyGive` độ trễ < 1ms), vẽ framebuffer và đẩy khung hình nén RLX16 (`0xAF 0x6B`) sang DisplayLink (`~118 ms/frame`).
- **Core 0 (Networking, Sensors & BLE):**
  - Wi-Fi STA/AP (`wifi_portal.c`) + HTTP Web Server (`web_server.c`).
  - `cloud_sync` (`cloud_sync.c`): polling Keep-Alive tới Server / Cloudflare Tunnel và đẩy ngược hành động `approve/reject/stop`.
  - `batt_mon` (`battery_mon.c`): lấy mẫu ADC `GPIO 2` (16 mẫu trung bình + EMA) và cảm biến nhiệt độ CPU nội ESP32-S3 (`esp_driver_tsens`).
  - NimBLE Peripheral (`ble_battery.c`): chỉ chạy khi người dùng bật `BLE: ON` (hoặc khi rút màn hình > 4s).
- **Quản lý RAM (`firmware/sdkconfig.defaults`):**
  - Double framebuffer (`800×480×2 × 2 ≈ 1.5 MB`) nằm hoàn toàn trong **8 MB PSRAM**.
  - Đã bật `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=2048`, `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`, `CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL=y`, `CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP=y` để luôn giữ **~45–55 KB Internal DRAM trống** cho USB DMA & Wi-Fi.

---

## 2. Bản đồ mã nguồn (`firmware/src/`)

| Tệp | Vai trò |
|---|---|
| `main.c` | Khởi tạo hệ thống theo thứ tự (Wi-Fi → Config → State → PSRAM FB → USB Host → Web/Sync → BLE/ADC → `ui_display_task`). |
| `mimo_usb_host.c` | Driver USB Host cho DisplayLink DL-1x5 (`17e9:401a`, chuẩn Linux `udl_modeset.c` + RLX16 `0xAF 0x6B` + DPMS modeset wake) và cảm ứng e2i (`1ac7:0001`, `CLEAR_FEATURE EP 0x81`, ma trận hiệu chuẩn 5 điểm). |
| `ui_framebuffer.c` | Engine đồ họa 2D RGB565: vẽ bo góc khử răng cưa, chấm tròn AA, trộn alpha 4-bit cho font TrueType (`ui_fonts_aa.h`), dirty-row diff. |
| `ui_cockpit.c` | Toàn bộ giao diện 4 tab (`Overview`, `Agents`, `Services`, `Settings`), Top Bar (pin 3S, đồng hồ, IP), Popup duyệt lệnh, Auto-Sleep timer và xử lý tọa độ cảm ứng. |
| `mission_state.c` | Lưu trạng thái hệ thống/agent, hàng đợi action và bộ lọc chống lặp popup (`s_dismissed` TTL 20s). |
| `cloud_sync.c` | Đồng bộ HTTP/HTTPS **Keep-Alive** với Server Bridge / Cloudflare Tunnel. |
| `wifi_portal.c` | Quản lý Wi-Fi Multi-Profile (8 mạng NVS, Auto-Roaming), tự tắt SoftAP khi đã có STA và tự bật lại nếu mất mạng. |
| `web_server.c` & `web_ui.h` | Web Portal tích hợp (`/`), REST API (`/api/state`, `/api/config`, `/api/diag`, `/api/wifi/*`, `/api/ota/upload`). |
| `battery_mon.c` | Đo pin 3S1P 18650 qua `GPIO 2` (`ADC1_CH1`, `ADC_ATTEN_DB_6`, đường cong `9.0V–12.6V`) + cảm biến nhiệt độ CPU ESP32-S3. |
| `ble_battery.c` | NimBLE GATT Server phát `0x1812` (HID Consumer Control) + `0x180F` (Battery Level + `0x2904`) + lưu bond NVS (`ble_store_config_init`) cho Widget Pin iOS/Android. |
| `deck_config.c` | Lưu/đọc toàn bộ cấu hình người dùng bền vững trong NVS (`zdeck_cfg`). |

---

## 3. Quy trình Build, Nạp & Kiểm thử

### Build cục bộ
```bash
cd firmware
pio run -e esp32s3
```
*(Nếu bạn thay đổi `sdkconfig.defaults`, hãy xóa file `firmware/sdkconfig.esp32s3` trước khi chạy `pio run` để ESP-IDF sinh lại cấu hình mới).*

### Nạp lần đầu qua USB
```bash
pio run -e esp32s3 -t upload
pio device monitor -b 115200
```

### Nạp nhanh qua Wi-Fi OTA (không cần cắm cáp USB)
```bash
curl -X POST --data-binary @firmware/.pio/build/esp32s3/firmware.bin \
  http://<ESP32_IP>/api/ota/upload
```
Kiểm tra nhanh trạng thái phần cứng & RAM sau khi reboot:
```bash
curl -s http://<ESP32_IP>/api/diag
# Ví dụ kết quả:
# {"ver":"v2.8.3","dl":1,"tch":1,"blk":0,"fr":23,"int":45931,"psram":6752632,"batt":24,"mv":966,"esp_t":50.0,"ble_on":0,"ble":"Zorin-Deck-XXXX"}
```

### Xem trước giao diện không cần phần cứng
Mở trực tiếp tệp `simulator/index.html` bằng trình duyệt bất kỳ để xem mô phỏng bố cục 800×480.

---

## 4. Lưu ý quan trọng khi phát triển thêm

1. **Không tăng `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL` quá `2048`:** sẽ làm cạn Internal DRAM khi chạy đồng thời HTTPS TLS + BLE + USB Host.
2. **Wi-Fi + BLE Coexistence:** Khi BLE đang tắt, `wifi_portal_set_ble_coex(false)` đặt `WIFI_PS_NONE` cho tốc độ tối đa; khi BLE bật, bắt buộc chuyển sang `WIFI_PS_MIN_MODEM`.
3. **DisplayLink DPMS Wake:** Khi đánh thức màn hình từ `0x1F = 0x07` (`UDL_BLANKMODE_POWERDOWN`), bắt buộc gọi lại đầy đủ `dl_send_modeset()` + `mimo_usb_flush_framebuffer(true)` (đã cài sẵn trong `mimo_usb_host.c` & `main.c`).
4. **Hiệu chuẩn điện áp pin:** Nếu dùng cặp trở chia áp khác `100kΩ / 10kΩ`, chỉ cần thay đổi `BATT_DEFAULT_SCALE` trong `battery_mon.h` hoặc nhập trực tiếp trong Web Settings (**3S Battery Divider Scale**).

---

## 5. Gợi ý các hướng mở rộng cho phiên bản kế tiếp

- **Tự nhận diện đang sạc pin 3S:** phát hiện bước nhảy điện áp `+0.3V` trên `GPIO 2` (hoặc thêm chân sense) để hiện biểu tượng tia sét ⚡ cạnh icon pin.
- **Nút "Approve Always" trên Popup:** gửi `{"reply": "always"}` tới OpenCode cho các lệnh lặp lại.
- **Chuyển nhanh nhiều Server ngay trên màn hình cảm ứng:** lưu danh sách 2–3 server profile trong NVS để chạm chuyển đổi trực tiếp.
- **Hỗ trợ thêm AI Agent:** Claude Code, Cursor, Codex CLI hoặc n8n workflow qua endpoint `/hook/agent` của `bridge/index.mjs`.
