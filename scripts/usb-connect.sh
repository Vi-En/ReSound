#!/usr/bin/env bash
set -euo pipefail

PORT="${1:-59100}"

echo "=== ReSound USB Low-Latency Connector ==="

if command -v adb >/dev/null 2>&1; then
    if adb get-state >/dev/null 2>&1; then
        adb reverse "tcp:${PORT}" "tcp:${PORT}"
        echo "ADB reverse tunnel established: Android 127.0.0.1:${PORT} -> PC 127.0.0.1:${PORT}"
        echo "In the ReSound Android app, tap 'USB Cable (ADB)' and press Connect."
        exit 0
    else
        echo "No ADB device detected (ensure USB Debugging is enabled on your phone)."
    fi
else
    echo "adb not installed (on Arch/CachyOS run: sudo pacman -S android-tools)."
fi

# Fallback: detect Android USB tethering interface (rndis0 / usb0 / enp*u*)
if command -v ip >/dev/null 2>&1; then
    TETHER_IP=$(ip -4 -o addr show 2>/dev/null | awk '$2 ~ /^(usb|rndis|enp.*u)/ {print $4}' | cut -d/ -f1 | head -n1 || true)
    if [[ -n "${TETHER_IP}" ]]; then
        echo "Detected USB tethering IP on this PC: ${TETHER_IP}"
        echo "In ReSound Android, connect via Wi-Fi UDP to ${TETHER_IP}:${PORT} for ultra-low wired latency."
        exit 0
    fi
fi

echo "Tip: Connect phone via USB and either enable USB Debugging (ADB) or USB Tethering."
exit 1
