package com.edwin.glfwmobile.expandview

/**
 * Java 侧对 `canvas_core` 的唯一入口。
 *
 * 命名与 `androidApp/src/main/cpp/skia_canvas_jni.cpp` 严格对应（JNI 静态注册），
 * 改类名/包名必须同步改 C++ 侧符号。
 */
internal object CanvasNative {

    external fun nativeCreate(): Long

    external fun nativeDestroy(handle: Long)

    external fun nativeSetSize(handle: Long, width: Int, height: Int, dpr: Float)

    external fun nativeSetClearColor(handle: Long, argb: Int)

    external fun nativeSetScene(handle: Long, sceneJson: String)

    external fun nativeRenderBitmap(handle: Long, bitmap: android.graphics.Bitmap): Boolean

    /** 0=raster 1=gpu 2=auto，见 canvas_core.h 的 skc_backend */
    external fun nativeSetBackend(handle: Long, backend: Int)

    external fun nativeBackendInUse(handle: Long): Int

    external fun nativeAttachGl(handle: Long): Boolean

    external fun nativeRenderGl(handle: Long, fboId: Int, width: Int, height: Int): Boolean

    external fun nativeDetachGpu(handle: Long)

    external fun nativeLastError(handle: Long): String

    /**
     * 喂入一次触摸事件（相机/手势逻辑在 canvas_core 内）。
     * ids/xs/ys 为本次事件后仍按下的全部触点，坐标为 dp；timestampMs 为单调时钟毫秒。
     * 返回 true 表示相机发生变化或启动了惯性。
     */
    external fun nativeTouch(
        handle: Long,
        phase: Int,
        timestampMs: Long,
        ids: IntArray,
        xs: FloatArray,
        ys: FloatArray
    ): Boolean

    /** 推进惯性动画：dtSeconds 为距上一帧秒数；返回 false 表示动画结束 */
    external fun nativeAdvance(handle: Long, dtSeconds: Float): Boolean

    /** 是否正在惯性滑动 */
    external fun nativeIsAnimating(handle: Long): Boolean

    external fun nativeResetCamera(handle: Long)

    /** 返回 [scale, offsetX, offsetY]，便于日志与自动化断言 */
    external fun nativeGetCamera(handle: Long): FloatArray

    /** 返回 [yaw, pitch, zoom, panX, panY]，3D 轨道相机的当前状态 */
    external fun nativeGetCamera3D(handle: Long): FloatArray

    /** 当前 scene 是否含 3D 图元（cube / axes） */
    external fun nativeSceneHas3D(handle: Long): Boolean

    init {
        System.loadLibrary("skia_canvas")
    }

    const val BACKEND_RASTER = 0
    const val BACKEND_GPU = 1
    const val BACKEND_AUTO = 2

    /** 与 canvas_core.h 的 skc_touch_phase 对齐 */
    const val TOUCH_BEGIN = 0
    const val TOUCH_MOVE = 1
    const val TOUCH_END = 2
    const val TOUCH_CANCEL = 3
}