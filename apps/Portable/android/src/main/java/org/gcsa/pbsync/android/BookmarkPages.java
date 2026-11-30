package org.gcsa.pbsync.android;

import android.app.Activity;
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
    private static native long openArchive(byte[] format, byte[] title, byte[] url, byte[] body, boolean html);
    private static native int count(long page);
    private static native byte[] address(long page, int index);
    private static native boolean allowed(byte[] doc, byte[] url);
    private static native void supply(long page, int index, byte[] finalURL, byte[] mime, byte[] bytes);
    private static native byte[] finish(long page, byte[] directory, byte[] imageFolder);
    private static native boolean needsUsage(long page);
    private static native byte[] usageDocument(long page);
    private static native int missing(long page);
    private static native void closeArchive(long page);
    private final Activity owner;
    BookmarkPages(Activity owner) { this.owner = owner; }
    private static native String httpStatus(int code);
    private static final int LIMIT = 2 * 1024 * 1024;
    final OkHttpClient client = new OkHttpClient.Builder().followRedirects(false)
        .followSslRedirects(false).callTimeout(15, TimeUnit.SECONDS).build();

    record Result(String status, File file, File images) {
        Result(String status, File file) { this(status, file, null); }
    }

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
                byte[] data = bounded(body.byteStream(), LIMIT);
                String imageName = "images-" + (index + 1);
                File images = new File(directory, imageName);
                int unavailable = 0;
                boolean usageChecked = true;
                if (pdf) {
                    if (data.length < 5 || !new String(data, 0, 5, UTF_8).equals("%PDF-")) throw new IOException("网页未返回有效的 PDF");
                } else {
                    Charset charset = type.charset(UTF_8);
                    if (data.length >= 2 && ((data[0] == -1 && data[1] == -2) || (data[0] == -2 && data[1] == -1)))
                        charset = java.nio.charset.StandardCharsets.UTF_16;
                    long page = openArchive(format.getBytes(UTF_8), entry.title().getBytes(UTF_8), url.toString().getBytes(UTF_8),
                        new String(data, charset).getBytes(UTF_8), html);
                    if (page == 0) throw new IOException("没有可保存的静态正文");
                    try {
                        loadResources(page, url);
                        data = finish(page, directory.getAbsolutePath().getBytes(UTF_8), imageName.getBytes(UTF_8));
                        if (data == null) throw new IOException("网页或图片无法保存");
                        unavailable = missing(page);
                        if (needsUsage(page)) {
                            byte[] probe = usageDocument(page);
                            int used = probe == null ? -1 : BookmarkWebPDF.missingStyles(owner, new String(probe, UTF_8));
                            usageChecked = used >= 0;
                            if (usageChecked) unavailable += used;
                        }
                    } finally { closeArchive(page); }
                }
                String safe = entry.title().replaceAll("[\\\\/:*?\"<>|\\p{Cntrl}]", "_");
                safe = safe.substring(0, safe.offsetByCodePoints(0, Math.min(40, safe.codePointCount(0, safe.length()))));
                File file = new File(directory, (index + 1) + "-" + safe + "." + format);
                if (format.equals("pdf") && !pdf) BookmarkWebPDF.save(owner, new String(data, UTF_8), file);
                else Files.write(file.toPath(), data);
                String warning = unavailable > 0 ? "（页面使用的资源有 " + unavailable + " 项未能保存）" : "";
                return new Result("已生成 · " + file.getName() + warning + (usageChecked ? "" : "（未能核对样式资源）"),
                    file, images.isDirectory() ? images : null);
            }
        }
        throw new IOException("重定向过多");
    }

    private static byte[] bounded(InputStream input, int limit) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        byte[] buffer = new byte[16384]; int n;
        while ((n = input.read(buffer)) != -1) {
            if (bytes.size() + n > limit) throw new IOException("网页资源超过大小限制");
            bytes.write(buffer, 0, n);
        }
        return bytes.toByteArray();
    }

    private void loadResources(long page, HttpUrl source) throws IOException {
        int total = 0;
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(90);
        byte[] origin = source.toString().getBytes(UTF_8);
        for (int i = 0; i < count(page) && total < 32 * 1024 * 1024 && System.nanoTime() < deadline; i++) {
            if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
            HttpUrl url = HttpUrl.parse(new String(address(page, i), UTF_8));
            for (int hop = 0; url != null && hop <= 8 && allowed(origin, url.toString().getBytes(UTF_8)); hop++) {
                Call call = client.newCall(new Request.Builder().url(url).build());
                call.timeout().deadlineNanoTime(Math.min(deadline, System.nanoTime() + TimeUnit.SECONDS.toNanos(8)));
                try (Response response = call.execute()) {
                    if (response.isRedirect() && response.header("Location") != null) {
                        url = url.resolve(response.header("Location")); continue;
                    }
                    ResponseBody body = response.body();
                    if (response.isSuccessful() && body != null && body.contentType() != null && body.contentLength() <= 6 * 1024 * 1024) {
                        byte[] asset = bounded(body.byteStream(), 6 * 1024 * 1024);
                        total += asset.length;
                        supply(page, i, url.toString().getBytes(UTF_8), body.contentType().toString().getBytes(UTF_8), asset);
                    }
                } catch (IOException error) { if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException(); }
                break;
            }
        }
    }
}
