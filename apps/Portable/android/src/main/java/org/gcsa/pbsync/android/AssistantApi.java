package org.gcsa.pbsync.android;

import okhttp3.HttpUrl;
import okhttp3.MediaType;
import okhttp3.OkHttpClient;
import okhttp3.Request;
import okhttp3.RequestBody;
import okhttp3.Response;
import org.gcsa.pbsync.SpaceSession;
import org.json.JSONArray;
import org.json.JSONObject;

import java.io.IOException;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.TreeSet;
import java.util.concurrent.TimeUnit;
import static java.nio.charset.StandardCharsets.UTF_8;

/** 只接受明确的对话消息，不持有保险库。列表查询与对话各自拥有可取消的 HTTP 客户端。 */
final class AssistantApi {
    /** 只根据状态码提供下一步建议，不展示服务器原文、请求地址或密钥。 */
    static final class ServiceFailure extends IOException {
        ServiceFailure(int status) {
            super(switch (status) {
                case 401, 403 -> "无法使用这个模型，请检查服务密钥和使用权限。";
                case 404 -> "找不到服务或模型，请检查服务地址和模型名称。";
                case 429 -> "请求过多或额度不足，请稍后再试或检查剩余额度。";
                default -> status >= 500 ? "模型服务暂时不可用，请稍后再试。" : "请求未完成，请检查模型设置。";
            });
        }
    }

    enum Provider {
        OPENAI("OpenAI", "https://api.openai.com/v1/chat/completions"),
        CLAUDE("Claude", "https://api.anthropic.com/v1/messages"),
        GEMINI("Gemini", "https://generativelanguage.googleapis.com/v1beta/models"),
        GROK("Grok", "https://api.x.ai/v1/chat/completions"),
        OLLAMA("Ollama", "https://ollama.com/api", "http://127.0.0.1:11434");

        final String label;
        final String[] addresses;
        Provider(String label, String... addresses) { this.label = label; this.addresses = addresses; }
        @Override public String toString() { return label; }
    }

    /** 模型原名用于协议，界面显示名不回写；禁止默认记录携带密钥的配置。 */
    record Config(Provider provider, String address, String key, String model) {
        @Override public String toString() { return provider.label; }
        Config select(String name) { return new Config(provider, address, key, name); }

        /** 内置云端地址缺少认证时不自动发请求。自建兼容服务和 Ollama 仍可免密列出模型。 */
        boolean canListModels() {
            try {
                HttpUrl url = endpoint(true);
                return !key.isEmpty() || provider == Provider.OLLAMA
                    || !url.host().equals(HttpUrl.get(provider.addresses[0]).host());
            } catch (IOException invalidAddress) {
                return false;
            }
        }

        HttpUrl endpoint(boolean list) throws IOException {
            HttpUrl base = HttpUrl.parse(address);
            if (base == null || !base.username().isEmpty() || !base.password().isEmpty()
                    || base.fragment() != null || base.query() != null
                    || (!base.isHttps() && !base.host().equals("127.0.0.1") && !base.host().equals("localhost")))
                throw new IOException("请输入以 https:// 开头的服务地址。本机服务也可使用 http://localhost。");
            String path = base.encodedPath().replaceFirst("/+$", "");
            switch (provider) {
                case OLLAMA -> {
                    path = path.replaceFirst("/api/(tags|chat)$", "/api");
                    if (!path.endsWith("/api")) path += "/api";
                    path += list ? "/tags" : "/chat";
                }
                case GEMINI -> {
                    if (path.isEmpty()) path = "/v1beta";
                    path = path.replaceFirst("/models/.*$", "/models");
                    if (!path.endsWith("/models")) path += "/models";
                    if (!list) return base.newBuilder().encodedPath(path)
                        .addPathSegment(model.replaceFirst("^models/", "") + ":generateContent").build();
                }
                default -> {
                    String suffix = provider == Provider.CLAUDE ? "/messages" : "/chat/completions";
                    if (path.isEmpty()) path = "/v1";
                    if (path.matches(".*/v1(beta|alpha)?$")) path += suffix;
                    if (list) path = path.substring(0, path.endsWith(suffix)
                        ? path.length() - suffix.length() : path.lastIndexOf('/')) + "/models";
                }
            }
            return base.newBuilder().encodedPath(path).build();
        }
    }

    record Message(boolean user, String text) {}

    /** 保留版本、小数和 Ollama 标签，搜索同时匹配原始 ID。 */
    static String display(String name) {
        String[] parts = name.split("[-_]");
        StringBuilder label = new StringBuilder();
        for (String part : parts) {
            if (part.isEmpty()) continue;
            if (label.length() != 0) label.append(Character.isDigit(part.charAt(0)) ? '-' : ' ');
            if (part.equalsIgnoreCase("gpt") || part.equalsIgnoreCase("api"))
                label.append(part.toUpperCase(Locale.ROOT));
            else label.append(Character.toUpperCase(part.charAt(0))).append(part.substring(1));
        }
        return label.toString();
    }

    // 不跟随跳转，避免把自定义认证头或对话交给另一个主机。失败响应不写日志或直接显示。
    private final OkHttpClient http = new OkHttpClient.Builder().followRedirects(false)
        .followSslRedirects(false).retryOnConnectionFailure(false)
        .readTimeout(90, TimeUnit.SECONDS).callTimeout(100, TimeUnit.SECONDS).build();

    void cancel() { http.dispatcher().cancelAll(); }

    private JSONObject request(Config config, JSONObject payload) throws Exception {
        Request.Builder builder = new Request.Builder().url(config.endpoint(payload == null));
        if (config.provider == Provider.CLAUDE) builder.header("anthropic-version", "2023-06-01");
        if (!config.key.isEmpty()) {
            switch (config.provider) {
                case CLAUDE -> builder.header("x-api-key", config.key);
                case GEMINI -> builder.header("x-goog-api-key", config.key);
                default -> builder.header("Authorization", "Bearer " + config.key);
            }
        }
        if (payload != null) builder.post(RequestBody.create(payload.toString(), MediaType.get("application/json")));
        if (Thread.currentThread().isInterrupted()) throw new InterruptedException();
        var call = http.newCall(builder.build());
        if (payload == null) call.timeout().timeout(20, TimeUnit.SECONDS);
        try (Response response = call.execute()) {
            if (!response.isSuccessful() || response.body() == null)
                throw new ServiceFailure(response.code());
            return new JSONObject(new String(SpaceSession.readLimited(response.body().byteStream(), 2 * 1024 * 1024), UTF_8));
        }
    }

    List<String> models(Config config) throws Exception {
        boolean gemini = config.provider == Provider.GEMINI, ollama = config.provider == Provider.OLLAMA;
        JSONArray rows = request(config, null).getJSONArray(gemini || ollama ? "models" : "data");
        TreeSet<String> names = new TreeSet<>();
        for (int i = 0; i < rows.length(); i++) {
            JSONObject row = rows.getJSONObject(i);
            if (gemini && row.has("supportedGenerationMethods")
                    && !row.getJSONArray("supportedGenerationMethods").toString().contains("\"generateContent\"")) continue;
            String name = row.optString(gemini || ollama ? "name" : "id", "");
            if (gemini) name = name.replaceFirst("^models/", "");
            if (!name.trim().isEmpty() && name.length() <= 256) names.add(name);
        }
        return new ArrayList<>(names);
    }

    /** 采用各服务的非流式返回，校验完整答复后才交给分类预览。 */
    String chat(Config config, List<Message> messages) throws Exception {
        Provider provider = config.provider;
        JSONObject payload = new JSONObject();
        JSONArray rows = new JSONArray();
        for (Message turn : messages) {
            JSONObject row = new JSONObject().put("role", turn.user ? "user" :
                provider == Provider.GEMINI ? "model" : "assistant");
            if (provider == Provider.GEMINI) row.put("parts", new JSONArray().put(new JSONObject().put("text", turn.text)));
            else row.put("content", turn.text);
            rows.put(row);
        }
        if (provider == Provider.GEMINI) payload.put("contents", rows);
        else {
            payload.put("messages", rows).put("model", config.model);
            if (provider == Provider.CLAUDE) payload.put("max_tokens", 4096);
            if (provider == Provider.OLLAMA) payload.put("stream", false);
        }
        return answer(provider, request(config, payload));
    }

    /** 固定文案可直接展示，避免把模型返回的原文或密钥带入错误提示。 */
    static final class IncompleteReply extends IOException {
        IncompleteReply() { super("模型未完整回答，请缩小范围后重试。"); }
    }

    /** 只允许完整的非流式文本驱动分类。截断、拒答和工具调用即使附带可解析的 JSON 也作废。 */
    static String answer(Provider provider, JSONObject reply) throws Exception {
        String answer = switch (provider) {
            case OLLAMA -> {
                JSONObject message = reply.getJSONObject("message");
                if (!Boolean.TRUE.equals(reply.opt("done")) || !"assistant".equals(message.opt("role"))
                        || (reply.has("done_reason") && !"stop".equals(reply.opt("done_reason"))))
                    throw new IncompleteReply();
                yield messageText(message);
            }
            case GEMINI -> {
                JSONObject candidate = reply.getJSONArray("candidates").getJSONObject(0);
                if (!"STOP".equals(candidate.opt("finishReason"))) throw new IncompleteReply();
                yield parts(candidate.getJSONObject("content").getJSONArray("parts"), false);
            }
            case CLAUDE -> {
                if (!"end_turn".equals(reply.opt("stop_reason"))) throw new IncompleteReply();
                yield parts(reply.getJSONArray("content"), true);
            }
            default -> {
                JSONObject choice = reply.getJSONArray("choices").getJSONObject(0);
                // 兼容只返回 message 的旧网关。显式 null 表示尚未结束，不能视为缺省。
                if (choice.has("finish_reason") && !"stop".equals(choice.opt("finish_reason")))
                    throw new IncompleteReply();
                yield messageText(choice.getJSONObject("message"));
            }
        };
        if (answer.length() > 64000 || answer.trim().isEmpty()) throw new IncompleteReply();
        return answer.trim();
    }

    private static String messageText(JSONObject message) throws IncompleteReply {
        if ((!message.isNull("refusal") && !"".equals(message.opt("refusal")))
                || (!message.isNull("tool_calls") && (!(message.opt("tool_calls") instanceof JSONArray calls) || calls.length() > 0))
                || !message.isNull("function_call") || !(message.opt("content") instanceof String text))
            throw new IncompleteReply();
        return text;
    }

    // 思考片段不参与面向用户的答复，遇到非文本操作不能只拼接前面的文字。
    private static String parts(JSONArray parts, boolean claude) throws Exception {
        StringBuilder text = new StringBuilder();
        for (int i = 0; i < parts.length(); i++) {
            JSONObject part = parts.getJSONObject(i);
            if (claude) {
                Object type = part.opt("type");
                if ("thinking".equals(type) || "redacted_thinking".equals(type)) continue;
                if (!"text".equals(type)) throw new IncompleteReply();
            } else if (part.optBoolean("thought")) continue;
            if (!(part.opt("text") instanceof String value) || value.length() > 64000 - text.length())
                throw new IncompleteReply();
            text.append(value);
        }
        return text.toString();
    }
}
