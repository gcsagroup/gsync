// 网页任务只接收当前勾选的网址，进度由后台完成回调更新。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FluentDialog {
    id: tools
    title: qsTr("网页工具")
    modal: true
    anchors.centerIn: parent
    width: Math.min(540, parent.width - 32)
    property var pages: []
    property var chosen: []
    function begin() {
        pages = vault.bookmarkPages();
        chosen = [];
        open();
    }
    onClosed: {
        pages = [];
        chosen = [];
    }
    Connections {
        target: vault
        function onNotice() {
            tools.close();
        }
        function onLocked() {
            tools.close();
        }
    }
    contentItem: ColumnLayout {
        ComboBox {
            id: mode
            enabled: !vault.busy
            model: [qsTr("检测网址"), "HTML", "Markdown", "PDF"]
        }
        CheckBox {
            enabled: !vault.busy && tools.pages.length > 0
            text: qsTr("全选")
            checked: tools.pages.length > 0 && tools.chosen.length === tools.pages.length
            onClicked: tools.chosen = checked ? tools.pages.map(p => p.url) : []
        }
        Label {
            visible: !tools.pages.length
            text: qsTr("收藏夹中还没有网址")
        }
        ListView {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(240, contentHeight)
            clip: true
            model: tools.pages
            enabled: !vault.busy
            delegate: CheckBox {
                required property var modelData
                width: ListView.view.width
                text: modelData.title + " · " + modelData.url
                checked: tools.chosen.includes(modelData.url)
                onClicked: tools.chosen = checked ? tools.chosen.concat([modelData.url]) : tools.chosen.filter(url => url !== modelData.url)
            }
            ScrollBar.vertical: ScrollBar {}
        }
        Label {
            visible: !!vault.error
            text: vault.error
            color: "#b23d31"
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            Label {
                visible: vault.exportProgress >= 0
                text: vault.exportProgress + " / " + tools.chosen.length
            }
            Button {
                text: vault.exportProgress >= 0 ? qsTr("取消任务") : qsTr("关闭")
                onClicked: {
                    if (vault.exportProgress >= 0)
                        vault.cancelExport();
                    else
                        tools.close();
                }
            }
            Button {
                highlighted: true
                text: qsTr("开始")
                enabled: !vault.busy && tools.chosen.length > 0
                onClicked: {
                    let folder = mode.currentIndex ? systemUi.chooseFolder("") : "";
                    if (!mode.currentIndex || folder)
                        vault.exportBookmarks(folder, ["check", "html", "md", "pdf"][mode.currentIndex], tools.chosen);
                }
            }
        }
    }
}
