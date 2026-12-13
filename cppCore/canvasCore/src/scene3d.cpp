#include "scene3d.h"

#include <algorithm>
#include <cmath>

namespace skc {
namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
/** 背面剔除的退化阈值：正侧对相机的面按「不可见」处理 */
constexpr float kBackfaceEpsilon = 1e-4f;

Vec3 Rotate(const Vec3 &point, const Camera3D &camera) {
    const float yaw = camera.yawDeg * kDegToRad;
    const float pitch = camera.pitchDeg * kDegToRad;
    const float cosY = std::cos(yaw);
    const float sinY = std::sin(yaw);
    const float cosP = std::cos(pitch);
    const float sinP = std::sin(pitch);

    // ① 绕 Y 旋转
    const float x1 = cosY * point.x - sinY * point.z;
    const float y1 = point.y;
    const float z1 = sinY * point.x + cosY * point.z;

    // ② 绕 X 旋转
    return Vec3{x1, cosP * y1 - sinP * z1, sinP * y1 + cosP * z1};
}

float FocalLength(const Camera3D &camera, float viewportW, float viewportH) {
    const float minSide = std::min(viewportW, viewportH);
    return (minSide / 2.0f) / std::tan(kCamera3DFovDeg * kDegToRad / 2.0f) * camera.zoom;
}

Vec3 Add(const Vec3 &a, const Vec3 &b) {
    return Vec3{a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3 Scale(const Vec3 &value, float factor) {
    return Vec3{value.x * factor, value.y * factor, value.z * factor};
}

/** 与 axis 垂直的两条单位向量（axis 为坐标轴方向，取固定搭配即可） */
Vec3 PerpendicularAxis(const Vec3 &axis, int index) {
    if (std::fabs(axis.x) > 0.5f) {
        // 轴是 X：用 Y / Z
        return index == 0 ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{0.0f, 0.0f, 1.0f};
    }
    if (std::fabs(axis.y) > 0.5f) {
        // 轴是 Y：用 X / Z
        return index == 0 ? Vec3{1.0f, 0.0f, 0.0f} : Vec3{0.0f, 0.0f, 1.0f};
    }
    // 轴是 Z：用 X / Y
    return index == 0 ? Vec3{1.0f, 0.0f, 0.0f} : Vec3{0.0f, 1.0f, 0.0f};
}

/**
 * 投影一条世界坐标线段并追加到列表。
 * 两端点任一在近裁剪面之后则整段丢弃（立方体/坐标轴都在相机前方，不会出现部分裁剪）。
 */
void AppendSegment(Primitives3D *out, const Camera3D &camera, const Vec3 &p0, const Vec3 &p1,
                   Color color, float width, float viewportW, float viewportH) {
    Vec2 a;
    Vec2 b;
    float depthA = 0.0f;
    float depthB = 0.0f;
    if (!Project3D(p0, camera, viewportW, viewportH, &a, &depthA)) {
        return;
    }
    if (!Project3D(p1, camera, viewportW, viewportH, &b, &depthB)) {
        return;
    }
    Primitive item;
    item.type = PrimitiveType::kLine;
    item.points[0] = a;
    item.points[1] = b;
    item.stroke = color;
    item.width = width;
    item.depth = std::max(depthA, depthB);
    out->items.push_back(item);
}

} // namespace

bool Project3D(const Vec3 &point, const Camera3D &camera, float viewportW, float viewportH,
               Vec2 *out, float *depth) {
    const Vec3 rotated = Rotate(point, camera);
    const float w = kCamera3DDistance - rotated.z;
    if (w <= kCamera3DNearPlane) {
        return false;
    }
    const float scale = FocalLength(camera, viewportW, viewportH);
    out->x = viewportW / 2.0f + camera.panX + scale * rotated.x / w;
    out->y = viewportH / 2.0f + camera.panY - scale * rotated.y / w;
    if (depth != nullptr) {
        *depth = w;
    }
    return true;
}

Vec3 CubeFaceNormal(int face) {
    switch (face) {
        case 0:
            return Vec3{1.0f, 0.0f, 0.0f};
        case 1:
            return Vec3{-1.0f, 0.0f, 0.0f};
        case 2:
            return Vec3{0.0f, 1.0f, 0.0f};
        case 3:
            return Vec3{0.0f, -1.0f, 0.0f};
        case 4:
            return Vec3{0.0f, 0.0f, 1.0f};
        default:
            return Vec3{0.0f, 0.0f, -1.0f};
    }
}

void CubeFaceCorners(const Cube &cube, int face, Vec3 out[4]) {
    const float h = cube.size * 0.5f;
    const float cx = cube.x;
    const float cy = cube.y;
    const float cz = cube.z;
    // 每个面从外部看逆时针（右手法则法线朝外）
    switch (face) {
        case 0: // +X
            out[0] = Vec3{cx + h, cy - h, cz + h};
            out[1] = Vec3{cx + h, cy - h, cz - h};
            out[2] = Vec3{cx + h, cy + h, cz - h};
            out[3] = Vec3{cx + h, cy + h, cz + h};
            break;
        case 1: // -X
            out[0] = Vec3{cx - h, cy - h, cz - h};
            out[1] = Vec3{cx - h, cy - h, cz + h};
            out[2] = Vec3{cx - h, cy + h, cz + h};
            out[3] = Vec3{cx - h, cy + h, cz - h};
            break;
        case 2: // +Y
            out[0] = Vec3{cx - h, cy + h, cz + h};
            out[1] = Vec3{cx + h, cy + h, cz + h};
            out[2] = Vec3{cx + h, cy + h, cz - h};
            out[3] = Vec3{cx - h, cy + h, cz - h};
            break;
        case 3: // -Y
            out[0] = Vec3{cx - h, cy - h, cz - h};
            out[1] = Vec3{cx + h, cy - h, cz - h};
            out[2] = Vec3{cx + h, cy - h, cz + h};
            out[3] = Vec3{cx - h, cy - h, cz + h};
            break;
        case 4: // +Z
            out[0] = Vec3{cx - h, cy - h, cz + h};
            out[1] = Vec3{cx + h, cy - h, cz + h};
            out[2] = Vec3{cx + h, cy + h, cz + h};
            out[3] = Vec3{cx - h, cy + h, cz + h};
            break;
        default: // -Z
            out[0] = Vec3{cx - h, cy + h, cz - h};
            out[1] = Vec3{cx + h, cy + h, cz - h};
            out[2] = Vec3{cx + h, cy - h, cz - h};
            out[3] = Vec3{cx - h, cy - h, cz - h};
            break;
    }
}

Primitives3D Build3DPrimitives(const Scene &scene, const Camera3D &camera, float viewportW,
                               float viewportH, float dpr) {
    Primitives3D result;
    if (viewportW <= 0.0f || viewportH <= 0.0f) {
        return result;
    }
    const float scale = dpr <= 0.0f ? 1.0f : dpr;

    for (const Op &op : scene.ops) {
        if (op.type == OpType::kCube) {
            const Vec3 center{op.cube.x, op.cube.y, op.cube.z};
            const Vec3 centerRotated = Rotate(center, camera);
            const Vec3 toCamera{centerRotated.x, centerRotated.y,
                                centerRotated.z - kCamera3DDistance};
            for (int face = 0; face < kCubeFaceCount; ++face) {
                // 背面剔除：法线朝向相机（旋转后相机位于 (0,0,+distance)）。
                // 严格等于 0 是「正侧对相机」的退化面，投影面积为 0，用 eps 一起剔除，
                // 否则浮点误差会让它随机出现或消失（表现为棱上闪一道细边）。
                const Vec3 normal = Rotate(CubeFaceNormal(face), camera);
                const float facing =
                    normal.x * toCamera.x + normal.y * toCamera.y + normal.z * toCamera.z;
                if (facing >= -kBackfaceEpsilon) {
                    continue;
                }
                Vec3 corners[4];
                CubeFaceCorners(op.cube, face, corners);
                Vec2 projected[4];
                float depthSum = 0.0f;
                bool visible = true;
                for (int i = 0; i < 4; ++i) {
                    float depth = 0.0f;
                    if (!Project3D(corners[i], camera, viewportW, viewportH, &projected[i],
                                   &depth)) {
                        visible = false;
                        break;
                    }
                    depthSum += depth;
                }
                if (!visible) {
                    continue;
                }
                Primitive item;
                item.type = PrimitiveType::kQuad;
                for (int i = 0; i < 4; ++i) {
                    item.points[i] = projected[i];
                }
                item.fill = op.cube.colors[face];
                item.stroke = kCubeEdgeColor;
                item.strokeWidth = kCubeEdgeWidth * scale;
                item.depth = depthSum / 4.0f;
                result.items.push_back(item);
            }
        } else if (op.type == OpType::kAxes) {
            const Vec3 origin{op.axes.x, op.axes.y, op.axes.z};
            for (int axis = 0; axis < kAxisCount; ++axis) {
                Vec3 direction{0.0f, 0.0f, 0.0f};
                if (axis == 0) {
                    direction.x = 1.0f;
                } else if (axis == 1) {
                    direction.y = 1.0f;
                } else {
                    direction.z = 1.0f;
                }
                // 正半轴：连续段 + 尖端箭头
                for (int seg = 0; seg < kAxisSegments; ++seg) {
                    const float t0 = op.axes.length * static_cast<float>(seg) / kAxisSegments;
                    const float t1 = op.axes.length * static_cast<float>(seg + 1) / kAxisSegments;
                    AppendSegment(&result, camera, Add(origin, Scale(direction, t0)),
                                  Add(origin, Scale(direction, t1)), op.axes.colors[axis],
                                  kAxisPositiveWidth * scale, viewportW, viewportH);
                }
                {
                    const Vec3 tip = Add(origin, Scale(direction, op.axes.length));
                    const Vec3 back = Add(origin, Scale(direction, op.axes.length - kAxisArrowBack));
                    for (int side = 0; side < 2; ++side) {
                        const Vec3 offset = Scale(PerpendicularAxis(direction, side),
                                                  kAxisArrowSpread);
                        AppendSegment(&result, camera, tip, Add(back, offset),
                                      op.axes.colors[axis], kAxisPositiveWidth * scale, viewportW,
                                      viewportH);
                    }
                }
                // 负半轴：隔段绘制（虚线观感）
                for (int seg = 0; seg < kAxisSegments; seg += 2) {
                    const float t0 =
                        op.axes.negativeLength * static_cast<float>(seg) / kAxisSegments;
                    const float t1 =
                        op.axes.negativeLength * static_cast<float>(seg + 1) / kAxisSegments;
                    AppendSegment(&result, camera, Add(origin, Scale(direction, -t0)),
                                  Add(origin, Scale(direction, -t1)),
                                  op.axes.negativeColors[axis], kAxisNegativeWidth * scale,
                                  viewportW, viewportH);
                }
            }
        }
    }

    // 统一按深度从大到小（远 -> 近）排序：立方体与坐标轴互相穿插时遮挡关系正确
    std::stable_sort(result.items.begin(), result.items.end(),
                     [](const Primitive &a, const Primitive &b) { return a.depth > b.depth; });
    return result;
}

} // namespace skc
