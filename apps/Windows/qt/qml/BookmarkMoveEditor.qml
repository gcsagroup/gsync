// 收藏夹的键盘移动入口；候选目录按路径显示，保存沿用原条目的版本。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: editor
    required property var draft
    function chooseDestination() {
        parentFolder.forceActiveFocus();
        parentFolder.popup.open();
    }
    signal finished
    spacing: 8
    Label {
        text: qsTr("移动「%1」").arg(draft.title)
        Layout.fillWidth: true
        textFormat: Text.PlainText
        elide: Text.ElideRight
        font.pixelSize: 23
        font.bold: true
        Layout.bottomMargin: 10
    }
    Label {
        text: qsTr("所属目录")
    }
    BoundedComboBox {
        id: parentFolder
        objectName: "entryParent"
        enabled: !vault.pending
        Layout.fillWidth: true
        textRole: "title"
        valueRole: "id"
        // 同名目录显示完整路径；移动文件夹时排除它自己及后代。
        model: {
            const all = vault.folders(), index = new Map(all.map(row => [row.id, row]));
            const choices = [];
            for (const row of all) {
                const names = [], seen = new Set();
                let parent = row;
                while (parent && !seen.has(parent.id) && parent.id !== draft.id) {
                    seen.add(parent.id);
                    names.push(parent.title);
                    parent = index.get(parent.parent);
                }
                if (!parent)
                    choices.push({
                        id: row.id,
                        title: names.reverse().join(" / ")
                    });
            }
            return choices;
        }
        Component.onCompleted: currentIndex = Math.max(0, indexOfValue(draft.parent || ""))
    }
    RowLayout {
        Layout.alignment: Qt.AlignRight
        ActionButton {
            objectName: "entryCancel"
            actionIcon: ActionButton.CancelIcon
            text: qsTr("取消")
            onClicked: {
                vault.discardDraft();
                vault.clearError();
                editor.finished();
            }
        }
        ActionButton {
            objectName: "entrySave"
            actionIcon: ActionButton.ConfirmIcon
            text: vault.pending ? qsTr("核对保存") : qsTr("移动")
            highlighted: true
            onClicked: {
                const value = Object.assign({}, draft, {parent: parentFolder.currentValue});
                if (vault.save(value))
                    editor.finished();
            }
        }
    }
}
