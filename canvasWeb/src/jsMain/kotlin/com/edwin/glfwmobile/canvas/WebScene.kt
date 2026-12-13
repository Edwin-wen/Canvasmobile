package com.edwin.glfwmobile.canvas

/**
 * Web 两端（H5 / 小程序）共用的 scene 解析结果。
 *
 * 与原生端 `cppCore/canvasCore/src/scene.cpp` 保持逐条 op 对齐：
 * 同一份 JSON 在原生侧由 Skia 播放，在 Web 侧由 CanvasKit / Canvas2D 播放。
 * 这里只做「读到什么」，不含任何绘制调用。
 */
public sealed interface WebSceneOp {
    data class Clear(val color: Long) : WebSceneOp

    data class Rect(
        val x: Float,
        val y: Float,
        val w: Float,
        val h: Float,
        val color: Long
    ) : WebSceneOp

    data class Line(
        val x1: Float,
        val y1: Float,
        val x2: Float,
        val y2: Float,
        val width: Float,
        val color: Long
    ) : WebSceneOp

    /** 轴对齐立方体：坐标为世界坐标，[colors] 顺序 [+X, -X, +Y, -Y, +Z, -Z] */
    data class Cube(
        val x: Float,
        val y: Float,
        val z: Float,
        val size: Float,
        val colors: List<Long>
    ) : WebSceneOp

    /** 世界坐标轴：[colors] / [negativeColors] 顺序 [+X, +Y, +Z] */
    data class Axes(
        val x: Float,
        val y: Float,
        val z: Float,
        val length: Float,
        val negativeLength: Float,
        val colors: List<Long>,
        val negativeColors: List<Long>
    ) : WebSceneOp
}

/** 场景是否含 3D 图元（宿主据此选择轨道相机） */
public fun List<WebSceneOp>.has3D(): Boolean =
    any { it is WebSceneOp.Cube || it is WebSceneOp.Axes }

/** 解析失败返回 null，调用方保留上一帧 */
public fun parseWebScene(json: String): List<WebSceneOp>? {
    return try {
        val root: dynamic = js("JSON.parse(json)")
        val rawOps: dynamic = root.ops
        if (rawOps == null) {
            return null
        }
        val count = (rawOps.length as Number).toInt()
        val ops = ArrayList<WebSceneOp>(count)
        for (i in 0 until count) {
            val raw: dynamic = rawOps[i]
            // 3D op 不放顶层的单一 color；其余 op 必须有 color
            when (raw.op as String) {
                "cube" -> {
                    val colors = parseWebColorArray(raw.colors) ?: return null
                    if (colors.size != CUBE_FACE_COUNT || (raw.size as Number).toFloat() <= 0f) {
                        return null
                    }
                    ops.add(
                        WebSceneOp.Cube(
                            x = (raw.x as? Number)?.toFloat() ?: 0f,
                            y = (raw.y as? Number)?.toFloat() ?: 0f,
                            z = (raw.z as? Number)?.toFloat() ?: 0f,
                            size = (raw.size as Number).toFloat(),
                            colors = colors
                        )
                    )
                }

                "axes" -> {
                    val colors = parseWebColorArray(raw.colors) ?: return null
                    if (colors.size != AXIS_COUNT) {
                        return null
                    }
                    val rawNegative: dynamic = raw.negativeColors
                    val negativeColors = if (rawNegative == null) {
                        colors.map { (it and 0x00FFFFFFL) or 0x66000000L }
                    } else {
                        parseWebColorArray(rawNegative) ?: return null
                    }
                    if (negativeColors.size != AXIS_COUNT) {
                        return null
                    }
                    val length = (raw.length as? Number)?.toFloat() ?: return null
                    if (length <= 0f) {
                        return null
                    }
                    ops.add(
                        WebSceneOp.Axes(
                            x = (raw.x as? Number)?.toFloat() ?: 0f,
                            y = (raw.y as? Number)?.toFloat() ?: 0f,
                            z = (raw.z as? Number)?.toFloat() ?: 0f,
                            length = length,
                            negativeLength = (raw.negativeLength as? Number)?.toFloat() ?: 0f,
                            colors = colors,
                            negativeColors = negativeColors
                        )
                    )
                }

                else -> {
                    val color = parseWebColor(raw.color as String) ?: return null
                    when (raw.op as String) {
                        "clear" -> ops.add(WebSceneOp.Clear(color))
                        "rect" -> ops.add(
                            WebSceneOp.Rect(
                                x = (raw.x as Number).toFloat(),
                                y = (raw.y as Number).toFloat(),
                                w = (raw.w as Number).toFloat(),
                                h = (raw.h as Number).toFloat(),
                                color = color
                            )
                        )

                        "line" -> ops.add(
                            WebSceneOp.Line(
                                x1 = (raw.x1 as Number).toFloat(),
                                y1 = (raw.y1 as Number).toFloat(),
                                x2 = (raw.x2 as Number).toFloat(),
                                y2 = (raw.y2 as Number).toFloat(),
                                width = (raw.width as Number).toFloat(),
                                color = color
                            )
                        )

                        else -> return null
                    }
                }
            }
        }
        ops
    } catch (e: dynamic) {
        null
    }
}

/** 与 cppCore 的 kCubeFaceCount / kAxisCount 对齐 */
public const val CUBE_FACE_COUNT: Int = 6
public const val AXIS_COUNT: Int = 3

private fun parseWebColorArray(raw: dynamic): List<Long>? {
    if (raw == null) {
        return null
    }
    val length = (raw.length as? Number)?.toInt() ?: return null
    val colors = ArrayList<Long>(length)
    for (i in 0 until length) {
        val text = raw[i] as? String ?: return null
        colors.add(parseWebColor(text) ?: return null)
    }
    return colors
}

/** `#RGB` / `#RRGGBB` / `#AARRGGBB` -> 0xAARRGGBB，与 C++ 侧 ParseColor 一致 */
public fun parseWebColor(text: String): Long? {
    val hex = text.removePrefix("#")
    val normalized = when (hex.length) {
        3 -> "FF" + hex.map { "$it$it" }.joinToString("")
        6 -> "FF$hex"
        8 -> hex
        else -> return null
    }
    return normalized.toLongOrNull(16)
}

/** 0xAARRGGBB -> (r, g, b, a)，分量 0f~1f */
public fun Long.toRgba(): FloatArray {
    val value = this and 0xFFFFFFFFL
    return floatArrayOf(
        ((value shr 16) and 0xFF) / 255f,
        ((value shr 8) and 0xFF) / 255f,
        (value and 0xFF) / 255f,
        ((value shr 24) and 0xFF) / 255f
    )
}

/** 0xAARRGGBB -> "rgba(r, g, b, a)"，用于 Canvas2D / CSS 兜底 */
public fun Long.toCssRgba(): String {
    val rgba = toRgba()
    return "rgba(${(rgba[0] * 255).toInt()}, ${(rgba[1] * 255).toInt()}, " +
        "${(rgba[2] * 255).toInt()}, ${rgba[3]})"
}

/** 取场景里的第一个 clear 颜色，用于 CanvasKit 不可用时的纯色兜底 */
public fun List<WebSceneOp>.firstClearColor(): Long? =
    firstNotNullOfOrNull { op -> (op as? WebSceneOp.Clear)?.color }
