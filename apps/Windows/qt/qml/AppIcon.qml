// 选择多分辨率应用图标的大尺寸帧，Qt 在当前屏幕像素密度下缩放。
import QtQuick

Image {
    objectName: "gsyncBrandMark"
    source: "qrc:/Gsync.ico"
    currentFrame: Math.max(0, frameCount - 1)
    smooth: true
    mipmap: true
}
