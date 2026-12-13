// 使用同一个有标签页的文件夹轮廓，在目录树和书签行之间保持一致。
import QtQuick

Canvas {
    id: icon
    property color ink: palette.text
    implicitWidth: 18
    implicitHeight: 18
    onInkChanged: requestPaint()
    onPaint: {
        const ctx = getContext("2d");
        ctx.reset();
        ctx.scale(width / 18, height / 18);
        ctx.beginPath();
        ctx.moveTo(2.5, 4);
        ctx.lineTo(7.1, 4);
        ctx.lineTo(9, 6);
        ctx.lineTo(15.5, 6);
        ctx.quadraticCurveTo(16.4, 6, 16.4, 7);
        ctx.lineTo(16.4, 13.7);
        ctx.quadraticCurveTo(16.4, 14.7, 15.4, 14.7);
        ctx.lineTo(2.6, 14.7);
        ctx.quadraticCurveTo(1.6, 14.7, 1.6, 13.7);
        ctx.lineTo(1.6, 5);
        ctx.quadraticCurveTo(1.6, 4, 2.5, 4);
        ctx.closePath();
        ctx.strokeStyle = ink;
        ctx.lineWidth = 1.35;
        ctx.lineJoin = "round";
        ctx.stroke();
    }
}
