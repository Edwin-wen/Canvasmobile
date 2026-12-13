#ifndef KUIKLY_CANVAS_GL_RENDER_H
#define KUIKLY_CANVAS_GL_RENDER_H

#include <ace/xcomponent/native_interface_xcomponent.h>
#include <napi/native_api.h>

#include <string>
#include <vector>

/**
 * 画布渲染器（对应 Kuikly 侧 viewName = "CanvasGLView"）。
 *
 * 通过 XComponent(SURFACE) 提供的 Surface，用 EGL + OpenGL ES 3.0 把
 * canvas_core（C++ / Skia）光栅化出的 RGBA 缓冲上传成纹理并铺满屏幕。
 * 与 Android / iOS 共用同一份 Skia 绘制实现。
 */

/** 注册 XComponent 生命周期回调（在 napi module 的 Init 中调用） */
int32_t RegisterCanvasGLXComponent(OH_NativeXComponent *component);

/** 设置指定 XComponent 的画布清屏颜色，color 支持 #AARRGGBB / #RRGGBB */
void SetCanvasGLClearColor(const std::string &xComponentId, const std::string &color);

/** 设置指定 XComponent 的绘制指令（JSON，格式见 shared 侧 CanvasScene） */
void SetCanvasGLScene(const std::string &xComponentId, const std::string &sceneJson);

/** 设置指定 XComponent 的像素密度（XComponent 尺寸是物理像素，scene 坐标是 vp） */
void SetCanvasGLPixelRatio(const std::string &xComponentId, float ratio);

/**
 * XComponent 原生触摸分发（OH_NativeXComponent_Callback.DispatchTouchEvent 的入口）。
 * SURFACE 类型的 XComponent 上 ArkTS 的 .onTouch 不可靠，触摸统一走原生回调。
 */
void DispatchCanvasGLTouch(OH_NativeXComponent *component, void *window);

/** 设置绘制后端：0=raster 1=gpu 2=auto */
void SetCanvasGLBackend(const std::string &xComponentId, int32_t mode);

/**
 * 喂入一次触摸事件（相机/手势逻辑在 canvas_core 内，与 Android / iOS 同一份实现）。
 * ids/xs/ys 为本次事件后仍按下的全部触点，坐标单位 vp（= 逻辑像素）。
 */
void SetCanvasGLTouch(const std::string &xComponentId, int32_t phase, int64_t timestampMs,
                      const std::vector<int32_t> &ids, const std::vector<float> &xs,
                      const std::vector<float> &ys);

/** 推进惯性动画；返回 false 表示动画结束 */
bool AdvanceCanvasGL(const std::string &xComponentId, float dtSeconds);

/** 是否正在惯性滑动 */
bool IsCanvasGLAnimating(const std::string &xComponentId);

/**
 * 当前 scene 是否含 3D 图元（cube / axes）。
 * 3D 场景的相机是轨道相机（yaw/pitch/zoom/pan），2D 场景仍是 scale/offset。
 */
bool IsCanvasGLScene3D(const std::string &xComponentId);

/** 3D 相机快照；场景不含 3D 图元时返回 false 且不写 out */
bool GetCanvasGLOrbitCamera(const std::string &xComponentId, float *yawDeg, float *pitchDeg,
                            float *zoom, float *panX, float *panY);

/** napi 导出 */
napi_value NapiSetCanvasClearColor(napi_env env, napi_callback_info info);
napi_value NapiSetCanvasScene(napi_env env, napi_callback_info info);
napi_value NapiSetCanvasPixelRatio(napi_env env, napi_callback_info info);
napi_value NapiSetCanvasBackend(napi_env env, napi_callback_info info);
napi_value NapiSetCanvasTouch(napi_env env, napi_callback_info info);
napi_value NapiAdvanceCanvas(napi_env env, napi_callback_info info);
napi_value NapiIsCanvasAnimating(napi_env env, napi_callback_info info);
napi_value NapiIsCanvasScene3D(napi_env env, napi_callback_info info);
napi_value NapiGetCanvasOrbitCamera(napi_env env, napi_callback_info info);

/** 释放全部渲染资源 */
void ReleaseAllCanvasGLRenderers();

#endif // KUIKLY_CANVAS_GL_RENDER_H