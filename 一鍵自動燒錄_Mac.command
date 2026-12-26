#!/bin/bash
cd "$(dirname "$0")"
echo "============================================================"
echo "  🐣 波克比 2.5D × 洛托姆 Gemini — macOS 一鍵自動安裝程式"
echo "============================================================"
echo ""

BIN="./web_flasher/togepios_merged.bin"
if [ ! -f "$BIN" ]; then
  echo "❌ 找不到 $BIN！"
  echo "   請先完成 ESP-IDF 編譯產出 togepios_merged.bin 後再雙擊本檔。"
  read -p "按 Enter 鍵關閉..."
  exit 1
fi

echo "[1/3] 檢查 esptool（若未安裝將自動安裝）..."
if ! python3 -m esptool version >/dev/null 2>&1; then
  pip3 install --user --quiet esptool
fi

echo "[2/3] 自動偵測 Type-C 連接中的 ESP32-S3 裝置..."
PORT=$(ls /dev/cu.usbmodem* /dev/cu.wchusbserial* /dev/cu.SLAB_USBtoUART* 2>/dev/null | head -n 1)
if [ -z "$PORT" ]; then
  echo "❌ 尚未偵測到開發板！請按住機身側面 BOOT 鍵再插上 Type-C 線後放開，然後重新雙擊本檔。"
  read -p "按 Enter 鍵關閉..."
  exit 1
fi
echo "   已找到裝置：$PORT"

echo "[3/3] 開始高速寫入 TogepiOS 韌體（32MB QIO）..."
python3 -m esptool --chip esp32s3 --port "$PORT" --baud 921600 --before default_reset --after hard_reset \
  write_flash -z --flash_mode qio --flash_freq 80m --flash_size 32MB 0x0 "$BIN"

if [ $? -eq 0 ]; then
  echo ""
  echo "============================================================"
  echo "  🎉 燒錄成功！重開機後用 iPhone 掃螢幕 QR Code 連熱點與藍牙即可！"
  echo "============================================================"
else
  echo "❌ 燒錄失敗，請確認 Type-C 線支援資料傳輸後重試。"
fi
read -p "按 Enter 鍵關閉..."
