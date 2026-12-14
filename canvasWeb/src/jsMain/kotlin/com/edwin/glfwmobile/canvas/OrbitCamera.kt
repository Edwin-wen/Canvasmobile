package com.edwin.glfwmobile.canvas

import kotlin.math.exp
import kotlin.math.sqrt

/**
 * Web 端 3D 轨道相机 + 手势（H5 / 小程序共用）。
 *
 * 与原生端 `cppCore/canvasCore/src/camera3d.cpp` **逐行对齐**：
 * - 单指拖动 = 轨道旋转（水平 → yaw，竖直 → pitch，pitch 夹紧 [-89, 89]）
 * - 双指 = 先跟手平移，再按指距比捏合缩放（zoom 夹紧 [0.5, 4]）
 * - 手指数变化先重取基准（不跳变）
 * - 双击复位
 * - 释放时按最近 100ms 质心速度做惯性（单指 → 旋转惯性，双指 → 平移惯性）
 *
 * 任何算法调整必须两边同时改，规范见 `docs/plan/3D画布与轨道相机方案.md` 第 4 节。
 */
public class OrbitCamera {

    public companion object {
        public const val PHASE_BEGIN: Int = 0
        public const val PHASE_MOVE: Int = 1
        public const val PHASE_END: Int = 2
        public const val PHASE_CANCEL: Int = 3

        public const val DEFAULT_YAW_DEG: Float = 35.0f
        public const val DEFAULT_PITCH_DEG: Float = 25.0f
        private const val MIN_ZOOM = 0.5f
        private const val MAX_ZOOM = 4.0f
        private const val MIN_PITCH = -89.0f
        private const val MAX_PITCH = 89.0f
        private const val DEGREES_PER_PIXEL = 0.4f
        private const val EPSILON = 1e-3f
        private const val TAP_MAX_DURATION_MS = 300.0
        private const val TAP_MAX_MOVE = 10.0f
        private const val DOUBLE_TAP_WINDOW_MS = 350.0
        private const val DOUBLE_TAP_MAX_DISTANCE = 30.0f
        private const val VELOCITY_WINDOW_MS = 100.0
        private const val MIN_FLING_SPEED = 50.0f
        private const val MAX_FLING_SPEED = 8000.0f
        private const val FRICTION_PER_SEC = 4.0f
        private const val STOP_SPEED = 20.0f
        private const val MAX_SAMPLES = 24
    }

    private enum class Mode { Orbit, Pan }

    public var yawDeg: Float = DEFAULT_YAW_DEG
        private set
    public var pitchDeg: Float = DEFAULT_PITCH_DEG
        private set
    public var zoom: Float = 1.0f
        private set
    public var panX: Float = 0.0f
        private set
    public var panY: Float = 0.0f
        private set

    /** 是否正在惯性滑动（宿主据此驱动 requestAnimationFrame / 定时器） */
    public var isAnimating: Boolean = false
        private set

    private val trackedIds = ArrayList<Int>()
    private var lastCx = 0.0f
    private var lastCy = 0.0f
    private var lastSpread = 0.0f
    private var mode = Mode.Orbit

    private var gestureActive = false
    private var gestureStartMs = 0.0
    private var gestureStartCx = 0.0f
    private var gestureStartCy = 0.0f
    private var gestureMaxMove = 0.0f
    private var gestureMaxPointers = 0

    private val sampleTimes = ArrayList<Double>()
    private val sampleXs = ArrayList<Float>()
    private val sampleYs = ArrayList<Float>()

    private var lastTapMs = 0.0
    private var lastTapX = 0.0f
    private var lastTapY = 0.0f
    private var hasLastTap = false

    private var velocityX = 0.0f
    private var velocityY = 0.0f

    /**
     * 喂一次触摸事件。ids/xs/ys 为本次事件后仍按下的全部触点（画布本地逻辑像素）。
     * 返回 true 表示相机变化（或启动了惯性）。
     */
    public fun onTouch(
        phase: Int,
        timestampMs: Double,
        ids: IntArray,
        xs: FloatArray,
        ys: FloatArray
    ): Boolean {
        if (phase == PHASE_CANCEL) {
            stopAnimation()
            stopTracking()
            return false
        }
        val count = minOf(ids.size, xs.size, ys.size)
        if (count <= 0) {
            if (!gestureActive) {
                stopTracking()
                return false
            }
            val changed = finishGesture(timestampMs)
            stopTracking()
            return changed
        }
        if (phase == PHASE_BEGIN) {
            stopAnimation()
        }
        if (!samePointerSet(ids, count)) {
            if (!gestureActive) {
                startGesture(ids, xs, ys, count, timestampMs)
            } else {
                rebase(ids, xs, ys, count, timestampMs)
            }
            if (count > gestureMaxPointers) {
                gestureMaxPointers = count
            }
            return false
        }
        if (!gestureActive) {
            startGesture(ids, xs, ys, count, timestampMs)
            return false
        }

        val cx = centroidX(xs, count)
        val cy = centroidY(ys, count)
        val spread = spread(xs, ys, cx, cy, count)
        val deltaX = cx - lastCx
        val deltaY = cy - lastCy

        if (count == 1) {
            // 单指：轨道旋转
            yawDeg -= deltaX * DEGREES_PER_PIXEL
            pitchDeg = clampPitch(pitchDeg + deltaY * DEGREES_PER_PIXEL)
            mode = Mode.Orbit
        } else {
            // 双指：质心位移 → 平移，指距比 → 缩放
            panX += deltaX
            panY += deltaY
            if (lastSpread > EPSILON && spread > EPSILON) {
                zoom = clampZoom(zoom * (spread / lastSpread))
            }
            mode = Mode.Pan
        }

        lastCx = cx
        lastCy = cy
        lastSpread = spread
        recordSample(timestampMs, cx, cy)
        val moved = distance(cx, cy, gestureStartCx, gestureStartCy)
        if (moved > gestureMaxMove) {
            gestureMaxMove = moved
        }
        if (count > gestureMaxPointers) {
            gestureMaxPointers = count
        }
        return true
    }

    /** 推进惯性动画；返回 false 表示动画结束（本次仍应重绘一帧） */
    public fun advance(dtSeconds: Float): Boolean {
        if (!isAnimating) {
            return false
        }
        if (dtSeconds <= 0.0f) {
            return true
        }
        val dt = dtSeconds.coerceAtMost(0.05f)
        if (mode == Mode.Orbit) {
            yawDeg -= velocityX * dt * DEGREES_PER_PIXEL
            pitchDeg = clampPitch(pitchDeg + velocityY * dt * DEGREES_PER_PIXEL)
        } else {
            panX += velocityX * dt
            panY += velocityY * dt
        }
        val decay = exp(-FRICTION_PER_SEC * dt)
        velocityX *= decay
        velocityY *= decay
        if (sqrt(velocityX * velocityX + velocityY * velocityY) < STOP_SPEED) {
            stopAnimation()
        }
        return isAnimating
    }

    /**
     * 鼠标滚轮缩放：以画布上的 [focusX]/[focusY] 为焦点（相对画布中心的逻辑像素），
     * 保持焦点下的内容不动，等价于捏合手势的「以新质心为焦点」。
     * 返回 true 表示 zoom 发生变化。
     */
    public fun zoomBy(factor: Float, focusX: Float, focusY: Float): Boolean {
        if (!factor.isFinite() || factor <= 0.0f) {
            return false
        }
        val nextZoom = clampZoom(zoom * factor)
        if (nextZoom == zoom) {
            return false
        }
        val ratio = nextZoom / zoom
        // 屏幕坐标 = 中心 + pan + zoom * 投影；焦点不动 ⇒ pan' = f + ratio * (pan - f)
        panX = focusX + (panX - focusX) * ratio
        panY = focusY + (panY - focusY) * ratio
        zoom = nextZoom
        return true
    }

    /** 相机复位到默认视角并停止惯性 */
    public fun reset() {
        yawDeg = DEFAULT_YAW_DEG
        pitchDeg = DEFAULT_PITCH_DEG
        zoom = 1.0f
        panX = 0.0f
        panY = 0.0f
        stopAnimation()
    }

    // ---------------- 内部实现 ----------------

    private fun clampZoom(value: Float): Float = when {
        value < MIN_ZOOM -> MIN_ZOOM
        value > MAX_ZOOM -> MAX_ZOOM
        else -> value
    }

    private fun clampPitch(value: Float): Float = when {
        value < MIN_PITCH -> MIN_PITCH
        value > MAX_PITCH -> MAX_PITCH
        else -> value
    }

    private fun samePointerSet(ids: IntArray, count: Int): Boolean {
        if (trackedIds.size != count) {
            return false
        }
        for (i in 0 until count) {
            if (!trackedIds.contains(ids[i])) {
                return false
            }
        }
        return true
    }

    private fun startGesture(
        ids: IntArray,
        xs: FloatArray,
        ys: FloatArray,
        count: Int,
        timestampMs: Double
    ) {
        trackedIds.clear()
        for (i in 0 until count) {
            trackedIds.add(ids[i])
        }
        gestureActive = true
        gestureStartMs = timestampMs
        gestureMaxMove = 0.0f
        gestureMaxPointers = count
        lastCx = centroidX(xs, count)
        lastCy = centroidY(ys, count)
        lastSpread = spread(xs, ys, lastCx, lastCy, count)
        gestureStartCx = lastCx
        gestureStartCy = lastCy
        clearSamples()
        recordSample(timestampMs, lastCx, lastCy)
    }

    private fun rebase(ids: IntArray, xs: FloatArray, ys: FloatArray, count: Int, timestampMs: Double) {
        trackedIds.clear()
        for (i in 0 until count) {
            trackedIds.add(ids[i])
        }
        lastCx = centroidX(xs, count)
        lastCy = centroidY(ys, count)
        lastSpread = spread(xs, ys, lastCx, lastCy, count)
        // 质心因手指增减而跳变，速度历史必须作废
        clearSamples()
        recordSample(timestampMs, lastCx, lastCy)
    }

    private fun stopTracking() {
        trackedIds.clear()
        gestureActive = false
        gestureMaxMove = 0.0f
        gestureMaxPointers = 0
        lastSpread = 0.0f
        clearSamples()
    }

    private fun clearSamples() {
        sampleTimes.clear()
        sampleXs.clear()
        sampleYs.clear()
    }

    private fun stopAnimation() {
        isAnimating = false
        velocityX = 0.0f
        velocityY = 0.0f
    }

    private fun recordSample(timestampMs: Double, x: Float, y: Float) {
        if (sampleTimes.isNotEmpty() && sampleTimes[sampleTimes.size - 1] == timestampMs) {
            sampleXs[sampleXs.size - 1] = x
            sampleYs[sampleYs.size - 1] = y
            return
        }
        sampleTimes.add(timestampMs)
        sampleXs.add(x)
        sampleYs.add(y)
        while (sampleTimes.size > MAX_SAMPLES) {
            sampleTimes.removeAt(0)
            sampleXs.removeAt(0)
            sampleYs.removeAt(0)
        }
    }

    private fun startFling(timestampMs: Double) {
        if (sampleTimes.size < 2) {
            return
        }
        val lastTime = sampleTimes[sampleTimes.size - 1]
        if (timestampMs - lastTime > VELOCITY_WINDOW_MS) {
            return
        }
        val minTime = lastTime - VELOCITY_WINDOW_MS
        var firstIndex = -1
        for (i in sampleTimes.indices) {
            if (sampleTimes[i] >= minTime) {
                firstIndex = i
                break
            }
        }
        if (firstIndex < 0 || lastTime <= sampleTimes[firstIndex]) {
            return
        }
        val seconds = ((lastTime - sampleTimes[firstIndex]) / 1000.0).toFloat()
        var vx = (sampleXs[sampleXs.size - 1] - sampleXs[firstIndex]) / seconds
        var vy = (sampleYs[sampleYs.size - 1] - sampleYs[firstIndex]) / seconds
        val speed = sqrt(vx * vx + vy * vy)
        if (speed < MIN_FLING_SPEED) {
            return
        }
        if (speed > MAX_FLING_SPEED) {
            val factor = MAX_FLING_SPEED / speed
            vx *= factor
            vy *= factor
        }
        velocityX = vx
        velocityY = vy
        isAnimating = true
    }

    private fun finishGesture(timestampMs: Double): Boolean {
        val tap = gestureMaxPointers <= 1 &&
            (timestampMs - gestureStartMs) <= TAP_MAX_DURATION_MS &&
            gestureMaxMove <= TAP_MAX_MOVE
        if (tap) {
            val isDoubleTap = hasLastTap &&
                (timestampMs - lastTapMs) <= DOUBLE_TAP_WINDOW_MS &&
                distance(gestureStartCx, gestureStartCy, lastTapX, lastTapY) <= DOUBLE_TAP_MAX_DISTANCE
            hasLastTap = !isDoubleTap
            if (isDoubleTap) {
                reset()
                return true
            }
            lastTapMs = timestampMs
            lastTapX = gestureStartCx
            lastTapY = gestureStartCy
            return false
        }
        startFling(timestampMs)
        return isAnimating
    }

    private fun centroidX(xs: FloatArray, count: Int): Float {
        var sum = 0.0f
        for (i in 0 until count) {
            sum += xs[i]
        }
        return sum / count
    }

    private fun centroidY(ys: FloatArray, count: Int): Float {
        var sum = 0.0f
        for (i in 0 until count) {
            sum += ys[i]
        }
        return sum / count
    }

    private fun spread(xs: FloatArray, ys: FloatArray, cx: Float, cy: Float, count: Int): Float {
        if (count <= 1) {
            return 0.0f
        }
        var sum = 0.0f
        for (i in 0 until count) {
            sum += distance(xs[i], ys[i], cx, cy)
        }
        return sum / count
    }

    private fun distance(x1: Float, y1: Float, x2: Float, y2: Float): Float {
        val dx = x2 - x1
        val dy = y2 - y1
        return sqrt(dx * dx + dy * dy)
    }
}
