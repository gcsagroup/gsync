package org.gcsa.pbsync.android;

import okhttp3.*;
import org.gcsa.pbsync.SpaceSession;
import org.json.JSONObject;
import java.net.InetAddress;
import java.net.Proxy;
import java.net.UnknownHostException;
import java.util.*;
import java.util.concurrent.*;
import static java.nio.charset.StandardCharsets.UTF_8;

/** 仅取用户确认的公开静态正文。网络池、正文缓存和取消范围都限制在一次解锁内。 */
final class AssistantReader implements AutoCloseable {
    record Page(String text, String reason) {
        boolean ready() { return !text.isEmpty(); }
    }

    private final ExecutorService downloads = Executors.newFixedThreadPool(4);
    // 提交与撤销使用同一把锁。线程池关闭时移出的排队任务也必须唤醒等待结果的调用者。
    private final Set<Future<Page>> pending = new HashSet<>();
    private volatile long generation;
    private final Map<String, Page> cache = new LinkedHashMap<>(32, 0.75f, true);
    private final OkHttpClient http;
    private volatile boolean closed;

    AssistantReader() {
        // 在实际连接所用的 DNS 结果上检查地址，避免先检查、后重新解析。独立客户端不带站点登录态。
        this(new OkHttpClient.Builder().proxy(Proxy.NO_PROXY).dns(host -> {
            List<InetAddress> addresses = Dns.SYSTEM.lookup(host);
            for (InetAddress address : addresses) {
                if (!publicAddress(address)) throw new UnknownHostException();
            }
            return addresses;
        }).followRedirects(false).followSslRedirects(false).callTimeout(15, TimeUnit.SECONDS).build());
    }

    AssistantReader(OkHttpClient http) { this.http = http; }

    static boolean publicAddress(InetAddress address) {
        if (address.isAnyLocalAddress() || address.isLoopbackAddress() || address.isLinkLocalAddress()
                || address.isSiteLocalAddress() || address.isMulticastAddress()) return false;
        byte[] raw = address.getAddress();
        int first = raw[0] & 255, second = raw[1] & 255;
        if (raw.length == 16) return (first & 0xe0) == 0x20;
        return first != 0 && first < 224 && !(first == 100 && second >= 64 && second < 128)
            && !(first == 198 && (second == 18 || second == 19));
    }

    /** 相同 URL 只分配一个任务；按输入顺序取回，失败项不进入缓存，下次可补读。 */
    List<Page> read(List<String> urls) throws Exception {
        Map<String, Future<Page>> tasks = new LinkedHashMap<>();
        long batch;
        try {
            synchronized (this) {
                if (closed || Thread.currentThread().isInterrupted()) throw new CancellationException();
                batch = generation;
                for (String url : urls) {
                    if (tasks.containsKey(url)) continue;
                    Future<Page> task = downloads.submit(() -> fetch(url, batch));
                    tasks.put(url, task);
                    pending.add(task);
                }
            }
            List<Page> pages = new ArrayList<>(urls.size());
            for (String url : urls) pages.add(tasks.get(url).get());
            if (batch != generation) throw new CancellationException();
            return pages;
        } finally {
            synchronized (this) {
                for (Future<Page> task : tasks.values()) {
                    pending.remove(task);
                    task.cancel(true);
                }
            }
        }
    }

    private Page fetch(String address, long batch) {
        // 取消运行中的请求会腾出线程，尚未逐个取消的排队任务此时也不得开始读取。
        if (batch != generation) return new Page("", "已取消读取");
        synchronized (cache) {
            Page existing = cache.get(address);
            if (existing != null) return existing;
        }
        HttpUrl url = HttpUrl.parse(address);
        long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(15);
        try {
            for (int hop = 0; hop <= 5 && batch == generation; hop++) {
                if (Thread.currentThread().isInterrupted()) break;
                // OkHttp 可绕过 DNS 直接连接 IP 字面量，故每一跳也单独核验。
                if (url == null || !url.isHttps() || !url.username().isEmpty() || !url.password().isEmpty())
                    return new Page("", "只能阅读以 https:// 开头的公开网页");
                if (url.host().matches("[0-9.]+") || url.host().contains(":")) {
                    if (!publicAddress(InetAddress.getByName(url.host()))) return new Page("", "无法访问非公开网页");
                }
                Call call = http.newCall(new Request.Builder().url(url).build());
                call.timeout().deadlineNanoTime(deadline);
                try (Response response = call.execute()) {
                    if (response.isRedirect() && response.header("Location") != null) {
                        url = url.resolve(response.header("Location"));
                        continue;
                    }
                    if (!response.isSuccessful()) return new Page("", BookmarkPages.pageStatus(response.code()));
                    ResponseBody body = response.body();
                    MediaType type = body == null ? null : body.contentType();
                    String mime = type == null ? "" : type.type() + "/" + type.subtype();
                    boolean html = mime.equals("text/html") || mime.equals("application/xhtml+xml");
                    if (!html && !mime.equals("text/plain")) return new Page("", "网页没有可读的文字");
                    byte[] data = SpaceSession.readLimited(body.byteStream(), 2 * 1024 * 1024);
                    byte[] json = BookmarkPages.article(url.toString().getBytes(UTF_8),
                        new String(data, type.charset(UTF_8)).getBytes(UTF_8), html);
                    JSONObject article = new JSONObject(new String(json, UTF_8));
                    if (article.optBoolean("previous") || !article.optString("next").isEmpty())
                        return new Page("", "未能读完所有页面");
                    String text = article.getString("text");
                    if (text.isEmpty()) return new Page("", article.getString("reason"));
                    if (text.length() > 24000) return new Page("", "文章太长，无法读完");
                    Page result = new Page(text, "");
                    synchronized (cache) {
                        if (batch == generation && !Thread.currentThread().isInterrupted()) {
                            cache.put(address, result);
                            if (cache.size() > 48) cache.remove(cache.keySet().iterator().next());
                        }
                    }
                    return result;
                }
            }
        } catch (Exception unavailable) {
            // 不把带 URL 的网络异常暴露给模型或写入聊天。
            return new Page("", "没有找到正文");
        }
        return new Page("", "未能完成读取");
    }

    /** 撤销当前批次，包括尚未发出网络请求的任务。后续确认的批次可复用阅读器。 */
    synchronized void cancel() {
        generation++;
        for (Future<Page> task : pending) task.cancel(true);
        pending.clear();
        http.dispatcher().cancelAll();
    }

    /** 锁库后禁止提交新批次，不再向调用方交付缓存中的正文。 */
    @Override public synchronized void close() {
        if (closed) return;
        closed = true;
        cancel();
        downloads.shutdownNow();
        synchronized (cache) { cache.clear(); }
    }
}
