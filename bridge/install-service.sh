#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
if [ ! -f "$DIR/config.json" ]; then
  cp "$DIR/config.example.json" "$DIR/config.json"
  echo "Created $DIR/config.json — please edit mode, deviceId, and apiToken."
fi

mkdir -p "$HOME/.config/systemd/user"
sed "s|__BRIDGE_DIR__|$DIR|g" \
  "$DIR/zorin-deck-bridge.service" > "$HOME/.config/systemd/user/zorin-deck-bridge.service"

systemctl --user daemon-reload
systemctl --user enable --now zorin-deck-bridge.service
systemctl --user status zorin-deck-bridge.service --no-pager || true
