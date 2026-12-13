package com.edwin.glfwmobile.canvas

import com.edwin.glfwmobile.base.BasePager
import com.tencent.kuikly.core.annotations.Page
import com.tencent.kuikly.core.base.Color
import com.tencent.kuikly.core.base.ViewBuilder

@Page("canvas", supportInLocal = true)
internal class CanvasPage : BasePager() {

    override fun body(): ViewBuilder {
        val ctx = this
        return {
            attr {
                backgroundColor(Color(SCENE_BACKGROUND))
            }
            // 铺满整页的 Skia 画布
            CanvasGLView {
                attr {
                    absolutePositionAllZero()
                    val width = ctx.pagerData.pageViewWidth
                    val height = ctx.pagerData.pageViewHeight
                    size(width, height)
                    // 唯一的绘制意图：原生端由 canvasCore(C++/Skia) 播放，Web 端由 CanvasKit / Canvas2D 播放。
                    // 深色底 + 立方体（6 面 6 色）+ 世界坐标轴；相机是视图状态（轨道旋转/缩放/平移），
                    // 由各端宿主喂给 3D 相机，不改这份 scene。
                    scene(
                        canvasScene {
                            clear(SCENE_BACKGROUND)
                            // 世界坐标轴：+X 红 / +Y 绿 / +Z 蓝，负半轴为同色虚线（较暗）
                            axes(
                                x = 0f,
                                y = 0f,
                                z = 0f,
                                length = AXIS_LENGTH,
                                negativeLength = AXIS_NEGATIVE_LENGTH,
                                colors = AXIS_COLORS
                            )
                            // 立方体：面顺序 [+X, -X, +Y, -Y, +Z, -Z]
                            cube(
                                x = 0f,
                                y = 0f,
                                z = 0f,
                                size = CUBE_SIZE,
                                colors = CUBE_COLORS
                            )
                        }
                    )
                    // 绘制后端开关：AUTO 优先 GPU、失败回退 raster
                    backend(CanvasBackend.AUTO)
                }
            }
        }
    }

    companion object {
        /** 深色背景（3D 场景对比度更高，也便于截图取色） */
        private const val SCENE_BACKGROUND = 0xFF101418L

        /** 立方体边长（世界单位）：比轴短，保证三根轴明显伸出立方体 */
        private const val CUBE_SIZE = 1.2f

        /** 正 / 负半轴长度（世界单位）：保证默认视角下轴尖不贴屏幕边缘 */
        private const val AXIS_LENGTH = 1.75f
        private const val AXIS_NEGATIVE_LENGTH = 1.5f

        /**
         * 立方体 6 个面的颜色，顺序固定 [+X, -X, +Y, -Y, +Z, -Z]。
         * 与坐标轴颜色刻意错开（不同的 RGB），截图验证时可以按颜色精确区分面与轴。
         */
        private val CUBE_COLORS = listOf(
            0xFFFF6B6BL, // +X 珊瑚红
            0xFF4D96FFL, // -X 亮蓝
            0xFF6BCB77L, // +Y 草绿
            0xFFFFD93DL, // -Y 柠檬黄
            0xFFB983FFL, // +Z 淡紫
            0xFFFF9F43L // -Z 橙
        )

        /** 世界坐标轴颜色，顺序固定 [+X, +Y, +Z] */
        private val AXIS_COLORS = listOf(
            0xFFFF453AL, // +X 红
            0xFF32D74BL, // +Y 绿
            0xFF0A84FFL // +Z 蓝
        )
    }
}
