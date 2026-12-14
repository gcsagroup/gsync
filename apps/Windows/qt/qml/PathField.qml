// 本地路径按 Windows 习惯显示，WebDAV 地址不改写。省略只影响静态文字，选择和复制始终使用完整内容。
import QtQuick
import QtQuick.Controls

FormField {
    id: path
    required property string location
    text: nativePath(location)
    readOnly: true
    selectByMouse: true
    leftPadding: plain ? 0 : 13
    rightPadding: leftPadding
    font.pixelSize: plain ? 13 : 14
    color: activeFocus || !text ? palette.text : "transparent"
    FontMetrics { id: metrics; font: path.font }
    // 仅处理盘符和 UNC，不能把 /dav/ 这样的服务路径视为本地文件。
    function nativePath(value) {
        return /^(?:[a-z]:[\\/]|[\\/]{2})/i.test(value) ? value.replace(/\//g, "\\") : value;
    }
    // 优先保留盘符、共享名或服务器，以及末级目录和文件名。单个超长文件名再交由文本控件省略。
    function compactPath(value, available) {
        if (!value || metrics.advanceWidth(value) <= available)
            return value;
        const root = value.match(/^(?:[a-z]:\\|\\\\[^\\]+\\[^\\]+\\|https?:\/\/[^/]+\/|\/)/i);
        if (!root)
            return value;
        const separator = root[0].slice(-1);
        const parts = value.slice(root[0].length).split(separator);
        const trailing = parts[parts.length - 1] === "";
        if (trailing)
            parts.pop();
        if (parts.length < 2)
            return value;
        let left = root[0];
        let right = separator + parts.pop() + (trailing ? separator : "");
        const fits = candidate => metrics.advanceWidth(candidate) <= available;
        if (parts.length > 1 && fits(left + "…" + separator + parts[parts.length - 1] + right))
            right = separator + parts.pop() + right;
        for (let i = 0; i < parts.length - 1; ++i) {
            const next = left + parts[i] + separator;
            if (!fits(next + "…" + right))
                break;
            left = next;
        }
        return left + "…" + right;
    }
    Label {
        objectName: "pathCaption"
        anchors.fill: parent
        anchors.leftMargin: path.leftPadding
        anchors.rightMargin: path.rightPadding
        verticalAlignment: Text.AlignVCenter
        visible: !path.activeFocus
        text: path.compactPath(path.text, width)
        textFormat: Text.PlainText
        font: path.font
        color: Qt.alpha(path.palette.text, path.plain ? 0.68 : 0.9)
        elide: Text.ElideMiddle
        Accessible.ignored: true
    }
}
