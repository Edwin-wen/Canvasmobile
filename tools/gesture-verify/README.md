# 画布手势验证脚本

对应方案：[docs/plan/手势接入与相机变换方案.md](../../docs/plan/手势接入与相机变换方案.md) 第 8 节。

## 目录

| 文件 | 作用 |
| --- | --- |
| `capture_h5.cjs` | 用 puppeteer-core + CDP 注入单指/双指触摸，截图并收集相机日志 |
| `verify.py` | 从截图测正方形 bbox、从相机日志断言平移/缩放/双击复位/惯性 |
| `run_h5.sh` | 起本地静态服务 → 抓 H5 证据 → 断言（H5 全自动） |
| `run_android.sh` | 装包启动 → adb 单指/双击 + sendevent 多指 → 截图 + logcat 断言 |
| `out/` | 运行产物（截图 / 日志），不入库 |

## H5（全自动）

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
./run_android.sh            # 产物在 out/android
```

判定内容与 H5 相同（dp 换算 dpr = density/160），多指用 `sendevent` 的 MT-B 协议注入：

```
ABS_MT_SLOT(47) / ABS_MT_TRACKING_ID(57) / ABS_MT_POSITION_X(53) / ABS_MT_POSITION_Y(54) + SYN_REPORT
```

> 真机没有 root 时无法 `sendevent`，可只跑单指/双击（`adb shell input swipe/tap`），
> 多指用手动捏合验证。

## 鸿蒙（单指/双击/惯性自动，多指手动）

前置：DevEco 构建并安装 HAP、`hdc` 可用。

```bash
HDC=/Applications/DevEco-Studio.app/Contents/sdk/default/openharmony/toolchains/hdc
OUT=out/ohos && mkdir -p $OUT

# 1) 启动并进入画布页（"进入画布"按钮坐标按设备分辨率换算）
$HDC shell aa start -a EntryAbility -b com.edwin.glfwmobile
sleep 2
$HDC shell uitest uiInput click 605 1398     # 1260x2720 设备上的按钮位置
sleep 2

# 2) 基线截图
$HDC shell "snapshot_display -f /data/local/tmp/base.jpeg"
$HDC file recv /data/local/tmp/base.jpeg $OUT/base.jpeg

# 3) 单指滑动 + 惯性（松手后 hilog 会打印 release / fling-end）
$HDC shell hilog -r
$HDC shell uitest uiInput swipe 500 1200 700 1450 500
$HDC shell hilog -x | grep -E "CanvasGLView: camera"

# 4) 双击复位（连续两次 click，间隔要小于 350ms）
$HDC shell "uitest uiInput click 630 1500; uitest uiInput click 630 1500"

# 5) 截图对比
$HDC shell "snapshot_display -f /data/local/tmp/pan.jpeg"
$HDC file recv /data/local/tmp/pan.jpeg $OUT/pan.jpeg
python3 -c "import sys; sys.path.insert(0,'.'); from verify import bbox; print(bbox('$OUT/base.jpeg'), bbox('$OUT/pan.jpeg'))"
```

# 6) 惯性中间帧：设备端连续截图（比 hdc 往返快），看 bbox 是否逐步移动
$HDC shell "sh -c 'for i in 1 2 3 4 5 6; do snapshot_display -f /data/local/tmp/z\$i.jpeg; done' & \
  sleep 0.25; uitest uiInput swipe 350 1000 600 1300 150; wait"
for i in 1 2 3 4 5 6; do $HDC file recv /data/local/tmp/z$i.jpeg $OUT/fling_$i.jpeg; done
```

> 多指：鸿蒙没有可用的多指注入工具（`uitest uiInput` 不支持 pinch，`uinput -P` 的 touchpad
> 手势到不了应用），捏合需手动双指验证；日志同样是 `CanvasGLView: camera(release)`。
>
> 惯性排查要点：`OH_NativeVSync` 回调在独立线程，若日志出现
> `DrawFrame makeCurrent failed eglError=12290`（EGL_BAD_ACCESS），说明 EGLContext 还被别的线程持有，
> 中间帧会被丢弃（现象为只有首尾帧）。

## 其他端

- iOS 模拟器：鼠标拖拽 = 单指；`Option + 拖拽` = 双指捏合；日志过滤 `[CanvasGLView] camera`；
  模拟器当前被 Skia 只有 device slice 的既有问题阻塞，可用 `xcodebuild -sdk iphoneos` 验证构建；
- 小程序：微信开发者工具 canvas 区域拖拽 / 模拟器多指；Console 过滤 `[CanvasGLView] camera`。
