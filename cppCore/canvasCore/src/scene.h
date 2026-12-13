/*
 * scene —— display list 的数据模型与解析。
 *
 * 该模块刻意不依赖 Skia，便于在宿主机上单独编译测试解析逻辑；
 * 绘制语义由 painter / scene3d 负责，两边共享同一份 Op 定义。
 */
#ifndef CANVAS_CORE_SCENE_H
#define CANVAS_CORE_SCENE_H

#include <cstdint>
#include <vector>

namespace skc {

/** 0xAARRGGBB，与 Kuikly / Android 的 Color 顺序一致 */
using Color = uint32_t;

enum class OpType {
    kClear,
    kFillRect,
    kStrokeLine,
    /** 轴对齐立方体：6 个面 6 种颜色（世界坐标） */
    kCube,
    /** 世界坐标轴：+X/+Y/+Z 正半轴 + 负半轴虚线 */
    kAxes,
};

struct Rect {
    float x = 0;
    float y = 0;
    float w = 0;
    float h = 0;
};

struct Line {
    float x1 = 0;
    float y1 = 0;
    float x2 = 0;
    float y2 = 0;
    float width = 1;
};

/** 立方体的面顺序固定：[+X, -X, +Y, -Y, +Z, -Z] */
constexpr int kCubeFaceCount = 6;

struct Cube {
    float x = 0;
    float y = 0;
    float z = 0;
    float size = 1;
    Color colors[kCubeFaceCount] = {0xFFFF3B30u, 0xFF0A84FFu, 0xFF30D158u,
                                    0xFFFFD60Au, 0xFFBF5AF2u, 0xFFFF9F0Au};
};

/** 三根轴顺序固定：[+X, +Y, +Z] */
constexpr int kAxisCount = 3;

struct Axes {
    float x = 0;
    float y = 0;
    float z = 0;
    float length = 1;
    float negativeLength = 0;
    Color colors[kAxisCount] = {0xFFFF453Au, 0xFF32D74Bu, 0xFF0A84FFu};
    Color negativeColors[kAxisCount] = {0x66FF453Au, 0x6632D74Bu, 0x660A84FFu};
};

/** 一条绘制指令；只有与 type 对应的字段有意义 */
struct Op {
    OpType type = OpType::kClear;
    Color color = 0xFFFF0000;
    Rect rect;
    Line line;
    Cube cube;
    Axes axes;
};

struct Scene {
    std::vector<Op> ops;

    bool empty() const { return ops.empty(); }
    void clear() { ops.clear(); }

    /** 是否含 3D 图元（宿主据此把触摸路由给 3D 轨道相机） */
    bool has3D() const {
        for (const Op &op : ops) {
            if (op.type == OpType::kCube || op.type == OpType::kAxes) {
                return true;
            }
        }
        return false;
    }
};

/**
 * 解析 `#RGB` / `#RRGGBB` / `#AARRGGBB`（也接受不带 # 的形式）。
 * 失败返回 false 且不写 out。
 */
bool ParseColor(const char *text, size_t length, Color *out);

/**
 * 解析场景 JSON：
 *   {"ops":[{"op":"clear","color":"#FFFF0000"},
 *           {"op":"rect","x":0,"y":0,"w":10,"h":10,"color":"#FF00FF00"},
 *           {"op":"line","x1":0,"y1":0,"x2":10,"y2":10,"width":2,"color":"#FF0000FF"},
 *           {"op":"cube","x":0,"y":0,"z":0,"size":2,
 *            "colors":["#F00","#0F0","#00F","#FF0","#F0F","#0FF"]},
 *           {"op":"axes","x":0,"y":0,"z":0,"length":1.7,"negativeLength":1.2,
 *            "colors":["#F00","#0F0","#00F"]}]}
 *
 * 整份 JSON 必须完全合法才生效：任意一条 op 非法则返回 false，out 保持原样，
 * 对应「解析失败保留上一帧」的语义。
 */
bool ParseScene(const char *json, Scene *out);

/** 供错误信息使用：把最后一个非法 op 的名字写进 name（失败时为空） */
const char *LastSceneError();

} // namespace skc

#endif // CANVAS_CORE_SCENE_H
