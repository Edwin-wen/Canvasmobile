#!/usr/bin/env python3
"""把 iOS UI 测试产物（xcresult 截图 + App 内 camera3d 日志）整理成 verify3d.py 的 scenarios.json。

用法：
    python3 make_ios_scenarios.py <out_dir> <camera_log>

相机日志每行 `yaw pitch zoom panX panY`（App 在 CANVAS_CAMERA_LOG=1 时落盘）。
真机 XCUITest 偶发某个手势只合成 DOWN、没有 MOVE（相机不变），此时返回非 0，
由 run_ios_3d.sh 重跑测试。
"""
import json
import os
import sys

DEFAULT_CAMERA = {"yaw": 35.0, "pitch": 25.0, "zoom": 1.0, "panX": 0.0, "panY": 0.0}


def load_attachments(out_dir):
    attachments = os.path.join(out_dir, "attachments")
    manifest_path = os.path.join(attachments, "manifest.json")
    if not os.path.exists(manifest_path):
        return {}
    manifest = json.load(open(manifest_path, encoding="utf-8"))
    files = {}
    for item in manifest:
        for attachment in item["attachments"]:
            name = attachment["suggestedHumanReadableName"].split("_")[0]
            source = os.path.join(attachments, attachment["exportedFileName"])
            target = os.path.join(out_dir, name + ".png")
            os.replace(source, target)
            files[name] = target
    return files


def load_camera_lines(path):
    lines = []
    if not os.path.exists(path):
        return lines
    for text in open(path, encoding="utf-8"):
        parts = text.split()
        if len(parts) != 5:
            continue
        camera = {
            "yaw": float(parts[0]),
            "pitch": float(parts[1]),
            "zoom": float(parts[2]),
            "panX": float(parts[3]),
            "panY": float(parts[4]),
        }
        # 去掉相邻重复（真机偶尔对同一状态重复打点）
        if lines and all(abs(lines[-1][k] - camera[k]) < 1e-3 for k in camera):
            continue
        lines.append(camera)
    return lines


def main():
    if len(sys.argv) != 3:
        print("usage: make_ios_scenarios.py <out_dir> <camera_log>", file=sys.stderr)
        return 2
    out_dir, camera_log = sys.argv[1], sys.argv[2]
    files = load_attachments(out_dir)
    lines = load_camera_lines(camera_log)

    rotations = [c for c in lines if abs(c["pitch"] - 25.0) < 1e-3 and abs(c["yaw"] - 35.0) > 1e-3]
    pitches = [c for c in lines if abs(c["yaw"] - 35.0) < 1e-3 and abs(c["pitch"] - 25.0) > 1e-3]
    resets = [c for c in lines if abs(c["yaw"] - 35.0) < 1e-3 and abs(c["pitch"] - 25.0) < 1e-3]
    # 捏合释放那行 yaw/pitch 也是默认值，但 zoom 已放大；复位基准只取 zoom≈1 的行
    resets_plain = [c for c in resets if c["zoom"] < 1.5]
    zooms = [c for c in lines if c["zoom"] > 1.5]

    expected_rotations = [-25.0, -85.0, -145.0, -205.0]
    expected_pitches = [73.0, 89.0, -89.0]
    rotation_ok = len(rotations) >= 4 and all(
        abs(rotations[i]["yaw"] - expected_rotations[i]) <= 4.0 for i in range(4)
    )
    pitch_ok = len(pitches) >= 3 and all(
        abs(pitches[i]["pitch"] - expected_pitches[i]) <= 1.0 for i in range(3)
    )
    if not rotation_ok or not pitch_ok or len(resets_plain) < 2 or len(zooms) < 1:
        print(
            f"camera log incomplete or unexpected: rotations={[round(c['yaw'], 2) for c in rotations]} "
            f"pitches={[round(c['pitch'], 2) for c in pitches]} resets={len(resets_plain)} "
            f"zooms={len(zooms)} (raw={len(lines)})",
            file=sys.stderr,
        )
        return 1

    scenarios = [
        {"image": "00-base.png", "label": "base", "camera": DEFAULT_CAMERA},
        {"image": "01-rotate-yaw.png", "label": "rotate_yaw", "camera": rotations[0]},
        {"image": "02-rotate-yaw.png", "label": "rotate_yaw_2", "camera": rotations[1]},
        {"image": "03-rotate-yaw.png", "label": "rotate_yaw_3", "camera": rotations[2]},
        {"image": "04-rotate-yaw.png", "label": "rotate_yaw_4", "camera": rotations[3]},
        {"image": "05-doubletap-reset.png", "label": "doubletap_reset", "camera": resets[0]},
        {"image": "06-pitch-up.png", "label": "pitch_up", "camera": pitches[0]},
        {"image": "07-pitch-max.png", "label": "pitch_max", "camera": pitches[1]},
        {"image": "08-pitch-min.png", "label": "pitch_min", "camera": pitches[2]},
        {"image": "09-zoom-base.png", "label": "zoom_base", "camera": resets_plain[-1]},
        {
            "image": "10-zoom-in.png",
            "label": "zoom_in",
            "camera": zooms[-1],
            # 放大到 ~3.7x 后立方体超出屏幕，可见面质心会被视口裁切，只做背景检查
            "pixelChecks": False,
        },
    ]
    for scenario in scenarios:
        if not os.path.exists(os.path.join(out_dir, scenario["image"])):
            print(f"missing screenshot: {scenario['image']}", file=sys.stderr)
            return 1

    with open(os.path.join(out_dir, "scenarios.json"), "w", encoding="utf-8") as handle:
        json.dump(scenarios, handle, indent=2)
    print(json.dumps(scenarios, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
