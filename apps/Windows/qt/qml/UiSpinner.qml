// 按钮和行内状态共用定尺寸旋转图标。隐藏、最小化或系统要求减少动态效果时停止旋转。
import QtQuick

UiSymbolImage {
    id: spinner
    property int period: 900
    // styleHints 在旧版 Qt 上没有辅助功能对象，按运行时版本读取，仍保留窗口可见性检查。
    readonly property var hints: Qt.styleHints
    readonly property bool spinning: visible && Window.window?.visible === true
        && Window.window.visibility !== Window.Minimized
        && (!Qt.MotionPreference || hints.accessibility?.motionPreference !== Qt.MotionPreference.ReducedMotion)
    width: 18
    height: width
    source: "qrc:/icons/submit-progress.svg"
    sourceSize: Qt.size(width * Screen.devicePixelRatio * 2, height * Screen.devicePixelRatio * 2)
    color: "white"
    RotationAnimation on rotation {
        from: 0
        to: 360
        duration: spinner.period
        loops: Animation.Infinite
        running: spinner.spinning
    }
}
