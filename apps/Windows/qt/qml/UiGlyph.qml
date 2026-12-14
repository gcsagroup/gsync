// Windows 界面字形按用途定尺寸。图标只负责绘制，读屏名称由所属按钮提供。
import QtQuick

Text {
    enum Size { Micro = 10, Indicator = 12, Action = 16, Feature = 20, Preview = 28 }
    readonly property string symbolFamily: "Segoe MDL2 Assets"
    font.family: symbolFamily
    font.weight: Font.Normal
    font.pixelSize: UiGlyph.Action
    color: enabled ? palette.buttonText : palette.placeholderText
    horizontalAlignment: Text.AlignHCenter
    verticalAlignment: Text.AlignVCenter
    textFormat: Text.PlainText
    Accessible.ignored: true
}
