---
name: release-firmware
description: 使用者同意發布後，更新版本號、推上 main、等待 GitHub Actions 編譯，並確認一鍵燒錄頁已更新。
---
# 發布韌體

1. 確認使用者已同意發布，且 `test-firmware` 全部通過。
2. 更新版本號：`main/app_main.c` 的 `APP_VERSION`、`.github/workflows/build_and_flasher.yml` 的 name 與 version、`docs/index.html`、兩個一鍵燒錄腳本。
3. 新增 `CHANGELOG_v<版本>.md`，用使用者看得懂的話寫。
4. `git push origin main`，再用 `gh run watch` 等到完成，約 5 分鐘。
5. 失敗時用 `gh run view --log-failed` 找出錯誤並修正。韌體上限 6 MB。
6. 完成後給使用者 https://aa00319396.github.io/togepi-os-175c/ ，提醒更新時不要勾選 Erase device，存檔才會保留。
7. 改過雲端腳本的話，提醒使用者重新貼到 Google Apps Script，並以「新版本」部署。
