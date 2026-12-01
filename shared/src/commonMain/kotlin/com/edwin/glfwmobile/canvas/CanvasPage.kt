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
                backgroundColor(Color.WHITE)
            }
            // 铺满整页的 Skia 画布
            CanvasGLView {
                attr {
                    absolutePositionAllZero()
                    val width = ctx.pagerData.pageViewWidth
                    val height = ctx.pagerData.pageViewHeight
                    size(width, height)
                    // 唯一的绘制意图：原生端由 canvasCore(C++/Skia) 播放，Web 端由 CanvasKit 播放。
                    // 白底 + 居中的 300×300 红色正方形；手势（平移/缩放/双击复位/惯性）是视图状态，
                    // 由各端宿主喂给相机，不改这份 scene。
                    scene(
                        canvasScene {
                            clear(0xFFFFFFFF)
                            rect(
                                (width - SQUARE_SIZE) / 2f,
                                (height - SQUARE_SIZE) / 2f,
                                SQUARE_SIZE,
                                SQUARE_SIZE,
                                0xFFFF0000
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
        /** 正方形边长（逻辑像素 / dp / pt / vp / CSS px） */
        private const val SQUARE_SIZE = 300f
    }
}
