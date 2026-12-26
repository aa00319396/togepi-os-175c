@echo off
chcp 65001 >nul
title TogepiOS 一鍵自動燒錄工具 (Waveshare ESP32-S3-Touch-AMOLED-1.75C)
echo ============================================================
echo   🐣 波克比 2.5D × 洛托姆 Gemini — Windows 一鍵自動安裝程式
echo ============================================================
echo.
echo [1/3] 檢查燒錄檔 web_flasher\togepios_merged.bin ...
if not exist "%~dp0web_flasher\togepios_merged.bin" (
  echo ❌ 找不到 web_flasher\togepios_merged.bin！
  echo    請先由 Codex / ESP-IDF 編譯產出合併燒錄檔 togepios_merged.bin 後再執行。
  pause
  exit /b 1
)

echo [2/3] 檢查 esptool 燒錄引擎（若未安裝將自動下載）...
python -m esptool version >nul 2>&1
if errorlevel 1 (
  pip install --quiet esptool
)

echo [3/3] 自動偵測 USB Type-C 連接中的 ESP32-S3 開發板並寫入韌體...
echo      （若偵測不到：請按住機身側面 BOOT 鍵再插上 Type-C 線後放開）
echo.
python -m esptool --chip esp32s3 --baud 921600 --before default_reset --after hard_reset write_flash -z --flash_mode qio --flash_freq 80m --flash_size 32MB 0x0 "%~dp0web_flasher\togepios_merged.bin"

if errorlevel 1 (
  echo.
  echo ❌ 燒錄未完成，請確認使用的是「可傳輸資料的 Type-C 線」並重試一次。
) else (
  echo.
  echo ============================================================
  echo   🎉 燒錄成功！請拔掉或重新開機，用 iPhone 掃描螢幕 QR Code
  echo      連上手機熱點 Wi-Fi 與藍牙即可開始養波克比！
  echo ============================================================
)
pause
