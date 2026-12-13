#include "camera3d.h"

#include <algorithm>
#include <cmath>

namespace skc {
namespace {

float ClampZoom(float zoom) {
    if (zoom < OrbitGestureCamera::kMinZoom) {
        return OrbitGestureCamera::kMinZoom;
    }
    if (zoom > OrbitGestureCamera::kMaxZoom) {
        return OrbitGestureCamera::kMaxZoom;
    }
    return zoom;
}

float ClampPitch(float pitch) {
    if (pitch < OrbitGestureCamera::kMinPitch) {
        return OrbitGestureCamera::kMinPitch;
    }
    if (pitch > OrbitGestureCamera::kMaxPitch) {
        return OrbitGestureCamera::kMaxPitch;
    }
    return pitch;
}

float Distance(float x1, float y1, float x2, float y2) {
    const float dx = x2 - x1;
    const float dy = y2 - y1;
    return std::sqrt(dx * dx + dy * dy);
}

void Centroid(const TouchPoint3D *points, int32_t count, float *x, float *y) {
    float sumX = 0.0f;
    float sumY = 0.0f;
    for (int32_t i = 0; i < count; ++i) {
        sumX += points[i].x;
        sumY += points[i].y;
    }
    const float n = count > 0 ? static_cast<float>(count) : 1.0f;
    *x = sumX / n;
    *y = sumY / n;
}

/** 平均到质心的距离；单指时为 0（使缩放比恒为 1） */
float Spread(const TouchPoint3D *points, int32_t count, float cx, float cy) {
    if (count <= 1) {
        return 0.0f;
    }
    float sum = 0.0f;
    for (int32_t i = 0; i < count; ++i) {
        sum += Distance(points[i].x, points[i].y, cx, cy);
    }
    return sum / static_cast<float>(count);
}

} // namespace

OrbitGestureCamera::OrbitGestureCamera() = default;

bool OrbitGestureCamera::SamePointerSet(const TouchPoint3D *points, int32_t count) const {
    if (static_cast<int32_t>(tracked_.size()) != count) {
        return false;
    }
    for (int32_t i = 0; i < count; ++i) {
        bool found = false;
        for (const TouchPoint3D &tracked : tracked_) {
            if (tracked.id == points[i].id) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

void OrbitGestureCamera::StartGesture(const TouchPoint3D *points, int32_t count,
                                      int64_t timestamp_ms) {
    tracked_.assign(points, points + count);
    gestureActive_ = true;
    gestureStartMs_ = timestamp_ms;
    gestureMaxMove_ = 0.0f;
    gestureMaxPointers_ = count;
    Centroid(points, count, &lastCx_, &lastCy_);
    lastSpread_ = Spread(points, count, lastCx_, lastCy_);
    gestureStartCx_ = lastCx_;
    gestureStartCy_ = lastCy_;
    samples_.clear();
    RecordSample(timestamp_ms, lastCx_, lastCy_);
}

void OrbitGestureCamera::Rebase(const TouchPoint3D *points, int32_t count, int64_t timestamp_ms) {
    tracked_.assign(points, points + count);
    Centroid(points, count, &lastCx_, &lastCy_);
    lastSpread_ = Spread(points, count, lastCx_, lastCy_);
    // 质心因手指增减而跳变，速度历史必须作废，否则释放时会朝错误方向滑
    samples_.clear();
    RecordSample(timestamp_ms, lastCx_, lastCy_);
}

void OrbitGestureCamera::StopTracking() {
    tracked_.clear();
    gestureActive_ = false;
    gestureMaxMove_ = 0.0f;
    gestureMaxPointers_ = 0;
    lastSpread_ = 0.0f;
    samples_.clear();
}

void OrbitGestureCamera::StopAnimation() {
    animating_ = false;
    velocityX_ = 0.0f;
    velocityY_ = 0.0f;
}

void OrbitGestureCamera::Reset() {
    camera_ = Camera3D{};
    StopAnimation();
}

void OrbitGestureCamera::RecordSample(int64_t timestamp_ms, float x, float y) {
    if (!samples_.empty() && samples_.back().t == timestamp_ms) {
        samples_.back().x = x;
        samples_.back().y = y;
        return;
    }
    samples_.push_back(Sample{timestamp_ms, x, y});
    constexpr size_t kMaxSamples = 24;
    if (samples_.size() > kMaxSamples) {
        samples_.erase(samples_.begin(), samples_.begin() + (samples_.size() - kMaxSamples));
    }
}

void OrbitGestureCamera::StartFling(int64_t timestamp_ms) {
    if (samples_.size() < 2) {
        return;
    }
    const Sample &last = samples_.back();
    // 手指停住后再抬起（或离最后一次 move 太久）不应该再滑
    if (timestamp_ms - last.t > kVelocityWindowMs) {
        return;
    }
    const int64_t minTime = last.t - kVelocityWindowMs;
    const Sample *first = nullptr;
    for (const Sample &sample : samples_) {
        if (sample.t >= minTime) {
            first = &sample;
            break;
        }
    }
    if (first == nullptr || last.t <= first->t) {
        return;
    }
    const float seconds = static_cast<float>(last.t - first->t) / 1000.0f;
    float vx = (last.x - first->x) / seconds;
    float vy = (last.y - first->y) / seconds;
    const float speed = std::sqrt(vx * vx + vy * vy);
    if (speed < kMinFlingSpeed) {
        return;
    }
    if (speed > kMaxFlingSpeed) {
        const float factor = kMaxFlingSpeed / speed;
        vx *= factor;
        vy *= factor;
    }
    velocityX_ = vx;
    velocityY_ = vy;
    animating_ = true;
}

bool OrbitGestureCamera::FinishGesture(int64_t timestamp_ms) {
    const bool tap = gestureMaxPointers_ <= 1 &&
                     (timestamp_ms - gestureStartMs_) <= kTapMaxDurationMs &&
                     gestureMaxMove_ <= kTapMaxMove;
    if (tap) {
        const bool isDoubleTap =
            hasLastTap_ && (timestamp_ms - lastTapMs_) <= kDoubleTapWindowMs &&
            Distance(gestureStartCx_, gestureStartCy_, lastTapX_, lastTapY_) <= kDoubleTapMaxDistance;
        hasLastTap_ = !isDoubleTap;
        if (isDoubleTap) {
            Reset();
            return true;
        }
        lastTapMs_ = timestamp_ms;
        lastTapX_ = gestureStartCx_;
        lastTapY_ = gestureStartCy_;
        return false;
    }
    StartFling(timestamp_ms);
    return animating_;
}

bool OrbitGestureCamera::OnTouch(TouchPhase3D phase, int64_t timestamp_ms,
                                 const TouchPoint3D *points, int32_t count) {
    if (phase == TouchPhase3D::kCancel) {
        StopAnimation();
        StopTracking();
        return false;
    }
    if (points == nullptr || count <= 0) {
        // 全部手指抬起：判定单击/双击，或启动惯性
        if (!gestureActive_) {
            StopTracking();
            return false;
        }
        const bool changed = FinishGesture(timestamp_ms);
        StopTracking();
        return changed;
    }
    if (phase == TouchPhase3D::kBegin) {
        // 新手势按下即打断惯性
        StopAnimation();
    }
    if (!SamePointerSet(points, count)) {
        if (!gestureActive_) {
            StartGesture(points, count, timestamp_ms);
        } else {
            Rebase(points, count, timestamp_ms);
        }
        if (count > gestureMaxPointers_) {
            gestureMaxPointers_ = count;
        }
        return false;
    }
    if (!gestureActive_) {
        StartGesture(points, count, timestamp_ms);
        return false;
    }

    float cx = 0.0f;
    float cy = 0.0f;
    Centroid(points, count, &cx, &cy);
    const float spread = Spread(points, count, cx, cy);
    const float deltaX = cx - lastCx_;
    const float deltaY = cy - lastCy_;

    if (count == 1) {
        // 单指：轨道旋转（水平拖 → yaw，竖直拖 → pitch）
        camera_.yawDeg -= deltaX * kDegreesPerPixel;
        camera_.pitchDeg = ClampPitch(camera_.pitchDeg + deltaY * kDegreesPerPixel);
        mode_ = Mode::kOrbit;
    } else {
        // 双指：质心位移 → 平移，指距比 → 缩放
        camera_.panX += deltaX;
        camera_.panY += deltaY;
        if (lastSpread_ > kEpsilon && spread > kEpsilon) {
            camera_.zoom = ClampZoom(camera_.zoom * (spread / lastSpread_));
        }
        mode_ = Mode::kPan;
    }

    lastCx_ = cx;
    lastCy_ = cy;
    lastSpread_ = spread;
    RecordSample(timestamp_ms, cx, cy);
    const float moved = Distance(cx, cy, gestureStartCx_, gestureStartCy_);
    if (moved > gestureMaxMove_) {
        gestureMaxMove_ = moved;
    }
    if (count > gestureMaxPointers_) {
        gestureMaxPointers_ = count;
    }
    return true;
}

bool OrbitGestureCamera::Advance(float dt_seconds) {
    if (!animating_) {
        return false;
    }
    if (dt_seconds <= 0.0f) {
        return true;
    }
    // 掉帧/切后台回来时 dt 可能很大，夹到 50ms，避免一帧滑出很远
    const float dt = std::min(dt_seconds, 0.05f);
    if (mode_ == Mode::kOrbit) {
        camera_.yawDeg -= velocityX_ * dt * kDegreesPerPixel;
        camera_.pitchDeg =
            ClampPitch(camera_.pitchDeg + velocityY_ * dt * kDegreesPerPixel);
    } else {
        camera_.panX += velocityX_ * dt;
        camera_.panY += velocityY_ * dt;
    }
    const float decay = std::exp(-kFrictionPerSec * dt);
    velocityX_ *= decay;
    velocityY_ *= decay;
    if (std::sqrt(velocityX_ * velocityX_ + velocityY_ * velocityY_) < kStopSpeed) {
        StopAnimation();
    }
    return animating_;
}

} // namespace skc
