/*
 * scene3d —— 把 3D op（cube / axes）投影成屏幕空间图元。
 *
 * 不依赖 Skia：只做「世界坐标 -> 屏幕坐标 + 背面剔除 + 深度排序」，
 * 输出一个有序的图元列表（quad / line 交错），交给 painter / CanvasKit / Canvas2D
 * 按顺序直接绘制。
 *
 * 规范见 `docs/plan/3D画布与轨道相机方案.md` 第 3 节，
 * Web 端 `canvasWeb/.../Scene3D.kt` 必须逐行对齐。
 */
#ifndef CANVAS_CORE_SCENE3D_H
#define CANVAS_CORE_SCENE3D_H

#include <cstdint>
#include <vector>

#include "camera3d.h"
#include "scene.h"

namespace skc {

/** 世界坐标点 */
struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

/** 屏幕坐标点（物理像素） */
struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

enum class PrimitiveType {
    kQuad = 0,
    kLine = 1,
};

/**
 * 一个屏幕空间图元。
 * quad 用 points[0..3]（闭合路径）；line 用 points[0..1]。
 */
struct Primitive {
    PrimitiveType type = PrimitiveType::kQuad;
    Vec2 points[4];
    Color fill = 0;
    Color stroke = 0;
    float strokeWidth = 0.0f;
    float width = 1.0f;
    float depth = 0.0f;
};

/** 投影结果：按 depth 从大到小（远 -> 近）排好序，调用方按序绘制即可 */
struct Primitives3D {
    std::vector<Primitive> items;
};

// ---- 相机常量（与 camera3d.h / Web 端对齐） ----
constexpr float kCamera3DDistance = 5.0f;
constexpr float kCamera3DFovDeg = 45.0f;
constexpr float kCamera3DNearPlane = 0.1f;
/** 坐标轴每根半轴切成多少段（负半轴隔段绘制成虚线） */
constexpr int kAxisSegments = 8;
/** 正半轴箭头：尖端回退长度与横向偏移（世界单位） */
constexpr float kAxisArrowBack = 0.14f;
constexpr float kAxisArrowSpread = 0.08f;
/** 立方体面描边（深色，勾出棱边） */
constexpr Color kCubeEdgeColor = 0xFF05070Au;
constexpr float kCubeEdgeWidth = 1.5f;
/** 正 / 负半轴线宽（逻辑像素，绘制前乘 dpr） */
constexpr float kAxisPositiveWidth = 2.0f;
constexpr float kAxisNegativeWidth = 1.2f;

/**
 * 透视投影。返回 false 表示该点在近裁剪面之后，调用方应丢弃整个图元。
 * viewportW/H 为物理像素尺寸（与 dpr 口径一致）。
 */
bool Project3D(const Vec3 &point, const Camera3D &camera, float viewportW, float viewportH,
               Vec2 *out, float *depth);

/** 立方体 6 个面的顶点（世界坐标，从外部看逆时针），顺序 [+X, -X, +Y, -Y, +Z, -Z] */
void CubeFaceCorners(const Cube &cube, int face, Vec3 out[4]);

/** 立方体 6 个面的外法线，顺序同上 */
Vec3 CubeFaceNormal(int face);

/**
 * 把场景里的所有 3D op 投影成图元。
 * viewportW/H 为物理像素尺寸；dpr 用于把描边宽度换算到物理像素。
 */
Primitives3D Build3DPrimitives(const Scene &scene, const Camera3D &camera, float viewportW,
                               float viewportH, float dpr);

} // namespace skc

#endif // CANVAS_CORE_SCENE3D_H
