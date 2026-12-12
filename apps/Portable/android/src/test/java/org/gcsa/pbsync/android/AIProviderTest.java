package org.gcsa.pbsync.android;

import java.util.ArrayList;
import java.util.List;
import okhttp3.Request;
import okio.Buffer;
import org.json.JSONArray;
import org.json.JSONObject;
import org.junit.Test;
import static org.junit.Assert.*;

public class AIProviderTest {
    private static JSONObject payload(Request request) throws Exception {
        Buffer sink = new Buffer();
        request.body().writeTo(sink);
        return new JSONObject(sink.readUtf8());
    }

    @Test public void openAICompatibleAndLocalPreserveEndpointAndAuthentication() throws Exception {
        for (AIProvider provider : List.of(AIProvider.CUSTOM, AIProvider.OPENAI, AIProvider.GROK)) {
            for (String endpoint : List.of("https://service.test", "https://service.test/v1", "https://service.test/v1/chat/completions")) {
                AISettings s = new AISettings(provider, endpoint, "alias/alpha", "qa-key");
                Request call = provider.generate(s, "系统", new JSONObject().put("text","末段结论"), null);
                assertEquals("/v1/chat/completions", call.url().encodedPath());
                assertEquals("Bearer qa-key", call.header("Authorization"));
                assertEquals("alias/alpha", payload(call).getString("model"));
                assertEquals("系统", payload(call).getJSONArray("messages").getJSONObject(0).getString("content"));
                assertEquals("/v1/models", provider.models(s,"").url().encodedPath());
            }
            JSONObject reply = new JSONObject("{\"choices\":[{\"finish_reason\":\"stop\",\"message\":{\"content\":\"{\\\"evidence\\\":\\\"完整\\\"}\"}}]}");
            reply.getJSONArray("choices").getJSONObject(0).getJSONObject("message")
                .put("tool_calls", new JSONArray()).put("refusal", "");
            assertEquals("完整",provider.result(reply).getString("evidence"));
            reply.getJSONArray("choices").getJSONObject(0).put("finish_reason", "length");
            assertThrows(Exception.class, () -> provider.result(reply));
        }
        AISettings legacy = new AISettings(AIProvider.CUSTOM,"https://gateway.test/custom-route?api-version=1","qa","");
        assertEquals(legacy.endpoint(),legacy.provider().generate(legacy,"S",new JSONObject(), null).url().toString());
        assertThrows(Exception.class, () -> legacy.provider().models(legacy,""));
    }

    @Test public void claudeUsesMessagesHeadersAndLastIDPagination() throws Exception {
        AISettings s = new AISettings(AIProvider.CLAUDE,"https://proxy.test/gateway/v1/messages","qa","claude-key");
        Request r = s.provider().generate(s,"系统",new JSONObject().put("text","正文"), null);
        assertEquals("/gateway/v1/messages",r.url().encodedPath());
        assertEquals("claude-key",r.header("x-api-key")); assertNull(r.header("Authorization"));
        assertEquals("2023-06-01",r.header("anthropic-version"));
        assertEquals("系统",payload(r).getString("system"));
        assertEquals(1,payload(r).getJSONArray("messages").length());
        assertTrue(payload(r).getInt("max_tokens") > 0);
        JSONObject response = new JSONObject("{\"stop_reason\":\"end_turn\",\"content\":[{\"type\":\"thinking\",\"thinking\":\"internal\"},{\"type\":\"text\",\"text\":\"{\\\"n\\\":1}\"}]}");
        assertEquals(1,s.provider().result(response).getInt("n"));
        response.put("stop_reason", "max_tokens"); assertThrows(Exception.class, () -> s.provider().result(response));
        List<String> names = new ArrayList<>();
        String next=s.provider().modelPage(new JSONObject("{\"data\":[{\"id\":\"abc\"}],\"has_more\":true,\"last_id\":\"abc\"}"),names);
        assertEquals("abc",s.provider().models(s,next).url().queryParameter("after_id"));
        assertEquals("/gateway/v1/models",s.provider().models(s,next).url().encodedPath());
        assertEquals(List.of("abc"),names);
    }

    @Test public void geminiUsesGoogleHeaderModelRouteAndOnlyVisibleText() throws Exception {
        for (String base : List.of("https://google.test", "https://google.test/v1beta", "https://google.test/v1beta/models",
                                  "https://google.test/v1beta/models/former:generateContent")) {
            AISettings s = new AISettings(AIProvider.GEMINI,base,"models/gemini-qa","gemini-key");
            Request r=s.provider().generate(s,"系统",new JSONObject().put("text","正文"), null);
            assertEquals("/v1beta/models/gemini-qa:generateContent",r.url().encodedPath());
            assertEquals("gemini-key",r.header("x-goog-api-key")); assertNull(r.header("Authorization"));
            assertEquals("系统",payload(r).getJSONObject("systemInstruction").getJSONArray("parts").getJSONObject(0).getString("text"));
            List<String> names=new ArrayList<>();
            String cursor=s.provider().modelPage(new JSONObject("{\"models\":[{\"name\":\"models/embedding\",\"supportedGenerationMethods\":[\"embedContent\"]},{\"name\":\"models/chat\",\"supportedGenerationMethods\":[\"generateContent\"]}],\"nextPageToken\":\"token\"}"),names);
            assertEquals(List.of("chat"),names); assertEquals("token",s.provider().models(s,cursor).url().queryParameter("pageToken"));
            assertEquals("/v1beta/models",s.provider().models(s,cursor).url().encodedPath());
        }
        JSONObject response = new JSONObject("{\"candidates\":[{\"finishReason\":\"STOP\",\"content\":{\"parts\":[{\"thought\":true,\"text\":\"考虑\"},{\"text\":\"{\\\"n\\\":1}\"}]}}]}");
        assertEquals(1,AIProvider.GEMINI.result(response).getInt("n"));
        response.getJSONArray("candidates").getJSONObject(0).put("finishReason","SAFETY");
        assertThrows(Exception.class, () -> AIProvider.GEMINI.result(response));
    }

    @Test public void oldCredentialsRemainAssignedOnlyToTheirOriginalEndpoint() throws Exception {
        JSONObject original=new JSONObject().put("endpoint","https://legacy.test/v1/chat/completions").put("model","old-id").put("token","old-key");
        JSONObject upgraded=AISettings.migrate(original);
        assertEquals(AISettings.profile(upgraded,AIProvider.OPENAI).token(),"old-key");
        assertEquals("openai",upgraded.getString("active"));
        for (AIProvider other : List.of(AIProvider.CLAUDE,AIProvider.GEMINI,AIProvider.GROK)) {
            assertEquals("",AISettings.profile(upgraded,other).token());
            assertEquals(other.endpoint,AISettings.profile(upgraded,other).endpoint());
        }
        assertEquals(upgraded.toString(),AISettings.migrate(upgraded).toString());
    }
}
