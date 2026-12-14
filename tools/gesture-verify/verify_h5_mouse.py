#!/usr/bin/env python3
"""H5 桌面鼠标验证：断言鼠标拖动改变 yaw/pitch、滚轮改变 zoom。

与 verify3d.py 的区别：这里不比对像素，只校验相机状态机
（像素正确性已由 verify3d.py 覆盖，两者共用同一套相机实现）。
"""
import argparse
import json
import os
import sys


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--dir", required=True)
    args = parser.parse_args()

    path = os.path.join(args.dir, "mouse.json")
    if not os.path.exists(path):
        raise SystemExit(f"mouse.json not found: {path}")
    with open(path, encoding="utf-8") as handle:
        steps = json.load(handle)

    by_label = {step["label"]: step["camera"] for step in steps}
    checks = []

    def check(ok, message, detail=""):
        checks.append((bool(ok), message, detail))
        status = "PASS" if ok else "FAIL"
        print(f"[{status}] {message}" + (f" :: {detail}" if detail else ""))

    def camera(label):
        if label not in by_label:
            raise SystemExit(f"missing step: {label}")
        return by_label[label]

    base = camera("base")
    check(
        abs(base["yaw"] - 35.0) <= 1.0 and abs(base["pitch"] - 25.0) <= 1.0 and abs(base["zoom"] - 1.0) <= 0.05,
        "mouse: base camera = default (35, 25, 1)",
        f"{base}",
    )

    drag = camera("mouse_drag_yaw")
    check(
        abs((base["yaw"] - drag["yaw"]) - 60.0) <= 3.0,
        "mouse: drag +150px rotates yaw by -60 degrees",
        f"yaw={drag['yaw']:.2f} (delta={base['yaw'] - drag['yaw']:.2f})",
    )
    check(
        abs(drag["pitch"] - base["pitch"]) <= 1.0 and abs(drag["zoom"] - base["zoom"]) <= 0.05,
        "mouse: horizontal drag keeps pitch/zoom",
        f"pitch={drag['pitch']:.2f} zoom={drag['zoom']:.3f}",
    )

    pitch = camera("mouse_drag_pitch")
    check(
        abs((pitch["pitch"] - drag["pitch"]) - 48.0) <= 3.0,
        "mouse: vertical drag +120px increases pitch by 48 degrees",
        f"pitch={pitch['pitch']:.2f} (delta={pitch['pitch'] - drag['pitch']:.2f})",
    )

    zoom_in = camera("mouse_wheel_zoom_in")
    check(
        zoom_in["zoom"] > pitch["zoom"] + 0.1,
        "mouse: wheel up (deltaY<0) zooms in",
        f"zoom {pitch['zoom']:.3f} -> {zoom_in['zoom']:.3f}",
    )

    zoom_out = camera("mouse_wheel_zoom_out")
    check(
        zoom_out["zoom"] < zoom_in["zoom"] - 0.1,
        "mouse: wheel down (deltaY>0) zooms out",
        f"zoom {zoom_in['zoom']:.3f} -> {zoom_out['zoom']:.3f}",
    )
    check(
        0.5 - 1e-3 <= zoom_out["zoom"] <= 4.0 + 1e-3,
        "mouse: zoom stays within [0.5, 4]",
        f"zoom={zoom_out['zoom']:.3f}",
    )

    zoom_max = camera("mouse_wheel_zoom_max")
    check(
        abs(zoom_max["zoom"] - 4.0) <= 0.02,
        "mouse: repeated wheel up clamps zoom at 4",
        f"zoom={zoom_max['zoom']:.3f}",
    )

    zoom_min = camera("mouse_wheel_zoom_min")
    check(
        abs(zoom_min["zoom"] - 0.5) <= 0.02,
        "mouse: repeated wheel down clamps zoom at 0.5",
        f"zoom={zoom_min['zoom']:.3f}",
    )

    reset = camera("mouse_double_click_reset")
    check(
        abs(reset["yaw"] - 35.0) <= 1.0
        and abs(reset["pitch"] - 25.0) <= 1.0
        and abs(reset["zoom"] - 1.0) <= 0.05
        and abs(reset["panX"]) <= 1.0
        and abs(reset["panY"]) <= 1.0,
        "mouse: double click resets camera to default",
        f"{reset}",
    )

    failed = [item for item in checks if not item[0]]
    if failed:
        print(f"\n{len(failed)} check(s) failed")
        return 1
    print("\nall checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
