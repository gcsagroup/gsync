package org.gcsa.pbsync.android;

import java.io.*;
import java.nio.file.Files;
import java.util.List;
import java.util.zip.ZipFile;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import static org.junit.Assert.*;

/** 使用临时目录核对网页导出的文件名、内容、顺序和失败清理，不启动系统保存框。 */
public class BookmarkExportTest {
    @Rule public TemporaryFolder temp = new TemporaryFolder();

    @Test public void preservesSingleSuccessfulFile() throws Exception {
        File page = temp.newFile("文章.md");
        Files.write(page.toPath(), new byte[] {1, 2, 3});
        var rows = new BookmarkPages.Result[] {new BookmarkPages.Result("失败", null), new BookmarkPages.Result("", page)};
        var result = BookmarkExport.prepare(temp.getRoot(), rows, "md");
        assertEquals(page.getName(), result.name());
        assertEquals("text/markdown", result.mime());
        assertArrayEquals(new byte[] {1, 2, 3}, Files.readAllBytes(result.file().toPath()));
    }

    @Test public void packagesInDisplayOrderWithRelativeImages() throws Exception {
        File folder = temp.newFolder("images-1");
        Files.createFile(folder.toPath().resolve("b.png"));
        Files.createFile(folder.toPath().resolve("a.png"));
        var rows = new BookmarkPages.Result[] {
            new BookmarkPages.Result("", temp.newFile("z.html"), folder, List.of()),
            new BookmarkPages.Result("", temp.newFile("a.html"))};
        var result = BookmarkExport.prepare(temp.getRoot(), rows, "html");
        assertEquals("application/zip", result.mime());
        try (ZipFile zip = new ZipFile(result.file())) {
            assertEquals(List.of("z.html", "images-1/a.png", "images-1/b.png", "a.html"),
                zip.stream().map(entry -> entry.getName()).toList());
        }
    }

    // 目录消失或中断都不能交付不完整的文件，失败后可用同一个缓存目录重试。
    @Test public void failedPackagingRemovesTemporaryOutput() throws Exception {
        File page = temp.newFile("a.html");
        File cache = temp.newFolder("cache");
        var rows = new BookmarkPages.Result[] {
            new BookmarkPages.Result("", page, new File(temp.getRoot(), "missing"), List.of())};
        assertThrows(IOException.class, () -> BookmarkExport.prepare(cache, rows, "html"));
        Thread.currentThread().interrupt();
        try {
            assertThrows(InterruptedIOException.class, () -> BookmarkExport.prepare(cache, rows, "html"));
        } finally { Thread.interrupted(); }
        assertEquals(0, cache.list().length);
        assertTrue(page.exists());
    }
}
