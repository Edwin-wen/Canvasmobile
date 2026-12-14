#!/usr/bin/env bash
# 把 DevEco 自动签名生成的本地配置（ohosApp/.sign/sign-config.json5）注入
# ohosApp/build-profile.json5，让 DevEco/hvigor 产出 signed HAP。
#
# 为什么需要手动注入：仓库里的 build-profile.json5 是脱敏版本（不含 signingConfigs），
# 而 hvigor 只会读 build-profile.json5。DevEco 的自动签名会把材料写到 .sign/，
# 但不会自动改回被我们脱敏的 build-profile。
#
# 注意：执行后 build-profile.json5 会包含本机证书路径和加密密码，**不要提交**。
# 恢复脱敏版本：./scripts/ohos-restore-signing.sh
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SIGN_CONFIG="${1:-$ROOT/ohosApp/.sign/sign-config.json5}"
PROFILE="$ROOT/ohosApp/build-profile.json5"

[[ -f "$SIGN_CONFIG" ]] || { echo "找不到签名配置：$SIGN_CONFIG" >&2; exit 1; }
[[ -f "$PROFILE" ]] || { echo "找不到 $PROFILE" >&2; exit 1; }

python3 - "$SIGN_CONFIG" "$PROFILE" <<'PYEOF'
import json
import re
import sys

sign_path, profile_path = sys.argv[1], sys.argv[2]
with open(sign_path, encoding="utf-8") as handle:
    source = json.load(handle)
configs = source.get("signingConfigs")
if not isinstance(configs, list) or not configs:
    raise SystemExit("签名配置里没有 signingConfigs 数组")

text = open(profile_path, encoding="utf-8").read()

# 删除已有的 signingConfigs 块（支持 JSON 字符串/括号匹配）
def strip_signing_configs(value: str) -> str:
    key = '"signingConfigs"'
    index = value.find(key)
    if index < 0:
        return value
    colon = value.find(":", index + len(key))
    if colon < 0:
        return value
    start = colon + 1
    while start < len(value) and value[start] in " \t\r\n":
        start += 1
    if start >= len(value) or value[start] != "[":
        return value
    depth = 0
    in_string = False
    escaped = False
    for pos in range(start, len(value)):
        ch = value[pos]
        if in_string:
            if escaped:
                escaped = False
            elif ch == "\\":
                escaped = True
            elif ch == '"':
                in_string = False
            continue
        if ch == '"':
            in_string = True
        elif ch == "[":
            depth += 1
        elif ch == "]":
            depth -= 1
            if depth == 0:
                end = pos + 1
                # 连同后面可能的逗号一起删掉
                if end < len(value) and value[end] == ",":
                    end += 1
                return value[:index] + value[end:]
    return value

text = strip_signing_configs(text)

block = "  \"signingConfigs\": " + json.dumps(configs, ensure_ascii=False, indent=2).replace("\n", "\n  ") + ",\n"
text = text.replace('"app": {', '"app": {\n' + block, 1)

# product 增加 signingConfig 引用（只处理 products 里第一个 default）
text, count = re.subn(
    r'("products"\s*:\s*\[\s*\{\s*\n)(\s*)"name": "default"',
    r'\1\2"signingConfig": "default",\n\2"name": "default"',
    text,
    count=1,
)
if count == 0:
    # 已经有 signingConfig 的情况
    if '"signingConfig": "default"' not in text:
        raise SystemExit("无法在 products 中插入 signingConfig")

open(profile_path, "w", encoding="utf-8").write(text)
print("已注入 signingConfigs ->", profile_path)
print("提醒：build-profile.json5 现在包含本机签名信息，不要提交；恢复用 scripts/ohos-restore-signing.sh")
PYEOF
