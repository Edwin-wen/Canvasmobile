#!/usr/bin/env python3
"""3D 画布验证：按规范独立复算投影，与截图里的面颜色质心比对。

用法：
    python3 verify3d.py h5 --dir tools/gesture-verify/out/h5-3d --dpr 2
    python3 verify3d.py android --dir tools/gesture-verify/out/android-3d --dpr 2.625

约定（与 docs/plan/3D画布与轨道相机方案.md 第 1.2 / 3 节一致）：
- 截图是物理像素；视口 = 截图尺寸，投影口径与 painter 一致（物理像素 + dpr 的描边宽度）；
- 每个可见面按颜色（容差 ±10）求填充区域质心，与「规范投影后的四边形面积质心」比较；
- 不可见面在截图里不应有大面积同色像素（背面被剔除）；
- 相机状态来自 capture_*.cjs 记录的 scenarios.json（每次手势后 H5/native 打出的 camera3d 日志）。
"""
import argparse
import json
import math
import os
import re
import sys

from PIL import Image
import numpy as np

# ---- 与 CanvasPage.kt 完全一致的场景参数 ----
CUBE_SIZE = 1.2
AXIS_LENGTH = 1.75
AXIS_NEGATIVE_LENGTH = 1.5
CUBE_COLORS = [
    (0xFF, 0x6B, 0x6B),  # +X 珊瑚红
    (0x4D, 0x96, 0xFF),  # -X 亮蓝
    (0x6B, 0xCB, 0x77),  # +Y 草绿
    (0xFF, 0xD9, 0x3D),  # -Y 柠檬黄
    (0xB9, 0x83, 0xFF),  # +Z 淡紫
    (0xFF, 0x9F, 0x43),  # -Z 橙
]
FACE_NAMES = ["+X", "-X", "+Y", "-Y", "+Z", "-Z"]
AXIS_COLORS = [(0xFF, 0x45, 0x3A), (0x32, 0xD7, 0x4B), (0x0A, 0x84, 0xFF)]
BACKGROUND = (0x10, 0x14, 0x18)

# ---- 与 camera3d.h / scene3d.cpp 一致的相机参数 ----
DEFAULT_YAW = 35.0
DEFAULT_PITCH = 25.0
CAMERA_DISTANCE = 5.0
FOV_DEG = 45.0
NEAR_PLANE = 0.1
BACKFACE_EPSILON = 1e-4

COLOR_TOL = 10
COLOR_TOL_AXIS = 12
# 可见面最少像素数（zoom=0.5 时一个面约 4k px，留足余量）
MIN_FACE_PIXELS = 1500
# 不可见面最多像素数（抗锯齿噪点）
MAX_HIDDEN_PIXELS = 400
# 面质心容差（像素）
CENTROID_TOL = 10
# 相机值容差
YAW_TOL = 1.0
PITCH_TOL = 1.0
ZOOM_TOL = 0.05
PAN_TOL = 2.0

FACE_NORMALS = [
    (1.0, 0.0, 0.0),
    (-1.0, 0.0, 0.0),
    (0.0, 1.0, 0.0),
    (0.0, -1.0, 0.0),
    (0.0, 0.0, 1.0),
    (0.0, 0.0, -1.0),
]


def rotate(p, yaw_deg, pitch_deg):
    yaw = math.radians(yaw_deg)
    pitch = math.radians(pitch_deg)
    cy, sy = math.cos(yaw), math.sin(yaw)
    cp, sp = math.cos(pitch), math.sin(pitch)
    x1 = cy * p[0] - sy * p[2]
    y1 = p[1]
    z1 = sy * p[0] + cy * p[2]
    return x1, cp * y1 - sp * z1, sp * y1 + cp * z1


def project(p, camera, view_w, view_h):
    """返回 (sx, sy, w)；w <= near 返回 None。"""
    yaw = camera["yaw"]
    pitch = camera["pitch"]
    zoom = camera["zoom"]
    r = rotate(p, yaw, pitch)
    w = CAMERA_DISTANCE - r[2]
    if w <= NEAR_PLANE:
        return None
    min_side = min(view_w, view_h)
    focal = (min_side / 2.0) / math.tan(math.radians(FOV_DEG / 2.0)) * zoom
    sx = view_w / 2.0 + camera["panX"] + focal * r[0] / w
    sy = view_h / 2.0 + camera["panY"] - focal * r[1] / w
    return sx, sy, w


def cube_face_corners(face):
    h = CUBE_SIZE / 2.0
    if face == 0:  # +X
        return [(h, -h, h), (h, -h, -h), (h, h, -h), (h, h, h)]
    if face == 1:  # -X
        return [(-h, -h, -h), (-h, -h, h), (-h, h, h), (-h, h, -h)]
    if face == 2:  # +Y
        return [(-h, h, h), (h, h, h), (h, h, -h), (-h, h, -h)]
    if face == 3:  # -Y
        return [(-h, -h, -h), (h, -h, -h), (h, -h, h), (-h, -h, h)]
    if face == 4:  # +Z
        return [(-h, -h, h), (h, -h, h), (h, h, h), (-h, h, h)]
    return [(-h, h, -h), (h, h, -h), (h, -h, -h), (-h, -h, -h)]  # -Z


def visible_faces(camera):
    """与 scene3d.cpp 相同的背面剔除：法线朝向相机。"""
    center_rot = rotate((0.0, 0.0, 0.0), camera["yaw"], camera["pitch"])
    to_camera = (center_rot[0], center_rot[1], center_rot[2] - CAMERA_DISTANCE)
    result = []
    for face in range(6):
        normal = rotate(FACE_NORMALS[face], camera["yaw"], camera["pitch"])
        facing = (
            normal[0] * to_camera[0]
            + normal[1] * to_camera[1]
            + normal[2] * to_camera[2]
        )
        result.append(facing < -BACKFACE_EPSILON)
    return result


def expected_face_geometry(camera, view_w, view_h):
    """返回 {face_index: (centroid_x, centroid_y, area_px)}，只含可见面。"""
    visible = visible_faces(camera)
    geometry = {}
    for face in range(6):
        if not visible[face]:
            continue
        points = []
        ok = True
        for corner in cube_face_corners(face):
            hit = project(corner, camera, view_w, view_h)
            if hit is None:
                ok = False
                break
            points.append((hit[0], hit[1]))
        if not ok:
            continue
        geometry[face] = polygon_centroid(points) + (abs(polygon_area(points)),)
    return geometry


def polygon_area(points):
    area = 0.0
    n = len(points)
    for i in range(n):
        x0, y0 = points[i]
        x1, y1 = points[(i + 1) % n]
        area += x0 * y1 - x1 * y0
    return area * 0.5


def polygon_centroid(points):
    """多边形面积质心（shoelace）；退化时退回顶点平均。"""
    area = 0.0
    cx = 0.0
    cy = 0.0
    n = len(points)
    for i in range(n):
        x0, y0 = points[i]
        x1, y1 = points[(i + 1) % n]
        cross = x0 * y1 - x1 * y0
        area += cross
        cx += (x0 + x1) * cross
        cy += (y0 + y1) * cross
    area *= 0.5
    if abs(area) < 1e-6:
        return (sum(p[0] for p in points) / n, sum(p[1] for p in points) / n)
    return (cx / (6.0 * area), cy / (6.0 * area))


def background_rect(image):
    """画布视口：背景色的包围盒 (left, top, width, height)。"""
    mask = color_mask(image, BACKGROUND, 6)
    ys, xs = np.where(mask)
    if len(xs) == 0:
        return None
    left = int(xs.min())
    top = int(ys.min())
    right = int(xs.max())
    bottom = int(ys.max())
    return (left, top, right - left + 1, bottom - top + 1)


def color_mask(image, color, tol):
    return (
        (np.abs(image[:, :, 0].astype(int) - color[0]) <= tol)
        & (np.abs(image[:, :, 1].astype(int) - color[1]) <= tol)
        & (np.abs(image[:, :, 2].astype(int) - color[2]) <= tol)
    )


def detect_color(image, color, tol):
    mask = color_mask(image, color, tol)
    ys, xs = np.where(mask)
    if len(xs) == 0:
        return None
    return {
        "pixels": int(len(xs)),
        "centroid_x": float(xs.mean()),
        "centroid_y": float(ys.mean()),
    }


class Report:
    def __init__(self):
        self.failures = []

    def check(self, condition, message, detail=""):
        status = "PASS" if condition else "FAIL"
        print(f"[{status}] {message}{(' :: ' + detail) if detail else ''}")
        if not condition:
            self.failures.append(message)

    def finish(self):
        if self.failures:
            print(f"\n{len(self.failures)} check(s) failed")
            return 1
        print("\nall checks passed")
        return 0


def load_scenarios(out_dir):
    path = os.path.join(out_dir, "scenarios.json")
    if not os.path.exists(path):
        raise SystemExit(f"scenarios.json not found: {path}")
    with open(path, "r", encoding="utf-8") as handle:
        return json.load(handle)


def check_screenshot(report, out_dir, name, camera, dpr, pixel_checks=True):
    path = os.path.join(out_dir, name)
    if not os.path.exists(path):
        report.check(False, f"screenshot exists: {name}")
        return None
    image = np.asarray(Image.open(path).convert("RGB")).astype(int)
    height, width = image.shape[0], image.shape[1]

    # 背景色必须占据绝对多数（场景没有残留旧画面）
    background = detect_color(image, BACKGROUND, 4)
    total = width * height
    report.check(
        background is not None and background["pixels"] > total * 0.25,
        f"{name}: dark background visible",
        f"pixels={0 if background is None else background['pixels']}/{total}",
    )

    if not pixel_checks:
        return image

    # 画布视口 = 背景色包围盒（H5 等于整张截图；Android/iOS 会排除底部导航栏等非画布区域）
    view_rect = background_rect(image)
    report.check(
        view_rect is not None,
        f"{name}: canvas viewport derived from background",
        f"{view_rect}",
    )
    if view_rect is None:
        return image
    origin_x, origin_y, view_w, view_h = view_rect
    geometry = expected_face_geometry(camera, float(view_w), float(view_h))
    visible = visible_faces(camera)
    # 近似正侧对相机的面投影成一条细边，常被立方体自己的黑色棱边盖住：
    # 这类面不做像素断言（面积小于最大可见面的 15% 即视为细边）。
    max_area = max((geometry[f][2] for f in geometry), default=0.0)
    sliver_area = max(float(MIN_FACE_PIXELS), max_area * 0.15)
    for face in range(6):
        detected = detect_color(image, CUBE_COLORS[face], COLOR_TOL)
        expected_area = geometry[face][2] if face in geometry else 0.0
        if visible[face] and expected_area < sliver_area:
            continue
        if visible[face]:
            report.check(
                detected is not None and detected["pixels"] >= MIN_FACE_PIXELS,
                f"{name}: face {FACE_NAMES[face]} visible",
                f"detected={0 if detected is None else detected['pixels']}px area={expected_area:.0f}",
            )
            if detected is not None and face in geometry:
                expected_x = origin_x + geometry[face][0]
                expected_y = origin_y + geometry[face][1]
                dx = detected["centroid_x"] - expected_x
                dy = detected["centroid_y"] - expected_y
                report.check(
                    abs(dx) <= CENTROID_TOL and abs(dy) <= CENTROID_TOL,
                    f"{name}: face {FACE_NAMES[face]} centroid matches spec projection",
                    f"offset=({dx:+.1f},{dy:+.1f})px tol={CENTROID_TOL}",
                )
        else:
            pixels = 0 if detected is None else detected["pixels"]
            report.check(
                pixels <= MAX_HIDDEN_PIXELS,
                f"{name}: face {FACE_NAMES[face]} culled",
                f"pixels={pixels}",
            )
    return image


def scenario_by_label(scenarios, label):
    for item in scenarios:
        if item["label"] == label:
            return item
    return None


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("platform", choices=["h5", "android", "ohos", "ios"])
    parser.add_argument("--dir", required=True)
    parser.add_argument("--dpr", type=float, default=2.0)
    args = parser.parse_args()

    out_dir = args.dir
    report = Report()
    scenarios = load_scenarios(out_dir)
    print(f"== {args.platform}: {len(scenarios)} scenario(s) in {out_dir}")

    # 逐张截图：颜色质心 vs 规范投影
    fling_labels = {"fling_release", "fling_end"}
    for scenario in scenarios:
        pixel_checks = scenario.get("pixelChecks", scenario["label"] not in fling_labels)
        check_screenshot(
            report, out_dir, scenario["image"], scenario["camera"], args.dpr, pixel_checks
        )

    def camera_of(label):
        item = scenario_by_label(scenarios, label)
        return None if item is None else item["camera"]

    # ---- 手势数值断言（相机日志） ----
    base = camera_of("base")
    report.check(
        base is not None
        and abs(base["yaw"] - DEFAULT_YAW) <= YAW_TOL
        and abs(base["pitch"] - DEFAULT_PITCH) <= PITCH_TOL
        and abs(base["zoom"] - 1.0) <= ZOOM_TOL,
        "base camera = default (35, 25, 1)",
        f"{base}",
    )

    rotate1 = camera_of("rotate_yaw")
    if rotate1 is not None:
        if args.platform == "ohos":
            # 鸿蒙只能用 uitest swipe（抬手带速度 → 惯性），只断言方向与俯仰不变
            report.check(
                rotate1["yaw"] < DEFAULT_YAW - 10.0,
                "single-finger swipe rotates yaw to the left",
                f"yaw={rotate1['yaw']:.2f}",
            )
        else:
            report.check(
                abs(rotate1["yaw"] - (DEFAULT_YAW - 60.0)) <= YAW_TOL,
                "single-finger drag +150px rotates yaw by -60°",
                f"yaw={rotate1['yaw']:.2f}",
            )
        report.check(
            abs(rotate1["pitch"] - DEFAULT_PITCH) <= PITCH_TOL
            and abs(rotate1["zoom"] - 1.0) <= ZOOM_TOL
            and abs(rotate1["panX"]) <= PAN_TOL,
            "yaw drag keeps pitch/zoom/pan",
            f"{rotate1}",
        )

    rotate4 = camera_of("rotate_yaw_4")
    if rotate4 is not None and args.platform != "ohos":
        report.check(
            abs(rotate4["yaw"] - (DEFAULT_YAW - 240.0)) <= YAW_TOL,
            "four 60° drags accumulate to -240°",
            f"yaw={rotate4['yaw']:.2f}",
        )

    reset = camera_of("doubletap_reset")
    report.check(
        reset is not None
        and abs(reset["yaw"] - DEFAULT_YAW) <= YAW_TOL
        and abs(reset["pitch"] - DEFAULT_PITCH) <= PITCH_TOL
        and abs(reset["zoom"] - 1.0) <= ZOOM_TOL
        and abs(reset["panX"]) <= PAN_TOL
        and abs(reset["panY"]) <= PAN_TOL,
        "double tap resets camera",
        f"{reset}",
    )

    pitch_up = camera_of("pitch_up")
    if pitch_up is not None:
        if args.platform == "ohos":
            report.check(
                pitch_up["pitch"] > DEFAULT_PITCH + 10.0,
                "vertical swipe increases pitch",
                f"pitch={pitch_up['pitch']:.2f}",
            )
        else:
            report.check(
                abs(pitch_up["pitch"] - (DEFAULT_PITCH + 48.0)) <= PITCH_TOL,
                "vertical drag +120px increases pitch by 48°",
                f"pitch={pitch_up['pitch']:.2f}",
            )

    pitch_max = camera_of("pitch_max")
    if pitch_max is not None:
        report.check(
            abs(pitch_max["pitch"] - 89.0) <= PITCH_TOL,
            "pitch clamps at +89°",
            f"pitch={pitch_max['pitch']:.2f}",
        )

    pitch_min = camera_of("pitch_min")
    if pitch_min is not None:
        report.check(
            abs(pitch_min["pitch"] + 89.0) <= PITCH_TOL,
            "pitch clamps at -89°",
            f"pitch={pitch_min['pitch']:.2f}",
        )

    zoom_in = camera_of("zoom_in")
    if zoom_in is not None:
        if args.platform == "ios":
            # XCUITest 的 pinch(withScale:) 实际合成倍率与参数不完全一致（实测 3.70x），
            # 只断言「确实放大且未越界」。
            report.check(
                1.5 <= zoom_in["zoom"] <= 4.0 + 1e-3,
                "pinch zooms in (iOS XCUITest scale)",
                f"zoom={zoom_in['zoom']:.3f}",
            )
        else:
            report.check(
                abs(zoom_in["zoom"] - 2.0) <= ZOOM_TOL,
                "pinch 100→200 doubles zoom",
                f"zoom={zoom_in['zoom']:.3f}",
            )

    pan = camera_of("pan")
    if pan is not None:
        report.check(
            abs(pan["panX"] - 80.0) <= PAN_TOL and abs(pan["panY"] - 60.0) <= PAN_TOL,
            "two-finger drag pans by (+80, +60)",
            f"pan=({pan['panX']:.2f},{pan['panY']:.2f})",
        )

    fling_release = camera_of("fling_release")
    fling_end = camera_of("fling_end")
    if fling_release is not None and fling_end is not None:
        report.check(
            fling_end["yaw"] < fling_release["yaw"] - 3.0,
            "fling keeps rotating after release",
            f"release={fling_release['yaw']:.2f} end={fling_end['yaw']:.2f}",
        )

    # ---- 所有 6 个面都至少在某一张截图里出现过 ----
    seen = set()
    for scenario in scenarios:
        path = os.path.join(out_dir, scenario["image"])
        if not os.path.exists(path):
            continue
        image = np.asarray(Image.open(path).convert("RGB")).astype(int)
        for face in range(6):
            detected = detect_color(image, CUBE_COLORS[face], COLOR_TOL)
            if detected is not None and detected["pixels"] >= MIN_FACE_PIXELS:
                seen.add(face)
    report.check(
        len(seen) == 6,
        "all six cube faces are visible at some camera angle",
        f"seen={[FACE_NAMES[i] for i in sorted(seen)]}",
    )

    # ---- 坐标轴：base 截图上三根正半轴颜色都要出现 ----
    base_path = os.path.join(out_dir, "base.png")
    if os.path.exists(base_path):
        base_image = np.asarray(Image.open(base_path).convert("RGB")).astype(int)
        for index, name in enumerate(["X", "Y", "Z"]):
            detected = detect_color(base_image, AXIS_COLORS[index], COLOR_TOL_AXIS)
            report.check(
                detected is not None and detected["pixels"] >= 60,
                f"base: world {name} axis visible",
                f"pixels={0 if detected is None else detected['pixels']}",
            )

    return report.finish()


if __name__ == "__main__":
    sys.exit(main())
