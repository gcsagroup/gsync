package org.gcsa.pbsync.android;

import java.util.List;
import org.gcsa.pbsync.SpaceSession.Entry;
import org.junit.Test;
import static org.junit.Assert.*;

/** 只用合成摘要核对搜索、目录与回收站的可见范围，不访问真实保险库。 */
public class LibraryRowsTest {
    private final Entry root = new Entry("a", "Work", "login", null, 0, "https://example.invalid",
        "ALICE", "private-value", "notes-only", false);
    private final Entry nested = new Entry("b", "收藏", "bookmark", "directory", 1, "https://other.invalid",
        "", "", "", false);

    @Test public void searchKeepsFieldsIndependent() {
        var rows = new LibraryRows(List.of(root, nested), true);
        assertEquals(List.of(root), rows.visible("alice", null, false));
        assertEquals(List.of(nested), rows.visible("OTHER", null, false));
        assertEquals(List.of(root, nested), rows.visible("invalid", null, false));
        for (String term : List.of("private-value", "notes-only", "work\nhttps", "invalid\nalice"))
            assertTrue(rows.visible(term, null, false).isEmpty());
        assertEquals(List.of(root), rows.visible("", null, false));
        assertEquals(List.of(nested), rows.visible("", "directory", false));
        assertSame(rows.entries(), rows.visible("", null, true));
    }

    // 续页不能重新复制所有历史行，也不能污染已经建好的全库索引。
    @Test public void appendingOnlyChangesTheDirectory() {
        var page = new LibraryRows(List.of(root), false);
        var shown = page.visible("", null, false);
        page.append(new LibraryRows(List.of(nested), false));
        assertSame(shown, page.entries());
        assertEquals(List.of(root, nested), shown);
        assertThrows(UnsupportedOperationException.class, shown::clear);
        var global = new LibraryRows(List.of(nested), true);
        assertThrows(IllegalStateException.class, () -> global.append(page));
        assertThrows(IllegalStateException.class, () -> page.append(global));
    }
}
