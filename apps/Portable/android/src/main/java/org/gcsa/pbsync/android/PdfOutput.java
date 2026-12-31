package org.gcsa.pbsync.android;

import java.io.IOException;
import java.io.InterruptedIOException;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;

/** 仅供网页导出的后台任务写入应用私有目录。成功关闭输出流后才让打包器看到最终文件。 */
final class PdfOutput {
    private PdfOutput() {}

    /** 调用方独占已完成绘制的 PDF，写入器不负责关闭文档或流。 */
    interface Writer { void writeTo(OutputStream output) throws IOException; }

    static void write(Path target, Writer writer) throws IOException {
        checkInterrupted();
        Path staging = Files.createTempFile(target.getParent(), ".web-", ".part");
        try {
            try (OutputStream output = Files.newOutputStream(staging)) {
                writer.writeTo(output);
            }
            // 系统 PDF 序列化可能在收到中断后仍然返回成功，不得发布这次已取消的结果。
            checkInterrupted();
            Files.move(staging, target, StandardCopyOption.ATOMIC_MOVE);
        } catch (IOException | RuntimeException | Error failure) {
            try { Files.deleteIfExists(staging); }
            catch (IOException cleanup) { failure.addSuppressed(cleanup); }
            throw failure;
        }
    }

    private static void checkInterrupted() throws InterruptedIOException {
        if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
    }
}
