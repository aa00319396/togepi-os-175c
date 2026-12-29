#!/bin/bash
cd "$(dirname "$0")" || exit 1
URL="https://aa00319396.github.io/togepi-os-175c/"
finish() { echo; read -r -p "按 Enter 關閉..."; exit "$1"; }
echo "=============================================="
echo "  TogepiOS v2.0.1 一鍵燒錄（macOS）"
echo "=============================================="
if [ ! -f firmware/togepi_os.bin ]; then
  echo "找不到 firmware 資料夾，請下載完整的一鍵燒錄包：$URL"; finish 1
fi
if ! command -v python3 >/dev/null; then echo "這台 Mac 沒有 python3，請改用網頁燒錄器：$URL"; finish 1; fi
ENV="$HOME/.togepios-flasher"
if [ ! -x "$ENV/bin/esptool.py" ]; then
  echo "第一次使用，正在準備燒錄工具..."
  python3 -m venv "$ENV" && "$ENV/bin/pip" install --quiet "esptool<5" || { echo "準備失敗，請改用網頁燒錄器：$URL"; finish 1; }
fi
PORT=$(ls /dev/cu.usbmodem* 2>/dev/null | head -n 1)
if [ -z "$PORT" ]; then
  echo "沒有找到裝置。請長按 PWR 6 到 8 秒關機，按住 BOOT 再短按 PWR，放開 BOOT 後重新執行。"; finish 1
fi
echo "找到裝置：$PORT"
echo "  [1] 更新，保留寵物存檔和 Wi-Fi 設定（建議）"
echo "  [2] 全新安裝，清除所有資料"
read -r -p "請輸入 1 或 2，直接按 Enter 為 1：" MODE
T=("$ENV/bin/esptool.py" --chip esp32s3 --port "$PORT")
if [ "$MODE" = "2" ]; then "${T[@]}" erase_flash || finish 1; fi
echo "正在寫入，約需 2 到 5 分鐘，請不要拔線..."
if "${T[@]}" --baud 921600 --before default_reset --after hard_reset write_flash -z \
    --flash_mode keep --flash_freq keep --flash_size keep \
    0x0 firmware/bootloader.bin 0x8000 firmware/partition-table.bin \
    0x10000 firmware/togepi_os.bin 0x610000 firmware/assets.bin; then
  echo "燒錄成功！裝置會自動重新開機。"; finish 0
fi
echo "燒錄沒有完成，請讓裝置進入下載模式後再試一次。"; finish 1
