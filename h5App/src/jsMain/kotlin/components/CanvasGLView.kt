package components

import com.edwin.glfwmobile.canvas.CanvasCamera
import com.edwin.glfwmobile.canvas.CanvasKitRenderer
import com.edwin.glfwmobile.canvas.OrbitCamera
import com.edwin.glfwmobile.canvas.has3D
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

    private val renderer = CanvasKitRenderer(
        canvas = canvas,
        onReady = {
            firstFrameDrawn = true
            notifyReady()
        },
        onUnavailable = { /* 降级细节已在 renderer 内打日志，页面仍为纯色 */ }
    )

    private val requestFrame: dynamic = js("function (fn) { window.requestAnimationFrame(fn); }")

    private val disableBrowserGestures: dynamic = js("function (el) { el.style.touchAction = 'none'; }")

    private val logCameraJs: dynamic =
        js("function (label, s, x, y) { console.log('[CanvasGLView] camera(' + label + ') scale=' + s.toFixed(3) + ' x=' + x.toFixed(2) + ' y=' + y.toFixed(2)); }")

    private val logCamera3DJs: dynamic =
        js("function (label, yaw, pitch, zoom, px, py) { console.log('[CanvasGLView] camera3d(' + label + ') yaw=' + yaw.toFixed(2) + ' pitch=' + pitch.toFixed(2) + ' zoom=' + zoom.toFixed(3) + ' panX=' + px.toFixed(2) + ' panY=' + py.toFixed(2)); }")

    init {
        renderer.setScene(clearScene(clearColor))
        // 禁掉浏览器自身的滚动/缩放，触摸全部交给画布
        disableBrowserGestures(canvas)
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
        if (sceneHas3D) {
            orbitCamera.onTouch(phase, nowMs(), ids, xs, ys)
            renderer.setOrbitCamera(orbitCamera)
            if (phase == OrbitCamera.PHASE_END && count == 0) {
                // release：手指全部抬起时的相机快照（惯性开始前）
                logCamera3D("release")
            }
            if (orbitCamera.isAnimating) {
                startAnimation()
            }
            return
        }
        camera.onTouch(phase, nowMs(), ids, xs, ys)
        renderer.setCamera(camera.scale, camera.offsetX, camera.offsetY)
        if (phase == CanvasCamera.PHASE_END && count == 0) {
            // release：手指全部抬起时的相机快照（惯性开始前）
            logCamera("release")
        }
        if (camera.isAnimating) {
            startAnimation()
        }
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
        private const val CLEAR_COLOR = "clearColor"
        private const val SCENE = "scene"
        private const val BACKEND = "backend"
        private const val ON_READY = "onReady"
        private const val DEFAULT_CLEAR_COLOR = "#FFFF0000"
    }
}
