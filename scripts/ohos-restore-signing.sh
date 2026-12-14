#!/usr/bin/env bash
# 恢复脱敏的 ohosApp/build-profile.json5（去掉本机 signingConfigs）。
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
git checkout -- ohosApp/build-profile.json5
echo "已恢复脱敏的 ohosApp/build-profile.json5"
