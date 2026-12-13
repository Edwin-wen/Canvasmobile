export const initKuikly: () => number;

/**
 * 设置画布清屏颜色（Skia 渲染）
 * @param xComponentId XComponent 组件的 id
 * @param color 颜色值，支持 #AARRGGBB / #RRGGBB
 */
export const setCanvasClearColor: (xComponentId: string, color: string) => void;

/**
 * 设置画布绘制指令（统一 scene JSON，与 Android / iOS / Web 共用同一份语义）
 * @param xComponentId XComponent 组件的 id
 * @param sceneJson 场景 JSON
 */
export const setCanvasScene: (xComponentId: string, sceneJson: string) => void;

/**
 * 设置像素密度：XComponent 尺寸是物理像素，scene 坐标是 vp
 * @param xComponentId XComponent 组件的 id
 * @param ratio 像素密度（display.densityPixels）
 */
export const setCanvasPixelRatio: (xComponentId: string, ratio: number) => void;

/**
 * 设置绘制后端
 * @param xComponentId XComponent 组件的 id
 * @param mode 0=raster 1=gpu 2=auto
 */
export const setCanvasBackend: (xComponentId: string, mode: number) => void;

/**
 * 当前 scene 是否含 3D 图元（cube / axes）
 * @param xComponentId XComponent 组件的 id
 */
export const isCanvasScene3D: (xComponentId: string) => boolean;

/**
 * 3D 轨道相机快照，2D 场景返回 null
 * @returns [yaw, pitch, zoom, panX, panY]
 */
export const getCanvasOrbitCamera: (xComponentId: string) => number[] | null;

/**
 * 喂入一次触摸事件（3D 场景：单指轨道旋转 / 双指平移缩放；2D 场景：平移 / 捏合）
 * @param xComponentId XComponent 组件的 id
 * @param phase 0=begin 1=move 2=end 3=cancel
 * @param timestampMs 单调时钟毫秒
 * @param ids 本次事件后仍按下的触点 id
 * @param xs 触点 x（相对组件，单位 vp）
 * @param ys 触点 y（相对组件，单位 vp）
 */
export const setCanvasTouch: (
  xComponentId: string,
  phase: number,
  timestampMs: number,
  ids: number[],
  xs: number[],
  ys: number[]
) => void;

/**
 * 推进惯性动画
 * @returns false 表示动画结束
 */
export const advanceCanvas: (xComponentId: string, dtSeconds: number) => boolean;

/** 是否正在惯性滑动 */
export const isCanvasAnimating: (xComponentId: string) => boolean;