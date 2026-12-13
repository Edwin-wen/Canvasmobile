/*
 * scene3d / 投影单测（不依赖 Skia，可直接用 clang++ 编译运行）：
 *   clang++ -std=c++17 -IcppCore/canvasCore/src \
 *       cppCore/canvasCore/tests/scene3d_test.cpp \
 *       cppCore/canvasCore/src/scene3d.cpp cppCore/canvasCore/src/camera3d.cpp \
 *       -o /tmp/scene3d_test && /tmp/scene3d_test
 *
 * 向量与 docs/plan/3D画布与轨道相机方案.md 第 3 节一致；
 * Web 端 canvasWeb/.../Scene3D.kt 必须得到相同结果。
 */
#include <cmath>
#include <cstdio>
#include <set>
#include <vector>

#include "camera3d.h"
#include "scene3d.h"

namespace {

int g_failed = 0;
constexpr float kPi = 3.14159265358979323846f;

void Expect(bool condition, const char *message) {
    if (!condition) {
        std::printf("FAIL: %s\n", message);
        ++g_failed;
    }
}

void ExpectNear(float actual, float expected, float tolerance, const char *message) {
    if (std::fabs(actual - expected) > tolerance) {
        std::printf("FAIL: %s (actual=%f expected=%f)\n", message, actual, expected);
        ++g_failed;
    }
}

skc::Camera3D MakeCamera(float yaw, float pitch, float zoom) {
    skc::Camera3D camera;
    camera.yawDeg = yaw;
    camera.pitchDeg = pitch;
    camera.zoom = zoom;
    return camera;
}

skc::Scene MakeScene() {
    skc::Scene scene;
    skc::Op clear;
    clear.type = skc::OpType::kClear;
    clear.color = 0xFF101418u;
    scene.ops.push_back(clear);

    skc::Op cube;
    cube.type = skc::OpType::kCube;
    cube.cube.size = 2.0f;
    const skc::Color colors[6] = {0xFF000001u, 0xFF000002u, 0xFF000003u,
                                 0xFF000004u, 0xFF000005u, 0xFF000006u};
    for (int i = 0; i < 6; ++i) {
        cube.cube.colors[i] = colors[i];
    }
    scene.ops.push_back(cube);
    return scene;
}

/** 返回可见面的颜色集合 */
std::set<uint32_t> VisibleFaceColors(const skc::Scene &scene, const skc::Camera3D &camera) {
    const skc::Primitives3D primitives = skc::Build3DPrimitives(scene, camera, 1000.0f, 1000.0f, 1.0f);
    std::set<uint32_t> colors;
    for (const skc::Primitive &item : primitives.items) {
        if (item.type == skc::PrimitiveType::kQuad) {
            colors.insert(item.fill);
        }
    }
    return colors;
}

/** P1：默认视角可见 +X/+Y/+Z；yaw=0 时只见 +Z；yaw=180 时只见 -Z */
void TestBackfaceCulling() {
    const skc::Scene scene = MakeScene();
    const std::set<uint32_t> default_view = VisibleFaceColors(scene, MakeCamera(35, 25, 1));
    Expect(default_view == std::set<uint32_t>({0xFF000001u, 0xFF000003u, 0xFF000005u}),
           "P1 default view shows +X/+Y/+Z");

    const std::set<uint32_t> front = VisibleFaceColors(scene, MakeCamera(0, 0, 1));
    Expect(front == std::set<uint32_t>({0xFF000005u}), "P1 yaw=0 shows +Z only");

    const std::set<uint32_t> back = VisibleFaceColors(scene, MakeCamera(180, 0, 1));
    Expect(back == std::set<uint32_t>({0xFF000006u}), "P1 yaw=180 shows -Z only");

    const std::set<uint32_t> right = VisibleFaceColors(scene, MakeCamera(90, 0, 1));
    Expect(right == std::set<uint32_t>({0xFF000001u}), "P1 yaw=90 shows +X only");

    // 绕 Y 转一圈只能看到 4 个侧面（+Y/-Y 在这个俯仰角下是边缘朝向相机）；
    // 加上俯视/仰视才能覆盖 6 个面。这里逐个面验证「存在某个视角能看到它」。
    const uint32_t all_faces[6] = {0xFF000001u, 0xFF000002u, 0xFF000003u,
                                   0xFF000004u, 0xFF000005u, 0xFF000006u};
    for (const uint32_t color : all_faces) {
        bool visible_somewhere = false;
        for (int yaw = 0; yaw < 360 && !visible_somewhere; yaw += 30) {
            for (int pitch = -89; pitch <= 89 && !visible_somewhere; pitch += 30) {
                const std::set<uint32_t> step =
                    VisibleFaceColors(scene, MakeCamera((float)yaw, (float)pitch, 1));
                visible_somewhere = step.count(color) > 0;
            }
        }
        Expect(visible_somewhere, "P1 every face is visible from some camera angle");
    }
}

/** P2：yaw=0,pitch=0 时原点投影到画布中心；(1,0,0) 在中心右侧 focal/distance */
void TestProjectionCenter() {
    const skc::Camera3D camera = MakeCamera(0, 0, 1);
    const float width = 800.0f;
    const float height = 600.0f;
    skc::Vec2 center;
    float depth = 0.0f;
    Expect(skc::Project3D(skc::Vec3{0, 0, 0}, camera, width, height, &center, &depth),
           "P2 origin is visible");
    ExpectNear(center.x, width / 2.0f, 1e-3f, "P2 origin projects to center x");
    ExpectNear(center.y, height / 2.0f, 1e-3f, "P2 origin projects to center y");
    ExpectNear(depth, skc::kCamera3DDistance, 1e-3f, "P2 origin depth = camera distance");

    skc::Vec2 right;
    Expect(skc::Project3D(skc::Vec3{1, 0, 0}, camera, width, height, &right, nullptr),
           "P2 +X is visible");
    const float focal =
        (height / 2.0f) / std::tan(skc::kCamera3DFovDeg * kPi / 360.0f) * camera.zoom;
    ExpectNear(right.x - width / 2.0f, focal / skc::kCamera3DDistance, 1e-2f,
               "P2 +X offset = focal / distance");
    ExpectNear(right.y, height / 2.0f, 1e-3f, "P2 +X keeps y");

    // 屏幕 Y 向下：世界 +Y 投影到中心上方
    skc::Vec2 up;
    Expect(skc::Project3D(skc::Vec3{0, 1, 0}, camera, width, height, &up, nullptr),
           "P2 +Y is visible");
    Expect(up.y < height / 2.0f, "P2 +Y projects above center");
}

/** P3：zoom 与 pan 的作用 */
void TestZoomAndPan() {
    const skc::Vec3 point{1, 0, 0};
    const float width = 800.0f;
    const float height = 600.0f;
    skc::Vec2 once;
    skc::Vec2 twice;
    skc::Project3D(point, MakeCamera(0, 0, 1), width, height, &once, nullptr);
    skc::Project3D(point, MakeCamera(0, 0, 2), width, height, &twice, nullptr);
    const float offset_once = once.x - width / 2.0f;
    const float offset_twice = twice.x - width / 2.0f;
    ExpectNear(offset_twice, offset_once * 2.0f, 1e-2f, "P3 zoom=2 doubles the offset");

    skc::Camera3D panned = MakeCamera(0, 0, 1);
    panned.panX = 80.0f;
    panned.panY = -60.0f;
    skc::Vec2 panned_result;
    skc::Project3D(point, panned, width, height, &panned_result, nullptr);
    ExpectNear(panned_result.x - once.x, 80.0f, 1e-3f, "P3 panX shifts by panX");
    ExpectNear(panned_result.y - once.y, -60.0f, 1e-3f, "P3 panY shifts screen y");
}

/** P4：近裁剪面之后的点不可见 */
void TestNearPlane() {
    // 相机在 +5，pitch=0：z 接近 5 的点在近裁剪面之后
    skc::Vec2 out;
    Expect(!skc::Project3D(skc::Vec3{0, 0, 4.95f}, MakeCamera(0, 0, 1), 800, 600, &out, nullptr),
           "P4 point behind near plane is culled");
    Expect(skc::Project3D(skc::Vec3{0, 0, 4.0f}, MakeCamera(0, 0, 1), 800, 600, &out, nullptr),
           "P4 point in front of near plane is visible");
}

/** P5：深度排序 = 远 -> 近 */
void TestDepthOrder() {
    const skc::Camera3D camera = MakeCamera(0, 0, 1);
    const skc::Primitives3D primitives =
        skc::Build3DPrimitives(MakeScene(), camera, 1000.0f, 1000.0f, 1.0f);
    Expect(!primitives.items.empty(), "P5 primitives are produced");
    for (size_t i = 1; i < primitives.items.size(); ++i) {
        Expect(primitives.items[i - 1].depth >= primitives.items[i].depth,
               "P5 primitives sorted far to near");
    }
    // yaw=0,pitch=0 只见 +Z 面，它应晚于（更近于）其余图元绘制
    Expect(primitives.items.back().type == skc::PrimitiveType::kQuad,
           "P5 nearest primitive is the +Z face");
}

/** P6：坐标轴的段数与箭头 */
void TestAxesPrimitives() {
    skc::Scene scene;
    skc::Op clear;
    clear.type = skc::OpType::kClear;
    scene.ops.push_back(clear);
    skc::Op axes;
    axes.type = skc::OpType::kAxes;
    axes.axes.length = 1.7f;
    axes.axes.negativeLength = 1.2f;
    scene.ops.push_back(axes);

    const skc::Primitives3D primitives =
        skc::Build3DPrimitives(scene, MakeCamera(35, 25, 1), 1000.0f, 1000.0f, 1.0f);
    size_t lines = 0;
    for (const skc::Primitive &item : primitives.items) {
        if (item.type == skc::PrimitiveType::kLine) {
            ++lines;
        }
    }
    // 每轴：8 段正半轴 + 2 条箭头 + 4 段负半轴虚线 = 14
    Expect(lines == 14u * 3u, "P6 axes produce 14 lines per axis");
}

/** P7：空 scene / 无 3D op 时无图元 */
void TestNoPrimitivesFor2D() {
    skc::Scene scene;
    skc::Op clear;
    clear.type = skc::OpType::kClear;
    scene.ops.push_back(clear);
    const skc::Primitives3D primitives =
        skc::Build3DPrimitives(scene, MakeCamera(35, 25, 1), 1000.0f, 1000.0f, 1.0f);
    Expect(primitives.items.empty(), "P7 2D-only scene yields no 3D primitives");
    Expect(!scene.has3D(), "P7 2D-only scene reports has3D=false");
}

/** P8：立方体六个面顶点顺序（外法线朝外，逆时针） */
void TestCubeCorners() {
    skc::Cube cube;
    cube.size = 2.0f;
    for (int face = 0; face < skc::kCubeFaceCount; ++face) {
        skc::Vec3 corners[4];
        skc::CubeFaceCorners(cube, face, corners);
        const skc::Vec3 normal = skc::CubeFaceNormal(face);
        // (v1-v0) x (v2-v0) 与法线同向
        const skc::Vec3 a{corners[1].x - corners[0].x, corners[1].y - corners[0].y,
                          corners[1].z - corners[0].z};
        const skc::Vec3 b{corners[2].x - corners[0].x, corners[2].y - corners[0].y,
                          corners[2].z - corners[0].z};
        const float nx = a.y * b.z - a.z * b.y;
        const float ny = a.z * b.x - a.x * b.z;
        const float nz = a.x * b.y - a.y * b.x;
        const float dot = nx * normal.x + ny * normal.y + nz * normal.z;
        Expect(dot > 0.0f, "P8 cube face winding matches outward normal");
    }
}

} // namespace

int main() {
    TestBackfaceCulling();
    TestProjectionCenter();
    TestZoomAndPan();
    TestNearPlane();
    TestDepthOrder();
    TestAxesPrimitives();
    TestNoPrimitivesFor2D();
    TestCubeCorners();

    if (g_failed == 0) {
        std::printf("scene3d_test: all passed\n");
        return 0;
    }
    std::printf("scene3d_test: %d failure(s)\n", g_failed);
    return 1;
}
