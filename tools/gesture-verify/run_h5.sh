#!/bin/sh
# H5 3D 画布自动化验证：本地静态服务 → CDP 注入触摸 → 截图 + 相机断言
set -e

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
TOOLS="$ROOT/tools/gesture-verify"
PORT=${PORT:-8124}
OUT="$TOOLS/out/h5-3d"
DIST="$ROOT/h5App/build/distributions"

if [ ! -f "$DIST/index.html" ]; then
  echo "H5 产物不存在：$DIST/index.html"
  echo "先执行：./gradlew :shared:packLocalJSBundleRelease :h5App:publishLocalJSBundle"
  exit 1
fi

if [ ! -d "$TOOLS/node_modules/puppeteer-core" ]; then
  echo "缺少 puppeteer-core，先执行：cd tools/gesture-verify && npm install"
  exit 1
fi

mkdir -p "$OUT"
python3 -m http.server "$PORT" --directory "$DIST" >"$TOOLS/out/h5-server.log" 2>&1 &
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
node capture_h5_3d.cjs --url="http://127.0.0.1:$PORT/index.html?page_name=canvas" --out="$OUT"
python3 verify3d.py h5 --dir "$OUT" --dpr 2
