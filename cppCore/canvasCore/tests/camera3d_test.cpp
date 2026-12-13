/*
 * camera3d / 轨道手势单测（不依赖 Skia，可直接用 clang++ 编译运行）：
 *   clang++ -std=c++17 -IcppCore/canvasCore/src \
 *       cppCore/canvasCore/tests/camera3d_test.cpp cppCore/canvasCore/src/camera3d.cpp \
 *       -o /tmp/camera3d_test && /tmp/camera3d_test
 *
 * 向量与 docs/plan/3D画布与轨道相机方案.md 第 4 节一致；
 * Web 端 canvasWeb/.../OrbitCamera.kt 必须得到相同结果。
 */
#include <cmath>
#include <cstdio>
#include <vector>

#include "camera3d.h"

namespace {

int g_failed = 0;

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

struct Touch {
    int32_t id;
    float x;
    float y;
};

void Feed(skc::OrbitGestureCamera &camera,
          skc::TouchPhase3D phase,
          int64_t timestamp,
          std::vector<Touch> touches) {
    std::vector<skc::TouchPoint3D> points(touches.size());
    for (size_t i = 0; i < touches.size(); ++i) {
        points[i] = skc::TouchPoint3D{touches[i].id, touches[i].x, touches[i].y};
    }
    camera.OnTouch(phase, timestamp, points.data(), static_cast<int32_t>(points.size()));
}

void ExpectCamera(const skc::OrbitGestureCamera &camera, float yaw, float pitch, float zoom,
                  float pan_x, float pan_y, const char *message) {
    ExpectNear(camera.camera().yawDeg, yaw, 0.05f, message);
    ExpectNear(camera.camera().pitchDeg, pitch, 0.05f, message);
    ExpectNear(camera.camera().zoom, zoom, 1e-4f, message);
    ExpectNear(camera.camera().panX, pan_x, 0.05f, message);
    ExpectNear(camera.camera().panY, pan_y, 0.05f, message);
}

/** G0：默认相机 = 规范里的初始视角 */
void TestDefaultCamera() {
    skc::OrbitGestureCamera camera;
    ExpectCamera(camera, 35.0f, 25.0f, 1.0f, 0.0f, 0.0f, "G0 default camera");
}

/** G1：单指水平拖 +100px → yaw 减少 40°，pitch 不变 */
void TestOrbitYaw() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 100, 100}});
    Feed(camera, skc::TouchPhase3D::kMove, 16, {{1, 200, 100}});
    ExpectCamera(camera, -5.0f, 25.0f, 1.0f, 0.0f, 0.0f, "G1 orbit yaw");
    Expect(!camera.IsAnimating(), "G1 no animation while finger down");
}

/** G2：单指竖直拖 +100px → pitch 增加 40° */
void TestOrbitPitch() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 100, 100}});
    Feed(camera, skc::TouchPhase3D::kMove, 16, {{1, 100, 200}});
    ExpectCamera(camera, 35.0f, 65.0f, 1.0f, 0.0f, 0.0f, "G2 orbit pitch");
}

/** G3：俯仰夹紧 [-89, 89] */
void TestPitchClamp() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 0, 0}});
    Feed(camera, skc::TouchPhase3D::kMove, 16, {{1, 0, 400}});
    ExpectCamera(camera, 35.0f, 89.0f, 1.0f, 0.0f, 0.0f, "G3 pitch clamp up");
    Feed(camera, skc::TouchPhase3D::kMove, 32, {{1, 0, -2000}});
    ExpectCamera(camera, 35.0f, -89.0f, 1.0f, 0.0f, 0.0f, "G3 pitch clamp down");
}

/** G4：两指对称张开 ×2 → zoom=2，质心不动则 pan 不变 */
void TestPinchZoom() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 100, 300}, {2, 300, 300}});
    Feed(camera, skc::TouchPhase3D::kMove, 16, {{1, 0, 300}, {2, 400, 300}});
    ExpectCamera(camera, 35.0f, 25.0f, 2.0f, 0.0f, 0.0f, "G4 pinch zoom x2");
}

/** G5：双指同向平移 (+80,+60) → pan 跟手，zoom 不变 */
void TestTwoFingerPan() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 100, 300}, {2, 300, 300}});
    Feed(camera, skc::TouchPhase3D::kMove, 16, {{1, 180, 360}, {2, 380, 360}});
    ExpectCamera(camera, 35.0f, 25.0f, 1.0f, 80.0f, 60.0f, "G5 two finger pan");
}

/** G6：连续张开夹紧在 4x */
void TestZoomClamp() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 100, 300}, {2, 300, 300}});
    Feed(camera, skc::TouchPhase3D::kMove, 16, {{1, 0, 300}, {2, 400, 300}});   // 2x
    Feed(camera, skc::TouchPhase3D::kMove, 32, {{1, -200, 300}, {2, 600, 300}}); // 4x
    Feed(camera, skc::TouchPhase3D::kMove, 48, {{1, -600, 300}, {2, 1000, 300}}); // 夹紧
    ExpectCamera(camera, 35.0f, 25.0f, 4.0f, 0.0f, 0.0f, "G6 zoom clamp at 4x");
    Feed(camera, skc::TouchPhase3D::kMove, 64, {{1, -1000, 300}, {2, 1400, 300}});
    ExpectCamera(camera, 35.0f, 25.0f, 4.0f, 0.0f, 0.0f, "G6 no drift after clamp");
}

/** G7：抬指后单指继续拖，基准重取（不跳变） */
void TestPointerCountChange() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 100, 100}, {2, 300, 100}});
    Feed(camera, skc::TouchPhase3D::kEnd, 16, {{1, 100, 100}});
    ExpectCamera(camera, 35.0f, 25.0f, 1.0f, 0.0f, 0.0f, "G7 rebase keeps camera");
    Feed(camera, skc::TouchPhase3D::kMove, 32, {{1, 200, 100}});
    ExpectCamera(camera, -5.0f, 25.0f, 1.0f, 0.0f, 0.0f, "G7 orbit after rebase");
}

/** G8：双击复位 */
void TestDoubleTapReset() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 0, 0}});
    Feed(camera, skc::TouchPhase3D::kMove, 16, {{1, 100, 100}});
    Feed(camera, skc::TouchPhase3D::kEnd, 32, {});
    camera.Advance(0.016f);
    Expect(std::fabs(camera.camera().yawDeg - 35.0f) > 10.0f, "G8 precondition: orbited");

    Feed(camera, skc::TouchPhase3D::kBegin, 1000, {{1, 200, 200}});
    Feed(camera, skc::TouchPhase3D::kEnd, 1050, {});
    Feed(camera, skc::TouchPhase3D::kBegin, 1200, {{1, 205, 205}});
    Feed(camera, skc::TouchPhase3D::kEnd, 1250, {});
    ExpectCamera(camera, 35.0f, 25.0f, 1.0f, 0.0f, 0.0f, "G8 double tap resets camera");
    Expect(!camera.IsAnimating(), "G8 double tap stops animation");
}

/** G9：慢速双击不复位 */
void TestDoubleTapTooSlow() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 0, 0}});
    Feed(camera, skc::TouchPhase3D::kMove, 16, {{1, 100, 0}});
    Feed(camera, skc::TouchPhase3D::kEnd, 32, {});
    const float yaw = camera.camera().yawDeg;
    Feed(camera, skc::TouchPhase3D::kBegin, 1000, {{1, 200, 200}});
    Feed(camera, skc::TouchPhase3D::kEnd, 1050, {});
    Feed(camera, skc::TouchPhase3D::kBegin, 2000, {{1, 200, 200}});
    Feed(camera, skc::TouchPhase3D::kEnd, 2050, {});
    ExpectNear(camera.camera().yawDeg, yaw, 0.05f, "G9 slow double tap does nothing");
}

/** G10：快速拖后抬手 → yaw 继续变化并最终停止 */
void TestFling() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 0, 0}});
    Feed(camera, skc::TouchPhase3D::kMove, 50, {{1, 50, 0}});
    Feed(camera, skc::TouchPhase3D::kMove, 100, {{1, 100, 0}});
    Feed(camera, skc::TouchPhase3D::kEnd, 110, {});
    Expect(camera.IsAnimating(), "G10 fling starts after fast release");
    const float before = camera.camera().yawDeg;
    int frames = 0;
    while (camera.Advance(1.0f / 60.0f) && frames < 600) {
        ++frames;
    }
    Expect(camera.camera().yawDeg < before - 5.0f, "G10 fling keeps rotating");
    Expect(!camera.IsAnimating(), "G10 fling stops eventually");
    Expect(frames > 3, "G10 fling lasts more than a few frames");
}

/** G11：双指快速拖后抬手 → pan 继续变化（惯性作用在平移上） */
void TestPanFling() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 100, 100}, {2, 300, 100}});
    Feed(camera, skc::TouchPhase3D::kMove, 50, {{1, 150, 100}, {2, 350, 100}});
    Feed(camera, skc::TouchPhase3D::kMove, 100, {{1, 200, 100}, {2, 400, 100}});
    Feed(camera, skc::TouchPhase3D::kEnd, 110, {});
    Expect(camera.IsAnimating(), "G11 pan fling starts");
    const float before = camera.camera().panX;
    int frames = 0;
    while (camera.Advance(1.0f / 60.0f) && frames < 600) {
        ++frames;
    }
    Expect(camera.camera().panX > before + 5.0f, "G11 fling keeps panning");
    ExpectNear(camera.camera().yawDeg, 35.0f, 0.05f, "G11 pan fling keeps yaw");
    ExpectNear(camera.camera().zoom, 1.0f, 1e-4f, "G11 pan fling keeps zoom");
}

/** G12：停住后再抬手不滑 */
void TestSlowReleaseDoesNotFling() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 0, 0}});
    Feed(camera, skc::TouchPhase3D::kMove, 100, {{1, 100, 0}});
    Feed(camera, skc::TouchPhase3D::kEnd, 1000, {});
    Expect(!camera.IsAnimating(), "G12 hold then release does not fling");
}

/** G13：CANCEL 后重新按下，基准从新手指重新建立 */
void TestCancel() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 0, 0}});
    Feed(camera, skc::TouchPhase3D::kMove, 16, {{1, 40, 0}});
    Feed(camera, skc::TouchPhase3D::kCancel, 32, {});
    ExpectCamera(camera, 19.0f, 25.0f, 1.0f, 0.0f, 0.0f, "G13 cancel keeps camera");
    Feed(camera, skc::TouchPhase3D::kBegin, 48, {{2, 10, 10}});
    Feed(camera, skc::TouchPhase3D::kMove, 64, {{2, 20, 10}});
    ExpectCamera(camera, 15.0f, 25.0f, 1.0f, 0.0f, 0.0f, "G13 new gesture rebases");
}

/** G14：新手势按下立刻打断惯性 */
void TestNewTouchStopsFling() {
    skc::OrbitGestureCamera camera;
    Feed(camera, skc::TouchPhase3D::kBegin, 0, {{1, 0, 0}});
    Feed(camera, skc::TouchPhase3D::kMove, 50, {{1, 50, 0}});
    Feed(camera, skc::TouchPhase3D::kMove, 100, {{1, 100, 0}});
    Feed(camera, skc::TouchPhase3D::kEnd, 110, {});
    Expect(camera.IsAnimating(), "G14 fling started");
    Feed(camera, skc::TouchPhase3D::kBegin, 120, {{1, 300, 300}});
    Expect(!camera.IsAnimating(), "G14 touch down stops fling");
}

} // namespace

int main() {
    TestDefaultCamera();
    TestOrbitYaw();
    TestOrbitPitch();
    TestPitchClamp();
    TestPinchZoom();
    TestTwoFingerPan();
    TestZoomClamp();
    TestPointerCountChange();
    TestDoubleTapReset();
    TestDoubleTapTooSlow();
    TestFling();
    TestPanFling();
    TestSlowReleaseDoesNotFling();
    TestCancel();
    TestNewTouchStopsFling();

    if (g_failed == 0) {
        std::printf("camera3d_test: all passed\n");
        return 0;
    }
    std::printf("camera3d_test: %d failure(s)\n", g_failed);
    return 1;
}
