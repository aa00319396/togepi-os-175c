# TogepiOS v2.4 交接文件

交接日期：2026-12-29｜取代舊的 v1.8 交接文件

## 1. 目前狀態
- 倉庫：https://github.com/aa00319396/togepi-os-175c （`main`）
- 一鍵燒錄頁：https://aa00319396.github.io/togepi-os-175c/
- 推上 `main` 會自動編譯並更新燒錄頁，約 5 分鐘。
- v2.4 已由 GitHub Actions 編譯成功，韌體 3.1 MB（程式分區 6 MB）。
- **還沒在實機測過。** 只通過電腦模擬 71 項、語音流程 15 項，以及 4000 次隨機操作。

### 尚待實機確認
1. 手機能否搜到 `TogepiOS-175C` 熱點，存檔後能否連上家用 Wi-Fi
2. 兩顆麥克風混音的收音品質、語音自動停止的靈敏度
3. iPhone 配對與通知（ANCS）
4. RTC 斷電後能否保持時間
5. 雲端腳本的 Gemini 語音辨識與語音合成（只用模擬回應測過，未打過真正的 API）

## 2. 硬體
Waveshare ESP32-S3-Touch-AMOLED-1.75C：CO5300 466×466 圓形螢幕、CST9217 觸控、AXP2101 電源、QMI8658 六軸（只用加速度計）、PCF85063 時鐘、ES8311 喇叭、ES7210 雙麥克風、32 MB Flash、8 MB PSRAM。
框架：ESP-IDF v5.5、LVGL 9.5。

## 3. 檔案
| 檔案 | 內容 |
|---|---|
| `main/app_main.c` | 主迴圈 `frame_tick_cb`、所有畫面與選單、寵物邏輯、小遊戲、任務與成就 |
| `main/togepi_hw.c/.h` | 螢幕、觸控、按鍵、電源、RTC、喇叭、麥克風、計步、Wi-Fi 與設定頁 |
| `main/togepi_cloud.c/.h` | 背景工作：語音助手、行程同步 |
| `main/togepi_nets.c/.h` | 記住的 Wi-Fi 清單（最多 4 組）與輪流連線規則 |
| `main/togepi_ancs.c/.h` | iPhone 藍牙通知 |
| `main/togepi_gfx.c/.h` | 軟體繪圖、素材快取、圖示與圓形 |
| `main/togepi_font_tc_16.c` / `_20.c` | 19px（5,761 字）/ 24px 繁中字型 |
| `main/assets_manifest.h` | 素材表：每張圖的格數與邊界 |
| `assets_fs/` | 圖片（LVGL .bin）與音效（16 kHz WAV） |
| `cloud_bridge/google_apps_script_bridge.gs` | 雲端腳本，需手動貼到 Google Apps Script |

### 小遊戲
| id | 名稱 | 開始 | 每格更新 |
|---|---|---|---|
| 0 | 接樹果 | `start_berry_game` | `frame_tick_cb` 內 |
| 1 | 左右猜 | `start_guess_game` | `frame_tick_cb` 內 |
| 2 | 泡泡派對 | `start_bubble_game` | `frame_tick_cb` 內 |

`g.best[3]`、`g.best[4]` 是保留欄位，為了相容舊存檔不可刪除。

一律由 `start_game(id)` 進入、`finish_game(id, 分數, 金幣, 名稱)` 結束，後者負責獎勵、紀錄、經驗值和結算畫面。
畫圖用 `tgfx_blit_grounded(素材, 欄, 列, x, 地面 y, 高度, 左右翻轉, 浮起, 陰影, 裁切)`。

## 4. 不可破壞的規範
1. LVGL 工作的 stack 必須在內部 SRAM；`cloud` 工作也是，因為會讀寫 NVS。
2. 存檔只呼叫 `state_save()`，由 `care_task` 在背景寫入。
3. 關閉選單只用 `close_overlay()`（內部是 `lv_obj_delete_async`），不可在按鈕事件裡同步刪除。
4. 會卡住的事（網路、麥克風、Wi-Fi）一律用 `togepi_cloud_post()` 丟到背景，不可在 LVGL 事件中執行。
5. `save_state_t` 新欄位**只能加在尾端**，並在 `state_load()` 補預設值，舊存檔才讀得到。
6. 字型不可壓縮。`tc_20` 缺字會改用 `tc_16`，再缺會用 `lv_font_montserrat_16`（`LV_SYMBOL_*` 符號靠它）。
7. 實體鍵：BOOT 短按＝照顧選單／返回、長按＝圖鑑 OS、連按兩下＝手電筒；PWR 短按＝時鐘／關螢幕。不可加回螢幕邊緣觸發。
8. 底部提示固定寬 268、y = -46；離開房間時顯示「回房間」按鈕，y = -18。
9. 尚未儲存 Wi-Fi 時，熱點必須是純 AP、頻道 1、`WIFI_PS_NONE`；此時藍牙要先停止，兩者不能並存。
10. 觸控維持 `mirror_x = 1, mirror_y = 1`。
11. ESP-IDF 會把警告當錯誤（`-Werror=all`），推送前先用測試工具檢查。
12. 圖片快取上限 3.2 MB（`CACHE_BUDGET`），同一畫面用到的素材總和不要超過。

## 5. 雲端腳本設定
指令碼屬性：`GEMINI_API_KEY`、`DEVICE_SECRET`；選填 `LAT`、`LON`、`VOICE`、`GEMINI_MODEL`、`TTS_MODEL`。
預設模型為 `gemini-3.5-flash-lite` 與 `gemini-3.8-flash-lite-tts`；日後 Google 換模型，改屬性即可。
更新腳本後要執行 `authorizeAll`，再以「新版本」重新部署。**金鑰與密碼不要寫進程式或上傳 GitHub。**

## 6. 已知限制
- 提示文字出現時會蓋到「回房間」按鈕上緣（規範 8 的兩個位置互相重疊）。
- 陀螺儀沒有使用。
