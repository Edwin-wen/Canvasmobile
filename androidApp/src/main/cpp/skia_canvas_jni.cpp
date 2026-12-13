#include <android/bitmap.h>
#include <android/log.h>
#include <jni.h>

#include "canvas_core.h"

/*
 * Android 侧桥接：只做 JNI 参数转换与 Bitmap 内存交接。
 * 所有绘制语义都在 canvasCore（与 iOS / 鸿蒙共用同一份实现）。
 */
namespace {

constexpr const char *kTag = "CanvasGLView";

skc_canvas *FromHandle(jlong handle) {
    return reinterpret_cast<skc_canvas *>(handle);
}

void LogError(const char *message, const char *detail) {
    __android_log_print(ANDROID_LOG_ERROR, kTag, "%s: %s", message, detail == nullptr ? "" : detail);
}

} // namespace

extern "C" {

JNIEXPORT jlong JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeCreate(JNIEnv *env, jobject thiz) {
    (void)env;
    (void)thiz;
    return reinterpret_cast<jlong>(skc_create());
}

JNIEXPORT void JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeDestroy(JNIEnv *env, jobject thiz,
                                                                jlong handle) {
    (void)env;
    (void)thiz;
    skc_destroy(FromHandle(handle));
}

JNIEXPORT void JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeSetSize(JNIEnv *env, jobject thiz,
                                                                jlong handle, jint width,
                                                                jint height, jfloat dpr) {
    (void)env;
    (void)thiz;
    skc_set_size(FromHandle(handle), width, height, dpr);
}

JNIEXPORT void JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeSetClearColor(JNIEnv *env, jobject thiz,
                                                                      jlong handle, jint argb) {
    (void)env;
    (void)thiz;
    skc_set_clear_color(FromHandle(handle), static_cast<uint32_t>(argb));
}

JNIEXPORT void JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeSetScene(JNIEnv *env, jobject thiz,
                                                                 jlong handle, jstring scene) {
    (void)thiz;
    skc_canvas *canvas = FromHandle(handle);
    if (canvas == nullptr || scene == nullptr) {
        return;
    }
    const char *json = env->GetStringUTFChars(scene, nullptr);
    if (json == nullptr) {
        return;
    }
    skc_set_scene(canvas, json);
    env->ReleaseStringUTFChars(scene, json);
    const char *error = skc_last_error(canvas);
    if (error != nullptr && error[0] != '\0') {
        LogError("setScene failed", error);
    }
}

JNIEXPORT jboolean JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeRenderBitmap(JNIEnv *env, jobject thiz,
                                                                     jlong handle, jobject bitmap) {
    (void)env;
    (void)thiz;
    skc_canvas *canvas = FromHandle(handle);
    if (canvas == nullptr || bitmap == nullptr) {
        return JNI_FALSE;
    }

    AndroidBitmapInfo info{};
    if (AndroidBitmap_getInfo(env, bitmap, &info) != ANDROID_BITMAP_RESULT_SUCCESS) {
        LogError("AndroidBitmap_getInfo failed", "");
        return JNI_FALSE;
    }
    if (info.format != ANDROID_BITMAP_FORMAT_RGBA_8888) {
        LogError("bitmap must be ARGB_8888", "");
        return JNI_FALSE;
    }

    void *pixels = nullptr;
    if (AndroidBitmap_lockPixels(env, bitmap, &pixels) != ANDROID_BITMAP_RESULT_SUCCESS ||
        pixels == nullptr) {
        LogError("AndroidBitmap_lockPixels failed", "");
        return JNI_FALSE;
    }

    const bool ok = skc_render_raster(canvas, pixels, static_cast<int32_t>(info.stride),
                                      static_cast<int32_t>(info.width),
                                      static_cast<int32_t>(info.height));
    AndroidBitmap_unlockPixels(env, bitmap);

    if (!ok) {
        LogError("render failed", skc_last_error(canvas));
    }
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeSetBackend(JNIEnv *env, jobject thiz,
                                                                   jlong handle, jint backend) {
    (void)env;
    (void)thiz;
    skc_set_backend(FromHandle(handle), static_cast<skc_backend>(backend));
}

JNIEXPORT jint JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeBackendInUse(JNIEnv *env, jobject thiz,
                                                                     jlong handle) {
    (void)env;
    (void)thiz;
    return static_cast<jint>(skc_get_backend(FromHandle(handle)));
}

JNIEXPORT jboolean JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeAttachGl(JNIEnv *env, jobject thiz,
                                                                 jlong handle) {
    (void)env;
    (void)thiz;
    skc_canvas *canvas = FromHandle(handle);
    if (canvas == nullptr) {
        return JNI_FALSE;
    }
    const bool attached = skc_attach_gl(canvas);
    if (!attached) {
        LogError("attach GL failed", skc_last_error(canvas));
    }
    return attached ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeRenderGl(JNIEnv *env, jobject thiz,
                                                                 jlong handle, jint fbo_id,
                                                                 jint width, jint height) {
    (void)env;
    (void)thiz;
    skc_canvas *canvas = FromHandle(handle);
    if (canvas == nullptr) {
        return JNI_FALSE;
    }
    const bool ok = skc_render_gl(canvas, static_cast<uint32_t>(fbo_id), width, height);
    if (!ok) {
        LogError("render GL failed", skc_last_error(canvas));
    }
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeDetachGpu(JNIEnv *env, jobject thiz,
                                                                  jlong handle) {
    (void)env;
    (void)thiz;
    skc_detach_gpu(FromHandle(handle));
}

JNIEXPORT jstring JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeLastError(JNIEnv *env, jobject thiz,
                                                                  jlong handle) {
    (void)thiz;
    return env->NewStringUTF(skc_last_error(FromHandle(handle)));
}

JNIEXPORT jboolean JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeTouch(JNIEnv *env, jobject thiz,
                                                              jlong handle, jint phase,
                                                              jlong timestamp_ms,
                                                              jintArray ids, jfloatArray xs,
                                                              jfloatArray ys) {
    (void)thiz;
    skc_canvas *canvas = FromHandle(handle);
    if (canvas == nullptr || ids == nullptr || xs == nullptr || ys == nullptr) {
        return JNI_FALSE;
    }
    const jsize count = env->GetArrayLength(ids);
    bool changed = false;
    if (count <= 0) {
        changed = skc_touch(canvas, static_cast<skc_touch_phase>(phase), timestamp_ms, nullptr,
                            nullptr, nullptr, 0);
    } else {
        jint *ids_elements = env->GetIntArrayElements(ids, nullptr);
        jfloat *xs_elements = env->GetFloatArrayElements(xs, nullptr);
        jfloat *ys_elements = env->GetFloatArrayElements(ys, nullptr);
        changed = skc_touch(canvas, static_cast<skc_touch_phase>(phase), timestamp_ms, ids_elements,
                            xs_elements, ys_elements, static_cast<int32_t>(count));
        env->ReleaseIntArrayElements(ids, ids_elements, JNI_ABORT);
        env->ReleaseFloatArrayElements(xs, xs_elements, JNI_ABORT);
        env->ReleaseFloatArrayElements(ys, ys_elements, JNI_ABORT);
    }
    if (phase == SKC_TOUCH_END && count <= 0) {
        // 手指全部抬起后打一条相机快照：自动化脚本用 logcat 断言手势结果
        if (skc_scene_has_3d(canvas)) {
            float yaw = 0.0f;
            float pitch = 0.0f;
            float zoom = 1.0f;
            float pan_x = 0.0f;
            float pan_y = 0.0f;
            skc_get_camera3d(canvas, &yaw, &pitch, &zoom, &pan_x, &pan_y);
            __android_log_print(ANDROID_LOG_INFO, kTag,
                                "camera3d yaw=%.2f pitch=%.2f zoom=%.3f panX=%.2f panY=%.2f", yaw,
                                pitch, zoom, pan_x, pan_y);
        } else {
            float scale = 1.0f;
            float offset_x = 0.0f;
            float offset_y = 0.0f;
            skc_get_camera(canvas, &scale, &offset_x, &offset_y);
            __android_log_print(ANDROID_LOG_INFO, kTag, "camera scale=%.3f x=%.2f y=%.2f", scale,
                                offset_x, offset_y);
        }
    }
    return changed ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeAdvance(JNIEnv *env, jobject thiz,
                                                                jlong handle, jfloat dt_seconds) {
    (void)env;
    (void)thiz;
    return skc_advance(FromHandle(handle), dt_seconds) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeIsAnimating(JNIEnv *env, jobject thiz,
                                                                   jlong handle) {
    (void)env;
    (void)thiz;
    return skc_is_animating(FromHandle(handle)) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeResetCamera(JNIEnv *env, jobject thiz,
                                                                    jlong handle) {
    (void)env;
    (void)thiz;
    skc_reset_camera(FromHandle(handle));
}

JNIEXPORT jfloatArray JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeGetCamera(JNIEnv *env, jobject thiz,
                                                                  jlong handle) {
    (void)thiz;
    float scale = 1.0f;
    float offset_x = 0.0f;
    float offset_y = 0.0f;
    skc_get_camera(FromHandle(handle), &scale, &offset_x, &offset_y);
    jfloatArray result = env->NewFloatArray(3);
    if (result != nullptr) {
        const jfloat values[3] = {scale, offset_x, offset_y};
        env->SetFloatArrayRegion(result, 0, 3, values);
    }
    return result;
}

JNIEXPORT jfloatArray JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeGetCamera3D(JNIEnv *env, jobject thiz,
                                                                    jlong handle) {
    (void)thiz;
    float yaw = 0.0f;
    float pitch = 0.0f;
    float zoom = 1.0f;
    float pan_x = 0.0f;
    float pan_y = 0.0f;
    skc_get_camera3d(FromHandle(handle), &yaw, &pitch, &zoom, &pan_x, &pan_y);
    jfloatArray result = env->NewFloatArray(5);
    if (result != nullptr) {
        const jfloat values[5] = {yaw, pitch, zoom, pan_x, pan_y};
        env->SetFloatArrayRegion(result, 0, 5, values);
    }
    return result;
}

JNIEXPORT jboolean JNICALL
Java_com_edwin_glfwmobile_expandview_CanvasNative_nativeSceneHas3D(JNIEnv *env, jobject thiz,
                                                                   jlong handle) {
    (void)env;
    (void)thiz;
    return skc_scene_has_3d(FromHandle(handle)) ? JNI_TRUE : JNI_FALSE;
}

} // extern "C"