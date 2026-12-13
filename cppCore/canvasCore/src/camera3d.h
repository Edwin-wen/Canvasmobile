/*
 * camera3d —— 3D 轨道相机（旋转 / 缩放 / 平移）与手势跟踪。
 *
 * 该模块刻意不依赖 Skia，便于在宿主机上单独编译测试：
 *   clang++ -std=c++17 -IcppCore/canvasCore/src \
 *       cppCore/canvasCore/tests/camera3d_test.cpp cppCore/canvasCore/src/camera3d.cpp \
 *       -o /tmp/camera3d_test && /tmp/camera3d_test
 *
 * 与 Web 端 `canvasWeb/.../OrbitCamera.kt` 逐行对齐，规范见
 * `docs/plan/3D画布与轨道相机方案.md` 第 3、4 节；任何算法调整必须两边同时改。
 */
#ifndef CANVAS_CORE_CAMERA3D_H
#define CANVAS_CORE_CAMERA3D_H

#include <cstdint>
#include <vector>

namespace skc {

/** 3D 相机状态：右手系（+X 右 / +Y 上 / +Z 朝观察者） */
struct Camera3D {
    float yawDeg = 35.0f;   // 绕 Y 轴
    float pitchDeg = 25.0f; // 绕 X 轴，夹紧 [-89, 89]
    float zoom = 1.0f;      // 焦距缩放，夹紧 [0.5, 4.0]
    float panX = 0.0f;      // 屏幕平移（逻辑像素）
    float panY = 0.0f;
};

/** 一个触点（画布本地逻辑像素） */
struct TouchPoint3D {
    int32_t id = 0;
    float x = 0.0f;
    float y = 0.0f;
};

enum class TouchPhase3D {
    kBegin = 0,
    kMove = 1,
    kEnd = 2,
    kCancel = 3,
};

/**
 * 轨道手势 + 相机动画。
 *
 * - OnTouch：喂一次触摸事件（事件后仍按下的全部触点），返回 true 表示相机变了需要重绘。
 * - Advance：推进惯性动画，返回 false 表示动画结束（本次调用可能已经改了相机，宿主仍需重绘一帧）。
 *
 * 单指 = 轨道旋转；双指 = 先平移再捏合缩放；双击复位。
 */
class OrbitGestureCamera {
public:
    OrbitGestureCamera();

    bool OnTouch(TouchPhase3D phase, int64_t timestamp_ms, const TouchPoint3D *points,
                 int32_t count);

    bool Advance(float dt_seconds);

    bool IsAnimating() const { return animating_; }

    const Camera3D &camera() const { return camera_; }

    /** 相机复位到默认视角并停止惯性 */
    void Reset();

    // ---- 常量（单测与 Web 端对齐用） ----
    static constexpr float kDefaultYawDeg = 35.0f;
    static constexpr float kDefaultPitchDeg = 25.0f;
    static constexpr float kMinZoom = 0.5f;
    static constexpr float kMaxZoom = 4.0f;
    static constexpr float kMinPitch = -89.0f;
    static constexpr float kMaxPitch = 89.0f;
    static constexpr float kDegreesPerPixel = 0.4f;
    static constexpr float kEpsilon = 1e-3f;
    static constexpr int64_t kTapMaxDurationMs = 300;
    static constexpr float kTapMaxMove = 10.0f;
    static constexpr int64_t kDoubleTapWindowMs = 350;
    static constexpr float kDoubleTapMaxDistance = 30.0f;
    static constexpr int64_t kVelocityWindowMs = 100;
    static constexpr float kMinFlingSpeed = 50.0f;
    static constexpr float kMaxFlingSpeed = 8000.0f;
    static constexpr float kFrictionPerSec = 4.0f;
    static constexpr float kStopSpeed = 20.0f;

private:
    /** 惯性作用于哪种自由度：单指拖 → 旋转，双指拖 → 平移 */
    enum class Mode {
        kOrbit = 0,
        kPan = 1,
    };

    struct Sample {
        int64_t t = 0;
        float x = 0.0f;
        float y = 0.0f;
    };

    bool SamePointerSet(const TouchPoint3D *points, int32_t count) const;
    void Rebase(const TouchPoint3D *points, int32_t count, int64_t timestamp_ms);
    void StartGesture(const TouchPoint3D *points, int32_t count, int64_t timestamp_ms);
    void StopTracking();
    void StopAnimation();
    bool FinishGesture(int64_t timestamp_ms);
    void StartFling(int64_t timestamp_ms);
    void RecordSample(int64_t timestamp_ms, float x, float y);

    Camera3D camera_;

    std::vector<TouchPoint3D> tracked_;
    float lastCx_ = 0.0f;
    float lastCy_ = 0.0f;
    float lastSpread_ = 0.0f;
    Mode mode_ = Mode::kOrbit;

    // 本次手势（用于单击/双击判定）
    bool gestureActive_ = false;
    int64_t gestureStartMs_ = 0;
    float gestureStartCx_ = 0.0f;
    float gestureStartCy_ = 0.0f;
    float gestureMaxMove_ = 0.0f;
    int32_t gestureMaxPointers_ = 0;

    // 质心采样（用于释放时的速度估计）
    std::vector<Sample> samples_;

    // 单击/双击
    int64_t lastTapMs_ = 0;
    float lastTapX_ = 0.0f;
    float lastTapY_ = 0.0f;
    bool hasLastTap_ = false;

    // 惯性
    bool animating_ = false;
    float velocityX_ = 0.0f;
    float velocityY_ = 0.0f;
};

} // namespace skc

#endif // CANVAS_CORE_CAMERA3D_H
