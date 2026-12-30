# TogepiOS — 專案規則

電子寵物韌體，硬體為 Waveshare ESP32-S3-Touch-AMOLED-1.75C（466×466 圓形螢幕）。ESP-IDF v5.5、LVGL 9.5、C 語言。目前版本 v2.4。

一律用台灣繁體中文回覆使用者。開工前先讀 `docs_dev/HANDOFF.md`。

## 檔案分工
- `main/app_main.c`：畫面、選單、寵物邏輯、小遊戲。主迴圈是 `frame_tick_cb`，每 50 ms 一次。
- `main/togepi_hw.c`：螢幕、按鍵、電源、時鐘晶片、音訊、感測器、Wi-Fi。
- `main/togepi_cloud.c`：背景工作（語音助手、行程同步）。
- `main/togepi_ancs.c`：iPhone 藍牙通知。
- `main/togepi_gfx.c`：軟體繪圖與素材快取。
- `cloud_bridge/google_apps_script_bridge.gs`：雲端腳本，由使用者手動部署。

## 不可違反
1. LVGL 工作與 `cloud` 工作的 stack 必須在內部 SRAM，`stack_in_psram` 維持 `false`。
2. 存檔只呼叫 `state_save()`，不可在畫面程式中直接寫 NVS。
3. 關閉選單只用 `close_overlay()`，不可在按鈕事件中呼叫 `lv_obj_del()`。
4. 網路、麥克風、Wi-Fi 等會等待的工作，一律用 `togepi_cloud_post()` 交給背景。
5. `save_state_t` 新欄位只能加在尾端，並在 `state_load()` 補預設值。不可改動既有欄位的順序或型別。
6. 不可改變實體鍵配置，也不可加回螢幕邊緣觸發：BOOT 短按＝照顧選單／返回，長按＝圖鑑 OS，連按兩下＝手電筒；PWR 短按＝時鐘／關螢幕。
7. 底部提示固定最大寬 268、y = -46；「回房間」按鈕 y = -18。
8. 熱點只在「設定模式」開啟：先重新開機，不啟動藍牙，純 AP、頻道 1、`WIFI_PS_NONE`。不可在一般模式中途關藍牙再開熱點。
9. 觸控維持 `mirror_x = 1, mirror_y = 1`。
10. 金鑰與密碼不可寫進程式或提交到 Git。
11. `assets_fs/` 是使用者的原圖與音效，不可刪除、覆蓋或修改，也不可新增需要畫角色的內容。
12. 編譯警告等同錯誤，不可用關閉警告的方式解決。

## 小遊戲
由 `start_game(id)` 進入，用 `finish_game(id, 分數, 金幣, 名稱)` 結束，獎勵與紀錄都在那裡處理。遊戲進行中不可配置記憶體，時間用 `dt` 計算，不可假設固定幀率。

## 工作方式
- 只改與需求有關的部分，不重寫整個檔案。`main/togepi_font_tc_*.c` 是產生的檔案，不要開啟閱讀或手動編輯（最大 6.8 MB）。
- 改完韌體後使用 `test-firmware` 技能，沒通過就不可提交。
- 新增中文文字或符號時使用 `add-text-or-font` 技能。
- 推上 `main` 會立即更新公開的燒錄頁，所以要先得到使用者同意，再使用 `release-firmware` 技能。
- 回報時分清楚「模擬測過」和「實機測過」，沒有測的要直說。
