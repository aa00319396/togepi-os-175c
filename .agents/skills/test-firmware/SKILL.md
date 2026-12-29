---
name: test-firmware
description: 修改 main/、cloud_bridge/ 或 tests/ 之後，在電腦上編譯並測試韌體，檢查畫面截圖。提交前必須使用。
---
# 測試韌體

1. 在專案根目錄執行 `bash tests/run_all.sh`。Windows 請在 WSL 中執行，需要 git、cmake、ninja-build、gcc、nodejs。第一次會要求 sudo，用來建立 `/assets` 連結。
2. 結尾必須是 0 fail。詳細紀錄在 `build_host/sim.log`。
3. 把 `build_host/shots/*.ppm` 轉成 PNG 後實際看過：文字有沒有缺字、重疊或超出圓形螢幕。
4. 改了按鈕位置，就要同步更新 `tests/simulator/sim.c` 的 `tap(x, y)`。
5. 新功能要在 `sim.c` 加上 `CHECK(...)`。不可為了通過而刪除既有檢查。

`sim.c` 直接引入 `app_main.c`，所以可以讀寫裡面的 static 變數。硬體函式在 `sim.c` 內有替身；`togepi_hw.h`、`togepi_cloud.h` 新增函式時，也要補上替身。

這裡測不到 `togepi_hw.c` 和 `togepi_ancs.c`，改了這兩個檔案，要靠 GitHub Actions 編譯與實機確認。
