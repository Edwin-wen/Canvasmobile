#include "painter.h"

#include <skia/core/SkCanvas.h>
#include <skia/core/SkColor.h>
#include <skia/core/SkPaint.h>
#include <skia/core/SkPath.h>
#include <skia/core/SkRect.h>

namespace skc {

namespace {

/** 3D 图元已经投影到物理像素，直接按屏幕坐标绘制（不再叠加 dpr / 2D 相机） */
void Paint3D(SkCanvas *canvas, const Scene &scene, const Camera3D &camera, float dpr,
             int32_t widthPx, int32_t heightPx) {
    if (!scene.has3D() || widthPx <= 0 || heightPx <= 0) {
        return;
    }
    const Primitives3D primitives = Build3DPrimitives(
        scene, camera, static_cast<float>(widthPx), static_cast<float>(heightPx), dpr);
    if (primitives.items.empty()) {
        return;
    }

    SkPaint paint;
    paint.setAntiAlias(true);
    for (const Primitive &item : primitives.items) {
        if (item.type == PrimitiveType::kQuad) {
            SkPath path;
            path.moveTo(item.points[0].x, item.points[0].y);
            path.lineTo(item.points[1].x, item.points[1].y);
            path.lineTo(item.points[2].x, item.points[2].y);
            path.lineTo(item.points[3].x, item.points[3].y);
            path.close();
            paint.setStyle(SkPaint::kFill_Style);
            paint.setColor(item.fill);
            canvas->drawPath(path, paint);
            if (item.strokeWidth > 0.0f) {
                paint.setStyle(SkPaint::kStroke_Style);
                paint.setColor(item.stroke);
                paint.setStrokeWidth(item.strokeWidth);
                paint.setStrokeJoin(SkPaint::kRound_Join);
                canvas->drawPath(path, paint);
            }
        } else {
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setColor(item.stroke);
            paint.setStrokeWidth(item.width);
            paint.setStrokeCap(SkPaint::kButt_Cap);
            canvas->drawLine(item.points[0].x, item.points[0].y, item.points[1].x,
                             item.points[1].y, paint);
        }
    }
}

} // namespace

void Paint(SkCanvas *canvas, const Scene &scene, float dpr, const Camera &camera2d,
           const Camera3D &camera3d, int32_t widthPx, int32_t heightPx) {
    if (canvas == nullptr) {
        return;
    }

    // ---- 2D 通道：逻辑像素 + dpr + 2D 相机 ----
    canvas->save();
    canvas->scale(dpr, dpr);
    canvas->translate(camera2d.offsetX, camera2d.offsetY);
    canvas->scale(camera2d.scale, camera2d.scale);

    SkPaint paint;
    paint.setAntiAlias(true);

    for (const Op &op : scene.ops) {
        switch (op.type) {
            case OpType::kClear:
                // clear 不受当前矩阵影响，始终覆盖整块 surface
                canvas->clear(op.color);
                break;
            case OpType::kFillRect:
                paint.setStyle(SkPaint::kFill_Style);
                paint.setColor(op.color);
                canvas->drawRect(SkRect::MakeXYWH(op.rect.x, op.rect.y, op.rect.w, op.rect.h),
                                 paint);
                break;
            case OpType::kStrokeLine:
                paint.setStyle(SkPaint::kStroke_Style);
                paint.setColor(op.color);
                paint.setStrokeWidth(op.line.width);
                paint.setStrokeCap(SkPaint::kRound_Cap);
                canvas->drawLine(op.line.x1, op.line.y1, op.line.x2, op.line.y2, paint);
                break;
            case OpType::kCube:
            case OpType::kAxes:
                // 3D 图元统一在 2D 通道之后、按物理像素绘制（见 Paint3D）
                break;
        }
    }
    canvas->restore();

    // ---- 3D 通道：投影后直绘（物理像素） ----
    Paint3D(canvas, scene, camera3d, dpr, widthPx, heightPx);
}

} // namespace skc
