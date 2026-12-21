package org.gcsa.pbsync.android;

import java.io.EOFException;
import java.io.InterruptedIOException;
import java.net.ConnectException;
import java.net.NoRouteToHostException;
import java.net.SocketException;
import java.net.UnknownHostException;
import java.security.cert.CertificateException;
import javax.crypto.BadPaddingException;
import javax.net.ssl.SSLException;
import javax.net.ssl.SSLPeerUnverifiedException;

/** 直连与已保存账号解锁共用的失败提示。只按异常类型判断，绝不显示地址、证书内容或响应正文。 */
final class ServerLoginFeedback {
    private ServerLoginFeedback() {}

    /** TLS 协商失败和对端重置都可能发生在登录前，不能据此判定用户名或主密码错误。 */
    static String message(Exception error) {
        if (error instanceof SSLPeerUnverifiedException || error instanceof CertificateException
                || error.getCause() instanceof CertificateException)
            return "无法验证服务器证书，请检查证书是否受信任、是否与地址匹配。";
        if (error instanceof SSLException)
            return "无法建立安全连接，请检查服务器的 HTTPS 和证书配置。";
        if (error instanceof UnknownHostException) return "找不到服务器，请检查域名和网络连接。";
        if (error instanceof ConnectException || error instanceof NoRouteToHostException)
            return "无法连接服务器，请检查地址、端口及服务是否已启动。";
        if (error instanceof InterruptedIOException) return "连接服务器超时，请检查网络后重试。";
        if (error instanceof SocketException || error instanceof EOFException)
            return "服务器连接已中断，请检查网络及服务器的 HTTPS 配置。";
        if (error instanceof BadPaddingException) return "无法解锁，请核对主密码或恢复密钥。";
        return "无法打开服务器上的保险库，请检查服务器地址和保险库文件。";
    }
}
