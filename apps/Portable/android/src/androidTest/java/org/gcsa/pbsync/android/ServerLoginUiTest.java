package org.gcsa.pbsync.android;

import android.view.View;
import android.widget.Button;
import android.widget.EditText;
import android.widget.ProgressBar;
import android.widget.TextView;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;

import static org.gcsa.pbsync.android.VaultInteropTest.*;

/** 用回环服务验证同一表单的进度和重试。仅显式指定测试地址时检查无凭据的服务器响应。 */
final class ServerLoginUiTest {
    /** 以应用的网络配置检查测试端点，不携带登录信息、不跟随跳转、不读取或保存文件。 */
    static void checkEndpoint(String address) throws Exception {
        String base = new org.gcsa.pbsync.DavStorage(address, "", new char[0]).address();
        var client = new okhttp3.OkHttpClient.Builder().followRedirects(false).followSslRedirects(false).build();
        var request = new okhttp3.Request.Builder().url(base + "manifest.pbv").head().build();
        try (var reply = client.newCall(request).execute()) {
            check(reply.code() == 401, "测试服务未按预期请求身份验证");
            if (request.isHttps()) check(reply.handshake() != null, "未建立 HTTPS 会话");
        }
    }

    private static EditText field(View form, String label) {
        return form.findViewById(find(form, TextView.class, label).getLabelFor());
    }

    /** 服务响应前必须能看到原按钮动画，失败后保留输入，第二次连接应替换旧提示。 */
    static void verifyRetry(VaultInteropTest runner) throws Exception {
        try (ServerSocket server = new ServerSocket(0, 2, InetAddress.getByName("127.0.0.1"))) {
            server.setSoTimeout(10000);
            String url = "http://127.0.0.1:" + server.getLocalPort() + "/dav/";
            Button[] submit = new Button[1];
            runner.untilUi("填写回环登录表单", () -> {
                submit[0] = (Button)visible(Button.class, "连接");
                if (submit[0] == null) return false;
                View form = submit[0].getRootView();
                // 明文提醒应跟随协议变化，改回 HTTPS 后不能残留。
                EditText address = field(form, "服务器地址");
                String warning = "HTTP 会明文传输用户名和密码，请仅在可信局域网使用。";
                address.setText("http://192.168.1.10/dav/");
                check(visible(TextView.class, warning) != null, "未提示 HTTP 传输风险");
                address.setText("https://example.test/dav/");
                check(visible(TextView.class, warning) == null, "HTTPS 地址仍有明文提示");
                address.setText(url);
                field(form, "用户名").setText("fixture");
                field(form, "密码").setText("fixture-only");
                find(form, Button.class, "显示服务器密码").performClick();
                check(field(form, "密码").getTransformationMethod() == null
                    && field(form, "解锁保险库").getTransformationMethod() != null, "两类口令显隐应相互独立");
                field(form, "解锁保险库").setText("fixture-master");
                return true;
            });
            verifyResponse(runner, submit[0], server, "401 Unauthorized", "登录失败，请核对服务器用户名和密码。");
            verifyResponse(runner, submit[0], server, "404 Not Found", "此目录下未找到保险库，请检查服务器地址和目录。");
        }
    }

    private static void verifyResponse(VaultInteropTest runner, Button submit, ServerSocket server,
                                       String status, String message) throws Exception {
        runner.untilUi("原位显示连接进度", () -> {
            View form = submit.getRootView();
            if (!submit.isShown() || !submit.isEnabled()) return false;
            int height = submit.getHeight();
            check(submit.performClick(), "连接按钮不可用");
            View spinner = find((View)submit.getParent(), ProgressBar.class, null);
            check(spinner != null && spinner.isShown() && submit.getHeight() == height && submit.length() == 0
                && "正在连接服务器".contentEquals(submit.getContentDescription()), "连接时未保留原按钮进度");
            check(!submit.isEnabled() && !field(form, "密码").isEnabled() && field(form, "服务器地址").isShown(),
                "连接时关闭了表单或允许重复提交");
            check(field(form, "密码").getTransformationMethod() != null
                && !find(form, Button.class, "显示服务器密码").isEnabled(), "提交时未重新遮盖口令");
            return true;
        });
        // 只检查清单请求的路径，跳过授权头，不回显任何请求内容。
        try (Socket client = server.accept()) {
            client.setSoTimeout(5000);
            var source = okio.Okio.buffer(okio.Okio.source(client));
            check(source.readUtf8LineStrict().startsWith("GET /dav/manifest.pbv "), "未读取远端清单");
            while (!source.readUtf8LineStrict().isEmpty()) { /* 消费剩余请求头 */ }
            client.getOutputStream().write(("HTTP/1.1 " + status + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")
                .getBytes(StandardCharsets.US_ASCII));
        }
        runner.untilUi("原登录窗口显示失败原因", () -> {
            if (visible(TextView.class, message) == null) return false;
            View form = submit.getRootView();
            check(submit == visible(Button.class, "连接") && submit.isEnabled()
                && find(form, TextView.class, message) != null, "连接失败未回到同一表单");
            check(field(form, "密码").isEnabled() && field(form, "解锁保险库").length() > 0
                && "fixture".contentEquals(field(form, "用户名").getText()), "连接失败后输入内容丢失");
            return true;
        });
    }
}
