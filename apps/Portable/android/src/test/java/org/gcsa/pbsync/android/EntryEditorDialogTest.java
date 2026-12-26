package org.gcsa.pbsync.android;

import org.gcsa.pbsync.SpaceSession.Entry;
import org.junit.Test;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

/** 使用合成条目验证退出保护，比较可编辑内容而非控件的焦点或显隐状态。 */
public final class EntryEditorDialogTest {
    @Test public void newEntryKeepsOpeningFolderUntilMoved() {
        assertFalse(EntryEditorDialog.changed(null, "folder", "folder", "", "", "", "", ""));
        assertTrue(EntryEditorDialog.changed(null, "folder", null, "", "", "", "", ""));
        assertTrue(EntryEditorDialog.changed(null, null, null, "", "", "", "", "第二行\n"));
    }

    @Test public void restoredTextDoesNotRequireDiscard() {
        Entry item = new Entry("id", "示例", "login", null, 0, "url", "user", "é", "备注", false);
        StringBuilder password = new StringBuilder("e\u0301");
        // 看似相同的口令也可能是不同的输入。只有完整撤销到原文才能跳过确认。
        assertTrue(EntryEditorDialog.changed(item, null, null, "示例", "url", "user", password, "备注"));
        password.replace(0, password.length(), item.password());
        assertFalse(EntryEditorDialog.changed(item, null, null, "示例", "url", "user", password, "备注"));
        assertTrue(EntryEditorDialog.changed(item, null, null, "示例", "url", "", password, "备注"));
        assertTrue(EntryEditorDialog.changed(item, null, null, "示例", "url", "user", password, "备注 "));
    }
}
