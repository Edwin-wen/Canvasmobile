package components

import com.edwin.glfwmobile.canvas.CanvasCamera
import com.edwin.glfwmobile.canvas.CanvasKitRenderer
import com.edwin.glfwmobile.canvas.OrbitCamera
import com.edwin.glfwmobile.canvas.has3D
import kotlin.math.pow
import com.edwin.glfwmobile.canvas.parseWebColor
import com.edwin.glfwmobile.canvas.parseWebScene
import com.tencent.kuikly.core.render.web.export.IKuiklyRenderViewExport
import com.tencent.kuikly.core.render.web.ktx.Frame
import com.tencent.kuikly.core.render.web.ktx.KRCssConst
import com.tencent.kuikly.core.render.web.ktx.KuiklyRenderCallback
import com.tencent.kuikly.core.render.web.ktx.setFrame
import kotlinx.browser.document
import org.w3c.dom.HTMLCanvasElement

/**
 * H5 端 CanvasGLView：`<canvas>` + CanvasKit（Skia 的 WASM 构建）。
 *
 * 与 Kuikly 侧 `com.edwin.glfwmobile.canvas.CanvasGLView` 通过 viewName 关联，
 * 组件名必须保持完全一致。绘制逻辑已统一到 scene ops，本类只做属性转发、尺寸同步，
 * 以及把 DOM 触摸事件归一成触点列表喂给相机（与原生 canvas_core 同一套算法）。
 *
 * 相机按场景内容路由：含 cube / axes 的 3D 场景用 [OrbitCamera]（轨道旋转 + 捏合 + 平移），
 * 其余场景保持原来的 2D [CanvasCamera]，与 `skc_touch` 在 canvas_core 内的路由一致。
 */
class CanvasGLView : IKuiklyRenderViewExport {

    private val canvas = document.createElement("canvas").unsafeCast<HTMLCanvasElement>()

    private var clearColor: String = DEFAULT_CLEAR_COLOR
    private var readyCallback: KuiklyRenderCallback? = null
    private var firstFrameDrawn = false
    private var readyNotified = false

    /** 2D 相机 + 手势（含惯性、双击复位），与原生端 C++ 实现逐行对齐 */
    private val camera = CanvasCamera()

    /** 3D 轨道相机；仅当 scene 含 3D 图元时接管触摸 */
    private val orbitCamera = OrbitCamera()
    private var sceneHas3D = false
    private var animating = false
    private var lastFrameMs = 0.0

    /** 鼠标左键按下中 */
    private var mousePressed = false

    /** 右键/中键拖动：解释为平移而非旋转 */
    private var mousePanMode = false

    private val renderer = CanvasKitRenderer(
        canvas = canvas,
        onReady = {
            firstFrameDrawn = true
            notifyReady()
        },
        onUnavailable = { /* 降级细节已在 renderer 内打日志，页面仍为纯色 */ }
    )

    private val requestFrame: dynamic = js("function (fn) { window.requestAnimationFrame(fn); }")

    private val window: dynamic = js("window")

    private val EMPTY_IDS = IntArray(0)
    private val EMPTY_COORDS = FloatArray(0)

    private val disableBrowserGestures: dynamic = js("function (el) { el.style.touchAction = 'none'; }")

    private val logCameraJs: dynamic =
        js("function (label, s, x, y) { console.log('[CanvasGLView] camera(' + label + ') scale=' + s.toFixed(3) + ' x=' + x.toFixed(2) + ' y=' + y.toFixed(2)); }")

    private val logCamera3DJs: dynamic =
        js("function (label, yaw, pitch, zoom, px, py) { console.log('[CanvasGLView] camera3d(' + label + ') yaw=' + yaw.toFixed(2) + ' pitch=' + pitch.toFixed(2) + ' zoom=' + zoom.toFixed(3) + ' panX=' + px.toFixed(2) + ' panY=' + py.toFixed(2)); }")

    init {
        renderer.setScene(clearScene(clearColor))
        // 禁掉浏览器自身的滚动/缩放，触摸全部交给画布
        disableBrowserGestures(canvas)
        canvas.style.cursor = "grab"
        canvas.addEventListener("touchstart", { event ->
            handleTouch(event.unsafeCast<dynamic>(), CanvasCamera.PHASE_BEGIN)
        })
        canvas.addEventListener("touchmove", { event ->
            val raw = event.unsafeCast<dynamic>()
            raw.preventDefault()
            handleTouch(raw, CanvasCamera.PHASE_MOVE)
        })
        canvas.addEventListener("touchend", { event ->
            handleTouch(event.unsafeCast<dynamic>(), CanvasCamera.PHASE_END)
        })
        canvas.addEventListener("touchcancel", { event ->
            handleTouch(event.unsafeCast<dynamic>(), CanvasCamera.PHASE_CANCEL)
        })
        installMouseHandlers()
    }

    /**
     * 桌面浏览器的鼠标/滚轮支持。
     *
     * 触摸事件只由触屏产生，鼠标在浏览器里不会派发 touchstart；移动端浏览器也不会派发这些
     * 鼠标事件（除了点击的兼容事件），所以两套监听共存不会互相干扰。
     *
     * - 左键拖动 → 单指手势（3D 场景旋转 / 2D 场景平移）
     * - 滚轮 → 缩放，焦点为指针位置（等价双指捏合）
     * - Shift + 滚轮、或右键/中键拖动 → 平移（2D 场景下滚轮也走缩放，保持与原生一致）
     * - 双击 → 复位（由触摸层的双击判定复用，这里单独合成两次单点手势）
     */
    private fun installMouseHandlers() {
        canvas.addEventListener("mousedown", { event ->
            val raw = event.unsafeCast<dynamic>()
            val button = (raw.button as Number).toInt()
            if (button != 0 && button != 1 && button != 2) {
                return@addEventListener
            }
            raw.preventDefault()
            mousePressed = true
            mousePanMode = button != 0
            canvas.style.cursor = "grabbing"
            handleMouse(raw, CanvasCamera.PHASE_BEGIN)
        })
        // 监听窗口而不是画布：拖出画布后仍要收到 move/up，否则会卡住手势
        window.addEventListener("mousemove", { event ->
            if (!mousePressed || !canvas.isConnected) {
                mousePressed = false
                return@addEventListener
            }
            val raw = event.unsafeCast<dynamic>()
            raw.preventDefault()
            handleMouse(raw, CanvasCamera.PHASE_MOVE)
        })
        window.addEventListener("mouseup", { event ->
            if (!mousePressed) {
                return@addEventListener
            }
            mousePressed = false
            canvas.style.cursor = "grab"
            val raw = event.unsafeCast<dynamic>()
            handleMouse(raw, CanvasCamera.PHASE_END)
            mousePanMode = false
        })
        canvas.addEventListener("wheel", { event ->
            val raw = event.unsafeCast<dynamic>()
            // 阻止页面滚动，滚轮只用于缩放画布
            raw.preventDefault()
            handleWheel(raw)
        }, js("({ passive: false })"))
        // 拖动时不要选中页面文字/出现禁止光标
        canvas.addEventListener("dragstart", { event ->
            event.unsafeCast<dynamic>().preventDefault()
        })
        // 右键用于平移，屏蔽浏览器菜单
        canvas.addEventListener("contextmenu", { event ->
            event.unsafeCast<dynamic>().preventDefault()
        })
    }

    /** 鼠标事件 → 单触点（画布本地逻辑像素） */
    private fun handleMouse(event: dynamic, phase: Int) {
        val rect = canvas.getBoundingClientRect()
        if (phase == CanvasCamera.PHASE_END) {
            dispatchTouch(phase, EMPTY_IDS, EMPTY_COORDS, EMPTY_COORDS)
            return
        }
        val x = (event.clientX as Number).toFloat() - rect.left.toFloat()
        val y = (event.clientY as Number).toFloat() - rect.top.toFloat()
        // 右键/中键拖动：用两个对称虚拟触点把移动解释成平移（等价双指整体移动）
        if (mousePanMode) {
            val ids = intArrayOf(WHEEL_POINTER_A, WHEEL_POINTER_B)
            val xs = floatArrayOf(x - 1f, x + 1f)
            val ys = floatArrayOf(y, y)
            dispatchTouch(phase, ids, xs, ys)
            return
        }
        dispatchTouch(phase, intArrayOf(MOUSE_POINTER_ID), floatArrayOf(x), floatArrayOf(y))
    }

    /**
     * 滚轮 → 缩放；焦点为指针在画布内的位置（相对画布中心的逻辑像素，
     * 与 project3D 里 `viewport/2 + pan` 的口径一致）。
     * Shift 按下时改为平移（横向滚轮常见于触控板）。
     */
    private fun handleWheel(event: dynamic) {
        val rect = canvas.getBoundingClientRect()
        val cx = (event.clientX as Number).toFloat() - rect.left.toFloat()
        val cy = (event.clientY as Number).toFloat() - rect.top.toFloat()
        val deltaY = (event.deltaY as? Number)?.toFloat() ?: 0f
        val deltaX = (event.deltaX as? Number)?.toFloat() ?: 0f
        if (deltaY == 0f && deltaX == 0f) {
            return
        }
        // 归一化：行滚动按 16px/档，像素滚动直接按像素
        val deltaMode = (event.deltaMode as? Number)?.toInt() ?: 0
        val step = when (deltaMode) {
            1 -> deltaY * 16f
            2 -> deltaY * 400f
            else -> deltaY
        }
        val exponent: Double = (-step / 100f).toDouble()
        if (sceneHas3D) {
            val factor = WHEEL_ZOOM_BASE.toDouble().pow(exponent).toFloat()
            val focusX = cx - (canvas.clientWidth.toFloat() / 2f)
            val focusY = cy - (canvas.clientHeight.toFloat() / 2f)
            if (orbitCamera.zoomBy(factor, focusX, focusY)) {
                renderer.setOrbitCamera(orbitCamera)
                if (orbitCamera.isAnimating) {
                    startAnimation()
                }
                logCamera3D("wheel")
            }
            return
        }
        val factor = WHEEL_ZOOM_BASE.toDouble().pow(exponent).toFloat()
        if (camera.scaleBy(factor, cx, cy)) {
            renderer.setCamera(camera.scale, camera.offsetX, camera.offsetY)
            logCamera("wheel")
        }
    }

    /**
     * 统一入口：把「本次事件后仍按下的触点」交给当前场景对应的相机。
     * 触摸与鼠标都走这里，保证两套输入的行为完全一致。
     */
    private fun dispatchTouch(phase: Int, ids: IntArray, xs: FloatArray, ys: FloatArray) {
        if (sceneHas3D) {
            orbitCamera.onTouch(phase, nowMs(), ids, xs, ys)
            renderer.setOrbitCamera(orbitCamera)
            if (phase != CanvasCamera.PHASE_CANCEL && ids.isEmpty()) {
                // 全部抬起：惯性开始前的相机快照
                logCamera3D("release")
            }
            if (orbitCamera.isAnimating) {
                startAnimation()
            }
            return
        }
        camera.onTouch(phase, nowMs(), ids, xs, ys)
        renderer.setCamera(camera.scale, camera.offsetX, camera.offsetY)
        if (phase != CanvasCamera.PHASE_CANCEL && ids.isEmpty()) {
            logCamera("release")
        }
        if (camera.isAnimating) {
            startAnimation()
        }
    }

    override val ele: HTMLCanvasElement
        get() = canvas

    override fun setProp(propKey: String, propValue: Any): Boolean {
        return when (propKey) {
            CLEAR_COLOR -> {
                clearColor = propValue.unsafeCast<String>()
                if (parseWebColor(clearColor) != null) {
                    renderer.setScene(clearScene(clearColor))
                    updateSceneRouting(clearScene(clearColor))
                }
                true
            }

            SCENE -> {
                val json = propValue.unsafeCast<String>()
                renderer.setScene(json)
                updateSceneRouting(json)
                true
            }

            BACKEND -> {
                renderer.setBackend(propValue.unsafeCast<String>())
                true
            }

            ON_READY -> {
                readyCallback = propValue.unsafeCast<KuiklyRenderCallback>()
                notifyReady()
                true
            }

            KRCssConst.FRAME -> {
                val frame = propValue.unsafeCast<Frame>()
                ele.setFrame(frame, ele.style)
                renderer.resize(frame.width.toInt(), frame.height.toInt())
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
                renderer.setScene(clearScene(clearColor))
                true
            }

            else -> super.resetProp(propKey)
        }
    }

    // ---------------- 手势 ----------------

    private fun handleTouch(event: dynamic, phase: Int) {
        val touches = event.touches
        val count = (touches.length as Number).toInt()
        val ids = IntArray(count)
        val xs = FloatArray(count)
        val ys = FloatArray(count)
        // 画布本地逻辑像素（CSS px）
        val rect = canvas.getBoundingClientRect()
        for (i in 0 until count) {
            val touch = touches[i]
            ids[i] = (touch.identifier as Number).toInt()
            xs[i] = (touch.clientX as Number).toFloat() - rect.left.toFloat()
            ys[i] = (touch.clientY as Number).toFloat() - rect.top.toFloat()
        }
        dispatchTouch(phase, ids, xs, ys)
    }

    /** 按 scene 内容切换手势路由（与 canvas_core 的 scene.has3D() 一致） */
    private fun updateSceneRouting(json: String) {
        val parsed = parseWebScene(json) ?: return
        val has3D = parsed.has3D()
        if (has3D != sceneHas3D) {
            // 2D / 3D 相机互不干扰：切换场景时把对方复位，避免沿用上一次的手势状态
            if (has3D) {
                camera.reset()
                renderer.setCamera(camera.scale, camera.offsetX, camera.offsetY)
                renderer.setOrbitCamera(orbitCamera)
            } else {
                orbitCamera.reset()
                renderer.setOrbitCamera(orbitCamera)
                renderer.setCamera(camera.scale, camera.offsetX, camera.offsetY)
            }
        }
        sceneHas3D = has3D
    }

    private fun startAnimation() {
        if (animating) {
            return
        }
        animating = true
        lastFrameMs = 0.0
        requestFrame({ tick() })
    }

    /** 惯性滑动：requestAnimationFrame 逐帧推进相机，直到核心说停 */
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
            val more = orbitCamera.advance(dt.toFloat())
            renderer.setOrbitCamera(orbitCamera)
            if (more) {
                requestFrame({ tick() })
            } else {
                animating = false
                logCamera3D("fling-end")
            }
            return
        }
        val more = camera.advance(dt.toFloat())
        renderer.setCamera(camera.scale, camera.offsetX, camera.offsetY)
        if (more) {
            requestFrame({ tick() })
        } else {
            animating = false
            logCamera("fling-end")
        }
    }

    private fun logCamera3D(label: String) {
        logCamera3DJs(
            label, orbitCamera.yawDeg, orbitCamera.pitchDeg, orbitCamera.zoom,
            orbitCamera.panX, orbitCamera.panY
        )
    }

    private fun logCamera(label: String) {
        logCameraJs(label, camera.scale, camera.offsetX, camera.offsetY)
    }

    private fun nowMs(): Double = js("performance.now()") as Double

    private fun notifyReady() {
        if (!firstFrameDrawn || readyNotified) {
            return
        }
        readyNotified = true
        readyCallback?.invoke(mapOf("viewName" to VIEW_NAME))
    }

    /** 兼容旧的 clearColor 属性：等价于只包含一个 clear op 的场景 */
    private fun clearScene(color: String): String =
        """{"ops":[{"op":"clear","color":"$color"}]}"""

    companion object {
        const val VIEW_NAME = "CanvasGLView"

        /** 鼠标滚轮每 100 的缩放系数（约 1.10/档，与捏合手感接近） */
        private const val WHEEL_ZOOM_BASE = 1.1

        /** 合成指针 id：鼠标/触摸各自独立编号，避免与真实触摸点冲突 */
        private const val MOUSE_POINTER_ID = -1
        private const val WHEEL_POINTER_A = -2
        private const val WHEEL_POINTER_B = -3
        private const val CLEAR_COLOR = "clearColor"
        private const val SCENE = "scene"
        private const val BACKEND = "backend"
        private const val ON_READY = "onReady"
        private const val DEFAULT_CLEAR_COLOR = "#FFFF0000"
    }
}
