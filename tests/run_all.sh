#!/usr/bin/env bash
# Runs every host test. Linux or WSL: needs git, cmake, ninja, gcc, node.
set -e
FW="$(cd "$(dirname "$0")/.." && pwd)"
LVGL="${LVGL_DIR:-$HOME/.cache/togepios-lvgl-9.5.0}"
OUT="$FW/build_host"
[ -d "$LVGL/src" ] || git clone -q --depth 1 -b v9.5.0 https://github.com/lvgl/lvgl "$LVGL"
if [ ! -d /assets/img ]; then
  echo "First run only: sudo ln -s '$FW/assets_fs' /assets"
  sudo ln -sfn "$FW/assets_fs" /assets
fi
mkdir -p "$OUT/shots"
cmake -S "$FW/tests/simulator" -B "$OUT/sim" -G Ninja -DLVGL_DIR="$LVGL" -DFW_DIR="$FW" >/dev/null
ninja -C "$OUT/sim" >"$OUT/build.log" 2>&1 || { grep -E "error" "$OUT/build.log"; exit 1; }
(cd "$OUT" && ./sim/sim > sim.log 2>&1) || { tail -20 "$OUT/sim.log"; exit 1; }
gcc -g -Wall -I"$FW/tests/voice/st" -I"$FW/main" -I"$LVGL" -I"$FW/tests/simulator" -DLV_CONF_INCLUDE_SIMPLE \
  "$FW/tests/voice/tv.c" -o "$OUT/voice" -lm 2>"$OUT/voice_build.log"
"$OUT/voice" > "$OUT/voice.log"
gcc -g -Wall -Werror -fsanitize=address,undefined -I"$FW/main" "$FW/tests/nets/test_nets.c" "$FW/main/togepi_nets.c" -o "$OUT/nets"
"$OUT/nets" > "$OUT/nets.log"
node "$FW/tests/test_bridge.js" "$FW/cloud_bridge/google_apps_script_bridge.gs" > "$OUT/bridge.log"
for f in app_main togepi_gfx; do   # same strictness as ESP-IDF
  gcc -O2 -c -Wall -Werror=all -Wno-unused-value -I"$FW/tests/simulator/stub" -I"$FW/main" -I"$FW/tests/simulator" \
    -I"$LVGL" -DLV_CONF_INCLUDE_SIMPLE "$FW/main/$f.c" -o /dev/null
done
echo "simulator: $(grep -c PASS "$OUT/sim.log") pass, $(grep -c 'FAIL' "$OUT/sim.log" || true) fail"
echo "voice:     $(grep -c PASS "$OUT/voice.log") pass, $(grep -c 'FAIL' "$OUT/voice.log" || true) fail"
echo "wifi list: $(grep -c PASS "$OUT/nets.log") pass, $(grep -c FAIL "$OUT/nets.log" || true) fail"
echo "screenshots: $OUT/shots/*.ppm"
! grep -h FAIL "$OUT/sim.log" "$OUT/voice.log" "$OUT/nets.log"
