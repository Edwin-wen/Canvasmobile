#!/usr/bin/env bash
# 本地密钥扫描。与 .github/workflows/secret-scan.yml 使用同一份规则。
#
# 用法：
#   ./scripts/scan-secrets.sh            # 工作区（默认）
#   ./scripts/scan-secrets.sh staged     # 暂存区（pre-commit）
#   ./scripts/scan-secrets.sh history    # 全部 git 历史（需要 gitleaks）
#
# 没装 gitleaks 时会退回 git grep（只扫工作区/暂存区）。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
MODE="${1:-tree}"

if command -v gitleaks >/dev/null 2>&1; then
    case "$MODE" in
        tree)    gitleaks dir . --config .gitleaks.toml --redact --verbose ;;
        staged)  gitleaks git . --staged --config .gitleaks.toml --redact --verbose ;;
        history) gitleaks git . --config .gitleaks.toml --redact --verbose --log-opts="--all" ;;
        *) echo "用法：$0 [tree|staged|history]" >&2; exit 2 ;;
    esac
    exit $?
fi

if [[ "$MODE" == "history" ]]; then
    echo "history 模式需要 gitleaks：https://github.com/gitleaks/gitleaks" >&2
    exit 2
fi

echo "未安装 gitleaks，退回 git grep 检查"
PATTERN='(storePassword|keyPassword)[^,}\n]{0,40}["'"'"'][0-9A-Fa-f]{20,}["'"'"']|/Users/[^/[:space:]"'"'"']+/\.ohos/config/[^"'"'"']+\.(cer|p7b|p12)|BEGIN [A-Z ]*PRIVATE KEY|DEVELOPMENT_TEAM[[:space:]]*=[[:space:]]*[A-Z0-9]{10}'
if [[ "$MODE" == "staged" ]]; then
    # 只检查暂存区新增的行
    if git diff --cached -U0 | grep -nE "^\+.*($PATTERN)"; then
        echo "暂存区发现疑似密钥/签名信息，已阻止提交" >&2
        exit 1
    fi
else
    if git grep -nIE "$PATTERN" -- .; then
        echo "工作区发现疑似密钥/签名信息" >&2
        exit 1
    fi
fi
echo "no leaks found"
