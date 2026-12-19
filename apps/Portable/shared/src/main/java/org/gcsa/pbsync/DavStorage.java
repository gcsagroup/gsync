package org.gcsa.pbsync;

import java.io.IOException;
import java.util.Arrays;
import okhttp3.Credentials;
import okhttp3.HttpUrl;
import okhttp3.MediaType;
import okhttp3.OkHttpClient;
import okhttp3.Request;
import okhttp3.RequestBody;
import okhttp3.Response;

import static java.nio.charset.StandardCharsets.UTF_8;
import static java.util.concurrent.TimeUnit.SECONDS;

/** 远端对象传输。身份验证只发往配置的端点，拒绝重定向和不受限的文件名。 */
public final class DavStorage {
    private static final MediaType BINARY = MediaType.get("application/octet-stream");
    private static final OkHttpClient HTTP = new OkHttpClient.Builder()
        .followRedirects(false).followSslRedirects(false).callTimeout(30, SECONDS).build();

    private final java.util.function.BooleanSupplier revoked;
    private final HttpUrl root;
    private final String authorization;

    public DavStorage(String address, String username, char[] password) throws IOException {
        this(address, username, password, () -> false);
    }

    /** 同步通道在锁定后撤销。已发送的条件写入由下次解锁核对，不再发起新请求。 */
    public DavStorage(String address, String username, char[] password,
                      java.util.function.BooleanSupplier revoked) throws IOException {
        this.revoked = revoked;
        HttpUrl url = HttpUrl.parse(address.trim());
        if (url == null || !url.username().isEmpty() || !url.password().isEmpty()
                || url.query() != null || url.fragment() != null
                || (!url.isHttps() && !Arrays.asList("127.0.0.1", "localhost", "::1").contains(url.host()))) {
            throw new VaultException("请输入 HTTPS WebDAV 目录。");
        }
        root = url.encodedPath().endsWith("/") ? url : url.newBuilder().addPathSegment("").build();
        authorization = Credentials.basic(username, new String(password), UTF_8);
    }

    /** 直连的单次响应保留条件标签和状态。此路径从不安装 OkHttp 磁盘缓存或跟随重定向。 */
    public record ObjectReply(int code,String tag,byte[] data) {}
    public ObjectReply objectRequest(String name,byte[] upload,String tag) throws IOException {
        if(!name.equals("manifest.pbv") && !name.matches("[0-9a-f]{64}\\.pbo")) throw new IOException("保险库对象名无效。");
        if(tag!=null && !tag.matches("\"[!#-~]{0,2046}\"")) throw new IOException("远端版本标签无效。");
        Request.Builder op=request(root.newBuilder().addPathSegment(name).build()).header("Cache-Control","no-store");
        if(upload==null) {
            op.get();
            if(tag!=null) op.header("If-None-Match",tag);
        } else {
            if(upload.length>2*1024*1024) throw new IOException("远端对象超过上限。");
            op.put(RequestBody.create(upload,BINARY)).header(tag==null?"If-None-Match":"If-Match",tag==null?"*":tag);
        }
        try(Response reply=HTTP.newCall(op.build()).execute()) {
            if (revoked.getAsBoolean()) throw new VaultException("保险库已锁定。");
            String etag=reply.header("ETag");
            if(etag!=null && !etag.matches("\"[!#-~]{0,2046}\"")) etag=null;
            byte[] data=upload==null && reply.code()==200 && reply.body()!=null
                ?SpaceSession.readLimited(reply.body().byteStream(),2*1024*1024):new byte[0];
            return new ObjectReply(reply.code(),etag,data);
        }
    }

    /** 仅用于首次绑定。缺少清单不代表目录为空，须再以 Depth 1 核对目录本身和子项。 */
    public byte[] directoryListing() throws IOException {
        String body = "<d:propfind xmlns:d=\"DAV:\"><d:prop><d:resourcetype/></d:prop></d:propfind>";
        Request op = request(root).header("Depth", "1").method("PROPFIND",
            RequestBody.create(body, MediaType.get("application/xml; charset=utf-8"))).build();
        try (Response reply = HTTP.newCall(op).execute()) {
            if (reply.code() != 207 || reply.body() == null) throw new VaultException("无法确认目录为空，请检查 WebDAV 地址和权限。");
            return SpaceSession.readLimited(reply.body().byteStream(), 1024 * 1024);
        }
    }

    /** 规范化的根目录用于校验 DAV 响应，不能从响应中采纳新的服务器地址。 */
    public String address() { return root.toString(); }

    private Request.Builder request(HttpUrl url) throws IOException {
        if (revoked.getAsBoolean()) throw new VaultException("保险库已锁定。");
        return new Request.Builder().url(url).header("Authorization", authorization);
    }

}
