#!/usr/bin/env bash
# 构建鸿蒙 HAP（不安装）。DevEco 路径可用 DEVECO_HOME 覆盖。
#
# 仓库不再提交签名配置；本脚本默认产出 unsigned HAP。
# 需要侧载签名包时，构建后用 scripts/ohos-sign-hap.sh 签名，或在 DevEco 里本地配置签名。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEVECO_HOME="${DEVECO_HOME:-/Applications/DevEco-Studio.app/Contents}"
SDK_HOME="$DEVECO_HOME"
NODE="${NODE:-$SDK_HOME/tools/node/bin/node}"
HVIGOR="${HVIGOR:-$SDK_HOME/tools/hvigor/bin/hvigorw.js}"
OHPM="${OHPM:-$SDK_HOME/tools/ohpm/bin/ohpm}"

export DEVECO_SDK_HOME="$SDK_HOME/sdk"
export PATH="$DEVECO_SDK_HOME:$SDK_HOME/jbr/Contents/Home/bin:$SDK_HOME/tools/node/bin:$SDK_HOME/tools/ohpm/bin:$SDK_HOME/tools/hvigor/bin:$PATH"

cd "$ROOT/ohosApp"

# Kuikly 的 hvigor 插件要求 local.properties 存在（仓库不提交，含本机路径）。
# CI / 新克隆里按 example 生成默认值，指向仓库内的 shared 模块。
if [[ ! -f local.properties ]]; then
    echo "未找到 ohosApp/local.properties，按 local.properties.example 生成默认值"
    cp local.properties.example local.properties
fi

if [[ -x "$OHPM" ]]; then
    "$OHPM" install --all
fi
"$NODE" "$HVIGOR" --mode module -p module=entry@default -p product=default \
    -p requiredDeviceType=phone assembleHap --analyze=normal --parallel

HAP="$ROOT/ohosApp/entry/build/default/outputs/default/entry-default-unsigned.hap"
if [[ -n "${OHOS_HAP_OUT:-}" ]]; then
    mkdir -p "$(dirname "$OHOS_HAP_OUT")"
    cp "$HAP" "$OHOS_HAP_OUT"
    HAP="$OHOS_HAP_OUT"
fi
echo "HAP: $HAP"
ls -lh "$HAP"
