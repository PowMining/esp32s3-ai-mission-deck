# ESP32-S3 AI Mission Control Deck (`v2.8.3`)

Bảng điều khiển & giám sát máy chủ Linux / AI Agent từ xa chạy trên **ESP32-S3-N16R8** kết nối trực tiếp màn hình cảm ứng USB **Mimo 720-S (UM-720S, 800×480)** qua USB Host (DisplayLink `17e9:401a` + cảm ứng e2i `1ac7:0001`).

> **Độc lập hoàn toàn (Decoupled Architecture):** Firmware ESP32-S3 và dịch vụ Mini Bridge trên Server tách riêng nhau. Có thể đổi máy chủ, đổi domain, đổi token hoặc chuyển LAN ↔ Remote ngay trong Web Settings mà **không cần build lại firmware**.

---

## Tính năng chính (`v2.8.3`)

- **Giám sát máy chủ Realtime:** CPU %, biểu đồ sparkline, nhiệt độ CPU thật (`coretemp` / `x86_pkg_temp`), RAM, ổ đĩa, lưu lượng mạng, trạng thái dịch vụ `systemd` và lịch trình.
- **Điều khiển AI Agents (OpenCode `v2.6.6+` & Antigravity):**
  - Hiển thị danh sách Agent đang chạy (`THINKING`, `BUILDING`, `RUNNING`, `WAITING_APPROVAL`, `DONE`, `ERROR`).
  - **Popup duyệt lệnh cảm ứng trực tiếp:** Khi Agent xin quyền chạy lệnh hoặc truy cập file, màn hình **tự bật sáng** (DisplayLink DPMS modeset wake), hiện đầy đủ nội dung yêu cầu với font nhỏ sắc nét, chạm thẳng **Approve / Reject / Stop** trên màn hình (kèm bộ lọc chống lặp popup 20s).
- **Giao diện HD sắc nét phong cách Apple Dark Mode:**
  - Bộ 4 font khử răng cưa 4-bit gamma-boosted (`Montserrat`, `Inter`, `JetBrains Mono`, `Classic Pixel`) đổi ngay bằng menu xổ xuống trên màn hình cảm ứng.
  - Tự tắt đèn màn hình tiết kiệm pin (**Auto-Sleep: `5m / 10m / 30m / Off`**).
- **Tối ưu phần cứng ESP32-S3-N16R8:**
  - Chuyển bộ đệm `mbedTLS`, `NimBLE`, `lwIP` và double framebuffer sang **8 MB OPI PSRAM**, giữ >45 KB RAM nội cho USB Host.
  - **Multi-Wi-Fi Auto-Roaming** (lưu tối đa 8 mạng Wi-Fi), tự tắt SoftAP khi đã kết nối Wi-Fi STA (tự bật lại khi mất mạng).
  - **Cập nhật Firmware không dây Wi-Fi OTA** (`POST /api/ota/upload`).
  - Cảm biến **nhiệt độ CPU nội ESP32-S3** (`esp_driver_tsens`).
- **Hỗ trợ nguồn Pin di động 3S1P 18650 + Bluetooth BLE:**
  - Đo điện áp khối pin 3S qua chân **`GPIO 2`** (`ADC1_CH1`, cầu phân áp `100kΩ / 10kΩ`, đường cong xả có tải `9.0V = 0%` → `12.6V = 100%`).
  - Nút bật/tắt **Bluetooth BLE** trong Settings: phát chuẩn **HID Consumer Control (`0x1812`) + Battery Service (`0x180F`)** với ghép đôi NVS để iPhone (Widget Pin) và Android xem trực tiếp `%` pin còn lại của box.

---

## Phần cứng & Đấu nối

| Thành phần | Thông số khuyến nghị |
|---|---|
| Vi điều khiển | **ESP32-S3-N16R8** (16 MB QIO Flash, 8 MB Octal PSRAM) |
| Màn hình | **Mimo 720-S (UM-720S)** 7" 800×480 (DisplayLink `17e9:401a` + e2i Touch `1ac7:0001`) |
| Nguồn di động (tùy chọn) | Pin **3S1P 18650** (`9.0V–12.6V`) + mạch hạ áp **Buck 5V (≥ 2A)** hàn vào chân `5V (Vin)` & `GND` |
| Cầu phân áp đo pin 3S (tùy chọn) | Trở **`100 kΩ`** nối `+12V` pin 3S ↔ **`GPIO 2`** ↔ Trở **`10 kΩ`** nối `GND` (áp tối đa `1.15V` tại `12.6V`, an toàn tuyệt đối cho ESP32-S3) |

> **Lưu ý nguồn USB cho Mimo 720-S:** Màn hình Mimo 720-S tiêu thụ ~`5V / 0.8–1.0A`. Nếu cấp nguồn qua chân `Vin (5V)` từ mạch Buck 5V, cần hàn nối cầu nguồn **USB-OTG (`IN-OUT`)** trên board ESP32-S3 để cấp đủ dòng 5V ra cổng OTG (không cắm song song nguồn ngoài vào cổng COM khi đã hàn cầu nguồn).

---

## Cấu trúc dự án

```text
esp32s3-ai-mission-deck/
├── firmware/          # Firmware ESP-IDF / PlatformIO cho ESP32-S3-N16R8
│   ├── src/           # Mã nguồn C (USB Host, UI, BLE, ADC, Cloud Sync, Web UI)
│   ├── platformio.ini
│   ├── partitions.csv # Dual OTA partitions (3.5 MB x 2)
│   └── sdkconfig.defaults
├── bridge/            # Mini Server Service (Node.js >= 18, 0 dependencies)
│   ├── index.mjs      # Thu thập telemetry + OpenCode v2.6.6 / Antigravity + Action executor
│   ├── install.sh     # Script cài nhanh systemd user service
│   └── config.example.json
├── cloud-relay/       # (Tùy chọn) Cloudflare Worker + Durable Object Relay
├── simulator/         # Bộ giả lập giao diện 800x480 chạy trực tiếp trên trình duyệt
└── docs/
    ├── SERVER_SETUP.md  # Hướng dẫn chi tiết cài đặt trên Server (LAN + Cloudflare Tunnel)
    └── DEV_GUIDE.md     # Hướng dẫn kiến trúc code, build, OTA và phát triển tiếp
```

---

## Bắt đầu nhanh (Quick Start)

### Bước 1: Build & Nạp Firmware lên ESP32-S3-N16R8
Yêu cầu đã cài [PlatformIO CLI](https://platformio.org/install/cli):
```bash
cd firmware
pio run -e esp32s3
pio run -e esp32s3 -t upload
```
*(Các lần cập nhật sau có thể nạp không dây qua Wi-Fi OTA bằng `curl -X POST --data-binary @.pio/build/esp32s3/firmware.bin http://<ESP32_IP>/api/ota/upload` hoặc upload trực tiếp trong Web UI).*

### Bước 2: Cài dịch vụ Bridge trên Server Linux
Xem hướng dẫn đầy đủ tại **[docs/SERVER_SETUP.md](docs/SERVER_SETUP.md)**:
```bash
cd bridge
bash install.sh --mode lan --id my-server
```

### Bước 3: Kết nối Wi-Fi & Cấu hình ESP32-S3
1. Khi mới nạp, ESP32-S3 phát Wi-Fi **`Zorin-Deck-XXXX`** (không mật khẩu).
2. Kết nối điện thoại/máy tính vào Wi-Fi đó và mở `http://192.168.4.1/`.
3. Vào tab **Settings** → **Scan Wi-Fi** → kết nối mạng Wi-Fi của bạn.
4. Nhập **Local LAN Server IP** (ví dụ `192.168.1.100`) hoặc chuyển **Cloud Mode** nhập URL **Cloudflare Tunnel** (`https://deck.your-domain.com`) + **API Token** → bấm **Save Settings**.

---

## Tài liệu chi tiết cho đối tác phát triển

- **[docs/SERVER_SETUP.md](docs/SERVER_SETUP.md)** — Cài đặt chi tiết trên Server (Node.js, systemd, OpenCode v2.6.6, Antigravity, Cloudflare Tunnel miễn phí, Custom Hooks).
- **[docs/DEV_GUIDE.md](docs/DEV_GUIDE.md)** — Bản đồ mã nguồn, kiến trúc Core 0/1 & PSRAM, cách thêm tính năng mới, OTA và mô phỏng UI.
