#!/bin/sh
# H5 桌面鼠标验证：本地静态服务 → CDP 注入鼠标事件 → 断言相机状态
set -e

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
TOOLS="$ROOT/tools/gesture-verify"
PORT=${PORT:-8125}
OUT="$TOOLS/out/h5-mouse"
DIST="$ROOT/h5App/build/distributions"

if [ ! -f "$DIST/index.html" ]; then
  echo "H5 产物不存在：$DIST/index.html"
  echo "先执行：./gradlew :h5App:publishLocalJSBundle"
  exit 1
fi

if [ ! -d "$TOOLS/node_modules/puppeteer-core" ]; then
  echo "缺少 puppeteer-core，先执行：cd tools/gesture-verify && npm install"
  exit 1
fi

mkdir -p "$OUT"
python3 -m http.server "$PORT" --directory "$DIST" >"$TOOLS/out/h5-mouse-server.log" 2>&1 &
SERVER_PID=$!
trap 'kill $SERVER_PID 2>/dev/null || true' EXIT INT TERM

i=0
while [ $i -lt 50 ]; do
  if curl -sf -o /dev/null "http://127.0.0.1:$PORT/index.html"; then
    break
  fi
  i=$((i + 1))
  sleep 0.1
done

cd "$TOOLS"
node capture_h5_mouse.cjs --url="http://127.0.0.1:$PORT/index.html?page_name=canvas" --out="$OUT"
python3 verify_h5_mouse.py --dir "$OUT"
