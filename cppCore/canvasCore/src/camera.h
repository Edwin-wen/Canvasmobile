/*
 * camera —— 画布相机（平移 / 捏合缩放 / 双击复位 / 惯性滑动）。
 *
 * 该模块刻意不依赖 Skia，便于在宿主机上单独编译测试：
 *   clang++ -std=c++17 -IcppCore/canvasCore/src \
 *       cppCore/canvasCore/tests/camera_test.cpp cppCore/canvasCore/src/camera.cpp \
 *       -o /tmp/camera_test && /tmp/camera_test
 *
 * 与 Web 端 `canvasWeb/.../CanvasCamera.kt` 逐行对齐，规范见
 * `docs/plan/手势接入与相机变换方案.md` 第 4 节；任何算法调整必须两边同时改。
 */
#ifndef CANVAS_CORE_CAMERA_H
#define CANVAS_CORE_CAMERA_H

#include <cstdint>
#include <vector>

namespace skc {

/** 相机三元组：screen = scene * scale + offset，坐标为逻辑像素 */
struct Camera {
    float scale = 1.0f;
    float offsetX = 0.0f;
    float offsetY = 0.0f;
};

/** 一个触点（画布本地逻辑像素） */
struct TouchPoint {
    int32_t id = 0;
    float x = 0.0f;
    float y = 0.0f;
};

enum class TouchPhase {
    kBegin = 0,
    kMove = 1,
    kEnd = 2,
    kCancel = 3,
};

/**
 * 手势跟踪 + 相机动画。
 *
 * - OnTouch：喂一次触摸事件（事件后仍按下的全部触点），返回 true 表示相机变了需要重绘。
 * - Advance：推进惯性动画，返回 false 表示动画结束（本次调用可能已经改了相机，宿主仍需重绘一帧）。
 *
 * 约定：所有输入由调用方串行化（各端都在 UI 线程调用）。
 */
class GestureCamera {
public:
    GestureCamera();

    bool OnTouch(TouchPhase phase, int64_t timestamp_ms, const TouchPoint *points, int32_t count);

    bool Advance(float dt_seconds);

    bool IsAnimating() const { return animating_; }

    const Camera &camera() const { return camera_; }

    /** 相机复位为 scale=1、offset=(0,0)，并停止惯性 */
    void Reset();

    // ---- 常量（单测与 Web 端对齐用） ----
    static constexpr float kMinScale = 0.25f;
    static constexpr float kMaxScale = 8.0f;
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
    struct Sample {
        int64_t t = 0;
        float x = 0.0f;
        float y = 0.0f;
    };

    bool SamePointerSet(const TouchPoint *points, int32_t count) const;
    void Rebase(const TouchPoint *points, int32_t count, int64_t timestamp_ms);
    void StartGesture(const TouchPoint *points, int32_t count, int64_t timestamp_ms);
    void StopTracking();
    void StopAnimation();
    bool FinishGesture(int64_t timestamp_ms);
    void StartFling(int64_t timestamp_ms);
    void RecordSample(int64_t timestamp_ms, float x, float y);

    Camera camera_;

    std::vector<TouchPoint> tracked_;
    float lastCx_ = 0.0f;
    float lastCy_ = 0.0f;
    float lastSpread_ = 0.0f;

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

#endif // CANVAS_CORE_CAMERA_H
