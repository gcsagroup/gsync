package org.gcsa.pbsync.android;

import static java.nio.charset.StandardCharsets.UTF_8;

import java.io.*;
import java.nio.ByteBuffer;
import java.nio.charset.Charset;
import java.util.*;
import java.util.concurrent.TimeUnit;
import okhttp3.*;
import org.gcsa.pbsync.SpaceSession.*;
import org.json.*;

final class BookmarkAI {
    static {
        System.loadLibrary("bookmark_reader");
    }
    private static native byte[] readPage(byte[] url, byte[] data, boolean html);
    private static native byte[] chunks(byte[] fullText);
    private static native byte[] prompt(int stage);
    private static native byte[] responseFormat(int stage);
    static native boolean strengthSupported(byte[] text, byte[] evidence);
    private static native byte[] renderCommonClaim(byte[] relation, byte[] subject, byte[] object, boolean singleSource);

    static String commonClaim(String relation, String subject, String object, boolean singleSource) throws IOException {
        return nativeText(renderCommonClaim(relation.getBytes(UTF_8), subject.getBytes(UTF_8), object.getBytes(UTF_8), singleSource));
    }

    private final OkHttpClient web = new OkHttpClient.Builder()
                                         .followRedirects(false)
                                         .followSslRedirects(false)
                                         .callTimeout(20, TimeUnit.SECONDS)
                                         .build();
    private final OkHttpClient model = new OkHttpClient.Builder()
                                           .followRedirects(false)
                                           .followSslRedirects(false)
                                           .callTimeout(120, TimeUnit.SECONDS)
                                           .readTimeout(120, TimeUnit.SECONDS)
                                           .build();
    private final AISettings settings;
    private volatile boolean cancelled;
    private Call activeRequest;

    BookmarkAI(AISettings settings) {
        this.settings = settings;
    }
    synchronized void close() {
        cancelled = true;
        if (activeRequest != null) activeRequest.cancel();
    }
    boolean cancelled() { return cancelled || Thread.currentThread().isInterrupted(); }

    // 先登记，再执行。锁定若发生在两个动作之间，OkHttp 仍会拒绝已取消的请求。
    private synchronized Call register(Call request) throws InterruptedIOException {
        check();
        activeRequest = request;
        return request;
    }
    void check() throws InterruptedIOException {
        if (cancelled())
            throw new InterruptedIOException("任务已取消");
    }
    record Draft(JSONObject info, String target, String name, String reason) {}
    interface Progress {
        void set(String message);
    }

    private static boolean origin(HttpUrl a, HttpUrl b) {
        return a.scheme().equals(b.scheme()) && a.host().equals(b.host()) && a.port() == b.port();
    }
    private static HttpUrl url(String raw) throws IOException {
        HttpUrl u = HttpUrl.parse(raw);
        if (u == null || !u.username().isEmpty() || !u.password().isEmpty())
            throw new IOException("网址无效或包含身份凭证");
        return u.newBuilder().fragment(null).build();
    }
    private static String nativeText(byte[] bytes) throws IOException {
        if (bytes == null)
            throw new IOException("无法完整解析正文");
        return new String(bytes, UTF_8);
    }

    private int read(String address, List<String> sections, int totalBytes) throws Exception {
        HttpUrl next = url(address), first = next;
        Set<HttpUrl> seen = new HashSet<>();
        for (int page = 1; page <= 16; page++) {
            HttpUrl current = next;
            boolean received = false;
            for (int redirect = 0; redirect <= 10; redirect++) {
                check();
                if (!seen.add(current))
                    throw new IOException("分页或重定向出现循环");
                if (!origin(current, first))
                    throw new IOException("分页跳转到其他来源");
                try (Response answer = register(web.newCall(new Request.Builder().url(current).build())).execute()) {
                    if (answer.isRedirect()) {
                        String location = answer.header("Location");
                        HttpUrl target = location == null ? null : current.resolve(location);
                        if (target == null || (current.isHttps() && !target.isHttps()))
                            throw new IOException("无法验证网页重定向");
                        current = url(target.toString());
                        continue;
                    }
                    if (answer.code() != 200 || answer.header("Content-Range") != null)
                        throw new IOException("未取得完整页面 · HTTP " + answer.code());
                    ResponseBody body = answer.body();
                    MediaType media = body == null ? null : body.contentType();
                    String type = media == null ? "" : media.type() + "/" + media.subtype();
                    boolean html = type.equals("text/html") || type.equals("application/xhtml+xml");
                    if (!html && !type.equals("text/plain"))
                        throw new IOException("此类型没有可核验的网页正文");
                    byte[] bytes = BookmarkPages.bounded(body.byteStream(), 2 * 1024 * 1024);
                    if (body.contentLength() >= 0 && body.contentLength() != bytes.length)
                        throw new IOException("网页传输不完整");
                    Charset charset = media.charset(UTF_8);
                    if (bytes.length >= 2
                        && ((bytes[0] == -1 && bytes[1] == -2) || (bytes[0] == -2 && bytes[1] == -1)))
                        charset = java.nio.charset.StandardCharsets.UTF_16;
                    String text = charset.newDecoder().decode(ByteBuffer.wrap(bytes)).toString();
                    JSONObject decoded = new JSONObject(
                        nativeText(readPage(current.toString().getBytes(UTF_8), text.getBytes(UTF_8), html)));
                    if (page == 1 && decoded.optBoolean("previous"))
                        throw new IOException("收藏指向文章中间页，缺少前文");
                    if (!decoded.getString("reason").isEmpty())
                        throw new IOException(decoded.getString("reason"));
                    String article = decoded.getString("text");
                    if (article.trim().isEmpty())
                        throw new IOException("页面没有可核验的正文");
                    byte[] articleBytes = article.getBytes(UTF_8);
                    totalBytes += articleBytes.length;
                    if (totalBytes > 32 * 1024 * 1024)
                        throw new IOException("整条收藏正文超过 32 MB，未提交分类");
                    JSONArray parts = new JSONArray(nativeText(chunks(articleBytes)));
                    if (parts.length() == 0)
                        throw new IOException("页面没有可读段落");
                    for (int i = 0; i < parts.length(); i++) sections.add(parts.getString(i));
                    if (decoded.getString("next").isEmpty())
                        return totalBytes;
                    next = url(decoded.getString("next"));
                    received = true;
                    break;
                }
            }
            if (!received)
                throw new IOException("重定向过多");
        }
        throw new IOException("超出一次可核验的 16 页分页");
    }

    private JSONObject ask(int stage, JSONObject payload) throws Exception {
        check();
        String instructions = nativeText(prompt(stage));
        boolean local = settings.provider().openAICompatible() && AISettings.loopback(settings.checkedURL(true));
        // 只有本机兼容服务明确拒绝请求格式时，才试用下一种格式。
        for (int mode = local ? 0 : 2; mode <= 2; mode++) {
            JSONObject format = switch (mode) {
                case 0 -> new JSONObject(nativeText(responseFormat(stage)));
                case 1 -> new JSONObject().put("type", "json_object");
                default -> null;
            };
            Request request = settings.provider().generate(settings, instructions, payload, format);
            try { return settings.provider().result(modelResponse(request)); }
            catch (ModelStatus e) {
                if (mode == 2 || (e.code != 400 && e.code != 422)) throw e;
            }
        }
        throw new IOException("模型不支持所需输出格式。");
    }

    static final class ModelStatus extends IOException {
        final int code;
        ModelStatus(int code) { super("模型服务返回 HTTP " + code); this.code = code; }
    }

    private JSONObject modelResponse(Request request) throws Exception {
        try (Response answer = register(model.newCall(request)).execute()) {
            if (!answer.isSuccessful() || answer.body() == null)
                throw new ModelStatus(answer.code());
            return new JSONObject(new String(BookmarkPages.bounded(answer.body().byteStream(), 1024 * 1024), UTF_8));
        }
    }

    List<String> listModels() throws Exception {
        List<String> result = new ArrayList<>();
        Set<String> visited = new HashSet<>();
        String cursor = "";
        do {
            if (!visited.add(cursor) || visited.size() > 100) throw new IOException("模型列表分页重复或过多。");
            cursor = settings.provider().modelPage(modelResponse(settings.provider().models(settings, cursor)), result);
        } while (!cursor.isEmpty());
        return new ArrayList<>(new TreeSet<>(result));
    }

    Draft analyze(AIItem item, List<AIFolder> folders, Progress progress) throws Exception {
        List<String> sections = new ArrayList<>();
        if (item.urls().isEmpty())
            throw new IOException("收藏没有网址");
        int totalBytes = 0;
        for (String address : item.urls()) {
            check();
            totalBytes = read(address, sections, totalBytes);
        }
        return BookmarkEvidence.analyze(item, folders, sections, this::ask, progress);
    }

    record Source(int start, int end, String id) {}
    record Overview(String text, List<Source> sources) {}
    Overview overview(List<AIItem> items, List<Draft> drafts) throws Exception {
        return BookmarkEvidence.overview(items, drafts, this::ask);
    }
}
