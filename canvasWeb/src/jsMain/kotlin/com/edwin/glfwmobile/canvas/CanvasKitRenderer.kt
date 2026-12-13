package com.edwin.glfwmobile.canvas

import org.w3c.dom.HTMLCanvasElement

/**
 * H5 端 Skia 播放器：CanvasKit（Skia 的 WASM 构建）。
 *
 * 与原生端 `cppCore/canvasCore/src/painter.cpp` 逐条 op 对齐：
 * clear -> SkCanvas::clear，rect -> drawRect，line -> drawLine。
 *
 * 降级链：WebGL surface -> 软件 surface -> CSS 纯色（不影响页面可视结果）。
 */
public class CanvasKitRenderer(
    private val canvas: HTMLCanvasElement,
    private val onReady: () -> Unit,
    private val onUnavailable: (String) -> Unit,
) {

    private var kit: dynamic = null
    private var surface: dynamic = null
    private var paint: dynamic = null

    private var ops: List<WebSceneOp> = emptyList()
    // 2D 相机（视图变换）：screen = scene * cameraScale + cameraOffset，逻辑像素
    private var cameraScale: Float = 1f
    private var cameraOffsetX: Float = 0f
    private var cameraOffsetY: Float = 0f
    // 3D 轨道相机：只在场景含 cube / axes 时生效（与原生 canvas_core 的路由一致）
    private var orbitCamera: OrbitCamera? = null
    private var fallbackColor: Long = DEFAULT_CLEAR_COLOR
    private var backend: String = "auto"
    private var width: Int = 0
    private var height: Int = 0
    private var surfaceWidth: Int = 0
    private var surfaceHeight: Int = 0

    private var loading = false
    private var unavailable = false
    private var readyFired = false
    private var firstFrameDrawn = false

    fun setScene(sceneJson: String?) {
        val parsed = sceneJson?.let { parseWebScene(it) }
        if (parsed != null) {
            ops = parsed
            parsed.firstClearColor()?.let { fallbackColor = it }
        }
        render()
    }

    fun setFallbackColor(color: Long) {
        fallbackColor = color
        render()
    }

    /**
     * 更新相机并重绘。相机只影响绘制矩阵，不重建 scene。
     */
    fun setCamera(scale: Float, offsetX: Float, offsetY: Float) {
        if (scale == cameraScale && offsetX == cameraOffsetX && offsetY == cameraOffsetY) {
            return
        }
        cameraScale = scale
        cameraOffsetX = offsetX
        cameraOffsetY = offsetY
        render()
    }

    /** 当前相机，便于业务/调试读取 */
    fun cameraScale(): Float = cameraScale

    /** 当前场景是否含 3D 图元 */
    fun sceneHas3D(): Boolean = ops.has3D()

    /** 更新 3D 轨道相机并重绘（3D 图元不用 2D 相机） */
    fun setOrbitCamera(camera: OrbitCamera) {
        orbitCamera = camera
        render()
    }

    /** 后端：raster 走 CPU surface，gpu/auto 优先 WebGL */
    fun setBackend(backend: String) {
        if (backend == this.backend) {
            return
        }
        this.backend = backend
        surface?.delete()
        surface = null
        surfaceWidth = 0
        surfaceHeight = 0
        render()
    }

    /** 逻辑尺寸（CSS px），物理像素由 devicePixelRatio 换算 */
    fun resize(width: Int, height: Int) {
        if (width == this.width && height == this.height) {
            return
        }
        this.width = width
        this.height = height
        render()
    }

    fun dispose() {
        surface?.delete()
        surface = null
        paint?.delete()
        paint = null
        kit = null
    }

    // ---------------- 内部实现 ----------------

    private fun render() {
        if (unavailable) {
            applyCssFallback()
            return
        }
        if (ops.isEmpty() || width <= 0 || height <= 0) {
            return
        }
        val instance = kit
        if (instance == null) {
            ensureKit()
            return
        }
        if (!ensureSurface(instance)) {
            return
        }

        val skCanvas = surface.getCanvas()
        val dprScale = dpr()
        // ---- 2D 通道：dpr + 2D 相机（与原生 painter 的 2D 分支一致） ----
        skCanvas.save()
        skCanvas.scale(dprScale, dprScale)
        // 相机变换与原生 painter 对齐：translate 后再 scale
        skCanvas.translate(cameraOffsetX, cameraOffsetY)
        skCanvas.scale(cameraScale, cameraScale)
        for (op in ops) {
            when (op) {
                is WebSceneOp.Clear -> skCanvas.clear(color(instance, op.color))
                is WebSceneOp.Rect -> {
                    paint.setStyle(instance.PaintStyle.Fill)
                    paint.setColor(color(instance, op.color))
                    skCanvas.drawRect(instance.XYWHRect(op.x, op.y, op.w, op.h), paint)
                }

                is WebSceneOp.Line -> {
                    paint.setStyle(instance.PaintStyle.Stroke)
                    paint.setStrokeWidth(op.width)
                    paint.setStrokeCap(instance.StrokeCap.Round)
                    paint.setColor(color(instance, op.color))
                    skCanvas.drawLine(op.x1, op.y1, op.x2, op.y2, paint)
                }

                // 3D 图元在 2D 通道之后按物理像素绘制
                is WebSceneOp.Cube, is WebSceneOp.Axes -> Unit
            }
        }
        skCanvas.restore()

        // ---- 3D 通道：投影后直绘（物理像素） ----
        draw3D(skCanvas, instance, dprScale)

        surface.flush()
        firstFrameDrawn = true
        fireReady()
    }

    /**
     * 3D 图元：由 [build3DPrimitives] 投影到物理像素后逐个绘制。
     * 与原生 `painter.cpp` 的 Paint3D 顺序一致：先 quad（填充 + 描边）后 line，
     * 但列表本身已按深度排序，这里严格按顺序画。
     */
    private fun draw3D(skCanvas: dynamic, instance: dynamic, dprScale: Float) {
        val camera = orbitCamera ?: return
        if (!ops.has3D()) {
            return
        }
        val pixelWidth = (width * dprScale).toFloat()
        val pixelHeight = (height * dprScale).toFloat()
        val primitives = build3DPrimitives(ops, camera, pixelWidth, pixelHeight, dprScale)
        if (primitives.isEmpty()) {
            return
        }

        skCanvas.save()
        for (item in primitives) {
            if (item.kind == PrimitiveKind.Quad) {
                val path = newPath(instance)
                path.moveTo(item.points[0].x, item.points[0].y)
                for (index in 1 until item.points.size) {
                    path.lineTo(item.points[index].x, item.points[index].y)
                }
                path.close()
                paint.setStyle(instance.PaintStyle.Fill)
                paint.setColor(color(instance, item.fill))
                skCanvas.drawPath(path, paint)
                if (item.strokeWidth > 0f) {
                    paint.setStyle(instance.PaintStyle.Stroke)
                    paint.setColor(color(instance, item.stroke))
                    paint.setStrokeWidth(item.strokeWidth)
                    paint.setStrokeJoin(instance.StrokeJoin.Round)
                    skCanvas.drawPath(path, paint)
                }
                path.delete()
            } else {
                paint.setStyle(instance.PaintStyle.Stroke)
                paint.setStrokeWidth(item.width)
                paint.setStrokeCap(instance.StrokeCap.Butt)
                paint.setColor(color(instance, item.stroke))
                skCanvas.drawLine(
                    item.points[0].x, item.points[0].y,
                    item.points[1].x, item.points[1].y,
                    paint
                )
            }
        }
        skCanvas.restore()
    }

    private fun ensureKit() {
        if (loading) {
            return
        }
        if (js("typeof CanvasKitInit") != "function") {
            markUnavailable("CanvasKitInit is not loaded")
            return
        }
        loading = true
        initCanvasKit(
            locateFileOptions,
            { instance ->
                kit = instance
                paint = newPaint(instance)
                paint.setAntiAlias(true)
                loading = false
                render()
            },
            { error ->
                loading = false
                markUnavailable("CanvasKitInit failed: $error")
            }
        )
    }

    private fun ensureSurface(instance: dynamic): Boolean {
        val pixelWidth = (width * dpr()).toInt().coerceAtLeast(1)
        val pixelHeight = (height * dpr()).toInt().coerceAtLeast(1)
        if (surface != null && surfaceWidth == pixelWidth && surfaceHeight == pixelHeight) {
            return true
        }
        surface?.delete()
        surface = null
        canvas.width = pixelWidth
        canvas.height = pixelHeight
        surface = try {
            when (backend) {
                "raster" -> instance.MakeSWCanvasSurface(canvas)
                else -> instance.MakeWebGLCanvasSurface(canvas) ?: instance.MakeSWCanvasSurface(canvas)
            }
        } catch (e: dynamic) {
            null
        }
        if (surface == null) {
            markUnavailable("CanvasKit surface unavailable")
            return false
        }
        surfaceWidth = pixelWidth
        surfaceHeight = pixelHeight
        return true
    }

    private fun markUnavailable(reason: String) {
        if (unavailable) {
            return
        }
        unavailable = true
        warn("$reason, fallback to solid background")
        onUnavailable(reason)
        applyCssFallback()
    }

    private fun warn(message: String) {
        warnJs(message)
    }

    private fun applyCssFallback() {
        canvas.style.backgroundColor = fallbackColor.toCssRgba()
        // 兜底也视为「已呈现一帧」，保证业务侧 onReady 语义一致
        firstFrameDrawn = true
        fireReady()
    }

    private fun fireReady() {
        if (!firstFrameDrawn || readyFired) {
            return
        }
        readyFired = true
        onReady()
    }

    private fun color(instance: dynamic, argb: Long): dynamic {
        val rgba = argb.toRgba()
        return instance.Color4f(rgba[0], rgba[1], rgba[2], rgba[3])
    }

    private fun dpr(): Float = (js("window.devicePixelRatio") as Number).toFloat()

    /*
     * Kotlin/JS 的 js() 代码会原样内联，引用 Kotlin 局部变量名不可靠（会被改名），
     * 因此跨语言逻辑固定成 JS 函数值，只通过参数交互。
     */
    private val locateFileOptions: dynamic =
        js("({ locateFile: function (file) { return './' + file; } })")

    private val initCanvasKit: dynamic =
        js("function (options, onLoaded, onFailed) { CanvasKitInit(options).then(function (ck) { onLoaded(ck); }, function (e) { onFailed(e); }); }")

    private val newPaint: dynamic = js("function (ck) { return new ck.Paint(); }")

    private val newPath: dynamic = js("function (ck) { return new ck.Path(); }")

    private val warnJs: dynamic = js("function (message) { console.warn(message); }")

    companion object {
        private const val TAG = "CanvasGLView"
        private const val DEFAULT_CLEAR_COLOR = 0xFFFF0000L
    }
}