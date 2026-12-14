#!/usr/bin/env bash
# 把本地 vcpkg 构建出的 Skia 静态库打包成可上传到 GitHub Release 的压缩包。
#
# 注意：macOS 的 bsdtar 默认会写入 AppleDouble 的 ._* 元数据文件，CMake 的
# file(GLOB "${SKIA_DIR}/lib/*.a") 会把 ._libskia.a 也当成静态库传给链接器，
# Linux 上必然报 `ld.lld: error: ._libskia.a:1: unknown directive`。
# 因此这里统一加 COPYFILE_DISABLE=1（bsdtar）并用 --no-xattrs，排除任何 ._* 条目。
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
#   dist/skia/skia-canvaskit.tar.gz
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${OUT_DIR:-$ROOT/dist/skia}"

# 清理已解压目录里的 AppleDouble 文件（历史产物的残留）
strip_appledouble() {
    find "$1" -name '._*' -delete 2>/dev/null || true
    find "$1" -name '.DS_Store' -delete 2>/dev/null || true
}

package() {
    local name="$1" dir="$2"
    if [[ ! -d "$dir/include" || ! -d "$dir/lib" ]]; then
        echo "跳过 $name：$dir 缺少 include/ 或 lib/（先运行 vcpkg/scripts/build.sh）" >&2
        return 1
    fi
    strip_appledouble "$dir"
    echo "==> $name ($(du -sh "$dir" | cut -f1))"
    mkdir -p "$OUT"
    # COPYFILE_DISABLE=1 阻止 bsdtar 生成 ._*；--no-xattrs 去掉扩展属性。
    # 仍显式排除 ._* 与 .DS_Store，兼容 GNU tar（无 --no-xattrs）。
    COPYFILE_DISABLE=1 tar --no-xattrs -czf "$OUT/$name.tar.gz" \
        --exclude '._*' --exclude '.DS_Store' \
        -C "$dir" include lib 2>/dev/null \
        || COPYFILE_DISABLE=1 tar -czf "$OUT/$name.tar.gz" \
            --exclude '._*' --exclude '.DS_Store' -C "$dir" include lib
    if tar -tzf "$OUT/$name.tar.gz" | grep -qE '(^|/)\._'; then
        echo "错误：$name.tar.gz 仍包含 AppleDouble ._* 文件" >&2
        return 1
    fi
}


# CanvasKit（wasm + js）体积小，但 CI 同样构建不出来，单独打包。
package_canvaskit() {
    local dir="$ROOT/vcpkg/installed/wasm/canvaskit"
    if [[ ! -f "$dir/canvaskit.js" || ! -f "$dir/canvaskit.wasm" ]]; then
        echo "跳过 skia-canvaskit：$dir 缺少 canvaskit.js/canvaskit.wasm（先运行 vcpkg/scripts/build.sh wasm）" >&2
        return 1
    fi
    echo "==> skia-canvaskit ($(du -sh "$dir" | cut -f1))"
    mkdir -p "$OUT"
    tar -czf "$OUT/skia-canvaskit.tar.gz" -C "$dir" canvaskit.js canvaskit.wasm build-info.txt
}

status=0
package skia-android-arm64 "$ROOT/vcpkg/installed/android/arm64-android" || status=1
package skia-ios-arm64 "$ROOT/vcpkg/installed/ios/arm64-ios" || status=1
package skia-ohos-arm64 "$ROOT/vcpkg/installed/ohos/arm64-ohos" || status=1
package_canvaskit || status=1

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
