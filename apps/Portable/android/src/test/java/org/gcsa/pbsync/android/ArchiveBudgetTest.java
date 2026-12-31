package org.gcsa.pbsync.android;

import java.io.ByteArrayInputStream;
import java.io.InterruptedIOException;
import org.junit.Test;
import static org.junit.Assert.*;

/** 用内存流验证归档下载限额，不加载原生阅读器或发起网络请求。 */
public class ArchiveBudgetTest {
    private static final int MB = 1024 * 1024;

    /** 剩余 2 MiB 时，已知超限应零读取，未知长度超限不能交付部分内容。 */
    @Test public void lastAssetUsesRemainingBudget() throws Exception {
        var budget = ArchiveBudget.resources();
        var data = new byte[6 * MB];
        for (int i = 0; i < 5; i++)
            assertEquals(data.length, budget.read(new ByteArrayInputStream(data), data.length).length);
        var stream = new ByteArrayInputStream(data);
        var error = assertThrows(BookmarkPages.PageFailure.class, () -> budget.read(stream, data.length));
        assertEquals(ArchiveBudget.TOTAL_LIMIT, error.getMessage());
        assertEquals(data.length, stream.available());
        assertThrows(BookmarkPages.PageFailure.class, () -> budget.read(stream, -1));
        assertEquals(4 * MB - 1, stream.available());
        assertTrue(budget.exhausted());
    }

    /** 短读、零进展和线程取消都必须停止。恰好到达上限的完整正文仍可保存。 */
    @Test public void documentRequiresCompleteProgress() throws Exception {
        byte[] data = new byte[2 * MB];
        assertEquals(data.length, ArchiveBudget.document().read(new ByteArrayInputStream(data), -1).length);
        assertThrows(BookmarkPages.PageFailure.class,
            () -> ArchiveBudget.document().read(new ByteArrayInputStream(new byte[1]), 2));
        var stalled = new ByteArrayInputStream(data) {
            @Override public int read(byte[] bytes, int offset, int length) { return 0; }
        };
        assertThrows(BookmarkPages.PageFailure.class, () -> ArchiveBudget.document().read(stalled, -1));
        Thread.currentThread().interrupt();
        try {
            assertThrows(InterruptedIOException.class, () -> ArchiveBudget.document().read(stalled, -1));
            assertTrue(Thread.currentThread().isInterrupted());
        } finally { Thread.interrupted(); }
    }
}
