// 树与列表共用 Windows 文件夹轮廓，选中项从所在视图继承强调色。
import QtQuick

UiSymbolImage {
    property color ink: palette.buttonText
    color: ink
    source: "qrc:/icons/folder.svg"
}
