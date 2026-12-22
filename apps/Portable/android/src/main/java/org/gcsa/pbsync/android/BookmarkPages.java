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
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeUnit;
import static java.nio.charset.StandardCharsets.UTF_8;

/** 归档与助手共用正文提取器，助手仅取静态文本，不下载资源。 */
final class BookmarkPages {
    static { System.loadLibrary("bookmark_reader"); }
    static native byte[] article(byte[] url, byte[] body, boolean html);
    private static native long openArchive(byte[] format, byte[] title, byte[] url, byte[] body, boolean html);
    private static native int count(long page);
    private static native byte[] address(long page, int index);
    private static native boolean allowed(byte[] doc, byte[] url);
    private static native void supply(long page, int index, byte[] finalURL, byte[] mime, byte[] bytes);
    private static native byte[] finish(long page, byte[] directory, byte[] imageFolder);
    private static native boolean needsUsage(long page);
    private static native byte[] usageDocument(long page);
    private static native void fail(long page, int index, byte[] reason);
    private static native void failHttp(long page, int index, int status);
    private static native int referenceCount(long page);
    private static native void markUsed(long page, int id);
    private static native byte[][] issueFields(long page, int id);
    private static native void closeArchive(long page);
    private final Activity owner;
    BookmarkPages(Activity owner) { this.owner = owner; }
    private static native String httpStatus(int code);

    /** 检查链接与助手阅读共享状态提示，不向用户显示数字状态码。 */
    static String pageStatus(int code) {
        return code >= 300 && code < 400 ? "网页跳转未完成" : httpStatus(code);
    }

    /** 仅传递应用定义的保存提示，网络库异常可能包含网址或内部文件名。 */
    static final class PageFailure extends IOException {
        PageFailure(String message) { super(message); }
    }
    private static final int LIMIT = 2 * 1024 * 1024;
    // WebDAV 允许局域网 HTTP 后，网页和每次资源跳转仍只访问 HTTPS 或调试回环地址。
    final OkHttpClient client = new OkHttpClient.Builder().addInterceptor(chain -> {
        HttpUrl url = chain.request().url();
        if (!url.isHttps() && !url.host().equals("127.0.0.1") && !url.host().equals("localhost"))
            throw new PageFailure("请使用以 https:// 开头的网址");
        return chain.proceed(chain.request());
    }).followRedirects(false)
        .followSslRedirects(false).callTimeout(15, TimeUnit.SECONDS).build();

    record MissingResource(String name, String url, String reason) {
        // 原生导出器的诊断可能含状态码、格式标识或网站返回的原始类型。
        String explanation() {
            if (reason.startsWith("HTTP ") && reason.contains(" · "))
                return reason.substring(reason.indexOf(" · ") + 3).replace("未完成重定向", "网页跳转未完成");
            if (reason.startsWith("不支持此资源的响应类型") || reason.startsWith("服务器未提供可识别"))
                return "无法识别这个文件的格式";
            if (reason.contains("访问策略")) return "为保护隐私，已跳过这个链接";
            if (reason.equals("未取得资源响应")) return "未能下载这个文件";
            return reason;
        }
    }
    record Result(String status, File file, File images, List<MissingResource> issues) {
        Result(String status, File file) { this(status, file, null, java.util.Collections.emptyList()); }
    }

    Result process(BookmarkURL entry, int index, String format, File directory) throws Exception {
        HttpUrl url = HttpUrl.parse(entry.url());
        boolean check = format.equals("check"), head = check;
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(15);
        for (int hop = 0; hop <= 10; hop++) {
            if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
            if (url == null || !url.username().isEmpty() || !url.password().isEmpty()) throw new PageFailure("不支持此网址");
            Request request = new Request.Builder().url(url).method(head ? "HEAD" : "GET", null).build();
            Call call = client.newCall(request);
            call.timeout().deadlineNanoTime(deadline);
            try (Response response = call.execute()) {
                int code = response.code();
                String status = pageStatus(code);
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
                if (!pdf && !html && !mime.equals("text/plain")) throw new PageFailure("这个网页无法保存为所选格式");
                if (body.contentLength() > LIMIT) throw new PageFailure("网页超过 2 MB");
                byte[] data = bounded(body.byteStream(), LIMIT);
                String imageName = "images-" + (index + 1);
                File images = new File(directory, imageName);
                List<MissingResource> issues = new ArrayList<>();
                boolean usageChecked = true;
                if (pdf) {
                    if (data.length < 5 || !new String(data, 0, 5, UTF_8).equals("%PDF-")) throw new PageFailure("下载的 PDF 文件无法打开");
                } else {
                    Charset charset = type.charset(UTF_8);
                    if (data.length >= 2 && ((data[0] == -1 && data[1] == -2) || (data[0] == -2 && data[1] == -1)))
                        charset = java.nio.charset.StandardCharsets.UTF_16;
                    long page = openArchive(format.getBytes(UTF_8), entry.title().getBytes(UTF_8), url.toString().getBytes(UTF_8),
                        new String(data, charset).getBytes(UTF_8), html);
                    if (page == 0) throw new PageFailure("没有找到可保存的正文");
                    try {
                        loadResources(page, url);
                        data = finish(page, directory.getAbsolutePath().getBytes(UTF_8), imageName.getBytes(UTF_8));
                        if (data == null) throw new PageFailure("网页或图片无法保存");
                        if (needsUsage(page)) {
                            byte[] probe = usageDocument(page);
                            int[] used = probe == null ? null : BookmarkWebPDF.missingStyles(owner, new String(probe, UTF_8));
                            usageChecked = used != null;
                            if (usageChecked) for (int id : used) markUsed(page, id);
                        }
                        int references = referenceCount(page);
                        for (int id = 0; id < references; id++) {
                            byte[][] fields = issueFields(page, id);
                            if (fields != null) issues.add(new MissingResource(new String(fields[0], UTF_8),
                                new String(fields[1], UTF_8), new String(fields[2], UTF_8)));
                        }
                    } finally { closeArchive(page); }
                }
                String safe = entry.title().replaceAll("[\\\\/:*?\"<>|\\p{Cntrl}]", "_");
                safe = safe.substring(0, safe.offsetByCodePoints(0, Math.min(40, safe.codePointCount(0, safe.length()))));
                File file = new File(directory, (index + 1) + "-" + safe + "." + format);
                if (format.equals("pdf") && !pdf) BookmarkWebPDF.save(owner, new String(data, UTF_8), file);
                else Files.write(file.toPath(), data);
                return new Result("已生成 · " + file.getName() + (usageChecked ? "" : "（网页排版可能不完整）"),
                    file, images.isDirectory() ? images : null, issues);
            }
        }
        throw new PageFailure("网页跳转次数过多");
    }

    private static byte[] bounded(InputStream input, int limit) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        byte[] buffer = new byte[16384]; int n;
        while ((n = input.read(buffer)) != -1) {
            if (bytes.size() + n > limit) throw new PageFailure("网页资源超过大小限制");
            bytes.write(buffer, 0, n);
        }
        return bytes.toByteArray();
    }

    private void loadResources(long page, HttpUrl source) throws IOException {
        int total = 0;
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(90);
        byte[] origin = source.toString().getBytes(UTF_8);
        int i = 0;
        for (; i < count(page) && total < 32 * 1024 * 1024 && System.nanoTime() < deadline; i++) {
            if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
            HttpUrl url = HttpUrl.parse(new String(address(page, i), UTF_8));
            for (int hop = 0; ; hop++) {
                if (url == null || !allowed(origin, url.toString().getBytes(UTF_8))) {
                    fail(page, i, "为保护隐私，已跳过这个链接".getBytes(UTF_8)); break;
                }
                if (hop > 8) { fail(page, i, "网页跳转次数过多".getBytes(UTF_8)); break; }
                Call call = client.newCall(new Request.Builder().url(url).build());
                call.timeout().deadlineNanoTime(Math.min(deadline, System.nanoTime() + TimeUnit.SECONDS.toNanos(8)));
                try (Response response = call.execute()) {
                    if (response.isRedirect() && response.header("Location") != null) {
                        HttpUrl next = url.resolve(response.header("Location"));
                        if (next == null || (url.isHttps() && !next.isHttps())) {
                            fail(page, i, "为保护隐私，已停止跳转".getBytes(UTF_8)); break;
                        }
                        url = next; continue;
                    }
                    ResponseBody body = response.body();
                    if (!response.isSuccessful()) failHttp(page, i, response.code());
                    else if (body == null) fail(page, i, "服务器返回空内容".getBytes(UTF_8));
                    else if (body.contentLength() > 6 * 1024 * 1024) fail(page, i, "资源超过 6 MB 限制".getBytes(UTF_8));
                    else {
                        byte[] asset = bounded(body.byteStream(), 6 * 1024 * 1024);
                        total += asset.length;
                        String mime = body.contentType() == null ? "" : body.contentType().toString();
                        supply(page, i, url.toString().getBytes(UTF_8), mime.getBytes(UTF_8), asset);
                    }
                } catch (IOException error) {
                    if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
                    String reason;
                    if (error instanceof InterruptedIOException) reason = "请求超时";
                    else if (error instanceof java.net.UnknownHostException) reason = "找不到文件所在的网站";
                    else if (error instanceof javax.net.ssl.SSLException) reason = "安全连接失败";
                    else if (error instanceof java.net.ConnectException) reason = "无法连接文件所在的网站";
                    else reason = error instanceof PageFailure ? error.getMessage() : "无法下载文件";
                    fail(page, i, reason.getBytes(UTF_8));
                }
                break;
            }
        }
        String remaining = total >= 32 * 1024 * 1024 ? "网页资源总量达到 32 MB 限制" : "下载超时，请重试";
        for (; i < count(page); i++) fail(page, i, remaining.getBytes(UTF_8));
    }
}
