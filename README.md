# Canvamobile

跨平台 **3D 画布**示例：一份 Skia 绘制核心 + 一份 scene 协议，跑在 **Android / iOS / 鸿蒙 / H5 / 微信小程序** 五端。
当前画布内容是「六面六色立方体 + 世界坐标轴」，支持单指轨道旋转、双指缩放/平移、双击复位和惯性。

![3D canvas](docs/assets/canvas-3d.png)

## 特性

- **五端同一份 scene JSON**：`clear` / `rect` / `line`（2D）+ `cube` / `axes`（3D，世界坐标）。
- **3D 投影在核心里完成**：透视投影、背面剔除、深度排序，输出屏幕空间 quad/line；五端播放器只负责画多边形/线段。
- **手势**：单指拖动 = 轨道旋转（yaw/pitch，夹紧 ±89°）；双指捏合 = 缩放（0.5~4）；双指拖动 = 平移；双击复位；松手惯性。
- **桌面鼠标**：左键拖动 = 旋转；滚轮 = 以光标为焦点缩放；右键/中键拖动 = 平移；双击复位。
- **2D 兼容**：scene 不含 3D 图元时仍走原来的 2D 相机（平移/缩放/双击/惯性），行为未变。
- **真机自动化验证**：H5 用 CDP 注入触摸，Android 用 `sendevent`，鸿蒙用 `uitest`，iOS 用 XCUITest；截图与相机状态逐帧比对。

## 平台与绘制后端

| 端 | 宿主实现 | 绘制 | 验证 |
| --- | --- | --- | --- |
| Android | `GLSurfaceView` / `View` + JNI | raster / GPU（Ganesh GL） | 模拟器自动（`run_android_3d.sh`） |
| iOS | `CanvasGLView.m` + Metal/EAGL | raster / GPU（Ganesh Metal） | 真机自动（XCUITest，`run_ios_3d.sh`） |
| 鸿蒙 | `XComponent` + EGL/GLES3 + NAPI | raster / GPU | 真机自动（`run_ohos_3d.sh`，双指手动） |
| H5 | `<canvas>` + CanvasKit（WASM） | WebGL / 软件 surface | 触屏自动（`run_h5.sh`）+ 鼠标自动（`run_h5_mouse.sh`） |
| 微信小程序 | `<canvas type="2d">` + Canvas2D | Canvas2D（不支持 Skia GPU） | 构建 + 开发者工具手动 |

## 应用标识

| 平台 | 应用 ID | 说明 |
| --- | --- | --- |
| Android | `com.edwin.canvasmobile` | `applicationId`；Activity 类仍在原 Kotlin 包 `com.edwin.glfwmobile.KuiklyRenderActivity`，`namespace` 未改 |
| iOS | `com.edwin.canvasmobile` | UI 测试 runner：`com.edwin.canvasmobile.uitests` |
| HarmonyOS | `com.edwin.canvasmobile` | `AppScope/app.json5` 的 `bundleName`；签名 profile 需按新 bundleName 重新生成 |
| H5 / 小程序 | 无 bundle id | 通过页面名 / 组件名关联 |

> Android 只改了 `applicationId`，没有大规模重命名 Kotlin/Java 包（`namespace` 仍是
> `com.edwin.glfwmobile`），避免动 JNI 符号和共享层 import。启动 Activity 的命令要写全类名：
> `adb shell am start -n com.edwin.canvasmobile/com.edwin.glfwmobile.KuiklyRenderActivity`。

## 架构

```
                    shared/（Kuikly commonMain）
        ┌─────────────────────────────────────────────┐
        │ CanvasPage / CanvasScene / CanvasGLView      │
        │ 只声明「画什么」：clear/rect/line/cube/axes    │
        └───────────────────┬─────────────────────────┘
                            │ scene JSON（跨端唯一协议）
        ┌───────────────────┴─────────────────────────┐
        │                                             │
  原生三端（Android/iOS/鸿蒙）                  Web 两端（H5/小程序）
  cppCore/canvasCore（C++/Skia）               canvasWeb（Kotlin/JS）
  camera.cpp / camera3d.cpp / scene3d.cpp      CanvasCamera.kt / OrbitCamera.kt / Scene3D.kt
  painter.cpp（Skia 绘制）                      CanvasKitRenderer（H5）/ Canvas2D（小程序）
        └─────────────────────────────────────────────┘
```

- `cppCore/canvasCore`：唯一 C ABI（`canvas_core.h`），Android/iOS/鸿蒙共用同一份 Skia 实现。
- `canvasWeb`：H5 与小程序共用的 scene 解析、3D 投影和相机；H5 用 CanvasKit，小程序用 Canvas2D。
- 相机/手势算法只有一份规范、两份实现（C++ / Kotlin），规范见 [3D 画布方案](docs/plan/3D画布与轨道相机方案.md)。

## 目录

```
.
├── androidApp/                 Android 宿主 + JNI
├── iosApp/                     iOS 宿主 + XCUITest（Canvas3DUITests）
├── ohosApp/                    鸿蒙宿主 + NAPI/EGL
├── h5App/                      H5 宿主（CanvasKit）
├── miniApp/                    微信小程序宿主（Canvas2D）
├── shared/                     Kuikly 共享业务层（页面 + scene DSL）
├── canvasWeb/                  Web 端 scene 解析 / 投影 / 相机
├── cppCore/canvasCore/         C++ 绘制核心（scene/camera/painter/3D）
│   └── tests/                  宿主侧单测（不依赖 Skia/设备）
├── tools/gesture-verify/       H5/Android/鸿蒙/iOS 手势与截图验证脚本
├── vcpkg/                      Skia 依赖清单与构建脚本（产物不入库）
├── scripts/                    打包/签名辅助脚本
├── docs/                       方案、验证记录、安全说明
└── .github/workflows/          GitHub Actions（打包 + 密钥扫描）
```

## 环境要求

| 工具 | 版本/说明 |
| --- | --- |
| JDK | 17+（本机验证用 21） |
| Android SDK / NDK | compileSdk 34；NDK `27.1.12297006`；CMake `3.22.1` |
| Xcode | 16+（本项目在 Xcode 26.6 上验证）；CocoaPods |
| DevEco Studio | HarmonyOS SDK（`5.0.0(12)`），用于鸿蒙构建/签名 |
| Node.js | 18+（Kotlin/JS、验证脚本） |
| Python 3 | 验证脚本需要 Pillow / numpy |
| Skia | 由 `vcpkg/scripts/build.sh` 本机构建，产物不入库（见下） |

### JDK / DevEco 兼容说明

DevEco Studio 自带 **JBR 25**，而本项目固定的 Gradle **8.11.1** 最高只支持 Java 23，
直接用 DevEco 的 JBR 跑 Gradle 会报 `What went wrong: 25.0.2`。仓库里的 `gradlew` 已加兼容逻辑：

- 当前 Java ≥ 24 时自动切换到本机 JDK 17/21/23（macOS 通过 `/usr/libexec/java_home` 查找，
  也会扫描 `~/.jdks`、`/Library/Java/JavaVirtualMachines`、Homebrew OpenJDK 等常见路径）；
- 也可以用 `CANVAS_GRADLE_JAVA_HOME=/path/to/jdk-17` 显式指定；
- 如果机器上只有 JDK 25，会给出明确错误，请先安装 JDK 17 或 21。

> Windows 的 `gradlew.bat` 未加这段逻辑；Windows 构建请确保 `JAVA_HOME` 指向 JDK 17~23。

### Skia 静态库（必须先准备）

仓库不包含 Skia 二进制（约 1~2 GB/端，`.gitignore` 已排除）。首次构建前：

```bash
vcpkg/scripts/bootstrap.sh            # 可选：把 vcpkg 钉到固定提交（否则复用 ~/ENV/vcpkg）
vcpkg/scripts/build.sh android        # -> vcpkg/installed/android/arm64-android
vcpkg/scripts/build.sh ios            # -> vcpkg/installed/ios/arm64-ios
vcpkg/scripts/build.sh ohos           # -> vcpkg/installed/ohos/arm64-ohos
vcpkg/scripts/build.sh wasm           # -> vcpkg/installed/wasm/canvaskit（H5/小程序）
```

产物布局为 `include/skia` + `lib/*.a`，`canvas_core` 的 CMake 只需要 `-DSKIA_DIR=<该目录>`。

## 快速开始（H5，最快）

```bash
# 1) CanvasKit + 业务 JS（publishLocalJSBundle 已自动依赖 :shared:packLocalJSBundleRelease）
vcpkg/scripts/build.sh wasm
./gradlew :h5App:publishLocalJSBundle

# 2) 静态服务
python3 -m http.server 8080 --directory h5App/build/distributions

# 3) 浏览器打开（进入画布页）
open "http://127.0.0.1:8080/index.html?page_name=canvas"
```

也可以直接从 App 首页点「进入画布」。

## 构建

### Android

```bash
./gradlew :androidApp:assembleDebug
# APK: androidApp/build/outputs/apk/debug/androidApp-debug.apk
./gradlew :androidApp:installDebug
```

Skia 路径默认 `vcpkg/installed/android/arm64-android`，可用 `-Pskia.android.dir=...` 覆盖。

### iOS

```bash
# 生成 shared pod + 安装 Pods（首次或 shared 变更后）
./gradlew :shared:podInstall
open iosApp/iosApp.xcworkspace
# 真机：Xcode → Signing & Capabilities 选择你的 Team（仓库不提交 DEVELOPMENT_TEAM）
```

命令行构建（设备 SDK，未签名）：

```bash
xcodebuild -workspace iosApp/iosApp.xcworkspace -scheme iosApp \
  -configuration Release -sdk iphoneos -destination 'generic/platform=iOS' \
  CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO build
```

### 鸿蒙

用 DevEco Studio 打开 `ohosApp`，在 **Project Structure → Signing Configs** 里本地配置签名
（仓库不提交签名材料），然后运行 `entry`。

命令行（不安装）：

```bash
./scripts/ohos-build-hap.sh
# 无签名配置时产出 entry-default-unsigned.hap
# 配置了本地签名时同时产出 entry-default-signed.hap
```

**DevEco 本地签名**：DevEco 的自动签名会在 `ohosApp/.sign/sign-config.json5` 生成本地材料
（已在 `.gitignore` 中）。仓库里的 `build-profile.json5` 是脱敏版本，hvigor 不会自动关联，
所以直接 Run 可能报 `Install Failed: no signature file`。执行一次：

```bash
./scripts/ohos-use-local-signing.sh     # 把 .sign 的签名注入 build-profile.json5（仅本地）
# 然后 DevEco 里重新 Run；会产出 entry-default-signed.hap
./scripts/ohos-restore-signing.sh       # 想恢复脱敏版本时执行
```

> 注入后的 `build-profile.json5` 含本机证书路径和加密密码，**不要提交**。
> 仓库已启用 `.gitleaks.toml` 与 pre-commit hook 拦截这类内容。

需要 CI 签名时，用 GitHub Secrets / 本地环境变量调用 `./scripts/ohos-sign-hap.sh`（见下文）。

### 微信小程序

```bash
./gradlew :miniApp:jsMiniAppDevelopmentWebpack
# 微信开发者工具打开 miniApp/dist
```

## 验证

### C++ 单测（不需要 Skia/设备）

```bash
clang++ -std=c++17 -IcppCore/canvasCore/src \
  cppCore/canvasCore/tests/camera3d_test.cpp cppCore/canvasCore/src/camera3d.cpp \
  -o /tmp/camera3d_test && /tmp/camera3d_test

clang++ -std=c++17 -IcppCore/canvasCore/src \
  cppCore/canvasCore/tests/scene3d_test.cpp \
  cppCore/canvasCore/src/scene3d.cpp cppCore/canvasCore/src/camera3d.cpp \
  -o /tmp/scene3d_test && /tmp/scene3d_test

clang++ -std=c++17 -IcppCore/canvasCore/src -IcppCore/canvasCore/third_party \
  cppCore/canvasCore/tests/scene_test.cpp cppCore/canvasCore/src/scene.cpp \
  -o /tmp/scene_test && /tmp/scene_test
```

### 端到端手势/截图

```bash
# H5（CDP 注入触摸）
cd tools/gesture-verify && npm install && ./run_h5.sh

# H5 桌面鼠标（CDP 注入真实鼠标：拖动旋转 / 滚轮缩放）
./run_h5_mouse.sh

# Android 模拟器（adb root + sendevent MT-B）
./run_android_3d.sh

# 鸿蒙真机（uitest；双指需手动）
./run_ohos_3d.sh

# iOS 真机（XCUITest）
IOS_DEVELOPMENT_TEAM=<your-team-id> ./run_ios_3d.sh
```

每个脚本都会产出截图 + 相机状态，并用 `verify3d.py` **独立复算投影**后断言可见面质心、
旋转/缩放/俯仰/复位/惯性等行为。详细结果见 [CanvasGLView-实现与验证.md](docs/CanvasGLView-实现与验证.md)。

## GitHub Actions 打包

| job | 产物 | runner |
| --- | --- | --- |
| `android` | `Canvamobile-android-debug.apk` | GitHub 托管 ubuntu-latest |
| `ios` | `Canvamobile-ios-unsigned.ipa` | GitHub 托管 macos-15 |
| `h5` | `Canvamobile-h5.zip`（静态站点，含 CanvasKit） | GitHub 托管 ubuntu-latest |
| `ohos` | `Canvamobile-ohos-signed.hap` 或 unsigned HAP | **self-hosted**（需 DevEco，label `self-hosted, macOS, ohos`；变量 `OHOS_RUNNER=true` 时执行） |
| `release` | 把上面所有产物挂到 GitHub Release | GitHub 托管 ubuntu-latest |
| `secret-scan.yml` | gitleaks 扫描（工作区 + 历史告警） | GitHub 托管 |

### 产物在哪

构建产物有两份：

1. **Actions Artifacts**（原始存放）：仓库 → Actions → 选一次 run → 页面底部 Artifacts。
   注意 `upload-artifact` **不会**创建 GitHub Release，产物只挂在 run 上，默认保留 90 天。
2. **GitHub Releases**（对外分发）：最后的 `release` job 汇总三个平台产物并发布：
   - 手动触发时用 `release_tag` 输入，留空自动生成 `build-<run_number>`；
   - 推送 `v*` tag 时直接挂到该 tag 的 Release；
   - 同 tag 重复运行会 `--clobber` 覆盖资产。

若发布失败并提示权限不足，去仓库 **Settings → Actions → General → Workflow permissions**
选择 **Read and write permissions**（`release` job 已单独声明 `contents: write`，但仓库级别的
默认设置若被限制为只读，`GITHUB_TOKEN` 仍然无法创建 Release）。

### 常见 CI 失败与处理

| 现象 | 原因 | 处理 |
| --- | --- | --- |
| `ld.lld: error: ._libskia.a:1: unknown directive` | macOS 打包时写入 AppleDouble `._*` 文件，被 `file(GLOB lib/*.a)` 收进链接参数 | `package-skia-bundles.sh` 已加 `COPYFILE_DISABLE=1 --no-xattrs --exclude '._*'`；**旧资产需要重新打包上传** |
| `Received status code 429 from server: Too Many Requests` | Maven Central 限流 | `buildSrc/settings.gradle.kts` + 根 settings 都配了腾讯云镜像；workflow 内置 60s 后重试一次 |
| `iosApp does not contain a scheme named "iosApp"` | scheme 只在 `xcuserdata`（被 `.gitignore` 忽略） | 仓库已强加 `iosApp.xcodeproj/xcshareddata/xcschemes/iosApp.xcscheme` |
| `Failed to find package 'tools'`（Android SDK 步骤） | `android-actions/setup-android@v3` 安装已下线的包 | 已改用 runner 预装 SDK + 直接调 `sdkmanager` |
| `find: iosApp/Build/Products: No such file` | CI 没有本地 `SYMROOT`，产物落在 DerivedData | workflow 已加 `-derivedDataPath build/DerivedData` 并兼容两处路径 |

### 为什么需要先上传 Skia bundle

GitHub 托管的 runner 没有仓库里的 Skia 静态库，也无法在限时内从源码构建三端 Skia。仓库提供的
`scripts/package-skia-bundles.sh` 会把本机产物打成压缩包：

```bash
./scripts/package-skia-bundles.sh
# dist/skia/skia-android-arm64.tar.gz
# dist/skia/skia-ios-arm64.tar.gz
# dist/skia/skia-ohos-arm64.tar.gz
# dist/skia/skia-canvaskit.tar.gz   （H5 / 小程序用的 CanvasKit）
```

把 `dist/skia/*.tar.gz` 上传到 GitHub Release（当前仓库已上传到 tag **`skia-libs-v1`**），
然后在仓库 **Settings → Variables** 设置：

```
SKIA_RELEASE_TAG = skia-libs-v1
```

之后在 Actions 里手动触发 `build-packages`（或推送 `v*` tag）即可。四端产物都会作为
workflow artifact 产出；Skia/CanvasKit 下载有 `actions/cache` 缓存，重复构建不必重新拉取。

> ⚠️ **打包 Skia 时必须排除 macOS 的 AppleDouble 文件**（`._*`）。否则 `file(GLOB lib/*.a)`
> 会把 `._libskia.a` 当成静态库，Linux 上直接 `ld.lld: unknown directive`。
> `scripts/package-skia-bundles.sh` 已处理（`COPYFILE_DISABLE=1 --no-xattrs --exclude '._*'`
> 并在打包后校验）；**旧的 Release 资产如果是在修复前上传的，需要重新上传**。

构建状态（2026-12-14，`skia-libs-v1` 资产）：Android / iOS / H5 三个 job 全部 success；
鸿蒙 job 需 self-hosted runner，默认跳过。要拿到对外分发的安装包，看 Releases 页面
（由 `release` job 自动发布），而不是只盯 Actions 的 Artifacts。

### 侧载说明

- **Android**：APK 用 CI 的 debug keystore 签名，可直接 `adb install` 或侧载。
- **iOS**：IPA 是**未签名**的；用 AltStore / Sideloadly 等工具以你的 Apple ID 重签后安装
  （免费账号 7 天有效期）。若需要固定证书签名，可在 workflow 里用 secrets 注入证书/描述文件后自行 `codesign`。
- **鸿蒙**：HAP 必须用与 bundle name/设备匹配的 profile 签名才能安装。`ohos` job 支持以下 secrets：
  `OHOS_P12_BASE64`、`OHOS_CERT_BASE64`、`OHOS_PROFILE_BASE64`、`OHOS_STORE_PASSWORD`、
  `OHOS_KEY_PASSWORD`、`OHOS_KEY_ALIAS`（默认 `debugKey`）；不配置则只产出 unsigned HAP。
  self-hosted runner 需安装 DevEco Studio 并登录，`ohpm`/`hvigorw` 可用；在仓库 Variables 里设置
  `OHOS_RUNNER=true` 才会调度该 job。

## 安全

- 仓库**不提交**任何签名证书、密钥、密码、描述文件或 `DEVELOPMENT_TEAM`；`.gitignore` 与
  `secret-scan.yml` 会拦截常见泄漏。
- iOS 团队、鸿蒙签名均在本地 Xcode / DevEco 或 CI Secrets 中配置。
- **历史提醒**：旧仓库 `Edwin-wen/Canvamobile` 的历史里曾包含鸿蒙签名配置（证书路径 + 加密后的
  store/key 密码）、个人设备标识和作者邮箱。当前仓库已用 `git filter-repo` 清理历史并迁移到
  `Edwin-wen/Canvasmobile`；旧仓库 `Edwin-wen/Canvamobile` 已删除（2026-12-14 检查 404），
但**旧签名材料仍必须轮换**（可能已被缓存/fork）。详见
  [docs/SECURITY.md](docs/SECURITY.md)。
- 本地扫描：

  ```bash
  ./scripts/scan-secrets.sh          # 工作区
  ./scripts/scan-secrets.sh history  # git 历史（gitleaks）
  ```

## 文档

- [3D 画布与轨道相机方案](docs/plan/3D画布与轨道相机方案.md)（协议、投影、手势、验证）
- [CanvasGLView 实现与验证](docs/CanvasGLView-实现与验证.md)（五端接入、踩坑、真机数据）
- [手势接入与相机变换方案（2D）](docs/plan/手势接入与相机变换方案.md)
- [安全说明](docs/SECURITY.md)

## License

[MIT](LICENSE)
