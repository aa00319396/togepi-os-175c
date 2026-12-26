@echo off
chcp 65001 >nul
echo ============================================================
echo   TogepiOS v1.0 - Waveshare ESP32-S3-Touch-AMOLED-1.75C
echo   Windows One-Click Build ^& Flash Script (ESP-IDF v5.5)
echo ============================================================
where idf.py >nul 2>nul
if %errorlevel% neq 0 (
  echo [!] idf.py not found in PATH!
  echo Please open "ESP-IDF 5.5 PowerShell" or use the Chrome 1-Click Web Flasher instead.
  pause
  exit /b 1
)
cd /d "%~dp0.."
idf.py set-target esp32s3
idf.py build flash monitor
pause
