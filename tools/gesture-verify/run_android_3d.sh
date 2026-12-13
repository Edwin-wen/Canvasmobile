#!/bin/sh
# Android 3D 画布验证（模拟器）：轨道旋转 / 俯仰 / 双指缩放 / 双指平移 / 双击复位 / 惯性。
#
# 前置：模拟器在线、adb root 可用（sendevent 注入 MT-B）、已安装 debug 包。
# 用法：./run_android_3d.sh
set -e

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
TOOLS="$ROOT/tools/gesture-verify"
OUT="$TOOLS/out/android-3d"
PKG=com.edwin.glfwmobile
ACT=$PKG/.KuiklyRenderActivity
SE_DEV=/dev/input/event1
ABS_X_MAX=32767
ABS_Y_MAX=32767

mkdir -p "$OUT"
rm -f "$OUT/scenarios.txt" "$OUT/scenarios.json" "$OUT/camera.log"

if [ -z "$(adb devices | sed -n '2p')" ]; then
  echo "没有在线设备，先启动模拟器"
  exit 1
fi

adb root >/dev/null 2>&1 || true
sleep 1

DENSITY=$(adb shell wm density | sed -n 's/.*: \(.*\)/\1/p' | tr -d '\r')
DPI=$(echo "$DENSITY" | awk '{print $2}')
[ -z "$DPI" ] && DPI=420
DPR=$(awk -v dpi="$DPI" 'BEGIN { printf "%.3f", dpi / 160.0 }')
SIZE=$(adb shell wm size | sed -n 's/.*: \(.*\)/\1/p' | tr -d '\r')
WIDTH=$(echo "$SIZE" | awk -Fx '{print $1}')
HEIGHT=$(echo "$SIZE" | awk -Fx '{print $2}')
echo "device ${WIDTH}x${HEIGHT} density=${DPI} dpr=$DPR"

# 唤醒并启动画布页
adb shell input keyevent KEYCODE_WAKEUP >/dev/null 2>&1 || true
adb shell wm dismiss-keyguard >/dev/null 2>&1 || true
adb shell am force-stop "$PKG"
adb shell am start -n "$ACT" --es pageName canvas >/dev/null
sleep 4
adb logcat -c
adb exec-out screencap -p >"$OUT/base.png"

# 画布视口 = 背景色包围盒（排除底部导航栏）；触摸坐标用视口中心
RECT=$(python3 - "$OUT/base.png" <<'PYEOF'
import sys
from PIL import Image
import numpy as np
im = np.asarray(Image.open(sys.argv[1]).convert("RGB")).astype(int)
bg = (
    (np.abs(im[:, :, 0] - 0x10) <= 3)
    & (np.abs(im[:, :, 1] - 0x14) <= 3)
    & (np.abs(im[:, :, 2] - 0x18) <= 3)
)
ys, xs = np.where(bg)
if len(xs) == 0:
    raise SystemExit("canvas background not found")
print(int(xs.min()), int(ys.min()), int(xs.max() - xs.min() + 1), int(ys.max() - ys.min() + 1))
PYEOF
)
PX=$(echo "$RECT" | awk '{print $1}')
PY=$(echo "$RECT" | awk '{print $2}')
PW=$(echo "$RECT" | awk '{print $3}')
PH=$(echo "$RECT" | awk '{print $4}')
CX=$((PX + PW / 2))
CY=$((PY + PH / 2))
echo "canvas viewport ${PW}x${PH} at (${PX},${PY}); touch center (${CX},${CY})"

ax() { awk -v p="$1" -v w="$WIDTH" -v m="$ABS_X_MAX" 'BEGIN { printf "%d", p * m / w }'; }
ay() { awk -v p="$1" -v h="$HEIGHT" -v m="$ABS_Y_MAX" 'BEGIN { printf "%d", p * m / h }'; }
dp() { awk -v d="$DPR" -v v="$1" 'BEGIN { printf "%d", v * d }'; }
se() { echo "se $1 $2 $3"; }

ROTATE_SCRIPT=/data/local/tmp/gesture3d_rotate.sh
PINCH_SCRIPT=/data/local/tmp/gesture3d_pinch.sh
PAN_SCRIPT=/data/local/tmp/gesture3d_pan.sh
FLING_SCRIPT=/data/local/tmp/gesture3d_fling.sh
LOCAL_ROTATE="$OUT/rotate.sh"
LOCAL_PINCH="$OUT/pinch.sh"
LOCAL_PAN="$OUT/pan.sh"
LOCAL_FLING="$OUT/fling.sh"

# 单指水平 / 竖直拖：dx、dy 为画布逻辑像素（=dp），抬手前停 250ms 避免惯性
make_rotate_script() {
  FILE=$1
  DX=$2
  DY=$3
  {
    echo "#!/system/bin/sh"
    echo "se() { sendevent $SE_DEV \$1 \$2 \$3; }"
    se 3 47 0
    se 3 57 100
    se 3 48 20
    se 3 58 512
    se 3 53 "$(ax $CX)"
    se 3 54 "$(ay $CY)"
    se 0 0 0
    i=1
    while [ $i -le 10 ]; do
      se 3 47 0
      se 3 53 "$(ax $((CX + DX * i / 10)))"
      se 3 54 "$(ay $((CY + DY * i / 10)))"
      se 0 0 0
      i=$((i + 1))
    done
    echo "sleep 0.25"
    se 3 47 0
    se 3 57 -1
    se 0 0 0
  } >"$FILE"
}

# 任意起点/位移的单指拖（px），抬手前停 250ms 避免惯性
make_drag_script() {
  FILE=$1
  SX=$2
  SY=$3
  DX=$4
  DY=$5
  {
    echo "#!/system/bin/sh"
    echo "se() { sendevent $SE_DEV \$1 \$2 \$3; }"
    se 3 47 0
    se 3 57 100
    se 3 48 20
    se 3 58 512
    se 3 53 "$(ax $SX)"
    se 3 54 "$(ay $SY)"
    se 0 0 0
    i=1
    while [ $i -le 10 ]; do
      se 3 47 0
      se 3 53 "$(ax $((SX + DX * i / 10)))"
      se 3 54 "$(ay $((SY + DY * i / 10)))"
      se 0 0 0
      i=$((i + 1))
    done
    echo "sleep 0.25"
    se 3 47 0
    se 3 57 -1
    se 0 0 0
  } >"$FILE"
}

# 双指对称捏合：halfGap0 -> halfGap1（逻辑像素）
make_pinch_script() {
  FILE=$1
  HALF0=$(dp "$2")
  HALF1=$(dp "$3")
  {
    echo "#!/system/bin/sh"
    echo "se() { sendevent $SE_DEV \$1 \$2 \$3; }"
    se 3 47 0
    se 3 57 100
    se 3 48 20
    se 3 58 512
    se 3 53 "$(ax $((CX - HALF0)))"
    se 3 54 "$(ay $CY)"
    se 0 0 0
    se 3 47 1
    se 3 57 101
    se 3 48 20
    se 3 58 512
    se 3 53 "$(ax $((CX + HALF0)))"
    se 3 54 "$(ay $CY)"
    se 0 0 0
    i=1
    while [ $i -le 10 ]; do
      HALF=$((HALF0 + (HALF1 - HALF0) * i / 10))
      se 3 47 0
      se 3 53 "$(ax $((CX - HALF)))"
      se 3 54 "$(ay $CY)"
      se 3 47 1
      se 3 53 "$(ax $((CX + HALF)))"
      se 3 54 "$(ay $CY)"
      se 0 0 0
      i=$((i + 1))
    done
    echo "sleep 0.25"
    se 3 47 0
    se 3 57 -1
    se 3 47 1
    se 3 57 -1
    se 0 0 0
  } >"$FILE"
}

# 双指整体平移 (+dx,+dy)（逻辑像素）
make_pan_script() {
  FILE=$1
  DX=$(dp "$2")
  DY=$(dp "$3")
  HALF=$(dp 40)
  {
    echo "#!/system/bin/sh"
    echo "se() { sendevent $SE_DEV \$1 \$2 \$3; }"
    se 3 47 0
    se 3 57 100
    se 3 48 20
    se 3 58 512
    se 3 53 "$(ax $((CX - HALF)))"
    se 3 54 "$(ay $CY)"
    se 0 0 0
    se 3 47 1
    se 3 57 101
    se 3 48 20
    se 3 58 512
    se 3 53 "$(ax $((CX + HALF)))"
    se 3 54 "$(ay $CY)"
    se 0 0 0
    i=1
    while [ $i -le 10 ]; do
      se 3 47 0
      se 3 53 "$(ax $((CX - HALF + DX * i / 10)))"
      se 3 54 "$(ay $((CY + DY * i / 10)))"
      se 3 47 1
      se 3 53 "$(ax $((CX + HALF + DX * i / 10)))"
      se 3 54 "$(ay $((CY + DY * i / 10)))"
      se 0 0 0
      i=$((i + 1))
    done
    echo "sleep 0.25"
    se 3 47 0
    se 3 57 -1
    se 3 47 1
    se 3 57 -1
    se 0 0 0
  } >"$FILE"
}

# 快速短拖（不暂停，松手触发惯性）+60dp
make_fling_script() {
  FILE=$1
  DX=$(dp 60)
  {
    echo "#!/system/bin/sh"
    echo "se() { sendevent $SE_DEV \$1 \$2 \$3; }"
    se 3 47 0
    se 3 57 100
    se 3 48 20
    se 3 58 512
    se 3 53 "$(ax $CX)"
    se 3 54 "$(ay $CY)"
    se 0 0 0
    i=1
    while [ $i -le 3 ]; do
      se 3 47 0
      se 3 53 "$(ax $((CX + DX * i / 3)))"
      se 3 54 "$(ay $CY)"
      se 0 0 0
      i=$((i + 1))
    done
    se 3 47 0
    se 3 57 -1
    se 0 0 0
  } >"$FILE"
}

# 截图 + 记录当前 camera3d（每个手势前清空 logcat，避免串行）
record() {
  NAME=$1
  LABEL=$2
  sleep 0.6
  adb exec-out screencap -p >"$OUT/$NAME"
  CAM=$(adb logcat -d -b main | grep "camera3d" | tail -1)
  echo "$NAME|$LABEL|$CAM" >>"$OUT/scenarios.txt"
}

echo "$(basename base.png)|base|" >>"$OUT/scenarios.txt"

# 1) 单指水平拖 150dp → yaw -= 60°
DXDP=150
DYDP=120
make_rotate_script "$LOCAL_ROTATE" "$(dp $DXDP)" 0
for i in 1 2 3 4; do
  adb logcat -c
  adb push "$LOCAL_ROTATE" "$ROTATE_SCRIPT" >/dev/null
  adb shell sh "$ROTATE_SCRIPT"
  if [ "$i" = "1" ]; then record rotate_yaw.png rotate_yaw; else record "rotate_yaw_$i.png" "rotate_yaw_$i"; fi
done

# 2) 双击复位
adb logcat -c
adb shell "input tap $CX $CY; sleep 0.1; input tap $CX $CY"
record doubletap_reset.png doubletap_reset

# 3) 单指竖直拖 +120dp → pitch += 48°
make_rotate_script "$LOCAL_ROTATE" 0 "$(dp $DYDP)"
adb logcat -c
adb push "$LOCAL_ROTATE" "$ROTATE_SCRIPT" >/dev/null
adb shell sh "$ROTATE_SCRIPT"
record pitch_up.png pitch_up

# 3b) 继续下拖到 +89° 夹紧（看 +Y 顶面）
make_drag_script "$LOCAL_ROTATE" "$CX" "$CY" 0 "$(dp 200)"
adb logcat -c
adb push "$LOCAL_ROTATE" "$ROTATE_SCRIPT" >/dev/null
adb shell sh "$ROTATE_SCRIPT"
record pitch_max.png pitch_max

# 3c) 从屏幕下方大幅上拖到 -89° 夹紧（看 -Y 底面）
make_drag_script "$LOCAL_ROTATE" "$CX" 2100 0 -1900
adb logcat -c
adb push "$LOCAL_ROTATE" "$ROTATE_SCRIPT" >/dev/null
adb shell sh "$ROTATE_SCRIPT"
record pitch_min.png pitch_min

# 4) 双击复位 → 双指张开 100dp → 200dp：zoom = 2
adb shell "input tap $CX $CY; sleep 0.1; input tap $CX $CY"
sleep 0.6
make_pinch_script "$LOCAL_PINCH" 50 100
adb logcat -c
adb push "$LOCAL_PINCH" "$PINCH_SCRIPT" >/dev/null
adb shell sh "$PINCH_SCRIPT"
record zoom_in.png zoom_in

# 5) 双指整体平移 (+80dp, +60dp)
make_pan_script "$LOCAL_PAN" 80 60
adb logcat -c
adb push "$LOCAL_PAN" "$PAN_SCRIPT" >/dev/null
adb shell sh "$PAN_SCRIPT"
record pan.png pan

# 6) 复位后快速短拖（惯性）：拍 release 与 900ms 后的结束帧
adb shell "input tap $CX $CY; sleep 0.1; input tap $CX $CY"
sleep 0.6
adb logcat -c
make_fling_script "$LOCAL_FLING"
adb push "$LOCAL_FLING" "$FLING_SCRIPT" >/dev/null
adb shell sh "$FLING_SCRIPT"
sleep 0.1
adb exec-out screencap -p >"$OUT/fling_release.png"
CAM=$(adb logcat -d -b main | grep "camera3d" | tail -1)
echo "fling_release.png|fling_release|$CAM" >>"$OUT/scenarios.txt"
sleep 1.2
adb exec-out screencap -p >"$OUT/fling_end.png"
CAM=$(adb logcat -d -b main | grep "camera3d" | tail -1)
echo "fling_end.png|fling_end|$CAM" >>"$OUT/scenarios.txt"

adb logcat -d -b main | grep -E "CanvasGLView.*camera" >"$OUT/camera.log" || true
cat "$OUT/camera.log"

# scenarios.txt -> scenarios.json（供 verify3d.py 复算投影）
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

python3 "$TOOLS/verify3d.py" android --dir "$OUT" --dpr "$DPR"
