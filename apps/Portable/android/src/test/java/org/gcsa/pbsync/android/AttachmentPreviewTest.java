package org.gcsa.pbsync.android;

import org.gcsa.pbsync.android.AttachmentPreview.Rendered;
import org.junit.Test;
import static org.junit.Assert.*;

/** 仅验证后台交付给预览页的内容和导航范围，不启动界面或实际 PDF 渲染器。 */
public class AttachmentPreviewTest {
    @Test public void skipsBrokenPagesWithoutLosingPosition() {
        Rendered first = Rendered.read(0, 3, i -> { throw new IllegalStateException(); });
        assertNull(first.content());
        assertFalse(first.hasPrevious());
        assertTrue(first.hasNext());
        Rendered middle = Rendered.read(first.index() + 1, 3, i -> { throw new OutOfMemoryError(); });
        assertNull(middle.content());
        assertTrue(middle.hasPrevious());
        assertTrue(middle.hasNext());
        Rendered last = Rendered.read(middle.index() + 1, 3, i -> new PreviewDocument.Page(null, "页" + i));
        assertEquals("页2", last.content().text());
        assertTrue(last.hasPrevious());
        assertFalse(last.hasNext());
    }

    // 单页文件没有相邻页，越界请求也不能交给原生渲染器。
    @Test public void refusesInvalidPageBeforeDecoding() {
        Rendered only = Rendered.read(0, 1, i -> new PreviewDocument.Page(null, ""));
        assertFalse(only.hasPrevious() || only.hasNext());
        for (int index : new int[] {-1, 1})
            assertThrows(IndexOutOfBoundsException.class, () -> Rendered.read(index, 1, i -> { throw new AssertionError(); }));
    }
}
