#!/bin/sh
# Android 手势自动化验证（模拟器）：触摸统一用 sendevent(MT-B) 注入，避免 input swipe 的收尾速度干扰断言。
# 前置：模拟器在线、已 `adb root`、已安装 debug 包。
set -e

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
TOOLS="$ROOT/tools/gesture-verify"
OUT="$TOOLS/out/android"
PKG=com.edwin.canvasmobile
# applicationId 已改为 com.edwin.canvasmobile；Activity 类仍在原 Kotlin 包下
ACT=$PKG/com.edwin.glfwmobile.KuiklyRenderActivity
SE_DEV=/dev/input/event1
ABS_X_MAX=32767
ABS_Y_MAX=32767

mkdir -p "$OUT"

if [ -z "$(adb devices | sed -n '2p')" ]; then
  echo "没有在线设备，先启动模拟器"
  exit 1
fi

# sendevent 需要 root（模拟器可用 adb root）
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

CX=$((WIDTH / 2))
CY=$((HEIGHT / 2))
DXDP=120
DYDP=180
DX=$(awk -v d="$DPR" -v v="$DXDP" 'BEGIN { printf "%d", v * d }')
DY=$(awk -v d="$DPR" -v v="$DYDP" 'BEGIN { printf "%d", v * d }')

ax() { awk -v p="$1" -v w="$WIDTH" -v m="$ABS_X_MAX" 'BEGIN { printf "%d", p * m / w }'; }
ay() { awk -v p="$1" -v h="$HEIGHT" -v m="$ABS_Y_MAX" 'BEGIN { printf "%d", p * m / h }'; }
se() { echo "se $1 $2 $3"; }

# ---------- 生成手势脚本 ----------
PAN_SCRIPT=/data/local/tmp/gesture_verify_pan.sh
{
  echo "#!/system/bin/sh"
  echo "se() { sendevent $SE_DEV \$1 \$2 \$3; }"
  se 3 47 0; se 3 57 100; se 3 53 "$(ax $CX)"; se 3 54 "$(ay $CY)"; se 0 0 0
  i=1
  while [ $i -le 10 ]; do
    se 3 47 0
    se 3 53 "$(ax $((CX + DX * i / 10)))"
    se 3 54 "$(ay $((CY + DY * i / 10)))"
    se 0 0 0
    i=$((i + 1))
  done
  # 停住 200ms 再抬手：速度归零，不触发惯性，位移可精确断言
  echo "sleep 0.2"
  se 3 47 0; se 3 57 -1; se 0 0 0
} >"$OUT/pan.sh"

PINCH_SCRIPT=/data/local/tmp/gesture_verify_pinch.sh
# 以正方形中心（= 画布中心）为捏合中心：底部导航栏会让页面中心 != 屏幕中心
PCENTER=$(python3 -c "import sys; sys.path.insert(0, '$TOOLS'); from verify import bbox; b = bbox('$OUT/base.png'); print(b['center_x'], b['center_y'])")
PCX=$(echo "$PCENTER" | awk '{print $1}')
PCY=$(echo "$PCENTER" | awk '{print $2}')
echo "pinch center: ${PCX}x${PCY}"
HALF0=$(awk -v d="$DPR" -v v=100 'BEGIN { printf "%d", v * d }')
HALF1=$(awk -v d="$DPR" -v v=200 'BEGIN { printf "%d", v * d }')
{
  echo "#!/system/bin/sh"
  echo "se() { sendevent $SE_DEV \$1 \$2 \$3; }"
  se 3 47 0; se 3 57 100; se 3 53 "$(ax $((PCX - HALF0)))"; se 3 54 "$(ay $PCY)"; se 0 0 0
  se 3 47 1; se 3 57 101; se 3 53 "$(ax $((PCX + HALF0)))"; se 3 54 "$(ay $PCY)"; se 0 0 0
  i=1
  while [ $i -le 5 ]; do
    HALF=$((HALF0 + (HALF1 - HALF0) * i / 5))
    se 3 47 0; se 3 53 "$(ax $((PCX - HALF)))"; se 3 54 "$(ay $PCY)"
    se 3 47 1; se 3 53 "$(ax $((PCX + HALF)))"; se 3 54 "$(ay $PCY)"
    se 0 0 0
    i=$((i + 1))
  done
  se 3 47 0; se 3 57 -1
  se 3 47 1; se 3 57 -1; se 0 0 0
} >"$OUT/pinch.sh"

# ---------- 跑场景 ----------
adb shell am force-stop "$PKG"
adb shell am start -n "$ACT" --es pageName canvas >/dev/null
sleep 3
adb logcat -c
adb exec-out screencap -p >"$OUT/base.png"

# 1) 单指平移
adb push "$OUT/pan.sh" "$PAN_SCRIPT" >/dev/null
adb shell sh "$PAN_SCRIPT"
sleep 1
adb exec-out screencap -p >"$OUT/pan.png"

# 2) 双击复位：先把相机再挪远一点，再双击拉回
adb push "$OUT/pan.sh" "$PAN_SCRIPT" >/dev/null
adb shell sh "$PAN_SCRIPT"
sleep 1
adb shell "input tap $CX $CY; sleep 0.08; input tap $CX $CY"
sleep 1
adb exec-out screencap -p >"$OUT/doubletap.png"

# 3) 双指放大
adb push "$OUT/pinch.sh" "$PINCH_SCRIPT" >/dev/null
adb shell sh "$PINCH_SCRIPT"
sleep 1
adb exec-out screencap -p >"$OUT/pinch_in.png"

# 4) 惯性：快速短拖（收尾速度快 → 松手后继续滑）
adb shell input swipe "$CX" "$CY" "$((CX + DX / 4))" "$((CY + DY / 4))" 60
sleep 2
adb logcat -d -b main | grep -E "CanvasGLView: camera" >"$OUT/camera.log" || true
cat "$OUT/camera.log"

python3 "$TOOLS/verify.py" android --dir "$OUT" --dpr "$DPR" --pan-dx "$DXDP" --pan-dy "$DYDP"
