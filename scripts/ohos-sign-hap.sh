#!/usr/bin/env bash
# 用华为 hap-sign-tool 对 unsigned HAP 做本地签名。
#
# 需要的环境变量（建议放 GitHub Secrets / 本地 shell，不要提交）：
#   OHOS_KEY_ALIAS      密钥别名（如 debugKey）
#   OHOS_KEY_PWD        密钥密码
#   OHOS_KEYSTORE       .p12/.jks 路径
#   OHOS_KEYSTORE_PWD   keystore 密码
#   OHOS_APP_CERT       .cer 证书路径
#   OHOS_PROFILE        .p7b profile 路径
#
# 可选：
#   OHOS_HAP_IN         默认 entry-default-unsigned.hap
#   OHOS_HAP_OUT        默认 entry-default-signed.hap
#   OHOS_SIGN_ALG       默认 SHA256withECDSA
#   OHOS_COMPATIBLE_VERSION 默认 12
#   OHOS_SIGN_TOOL      默认 DevEco SDK 里的 hap-sign-tool.jar
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEVECO_HOME="${DEVECO_HOME:-/Applications/DevEco-Studio.app/Contents}"
HAP_IN="${OHOS_HAP_IN:-$ROOT/ohosApp/entry/build/default/outputs/default/entry-default-unsigned.hap}"
HAP_OUT="${OHOS_HAP_OUT:-$ROOT/ohosApp/entry/build/default/outputs/default/entry-default-signed.hap}"
SIGN_TOOL="${OHOS_SIGN_TOOL:-$DEVECO_HOME/sdk/default/openharmony/toolchains/lib/hap-sign-tool.jar}"

for var in OHOS_KEY_ALIAS OHOS_KEY_PWD OHOS_KEYSTORE OHOS_KEYSTORE_PWD OHOS_APP_CERT OHOS_PROFILE; do
    if [[ -z "${!var:-}" ]]; then
        echo "缺少环境变量：$var" >&2
        exit 1
    fi
done
for file in "$SIGN_TOOL" "$HAP_IN" "$OHOS_KEYSTORE" "$OHOS_APP_CERT" "$OHOS_PROFILE"; do
    [[ -f "$file" ]] || { echo "找不到文件：$file" >&2; exit 1; }
done

mkdir -p "$(dirname "$HAP_OUT")"
java -jar "$SIGN_TOOL" sign-app \
    -mode localSign \
    -keyAlias "$OHOS_KEY_ALIAS" \
    -keyPwd "$OHOS_KEY_PWD" \
    -keystoreFile "$OHOS_KEYSTORE" \
    -keystorePwd "$OHOS_KEYSTORE_PWD" \
    -appCertFile "$OHOS_APP_CERT" \
    -profileFile "$OHOS_PROFILE" \
    -inFile "$HAP_IN" \
    -outFile "$HAP_OUT" \
    -signAlg "${OHOS_SIGN_ALG:-SHA256withECDSA}" \
    -compatibleVersion "${OHOS_COMPATIBLE_VERSION:-12}" \
    -signCode 1

echo "signed HAP: $HAP_OUT"
ls -lh "$HAP_OUT"
