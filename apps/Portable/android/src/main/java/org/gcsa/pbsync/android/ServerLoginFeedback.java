package org.gcsa.pbsync.android;

import java.io.EOFException;
import java.io.InterruptedIOException;
import java.net.ConnectException;
import java.net.NoRouteToHostException;
import java.net.SocketException;
import java.net.SocketTimeoutException;
import java.net.UnknownHostException;
import java.security.cert.CertificateException;
import javax.crypto.BadPaddingException;
import javax.net.ssl.SSLException;
import javax.net.ssl.SSLPeerUnverifiedException;

/** 直连与已保存账号解锁共用的失败提示。只按异常类型判断，绝不显示地址、证书内容或响应正文。 */
final class ServerLoginFeedback {
    private ServerLoginFeedback() {}

    /** 穿透异步任务与网络库的异常包装。证书校验优先于通用 TLS 提示，传输错误优先于解锁提示。 */
    static String message(Exception error) {
        String transport = null;
        boolean unlock = false;
        // 第三方异常可能互为原因，限制遍历深度，不构造堆栈字符串或保存异常对象。
        Throwable cause = error;
        for (int depth = 0; cause != null && depth < 16; depth++, cause = cause.getCause()) {
            if (cause instanceof SSLPeerUnverifiedException || cause instanceof CertificateException)
                return "无法验证服务器证书，请检查证书是否受信任、是否与地址匹配。";
            if (cause instanceof SSLException)
                transport = "无法建立安全连接，请检查服务器的 HTTPS 和证书配置。";
            else if (transport == null) transport = networkMessage(cause);
            if (cause instanceof BadPaddingException) unlock = true;
        }
        if (transport != null) return transport;
        if (unlock) return "无法解锁，请核对主密码或恢复密钥。";
        return "无法打开服务器上的保险库，请检查服务器地址和保险库文件。";
    }

    // 普通 I/O 中断可能源自取消操作，只有明确的超时类型才提示检查网络超时。
    private static String networkMessage(Throwable error) {
        if (error instanceof UnknownHostException) return "找不到服务器，请检查域名和网络连接。";
        if (error instanceof ConnectException || error instanceof NoRouteToHostException)
            return "无法连接服务器，请检查地址、端口及服务是否已启动。";
        if (error instanceof SocketTimeoutException) return "连接服务器超时，请检查网络后重试。";
        if (error instanceof InterruptedIOException) return "服务器请求已中断，请稍后重试。";
        if (error instanceof SocketException || error instanceof EOFException)
            return "服务器连接已中断，请检查网络及服务器的 HTTPS 配置。";
        return null;
    }
}
