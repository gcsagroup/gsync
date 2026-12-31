package org.gcsa.pbsync.android;

import java.io.IOException;
import java.io.InterruptedIOException;
import java.nio.file.Files;
import java.nio.file.Path;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import static org.junit.Assert.*;

/** 模拟系统 PDF 写入器，仅检查应用临时目录的发布与清理契约。 */
public class PdfOutputTest {
    @Rule public TemporaryFolder folder = new TemporaryFolder();

    @Test public void onlyPublishesFinishedFile() throws Exception {
        Path target = folder.getRoot().toPath().resolve("页面.pdf");
        PdfOutput.write(target, output -> {
            output.write(42);
            assertFalse(Files.exists(target));
        });
        assertArrayEquals(new byte[]{42}, Files.readAllBytes(target));
        assertEquals(1, folder.getRoot().list().length);
    }

    // 即使已写出部分字节，失败和取消也不能损坏原文件或留下打包候选。
    @Test public void failureOrCancellationKeepsPreviousFile() throws Exception {
        Path target = folder.newFile("previous.pdf").toPath();
        Files.write(target, new byte[]{1});
        assertThrows(IOException.class, () -> PdfOutput.write(target, output -> {
            output.write(2);
            throw new IOException("磁盘写入失败");
        }));
        try {
            assertThrows(InterruptedIOException.class, () -> PdfOutput.write(target, output -> {
                output.write(3);
                Thread.currentThread().interrupt();
            }));
            assertTrue(Thread.currentThread().isInterrupted());
        } finally { Thread.interrupted(); }
        assertArrayEquals(new byte[]{1}, Files.readAllBytes(target));
        assertEquals(1, folder.getRoot().list().length);
    }
}
