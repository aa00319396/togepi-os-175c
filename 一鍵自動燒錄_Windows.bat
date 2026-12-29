@echo off
chcp 65001 >nul
title TogepiOS 一鍵燒錄
cd /d "%~dp0"
echo ==============================================
echo   TogepiOS v2.0.1 一鍵燒錄（Windows）
echo ==============================================
echo.
if not exist "firmware\togepi_os.bin" goto nofile
set "ESPTOOL="
if exist "esptool.exe" set "ESPTOOL=esptool.exe"
if defined ESPTOOL goto ask
python -m esptool version >nul 2>&1
if errorlevel 1 python -m pip install --quiet "esptool<5"
python -m esptool version >nul 2>&1
if errorlevel 1 goto notool
set "ESPTOOL=python -m esptool"

:ask
echo 請用「可傳輸資料」的 Type-C 線接上裝置。
echo.
echo   [1] 更新，保留寵物存檔和 Wi-Fi 設定（建議）
echo   [2] 全新安裝，清除所有資料
echo.
set "MODE=1"
set /p "MODE=請輸入 1 或 2，直接按 Enter 為 1："
if not "%MODE%"=="2" goto flash
echo.
echo 正在清除裝置...
%ESPTOOL% --chip esp32s3 erase_flash
if errorlevel 1 goto fail

:flash
echo.
echo 正在寫入，約需 2 到 5 分鐘，請不要拔線...
%ESPTOOL% --chip esp32s3 --baud 921600 --before default_reset --after hard_reset write_flash -z --flash_mode keep --flash_freq keep --flash_size keep 0x0 firmware\bootloader.bin 0x8000 firmware\partition-table.bin 0x10000 firmware\togepi_os.bin 0x610000 firmware\assets.bin
if errorlevel 1 goto fail
echo.
echo 燒錄成功！裝置會自動重新開機。
pause
exit /b 0

:fail
echo.
echo 燒錄沒有完成，請這樣做再試一次：
echo   1. 長按 PWR 6 到 8 秒完全關機
echo   2. 按住 BOOT 不放，短按 PWR 開機，再放開 BOOT
echo   3. 關閉其他正在使用裝置的瀏覽器分頁，重新執行本檔
pause
exit /b 1

:nofile
echo 找不到 firmware 資料夾。請下載完整的一鍵燒錄包並先解壓縮：
echo https://aa00319396.github.io/togepi-os-175c/
pause
exit /b 1

:notool
echo 找不到燒錄工具。請改用網頁燒錄器（Chrome 或 Edge）：
echo https://aa00319396.github.io/togepi-os-175c/
pause
exit /b 1
