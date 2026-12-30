package org.gcsa.pbsync.android;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.util.Arrays;
import org.gcsa.pbsync.AttachmentBlocks;
import org.gcsa.pbsync.VaultException;
import org.junit.Test;
import static org.junit.Assert.*;

/** 仅以合成流模拟文档提供方。记录传入的数组，检查成功交付与失败清理边界。 */
public class NewAccountDraftTest {
    private static final class Document extends ByteArrayInputStream {
        byte[] buffer;
        int largest;
        boolean closed, failClose;
        Document(byte[] bytes) { super(bytes); }
        @Override public int read(byte[] bytes, int offset, int length) {
            buffer = bytes;
            largest = Math.max(largest, bytes.length);
            return super.read(bytes, offset, Math.min(length, 8191));
        }
        @Override public void close() throws IOException {
            closed = true;
            if (failClose) throw new IOException();
        }
    }

    /** 上限内只用固定缓冲，分段读取结果与重新打开的文档一致，包括空文件。 */
    @Test public void boundedSelectionAndExactRead() throws Exception {
        for (int size : new int[]{0, 25_000, AttachmentBlocks.MAX}) {
            byte[] body = new byte[size];
            Arrays.fill(body, (byte) 3);
            var input = new Document(body);
            var file = NewAccountDraft.File.inspect("合成附件", null, input);
            assertEquals(size, file.card().size());
            assertTrue(input.closed && input.largest <= 16 * 1024);
            assertArrayEquals(new byte[input.buffer.length], input.buffer);
            var reopened = new Document(body);
            byte[] result = file.verified(reopened);
            assertArrayEquals(body, result);
            if (size > 0) assertSame(reopened.buffer, result);
            assertTrue(reopened.closed);
        }
    }

    /** 选择失败或原文件变化时，不返回部分文件，也不在临时数组里留下内容。 */
    @Test public void failedReadsWipeBuffers() throws Exception {
        var large = new Document(new byte[AttachmentBlocks.MAX + 2]);
        assertThrows(VaultException.class, () -> NewAccountDraft.File.inspect("大文件", null, large));
        assertEquals(1, large.available());
        assertTrue(large.closed);
        var file = NewAccountDraft.File.inspect("样本", null, new Document(new byte[]{1, 2}));
        for (byte[] body : new byte[][]{{1}, {1, 3}, {1, 2, 3}, {1, 2}}) {
            var input = new Document(body);
            input.failClose = Arrays.equals(body, new byte[]{1, 2});
            assertThrows(IOException.class, () -> file.verified(input));
            assertTrue(input.closed);
            assertArrayEquals(new byte[2], input.buffer);
        }
    }
}
