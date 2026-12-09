package org.gcsa.pbsync.android;

import java.io.IOException;
import java.util.List;
import okhttp3.HttpUrl;
import okhttp3.MediaType;
import okhttp3.Request;
import okhttp3.RequestBody;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import org.json.JSONTokener;

enum AIProvider {
    CUSTOM("custom", "本机／自定义兼容接口", ""),
    OPENAI("openai", "OpenAI", "https://api.openai.com/v1/chat/completions"),
    CLAUDE("claude", "Claude", "https://api.anthropic.com/v1/messages"),
    GEMINI("gemini", "Gemini", "https://generativelanguage.googleapis.com/v1beta/models"),
    GROK("grok", "Grok", "https://api.x.ai/v1/chat/completions");

    static final AIProvider[] FORMATS = {OPENAI, CLAUDE, GEMINI, GROK};
    final String id, label, endpoint;

    boolean openAICompatible() { return this == OPENAI || this == CUSTOM; }

    AIProvider(String id, String label, String endpoint) {
        this.id = id;
        this.label = label;
        this.endpoint = endpoint;
    }

    @Override public String toString() { return label; }

    static AIProvider from(String id) throws IOException {
        for (AIProvider value : values()) if (value.id.equals(id)) return value;
        throw new IOException("不支持当前 AI 服务配置。");
    }

    private HttpUrl route(HttpUrl url, String model, boolean list) throws IOException {
        String path = url.encodedPath().replaceFirst("/+$", "");
        if (this == GEMINI) {
            int fixed = path.lastIndexOf("/models/");
            if (fixed >= 0 && path.endsWith(":generateContent")) path = path.substring(0, fixed + 7);
            if (!path.endsWith("/models")) path += path.isEmpty() ? "/v1beta/models" : "/models";
            HttpUrl.Builder base = url.newBuilder().encodedPath(path);
            if (list) return base.build();
            String name = model.startsWith("models/") ? model.substring(7) : model;
            if (!name.matches("[a-zA-Z0-9][a-zA-Z0-9._-]*"))
                throw new IOException("请输入 Gemini 模型 ID，例如从模型列表选择。");
            return base.addPathSegment(name + ":generateContent").build();
        }
        String operation = this == CLAUDE ? "/messages" : "/chat/completions";
        if (path.endsWith(operation)) {
            if (!list) return url;
            path = path.substring(0, path.length() - operation.length());
        } else if (path.isEmpty()) {
            path = "/v1";
        } else if (!path.endsWith("/v1") && openAICompatible()) {
            // 已有自定义完整地址优先原样使用；其余模型列表地址不能凭空推断。
            if (!list) return url;
            throw new IOException("此自定义端点未提供标准模型列表路径，请手动填写模型名称。");
        }
        return url.newBuilder().encodedPath(path + (list ? "/models" : operation)).build();
    }

    private Request.Builder authenticated(AISettings settings, HttpUrl url) {
        Request.Builder request = new Request.Builder().url(url).header("Accept", "application/json");
        String key = settings.token();
        if (this == CLAUDE) {
            request.header("anthropic-version", "2023-06-01");
            if (!key.isEmpty()) request.header("x-api-key", key);
        } else if (!key.isEmpty()) {
            if (this == GEMINI) request.header("x-goog-api-key", key);
            else request.header("Authorization", "Bearer " + key);
        }
        return request;
    }

    Request generate(AISettings settings, String instructions, JSONObject payload, JSONObject responseFormat) throws Exception {
        JSONObject data = new JSONObject();
        String input = payload.toString();
        if (this == GEMINI) {
            JSONObject system = new JSONObject().put("parts", new JSONArray().put(new JSONObject().put("text", instructions)));
            JSONObject user = new JSONObject().put("role", "user")
                .put("parts", new JSONArray().put(new JSONObject().put("text", input)));
            data.put("systemInstruction", system).put("contents", new JSONArray().put(user))
                .put("generationConfig", new JSONObject().put("responseMimeType", "application/json"));
        } else {
            JSONArray messages = new JSONArray();
            data.put("model", settings.model()).put("messages", messages).put("stream", false);
            if (this == CLAUDE) data.put("system", instructions).put("max_tokens", 4096);
            else messages.put(new JSONObject().put("role", "system").put("content", instructions));
            messages.put(new JSONObject().put("role", "user").put("content", input));
        }
        if (responseFormat != null) data.put("response_format", responseFormat);
        return authenticated(settings, route(settings.checkedURL(true), settings.model(), false))
            .post(RequestBody.create(data.toString(), MediaType.get("application/json; charset=utf-8"))).build();
    }

    JSONObject result(JSONObject envelope) throws Exception {
        StringBuilder text = new StringBuilder();
        if (this == CLAUDE) {
            complete("end_turn", envelope.optString("stop_reason"));
            JSONArray content = envelope.getJSONArray("content");
            for (int i = 0; i < content.length(); i++) {
                JSONObject block = content.getJSONObject(i);
                String type = block.getString("type");
                if (type.equals("text")) text.append(block.getString("text"));
                else if (!type.equals("thinking") && !type.equals("redacted_thinking")) throw unfinished();
            }
        } else if (this == GEMINI) {
            JSONObject candidate = envelope.getJSONArray("candidates").getJSONObject(0);
            complete("STOP", candidate.optString("finishReason"));
            JSONArray parts = candidate.getJSONObject("content").getJSONArray("parts");
            for (int i = 0; i < parts.length(); i++) {
                JSONObject part = parts.getJSONObject(i);
                if (!part.optBoolean("thought")) text.append(part.getString("text"));
            }
        } else {
            JSONObject choice = envelope.getJSONArray("choices").getJSONObject(0);
            complete("stop", choice.optString("finish_reason"));
            JSONObject message = choice.getJSONObject("message");
            JSONArray calls = message.optJSONArray("tool_calls");
            if ((!message.isNull("refusal") && !message.optString("refusal").trim().isEmpty())
                || (!message.isNull("tool_calls") && (calls == null || calls.length() != 0))
                || !message.isNull("function_call") || !(message.opt("content") instanceof String content))
                throw unfinished();
            text.append(content);
        }
        JSONTokener parsed = new JSONTokener(text.toString());
        Object result = parsed.nextValue();
        if (!(result instanceof JSONObject json) || parsed.nextClean() != 0) throw unfinished();
        return json;
    }

    private static IOException unfinished() { return new IOException("模型未完成本次读取。"); }
    private static void complete(String expected, String status) throws IOException {
        if (!expected.equals(status)) throw unfinished();
    }

    Request models(AISettings settings, String cursor) throws Exception {
        HttpUrl.Builder url = route(settings.checkedURL(false), "", true).newBuilder();
        if (this == CLAUDE) {
            url.setQueryParameter("limit", "100");
            if (!cursor.isEmpty()) url.setQueryParameter("after_id", cursor);
        } else if (this == GEMINI) {
            url.setQueryParameter("pageSize", "100");
            if (!cursor.isEmpty()) url.setQueryParameter("pageToken", cursor);
        }
        return authenticated(settings, url.build()).get().build();
    }

    String modelPage(JSONObject envelope, List<String> result) throws JSONException, IOException {
        if (this == GEMINI) {
            JSONArray models = envelope.getJSONArray("models");
            for (int i = 0; i < models.length(); i++) {
                JSONObject model = models.getJSONObject(i);
                JSONArray methods = model.optJSONArray("supportedGenerationMethods");
                if (methods == null) continue;
                for (int j = 0; j < methods.length(); j++) {
                    if (!"generateContent".equals(methods.getString(j))) continue;
                    String name = model.getString("name");
                    if (name.startsWith("models/") && name.length() > 7) result.add(name.substring(7));
                    break;
                }
            }
            return envelope.isNull("nextPageToken") ? "" : envelope.getString("nextPageToken");
        }
        JSONArray models = envelope.getJSONArray("data");
        for (int i = 0; i < models.length(); i++) {
            String name = models.getJSONObject(i).getString("id").trim();
            if (!name.isEmpty()) result.add(name);
        }
        if (this == CLAUDE && envelope.optBoolean("has_more")) {
            if (envelope.isNull("last_id") || envelope.getString("last_id").isEmpty())
                throw new IOException("模型列表的分页信息不完整。");
            return envelope.getString("last_id");
        }
        return "";
    }
}
