package org.gcsa.pbsync.android;

import org.json.JSONArray;
import org.json.JSONObject;
import java.io.*;
import java.net.*;
import java.util.concurrent.atomic.AtomicInteger;
import static java.nio.charset.StandardCharsets.UTF_8;

/** 仅监听模拟器回环的合成模型；拒绝密码、备注或 URL 被带入模型请求。 */
final class FixtureModel implements AutoCloseable {
    private final ServerSocket server;
    private final Thread thread;
    final AtomicInteger chats = new AtomicInteger();
    volatile Throwable failure;

    FixtureModel() throws IOException {
        server = new ServerSocket(0, 8, InetAddress.getByName("127.0.0.1"));
        thread = new Thread(this::serve);
        thread.start();
    }

    String address() { return "http://127.0.0.1:" + server.getLocalPort() + "/v1"; }

    private void serve() {
        while (!server.isClosed()) {
            try (Socket client = server.accept()) {
                client.setSoTimeout(6000);
                var source = okio.Okio.buffer(okio.Okio.source(client));
                String request = source.readUtf8LineStrict();
                int size = 0;
                boolean denyList = false;
                String header;
                while (!(header = source.readUtf8LineStrict()).isEmpty()) {
                    if (header.equalsIgnoreCase("Authorization: Bearer fixture-denied")) denyList = true;
                    if (header.startsWith("Content-Length: ")) size = Integer.parseInt(header.substring(16));
                }
                String reply;
                if (request.startsWith("GET /v1/models ")) {
                    // 模拟无列表权限的兼容网关，允许验证失败后仍能填写模型。
                    if (denyList) {
                        client.getOutputStream().write("HTTP/1.1 403 Forbidden\r\nConnection: close\r\nContent-Length: 0\r\n\r\n".getBytes(UTF_8));
                        continue;
                    }
                    // 长列表覆盖跨屏滚动、行复用和筛选后的选择。
                    JSONArray models = new JSONArray().put(new JSONObject().put("id", "gpt-6.3-astra"));
                    for (int i = 0; i < 80; i++) models.put(new JSONObject().put("id", "other-model-" + i));
                    reply = new JSONObject().put("data", models).toString();
                } else {
                    if (!request.startsWith("POST /v1/chat/completions ") || size < 1 || size > 200000)
                        throw new AssertionError("模型请求格式错误");
                    String body = source.readUtf8(size);
                    if (body.contains("fixture-secret") || body.contains("private-note") || body.contains("example.test"))
                        throw new AssertionError("模型请求包含未授权字段");
                    chats.incrementAndGet();
                    String answer = "你好，很高兴帮你整理收藏。";
                    if (body.contains("候选目录")) {
                        if (!body.contains("网页正文") || !body.contains("网络基础")) throw new AssertionError("未使用正文和目录");
                        // 故意逆序返回，预览必须保持书签顺序。
                        answer = "{\"moves\":[{\"id\":2,\"folder\":3},{\"id\":1,\"folder\":3}]}";
                    }
                    JSONObject message = new JSONObject().put("content", answer);
                    reply = new JSONObject().put("choices", new JSONArray().put(new JSONObject().put("message", message))).toString();
                }
                byte[] data = reply.getBytes(UTF_8);
                client.getOutputStream().write(("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: application/json\r\n"
                    + "Content-Length: " + data.length + "\r\n\r\n").getBytes(UTF_8));
                client.getOutputStream().write(data);
            } catch (Throwable error) {
                if (!server.isClosed()) failure = error;
            }
        }
    }

    @Override public void close() throws Exception {
        server.close();
        thread.join(6000);
        if (failure != null) throw new AssertionError("回环模型验收失败", failure);
    }
}
