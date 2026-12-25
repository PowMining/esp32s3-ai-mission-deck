#!/usr/bin/env bash
# Zorin AI Mission Deck — 1-Command Setup for Zero-Touch Remote USB/IP + Service Controls
# Usage: sudo bash ~/.local/share/zorin-mission-deck-bridge/install-usbip-auto.sh
set -euo pipefail

TARGET_USER="${SUDO_USER:-$USER}"
if [[ "$EUID" -ne 0 ]]; then
  echo "Please run with sudo: sudo bash $0"
  exit 1
fi

echo "[1/4] Checking usbip binary & vhci-hcd kernel module..."
if ! command -v usbip >/dev/null 2>&1; then
  apt-get update -qq && apt-get install -y -qq linux-tools-generic hwdata || true
fi
modprobe vhci-hcd
echo "vhci-hcd" > /etc/modules-load.d/zorin-deck-usbip.conf
echo "  -> vhci-hcd loaded and persisted in /etc/modules-load.d/zorin-deck-usbip.conf"

echo "[2/4] Configuring minimal passwordless sudoers for user '${TARGET_USER}'..."
USBIP_BIN="$(command -v usbip || echo /usr/bin/usbip)"
SYSTEMCTL_BIN="$(command -v systemctl || echo /usr/bin/systemctl)"
cat > /etc/sudoers.d/zorin-deck-bridge <<EOF
# Managed by Zorin AI Mission Deck (allows zorin-deck-bridge.service auto USB/IP attach & service control)
${TARGET_USER} ALL=(root) NOPASSWD: ${USBIP_BIN} attach -r 127.0.0.1 -b *
${TARGET_USER} ALL=(root) NOPASSWD: ${USBIP_BIN} detach -p *
${TARGET_USER} ALL=(root) NOPASSWD: ${SYSTEMCTL_BIN} restart *
${TARGET_USER} ALL=(root) NOPASSWD: ${SYSTEMCTL_BIN} stop *
${TARGET_USER} ALL=(root) NOPASSWD: ${SYSTEMCTL_BIN} start *
EOF
chmod 440 /etc/sudoers.d/zorin-deck-bridge
visudo -cf /etc/sudoers.d/zorin-deck-bridge

echo "[3/4] Restarting zorin-deck-bridge.service for '${TARGET_USER}'..."
TARGET_UID="$(id -u "$TARGET_USER")"
sudo -u "$TARGET_USER" XDG_RUNTIME_DIR="/run/user/${TARGET_UID}" systemctl --user restart zorin-deck-bridge.service || true

echo "[4/4] Verification:"
lsmod | grep vhci_hcd && echo "  -> vhci_hcd ACTIVE"
echo "  -> Done! Remote USB devices plugged into ESP32-S3 Hub will now auto-attach to Zorin!"
