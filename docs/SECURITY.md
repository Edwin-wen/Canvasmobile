# 安全说明（公开仓库）

> 最后更新：2026-12-14

## 1. 当前策略

本仓库是公开仓库，以下内容**永远不提交**：

- HarmonyOS / iOS / Android 的签名证书、keystore、`.p12` / `.p7b` / `.cer` / `.mobileprovision`；
- `storePassword` / `keyPassword` / keystore 密码、Apple ID 密码、任何 API token；
- `DEVELOPMENT_TEAM`、证书路径、个人设备序列号 / UDID 等个人标识。

签名只在两处配置：

| 场景 | 方式 |
| --- | --- |
| 本地开发 | Xcode 里选 Team；DevEco 里配置 Signing Configs（只改本地文件，不提交） |
| GitHub Actions | 仓库 Secrets（见下） |

`.gitignore` 已排除常见密钥文件；`secret-scan.yml` + `scripts/scan-secrets.sh` 会扫描
工作区和历史。建议同时开启 GitHub 仓库的 **Secret scanning / Push protection**。

## 2. 已发现并已清理的问题（2026-12-14）

扫描当前工作区时发现以下内容，**已在当前 HEAD 清理**：

| 位置 | 内容 | 当前状态 |
| --- | --- | --- |
| `ohosApp/build-profile.json5` | HarmonyOS `signingConfigs`：本机证书路径 `~/.ohos/config/*.{cer,p7b,p12}`、加密后的 `storePassword` / `keyPassword` | 已删除整段 `signingConfigs`，只保留构建配置 |
| `iosApp/iosApp.xcodeproj/project.pbxproj` | `DEVELOPMENT_TEAM = ...`（4 处） | 已删除；本地/Xcode 或 CI 传入 |
| `docs/CanvasGLView-实现与验证.md` | 鸿蒙真机序列号 | 已替换为「真机」 |
| `tools/gesture-verify/README.md` | iOS Team ID | 已替换为占位说明 |
| `vcpkg/README.md` | `/Users/<name>/...` 本机绝对路径 | 已替换为 `<repo>/...` |

### 历史清理与仓库迁移（2026-12-14）

这些值曾存在于**旧仓库 `Edwin-wen/Canvamobile`** 的历史中（初始提交，改写前为 `cc02253`），
并且已经公开。当前仓库已执行 `git filter-repo`：

- 替换历史中的 OHOS 签名密码/证书路径、`DEVELOPMENT_TEAM`、设备序列号与本机路径；
- 将提交作者/committer 统一为 `Edwin-wen <Edwin-wen@users.noreply.github.com>`；
- 迁移到新仓库 **<https://github.com/Edwin-wen/Canvasmobile>**；
- 新仓库历史已用 `gitleaks git --log-opts=--all` 复扫：**0 命中**。

**仍需你完成（重要）**：

1. **轮换旧签名材料**：旧仓库公开期间这些值可能已被读取；请重新生成 HarmonyOS 调试密钥/证书/profile
   并更换密码。旧密码即使只是 DevEco 加密值，也按已泄露处理。
2. **旧仓库已删除**：`Edwin-wen/Canvamobile` 在 2026-12-14 检查返回 HTTP 404；
   如果还有 fork、缓存或本地镜像，仍需按泄露处理（旧签名材料一律轮换）。
3. 在新仓库开启 **Secret scanning / Push protection**，并保持 `secret-scan.yml` 常开。
4. 如果需要把作者信息改回可关联的 GitHub noreply，请使用带账号 ID 的格式
   `<id>+Edwin-wen@users.noreply.github.com`（本次为去掉个人邮箱使用了不带 ID 的形式）。

> 注意：改写历史/删除旧仓库都无法收回已经被 fork、缓存或搜索引擎索引的副本，所以**轮换密钥是必须的**。

## 3. 历史改写步骤（本次已执行；以下保留作以后参考）

```bash
# 0) 备份（mirror 包含所有 refs）
git clone --mirror https://github.com/<owner>/<repo>.git /tmp/repo-backup.git

# 1) 安装 git-filter-repo（任选其一）
brew install git-filter-repo
# 或 pipx install git-filter-repo

# 2) 在一个全新 clone 里操作（filter-repo 要求干净工作区）
git clone https://github.com/<owner>/<repo>.git repo-clean
cd repo-clean

# 3) 从旧提交里提取敏感值，生成替换表（值不写进仓库）
OLD=$(git log --reverse --format=%H -- ohosApp/build-profile.json5 | head -1)
git show "$OLD:ohosApp/build-profile.json5" \
  | grep -E '"(certpath|keyPassword|profile|storeFile|storePassword)"' \
  | sed -E 's/^[[:space:]]*"[^"]+": "(.*)"[,]?$/\1/' \
  | sort -u \
  | while read -r v; do printf '%s==>***REMOVED***\n' "$v"; done > /tmp/replacements.txt

# 4) 改写全部历史
git filter-repo --replace-text /tmp/replacements.txt --force

# 5) 重新加 remote 并强推（会改写所有 commit hash；本次已迁到 Canvasmobile）
git remote add origin https://github.com/<owner>/<repo>.git
git push --force --all
git push --force --tags
```

> 如果只是想让仓库干净、不介意丢失旧历史：删掉远端仓库重新 `git init` 并推送当前 HEAD 更简单。

## 4. 本地签名配置（不要提交）

### iOS

- Xcode → target `iosApp` / `iosAppUITests` → Signing & Capabilities → 选择 Team；
- 命令行真机测试可传环境变量：`IOS_DEVELOPMENT_TEAM=<team-id> ./tools/gesture-verify/run_ios_3d.sh`；
- CI 的 iOS IPA 是**未签名**的（见 README 的侧载说明）。

### HarmonyOS

- DevEco 自动签名会把材料写到 `ohosApp/.sign/sign-config.json5`（含证书路径与加密密码）。
  该目录已在 `.gitignore` 和 `.gitleaks.toml` 中排除，**不要提交**。
- 由于仓库的 `ohosApp/build-profile.json5` 是脱敏版本，DevEco 直接 Run 可能报
  `no signature file`；执行 `./scripts/ohos-use-local-signing.sh` 把本地签名注入后再构建。
  注入后该文件会变脏，**不要提交**；恢复用 `./scripts/ohos-restore-signing.sh`。

- DevEco Studio → File → Project Structure → Signing Configs → 自动/手动签名；
  DevEco 会把配置写回 `ohosApp/build-profile.json5`，**提交前务必检查 `git diff`**，
  或执行 `git update-index --skip-worktree ohosApp/build-profile.json5` 让 Git 忽略本地改动；
- CI 可用 `scripts/ohos-sign-hap.sh`，签名材料通过 GitHub Secrets 注入：

  | Secret | 说明 |
  | --- | --- |
  | `OHOS_P12_BASE64` | keystore `.p12` 的 base64 |
  | `OHOS_CERT_BASE64` | 应用证书 `.cer` 的 base64 |
  | `OHOS_PROFILE_BASE64` | 已签名 profile `.p7b` 的 base64 |
  | `OHOS_STORE_PASSWORD` | keystore 密码 |
  | `OHOS_KEY_PASSWORD` | key 密码 |
  | `OHOS_KEY_ALIAS` | 默认 `debugKey` |

  base64 生成：`base64 -i app.p12 | pbcopy`（macOS）。

## 5. 扫描

```bash
# 工作区
./scripts/scan-secrets.sh

# 暂存区（pre-commit）
git config core.hooksPath .githooks
git commit ...        # 会自动跑 scripts/scan-secrets.sh staged

# 全部历史（会报告旧提交里的历史泄露）
./scripts/scan-secrets.sh history
```

CI：`.github/workflows/secret-scan.yml` 在 push / PR 时跑 `gitleaks dir`，
并用 `gitleaks git` 扫描历史（历史发现只告警，不阻塞，避免旧提交导致所有 PR 红）。

## 6. 其他

- 不要把 `local.properties`、`Pods/`、`oh_modules/`、`vcpkg/installed/` 提交进仓库；
  `.gitignore` 已覆盖。
- 提交前建议 `git diff --cached` 自查；发现误提交立即轮换并清理历史。
