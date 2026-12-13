#include "canvas_gl_render.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <hilog/log.h>
#include <native_vsync/native_vsync.h>
#include <native_window/external_window.h>

#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "canvas_core.h"

#undef LOG_TAG
#define LOG_TAG "CanvasGLView"
#define LOG_INFO(...) OH_LOG_Print(LOG_APP, LOG_INFO, 0xD001100, LOG_TAG, __VA_ARGS__)
#define LOG_ERROR(...) OH_LOG_Print(LOG_APP, LOG_ERROR, 0xD001100, LOG_TAG, __VA_ARGS__)

namespace {

/** 默认清屏颜色：不透明红色 */
constexpr float kDefaultClearColor[4] = {1.0f, 0.0f, 0.0f, 1.0f};

constexpr const char *kVertexShader = R"(#version 300 es
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
out vec2 vUv;
void main() {
    vUv = aUv;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

constexpr const char *kFragmentShader = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uTexture;
out vec4 fragColor;
void main() {
    fragColor = texture(uTexture, vUv);
}
)";

uint32_t ArgbFromRgba(const float *rgba) {
    const auto channel = [](float value) -> uint32_t {
        const float clamped = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
        return static_cast<uint32_t>(clamped * 255.0f + 0.5f);
    };
    return (channel(rgba[3]) << 24) | (channel(rgba[0]) << 16) | (channel(rgba[1]) << 8) |
           channel(rgba[2]);
}

/**
 * 单个 XComponent 的渲染器。
 *
 * 绘制统一由 canvas_core（C++ / Skia）光栅化到 RGBA 缓冲，再由 GL 上传纹理并铺满
 * Surface。与 Android 的 Bitmap 路径、iOS 的 CGImage 路径是同一份 Skia 实现。
 * 画面为静态内容，仅在 Surface 创建/尺寸变化/场景变化时重绘。
 */
class CanvasGLRenderer {
public:
    CanvasGLRenderer() {
        std::memcpy(clearColor_, kDefaultClearColor, sizeof(clearColor_));
        core_ = skc_create();
    }

    ~CanvasGLRenderer() {
        Shutdown();
    }

    void SetClearColor(const float *color) {
        std::memcpy(clearColor_, color, sizeof(clearColor_));
        if (core_ != nullptr) {
            skc_set_clear_color(core_, ArgbFromRgba(color));
        }
        DrawFrame();
    }

    void SetScene(const std::string &sceneJson) {
        if (core_ != nullptr) {
            skc_set_scene(core_, sceneJson.c_str());
            const char *error = skc_last_error(core_);
            if (error != nullptr && error[0] != '\0') {
                LOG_ERROR("setScene failed: %{public}s", error);
            }
        }
        DrawFrame();
    }

    void SetPixelRatio(float ratio) {
        pixelRatio_ = ratio > 0.0f ? ratio : 1.0f;
        if (core_ != nullptr && width_ > 0 && height_ > 0) {
            skc_set_size(core_, width_, height_, pixelRatio_);
        }
        DrawFrame();
    }

    /** mode: 0=raster 1=gpu 2=auto */
    void SetBackend(int32_t mode) {
        backend_ = mode;
        gpuAttachFailed_ = false;
        if (mode == 0) {
            // 切回 CPU 时立刻回收 Skia GPU 上下文，避免它悬到 Surface 销毁之后
            ReleaseGpuContext();
            if (core_ != nullptr) {
                skc_set_backend(core_, SKC_BACKEND_RASTER);
            }
        } else if (core_ != nullptr) {
            skc_set_backend(core_, static_cast<skc_backend>(mode));
        }
        DrawFrame();
    }

    /**
     * 触摸事件：只在已有 renderer 时更新相机（Surface 未创建前忽略，避免凭空造实例）。
     * 与 SetScene 一样在 UI 线程同步重绘。
     */
    /**
     * 原生触摸分发（SURFACE 类型 XComponent 上 ArkTS 的 .onTouch 不可靠，统一走这里）。
     * touchPoints[i].x/y 相对 XComponent、单位 px，这里除以 pixelRatio 转成 vp。
     */
    void DispatchTouch(const OH_NativeXComponent_TouchEvent &event) {
        int32_t phase = 1;
        switch (event.type) {
            case OH_NATIVEXCOMPONENT_DOWN: phase = 0; break;
            case OH_NATIVEXCOMPONENT_UP: phase = 2; break;
            case OH_NATIVEXCOMPONENT_MOVE: phase = 1; break;
            case OH_NATIVEXCOMPONENT_CANCEL: phase = 3; break;
            default: return;
        }
        const float ratio = pixelRatio_ > 0.0f ? pixelRatio_ : 1.0f;
        std::vector<int32_t> ids;
        std::vector<float> xs;
        std::vector<float> ys;
        for (uint32_t i = 0; i < event.numPoints; ++i) {
            const OH_NativeXComponent_TouchPoint &point = event.touchPoints[i];
            // 注意：鸿蒙只在 DOWN 点上把 isPressed 置 true，MOVE 点是 type=MOVE、isPressed=false，
            // 因此不能用 isPressed 过滤，而是排除「本次抬起」的点。
            if (point.type == OH_NATIVEXCOMPONENT_UP) {
                continue;
            }
            ids.push_back(point.id);
            xs.push_back(point.x / ratio);
            ys.push_back(point.y / ratio);
        }
        if (phase != 1) {
            LOG_INFO("touch phase=%{public}d points=%{public}u active=%{public}zu x0=%{public}.1f y0=%{public}.1f",
                     phase, event.numPoints, ids.size(), xs.empty() ? 0.0f : xs[0],
                     ys.empty() ? 0.0f : ys[0]);
        }
        Touch(phase, event.timeStamp / 1000000, ids, xs, ys);
    }

    bool Touch(int32_t phase, int64_t timestamp_ms, const std::vector<int32_t> &ids,
               const std::vector<float> &xs, const std::vector<float> &ys) {
        if (core_ == nullptr) {
            return false;
        }
        const bool changed =
            skc_touch(core_, static_cast<skc_touch_phase>(phase), timestamp_ms, ids.data(),
                      xs.data(), ys.data(), static_cast<int32_t>(ids.size()));
        if (changed || skc_is_animating(core_)) {
            DrawFrame();
        }
        if (phase == 2 && ids.empty()) {
            LogCamera("release");
        }
        if (skc_is_animating(core_)) {
            StartAnimation();
        }
        return changed;
    }

    /** 惯性：用 OH_NativeVSync 逐帧推进，与 iOS 的 CADisplayLink / Android 的 Choreographer 对齐 */
    void StopAnimation() {
        frameRequested_ = false;
        lastFrameNs_ = 0;
        if (vsync_ != nullptr) {
            OH_NativeVSync_Destroy(vsync_);
            vsync_ = nullptr;
        }
    }

    void StartAnimation() {
        if (vsync_ == nullptr) {
            static const char *kName = "CanvasGLView";
            vsync_ = OH_NativeVSync_Create(kName, static_cast<unsigned int>(std::strlen(kName)));
        }
        if (vsync_ == nullptr || frameRequested_) {
            return;
        }
        lastFrameNs_ = 0;
        frameRequested_ = true;
        OH_NativeVSync_RequestFrame(vsync_, &CanvasGLRenderer::OnVsync, this);
    }

    static void OnVsync(long long timestamp, void *data) {
        static_cast<CanvasGLRenderer *>(data)->OnFrame(static_cast<int64_t>(timestamp));
    }

    void OnFrame(int64_t timestamp_ns) {
        frameRequested_ = false;
        if (core_ == nullptr) {
            return;
        }
        float dt = 1.0f / 60.0f;
        if (lastFrameNs_ != 0) {
            dt = static_cast<float>(timestamp_ns - lastFrameNs_) / 1.0e9f;
        }
        if (dt <= 0.0f) {
            dt = 1.0f / 60.0f;
        }
        if (dt > 0.05f) {
            dt = 0.05f;
        }
        lastFrameNs_ = timestamp_ns;
        const bool more = skc_advance(core_, dt);
        // 关键：vsync 回调在独立线程，DrawFrame 会在锁内 makeCurrent，
        // 结束时释放上下文，否则 UI 线程持有时这里会 EGL_BAD_ACCESS、画面只剩首尾帧。
        DrawFrame();
        if (more && !shutDown_) {
            frameRequested_ = true;
            OH_NativeVSync_RequestFrame(vsync_, &CanvasGLRenderer::OnVsync, this);
        } else {
            lastFrameNs_ = 0;
            if (!more) {
                LogCamera("fling-end");
            }
        }
    }

    bool Advance(float dt_seconds) {
        if (core_ == nullptr) {
            return false;
        }
        const bool more = skc_advance(core_, dt_seconds);
        DrawFrame();
        if (!more) {
            LogCamera("fling-end");
        }
        return more;
    }

    bool IsAnimating() const {
        return core_ != nullptr && skc_is_animating(core_);
    }

    /** 当前 scene 是否含 3D 图元（cube / axes） */
    bool SceneHas3D() const {
        return core_ != nullptr && skc_scene_has_3d(core_);
    }

    /** 3D 轨道相机快照；场景不含 3D 图元时返回 false */
    bool GetOrbitCamera(float *yawDeg, float *pitchDeg, float *zoom, float *panX,
                        float *panY) const {
        if (core_ == nullptr || !skc_scene_has_3d(core_)) {
            return false;
        }
        skc_get_camera3d(core_, yawDeg, pitchDeg, zoom, panX, panY);
        return true;
    }

    void OnSurfaceCreated(OH_NativeXComponent *component, void *window) {
        if (window == nullptr) {
            LOG_ERROR("%{public}s", "OnSurfaceCreated: window is null");
            return;
        }
        if (!EnsureEGL()) {
            return;
        }
        shutDown_ = false;
        gpuAttachFailed_ = false;
        if (core_ == nullptr) {
            core_ = skc_create();
        }
        // 同一个 renderer 被复用（Surface 重建）时，先停动画并按序释放旧资源
        StopAnimation();
        ReleaseGpuContext();
        if (MakeCurrent()) {
            DestroyGLResources();
        }
        DestroySurface();
        eglWindow_ = eglCreateWindowSurface(display_, config_,
                                            reinterpret_cast<EGLNativeWindowType>(window), nullptr);
        if (eglWindow_ == EGL_NO_SURFACE) {
            LOG_ERROR("eglCreateWindowSurface failed, error: %{public}d", eglGetError());
            return;
        }
        if (eglMakeCurrent(display_, eglWindow_, eglWindow_, context_) != EGL_TRUE) {
            LOG_ERROR("eglMakeCurrent failed, error: %{public}d", eglGetError());
            DestroySurface();
            return;
        }
        EnsureGLResources();
        // Surface 刚创建时可能还未完成布局，先保证至少呈现一帧
        glViewport(0, 0, 1, 1);
        DrawFrame();
        OnSurfaceChanged(component, window);
    }

    void OnSurfaceChanged(OH_NativeXComponent *component, void *window) {
        if (eglWindow_ == EGL_NO_SURFACE || window == nullptr) {
            return;
        }
        uint64_t width = 0;
        uint64_t height = 0;
        if (OH_NativeXComponent_GetXComponentSize(component, window, &width, &height) !=
            OH_NATIVEXCOMPONENT_RESULT_SUCCESS) {
            return;
        }
        if (width == 0 || height == 0) {
            return;
        }
        const int32_t newWidth = static_cast<int32_t>(width);
        const int32_t newHeight = static_cast<int32_t>(height);
        if (newWidth != width_ || newHeight != height_) {
            width_ = newWidth;
            height_ = newHeight;
            pixels_.assign(static_cast<size_t>(width_) * height_ * 4, 0);
            if (core_ != nullptr) {
                skc_set_size(core_, width_, height_, pixelRatio_);
            }
        }
        DrawFrame();
    }

    void OnSurfaceDestroyed() {
        // XComponent 销毁时 EGLSurface/Context 仍然有效，这是唯一能安全释放 Skia GPU 的窗口。
        // 拖到 RemoveRenderer 的析构里再做，就只能在 EGL 全销毁之后调用 GL，必然卡驱动。
        Shutdown();
    }

private:
    /**
     * 手势结束时打一条相机快照，供 hilog 断言（tag = CanvasGLView）。
     * 3D 场景（含 cube / axes）输出轨道相机的 yaw/pitch/zoom/pan，2D 场景保持 scale/offset。
     */
    void LogCamera(const char *reason) {
        if (core_ == nullptr) {
            return;
        }
        if (skc_scene_has_3d(core_)) {
            float yaw = 0.0f;
            float pitch = 0.0f;
            float zoom = 1.0f;
            float pan_x = 0.0f;
            float pan_y = 0.0f;
            skc_get_camera3d(core_, &yaw, &pitch, &zoom, &pan_x, &pan_y);
            LOG_INFO(
                "camera3d(%{public}s) yaw=%{public}.2f pitch=%{public}.2f zoom=%{public}.3f "
                "panX=%{public}.2f panY=%{public}.2f",
                reason, yaw, pitch, zoom, pan_x, pan_y);
            return;
        }
        float scale = 1.0f;
        float offset_x = 0.0f;
        float offset_y = 0.0f;
        skc_get_camera(core_, &scale, &offset_x, &offset_y);
        LOG_INFO("camera(%{public}s) scale=%{public}.3f x=%{public}.2f y=%{public}.2f", reason,
                 scale, offset_x, offset_y);
    }

    bool EnsureEGL() {
        if (display_ != EGL_NO_DISPLAY && context_ != EGL_NO_CONTEXT) {
            return true;
        }
        display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (display_ == EGL_NO_DISPLAY) {
            LOG_ERROR("%{public}s", "eglGetDisplay failed");
            return false;
        }
        EGLint major = 0;
        EGLint minor = 0;
        if (eglInitialize(display_, &major, &minor) != EGL_TRUE) {
            LOG_ERROR("eglInitialize failed, error: %{public}d", eglGetError());
            display_ = EGL_NO_DISPLAY;
            return false;
        }
        eglBindAPI(EGL_OPENGL_ES_API);

        const EGLint configAttribs[] = {
            EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
            EGL_RED_SIZE, 8,
            EGL_GREEN_SIZE, 8,
            EGL_BLUE_SIZE, 8,
            EGL_ALPHA_SIZE, 8,
            EGL_NONE
        };
        EGLint numConfigs = 0;
        if (eglChooseConfig(display_, configAttribs, &config_, 1, &numConfigs) != EGL_TRUE ||
            numConfigs < 1) {
            LOG_ERROR("eglChooseConfig failed, error: %{public}d", eglGetError());
            Terminate();
            return false;
        }
        const EGLint contextAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        context_ = eglCreateContext(display_, config_, EGL_NO_CONTEXT, contextAttribs);
        if (context_ == EGL_NO_CONTEXT) {
            LOG_ERROR("eglCreateContext failed, error: %{public}d", eglGetError());
            Terminate();
            return false;
        }
        LOG_INFO("EGL initialized, version %{public}d.%{public}d", major, minor);
        return true;
    }

    bool EnsureGLResources() {
        if (program_ != 0) {
            return true;
        }
        const GLuint vertex = CompileShader(GL_VERTEX_SHADER, kVertexShader);
        const GLuint fragment = CompileShader(GL_FRAGMENT_SHADER, kFragmentShader);
        if (vertex == 0 || fragment == 0) {
            return false;
        }
        program_ = glCreateProgram();
        glAttachShader(program_, vertex);
        glAttachShader(program_, fragment);
        glLinkProgram(program_);
        glDeleteShader(vertex);
        glDeleteShader(fragment);

        GLint linked = 0;
        glGetProgramiv(program_, GL_LINK_STATUS, &linked);
        if (linked != GL_TRUE) {
            LOG_ERROR("%{public}s", "link program failed");
            glDeleteProgram(program_);
            program_ = 0;
            return false;
        }

        // 全屏四边形（triangle strip），纹理坐标按像素行翻转（Skia 第 0 行在顶部）
        const GLfloat vertices[] = {
            -1.0f, -1.0f, 0.0f, 1.0f,
            1.0f, -1.0f, 1.0f, 1.0f,
            -1.0f, 1.0f, 0.0f, 0.0f,
            1.0f, 1.0f, 1.0f, 0.0f
        };
        glGenVertexArrays(1, &vao_);
        glBindVertexArray(vao_);
        glGenBuffers(1, &vbo_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), nullptr);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat),
                              reinterpret_cast<const void *>(2 * sizeof(GLfloat)));

        glGenTextures(1, &texture_);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindVertexArray(0);
        return true;
    }

    GLuint CompileShader(GLenum type, const char *source) {
        const GLuint shader = glCreateShader(type);
        glShaderSource(shader, 1, &source, nullptr);
        glCompileShader(shader);
        GLint compiled = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        if (compiled != GL_TRUE) {
            GLint length = 0;
            glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
            std::string log(static_cast<size_t>(length > 0 ? length : 1), '\0');
            glGetShaderInfoLog(shader, length, nullptr, &log[0]);
            LOG_ERROR("compile shader failed: %{public}s", log.c_str());
            glDeleteShader(shader);
            return 0;
        }
        return shader;
    }

    /**
     * 绘制入口：UI 线程（触摸/属性变更）与 vsync 线程（惯性）都会调用，必须串行化。
     * 每帧结束把 EGLContext 释放掉，否则另一个线程 eglMakeCurrent 会 EGL_BAD_ACCESS。
     */
    void DrawFrame() {
        std::lock_guard<std::mutex> lock(drawMutex_);
        DrawFrameLocked();
        ReleaseCurrent();
    }

    void DrawFrameLocked() {
        if (eglWindow_ == EGL_NO_SURFACE || width_ <= 0 || height_ <= 0) {
            return;
        }
        // 同一线程上多个 XComponent 的 EGLContext 会互相抢占，
        // 任何 GL / Skia-GL 调用前都必须先把自己的现场切回来。
        if (!MakeCurrent()) {
            LOG_ERROR("DrawFrame makeCurrent failed eglError=%{public}d", eglGetError());
            return;
        }

        // 优先 GPU：Skia Ganesh 直接画到 EGLSurface 的默认帧缓冲（FBO 0）
        if (backend_ != 0 && core_ != nullptr) {
            if (!gpuAttached_ && !gpuAttachFailed_) {
                skc_set_backend(core_, static_cast<skc_backend>(backend_));
                gpuAttached_ = skc_attach_gl(core_);
                if (!gpuAttached_) {
                    gpuAttachFailed_ = true;
                    LOG_ERROR("gpu attach failed: %{public}s", skc_last_error(core_));
                }
            }
            if (gpuAttached_ && skc_render_gl(core_, 0, width_, height_)) {
                if (eglSwapBuffers(display_, eglWindow_) != EGL_TRUE) {
                    LOG_ERROR("eglSwapBuffers failed, error: %{public}d", eglGetError());
                }
                return;
            }
        }

        const bool skiaReady =
            core_ != nullptr && !pixels_.empty() &&
            skc_render_raster(core_, pixels_.data(), width_ * 4, width_, height_);

        glViewport(0, 0, width_, height_);
        glClearColor(clearColor_[0], clearColor_[1], clearColor_[2], clearColor_[3]);
        glClear(GL_COLOR_BUFFER_BIT);

        if (skiaReady && program_ != 0 && texture_ != 0) {
            glUseProgram(program_);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, texture_);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width_, height_, 0, GL_RGBA,
                         GL_UNSIGNED_BYTE, pixels_.data());
            glUniform1i(glGetUniformLocation(program_, "uTexture"), 0);
            glBindVertexArray(vao_);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            glBindVertexArray(0);
            glUseProgram(0);
        }

        if (eglSwapBuffers(display_, eglWindow_) != EGL_TRUE) {
            LOG_ERROR("eglSwapBuffers failed, error: %{public}d", eglGetError());
        }
    }

    /**
     * 主动释放 EGL 现场。
     * 惯性帧由 OH_NativeVSync 的独立线程绘制，而 EGLContext 同一时刻只能在一个线程 current；
     * 每帧画完就释放，另一个线程才能 makeCurrent（否则 EGL_BAD_ACCESS）。
     */
    void ReleaseCurrent() {
        if (display_ != EGL_NO_DISPLAY) {
            eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
    }

    /**
     * 把本 renderer 的 EGL 现场切回当前线程。
     * 同一 UI 线程上多个 XComponent 各自持有 EGLContext，后创建的那个会成为 current，
     * 因此任何 GL 调用前都要显式切回，否则会操作到别的画布的上下文。
     */
    bool MakeCurrent() {
        if (display_ == EGL_NO_DISPLAY || context_ == EGL_NO_CONTEXT ||
            eglWindow_ == EGL_NO_SURFACE) {
            return false;
        }
        if (eglGetCurrentContext() == context_ &&
            eglGetCurrentSurface(EGL_DRAW) == eglWindow_) {
            return true;
        }
        return eglMakeCurrent(display_, eglWindow_, eglWindow_, context_) == EGL_TRUE;
    }

    /**
     * 释放 Skia GPU 上下文。
     * GrDirectContext 的默认析构会 flush + submit 未提交的绘制，必须在自己的 GL 现场下执行；
     * 现场不可用时只能 abandon（不发起任何 GL 调用），否则会卡在驱动里。
     */
    void ReleaseGpuContext() {
        gpuAttached_ = false;
        if (core_ == nullptr) {
            return;
        }
        if (MakeCurrent()) {
            skc_detach_gpu(core_);
        } else {
            skc_abandon_gpu(core_);
        }
    }

    /**
     * 释放顺序必须与创建严格相反：Skia GPU → 自建 GL 对象 → EGLSurface → EGLContext。
     *
     * 旧实现是 EGL 先销毁、Skia 最后析构：GrDirectContext 在无合法 context 的情况下
     * flush/submit，阻塞在 glGetError/驱动内 >8s，表现为页面切换瞬间的 APP_INPUT_BLOCK。
     */
    void Shutdown() {
        if (shutDown_) {
            return;
        }
        shutDown_ = true;
        StopAnimation();
        std::lock_guard<std::mutex> lock(drawMutex_);
        ReleaseGpuContext();
        if (MakeCurrent()) {
            DestroyGLResources();
        }
        DestroySurface();
        Terminate();
        if (core_ != nullptr) {
            skc_destroy(core_);
            core_ = nullptr;
        }
        std::vector<uint8_t>().swap(pixels_);
        width_ = 0;
        height_ = 0;
    }

    void DestroyGLResources() {
        if (texture_ != 0) {
            glDeleteTextures(1, &texture_);
            texture_ = 0;
        }
        if (vbo_ != 0) {
            glDeleteBuffers(1, &vbo_);
            vbo_ = 0;
        }
        if (vao_ != 0) {
            glDeleteVertexArrays(1, &vao_);
            vao_ = 0;
        }
        if (program_ != 0) {
            glDeleteProgram(program_);
            program_ = 0;
        }
    }

    void DestroySurface() {
        if (display_ == EGL_NO_DISPLAY) {
            eglWindow_ = EGL_NO_SURFACE;
            return;
        }
        if (display_ == eglGetCurrentDisplay() && eglWindow_ != EGL_NO_SURFACE &&
            eglWindow_ == eglGetCurrentSurface(EGL_DRAW)) {
            eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
        if (eglWindow_ != EGL_NO_SURFACE) {
            eglDestroySurface(display_, eglWindow_);
            eglWindow_ = EGL_NO_SURFACE;
        }
    }

    void Terminate() {
        if (display_ == EGL_NO_DISPLAY) {
            return;
        }
        if (context_ != EGL_NO_CONTEXT) {
            eglDestroyContext(display_, context_);
            context_ = EGL_NO_CONTEXT;
        }
        // 不调用 eglTerminate：EGLDisplay 是进程级共享的，它会连带销毁其它 XComponent 的上下文
        display_ = EGL_NO_DISPLAY;
        config_ = nullptr;
    }

    skc_canvas *core_ = nullptr;
    std::vector<uint8_t> pixels_;
    int32_t width_ = 0;
    int32_t height_ = 0;
    std::mutex drawMutex_;
    OH_NativeVSync *vsync_ = nullptr;
    bool frameRequested_ = false;
    int64_t lastFrameNs_ = 0;
    float pixelRatio_ = 1.0f;
    int32_t backend_ = 2; // 0=raster 1=gpu 2=auto
    bool gpuAttached_ = false;
    // attach 失败后不再每一帧重试，避免反复创建/析构 GrDirectContext
    bool gpuAttachFailed_ = false;
    bool shutDown_ = false;

    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLConfig config_ = nullptr;
    EGLContext context_ = EGL_NO_CONTEXT;
    EGLSurface eglWindow_ = EGL_NO_SURFACE;

    GLuint program_ = 0;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint texture_ = 0;

    float clearColor_[4] = {1.0f, 0.0f, 0.0f, 1.0f};
};

std::mutex g_rendererMutex;
std::unordered_map<std::string, std::unique_ptr<CanvasGLRenderer>> g_renderers;

std::string GetXComponentId(OH_NativeXComponent *component) {
    if (component == nullptr) {
        return "";
    }
    char idBuffer[OH_XCOMPONENT_ID_LEN_MAX + 1] = {'\0'};
    uint64_t idSize = OH_XCOMPONENT_ID_LEN_MAX + 1;
    if (OH_NativeXComponent_GetXComponentId(component, idBuffer, &idSize) !=
        OH_NATIVEXCOMPONENT_RESULT_SUCCESS) {
        return "";
    }
    return std::string(idBuffer, static_cast<size_t>(idSize));
}

CanvasGLRenderer *GetOrCreateRenderer(const std::string &id) {
    if (id.empty()) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(g_rendererMutex);
    auto &renderer = g_renderers[id];
    if (renderer == nullptr) {
        renderer = std::make_unique<CanvasGLRenderer>();
    }
    return renderer.get();
}

CanvasGLRenderer *FindRenderer(const std::string &id) {
    std::lock_guard<std::mutex> lock(g_rendererMutex);
    const auto it = g_renderers.find(id);
    return it == g_renderers.end() ? nullptr : it->second.get();
}

void RemoveRenderer(const std::string &id) {
    std::unique_ptr<CanvasGLRenderer> removed;
    {
        std::lock_guard<std::mutex> lock(g_rendererMutex);
        const auto it = g_renderers.find(id);
        if (it == g_renderers.end()) {
            return;
        }
        removed = std::move(it->second);
        g_renderers.erase(it);
    }
    // removed 在锁外析构：Shutdown 可能等待 GL 驱动，不能占着全局锁
}

bool ParseHexColor(const std::string &color, float *out) {
    std::string hex = color;
    if (!hex.empty() && hex[0] == '#') {
        hex = hex.substr(1);
    }
    if (hex.size() != 6 && hex.size() != 8) {
        return false;
    }
    uint64_t value = 0;
    for (char c : hex) {
        value <<= 4;
        if (c >= '0' && c <= '9') {
            value |= static_cast<uint64_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            value |= static_cast<uint64_t>(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            value |= static_cast<uint64_t>(c - 'A' + 10);
        } else {
            return false;
        }
    }
    if (hex.size() == 8) {
        out[0] = static_cast<float>((value >> 16) & 0xFF) / 255.0f;
        out[1] = static_cast<float>((value >> 8) & 0xFF) / 255.0f;
        out[2] = static_cast<float>(value & 0xFF) / 255.0f;
        out[3] = static_cast<float>((value >> 24) & 0xFF) / 255.0f;
    } else {
        out[0] = static_cast<float>((value >> 16) & 0xFF) / 255.0f;
        out[1] = static_cast<float>((value >> 8) & 0xFF) / 255.0f;
        out[2] = static_cast<float>(value & 0xFF) / 255.0f;
        out[3] = 1.0f;
    }
    return true;
}

// ---------------- XComponent 生命周期回调 ----------------

void OnSurfaceCreatedCB(OH_NativeXComponent *component, void *window) {
    CanvasGLRenderer *renderer = GetOrCreateRenderer(GetXComponentId(component));
    if (renderer != nullptr) {
        renderer->OnSurfaceCreated(component, window);
    }
}

void OnSurfaceChangedCB(OH_NativeXComponent *component, void *window) {
    CanvasGLRenderer *renderer = GetOrCreateRenderer(GetXComponentId(component));
    if (renderer != nullptr) {
        renderer->OnSurfaceChanged(component, window);
    }
}

void OnSurfaceDestroyedCB(OH_NativeXComponent *component, void *window) {
    (void)window;
    const std::string id = GetXComponentId(component);
    // 不能用 GetOrCreate：销毁回调不应该凭空造一个 renderer 再析构
    CanvasGLRenderer *renderer = FindRenderer(id);
    if (renderer != nullptr) {
        renderer->OnSurfaceDestroyed();
    }
    RemoveRenderer(id);
}

void DispatchTouchEventCB(OH_NativeXComponent *component, void *window) {
    DispatchCanvasGLTouch(component, window);
}

OH_NativeXComponent_Callback g_canvasCallback = {
    .OnSurfaceCreated = OnSurfaceCreatedCB,
    .OnSurfaceChanged = OnSurfaceChangedCB,
    .OnSurfaceDestroyed = OnSurfaceDestroyedCB,
    .DispatchTouchEvent = DispatchTouchEventCB,
};

} // namespace

int32_t RegisterCanvasGLXComponent(OH_NativeXComponent *component) {
    if (component == nullptr) {
        LOG_ERROR("%{public}s", "RegisterCanvasGLXComponent: component is null");
        return -1;
    }
    const std::string id = GetXComponentId(component);
    if (id.empty()) {
        LOG_ERROR("%{public}s", "RegisterCanvasGLXComponent: get xcomponent id failed");
        return -1;
    }
    // 提前创建渲染器，避免首帧丢失
    GetOrCreateRenderer(id);
    if (OH_NativeXComponent_RegisterCallback(component, &g_canvasCallback) !=
        OH_NATIVEXCOMPONENT_RESULT_SUCCESS) {
        LOG_ERROR("%{public}s", "OH_NativeXComponent_RegisterCallback failed");
        return -1;
    }
    LOG_INFO("CanvasGLView registered, xcomponent id: %{public}s", id.c_str());
    return 0;
}

void SetCanvasGLClearColor(const std::string &xComponentId, const std::string &color) {
    float rgba[4] = {1.0f, 0.0f, 0.0f, 1.0f};
    if (!ParseHexColor(color, rgba)) {
        LOG_ERROR("invalid clearColor: %{public}s", color.c_str());
        return;
    }
    // 颜色可能在 Surface 创建前设置，此时先创建渲染器缓存颜色
    CanvasGLRenderer *renderer = GetOrCreateRenderer(xComponentId);
    if (renderer != nullptr) {
        renderer->SetClearColor(rgba);
    }
}

void SetCanvasGLScene(const std::string &xComponentId, const std::string &sceneJson) {
    CanvasGLRenderer *renderer = GetOrCreateRenderer(xComponentId);
    if (renderer != nullptr) {
        renderer->SetScene(sceneJson);
    }
}

void SetCanvasGLBackend(const std::string &xComponentId, int32_t mode) {
    CanvasGLRenderer *renderer = GetOrCreateRenderer(xComponentId);
    if (renderer != nullptr) {
        renderer->SetBackend(mode);
    }
}

void DispatchCanvasGLTouch(OH_NativeXComponent *component, void *window) {
    if (component == nullptr || window == nullptr) {
        return;
    }
    CanvasGLRenderer *renderer = FindRenderer(GetXComponentId(component));
    if (renderer == nullptr) {
        return;
    }
    OH_NativeXComponent_TouchEvent event{};
    if (OH_NativeXComponent_GetTouchEvent(component, window, &event) !=
        OH_NATIVEXCOMPONENT_RESULT_SUCCESS) {
        return;
    }
    renderer->DispatchTouch(event);
}

void SetCanvasGLTouch(const std::string &xComponentId, int32_t phase, int64_t timestampMs,
                      const std::vector<int32_t> &ids, const std::vector<float> &xs,
                      const std::vector<float> &ys) {
    CanvasGLRenderer *renderer = FindRenderer(xComponentId);
    if (renderer == nullptr) {
        return;
    }
    renderer->Touch(phase, timestampMs, ids, xs, ys);
}

bool AdvanceCanvasGL(const std::string &xComponentId, float dtSeconds) {
    CanvasGLRenderer *renderer = FindRenderer(xComponentId);
    if (renderer == nullptr) {
        return false;
    }
    return renderer->Advance(dtSeconds);
}

bool IsCanvasGLAnimating(const std::string &xComponentId) {
    CanvasGLRenderer *renderer = FindRenderer(xComponentId);
    return renderer != nullptr && renderer->IsAnimating();
}

bool IsCanvasGLScene3D(const std::string &xComponentId) {
    CanvasGLRenderer *renderer = FindRenderer(xComponentId);
    return renderer != nullptr && renderer->SceneHas3D();
}

bool GetCanvasGLOrbitCamera(const std::string &xComponentId, float *yawDeg, float *pitchDeg,
                            float *zoom, float *panX, float *panY) {
    CanvasGLRenderer *renderer = FindRenderer(xComponentId);
    if (renderer == nullptr || !renderer->SceneHas3D()) {
        return false;
    }
    return renderer->GetOrbitCamera(yawDeg, pitchDeg, zoom, panX, panY);
}

void SetCanvasGLPixelRatio(const std::string &xComponentId, float ratio) {
    CanvasGLRenderer *renderer = GetOrCreateRenderer(xComponentId);
    if (renderer != nullptr) {
        renderer->SetPixelRatio(ratio);
    }
}

napi_value NapiSetCanvasClearColor(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2] = {nullptr};
    if (napi_get_cb_info(env, info, &argc, args, nullptr, nullptr) != napi_ok || argc < 2) {
        LOG_ERROR("%{public}s", "setCanvasClearColor: invalid arguments");
        return nullptr;
    }
    char idBuffer[OH_XCOMPONENT_ID_LEN_MAX + 1] = {'\0'};
    size_t idLength = 0;
    if (napi_get_value_string_utf8(env, args[0], idBuffer, sizeof(idBuffer), &idLength) != napi_ok) {
        return nullptr;
    }
    char colorBuffer[32] = {'\0'};
    size_t colorLength = 0;
    if (napi_get_value_string_utf8(env, args[1], colorBuffer, sizeof(colorBuffer), &colorLength) !=
        napi_ok) {
        return nullptr;
    }
    SetCanvasGLClearColor(std::string(idBuffer, idLength), std::string(colorBuffer, colorLength));
    return nullptr;
}

napi_value NapiSetCanvasScene(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2] = {nullptr};
    if (napi_get_cb_info(env, info, &argc, args, nullptr, nullptr) != napi_ok || argc < 2) {
        LOG_ERROR("%{public}s", "setCanvasScene: invalid arguments");
        return nullptr;
    }
    char idBuffer[OH_XCOMPONENT_ID_LEN_MAX + 1] = {'\0'};
    size_t idLength = 0;
    if (napi_get_value_string_utf8(env, args[0], idBuffer, sizeof(idBuffer), &idLength) != napi_ok) {
        return nullptr;
    }
    size_t jsonLength = 0;
    if (napi_get_value_string_utf8(env, args[1], nullptr, 0, &jsonLength) != napi_ok) {
        return nullptr;
    }
    std::string sceneJson(jsonLength + 1, '\0');
    if (napi_get_value_string_utf8(env, args[1], &sceneJson[0], jsonLength + 1, &jsonLength) !=
        napi_ok) {
        return nullptr;
    }
    sceneJson.resize(jsonLength);
    SetCanvasGLScene(std::string(idBuffer, idLength), sceneJson);
    return nullptr;
}

napi_value NapiSetCanvasPixelRatio(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2] = {nullptr};
    if (napi_get_cb_info(env, info, &argc, args, nullptr, nullptr) != napi_ok || argc < 2) {
        LOG_ERROR("%{public}s", "setCanvasPixelRatio: invalid arguments");
        return nullptr;
    }
    char idBuffer[OH_XCOMPONENT_ID_LEN_MAX + 1] = {'\0'};
    size_t idLength = 0;
    if (napi_get_value_string_utf8(env, args[0], idBuffer, sizeof(idBuffer), &idLength) != napi_ok) {
        return nullptr;
    }
    double ratio = 1.0;
    if (napi_get_value_double(env, args[1], &ratio) != napi_ok) {
        return nullptr;
    }
    SetCanvasGLPixelRatio(std::string(idBuffer, idLength), static_cast<float>(ratio));
    return nullptr;
}

napi_value NapiSetCanvasBackend(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2] = {nullptr};
    if (napi_get_cb_info(env, info, &argc, args, nullptr, nullptr) != napi_ok || argc < 2) {
        LOG_ERROR("%{public}s", "setCanvasBackend: invalid arguments");
        return nullptr;
    }
    char idBuffer[OH_XCOMPONENT_ID_LEN_MAX + 1] = {'\0'};
    size_t idLength = 0;
    if (napi_get_value_string_utf8(env, args[0], idBuffer, sizeof(idBuffer), &idLength) != napi_ok) {
        return nullptr;
    }
    int32_t mode = 2;
    if (napi_get_value_int32(env, args[1], &mode) != napi_ok) {
        return nullptr;
    }
    SetCanvasGLBackend(std::string(idBuffer, idLength), mode);
    return nullptr;
}

namespace {

napi_value BoolValue(napi_env env, bool value) {
    napi_value result = nullptr;
    napi_get_boolean(env, value, &result);
    return result;
}

} // namespace

napi_value NapiSetCanvasTouch(napi_env env, napi_callback_info info) {
    size_t argc = 6;
    napi_value args[6] = {nullptr};
    if (napi_get_cb_info(env, info, &argc, args, nullptr, nullptr) != napi_ok || argc < 6) {
        LOG_ERROR("%{public}s", "setCanvasTouch: invalid arguments");
        return nullptr;
    }
    char idBuffer[OH_XCOMPONENT_ID_LEN_MAX + 1] = {'\0'};
    size_t idLength = 0;
    if (napi_get_value_string_utf8(env, args[0], idBuffer, sizeof(idBuffer), &idLength) != napi_ok) {
        return nullptr;
    }
    int32_t phase = 1;
    if (napi_get_value_int32(env, args[1], &phase) != napi_ok) {
        return nullptr;
    }
    double timestamp_ms = 0.0;
    if (napi_get_value_double(env, args[2], &timestamp_ms) != napi_ok) {
        return nullptr;
    }
    uint32_t count = 0;
    if (napi_get_array_length(env, args[3], &count) != napi_ok) {
        return nullptr;
    }
    std::vector<int32_t> ids(count);
    std::vector<float> xs(count);
    std::vector<float> ys(count);
    for (uint32_t i = 0; i < count; ++i) {
        napi_value element = nullptr;
        if (napi_get_element(env, args[3], i, &element) != napi_ok ||
            napi_get_value_int32(env, element, &ids[i]) != napi_ok) {
            return nullptr;
        }
        if (napi_get_element(env, args[4], i, &element) != napi_ok) {
            return nullptr;
        }
        double x = 0.0;
        if (napi_get_value_double(env, element, &x) != napi_ok) {
            return nullptr;
        }
        xs[i] = static_cast<float>(x);
        if (napi_get_element(env, args[5], i, &element) != napi_ok) {
            return nullptr;
        }
        double y = 0.0;
        if (napi_get_value_double(env, element, &y) != napi_ok) {
            return nullptr;
        }
        ys[i] = static_cast<float>(y);
    }
    SetCanvasGLTouch(std::string(idBuffer, idLength), phase, static_cast<int64_t>(timestamp_ms),
                     ids, xs, ys);
    return nullptr;
}

napi_value NapiAdvanceCanvas(napi_env env, napi_callback_info info) {
    size_t argc = 2;
    napi_value args[2] = {nullptr};
    if (napi_get_cb_info(env, info, &argc, args, nullptr, nullptr) != napi_ok || argc < 2) {
        LOG_ERROR("%{public}s", "advanceCanvas: invalid arguments");
        return BoolValue(env, false);
    }
    char idBuffer[OH_XCOMPONENT_ID_LEN_MAX + 1] = {'\0'};
    size_t idLength = 0;
    if (napi_get_value_string_utf8(env, args[0], idBuffer, sizeof(idBuffer), &idLength) != napi_ok) {
        return BoolValue(env, false);
    }
    double dt = 0.0;
    if (napi_get_value_double(env, args[1], &dt) != napi_ok) {
        return BoolValue(env, false);
    }
    const bool more = AdvanceCanvasGL(std::string(idBuffer, idLength), static_cast<float>(dt));
    return BoolValue(env, more);
}

napi_value NapiIsCanvasScene3D(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1] = {nullptr};
    if (napi_get_cb_info(env, info, &argc, args, nullptr, nullptr) != napi_ok || argc < 1) {
        return BoolValue(env, false);
    }
    char idBuffer[OH_XCOMPONENT_ID_LEN_MAX + 1] = {'\0'};
    size_t idLength = 0;
    if (napi_get_value_string_utf8(env, args[0], idBuffer, sizeof(idBuffer), &idLength) != napi_ok) {
        return BoolValue(env, false);
    }
    return BoolValue(env, IsCanvasGLScene3D(std::string(idBuffer, idLength)));
}

/** 返回 [yaw, pitch, zoom, panX, panY] 或 null（2D 场景），供调试与自动化断言 */
napi_value NapiGetCanvasOrbitCamera(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1] = {nullptr};
    if (napi_get_cb_info(env, info, &argc, args, nullptr, nullptr) != napi_ok || argc < 1) {
        napi_value null_value = nullptr;
        napi_get_null(env, &null_value);
        return null_value;
    }
    char idBuffer[OH_XCOMPONENT_ID_LEN_MAX + 1] = {'\0'};
    size_t idLength = 0;
    if (napi_get_value_string_utf8(env, args[0], idBuffer, sizeof(idBuffer), &idLength) != napi_ok) {
        napi_value null_value = nullptr;
        napi_get_null(env, &null_value);
        return null_value;
    }
    float yaw = 0.0f;
    float pitch = 0.0f;
    float zoom = 1.0f;
    float pan_x = 0.0f;
    float pan_y = 0.0f;
    if (!GetCanvasGLOrbitCamera(std::string(idBuffer, idLength), &yaw, &pitch, &zoom, &pan_x,
                                &pan_y)) {
        napi_value null_value = nullptr;
        napi_get_null(env, &null_value);
        return null_value;
    }
    napi_value result = nullptr;
    if (napi_create_array_with_length(env, 5, &result) != napi_ok) {
        napi_value null_value = nullptr;
        napi_get_null(env, &null_value);
        return null_value;
    }
    const float values[5] = {yaw, pitch, zoom, pan_x, pan_y};
    for (uint32_t i = 0; i < 5; ++i) {
        napi_value element = nullptr;
        napi_create_double(env, values[i], &element);
        napi_set_element(env, result, i, element);
    }
    return result;
}

napi_value NapiIsCanvasAnimating(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1] = {nullptr};
    if (napi_get_cb_info(env, info, &argc, args, nullptr, nullptr) != napi_ok || argc < 1) {
        return BoolValue(env, false);
    }
    char idBuffer[OH_XCOMPONENT_ID_LEN_MAX + 1] = {'\0'};
    size_t idLength = 0;
    if (napi_get_value_string_utf8(env, args[0], idBuffer, sizeof(idBuffer), &idLength) != napi_ok) {
        return BoolValue(env, false);
    }
    return BoolValue(env, IsCanvasGLAnimating(std::string(idBuffer, idLength)));
}

void ReleaseAllCanvasGLRenderers() {
    std::unordered_map<std::string, std::unique_ptr<CanvasGLRenderer>> renderers;
    {
        std::lock_guard<std::mutex> lock(g_rendererMutex);
        renderers.swap(g_renderers);
    }
    renderers.clear();
}