package org.gcsa.pbsync.android;

import org.gcsa.pbsync.SpaceSession.Attachment;
import org.junit.Test;
import static org.junit.Assert.assertEquals;

/** 卡片和预览只隐藏末段扩展名，不能改写原文件名或把隐藏文件显示为空白。 */
public final class AttachmentNameTest {
    @Test public void displayNameKeepsVersionAndOriginal() {
        Attachment file = new Attachment("file", "行程.v2.PDF", 12);
        assertEquals("行程.v2", file.displayName());
        assertEquals("行程.v2.PDF", file.name());
    }

    @Test public void namesWithoutAFileExtensionStayIntact() {
        for (String name : new String[]{".env", "说明", "名称.", "目录.v2/说明", " .txt"}) {
            assertEquals(name, new Attachment("file", name, 0).displayName());
        }
    }
}
