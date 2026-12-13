#import "CanvasGLView.h"
#import <OpenKuiklyIOSRender/KRComponentDefine.h>

#import <QuartzCore/CAMetalLayer.h>
#import <QuartzCore/QuartzCore.h>
#import <canvas_core/canvas_core.h>

/* 默认清屏颜色：不透明红色（与 Android / Web 保持一致） */
static const uint32_t kKRCanvasDefaultArgb = 0xFFFF0000u;

/*
 * 真机自动化验证用的相机状态文件。
 * UI 测试通过 launchEnvironment 设置 CANVAS_CAMERA_LOG=1 时，每次相机快照追加一行
 * 到 Documents/canvas_camera3d.log，测试结束用 devicectl 从 App 容器拉取。
 * 不设置环境变量时完全不落盘，正常使用无副作用。
 */
static BOOL KRCanvasCameraLogEnabled(void) {
    return getenv("CANVAS_CAMERA_LOG") != NULL;
}

static NSString *KRCanvasCameraLogPath(void) {
    NSArray<NSString *> *paths =
        NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES);
    return paths.count > 0 ? [paths[0] stringByAppendingPathComponent:@"canvas_camera3d.log"] : nil;
}

static void KRCanvasAppendCameraLog(float yaw, float pitch, float zoom, float panX, float panY) {
    if (!KRCanvasCameraLogEnabled()) {
        return;
    }
    NSString *path = KRCanvasCameraLogPath();
    if (path.length == 0) {
        return;
    }
    NSString *line = [NSString stringWithFormat:@"%.4f %.4f %.4f %.4f %.4f\n", yaw, pitch,
                                                zoom, panX, panY];
    FILE *file = fopen(path.UTF8String, "a");
    if (file == NULL) {
        return;
    }
    fputs(line.UTF8String, file);
    fclose(file);
}

@interface CanvasGLView () {
    skc_canvas *_core;      // C++ 绘制核心（与 Android / 鸿蒙同一份实现）
    uint8_t *_pixels;       // raster：RGBA8888 光栅缓冲
    size_t _pixelWidth;
    size_t _pixelHeight;
    BOOL _readyEventFired;

    // gpu：CAMetalLayer 交给 canvas_core，MTLDevice / CommandQueue / present 都在 core 内完成
    CAMetalLayer *_metalLayer;
    BOOL _gpuAttached;
    BOOL _useGpu;

    // 惯性滑动用的逐帧驱动（与 Android 的 Choreographer / Web 的 rAF 对齐）
    CADisplayLink *_displayLink;
    CFTimeInterval _lastFrameTimestamp;
}

/* 相机快照日志：3D 场景输出 camera3d(yaw/pitch/zoom/pan)，否则输出 camera(scale/offset) */
- (void)p_logCamera:(NSString *)reason;

/* 对应 Kuikly 侧 attr { clearColor("...") }，兼容旧用法 */
@property (nonatomic, copy) NSString *css_clearColor;

/* 对应 Kuikly 侧 attr { scene(...) }，统一绘制指令（JSON） */
@property (nonatomic, copy) NSString *css_scene;

/* 对应 Kuikly 侧 attr { backend(...) }：raster / gpu / auto */
@property (nonatomic, copy) NSString *css_backend;

/* 对应 Kuikly 侧 event { onReady { } } */
@property (nonatomic, strong) KuiklyRenderCallback css_onReady;

@end

@implementation CanvasGLView

@synthesize hr_rootView;

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        if (KRCanvasCameraLogEnabled()) {
            [@"" writeToFile:KRCanvasCameraLogPath() atomically:YES
                    encoding:NSUTF8StringEncoding
                       error:nil];
        }
        _core = skc_create();
        // 多指手势的前提：必须允许一个视图同时接收多个触摸
        self.multipleTouchEnabled = YES;
        self.backgroundColor = [self p_uiColorFromArgb:kKRCanvasDefaultArgb];
        self.layer.contentsGravity = kCAGravityResize;
        self.layer.magnificationFilter = kCAFilterNearest;
    }
    return self;
}

- (void)dealloc {
    [self p_stopDisplayLink];
    if (_core != NULL) {
        skc_destroy(_core);
        _core = NULL;
    }
    free(_pixels);
    _pixels = NULL;
}

- (void)layoutSubviews {
    [super layoutSubviews];
    [self p_render];
}

#pragma mark - 触摸 / 手势

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    [self p_feedTouches:event phase:SKC_TOUCH_BEGIN];
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    [self p_feedTouches:event phase:SKC_TOUCH_MOVE];
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    [self p_feedTouches:event phase:SKC_TOUCH_END];
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    [self p_feedTouches:event phase:SKC_TOUCH_CANCEL];
}

/**
 * 把 UIKit 的触摸归一成「事件后仍按下的触点列表」喂给 canvas_core。
 * 坐标是视图内的点（pt = 逻辑像素），timestamp_ms 用单调时钟秒 ×1000。
 */
- (void)p_feedTouches:(UIEvent *)event phase:(skc_touch_phase)phase {
    [self p_ensureCore];
    if (_core == NULL) {
        return;
    }
    enum { kMaxTouches = 16 };
    int32_t ids[kMaxTouches];
    float xs[kMaxTouches];
    float ys[kMaxTouches];
    int32_t count = 0;
    for (UITouch *touch in event.allTouches) {
        if (touch.phase == UITouchPhaseEnded || touch.phase == UITouchPhaseCancelled) {
            continue;
        }
        if (count >= kMaxTouches) {
            break;
        }
        const CGPoint point = [touch locationInView:self];
        ids[count] = (int32_t)touch.hash;
        xs[count] = (float)point.x;
        ys[count] = (float)point.y;
        count += 1;
    }

    const int64_t timestamp_ms = (int64_t)(event.timestamp * 1000.0);
    skc_touch(_core, phase, timestamp_ms, ids, xs, ys, count);

    if (phase == SKC_TOUCH_END && count == 0) {
        [self p_logCamera:@"release"];
    }

    [self p_render];
    // 只有惯性动画才需要逐帧驱动；普通 MOVE 每帧已由 p_render 重绘，
    // 频繁启停 display link 会在每个 MOVE 后打一条伪 fling-end 日志。
    if (skc_is_animating(_core)) {
        [self p_startDisplayLinkIfNeeded];
    }
}

#pragma mark - 惯性滑动

- (void)p_startDisplayLinkIfNeeded {
    if (_displayLink != nil) {
        return;
    }
    _lastFrameTimestamp = 0;
    _displayLink = [CADisplayLink displayLinkWithTarget:self selector:@selector(p_onFrame:)];
    [_displayLink addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
}

- (void)p_stopDisplayLink {
    [_displayLink invalidate];
    _displayLink = nil;
    _lastFrameTimestamp = 0;
}

- (void)p_onFrame:(CADisplayLink *)link {
    if (_core == NULL) {
        [self p_stopDisplayLink];
        return;
    }
    const CFTimeInterval now = link.timestamp;
    float dt = _lastFrameTimestamp == 0 ? (1.0f / 60.0f) : (float)(now - _lastFrameTimestamp);
    if (dt > 0.05f) {
        dt = 0.05f;
    }
    _lastFrameTimestamp = now;

    const bool more = skc_advance(_core, dt);
    [self p_render];
    if (!more) {
        [self p_logCamera:@"fling-end"];
        [self p_stopDisplayLink];
    }
}

/** 相机快照：3D 场景打轨道相机（yaw/pitch/zoom/pan），2D 场景保持 scale/offset */
- (void)p_logCamera:(NSString *)reason {
    if (_core == NULL) {
        return;
    }
    if (skc_scene_has_3d(_core)) {
        float yaw = 0.0f;
        float pitch = 0.0f;
        float zoom = 1.0f;
        float pan_x = 0.0f;
        float pan_y = 0.0f;
        skc_get_camera3d(_core, &yaw, &pitch, &zoom, &pan_x, &pan_y);
        NSLog(@"[CanvasGLView] camera3d(%@) yaw=%.2f pitch=%.2f zoom=%.3f panX=%.2f panY=%.2f",
              reason, yaw, pitch, zoom, pan_x, pan_y);
        KRCanvasAppendCameraLog(yaw, pitch, zoom, pan_x, pan_y);
        return;
    }
    float scale = 1.0f;
    float offset_x = 0.0f;
    float offset_y = 0.0f;
    skc_get_camera(_core, &scale, &offset_x, &offset_y);
    NSLog(@"[CanvasGLView] camera(%@) scale=%.3f x=%.2f y=%.2f", reason, scale, offset_x, offset_y);
}

#pragma mark - KuiklyRenderViewExportProtocol

- (void)hrv_setPropWithKey:(NSString *)propKey propValue:(id)propValue {
    KUIKLY_SET_CSS_COMMON_PROP;
}

- (void)hrv_callWithMethod:(NSString *)method params:(NSString *)params callback:(KuiklyRenderCallback)callback {
    KUIKLY_CALL_CSS_METHOD;
}

#pragma mark - css prop

- (void)setCss_clearColor:(NSString *)css_clearColor {
    _css_clearColor = [css_clearColor copy];
    uint32_t argb = kKRCanvasDefaultArgb;
    if (![self p_parseArgb:css_clearColor into:&argb]) {
        argb = kKRCanvasDefaultArgb;
    }
    [self p_ensureCore];
    if (_core != NULL) {
        skc_set_clear_color(_core, argb);
    }
    self.backgroundColor = [self p_uiColorFromArgb:argb];
    [self setNeedsLayout];
}

- (void)setCss_scene:(NSString *)css_scene {
    _css_scene = [css_scene copy];
    [self p_ensureCore];
    if (_core != NULL && css_scene.length > 0) {
        skc_set_scene(_core, css_scene.UTF8String);
    }
    [self setNeedsLayout];
}

- (void)setCss_backend:(NSString *)css_backend {
    _css_backend = [css_backend copy];
    [self p_ensureCore];
    if (_core == NULL) {
        return;
    }
    if ([css_backend isEqualToString:@"raster"]) {
        skc_set_backend(_core, SKC_BACKEND_RASTER);
        _useGpu = NO;
        _metalLayer.hidden = YES;
    } else {
        skc_set_backend(_core, [css_backend isEqualToString:@"gpu"] ? SKC_BACKEND_GPU
                                                                    : SKC_BACKEND_AUTO);
        _useGpu = YES;
        // 切回 GPU 时重新 attach，让 canvas_core 把 active backend 切到 gpu
        _gpuAttached = NO;
    }
    [self setNeedsLayout];
}

- (void)setCss_onReady:(KuiklyRenderCallback)css_onReady {
    _css_onReady = css_onReady;
    [self p_fireReadyIfNeeded];
}

#pragma mark - 渲染分发

- (void)p_ensureCore {
    if (_core == NULL) {
        _core = skc_create();
    }
}

- (void)p_render {
    CGSize size = self.bounds.size;
    if (size.width < 1.0 || size.height < 1.0) {
        return;
    }
    [self p_ensureCore];
    if (_core == NULL) {
        return;
    }

    if (_useGpu) {
        if ([self p_renderGpu]) {
            [self p_fireReadyIfNeeded];
            return;
        }
        NSLog(@"[CanvasGLView] GPU backend unavailable, fallback to raster");
        _useGpu = NO;
        _metalLayer.hidden = YES;
    }
    _metalLayer.hidden = YES;
    [self p_renderRaster];
}

#pragma mark - raster

- (void)p_renderRaster {
    CGSize size = self.bounds.size;
    CGFloat scale = self.contentScaleFactor > 0 ? self.contentScaleFactor : 1.0;
    size_t width = (size_t)lround(size.width * scale);
    size_t height = (size_t)lround(size.height * scale);
    if (width == 0 || height == 0) {
        return;
    }

    uint8_t *previousPixels = NULL;
    if (width != _pixelWidth || height != _pixelHeight) {
        uint8_t *newPixels = (uint8_t *)calloc(width * height * 4, 1);
        if (newPixels == NULL) {
            return;
        }
        previousPixels = _pixels;
        _pixels = newPixels;
        _pixelWidth = width;
        _pixelHeight = height;
        skc_set_size(_core, (int32_t)width, (int32_t)height, (float)scale);
    }

    if (!skc_render_raster(_core, _pixels, (int32_t)(width * 4), (int32_t)width, (int32_t)height)) {
        free(previousPixels);
        return;
    }

    CGDataProviderRef provider = CGDataProviderCreateWithData(NULL, _pixels, width * height * 4, NULL);
    if (provider == NULL) {
        free(previousPixels);
        return;
    }
    CGColorSpaceRef colorSpace = CGColorSpaceCreateDeviceRGB();
    CGImageRef image = CGImageCreate(width, height, 8, 32, width * 4, colorSpace,
                                     kCGImageAlphaPremultipliedLast | kCGBitmapByteOrderDefault,
                                     provider, NULL, false, kCGRenderingIntentDefault);
    CGColorSpaceRelease(colorSpace);
    CGDataProviderRelease(provider);

    if (image != NULL) {
        self.layer.contents = (__bridge id)image;
        CGImageRelease(image);
    }
    free(previousPixels);
    [self p_fireReadyIfNeeded];
}

#pragma mark - gpu (Metal)

/** 只负责创建 CAMetalLayer；device/queue/绘制/present 都由 canvas_core 内部完成 */
- (BOOL)p_setupMetalLayer {
    if (_metalLayer != nil) {
        return YES;
    }
    _metalLayer = [CAMetalLayer layer];
    _metalLayer.frame = self.bounds;
    _metalLayer.opaque = YES;
    _metalLayer.contentsScale = self.contentScaleFactor;
    [self.layer addSublayer:_metalLayer];
    return YES;
}

- (BOOL)p_renderGpu {
    if (![self p_setupMetalLayer]) {
        return NO;
    }
    if (!_gpuAttached) {
        _gpuAttached = skc_attach_metal(_core, (__bridge void *)_metalLayer);
        if (!_gpuAttached) {
            NSLog(@"[CanvasGLView] skc_attach_metal failed: %s", skc_last_error(_core));
            return NO;
        }
    }
    _metalLayer.hidden = NO;
    _metalLayer.frame = self.bounds;

    CGFloat scale = self.contentScaleFactor > 0 ? self.contentScaleFactor : 1.0;
    GLsizei width = (GLsizei)lround(self.bounds.size.width * scale);
    GLsizei height = (GLsizei)lround(self.bounds.size.height * scale);
    if (width <= 0 || height <= 0) {
        return NO;
    }
    skc_set_size(_core, (int32_t)width, (int32_t)height, (float)scale);

    if (!skc_render_metal(_core, (int32_t)width, (int32_t)height)) {
        NSLog(@"[CanvasGLView] skc_render_metal failed: %s", skc_last_error(_core));
        return NO;
    }
    self.layer.contents = nil;
    return YES;
}

- (void)p_fireReadyIfNeeded {
    if (_readyEventFired || _css_onReady == nil) {
        return;
    }
    _readyEventFired = YES;
    _css_onReady(@{@"viewName": @"CanvasGLView"});
}

#pragma mark - 颜色处理

/** 解析 #AARRGGBB / #RRGGBB / #RGB，失败返回 NO 且不改写 argb */
- (BOOL)p_parseArgb:(NSString *)colorString into:(uint32_t *)argb {
    if (![colorString isKindOfClass:[NSString class]] || colorString.length == 0) {
        return NO;
    }
    NSString *hex = [colorString stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];
    hex = [hex hasPrefix:@"#"] ? [hex substringFromIndex:1] : hex;
    if (hex.length == 3) {
        unichar r = [hex characterAtIndex:0];
        unichar g = [hex characterAtIndex:1];
        unichar b = [hex characterAtIndex:2];
        hex = [NSString stringWithFormat:@"%C%C%C%C%C%C", r, r, g, g, b, b];
    }
    if (hex.length != 6 && hex.length != 8) {
        return NO;
    }
    unsigned long long value = 0;
    NSScanner *scanner = [NSScanner scannerWithString:hex];
    if (![scanner scanHexLongLong:&value] || !scanner.isAtEnd) {
        return NO;
    }
    *argb = (hex.length == 6) ? (uint32_t)(0xFF000000u | value) : (uint32_t)value;
    return YES;
}

- (UIColor *)p_uiColorFromArgb:(uint32_t)argb {
    return [UIColor colorWithRed:((argb >> 16) & 0xFF) / 255.0
                           green:((argb >> 8) & 0xFF) / 255.0
                            blue:(argb & 0xFF) / 255.0
                           alpha:((argb >> 24) & 0xFF) / 255.0];
}

@end