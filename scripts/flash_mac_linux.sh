#!/usr/bin/env bash
set -e
echo "============================================================"
echo "  TogepiOS v1.0 - Waveshare ESP32-S3-Touch-AMOLED-1.75C"
echo "  macOS / Linux One-Click Build & Flash Script (ESP-IDF v5.5)"
echo "============================================================"
if ! command -v idf.py >/dev/null 2>&1; then
  echo "[!] idf.py not found. Source your ESP-IDF v5.5 export.sh first, or use the Chrome 1-Click Web Flasher."
  exit 1
fi
cd "$(dirname "$0")/.."
idf.py set-target esp32s3
idf.py build flash monitor
