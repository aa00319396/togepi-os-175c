---
name: add-text-or-font
description: 新增或修改螢幕上的中文文字、符號，或出現缺字方框時，檢查字元表並重新產生字型。
---
# 文字與字型

- `togepi_font_tc_16`：19px，約 5,761 字。`togepi_font_tc_20`：24px，缺字時自動改用 tc_16，所以一般中文不需要重建字型。
- `LV_SYMBOL_*` 符號由 `lv_font_montserrat_16` 提供。

檢查：文字中的每個字都要在 `tests/font/chars.txt` 裡。

需要補字時：
1. 把字加進 `tests/font/chars.txt`（大字也要就再加 `chars20.txt`）。
2. 在 `tests/font` 執行 `npm install lv_font_conv` 與 `python3 mkfont.py ../..`。後者需要系統裝有 NotoSansCJK-Bold.ttc，會重建 `tc.otf` 和 `chars.txt`，所以執行後再確認一次補的字還在。
3. `node gen.js`、`node gen20.js`，把產生的檔案複製到 `main/`。
4. 將新的 `togepi_font_tc_16.c` 裡 `.fallback = NULL` 改為 `.fallback = &lv_font_montserrat_16`。
5. 必須保留 `--no-compress --no-prefilter`，否則螢幕會出現條紋。
