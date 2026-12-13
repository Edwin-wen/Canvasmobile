/*
 * painter —— 唯一的原生绘制逻辑：scene ops -> SkCanvas。
 *
 * Web 端的 CanvasKitPlayer / Canvas2D 播放器与本文件逐条 op 对齐，新增 op 时必须
 * 两端同时实现。
 */
#ifndef CANVAS_CORE_PAINTER_H
#define CANVAS_CORE_PAINTER_H

#include "camera.h"
#include "camera3d.h"
#include "scene.h"
#include "scene3d.h"

class SkCanvas;

namespace skc {

/**
 * 在 canvas 上播放整份 scene。
 *
 * - 2D op（clear / rect / line）：坐标按逻辑像素绘制，dpr 换算到物理像素后
 *   再叠加 2D 相机（camera2d）；
 * - 3D op（cube / axes）：由 scene3d 投影成屏幕空间图元（物理像素），直接绘制，
 *   不叠加 2D 相机。
 *
 * widthPx / heightPx 是物理像素尺寸，用于 3D 投影的视口与 center。
 */
void Paint(SkCanvas *canvas, const Scene &scene, float dpr, const Camera &camera2d,
           const Camera3D &camera3d, int32_t widthPx, int32_t heightPx);

} // namespace skc

#endif // CANVAS_CORE_PAINTER_H
