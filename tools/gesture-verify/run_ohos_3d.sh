#!/bin/sh
# 鸿蒙 3D 画布验证（真机）：单指旋转 / 俯仰 / 双击复位。
# 双指捏合鸿蒙没有可用的自动化注入工具，需手动两根手指验证（算法与 Android/H5 同一份）。
#
# 前置：DevEco 构建并安装 HAP、hdc 可用、设备停留在 App 的 main 页（脚本会自动点「进入画布」）。
# 用法：./run_ohos_3d.sh
set -e

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
TOOLS="$ROOT/tools/gesture-verify"
OUT="$TOOLS/out/ohos-3d"
HDC=${HDC:-/Applications/DevEco-Studio.app/Contents/sdk/default/openharmony/toolchains/hdc}
PKG=com.edwin.canvasmobile

mkdir -p "$OUT"
rm -f "$OUT/scenarios.txt" "$OUT/scenarios.json" "$OUT/camera.log"

if [ -z "$($HDC list targets)" ]; then
  echo "没有在线鸿蒙设备"
  exit 1
fi

shot() {
  NAME=$1
  $HDC shell "snapshot_display -f /data/local/tmp/$NAME" >/dev/null 2>&1
  $HDC file recv "/data/local/tmp/$NAME" "$OUT/$NAME" >/dev/null 2>&1
}

# 截图 + 记录当前 camera3d（每个手势前清空 hilog，避免混入上一条）
record() {
  NAME=$1
  LABEL=$2
  sleep 0.3
  shot "$NAME"
  CAM=$($HDC shell hilog -x 2>/dev/null | grep "CanvasGLView: camera3d" | tail -1)
  echo "$NAME|$LABEL|$CAM" >>"$OUT/scenarios.txt"
}

$HDC shell aa force-stop "$PKG" >/dev/null 2>&1
$HDC shell aa start -a EntryAbility -b "$PKG" >/dev/null 2>&1
sleep 2.5
shot entry.jpeg

# 「进入画布」按钮：在 main 页截图里按青色按钮定位，避免写死分辨率
read BTN_X BTN_Y <<EOF
$(python3 - "$OUT/entry.jpeg" <<'PYEOF'
import sys
from PIL import Image
import numpy as np
image = np.asarray(Image.open(sys.argv[1]).convert("RGB")).astype(int)
mask = (
    (np.abs(image[:, :, 0] - 0x23) <= 24)
    & (np.abs(image[:, :, 1] - 0xD3) <= 24)
    & (np.abs(image[:, :, 2] - 0xFD) <= 24)
)
ys, xs = np.where(mask)
if len(xs) == 0:
    print("630 1360")
else:
    print(int((xs.min() + xs.max()) / 2), int((ys.min() + ys.max()) / 2))
PYEOF
)
EOF
echo "enter canvas button: (${BTN_X},${BTN_Y})"
$HDC shell "uitest uiInput click $BTN_X $BTN_Y" >/dev/null 2>&1
sleep 1.5

# 画布中心（用于点击 / 滑动）：按分辨率取中点
SIZE=$($HDC shell "hidumper -s RenderService -a screen" 2>/dev/null | grep -m1 -oE "[0-9]+x[0-9]+" | head -1)
WIDTH=$(echo "${SIZE:-1260x2720}" | cut -dx -f1)
HEIGHT=$(echo "${SIZE:-1260x2720}" | cut -dx -f2)
CX=$((WIDTH / 2))
CY=$((HEIGHT / 2))
echo "screen ${WIDTH}x${HEIGHT}; canvas center (${CX},${CY})"

$HDC shell hilog -r >/dev/null 2>&1
shot base.jpeg
echo "base.jpeg|base|" >>"$OUT/scenarios.txt"

# 1) 单指横扫 4 次（uitest swipe 抬手带速度，会触发旋转惯性，相机取 fling-end）
for i in 1 2 3 4; do
  $HDC shell hilog -r >/dev/null 2>&1
  $HDC shell "uitest uiInput swipe $((CX - 180)) $CY $((CX + 220)) $CY 500" >/dev/null 2>&1
  sleep 1.5
  if [ "$i" = "1" ]; then record rotate_yaw.jpeg rotate_yaw; else record "rotate_yaw_$i.jpeg" "rotate_yaw_$i"; fi
done

# 2) 双击复位
$HDC shell hilog -r >/dev/null 2>&1
$HDC shell "uitest uiInput doubleClick $CX $CY" >/dev/null 2>&1
sleep 0.8
record doubletap_reset.jpeg doubletap_reset

# 3) 竖向上滑（俯视 +Y）与下滑（仰视 -Y）：大幅滑动会因惯性到达 ±89° 夹紧
$HDC shell hilog -r >/dev/null 2>&1
$HDC shell "uitest uiInput swipe $CX $((CY - 700)) $CX $((CY + 900)) 700" >/dev/null 2>&1
sleep 1.5
record pitch_max.jpeg pitch_max

$HDC shell hilog -r >/dev/null 2>&1
$HDC shell "uitest uiInput swipe $CX $((CY + 900)) $CX $((CY - 900)) 700" >/dev/null 2>&1
sleep 1.5
record pitch_min.jpeg pitch_min

$HDC shell hilog -x 2>/dev/null | grep -E "CanvasGLView.*camera3d" >"$OUT/camera.log" || true
cat "$OUT/camera.log"

# scenarios.txt -> scenarios.json
python3 - "$OUT" <<'PYEOF'
import json
import re
import sys

out_dir = sys.argv[1]
pattern = re.compile(
    r"camera3d(?:\((?P<label>[^)]+)\))?\s+yaw=(?P<yaw>-?[\d.]+)\s+pitch=(?P<pitch>-?[\d.]+)\s+"
    r"zoom=(?P<zoom>[\d.]+)\s+panX=(?P<panx>-?[\d.]+)\s+panY=(?P<pany>-?[\d.]+)"
)
scenarios = []
with open(f"{out_dir}/scenarios.txt", encoding="utf-8") as handle:
    for line in handle:
        parts = line.rstrip("\n").split("|")
        if len(parts) < 3:
            continue
        image, label, text = parts[0], parts[1], parts[2]
        camera = {"yaw": 35, "pitch": 25, "zoom": 1, "panX": 0, "panY": 0}
        match = pattern.search(text)
        if match:
            camera = {
                "yaw": float(match.group("yaw")),
                "pitch": float(match.group("pitch")),
                "zoom": float(match.group("zoom")),
                "panX": float(match.group("panx")),
                "panY": float(match.group("pany")),
            }
        scenarios.append({"image": image, "label": label, "camera": camera})
with open(f"{out_dir}/scenarios.json", "w", encoding="utf-8") as handle:
    json.dump(scenarios, handle, indent=2)
print(json.dumps(scenarios, indent=2))
PYEOF

python3 "$TOOLS/verify3d.py" ohos --dir "$OUT" --dpr 2.76
