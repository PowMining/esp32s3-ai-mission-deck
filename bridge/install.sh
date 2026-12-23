#!/usr/bin/env bash
set -euo pipefail

# One-line installer for Zorin Mission Deck Mini Service (Linux / Zorin OS)
# Example:
#   bash install.sh --mode cloud --relay https://zorin-mission-deck-relay.xxx.workers.dev --id zorin-main --token SECRET
#   bash install.sh --mode lan --esp http://zorin-deck.local

INSTALL_DIR="$HOME/.local/share/zorin-mission-deck-bridge"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

MODE="lan"
RELAY_URL=""
DEVICE_ID="$(hostname -s 2>/dev/null || echo zorin-main)"
API_TOKEN=""
ESP32_URL="http://zorin-deck.local"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --mode)  MODE="$2"; shift 2 ;;
    --relay) RELAY_URL="$2"; shift 2 ;;
    --id)    DEVICE_ID="$2"; shift 2 ;;
    --token) API_TOKEN="$2"; shift 2 ;;
    --esp)   ESP32_URL="$2"; shift 2 ;;
    *) shift ;;
  esac
done

NODE_BIN="$(command -v node 2>/dev/null || true)"
if [ -z "$NODE_BIN" ]; then
  NODE_BIN="$(ls -d "$HOME"/.nvm/versions/node/*/bin/node "$HOME"/.local/share/fnm/node-versions/*/installation/bin/node /usr/local/bin/node 2>/dev/null | tail -n 1 || true)"
fi
if [ -z "$NODE_BIN" ] || [ ! -x "$NODE_BIN" ]; then
  echo "[ERROR] Node.js (>= 18) is required. Install with: sudo apt install -y nodejs"
  exit 1
fi

mkdir -p "$INSTALL_DIR"
cp "$SCRIPT_DIR/index.mjs" "$INSTALL_DIR/index.mjs"
chmod +x "$INSTALL_DIR/index.mjs"

if [ ! -f "$INSTALL_DIR/config.json" ] || [ -n "$RELAY_URL" ] || [ -n "$API_TOKEN" ]; then
  cat > "$INSTALL_DIR/config.json" <<EOF
{
  "mode": "${MODE}",
  "relayUrl": "${RELAY_URL}",
  "deviceId": "${DEVICE_ID}",
  "apiToken": "${API_TOKEN}",
  "esp32Url": "${ESP32_URL}",
  "pushIntervalMs": 2000,
  "pollActionIntervalMs": 600,
  "hookPort": 8787,
  "opencodeApiUrl": "http://127.0.0.1:4096",
  "services": [
    { "name": "ollama", "systemd": "ollama" },
    { "name": "opencode", "process": "opencode" },
    { "name": "antigravity", "process": "antigravity" },
    { "name": "docker", "systemd": "docker" },
    { "name": "ssh", "systemd": "ssh" },
    { "name": "tailscaled", "systemd": "tailscaled" }
  ],
  "schedule": [
    { "time": "09:00", "title": "Daily Git Backup", "tag": "CRON", "highlight": false },
    { "time": "14:30", "title": "ESP32-S3 Firmware Build", "tag": "LAB", "highlight": true },
    { "time": "22:00", "title": "Nightly Zorin Backup", "tag": "AUTO", "highlight": false }
  ],
  "actions": {
    "antigravityApproveCmd": "",
    "antigravityRejectCmd": "",
    "antigravityStopCmd": ""
  }
}
EOF
fi

mkdir -p "$HOME/.config/systemd/user"
cat > "$HOME/.config/systemd/user/zorin-deck-bridge.service" <<EOF
[Unit]
Description=Zorin AI Mission Deck Bridge (ESP32-S3 + Mimo 720s)
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
WorkingDirectory=${INSTALL_DIR}
ExecStart=${NODE_BIN} ${INSTALL_DIR}/index.mjs
Restart=always
RestartSec=3

[Install]
WantedBy=default.target
EOF

systemctl --user daemon-reload
systemctl --user enable --now zorin-deck-bridge.service
loginctl enable-linger "$USER" 2>/dev/null || true

echo ""
echo "=== Zorin Mission Deck Bridge Installed ==="
echo "  Config : $INSTALL_DIR/config.json"
echo "  Mode   : $MODE"
echo "  Server : $DEVICE_ID"
echo "  Logs   : journalctl --user -u zorin-deck-bridge -f"
