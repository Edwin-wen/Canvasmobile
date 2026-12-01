#!/usr/bin/env python3
"""手势验证：从截图测正方形包围盒 + 从相机日志断言惯性/双击。

用法：
    python3 verify.py h5     --dir tools/gesture-verify/out/h5
    python3 verify.py android --dir tools/gesture-verify/out/android --dpr 2.625

约定（与 docs/plan/手势接入与相机变换方案.md 第 1.2 节一致）：
- 截图里的红色正方形取色（容差 ±8）求 bbox；
- 正方形边长 = 300 逻辑像素，屏幕像素 = 300 * dpr；
- 单指平移 dx/dy 逻辑像素 → bbox 左上角位移 dx*dpr / dy*dpr。
"""
import argparse
import os
import re
import sys

from PIL import Image
import numpy as np

RED = (255, 0, 0)
TOL = 8

# 与 canvas 页面 scene 一致：300 x 300（逻辑像素）
SQUARE = 300.0
# 各断言容差（屏幕像素）
EDGE_TOL = 8
SIZE_TOL = 24
CENTER_TOL = 8

CAMERA_RE = re.compile(
    r"camera(?:\((?P<label>[^)]+)\))?\s+scale=(?P<scale>[0-9.]+)\s+x=(?P<x>-?[0-9.]+)\s+y=(?P<y>-?[0-9.]+)"
)


def bbox(path):
    image = np.asarray(Image.open(path).convert("RGB")).astype(int)
    mask = (
        (np.abs(image[:, :, 0] - RED[0]) <= TOL)
        & (np.abs(image[:, :, 1] - RED[1]) <= TOL)
        & (np.abs(image[:, :, 2] - RED[2]) <= TOL)
    )
    ys, xs = np.where(mask)
    if len(xs) == 0:
        return None
    return {
        "left": int(xs.min()),
        "top": int(ys.min()),
        "right": int(xs.max()),
        "bottom": int(ys.max()),
        "width": int(xs.max() - xs.min() + 1),
        "height": int(ys.max() - ys.min() + 1),
        "center_x": int((xs.min() + xs.max()) // 2),
        "center_y": int((ys.min() + ys.max()) // 2),
        "pixels": int(len(xs)),
    }


def parse_camera_log(path):
    events = []
    if not path or not os.path.exists(path):
        return events
    with open(path, "r", encoding="utf-8", errors="replace") as handle:
        for line in handle:
            match = CAMERA_RE.search(line)
            if match:
                events.append(
                    {
                        "label": match.group("label") or "release",
                        "scale": float(match.group("scale")),
                        "x": float(match.group("x")),
                        "y": float(match.group("y")),
                    }
                )
    return events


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


def require_bbox(report, path):
    if not os.path.exists(path):
        report.check(False, f"screenshot exists: {os.path.basename(path)}")
        return None
    found = bbox(path)
    report.check(found is not None, f"red square visible: {os.path.basename(path)}")
    return found


def check_common(report, out_dir, dpr, pan_dx, pan_dy):
    base = require_bbox(report, os.path.join(out_dir, "base.png"))
    pan = require_bbox(report, os.path.join(out_dir, "pan.png"))
    pinch = require_bbox(report, os.path.join(out_dir, "pinch_in.png"))
    doubletap = require_bbox(report, os.path.join(out_dir, "doubletap.png"))
    if base is None or pan is None or pinch is None or doubletap is None:
        return

    expected_side = SQUARE * dpr
    report.check(
        abs(base["height"] - expected_side) <= SIZE_TOL,
        "初始正方形边长 = 300 逻辑像素",
        f"height={base['height']} expected={expected_side:.0f}",
    )
    report.check(
        abs(base["width"] - expected_side) <= SIZE_TOL,
        "初始正方形宽度 = 300 逻辑像素",
        f"width={base['width']} expected={expected_side:.0f}",
    )

    # 单指平移：左上角位移 = 手势位移 * dpr
    report.check(
        abs((pan["left"] - base["left"]) - pan_dx * dpr) <= EDGE_TOL,
        "单指平移：水平位移跟手",
        f"dx={pan['left'] - base['left']} expected={pan_dx * dpr:.0f}",
    )
    report.check(
        abs((pan["top"] - base["top"]) - pan_dy * dpr) <= EDGE_TOL,
        "单指平移：垂直位移跟手",
        f"dy={pan['top'] - base['top']} expected={pan_dy * dpr:.0f}",
    )
    report.check(
        abs(pan["height"] - base["height"]) <= EDGE_TOL,
        "单指平移：尺寸不变（纯平移）",
        f"height={pan['height']} base={base['height']}",
    )

    # 双指张开 2 倍：高度应 ×2，中心不动（宽度可能超出屏幕被裁）
    report.check(
        abs(pinch["height"] - base["height"] * 2) <= SIZE_TOL * 2,
        "双指放大：边长 ×2",
        f"height={pinch['height']} expected={base['height'] * 2}",
    )
    report.check(
        abs(pinch["center_x"] - base["center_x"]) <= CENTER_TOL,
        "双指放大：水平中心不动",
        f"{pinch['center_x']} vs {base['center_x']}",
    )
    report.check(
        abs(pinch["center_y"] - base["center_y"]) <= CENTER_TOL,
        "双指放大：垂直中心不动",
        f"{pinch['center_y']} vs {base['center_y']}",
    )

    # 双击复位：与初始帧一致
    report.check(
        abs(doubletap["left"] - base["left"]) <= 2
        and abs(doubletap["top"] - base["top"]) <= 2
        and abs(doubletap["height"] - base["height"]) <= 2,
        "双击复位：画面回到初始位置",
        f"bbox={doubletap['left'], doubletap['top'], doubletap['height']} base={base['left'], base['top'], base['height']}",
    )


def check_camera(report, log_path):
    events = parse_camera_log(log_path)
    if not events:
        report.check(False, "相机日志可解析")
        return

    releases = [e for e in events if e["label"] == "release"]
    fling_ends = [e for e in events if e["label"] == "fling-end"]
    report.check(len(releases) > 0, "有 release 相机日志", f"{len(releases)} 条")

    # 单指平移：出现 (120, 180)
    report.check(
        any(abs(e["x"] - 120) <= 1 and abs(e["y"] - 180) <= 1 for e in releases),
        "相机日志：单指平移 (120,180)",
        str([(e["x"], e["y"]) for e in releases]),
    )
    # 双指放大：出现 scale=2
    report.check(
        any(abs(e["scale"] - 2.0) <= 0.02 for e in releases),
        "相机日志：双指放大 scale=2",
        str([e["scale"] for e in releases]),
    )
    # 双击复位：出现 scale=1 且 offset=0
    report.check(
        any(abs(e["scale"] - 1) <= 0.001 and abs(e["x"]) < 0.01 and abs(e["y"]) < 0.01 for e in releases),
        "相机日志：双击复位到 (1, 0, 0)",
        str([(e["scale"], e["x"], e["y"]) for e in releases]),
    )
    # 惯性：fling-end 必须比 release 走得更远
    report.check(len(fling_ends) >= 1, "相机日志：惯性有 fling-end", f"{len(fling_ends)} 条")
    if fling_ends and releases:
        release = releases[-1]
        end = fling_ends[-1]
        moved = (end["x"] - release["x"]) ** 2 + (end["y"] - release["y"]) ** 2
        report.check(
            moved > 20 * 20,
            "惯性：松手后继续滑动",
            f"release=({release['x']},{release['y']}) end=({end['x']},{end['y']})",
        )


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("mode", choices=["h5", "android"])
    parser.add_argument("--dir", required=True)
    parser.add_argument("--dpr", type=float, default=None)
    parser.add_argument("--camera-log", default=None)
    parser.add_argument("--pan-dx", type=float, default=120.0)
    parser.add_argument("--pan-dy", type=float, default=180.0)
    args = parser.parse_args()

    dpr = args.dpr if args.dpr else (2.0 if args.mode == "h5" else 2.625)
    camera_log = args.camera_log or os.path.join(args.dir, "camera.log")

    report = Report()
    check_common(report, args.dir, dpr, args.pan_dx, args.pan_dy)
    check_camera(report, camera_log)
    return report.finish()


if __name__ == "__main__":
    sys.exit(main())
