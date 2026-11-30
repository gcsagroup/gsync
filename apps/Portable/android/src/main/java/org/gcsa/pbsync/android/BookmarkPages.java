package org.gcsa.pbsync.android;

import android.graphics.Color;
import android.graphics.pdf.PdfDocument;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import org.gcsa.pbsync.SpaceSession.BookmarkURL;
import okhttp3.Call;
import okhttp3.HttpUrl;
import okhttp3.MediaType;
import okhttp3.OkHttpClient;
import okhttp3.Request;
import okhttp3.Response;
import okhttp3.ResponseBody;
import java.io.*;
import java.nio.charset.Charset;
import java.nio.file.Files;
import java.util.concurrent.TimeUnit;
import static java.nio.charset.StandardCharsets.UTF_8;

final class BookmarkPages {
    static { System.loadLibrary("bookmark_reader"); }
    private static native byte[] render(byte[] format, byte[] title, byte[] url, byte[] body, boolean html);
    private static native String httpStatus(int code);
    private static final int LIMIT = 2 * 1024 * 1024;
    final OkHttpClient client = new OkHttpClient.Builder().followRedirects(false)
        .followSslRedirects(false).callTimeout(15, TimeUnit.SECONDS).build();

    record Result(String status, File file) {}

    Result process(BookmarkURL entry, int index, String format, File directory) throws Exception {
        HttpUrl url = HttpUrl.parse(entry.url());
        boolean check = format.equals("check"), head = check;
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(15);
        for (int hop = 0; hop <= 10; hop++) {
            if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
            if (url == null || !url.username().isEmpty() || !url.password().isEmpty()) throw new IOException("不支持此网址");
            Request request = new Request.Builder().url(url).method(head ? "HEAD" : "GET", null).build();
            Call call = client.newCall(request);
            call.timeout().deadlineNanoTime(deadline);
            try (Response response = call.execute()) {
                int code = response.code();
                String status = httpStatus(code) + " · HTTP " + code;
                if (response.isRedirect() && response.header("Location") != null) {
                    HttpUrl target = url.resolve(response.header("Location"));
                    if (target == null || (url.isHttps() && !target.isHttps())) return new Result(status, null);
                    url = target;
                    continue;
                }
                if (head && (code == 400 || code == 403 || code == 405 || code == 501)) { head = false; continue; }
                if (check || !response.isSuccessful()) return new Result(status, null);
                ResponseBody body = response.body();
                MediaType type = body == null ? null : body.contentType();
                String mime = type == null ? "" : type.type() + "/" + type.subtype();
                boolean pdf = mime.equals("application/pdf") && format.equals("pdf");
                boolean html = mime.equals("text/html") || mime.equals("application/xhtml+xml");
                if (!pdf && !html && !mime.equals("text/plain")) throw new IOException("此内容类型无法转换");
                if (body.contentLength() > LIMIT) throw new IOException("网页超过 2 MB");
                byte[] data = bounded(body.byteStream());
                if (pdf) {
                    if (data.length < 5 || !new String(data, 0, 5, UTF_8).equals("%PDF-")) throw new IOException("网页未返回有效的 PDF");
                } else {
                    Charset charset = type.charset(UTF_8);
                    if (data.length >= 2 && ((data[0] == -1 && data[1] == -2) || (data[0] == -2 && data[1] == -1)))
                        charset = java.nio.charset.StandardCharsets.UTF_16;
                    data = render(format.getBytes(UTF_8), entry.title().getBytes(UTF_8), url.toString().getBytes(UTF_8),
                        new String(data, charset).getBytes(UTF_8), html);
                    if (data == null) throw new IOException("没有可保存的静态正文");
                }
                String safe = entry.title().replaceAll("[\\\\/:*?\"<>|\\p{Cntrl}]", "_");
                safe = safe.substring(0, safe.offsetByCodePoints(0, Math.min(40, safe.codePointCount(0, safe.length()))));
                File file = new File(directory, (index + 1) + "-" + safe + "." + format);
                if (format.equals("pdf") && !pdf) writePDF(new String(data, UTF_8), file);
                else Files.write(file.toPath(), data);
                return new Result("已生成 · " + file.getName(), file);
            }
        }
        throw new IOException("重定向过多");
    }

    private static byte[] bounded(InputStream input) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        byte[] buffer = new byte[16384]; int n;
        while ((n = input.read(buffer)) != -1) {
            if (bytes.size() + n > LIMIT) throw new IOException("网页超过 2 MB");
            bytes.write(buffer, 0, n);
        }
        return bytes.toByteArray();
    }

    private static void writePDF(String text, File file) throws IOException {
        TextPaint paint = new TextPaint(TextPaint.ANTI_ALIAS_FLAG);
        paint.setColor(Color.BLACK); paint.setTextSize(12);
        StaticLayout layout = StaticLayout.Builder.obtain(text, 0, text.length(), paint, 511)
            .setAlignment(Layout.Alignment.ALIGN_NORMAL).setIncludePad(false).build();
        PdfDocument doc = new PdfDocument();
        try {
            int first = 0, number = 1;
            while (first < layout.getLineCount()) {
                if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
                int top = layout.getLineTop(first), end = first + 1;
                while (end < layout.getLineCount() && layout.getLineBottom(end) - top <= 754) end++;
                PdfDocument.Page page = doc.startPage(new PdfDocument.PageInfo.Builder(595, 842, number++).create());
                var canvas = page.getCanvas();
                canvas.translate(42, 44 - top); canvas.clipRect(0, top, 511, layout.getLineBottom(end - 1));
                layout.draw(canvas); doc.finishPage(page);
                first = end;
            }
            try (OutputStream output = Files.newOutputStream(file.toPath())) { doc.writeTo(output); }
        } finally { doc.close(); }
    }
}
