package components

import com.edwin.glfwmobile.canvas.CanvasCamera
import com.edwin.glfwmobile.canvas.OrbitCamera
import com.edwin.glfwmobile.canvas.PrimitiveKind
import com.edwin.glfwmobile.canvas.WebSceneOp
import com.edwin.glfwmobile.canvas.build3DPrimitives
import com.edwin.glfwmobile.canvas.has3D
import com.edwin.glfwmobile.canvas.parseWebScene
import com.edwin.glfwmobile.canvas.parseWebColor
import com.edwin.glfwmobile.canvas.toCssRgba
import com.tencent.kuikly.core.render.web.export.IKuiklyRenderViewExport
import com.tencent.kuikly.core.render.web.ktx.Frame
import com.tencent.kuikly.core.render.web.ktx.KRCssConst
import com.tencent.kuikly.core.render.web.ktx.KuiklyRenderCallback
import com.tencent.kuikly.core.render.web.runtime.miniapp.MiniGlobal
import com.tencent.kuikly.core.render.web.utils.Log
import dom.MiniCanvasGLViewElement
import org.w3c.dom.Element

/**
 * 小程序 CanvasGLView：复用运行时内置的 `canvas` 模板（`type="2d"`）。
 *
 * 绘制输入已统一为 scene ops（与原生 canvasCore / H5 CanvasKit 同一份 JSON），
 * 这里用 Canvas2D 作为播放器：小程序无 C++ 运行时，CanvasKit(WASM) 在包体与
 * WXWebAssembly 兼容性上风险较高，先用 Canvas2D 覆盖当前 op 集合。
 *
 * 节点异步渲染，首次查询可能为空，沿用有界重试 + 纯色兜底。
 */
class CanvasGLView : IKuiklyRenderViewExport {

    private val canvasElement = MiniCanvasGLViewElement()

    private var ctx: dynamic = null
    private var canvasNode: dynamic = null
    private var clearColor: String = DEFAULT_CLEAR_COLOR
    private var ops: List<WebSceneOp> = emptyList()
    private var readyCallback: KuiklyRenderCallback? = null
    private var readyNotified = false
    private var fallbackToSolidColor = false
    private var retryCount = 0
    private var canvasWidth = 0
    private var canvasHeight = 0
    private var pixelRatio = 0.0

    /** 2D 相机 + 手势（含惯性、双击复位），与原生 canvas_core / H5 同一套算法 */
    private val camera = CanvasCamera()

    /** 3D 轨道相机：scene 含 cube / axes 时接管触摸（路由与 canvas_core 一致） */
    private val orbitCamera = OrbitCamera()
    private var sceneHas3D = false
    private var canvasLeft = 0.0
    private var canvasTop = 0.0
    private var animating = false
    private var lastFrameMs = 0.0

    override val ele: Element
        get() = canvasElement.unsafeCast<Element>()

    init {
        // Canvas2D 播放器：显式声明 2d 类型，模板会透传到 <canvas type="{{i.p2}}">
        canvasElement.canvasType = MiniCanvasGLViewElement.TYPE_2D
        applyScene(clearScene(clearColor))
        // 小程序 canvas 模板已绑定 bindtouchstart/move/end，运行时会把 mp event 派发到元素监听器
        canvasElement.addEventListener("touchstart", { event ->
            handleTouch(event, CanvasCamera.PHASE_BEGIN)
        })
        canvasElement.addEventListener("touchmove", { event ->
            handleTouch(event, CanvasCamera.PHASE_MOVE)
        })
        canvasElement.addEventListener("touchend", { event ->
            handleTouch(event, CanvasCamera.PHASE_END)
        })
        canvasElement.addEventListener("touchcancel", { event ->
            handleTouch(event, CanvasCamera.PHASE_CANCEL)
        })
    }

    override fun setProp(propKey: String, propValue: Any): Boolean {
        return when (propKey) {
            CLEAR_COLOR -> {
                clearColor = propValue.unsafeCast<String>()
                if (parseWebColor(clearColor) != null) {
                    applyScene(clearScene(clearColor))
                }
                true
            }

            SCENE -> {
                applyScene(propValue.unsafeCast<String>())
                true
            }

            BACKEND -> {
                val backend = propValue.unsafeCast<String>()
                if (backend == "gpu") {
                    // 小程序当前只有 Canvas2D 播放器：GPU（Skia/WebGL）需 CanvasKit + WXWebAssembly，暂不支持
                    Log.warn(TAG, "gpu backend is not available on miniApp, keep Canvas2D")
                }
                true
            }

            ON_READY -> {
                readyCallback = propValue.unsafeCast<KuiklyRenderCallback>()
                if (readyNotified) {
                    notifyReady()
                }
                true
            }

            KRCssConst.FRAME -> {
                val frame = propValue.unsafeCast<Frame>()
                canvasElement.setFrame(frame)
                canvasWidth = frame.width.toInt().coerceAtLeast(1)
                canvasHeight = frame.height.toInt().coerceAtLeast(1)
                refreshCanvasRect()
                render()
                onFrameChange(frame)
                true
            }

            else -> super.setProp(propKey, propValue)
        }
    }

    override fun resetProp(propKey: String): Boolean {
        return when (propKey) {
            CLEAR_COLOR, SCENE -> {
                clearColor = DEFAULT_CLEAR_COLOR
                applyScene(clearScene(clearColor))
                true
            }

            else -> super.resetProp(propKey)
        }
    }

    // ---------------- 内部实现 ----------------

    private fun applyScene(sceneJson: String) {
        val parsed = parseWebScene(sceneJson)
        if (parsed == null) {
            Log.warn(TAG, "invalid scene, keep current frame")
            return
        }
        ops = parsed
        sceneHas3D = parsed.has3D()
        render()
    }

    private fun render() {
        if (fallbackToSolidColor) {
            applyFallbackColor()
            return
        }
        if (ops.isEmpty() || canvasWidth <= 0 || canvasHeight <= 0) {
            return
        }
        if (ctx == null) {
            obtainContextAndRender()
            return
        }
        draw()
    }

    /** 小程序节点异步渲染，首次查询可能拿不到，用有界重试 */
    private fun obtainContextAndRender() {
        canvasElement.queryCanvasNode { node ->
            if (ctx != null) {
                return@queryCanvasNode
            }
            if (node == null) {
                if (retryCount < MAX_QUERY_RETRY) {
                    retryCount++
                    MiniGlobal.setTimeout({ obtainContextAndRender() }, RETRY_DELAY_MILLIS)
                } else {
                    Log.warn(TAG, "canvas node not found after retry, fallback to solid color")
                    applyFallbackColor()
                }
                return@queryCanvasNode
            }
            val context = node.getContext("2d")
            if (context == null) {
                Log.warn(TAG, "Canvas2D is unavailable, fallback to solid background")
                applyFallbackColor()
                return@queryCanvasNode
            }
            canvasNode = node
            ctx = context
            applyCanvasSize(node)
            refreshCanvasRect()
            draw()
        }
    }

    private fun applyCanvasSize(node: dynamic) {
        val ratio = dpr()
        node.width = (canvasWidth * ratio).toInt().coerceAtLeast(1)
        node.height = (canvasHeight * ratio).toInt().coerceAtLeast(1)
    }

    private fun draw() {
        val context = ctx ?: return
        val ratio = dpr()
        context.setTransform(ratio, 0.0, 0.0, ratio, 0.0, 0.0)
        context.clearRect(0.0, 0.0, canvasWidth.toDouble(), canvasHeight.toDouble())

        for (op in ops) {
            when (op) {
                // clear 与原生 SkCanvas::clear 一致：忽略相机矩阵，始终铺满整屏
                is WebSceneOp.Clear -> {
                    context.fillStyle = op.color.toCssRgba()
                    context.fillRect(0.0, 0.0, canvasWidth.toDouble(), canvasHeight.toDouble())
                }

                else -> {
                    // 相机变换与原生 painter 对齐：translate 后再 scale（逻辑像素）
                    context.save()
                    context.translate(camera.offsetX.toDouble(), camera.offsetY.toDouble())
                    context.scale(camera.scale.toDouble(), camera.scale.toDouble())
                    when (op) {
                        is WebSceneOp.Rect -> {
                            context.fillStyle = op.color.toCssRgba()
                            context.fillRect(op.x, op.y, op.w, op.h)
                        }

                        is WebSceneOp.Line -> {
                            context.strokeStyle = op.color.toCssRgba()
                            context.lineWidth = op.width
                            context.lineCap = "round"
                            context.beginPath()
                            context.moveTo(op.x1, op.y1)
                            context.lineTo(op.x2, op.y2)
                            context.stroke()
                        }

                        // clear 走外层分支；3D 图元在 2D 通道之后按物理像素绘制
                        is WebSceneOp.Clear -> Unit
                        is WebSceneOp.Cube, is WebSceneOp.Axes -> Unit
                    }
                    context.restore()
                }
            }
        }
        draw3D(context, ratio)
        notifyReady()
    }

    /**
     * 3D 图元：由 [build3DPrimitives] 投影到物理像素后逐个绘制。
     * 与原生 `painter.cpp` 的 Paint3D / H5 CanvasKit 的 draw3D 顺序一致。
     */
    private fun draw3D(context: dynamic, ratio: Double) {
        if (!sceneHas3D) {
            return
        }
        val primitives = build3DPrimitives(
            ops, orbitCamera,
            (canvasWidth * ratio).toFloat(), (canvasHeight * ratio).toFloat(), ratio.toFloat()
        )
        if (primitives.isEmpty()) {
            return
        }
        // 3D 图元已是物理像素坐标，这里撤掉 draw() 开头设置的 dpr 变换
        context.save()
        context.setTransform(1.0, 0.0, 0.0, 1.0, 0.0, 0.0)
        for (item in primitives) {
            if (item.kind == PrimitiveKind.Quad) {
                context.beginPath()
                context.moveTo(item.points[0].x, item.points[0].y)
                for (index in 1 until item.points.size) {
                    context.lineTo(item.points[index].x, item.points[index].y)
                }
                context.closePath()
                context.fillStyle = item.fill.toCssRgba()
                context.fill()
                if (item.strokeWidth > 0f) {
                    context.strokeStyle = item.stroke.toCssRgba()
                    context.lineWidth = item.strokeWidth
                    context.lineJoin = "round"
                    context.stroke()
                }
            } else {
                context.strokeStyle = item.stroke.toCssRgba()
                context.lineWidth = item.width
                context.lineCap = "butt"
                context.beginPath()
                context.moveTo(item.points[0].x, item.points[0].y)
                context.lineTo(item.points[1].x, item.points[1].y)
                context.stroke()
            }
        }
        context.restore()
    }

    // ---------------- 手势 / 惯性 ----------------

    private fun handleTouch(event: dynamic, phase: Int) {
        val list = readTouches(event)
        val count = (list.length as Number).toInt()
        val ids = IntArray(count)
        val xs = FloatArray(count)
        val ys = FloatArray(count)
        for (i in 0 until count) {
            val touch = list[i]
            ids[i] = (touch.id as Number).toInt()
            xs[i] = (touch.x as Number).toFloat() - canvasLeft.toFloat()
            ys[i] = (touch.y as Number).toFloat() - canvasTop.toFloat()
        }
        if (sceneHas3D) {
            orbitCamera.onTouch(phase, nowMs(), ids, xs, ys)
            draw()
            if (orbitCamera.isAnimating) {
                startAnimation()
            } else if (phase == OrbitCamera.PHASE_END && count == 0) {
                logCamera3D()
            }
            return
        }
        camera.onTouch(phase, nowMs(), ids, xs, ys)
        draw()
        if (camera.isAnimating) {
            startAnimation()
        } else if (phase == CanvasCamera.PHASE_END && count == 0) {
            logCamera()
        }
    }

    private fun startAnimation() {
        if (animating) {
            return
        }
        animating = true
        lastFrameMs = 0.0
        MiniGlobal.setTimeout({ tick() }, FRAME_INTERVAL_MS)
    }

    /** 惯性滑动：小程序没有稳定 rAF，用 16ms 定时器逐帧推进 */
    private fun tick() {
        if (!animating) {
            return
        }
        val now = nowMs()
        val dt = if (lastFrameMs == 0.0) {
            1.0 / 60.0
        } else {
            ((now - lastFrameMs) / 1000.0).coerceIn(0.0, 0.05)
        }
        lastFrameMs = now
        if (sceneHas3D) {
            val more3D = orbitCamera.advance(dt.toFloat())
            draw()
            if (more3D) {
                MiniGlobal.setTimeout({ tick() }, FRAME_INTERVAL_MS)
            } else {
                animating = false
                logCamera3D()
            }
            return
        }
        val more = camera.advance(dt.toFloat())
        draw()
        if (more) {
            MiniGlobal.setTimeout({ tick() }, FRAME_INTERVAL_MS)
        } else {
            animating = false
            logCamera()
        }
    }

    private fun refreshCanvasRect() {
        canvasElement.queryCanvasRect { left, top ->
            canvasLeft = left
            canvasTop = top
        }
    }

    private fun logCamera() {
        logCameraJs(camera.scale, camera.offsetX, camera.offsetY)
    }

    private fun logCamera3D() {
        logCamera3DJs(
            orbitCamera.yawDeg, orbitCamera.pitchDeg, orbitCamera.zoom,
            orbitCamera.panX, orbitCamera.panY
        )
    }

    private fun nowMs(): Double = js("Date.now()") as Double

    /**
     * 把 mp touch 事件归一成 [{id, x, y}]：
     * 个别基础库缺 clientX/clientY 时回落 pageX/pageY。
     */
    private val readTouches: dynamic = js(
        "function (event) { var out = []; var ts = (event && event.touches) || [];" +
            " for (var i = 0; i < ts.length; i++) { var t = ts[i];" +
            " out.push({ id: t.identifier, x: (t.clientX != null ? t.clientX : t.pageX)," +
            " y: (t.clientY != null ? t.clientY : t.pageY) }); } return out; }"
    )

    private val logCameraJs: dynamic =
        js("function (s, x, y) { console.log('[CanvasGLView] camera scale=' + s.toFixed(3) + ' x=' + x.toFixed(2) + ' y=' + y.toFixed(2)); }")

    private val logCamera3DJs: dynamic =
        js("function (yaw, pitch, zoom, px, py) { console.log('[CanvasGLView] camera3d yaw=' + yaw.toFixed(2) + ' pitch=' + pitch.toFixed(2) + ' zoom=' + zoom.toFixed(3) + ' panX=' + px.toFixed(2) + ' panY=' + py.toFixed(2)); }")

    private fun applyFallbackColor() {
        fallbackToSolidColor = true
        val argb = parseWebColor(clearColor) ?: DEFAULT_CLEAR_COLOR_VALUE
        canvasElement.style.backgroundColor = argb.toCssRgba()
        notifyReady()
    }

    private fun notifyReady() {
        if (readyNotified) {
            return
        }
        readyNotified = true
        readyCallback?.invoke(mapOf("viewName" to VIEW_NAME))
    }

    private fun dpr(): Double {
        if (pixelRatio <= 0.0) {
            pixelRatio = try {
                val info: dynamic = js("wx.getWindowInfo ? wx.getWindowInfo() : wx.getSystemInfoSync()")
                (info.pixelRatio as Number).toDouble()
            } catch (e: dynamic) {
                DEFAULT_PIXEL_RATIO
            }
        }
        return pixelRatio
    }

    private fun clearScene(color: String): String =
        """{"ops":[{"op":"clear","color":"$color"}]}"""

    companion object {
        const val VIEW_NAME = "CanvasGLView"
        private const val TAG = "CanvasGLView"
        private const val CLEAR_COLOR = "clearColor"
        private const val SCENE = "scene"
        private const val BACKEND = "backend"
        private const val ON_READY = "onReady"
        private const val DEFAULT_CLEAR_COLOR = "#FFFF0000"
        private const val DEFAULT_CLEAR_COLOR_VALUE = 0xFFFF0000L
        private const val DEFAULT_PIXEL_RATIO = 2.0
        private const val MAX_QUERY_RETRY = 20
        private const val RETRY_DELAY_MILLIS = 50
        private const val FRAME_INTERVAL_MS = 16
    }
}