#!/bin/sh
# iOS 真机 3D 画布验证（XCUITest 注入真实触摸 + XCTAttachment 截图 + App 内相机状态文件）。
#
# 前置：
# - iPhone 已连接、解锁亮屏、开发者模式已开启、Xcode 自动签名可用；
# - 首次运行需要安装 UI 测试 target（随工程提供）。
#
# 用法：./run_ios_3d.sh [device-udid]
set -e

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
TOOLS="$ROOT/tools/gesture-verify"
OUT="$TOOLS/out/ios-3d"
DEVICE=${1:-${IOS_DEVICE_ID:-}}
RESULT=/tmp/ios3d.xcresult
CAMERA_LOG=/tmp/ios_camera3d.log
APP_ID=com.edwin.canvasmobile

mkdir -p "$OUT"
rm -rf "$RESULT" "$OUT"/*.png "$CAMERA_LOG"

if [ -z "$DEVICE" ]; then
  DEVICE=$(xcrun devicectl list devices 2>/dev/null | awk '/connected/ {print $3; exit}')
fi
if [ -z "$DEVICE" ]; then
  echo "没有已连接的 iOS 真机"
  exit 1
fi
echo "device: $DEVICE"

# 1) 跑 UI 测试：进入画布 → 旋转 4 次 → 双击复位 → 俯仰 / 夹紧 → 双击复位 → 双指捏合
#    真机 XCUITest 偶发某个手势只合成 DOWN、没有 MOVE（相机不变），此时重跑一次测试。
cd "$ROOT"
ATTEMPT=1
while [ "$ATTEMPT" -le 5 ]; do
  echo "== iOS UI test attempt $ATTEMPT"
  rm -rf "$RESULT" "$OUT/attachments" "$CAMERA_LOG" "$OUT"/[0-9][0-9]-*.png "$OUT/scenarios.json"
  TEAM_SETTING=""
  if [ -n "${IOS_DEVELOPMENT_TEAM:-}" ]; then
    TEAM_SETTING="DEVELOPMENT_TEAM=$IOS_DEVELOPMENT_TEAM"
  fi
  # shellcheck disable=SC2086
  if ! xcodebuild test -workspace iosApp/iosApp.xcworkspace -scheme Canvas3DUITests \
      -destination "id=$DEVICE" -allowProvisioningUpdates $TEAM_SETTING \
      -only-testing:iosAppUITests/Canvas3DUITests/testOrbitCube \
      -resultBundlePath "$RESULT" >"$OUT/xcodebuild.log" 2>&1; then
    ATTEMPT=$((ATTEMPT + 1))
    continue
  fi

  # 从 App 容器拉取相机状态（测试通过 launchEnvironment 打开落盘）
  if ! xcrun devicectl device copy from --device "$DEVICE" \
      --domain-type appDataContainer --domain-identifier "$APP_ID" \
      --source Documents/canvas_camera3d.log --destination "$CAMERA_LOG" >/dev/null 2>&1; then
    ATTEMPT=$((ATTEMPT + 1))
    continue
  fi
  cp "$CAMERA_LOG" "$OUT/camera3d.log"

  # 导出截图并生成 scenarios.json
  xcrun xcresulttool export attachments --path "$RESULT" --output-path "$OUT/attachments" >/dev/null
  if python3 "$TOOLS/make_ios_scenarios.py" "$OUT" "$CAMERA_LOG" >/dev/null; then
    break
  fi
  ATTEMPT=$((ATTEMPT + 1))
done

if [ "$ATTEMPT" -gt 5 ] || [ ! -f "$OUT/scenarios.json" ]; then
  echo "iOS UI test did not produce a complete camera log after 5 attempts"
  exit 1
fi

python3 "$TOOLS/verify3d.py" ios --dir "$OUT" --dpr 3
