#!/usr/bin/env bash
# 把 xcodebuild 产出的 .app 打成未签名 IPA（供 AltStore / Sideloadly 等侧载工具重签）。
#
# 用法：./scripts/ios-package-ipa.sh <iosApp.app> <output.ipa>
set -euo pipefail

APP="${1:?usage: ios-package-ipa.sh <iosApp.app> <output.ipa>}"
OUT="${2:?usage: ios-package-ipa.sh <iosApp.app> <output.ipa>}"

if [[ ! -d "$APP" ]]; then
    echo "找不到 .app：$APP" >&2
    exit 1
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK/Payload"
cp -R "$APP" "$WORK/Payload/"
# ditto 保留扩展属性/资源分支，比 zip 更接近 Xcode 的打包结果
if command -v ditto >/dev/null 2>&1; then
    ditto -c -k --sequesterRsrc --keepParent "$WORK/Payload" "$OUT"
else
    (cd "$WORK" && zip -qry "$OUT" Payload)
fi
echo "IPA: $OUT"
ls -lh "$OUT"
