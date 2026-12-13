package com.edwin.glfwmobile.expandview

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.opengl.GLSurfaceView
import android.util.Log
import android.view.Choreographer
import android.view.MotionEvent
import android.view.View
import android.widget.FrameLayout
import com.tencent.kuikly.core.render.android.export.IKuiklyRenderViewExport
import com.tencent.kuikly.core.render.android.export.KuiklyRenderCallback
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

/**
 * Kuikly 自定义 View：Skia 画布（Android 宿主）。
 *
 * 容器本身不绘制，按 `backend` 属性挂载两种渲染子视图：
 * - raster：[RasterChild]（Bitmap + skc_render_raster）
 * - gpu   ：[GpuChild]（GLSurfaceView + skc_attach_gl/skc_render_gl）
 *
 * GPU 初始化失败时自动回退 raster，业务无感。绘制逻辑全部在 `cppCore/canvasCore`。
 */
class CanvasGLView(context: Context) : FrameLayout(context), IKuiklyRenderViewExport {

    private var sceneJson: String = DEFAULT_SCENE
    private var clearColor: String = DEFAULT_CLEAR_COLOR
    /** 业务显式设置过的 clearColor；没设过就不要在恢复时覆盖 scene */
    private var explicitClearColor: String? = null
    /** 最后一次生效的是 scene 还是 clearColor（两者都写同一份绘制指令，后者生效） */
    private var lastGeometryProp: String? = null
    private var backend: String = BACKEND_AUTO
    private var forcedRaster = false

    private var child: CanvasChild? = null
    private var childKind: String? = null

    private var widthPx = 0
    private var heightPx = 0

    private var onReadyCallback: KuiklyRenderCallback? = null
    private var firstFrameDrawn = false
    private var readyEventFired = false

    // ---------------- IKuiklyRenderViewExport ----------------

    override fun setProp(propKey: String, propValue: Any): Boolean {
        return when (propKey) {
            CLEAR_COLOR_PROP -> {
                applyClearColor(propValue.toString())
                true
            }

            SCENE_PROP -> {
                applyScene(propValue.toString())
                true
            }

            BACKEND_PROP -> {
                backend = propValue.toString()
                forcedRaster = false
                ensureChild()
                true
            }

            ON_READY_PROP -> {
                onReadyCallback = propValue as KuiklyRenderCallback
                fireReadyIfNeeded()
                true
            }

            else -> super.setProp(propKey, propValue)
        }
    }

    override fun resetProp(propKey: String): Boolean {
        return when (propKey) {
            CLEAR_COLOR_PROP -> {
                explicitClearColor = null
                clearColor = DEFAULT_CLEAR_COLOR
                applyScene(sceneJson)
                true
            }

            SCENE_PROP -> {
                applyScene(DEFAULT_SCENE)
                true
            }

            BACKEND_PROP -> {
                backend = BACKEND_AUTO
                forcedRaster = false
                ensureChild()
                true
            }

            else -> super.resetProp(propKey)
        }
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        widthPx = w
        heightPx = h
        // onSizeChanged 处于 layout 期间，此时 addView 的 requestLayout 会被忽略，
        // 推迟到下一帧再挂载子视图
        post {
            ensureChild()
            child?.setSize(w, h, resources.displayMetrics.density)
        }
    }

    /**
     * 画布铺满整页，触摸全部归画布：拦截后子视图（GLSurfaceView / raster View）不再收事件，
     * 手势统一在容器里归一成「触点列表」交给 canvas_core。
     */
    override fun onInterceptTouchEvent(ev: MotionEvent): Boolean = true

    override fun onTouchEvent(event: MotionEvent): Boolean {
        val density = resources.displayMetrics.density
        val ids = ArrayList<Int>(event.pointerCount)
        val xs = ArrayList<Float>(event.pointerCount)
        val ys = ArrayList<Float>(event.pointerCount)
        // ACTION_UP 表示最后一根手指也抬起，此时不传任何触点
        if (event.actionMasked != MotionEvent.ACTION_UP) {
            for (i in 0 until event.pointerCount) {
                if (event.actionMasked == MotionEvent.ACTION_POINTER_UP && i == event.actionIndex) {
                    continue
                }
                ids.add(event.getPointerId(i))
                // px -> dp：与 skc_set_size(..., density) 的逻辑像素口径一致
                xs.add(event.getX(i) / density)
                ys.add(event.getY(i) / density)
            }
        }
        val phase = when (event.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> CanvasNative.TOUCH_BEGIN
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> CanvasNative.TOUCH_END
            MotionEvent.ACTION_CANCEL -> CanvasNative.TOUCH_CANCEL
            else -> CanvasNative.TOUCH_MOVE
        }
        child?.setTouch(phase, event.eventTime, ids.toIntArray(), xs.toFloatArray(), ys.toFloatArray())
        return true
    }

    override fun onDestroy() {
        removeChild()
        onReadyCallback = null
    }

    // ---------------- 子视图管理 ----------------

    private fun ensureChild() {
        if (widthPx <= 0 || heightPx <= 0) {
            return
        }
        val desired = when {
            forcedRaster -> KIND_RASTER
            backend == BACKEND_RASTER -> KIND_RASTER
            else -> KIND_GPU // gpu / auto：先尝试 GPU，失败回退
        }
        if (childKind == desired && child != null) {
            return
        }
        removeChild()
        val newChild: CanvasChild = if (desired == KIND_GPU) {
            GpuChild(
                context = context,
                density = resources.displayMetrics.density,
                onFrameDrawn = { notifyFrameDrawn() },
                onUnavailable = { onGpuUnavailable() }
            )
        } else {
            RasterChild(context = context, onFrameDrawn = { notifyFrameDrawn() })
        }
        child = newChild
        childKind = desired
        Log.i(TAG, "render backend=$desired")
        addView(newChild.view, LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT))
        // 兜底：确保子视图立刻拿到真实尺寸（GLSurfaceView 需要非零尺寸才会创建 surface）
        newChild.view.layout(0, 0, widthPx, heightPx)
        newChild.setSize(widthPx, heightPx, resources.displayMetrics.density)
        // scene 与 clearColor 都会整体替换绘制指令，按业务最后一次设置的顺序恢复，
        // 避免默认 clearColor 把 scene 覆盖成纯色
        newChild.setScene(sceneJson)
        if (lastGeometryProp == CLEAR_COLOR_PROP) {
            explicitClearColor?.let { newChild.setClearColor(it) }
        }
    }

    private fun removeChild() {
        child?.let {
            removeView(it.view)
            it.destroy()
        }
        child = null
        childKind = null
    }

    private fun onGpuUnavailable() {
        post {
            if (forcedRaster) {
                return@post
            }
            Log.w(TAG, "GPU backend unavailable, fallback to raster")
            forcedRaster = true
            ensureChild()
        }
    }

    // ---------------- 属性转发 ----------------

    private fun applyClearColor(color: String) {
        if (parseArgb(color) == null) {
            Log.w(TAG, "invalid clearColor: $color, keep current color")
            return
        }
        clearColor = color
        explicitClearColor = color
        lastGeometryProp = CLEAR_COLOR_PROP
        child?.setClearColor(color)
    }

    private fun applyScene(json: String) {
        sceneJson = json
        lastGeometryProp = SCENE_PROP
        child?.setScene(json)
    }

    private fun notifyFrameDrawn() {
        if (!firstFrameDrawn) {
            firstFrameDrawn = true
        }
        post { fireReadyIfNeeded() }
    }

    private fun fireReadyIfNeeded() {
        if (!firstFrameDrawn || readyEventFired) {
            return
        }
        val callback = onReadyCallback ?: return
        readyEventFired = true
        callback.invoke(mapOf("viewName" to VIEW_NAME))
    }

    companion object {
        /** 组件注册名，必须与 Kuikly 侧 viewName 一致 */
        const val VIEW_NAME = "CanvasGLView"

        private const val TAG = "CanvasGLView"
        private const val CLEAR_COLOR_PROP = "clearColor"
        private const val SCENE_PROP = "scene"
        private const val BACKEND_PROP = "backend"
        private const val ON_READY_PROP = "onReady"

        private const val BACKEND_RASTER = "raster"
        private const val BACKEND_AUTO = "auto"
        private const val KIND_RASTER = "raster"
        private const val KIND_GPU = "gpu"

        /** 默认不透明红色 */
        private const val DEFAULT_CLEAR_COLOR = "#FFFF0000"
        private const val DEFAULT_SCENE = """{"ops":[{"op":"clear","color":"#FFFF0000"}]}"""
    }
}

// ---------------- 子视图 ----------------

private interface CanvasChild {
    val view: View
    fun setScene(sceneJson: String)
    fun setClearColor(color: String)
    fun setSize(widthPx: Int, heightPx: Int, density: Float)

    /** 一次触摸事件：ids/xs/ys 为本次事件后仍按下的全部触点（逻辑像素） */
    fun setTouch(phase: Int, timestampMs: Long, ids: IntArray, xs: FloatArray, ys: FloatArray)
    fun destroy()
}

/** CPU 光栅化：Skia 画进 Bitmap，再由 View 提交 */
private class RasterChild(
    context: Context,
    private val onFrameDrawn: () -> Unit
) : View(context), CanvasChild {

    private var handle: Long = CanvasNative.nativeCreate()
    private var bitmap: Bitmap? = null

    init {
        setWillNotDraw(false)
    }

    override val view: View
        get() = this

    override fun setScene(sceneJson: String) {
        CanvasNative.nativeSetScene(handle, sceneJson)
        invalidate()
    }

    override fun setClearColor(color: String) {
        val argb = parseArgb(color) ?: return
        CanvasNative.nativeSetClearColor(handle, argb)
        invalidate()
    }

    override fun setSize(widthPx: Int, heightPx: Int, density: Float) {
        if (widthPx <= 0 || heightPx <= 0) {
            return
        }
        bitmap?.recycle()
        bitmap = Bitmap.createBitmap(widthPx, heightPx, Bitmap.Config.ARGB_8888)
        CanvasNative.nativeSetSize(handle, widthPx, heightPx, density)
        invalidate()
    }

    private val choreographer = Choreographer.getInstance()
    private var animating = false
    private var lastFrameNanos = 0L

    /** 惯性滑动：raster 在 UI 线程光栅化，用 Choreographer 逐帧推进 */
    private val frameCallback = object : Choreographer.FrameCallback {
        override fun doFrame(frameTimeNanos: Long) {
            val current = handle
            if (current == 0L) {
                animating = false
                return
            }
            val dt = if (lastFrameNanos == 0L) {
                1f / 60f
            } else {
                ((frameTimeNanos - lastFrameNanos) / 1_000_000_000f).coerceIn(0f, 0.05f)
            }
            lastFrameNanos = frameTimeNanos
            val more = CanvasNative.nativeAdvance(current, dt)
            invalidate()
            if (more) {
                choreographer.postFrameCallback(this)
            } else {
                animating = false
                lastFrameNanos = 0L
                logCamera(current, "fling-end")
            }
        }
    }

    override fun setTouch(
        phase: Int,
        timestampMs: Long,
        ids: IntArray,
        xs: FloatArray,
        ys: FloatArray
    ) {
        val current = handle
        if (current == 0L) {
            return
        }
        CanvasNative.nativeTouch(current, phase, timestampMs, ids, xs, ys)
        if (CanvasNative.nativeIsAnimating(current)) {
            if (!animating) {
                animating = true
                lastFrameNanos = 0L
                choreographer.postFrameCallback(frameCallback)
            }
        } else {
            invalidate()
        }
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val target = bitmap ?: return
        if (handle == 0L) {
            return
        }
        if (!CanvasNative.nativeRenderBitmap(handle, target)) {
            Log.w("CanvasGLView", "raster render failed: ${CanvasNative.nativeLastError(handle)}")
            return
        }
        canvas.drawBitmap(target, 0f, 0f, null)
        onFrameDrawn()
    }

    override fun destroy() {
        choreographer.removeFrameCallback(frameCallback)
        animating = false
        if (handle != 0L) {
            CanvasNative.nativeDestroy(handle)
            handle = 0L
        }
        bitmap?.recycle()
        bitmap = null
    }
}

/** GPU：GLSurfaceView 提供 EGL 上下文，Skia Ganesh 直接画到默认帧缓冲 */
private class GpuChild(
    context: Context,
    private val density: Float,
    private val onFrameDrawn: () -> Unit,
    private val onUnavailable: () -> Unit
) : GLSurfaceView(context), GLSurfaceView.Renderer, CanvasChild {

    @Volatile
    private var handle: Long = CanvasNative.nativeCreate()

    @Volatile
    private var attached = false

    @Volatile
    private var sceneJson: String? = null

    @Volatile
    private var clearColor: String? = null

    @Volatile
    private var animating = false
    private var lastFrameNanos = 0L

    init {
        setEGLContextClientVersion(3)
        setEGLConfigChooser(8, 8, 8, 8, 0, 8)
        setRenderer(this)
        renderMode = RENDERMODE_WHEN_DIRTY
        preserveEGLContextOnPause = true
    }

    override val view: View
        get() = this

    override fun setScene(sceneJson: String) {
        this.sceneJson = sceneJson
        queueGl { CanvasNative.nativeSetScene(handle, sceneJson) }
    }

    override fun setClearColor(color: String) {
        this.clearColor = color
        val argb = parseArgb(color) ?: return
        queueGl { CanvasNative.nativeSetClearColor(handle, argb) }
    }

    override fun setSize(widthPx: Int, heightPx: Int, density: Float) {
        // 尺寸由 onSurfaceChanged 回传，这里只保证密度生效
    }

    override fun setTouch(
        phase: Int,
        timestampMs: Long,
        ids: IntArray,
        xs: FloatArray,
        ys: FloatArray
    ) {
        try {
            queueEvent {
                val current = handle
                if (current == 0L) {
                    return@queueEvent
                }
                CanvasNative.nativeTouch(current, phase, timestampMs, ids, xs, ys)
                if (CanvasNative.nativeIsAnimating(current)) {
                    // 惯性期间切连续渲染，由 vsync 驱动；动画结束再切回按需渲染
                    animating = true
                    lastFrameNanos = 0L
                    renderMode = RENDERMODE_CONTINUOUSLY
                } else {
                    requestRender()
                }
            }
        } catch (e: IllegalStateException) {
            // 视图尚未进入窗口，surface 就绪后会重绘
        }
    }

    override fun destroy() {
        if (handle == 0L) {
            return
        }
        if (attached) {
            // GrDirectContext 的析构需要 GL 上下文，必须回到 GL 线程
            try {
                queueEvent {
                    val h = handle
                    handle = 0L
                    if (h != 0L) {
                        CanvasNative.nativeDetachGpu(h)
                        CanvasNative.nativeDestroy(h)
                    }
                }
                return
            } catch (e: IllegalStateException) {
                Log.w("CanvasGLView", "GL thread already stopped, skip detach")
            }
        }
        CanvasNative.nativeDestroy(handle)
        handle = 0L
    }

    // ---------------- Renderer ----------------

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        attached = CanvasNative.nativeAttachGl(handle)
        if (!attached) {
            Log.w("CanvasGLView", "attach GL failed: ${CanvasNative.nativeLastError(handle)}")
            onUnavailable()
            return
        }
        sceneJson?.let { CanvasNative.nativeSetScene(handle, it) }
        clearColor?.let { parseArgb(it)?.let { argb -> CanvasNative.nativeSetClearColor(handle, argb) } }
        requestRender()
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        CanvasNative.nativeSetSize(handle, width, height, density)
        if (attached) {
            requestRender()
        }
    }

    override fun onDrawFrame(gl: GL10?) {
        if (!attached || handle == 0L) {
            return
        }
        if (animating) {
            val now = System.nanoTime()
            val dt = if (lastFrameNanos == 0L) {
                1f / 60f
            } else {
                ((now - lastFrameNanos) / 1_000_000_000f).coerceIn(0f, 0.05f)
            }
            lastFrameNanos = now
            if (!CanvasNative.nativeAdvance(handle, dt)) {
                animating = false
                renderMode = RENDERMODE_WHEN_DIRTY
                logCamera(handle, "fling-end")
            }
        }
        if (CanvasNative.nativeRenderGl(handle, 0, width, height)) {
            onFrameDrawn()
        } else {
            Log.w("CanvasGLView", "gpu render failed: ${CanvasNative.nativeLastError(handle)}")
        }
    }

    private fun queueGl(block: () -> Unit) {
        try {
            queueEvent {
                if (attached) {
                    block()
                    requestRender()
                }
            }
        } catch (e: IllegalStateException) {
            // 视图尚未进入窗口，属性会在 onSurfaceCreated 里统一补齐
        }
    }
}

/** 惯性/手势结束时打一条相机快照，供自动化脚本断言（tag = CanvasGLView） */
private fun logCamera(handle: Long, reason: String) {
    if (handle == 0L) {
        return
    }
    // 3D 场景打轨道相机，2D 场景保持原来的 scale/offset 日志
    if (CanvasNative.nativeSceneHas3D(handle)) {
        val camera = CanvasNative.nativeGetCamera3D(handle)
        if (camera.size >= 5) {
            Log.i(
                "CanvasGLView",
                "camera3d($reason) yaw=${camera[0]} pitch=${camera[1]} zoom=${camera[2]} " +
                    "panX=${camera[3]} panY=${camera[4]}"
            )
        }
        return
    }
    val camera = CanvasNative.nativeGetCamera(handle)
    if (camera.size >= 3) {
        Log.i("CanvasGLView", "camera($reason) scale=${camera[0]} x=${camera[1]} y=${camera[2]}")
    }
}

private fun parseArgb(colorString: String): Int? {
    val hex = colorString.trim().removePrefix("#")
    val normalized = when (hex.length) {
        3 -> "FF" + hex.map { "$it$it" }.joinToString("")
        6 -> "FF$hex"
        8 -> hex
        else -> return null
    }
    return normalized.toLongOrNull(16)?.toInt()
}