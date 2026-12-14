// 单色矢量的画布留有光学边距。显式布局尺寸可避免工具按钮主题额外缩小图案。
import QtQuick
import QtQuick.Controls.impl as ControlsImpl

ControlsImpl.IconImage {
    width: UiGlyph.Feature
    height: UiGlyph.Feature
    sourceSize: Qt.size(UiGlyph.Feature, UiGlyph.Feature)
    color: enabled ? palette.buttonText : palette.placeholderText
    Accessible.ignored: true
}
