# Hướng dẫn cài đặt trên Server (`docs/SERVER_SETUP.md`)

Tài liệu này hướng dẫn chi tiết cách cài đặt và vận hành dịch vụ **`bridge`** trên máy chủ Linux (Ubuntu / Zorin OS / Debian / Raspberry Pi / macOS) để truyền dữ liệu hệ thống và điều khiển AI Agent (OpenCode, Antigravity hoặc bất kỳ script tùy chỉnh nào) lên màn hình **ESP32-S3 AI Mission Deck**.

---

## 1. Yêu cầu trên Server

- **Hệ điều hành:** Linux (Ubuntu / Zorin OS / Debian khuyến nghị) hoặc macOS.
- **Node.js ≥ 18** (`node -v`). Dịch vụ `bridge/index.mjs` viết bằng Node.js thuần (**0 thư viện ngoài / không cần `npm install`**).
- *(Tùy chọn)* **OpenCode** (hỗ trợ cả `v2.6.6+` dùng `/api/*` + Basic Auth lẫn bản `v1` cũ) chạy ở `http://127.0.0.1:4096`.
- *(Tùy chọn)* **Antigravity** (tự động đọc transcript tại `~/.gemini/antigravity/brain/`).
- *(Tùy chọn — nếu muốn theo dõi từ xa qua Internet)* **`cloudflared`** (Cloudflare Tunnel miễn phí, không giới hạn số request).

---

## 2. Cài đặt Mini Bridge Service (Chạy ngầm 24/7)

### Cách A: Cài tự động bằng script (Khuyên dùng)
```bash
git clone https://github.com/PowMining/esp32s3-ai-mission-deck.git
cd esp32s3-ai-mission-deck/bridge

# Cài chế độ Local LAN (mặc định, ESP32 tự kéo dữ liệu từ cổng :8787)
bash install.sh --mode lan --id my-server --token YOUR_SECRET_TOKEN
```
Script sẽ tự động:
1. Copy `index.mjs` và tạo `config.json` tại `~/.local/share/zorin-mission-deck-bridge/`.
2. Tạo và kích hoạt `systemd --user` service tên **`zorin-deck-bridge.service`**.
3. Bật `loginctl enable-linger` để service tự chạy cùng máy ngay cả khi chưa đăng nhập giao diện.

### Cách B: Chạy thử trực tiếp bằng tay
```bash
cd bridge
cp config.example.json config.json
nano config.json
node index.mjs
```

### Kiểm tra hoạt động của Bridge
```bash
systemctl --user status zorin-deck-bridge.service
curl -s http://127.0.0.1:8787/api/telemetry | head -c 400
```
Nếu thấy trả về JSON chứa `"ok": true, "online": true, "telemetry": {...}` là Bridge đã hoạt động chuẩn!

---

## 3. Cấu hình `config.json`

Tệp cấu hình nằm tại `~/.local/share/zorin-mission-deck-bridge/config.json`:

```json
{
  "mode": "lan",
  "relayUrl": "https://deck.your-domain.com",
  "deviceId": "my-server",
  "apiToken": "CHANGE_ME_STRONG_RANDOM_TOKEN",
  "esp32Url": "http://zorin-deck.local",
  "pushIntervalMs": 2000,
  "pollActionIntervalMs": 600,
  "hookPort": 8787,
  "opencodeApiUrl": "http://127.0.0.1:4096",
  "services": [
    { "name": "ollama", "systemd": "ollama" },
    { "name": "opencode", "process": "opencode" },
    { "name": "docker", "systemd": "docker" },
    { "name": "ssh", "systemd": "ssh" }
  ],
  "schedule": [
    { "time": "09:00", "title": "Daily Git Backup", "tag": "CRON", "highlight": false },
    { "time": "14:30", "title": "Firmware Build", "tag": "LAB", "highlight": true }
  ],
  "actions": {
    "antigravityApproveCmd": "",
    "antigravityRejectCmd": "",
    "antigravityStopCmd": ""
  }
}
```

### Kết nối với OpenCode `v2.6.6+`
- Bridge tự động gọi các endpoint mới `/api/session`, `/api/session/active`, `/api/permission/request`, `/api/session/{id}/permission/{reqId}/reply`, `/api/session/{id}/interrupt`.
- Nếu OpenCode bật mật khẩu server, Bridge **tự động đọc `OPENCODE_SERVER_PASSWORD`** từ `~/.config/opencode/server.env` (hoặc biến môi trường `OPENCODE_SERVER_PASSWORD`, hoặc trường `"opencodePassword"` trong `config.json`).

---

## 4. Chọn phương án kết nối ESP32 ↔ Server

### Phương án 1: Local LAN trực tiếp (Đơn giản nhất, độ trễ < 20ms)
- Trên Server: giữ `"mode": "lan"`, đảm bảo tường lửa mở cổng `8787/tcp` trong mạng LAN (`sudo ufw allow 8787/tcp`).
- Trên Web Settings của ESP32 (`http://<ESP32_IP>/`):
  - **Connection Mode:** `Local LAN Direct`
  - **Local LAN Server IP:** `<IP_MÁY_CHỦ>` (ví dụ `192.168.1.100`)
  - Bấm **Save Settings**.

### Phương án 2: Truy cập từ xa qua Internet bằng Cloudflare Tunnel (Khuyên dùng — 0 giới hạn request)
Thay vì dùng Cloudflare Workers (bị giới hạn 100.000 request/ngày ở gói Free), hãy dùng **Cloudflare Tunnel (`cloudflared`)** trỏ thẳng về cổng `127.0.0.1:8787`:

1. **Cài `cloudflared` trên Server Linux:**
   ```bash
   curl -L https://github.com/cloudflare/cloudflared/releases/latest/download/cloudflared-linux-amd64.deb -o /tmp/cloudflared.deb
   sudo dpkg -i /tmp/cloudflared.deb
   ```
2. **Đăng nhập & tạo Tunnel:**
   ```bash
   cloudflared tunnel login
   cloudflared tunnel create ai-mission-deck
   cloudflared tunnel route dns ai-mission-deck deck.your-domain.com
   ```
3. **Tạo file cấu hình `~/.cloudflared/config.yml`:**
   ```yaml
   tunnel: <TUNNEL_UUID>
   credentials-file: /home/<USER>/.cloudflared/<TUNNEL_UUID>.json
   ingress:
     - hostname: deck.your-domain.com
       service: http://127.0.0.1:8787
     - service: http_status:404
   ```
4. **Chạy Tunnel như dịch vụ ngầm `systemd --user`** (`~/.config/systemd/user/mission-deck-tunnel.service`):
   ```ini
   [Unit]
   Description=Cloudflare Tunnel for AI Mission Deck
   After=network-online.target

   [Service]
   ExecStart=/usr/bin/cloudflared tunnel run ai-mission-deck
   Restart=always
   RestartSec=5

   [Install]
   WantedBy=default.target
   ```
   ```bash
   systemctl --user daemon-reload
   systemctl --user enable --now mission-deck-tunnel.service
   ```
5. **Bảo mật tự động:** `bridge/index.mjs` tự kiểm tra header `CF-Connecting-IP` — mọi request đi qua Cloudflare Tunnel **bắt buộc** phải có `Authorization: Bearer <apiToken>` khớp với `apiToken` trong `config.json` (request thiếu token trả `401 Unauthorized`), trong khi mạng LAN nội bộ vẫn truy cập bình thường.
6. **Trên Web Settings của ESP32:**
   - **Connection Mode:** `Cloudflare Relay (Remote HTTPS)`
   - **Cloudflare Relay URL:** `https://deck.your-domain.com`
   - **API Token:** `<apiToken giống trong config.json>`
   - Bấm **Save Settings**.

*(Nếu không có domain riêng, bạn vẫn có thể deploy thư mục `cloud-relay/` lên Cloudflare Workers miễn phí bằng `npx wrangler deploy`).*

---

## 5. Tích hợp Custom AI Agent / Script qua Hook API

Bất kỳ script Python/Node/Bash nào trên Server đều có thể đẩy trạng thái hoặc bật **Popup xác nhận** lên màn hình Mimo 720-S bằng 1 lệnh `curl`:

```bash
# Đẩy 1 yêu cầu chờ duyệt lên màn hình (màn hình sẽ tự sáng nếu đang ngủ)
curl -X POST http://127.0.0.1:8787/hook/agent \
  -H "Content-Type: application/json" \
  -d '{
    "id": "deploy-job-1",
    "source": "CUSTOM",
    "title": "Production Deploy",
    "model": "CI-Bot",
    "state": "WAITING_APPROVAL",
    "prompt_title": "Confirm Deployment",
    "prompt_detail": "docker compose up -d --build",
    "approval_id": "apr-deploy-001"
  }'

# Chờ đọc quyết định người dùng bấm trên màn hình (approve / reject / stop)
curl -s http://127.0.0.1:8787/hook/decision/apr-deploy-001
```

---

## 6. Lệnh bảo trì & gỡ lỗi thường dùng

```bash
# Xem log realtime của Bridge
journalctl --user -u zorin-deck-bridge.service -f

# Khởi động lại Bridge sau khi sửa config.json
systemctl --user restart zorin-deck-bridge.service

# Kiểm tra dữ liệu Bridge đang phát cho ESP32
curl -s http://127.0.0.1:8787/api/telemetry | jq .
```
