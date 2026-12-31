package org.gcsa.pbsync.android;

import java.io.*;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.Comparator;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

/** 将已处理的网页按用户选择顺序交给系统保存框。输入来自本次导出的私有目录。 */
record BookmarkExport(File file, String name, String mime) {
    /** 成功后暂存文件归调用方；取消、缺失资源或写入失败时不交付部分文件。 */
    static BookmarkExport prepare(File cache, BookmarkPages.Result[] results, String format) throws IOException {
        var pages = Arrays.stream(results).filter(row -> row.file() != null).toArray(BookmarkPages.Result[]::new);
        if (pages.length == 0) throw new IOException("没有可保存的网页");
        File pending = File.createTempFile("bookmark-save-", ".tmp", cache);
        boolean ready = false;
        try {
            BookmarkExport export;
            byte[] buffer = new byte[32768];
            try (OutputStream output = new BufferedOutputStream(new FileOutputStream(pending))) {
                if (pages.length == 1 && pages[0].images() == null) {
                    File source = pages[0].file();
                    copy(source, output, buffer);
                    String mime = switch (format) {
                        case "pdf" -> "application/pdf";
                        case "html" -> "text/html";
                        default -> "text/markdown";
                    };
                    export = new BookmarkExport(pending, source.getName(), mime);
                } else {
                    try (var zip = new ZipOutputStream(output)) {
                        for (var page : pages) {
                            entry(zip, page.file(), "", buffer);
                            File images = page.images();
                            if (images == null) continue;
                            File[] files = images.listFiles();
                            if (files == null) throw new IOException("无法读取网页图片目录");
                            Arrays.sort(files, Comparator.comparing(File::getName));
                            for (File image : files) entry(zip, image, images.getName() + "/", buffer);
                        }
                    }
                    export = new BookmarkExport(pending, "Gsync-网页-" + format + ".zip", "application/zip");
                }
            }
            ready = true;
            return export;
        } finally {
            if (!ready) Files.deleteIfExists(pending.toPath());
        }
    }

    private static void entry(ZipOutputStream zip, File source, String prefix, byte[] buffer) throws IOException {
        zip.putNextEntry(new ZipEntry(prefix + source.getName()));
        copy(source, zip, buffer);
        zip.closeEntry();
    }

    // 大批量导出在压缩过程中也要响应关闭，不能等所有网页打包完才释放目录。
    private static void copy(File source, OutputStream output, byte[] buffer) throws IOException {
        try (InputStream input = new FileInputStream(source)) {
            while (true) {
                if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
                int count = input.read(buffer);
                if (count < 0) return;
                output.write(buffer, 0, count);
            }
        }
    }
}
