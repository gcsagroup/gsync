package org.gcsa.pbsync.android;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.InterruptedIOException;
import org.gcsa.pbsync.android.BookmarkPages.PageFailure;

/** 单页串行下载的字节预算。正文与附属资源独立计量，响应及输入流由调用方关闭。 */
final class ArchiveBudget {
    private static final int MB = 1024 * 1024;
    static final String TOTAL_LIMIT = "网页资源总量达到 32 MB 限制";
    private final int perFile;
    private final String fileLimit;
    private final byte[] buffer = new byte[16384];
    private int remaining;

    private ArchiveBudget(int total, int perFile, String fileLimit) {
        remaining = total;
        this.perFile = perFile;
        this.fileLimit = fileLimit;
    }

    static ArchiveBudget document() { return new ArchiveBudget(2 * MB, 2 * MB, "网页超过 2 MB"); }
    static ArchiveBudget resources() { return new ArchiveBudget(32 * MB, 6 * MB, "资源超过 6 MB 限制"); }
    boolean exhausted() { return remaining == 0; }

    /** 已知超限时不读正文。未知长度最多多探测一字节，下载中断或超限前已读的字节也占用总额度。 */
    byte[] read(InputStream input, long declared) throws IOException {
        int limit = Math.min(perFile, remaining);
        String reason = remaining < perFile ? TOTAL_LIMIT : fileLimit;
        if (exhausted() || declared > limit) throw new PageFailure(reason);
        var result = new ByteArrayOutputStream(declared >= 0 ? (int) declared : Math.min(buffer.length, limit));
        while (true) {
            if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
            int space = limit - result.size();
            int count = input.read(buffer, 0, Math.min(buffer.length, space + 1));
            if (count == -1) break;
            if (count <= 0) throw new PageFailure("无法继续读取网页内容");
            remaining = Math.max(0, remaining - count);
            if (count > space) throw new PageFailure(reason);
            result.write(buffer, 0, count);
        }
        if (declared >= 0 && result.size() != declared) throw new PageFailure("网页内容不完整");
        return result.toByteArray();
    }
}
