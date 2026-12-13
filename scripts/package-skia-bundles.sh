#!/usr/bin/env bash
# 把本地 vcpkg 构建出的 Skia 静态库打包成可上传到 GitHub Release 的压缩包。
#
# 为什么需要：Skia 静态库约 1~2 GB，不能进 Git 仓库；GitHub 托管的 Actions
# runner 也没有这些产物。把压缩包作为 Release asset 上传后，build-packages.yml
# 会下载并解压到 vcpkg/installed/<platform>/<triplet>，从而在托管 runner 上快速构建。
#
# 用法：
#   ./scripts/package-skia-bundles.sh
#   ls -lh dist/skia/
#
# 产物：
#   dist/skia/skia-android-arm64.tar.gz
#   dist/skia/skia-ios-arm64.tar.gz
#   dist/skia/skia-ohos-arm64.tar.gz
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${OUT_DIR:-$ROOT/dist/skia}"

package() {
    local name="$1" dir="$2"
    if [[ ! -d "$dir/include" || ! -d "$dir/lib" ]]; then
        echo "跳过 $name：$dir 缺少 include/ 或 lib/（先运行 vcpkg/scripts/build.sh）" >&2
        return 1
    fi
    echo "==> $name ($(du -sh "$dir" | cut -f1))"
    mkdir -p "$OUT"
    tar -czf "$OUT/$name.tar.gz" -C "$dir" include lib
}

status=0
package skia-android-arm64 "$ROOT/vcpkg/installed/android/arm64-android" || status=1
package skia-ios-arm64 "$ROOT/vcpkg/installed/ios/arm64-ios" || status=1
package skia-ohos-arm64 "$ROOT/vcpkg/installed/ohos/arm64-ohos" || status=1

echo
ls -lh "$OUT"/*.tar.gz 2>/dev/null || true
cat <<'TIPS'

下一步：
1. 在 GitHub 创建 Release（例如 tag: skia-libs-v1）；
2. 上传 dist/skia/*.tar.gz；
3. 在仓库 Settings → Variables 设置 SKIA_RELEASE_TAG=skia-libs-v1
   （或在手动触发 build-packages 时填 skia_release_tag）。
TIPS
exit "$status"
