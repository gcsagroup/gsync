package org.gcsa.pbsync;

import java.io.IOException;
import java.util.regex.Pattern;
import okhttp3.Credentials;
import okhttp3.HttpUrl;
import okhttp3.MediaType;
import okhttp3.OkHttpClient;
import okhttp3.Request;
import okhttp3.RequestBody;
import okhttp3.Response;
import okhttp3.ResponseBody;

import static java.nio.charset.StandardCharsets.UTF_8;
import static java.util.concurrent.TimeUnit.SECONDS;

/** 远端对象传输。身份验证只发往配置的端点，拒绝重定向和不受限的文件名。 */
public final class DavStorage {
    private static final MediaType BINARY = MediaType.get("application/octet-stream");
    private static final int MAX_OBJECT = 2 * 1024 * 1024;
    private static final Pattern BLOCK_NAME = Pattern.compile("[0-9a-f]{64}\\.pbo");
    private static final Pattern STRONG_ETAG = Pattern.compile("\"[!#-~]{0,2046}\"");
    private static final OkHttpClient HTTP = new OkHttpClient.Builder()
        .followRedirects(false).followSslRedirects(false).callTimeout(30, SECONDS).build();
    // 局域网明文连接不经过系统代理，避免把登录信息交给代理服务器。
    private static final OkHttpClient LOCAL_HTTP = HTTP.newBuilder().proxy(java.net.Proxy.NO_PROXY).build();

    private final java.util.function.BooleanSupplier revoked;
    private final HttpUrl root;
    private final String authorization;

    /** 只允许 Windows 服务端支持的私网 IPv4 字面量和本机回环，不通过域名解析决定是否发送明文凭据。 */
    private static boolean localHttpHost(String host) {
        if (host.equals("localhost") || host.equals("127.0.0.1") || host.equals("::1")) return true;
        String[] parts = host.split("\\.", -1);
        if (parts.length != 4) return false;
        for (String part : parts) {
            if (!part.matches("0|[1-9][0-9]{0,2}") || Integer.parseInt(part) > 255) return false;
        }
        int first = Integer.parseInt(parts[0]), second = Integer.parseInt(parts[1]);
        return first == 10 || (first == 172 && second >= 16 && second <= 31) || (first == 192 && second == 168);
    }

    /** 仅使用用户填写的服务地址，禁止用跳转替换凭据接收方。 */
    public DavStorage(String address, String username, char[] password) throws IOException {
        this(address, username, password, () -> false);
    }

    /** 同步通道在锁定后撤销。已发送的条件写入由下次解锁核对，不再发起新请求。 */
    public DavStorage(String address, String username, char[] password,
                      java.util.function.BooleanSupplier revoked) throws IOException {
        this.revoked = revoked;
        String value = address.trim();
        HttpUrl url = HttpUrl.parse(value);
        if (url == null || !url.username().isEmpty() || !url.password().isEmpty()
                || url.query() != null || url.fragment() != null
                || !value.regionMatches(true, 0, url.scheme() + "://", 0, url.scheme().length() + 3)) {
            throw new VaultException("请输入完整的服务器地址，包含 https:// 或 http://。");
        }
        // HTTP 只能由用户显式选择，TLS 失败时绝不自动降级。
        if (!url.isHttps() && !localHttpHost(url.host())) {
            throw new VaultException("HTTP 仅支持局域网 IP 地址，其他地址请使用 HTTPS。");
        }
        root = url.encodedPath().endsWith("/") ? url : url.newBuilder().addPathSegment("").build();
        authorization = Credentials.basic(username, new String(password), UTF_8);
    }

    /** 直连的单次响应保留条件标签和状态。此路径从不安装 OkHttp 磁盘缓存或跟随重定向。 */
    public record ObjectReply(int code,String tag,byte[] data) {}
    /** GET 使用条件读取，PUT 必须创建或按明确版本替换。锁定后不交付在途结果。 */
    public ObjectReply objectRequest(String name,byte[] upload,String tag) throws IOException {
        if(!name.equals("manifest.pbv") && !BLOCK_NAME.matcher(name).matches()) throw new IOException("保险库对象名无效。");
        if(tag!=null && !STRONG_ETAG.matcher(tag).matches()) throw new IOException("远端版本标签无效。");
        Request.Builder op=request(root.newBuilder().addPathSegment(name).build()).header("Cache-Control","no-store");
        if(upload==null) {
            op.get();
            if(tag!=null) op.header("If-None-Match",tag);
        } else {
            if(upload.length>MAX_OBJECT) throw new IOException("远端对象超过上限。");
            op.put(RequestBody.create(upload,BINARY)).header(tag==null?"If-None-Match":"If-Match",tag==null?"*":tag);
        }
        try(Response reply=client().newCall(op.build()).execute()) {
            checkActive();
            String etag=reply.header("ETag");
            if(etag!=null && !STRONG_ETAG.matcher(etag).matches()) etag=null;
            byte[] data=upload==null && reply.code()==200 && reply.body()!=null
                ?readBody(reply.body(), MAX_OBJECT):new byte[0];
            return new ObjectReply(reply.code(),etag,data);
        }
    }

    /** 仅用于首次绑定。缺少清单不代表目录为空，须再以 Depth 1 核对目录本身和子项。 */
    public byte[] directoryListing() throws IOException {
        String body = "<d:propfind xmlns:d=\"DAV:\"><d:prop><d:resourcetype/></d:prop></d:propfind>";
        Request op = request(root).header("Depth", "1").method("PROPFIND",
            RequestBody.create(body, MediaType.get("application/xml; charset=utf-8"))).build();
        try (Response reply = client().newCall(op).execute()) {
            checkActive();
            if (reply.code() != 207 || reply.body() == null) throw new VaultException("无法确认目录为空，请检查服务器地址和访问权限。");
            return readBody(reply.body(), 1024 * 1024);
        }
    }

    private OkHttpClient client() { return root.isHttps() ? HTTP : LOCAL_HTTP; }

    /** 规范化的根目录用于校验 DAV 响应，不能从响应中采纳新的服务器地址。 */
    public String address() { return root.toString(); }

    // 长度头只用于提前拒绝，未知长度和解压后的实际数据仍按字节核对。读取期间可能已经锁库。
    private byte[] readBody(ResponseBody body, int limit) throws IOException {
        if (body.contentLength() > limit) throw new VaultException("文件超过大小上限。");
        byte[] data = SpaceSession.readLimited(body.byteStream(), limit);
        checkActive();
        return data;
    }

    private void checkActive() throws VaultException {
        if (revoked.getAsBoolean()) throw new VaultException("保险库已锁定。");
    }

    private Request.Builder request(HttpUrl url) throws IOException {
        checkActive();
        return new Request.Builder().url(url).header("Authorization", authorization);
    }

}
