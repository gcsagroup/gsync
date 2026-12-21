package org.gcsa.pbsync.android;

import org.gcsa.pbsync.VaultException;
import org.junit.Test;

import java.io.FileNotFoundException;
import java.io.IOException;
import java.nio.file.AccessDeniedException;
import java.nio.file.NoSuchFileException;

import static org.junit.Assert.assertEquals;

/** 保险库界面只能显示固定的业务提示，不能把文件系统、文档提供方和网络异常原文带到界面。 */
public class VaultMessageTest {
    /** 建连失败和服务器证书不受信任不能误报主密码错误，也不能展示底层异常携带的地址。 */
    @Test public void distinguishesConnectionFailuresFromVaultUnlock() {
        String privateDetail = "https://private.example.test/secret";
        var handshake = new javax.net.ssl.SSLHandshakeException(privateDetail);
        assertEquals("无法建立安全连接，请检查服务器的 HTTPS 和证书配置。", ServerLoginFeedback.message(handshake));
        handshake.initCause(new java.security.cert.CertificateException(privateDetail));
        assertEquals("无法验证服务器证书，请检查证书是否受信任、是否与地址匹配。", ServerLoginFeedback.message(handshake));
        assertEquals("服务器连接已中断，请检查网络及服务器的 HTTPS 配置。",
            ServerLoginFeedback.message(new java.net.SocketException(privateDetail)));
        assertEquals("连接服务器超时，请检查网络后重试。", ServerLoginFeedback.message(new java.net.SocketTimeoutException(privateDetail)));
        assertEquals("无法连接服务器，请检查地址、端口及服务是否已启动。",
            ServerLoginFeedback.message(new java.net.ConnectException(privateDetail)));
        assertEquals("无法解锁，请核对主密码或恢复密钥。", ServerLoginFeedback.message(new javax.crypto.AEADBadTagException()));
        assertEquals("无法打开服务器上的保险库，请检查服务器地址和保险库文件。",
            ServerLoginFeedback.message(new IOException(privateDetail)));
    }

    /** 网页工具保留可读的失败原因，不显示原生状态码或网站提供的文件类型。 */
    @Test public void describesMissingWebsiteFiles() {
        assertEquals("访问受限", new BookmarkPages.MissingResource("", "", "HTTP 403 · 访问受限").explanation());
        assertEquals("无法识别这个文件的格式",
            new BookmarkPages.MissingResource("", "", "不支持此资源的响应类型（text/css）").explanation());
        assertEquals("请求超时", new BookmarkPages.MissingResource("", "", "请求超时").explanation());
    }

    @Test public void hidesPrivateLocationAndProviderDetails() {
        String path = "/data/user/0/example/files/vaults/private.gsync";
        String unavailable = "无法访问文件，请检查位置和读写权限。";
        assertEquals(unavailable, MainActivity.message(new NoSuchFileException(path)));
        assertEquals(unavailable, MainActivity.message(new AccessDeniedException(path)));
        assertEquals(unavailable, MainActivity.message(new FileNotFoundException("content://private/document/123")));
        assertEquals(unavailable, MainActivity.message(new SecurityException("未授权读取 " + path)));
        assertEquals("操作未完成，请检查文件、网络或主密码。",
            MainActivity.message(new IOException("连接失败 https://private.example.test/vault/")));
    }

    /** 保留可操作的错误说明，底层原因仅供程序判断。 */
    @Test public void keepsApplicationFeedbackWithoutTheUnderlyingPath() {
        String feedback = "主密码错误或保险库文件损坏。";
        IOException failure = new VaultException(feedback, new IOException("/private/secret.gsync"));
        assertEquals(feedback, MainActivity.message(failure));
    }
}
