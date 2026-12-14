# 画布手势验证脚本（3D）

对应方案：[docs/plan/3D画布与轨道相机方案.md](../../docs/plan/3D画布与轨道相机方案.md) 第 7 节。
当前画布页是 **3D 立方体 + 世界坐标轴**；2D 正方形验证脚本（`capture_h5.cjs` / `verify.py` /
`run_android.sh`）保留作历史参考，页面内容已不再是 2D。

## 目录

| 文件 | 作用 |
| --- | --- |
| `capture_h5_3d.cjs` | H5：CDP 注入单指/双指触摸，按「截图 → 当时 camera3d」配对写入 `scenarios.json` |
| `verify3d.py` | **独立复算**第 3 节投影，把每张截图的可见面质心、可见/剔除状态、相机数值逐项断言 |
| `run_h5.sh` | H5 全自动：静态服务 → 抓证据 → 断言 |
| `capture_h5_mouse.cjs` / `verify_h5_mouse.py` / `run_h5_mouse.sh` | H5 **桌面鼠标**：CDP 注入真实鼠标事件（`hasTouch=false`），断言拖动旋转 / 滚轮缩放 / 缩放夹紧 |
| `run_android_3d.sh` | Android：sendevent 注入 MT-B（需 adb root）→ 截图 + logcat 断言 |
| `run_ohos_3d.sh` | 鸿蒙真机：`uitest uiInput` 单指旋转 / 双击复位 / 俯仰 → 截图 + hilog 断言 |
| `run_ios_3d.sh` | iOS 真机：XCUITest 注入真实触摸 → XCTAttachment 截图 + App 内相机日志 → 投影断言 |
| `make_ios_scenarios.py` | 把 iOS 的截图 + 相机日志整理成 `scenarios.json`，并校验手势序列完整 |
| `capture_h5.cjs` / `verify.py` / `run_android.sh` | **历史** 2D 正方形验证（当前页面已改为 3D，跑不通属预期） |
| `out/` | 运行产物（截图 / 日志），不入库 |

## H5（全自动，3D）

判定内容（`verify3d.py h5`）：

- `verify3d.py` 用 Python 独立实现一遍投影（yaw/pitch/zoom/pan → 透视投影 → 面质心），
  与截图里 6 个面颜色的实际质心比较（容差 10px）；
- 背面剔除：当前视角不可见的颜色不应出现大面积像素；
- 相机数值：单指 `+150px → yaw -60°`、俯仰 `+120px → +48°`、夹紧 `±89°`、
  双指 `100→200 → zoom=2`、双指平移 `(+80,+60)`、双击复位、惯性继续旋转；
- 6 张旋转 + 俯仰截图里出现过全部 6 个面；三根坐标轴颜色可见。

```bash
cd tools/gesture-verify
npm install                 # 只装 puppeteer-core，不下载 Chrome
./run_h5.sh                 # 触屏：默认端口 8124，产物在 out/h5-3d
./run_h5_mouse.sh           # 桌面鼠标：默认端口 8125，产物在 out/h5-mouse
```

鼠标路径与触摸路径的差别只在事件源：`capture_h5_mouse.cjs` 用 `hasTouch: false` 的桌面视口，
通过 CDP 注入 `mousePressed/mouseMoved/wheel`，断言：

- 左键水平拖 150px → yaw −60°，pitch/zoom 不变；
- 左键竖直拖 120px → pitch +48°；
- 滚轮上滚（`deltaY<0`）放大、下滚缩小，连续滚动被夹紧在 `[0.5, 4]`。

## H5（历史 2D 脚本）

前置：

- Node.js 18+；
- 本机 Google Chrome（默认 `/Applications/Google Chrome.app/...`，可用 `CHROME_PATH` 覆盖）；
- 已构建 H5 产物：`./gradlew :shared:packLocalJSBundleRelease :h5App:publishLocalJSBundle`；
- python3 + Pillow + numpy（`pip3 install pillow numpy`）。

```bash
cd tools/gesture-verify
npm install                 # 只装 puppeteer-core，不下载 Chrome
./run_h5.sh                 # 默认端口 8124，产物在 out/h5
```

判定内容（`verify.py h5`）：

- 初始正方形 300×300 逻辑像素、居中；
- 单指拖 `(+120, +180)`：左上角位移 = 手势位移 × dpr（1:1 跟手），尺寸不变；
- 双指间距 200→400：边长 ×2、中心不动；
- 双击复位：画面回到初始帧；
- 相机日志：`release` 出现 `(120,180)`、`scale=2`、`(1,0,0)`；`fling-end` 比 `release` 更远（惯性）。

## Android（自动，模拟器）

前置：

- `adb` 可用，模拟器在线，`adb root` 可执行（`sendevent` 需要写 `/dev/input/event*`）；
- 已构建并安装：`./gradlew :androidApp:installDebug`；
- python3 + Pillow + numpy。

```bash
cd tools/gesture-verify
./run_android_3d.sh         # 产物在 out/android-3d
```

判定内容（`verify3d.py android`）：

- 截图里立方体 6 个面的可见状态与质心，与 `camera3d` 日志复算的投影一致；
- 单指 `150dp → yaw -60°`、连续 4 次累计 `-240°`；竖直 `120dp → pitch +48°`，夹紧 `±89°`；
- 双指 `100dp→200dp → zoom=2`；双指同向拖 `(+80dp,+60dp)`；双击复位；惯性继续旋转；
- 6 面并集、三根坐标轴颜色。

多指用 `sendevent` 的 MT-B 协议注入。**本机 Android 16 模拟器要求额外带
`ABS_MT_TOUCH_MAJOR(48)=20` 与 `ABS_MT_PRESSURE(58)=512`**，否则 InputDispatcher 不认这次按下
（表现为手势完全没反应、日志里没有 `camera3d`）：

```
ABS_MT_SLOT(47) / ABS_MT_TRACKING_ID(57) / ABS_MT_TOUCH_MAJOR(48) / ABS_MT_PRESSURE(58)
/ ABS_MT_POSITION_X(53) / ABS_MT_POSITION_Y(54) + SYN_REPORT
```

> 真机没有 root 时无法 `sendevent`，可只跑单指/双击（`adb shell input swipe/tap`），
> 多指用手动捏合验证。

## 鸿蒙（单指/双击/俯仰自动，多指手动）

前置：DevEco 构建并安装 HAP、`hdc` 可用。

```bash
cd tools/gesture-verify
./run_ohos_3d.sh            # 产物在 out/ohos-3d
```

脚本会自动从 main 页截图里找青色「进入画布」按钮并点击，然后：

- 单指横扫 4 次（`uitest uiInput swipe`，抬手带速度 → 惯性）：断言 yaw 变小、pitch 不变；
- `uitest uiInput doubleClick` 复位（**注意：`click` 两次间隔会超过 350ms 双击窗口，必须用 `doubleClick`**）；
- 大幅上下滑到 `pitch=±89°`，覆盖 `+Y/-Y` 两个面；
- 用 `hilog -x | grep "CanvasGLView: camera3d"` 取相机状态，`verify3d.py ohos` 断言截图投影一致、
  6 面并集、双击复位、俯仰夹紧。

> 多指：鸿蒙没有可用的多指注入工具（`uitest uiInput` 不支持 pinch，`uinput -P` 的 touchpad
> 手势到不了应用），捏合需手动双指验证（算法与 Android/H5 同一份，H5/Android 已自动验证）。
>
> 惯性排查要点：`OH_NativeVSync` 回调在独立线程，若日志出现
> `DrawFrame makeCurrent failed eglError=12290`（EGL_BAD_ACCESS），说明 EGLContext 还被别的线程持有，
> 中间帧会被丢弃（现象为只有首尾帧）。

## iOS（真机，XCUITest 自动）

前置：

- iPhone 已连接并**解锁亮屏**、开发者模式开启、Xcode 自动签名可用（team 在 Xcode 里本地选择，不要提交到仓库）；
- 工程内含 UI 测试 target `iosAppUITests` 与 scheme `Canvas3DUITests`；
- python3 + Pillow + numpy。

```bash
cd tools/gesture-verify
# 仓库不提交 DEVELOPMENT_TEAM；真机测试时通过环境变量传入
IOS_DEVELOPMENT_TEAM=<your-team-id> ./run_ios_3d.sh
# 产物在 out/ios-3d
```

流程与判定：

1. `xcodebuild test` 跑 `Canvas3DUITests/testOrbitCube`：
   点「进入画布」→ 单指 150pt ×4 → 双击复位 → 竖直 120pt → 大幅上下拖到 ±89° → 双击复位 → 双指捏合；
2. App 在 `CANVAS_CAMERA_LOG=1` 时把每次相机快照写到 `Documents/canvas_camera3d.log`，
   测试结束用 `devicectl device copy` 从 App 容器拉取；
3. `xcresulttool export attachments` 导出截图，`make_ios_scenarios.py` 按相机日志生成 `scenarios.json`；
4. `verify3d.py ios` 断言 yaw -25/-85/-145/-205、pitch 73/±89、双击复位、zoom>1.5、
   6 面并集，以及截图面质心与规范投影一致。

> 真机 XCUITest 注意：
> - 连续合成手势之间要留间隔（每次截图后 `wait(1~1.5s)`），否则下一次拖动可能只送达 DOWN；
> - 偶发仍会丢手势 → 脚本校验相机日志序列，不完整自动重跑（最多 5 次）；
> - `pinch(withScale:2)` 实际合成倍率约 3.7x，iOS 只断言「放大且 ≤ 4x」；
> - 模拟器仍被 Skia 只有 device slice 的既有问题阻塞，本脚本面向真机。

## 其他端

- iOS 构建：`xcodebuild -workspace iosApp.xcworkspace -scheme iosApp -sdk iphoneos build` 通过；
- 小程序：微信开发者工具 canvas 区域拖拽 / 模拟器多指；Console 过滤 `[CanvasGLView] camera3d`。

## 历史 2D 验证

`capture_h5.cjs` / `verify.py` / `run_android.sh` 针对「白底 + 300×300 红色正方形」，
当前画布页已改为 3D 立方体，这些脚本仅作历史参考（页面内容变更后不再适用）。
C++ 侧的 2D 相机算法仍由 `cppCore/canvasCore/tests/camera_test.cpp` 覆盖。
