package com.edwin.glfwmobile.canvas

import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.sin
import kotlin.math.sqrt
import kotlin.math.tan

/** 世界坐标点 */
public data class Vec3(val x: Float, val y: Float, val z: Float)

/** 屏幕坐标点（物理像素或逻辑像素，由调用方口径决定） */
public data class Vec2(val x: Float, val y: Float)

public enum class PrimitiveKind { Quad, Line }

/**
 * 一个屏幕空间图元（3D 投影结果）。
 * - Quad：points[0..3] 组成闭合四边形，fill + stroke
 * - Line：points[0..1]，stroke 为颜色、width 为线宽
 */
public data class Primitive(
    val kind: PrimitiveKind,
    val points: List<Vec2>,
    val fill: Long = 0L,
    val stroke: Long = 0L,
    val strokeWidth: Float = 0f,
    val width: Float = 1f,
    val depth: Float = 0f
)

/** 立方体 6 个面的颜色顺序固定 [+X, -X, +Y, -Y, +Z, -Z] */
public fun cubeFaceNormal(face: Int): Vec3 = when (face) {
    0 -> Vec3(1f, 0f, 0f)
    1 -> Vec3(-1f, 0f, 0f)
    2 -> Vec3(0f, 1f, 0f)
    3 -> Vec3(0f, -1f, 0f)
    4 -> Vec3(0f, 0f, 1f)
    else -> Vec3(0f, 0f, -1f)
}

/** 立方体某面的 4 个顶点（世界坐标，从外部看逆时针），与 scene3d.cpp 逐项对齐 */
public fun cubeFaceCorners(cube: WebSceneOp.Cube, face: Int): List<Vec3> {
    val h = cube.size * 0.5f
    val cx = cube.x
    val cy = cube.y
    val cz = cube.z
    return when (face) {
        0 -> listOf( // +X
            Vec3(cx + h, cy - h, cz + h),
            Vec3(cx + h, cy - h, cz - h),
            Vec3(cx + h, cy + h, cz - h),
            Vec3(cx + h, cy + h, cz + h)
        )
        1 -> listOf( // -X
            Vec3(cx - h, cy - h, cz - h),
            Vec3(cx - h, cy - h, cz + h),
            Vec3(cx - h, cy + h, cz + h),
            Vec3(cx - h, cy + h, cz - h)
        )
        2 -> listOf( // +Y
            Vec3(cx - h, cy + h, cz + h),
            Vec3(cx + h, cy + h, cz + h),
            Vec3(cx + h, cy + h, cz - h),
            Vec3(cx - h, cy + h, cz - h)
        )
        3 -> listOf( // -Y
            Vec3(cx - h, cy - h, cz - h),
            Vec3(cx + h, cy - h, cz - h),
            Vec3(cx + h, cy - h, cz + h),
            Vec3(cx - h, cy - h, cz + h)
        )
        4 -> listOf( // +Z
            Vec3(cx - h, cy - h, cz + h),
            Vec3(cx + h, cy - h, cz + h),
            Vec3(cx + h, cy + h, cz + h),
            Vec3(cx - h, cy + h, cz + h)
        )
        else -> listOf( // -Z
            Vec3(cx - h, cy + h, cz - h),
            Vec3(cx + h, cy + h, cz - h),
            Vec3(cx + h, cy - h, cz - h),
            Vec3(cx - h, cy - h, cz - h)
        )
    }
}

private const val DEG_TO_RAD = 0.017453292f
private const val CAMERA_DISTANCE = 5.0f
private const val FOV_DEG = 45.0f
private const val NEAR_PLANE = 0.1f
private const val AXIS_SEGMENTS = 8
private const val AXIS_ARROW_BACK = 0.14f
private const val AXIS_ARROW_SPREAD = 0.08f
private const val AXIS_POSITIVE_WIDTH = 2.0f
private const val AXIS_NEGATIVE_WIDTH = 1.2f
private const val CUBE_EDGE_WIDTH = 1.5f
private const val CUBE_EDGE_COLOR = 0xFF05070AL
private const val BACKFACE_EPSILON = 1e-4f

private fun rotate(point: Vec3, camera: OrbitCamera): Vec3 {
    val yaw = camera.yawDeg * DEG_TO_RAD
    val pitch = camera.pitchDeg * DEG_TO_RAD
    val cosY = cos(yaw)
    val sinY = sin(yaw)
    val cosP = cos(pitch)
    val sinP = sin(pitch)
    // ① 绕 Y 旋转
    val x1 = cosY * point.x - sinY * point.z
    val y1 = point.y
    val z1 = sinY * point.x + cosY * point.z
    // ② 绕 X 旋转
    return Vec3(x1, cosP * y1 - sinP * z1, sinP * y1 + cosP * z1)
}

private fun focalLength(camera: OrbitCamera, viewportW: Float, viewportH: Float): Float {
    val minSide = minOf(viewportW, viewportH)
    return (minSide / 2f) / tan(FOV_DEG * DEG_TO_RAD / 2f) * camera.zoom
}

/**
 * 透视投影；返回 null 表示落在近裁剪面之后（调用方丢弃整个图元）。
 * viewportW/H 与 dpr 口径一致（物理像素）。
 */
public fun project3D(
    point: Vec3,
    camera: OrbitCamera,
    viewportW: Float,
    viewportH: Float
): Pair<Vec2, Float>? {
    val rotated = rotate(point, camera)
    val w = CAMERA_DISTANCE - rotated.z
    if (w <= NEAR_PLANE) {
        return null
    }
    val scale = focalLength(camera, viewportW, viewportH)
    val screen = Vec2(
        viewportW / 2f + camera.panX + scale * rotated.x / w,
        viewportH / 2f + camera.panY - scale * rotated.y / w
    )
    return screen to w
}

private fun perpendicularAxis(axis: Vec3, index: Int): Vec3 {
    if (abs(axis.x) > 0.5f) {
        return if (index == 0) Vec3(0f, 1f, 0f) else Vec3(0f, 0f, 1f)
    }
    if (abs(axis.y) > 0.5f) {
        return if (index == 0) Vec3(1f, 0f, 0f) else Vec3(0f, 0f, 1f)
    }
    return if (index == 0) Vec3(1f, 0f, 0f) else Vec3(0f, 1f, 0f)
}

private fun add(a: Vec3, b: Vec3) = Vec3(a.x + b.x, a.y + b.y, a.z + b.z)

private fun scaleOf(value: Vec3, factor: Float) = Vec3(value.x * factor, value.y * factor, value.z * factor)

private fun appendSegment(
    out: MutableList<Primitive>,
    camera: OrbitCamera,
    p0: Vec3,
    p1: Vec3,
    color: Long,
    width: Float,
    viewportW: Float,
    viewportH: Float
) {
    val a = project3D(p0, camera, viewportW, viewportH) ?: return
    val b = project3D(p1, camera, viewportW, viewportH) ?: return
    out.add(
        Primitive(
            kind = PrimitiveKind.Line,
            points = listOf(a.first, b.first),
            stroke = color,
            width = width,
            depth = maxOf(a.second, b.second)
        )
    )
}

/**
 * 把场景里的 3D op 投影成图元列表，按 depth 从大到小（远 -> 近）排序。
 * 与 `cppCore/canvasCore/src/scene3d.cpp` 的 Build3DPrimitives 逐行对齐。
 *
 * @param dpr 把描边宽度换算到物理像素；viewportW/H 应为物理像素尺寸
 */
public fun build3DPrimitives(
    ops: List<WebSceneOp>,
    camera: OrbitCamera,
    viewportW: Float,
    viewportH: Float,
    dpr: Float
): List<Primitive> {
    if (viewportW <= 0f || viewportH <= 0f) {
        return emptyList()
    }
    val result = ArrayList<Primitive>()
    val strokeScale = if (dpr <= 0f) 1f else dpr

    for (op in ops) {
        if (op is WebSceneOp.Cube) {
            val center = Vec3(op.x, op.y, op.z)
            val centerRotated = rotate(center, camera)
            val toCamera = Vec3(
                centerRotated.x,
                centerRotated.y,
                centerRotated.z - CAMERA_DISTANCE
            )
            for (face in 0 until CUBE_FACE_COUNT) {
                // 背面剔除：法线朝向相机；正侧对相机的退化面按不可见处理
                val normal = rotate(cubeFaceNormal(face), camera)
                val facing =
                    normal.x * toCamera.x + normal.y * toCamera.y + normal.z * toCamera.z
                if (facing >= -BACKFACE_EPSILON) {
                    continue
                }
                val corners = cubeFaceCorners(op, face)
                val projected = ArrayList<Vec2>(4)
                var depthSum = 0f
                var visible = true
                for (corner in corners) {
                    val hit = project3D(corner, camera, viewportW, viewportH)
                    if (hit == null) {
                        visible = false
                        break
                    }
                    projected.add(hit.first)
                    depthSum += hit.second
                }
                if (!visible) {
                    continue
                }
                result.add(
                    Primitive(
                        kind = PrimitiveKind.Quad,
                        points = projected,
                        fill = op.colors[face],
                        stroke = CUBE_EDGE_COLOR,
                        strokeWidth = CUBE_EDGE_WIDTH * strokeScale,
                        depth = depthSum / 4f
                    )
                )
            }
        } else if (op is WebSceneOp.Axes) {
            val origin = Vec3(op.x, op.y, op.z)
            for (axis in 0 until AXIS_COUNT) {
                val direction = when (axis) {
                    0 -> Vec3(1f, 0f, 0f)
                    1 -> Vec3(0f, 1f, 0f)
                    else -> Vec3(0f, 0f, 1f)
                }
                // 正半轴：连续段 + 尖端箭头
                for (seg in 0 until AXIS_SEGMENTS) {
                    val t0 = op.length * seg / AXIS_SEGMENTS
                    val t1 = op.length * (seg + 1) / AXIS_SEGMENTS
                    appendSegment(
                        result, camera, add(origin, scaleOf(direction, t0)),
                        add(origin, scaleOf(direction, t1)), op.colors[axis],
                        AXIS_POSITIVE_WIDTH * strokeScale, viewportW, viewportH
                    )
                }
                run {
                    val tip = add(origin, scaleOf(direction, op.length))
                    val back = add(origin, scaleOf(direction, op.length - AXIS_ARROW_BACK))
                    for (side in 0 until 2) {
                        val offset = scaleOf(perpendicularAxis(direction, side), AXIS_ARROW_SPREAD)
                        appendSegment(
                            result, camera, tip, add(back, offset), op.colors[axis],
                            AXIS_POSITIVE_WIDTH * strokeScale, viewportW, viewportH
                        )
                    }
                }
                // 负半轴：隔段绘制（虚线观感）
                var seg = 0
                while (seg < AXIS_SEGMENTS) {
                    val t0 = op.negativeLength * seg / AXIS_SEGMENTS
                    val t1 = op.negativeLength * (seg + 1) / AXIS_SEGMENTS
                    appendSegment(
                        result, camera, add(origin, scaleOf(direction, -t0)),
                        add(origin, scaleOf(direction, -t1)), op.negativeColors[axis],
                        AXIS_NEGATIVE_WIDTH * strokeScale, viewportW, viewportH
                    )
                    seg += 2
                }
            }
        }
    }

    // 稳定排序：远 -> 近（同深度保持创建顺序）
    return result.sortedByDescending { it.depth }
}

/** 一个顶点到另一个点的距离，供测试/调试使用 */
public fun distance2D(a: Vec2, b: Vec2): Float {
    val dx = b.x - a.x
    val dy = b.y - a.y
    return sqrt(dx * dx + dy * dy)
}
