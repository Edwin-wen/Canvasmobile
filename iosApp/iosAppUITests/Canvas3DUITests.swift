import XCTest

/// iOS 真机 3D 画布手势验证：
/// - 点「进入画布」→ 单指水平旋转 4 次 → 双击复位 → 竖直俯仰 / 夹紧 → 双击复位 → 双指捏合
/// - 每个关键状态用 XCTAttachment 截图，测试结束后用 xcresulttool 导出，交给 verify3d.py 复算投影
/// - App 在 `CANVAS_CAMERA_LOG=1` 时把每次相机快照写到 Documents/canvas_camera3d.log，
///   测试结束用 devicectl 从 App 容器拉取，作为「截图 ↔ 相机状态」配对的证据
///
/// 触摸坐标 = UIKit point = 画布逻辑像素（iOS 上 dpr 只影响绘制，不影响手势），
/// 因此 150pt 水平拖 = yaw -60°，120pt 竖直拖 = pitch +48°。
///
/// 真机 XCUITest 的两个坑（已在脚本里规避）：
/// 1. 连续合成手势之间如果不留间隔，下一次拖动可能只送达 DOWN → 每次截图后 wait(1~1.5s)；
/// 2. 偶发仍会丢手势 → run_ios_3d.sh 会检查相机日志是否完整，不完整就重跑一次测试。
final class Canvas3DUITests: XCTestCase {

    private let enterCanvasLabel = "进入画布"

    override func setUpWithError() throws {
        continueAfterFailure = false
    }

    func testOrbitCube() throws {
        let app = XCUIApplication()
        app.launchEnvironment["CANVAS_CAMERA_LOG"] = "1"
        app.launch()

        // Kuikly 页面首帧
        wait(5)

        enterCanvas(app)
        // 等 Kuikly 页面 push + 画布首帧
        wait(6)
        capture("00-base")

        // 1) 单指水平拖 150pt ×4：每次 yaw -60°
        for index in 1...4 {
            let start = app.coordinate(withNormalizedOffset: CGVector(dx: 0.30, dy: 0.58))
            let end = start.withOffset(CGVector(dx: 150, dy: 0))
            // 松手前 hold 0.5s：速度归零，不触发惯性，角度可精确断言
            start.press(forDuration: 0.05, thenDragTo: end, withVelocity: .fast,
                        thenHoldForDuration: 0.5)
            wait(2.5)
            capture(String(format: "%02d-rotate-yaw", index))
            // 截图后给测试进程/App 一点恢复时间，否则下一次合成手势可能只送达 DOWN
            wait(1.5)
        }

        // 2) 双击复位
        let center = app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.58))
        center.doubleTap()
        wait(1.5)
        capture("05-doubletap-reset")
        wait(1.5)

        // 3) 竖直拖 +120pt：pitch +48°
        let verticalStart = app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.48))
        verticalStart.press(forDuration: 0.05,
                            thenDragTo: verticalStart.withOffset(CGVector(dx: 0, dy: 120)),
                            withVelocity: .fast, thenHoldForDuration: 0.5)
        wait(2)
        capture("06-pitch-up")
        wait(1)

        // 4) 大幅下拖到 +89° 夹紧（看 +Y 顶面）
        let top = app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.30))
        top.press(forDuration: 0.05,
                  thenDragTo: top.withOffset(CGVector(dx: 0, dy: 400)),
                  withVelocity: .fast, thenHoldForDuration: 0.5)
        wait(2)
        capture("07-pitch-max")
        wait(1)

        // 5) 大幅上拖到 -89° 夹紧（看 -Y 底面）
        let bottom = app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.85))
        bottom.press(forDuration: 0.05,
                     thenDragTo: bottom.withOffset(CGVector(dx: 0, dy: -500)),
                     withVelocity: .fast, thenHoldForDuration: 0.5)
        wait(2)
        capture("08-pitch-min")
        wait(1)

        // 6) 双击复位 → 双指捏合（XCUITest 的合成倍率实测约 3.7x，接近缩放下限）
        center.doubleTap()
        wait(1.5)
        capture("09-zoom-base")
        wait(1)
        app.pinch(withScale: 2.0, velocity: 1.0)
        wait(2)
        capture("10-zoom-in")
    }

    /// 秒级等待（Thread.sleep 支持小数秒，Darwin 的 sleep 只接受 UInt32）
    private func wait(_ seconds: TimeInterval) {
        Thread.sleep(forTimeInterval: seconds)
    }

    private func enterCanvas(_ app: XCUIApplication) {
        // 优先按无障碍标签找，找不到则点屏幕正中（按钮居中，实测中心 = 0.5/0.5）
        let button = app.buttons[enterCanvasLabel]
        if button.waitForExistence(timeout: 5) && button.isHittable {
            button.tap()
        } else if app.staticTexts[enterCanvasLabel].exists {
            app.staticTexts[enterCanvasLabel].tap()
        } else {
            app.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).tap()
        }
    }

    private func capture(_ name: String) {
        let attachment = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        attachment.name = name
        attachment.lifetime = .keepAlways
        add(attachment)
    }
}
