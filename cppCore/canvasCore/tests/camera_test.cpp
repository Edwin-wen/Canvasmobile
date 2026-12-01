/*
 * camera / 手势单测（不依赖 Skia，可直接用 clang++ 编译运行）：
 *   clang++ -std=c++17 -IcppCore/canvasCore/src \
 *       cppCore/canvasCore/tests/camera_test.cpp cppCore/canvasCore/src/camera.cpp \
 *       -o /tmp/camera_test && /tmp/camera_test
 *
 * 向量与 docs/plan/手势接入与相机变换方案.md 第 4.3 节一致；
 * Web 端 canvasWeb/.../CanvasCamera.kt 必须得到相同结果。
 */
#include <cmath>
#include <cstdio>
#include <vector>

#include "camera.h"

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

void Feed(skc::GestureCamera &camera,
          skc::TouchPhase phase,
          int64_t timestamp,
          std::vector<Touch> touches) {
    std::vector<skc::TouchPoint> points(touches.size());
    for (size_t i = 0; i < touches.size(); ++i) {
        points[i] = skc::TouchPoint{touches[i].id, touches[i].x, touches[i].y};
    }
    camera.OnTouch(phase, timestamp, points.data(), static_cast<int32_t>(points.size()));
}

void ExpectCamera(const skc::GestureCamera &camera,
                  float scale,
                  float offset_x,
                  float offset_y,
                  const char *message) {
    ExpectNear(camera.camera().scale, scale, 1e-4f, message);
    ExpectNear(camera.camera().offsetX, offset_x, 0.05f, message);
    ExpectNear(camera.camera().offsetY, offset_y, 0.05f, message);
}

/** V1：单指拖动 1:1 平移 */
void TestSingleFingerPan() {
    skc::GestureCamera camera;
    Feed(camera, skc::TouchPhase::kBegin, 0, {{1, 100, 100}});
    Feed(camera, skc::TouchPhase::kMove, 16, {{1, 140, 120}});
    ExpectCamera(camera, 1.0f, 40.0f, 20.0f, "V1 single finger pan");
    Expect(!camera.IsAnimating(), "V1 no animation while finger down");
}

/** V2：两指对称张开，质心不动、间距 x2 */
void TestSymmetricPinch() {
    skc::GestureCamera camera;
    Feed(camera, skc::TouchPhase::kBegin, 0, {{1, 100, 0}, {2, 300, 0}});
    Feed(camera, skc::TouchPhase::kMove, 16, {{1, 0, 0}, {2, 400, 0}});
    ExpectCamera(camera, 2.0f, -200.0f, 0.0f, "V2 symmetric pinch");
}

/** V3：一指不动、另一指外扩 */
void TestOneFixedFingerPinch() {
    skc::GestureCamera camera;
    Feed(camera, skc::TouchPhase::kBegin, 0, {{1, 0, 0}, {2, 200, 0}});
    Feed(camera, skc::TouchPhase::kMove, 16, {{1, 0, 0}, {2, 400, 0}});
    ExpectCamera(camera, 2.0f, 0.0f, 0.0f, "V3 one fixed finger pinch");
}

/** V4：抬掉一指后基准重取，不跳变 */
void TestPointerCountChange() {
    skc::GestureCamera camera;
    Feed(camera, skc::TouchPhase::kBegin, 0, {{1, 0, 0}, {2, 200, 0}});
    Feed(camera, skc::TouchPhase::kEnd, 16, {{1, 0, 0}});  // 第二指抬起
    ExpectCamera(camera, 1.0f, 0.0f, 0.0f, "V4 rebase keeps camera");
    Feed(camera, skc::TouchPhase::kMove, 32, {{1, 50, 50}});
    ExpectCamera(camera, 1.0f, 50.0f, 50.0f, "V4 single finger after rebase");
}

/** V5：连续放大到夹紧，夹紧后 offset 不再变化 */
void TestScaleClamp() {
    skc::GestureCamera camera;
    Feed(camera, skc::TouchPhase::kBegin, 0, {{1, 100, 0}, {2, 300, 0}});
    Feed(camera, skc::TouchPhase::kMove, 16, {{1, 0, 0}, {2, 400, 0}});
    Feed(camera, skc::TouchPhase::kMove, 32, {{1, -200, 0}, {2, 600, 0}});
    Feed(camera, skc::TouchPhase::kMove, 48, {{1, -600, 0}, {2, 1000, 0}});
    ExpectCamera(camera, 8.0f, -1400.0f, 0.0f, "V5 clamp at 8x");

    Feed(camera, skc::TouchPhase::kMove, 64, {{1, -1400, 0}, {2, 1800, 0}});
    ExpectCamera(camera, 8.0f, -1400.0f, 0.0f, "V5 no drift after clamp");
}

/** V6：CANCEL 后重新按下，基准从新手指重新建立 */
void TestCancel() {
    skc::GestureCamera camera;
    Feed(camera, skc::TouchPhase::kBegin, 0, {{1, 0, 0}});
    Feed(camera, skc::TouchPhase::kMove, 16, {{1, 40, 0}});
    Feed(camera, skc::TouchPhase::kCancel, 32, {});
    ExpectCamera(camera, 1.0f, 40.0f, 0.0f, "V6 cancel keeps camera");
    Feed(camera, skc::TouchPhase::kBegin, 48, {{2, 10, 10}});
    Feed(camera, skc::TouchPhase::kMove, 64, {{2, 20, 20}});
    ExpectCamera(camera, 1.0f, 50.0f, 10.0f, "V6 new gesture rebases");
}

void TestDoubleTapReset() {
    skc::GestureCamera camera;
    // 先平移出非 identity 相机
    Feed(camera, skc::TouchPhase::kBegin, 0, {{1, 0, 0}});
    Feed(camera, skc::TouchPhase::kMove, 16, {{1, 120, 60}});
    Feed(camera, skc::TouchPhase::kEnd, 32, {});
    camera.Advance(0.016f);
    Expect(camera.camera().offsetX > 100.0f, "double tap precondition: panned");

    // 第一次单击
    Feed(camera, skc::TouchPhase::kBegin, 1000, {{1, 200, 200}});
    Feed(camera, skc::TouchPhase::kEnd, 1050, {});
    // 第二次单击（时间、位置都在阈值内）→ 复位
    Feed(camera, skc::TouchPhase::kBegin, 1200, {{1, 205, 205}});
    Feed(camera, skc::TouchPhase::kEnd, 1250, {});
    ExpectCamera(camera, 1.0f, 0.0f, 0.0f, "double tap resets camera");
    Expect(!camera.IsAnimating(), "double tap stops animation");
}

void TestDoubleTapTooSlow() {
    skc::GestureCamera camera;
    Feed(camera, skc::TouchPhase::kBegin, 0, {{1, 200, 200}});
    Feed(camera, skc::TouchPhase::kEnd, 50, {});
    Feed(camera, skc::TouchPhase::kBegin, 900, {{1, 200, 200}});  // 间隔 850ms
    Feed(camera, skc::TouchPhase::kEnd, 950, {});
    ExpectCamera(camera, 1.0f, 0.0f, 0.0f, "slow double tap does nothing");
}

void TestTapDoesNotFling() {
    skc::GestureCamera camera;
    Feed(camera, skc::TouchPhase::kBegin, 0, {{1, 100, 100}});
    Feed(camera, skc::TouchPhase::kEnd, 30, {});
    Expect(!camera.IsAnimating(), "tap does not start fling");
}

void TestFling() {
    skc::GestureCamera camera;
    Feed(camera, skc::TouchPhase::kBegin, 0, {{1, 0, 0}});
    Feed(camera, skc::TouchPhase::kMove, 50, {{1, 50, 0}});
    Feed(camera, skc::TouchPhase::kMove, 100, {{1, 100, 0}});
    Feed(camera, skc::TouchPhase::kEnd, 110, {});
    Expect(camera.IsAnimating(), "fling starts after fast release");
    const float before = camera.camera().offsetX;
    int frames = 0;
    while (camera.Advance(1.0f / 60.0f) && frames < 600) {
        ++frames;
    }
    Expect(camera.camera().offsetX > before, "fling keeps moving after release");
    Expect(!camera.IsAnimating(), "fling stops eventually");
    ExpectNear(camera.camera().offsetY, 0.0f, 1e-3f, "fling keeps y unchanged");
    Expect(frames > 3, "fling lasts more than a few frames");
}

void TestSlowReleaseDoesNotFling() {
    skc::GestureCamera camera;
    Feed(camera, skc::TouchPhase::kBegin, 0, {{1, 0, 0}});
    Feed(camera, skc::TouchPhase::kMove, 100, {{1, 100, 0}});
    // 停住 900ms 再抬起：不应继续滑
    Feed(camera, skc::TouchPhase::kEnd, 1000, {});
    Expect(!camera.IsAnimating(), "hold then release does not fling");
}

void TestNewTouchStopsFling() {
    skc::GestureCamera camera;
    Feed(camera, skc::TouchPhase::kBegin, 0, {{1, 0, 0}});
    Feed(camera, skc::TouchPhase::kMove, 50, {{1, 50, 0}});
    Feed(camera, skc::TouchPhase::kMove, 100, {{1, 100, 0}});
    Feed(camera, skc::TouchPhase::kEnd, 110, {});
    Expect(camera.IsAnimating(), "fling started");
    Feed(camera, skc::TouchPhase::kBegin, 120, {{1, 300, 300}});
    Expect(!camera.IsAnimating(), "touch down stops fling");
}

void TestResetCamera() {
    skc::GestureCamera camera;
    Feed(camera, skc::TouchPhase::kBegin, 0, {{1, 0, 0}});
    Feed(camera, skc::TouchPhase::kMove, 16, {{1, 30, 40}});
    camera.Reset();
    ExpectCamera(camera, 1.0f, 0.0f, 0.0f, "reset camera");
}

} // namespace

int main() {
    TestSingleFingerPan();
    TestSymmetricPinch();
    TestOneFixedFingerPinch();
    TestPointerCountChange();
    TestScaleClamp();
    TestCancel();
    TestDoubleTapReset();
    TestDoubleTapTooSlow();
    TestTapDoesNotFling();
    TestFling();
    TestSlowReleaseDoesNotFling();
    TestNewTouchStopsFling();
    TestResetCamera();

    if (g_failed == 0) {
        std::printf("camera_test: all passed\n");
        return 0;
    }
    std::printf("camera_test: %d failure(s)\n", g_failed);
    return 1;
}
