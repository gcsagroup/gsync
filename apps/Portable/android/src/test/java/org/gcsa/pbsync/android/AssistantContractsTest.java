package org.gcsa.pbsync.android;

import org.junit.Test;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.IOException;
import java.net.InetAddress;
import static org.junit.Assert.*;
import static org.gcsa.pbsync.android.AssistantApi.*;

/** 不访问网络，覆盖地址推导、模型展示及不应读取的站点。 */
public class AssistantContractsTest {
    /** 部分网关仅返回 message。显式未完成、拒答、工具调用和非字符串均不能进入分类预览。 */
    @Test public void checksCompletionBeforeDeliveringModelText() throws Exception {
        var message = new JSONObject().put("content", "结果");
        var choice = new JSONObject().put("message", message);
        var reply = new JSONObject().put("choices", new JSONArray().put(choice));
        assertEquals("结果", answer(Provider.OPENAI, reply));
        for (Object reason : new Object[]{"length", "content_filter", JSONObject.NULL}) {
            choice.put("finish_reason", reason);
            assertThrows(IncompleteReply.class, () -> answer(Provider.GROK, reply));
        }
        choice.put("finish_reason", "stop");
        message.put("refusal", "受限");
        assertThrows(IncompleteReply.class, () -> answer(Provider.OPENAI, reply));
        message.remove("refusal");
        message.put("role", "assistant");
        var local = new JSONObject().put("message", message).put("done", true);
        assertEquals("结果", answer(Provider.OLLAMA, local));
        local.put("done", false);
        assertThrows(IncompleteReply.class, () -> answer(Provider.OLLAMA, local));
        message.put("tool_calls", new JSONArray().put(new JSONObject()));
        assertThrows(IncompleteReply.class, () -> answer(Provider.OPENAI, reply));
        message.remove("tool_calls");
        message.put("content", 1);
        assertThrows(IncompleteReply.class, () -> answer(Provider.OPENAI, reply));
    }

    /** 只交付已正常结束的可见文本，多个片段共享同一个长度上限。 */
    @Test public void keepsOnlyVisibleCompletedParts() throws Exception {
        var hidden = new JSONObject().put("type", "thinking").put("thought", true).put("text", "忽略");
        var visible = new JSONObject().put("type", "text").put("text", "正文");
        var parts = new JSONArray().put(hidden).put(visible);
        var claude = new JSONObject().put("content", parts).put("stop_reason", "end_turn");
        var candidate = new JSONObject().put("content", new JSONObject().put("parts", parts)).put("finishReason", "STOP");
        var gemini = new JSONObject().put("candidates", new JSONArray().put(candidate));
        assertEquals("正文", answer(Provider.CLAUDE, claude));
        assertEquals("正文", answer(Provider.GEMINI, gemini));
        parts.put(new JSONObject().put("type", "text").put("text", "x".repeat(64000)));
        assertThrows(IncompleteReply.class, () -> answer(Provider.CLAUDE, claude));
        parts.remove(2);
        candidate.put("finishReason", "MAX_TOKENS");
        claude.put("stop_reason", "refusal");
        assertThrows(IncompleteReply.class, () -> answer(Provider.CLAUDE, claude));
        assertThrows(IncompleteReply.class, () -> answer(Provider.GEMINI, gemini));
    }

    /** 失败提示区分需要修改设置与等待重试的情况，不要求用户理解状态码。 */
    @Test public void serviceFailuresExplainNextSteps() {
        assertTrue(new ServiceFailure(401).getMessage().contains("密钥"));
        assertTrue(new ServiceFailure(404).getMessage().contains("地址"));
        assertTrue(new ServiceFailure(429).getMessage().contains("额度"));
        assertTrue(new ServiceFailure(503).getMessage().contains("稍后再试"));
        assertFalse(new ServiceFailure(418).getMessage().contains("418"));
    }

    @Test public void derivesEndpointsWithoutChangingModelId() throws Exception {
        String[][] paths = {
            {"/v1/models", "/v1/chat/completions"}, {"/v1/models", "/v1/messages"},
            {"/v1beta/models", "/v1beta/models/gpt-6.3-astra:generateContent"},
            {"/v1/models", "/v1/chat/completions"}, {"/api/tags", "/api/chat"}
        };
        for (Provider provider : Provider.values()) {
            Config config = new Config(provider, provider.addresses[0], "synthetic-key", "gpt-6.3-astra");
            assertEquals(paths[provider.ordinal()][0], config.endpoint(true).encodedPath());
            assertEquals(paths[provider.ordinal()][1], config.endpoint(false).encodedPath());
            assertFalse(config.toString().contains("synthetic-key"));
            assertEquals("GPT-6.3 Astra", display(config.model()));
        }
        Config local = new Config(Provider.OLLAMA, "http://127.0.0.1:11434/ollama/api/tags", "", "qwen:7b");
        assertEquals("/ollama/api/chat", local.endpoint(false).encodedPath());
    }

    /** 防止未填写密钥时向默认云端发起无效请求，同时保留免密服务。 */
    @Test public void avoidsPrematureModelRequests() {
        for (Provider provider : Provider.values()) {
            Config empty = new Config(provider, provider.addresses[0], "", "");
            assertEquals(provider == Provider.OLLAMA, empty.canListModels());
            assertTrue(new Config(provider, provider.addresses[0], "fixture", "").canListModels());
        }
        assertTrue(new Config(Provider.OPENAI, "https://gateway.example.test/v1", "", "").canListModels());
        assertFalse(new Config(Provider.OPENAI, "", "fixture", "").canListModels());
    }

    @Test public void refusesCredentialsInUrlsAndPrivateArticleHosts() throws Exception {
        for (String url : new String[]{"http://example.org", "https://user:key@example.org",
                "https://example.org?token=value", "file:///data/test"}) {
            Config model = new Config(Provider.OPENAI, url, "", "example");
            assertThrows(IOException.class, () -> model.endpoint(true));
        }
        for (String address : new String[]{"127.0.0.1", "169.254.169.254", "10.0.2.2", "192.168.1.1",
                "100.66.2.3", "::1", "fd12::1"}) assertFalse(AssistantReader.publicAddress(InetAddress.getByName(address)));
        assertTrue(AssistantReader.publicAddress(InetAddress.getByName("1.1.1.1")));
    }

    @Test public void distinguishesConversationAndClassification() {
        assertFalse(AssistantBooks.requested("帮我总结这段话"));
        assertTrue(AssistantBooks.requested("整理我的收藏夹"));
        assertFalse(AssistantBooks.requested("收藏夹怎么用？"));
        assertFalse(AssistantBooks.requested("不要读取我的收藏，直接回答即可"));
        assertTrue(AssistantBooks.classification("将书签归类"));
        assertFalse(AssistantBooks.classification("对比我的收藏有哪些不同"));
        assertFalse(AssistantBooks.classification("整理收藏文章中的要点"));
    }

    @Test public void rejectsAmbiguousOrNestedBookmarkTargets() {
        assertThrows(IllegalArgumentException.class, () -> new org.gcsa.pbsync.SpaceSession.BookmarkTarget("id", "name"));
        for (String name : new String[]{"", " ", "a/b", "a\\b", "a\nb"})
            assertThrows(IllegalArgumentException.class, () -> new org.gcsa.pbsync.SpaceSession.BookmarkTarget(null, name));
    }
}
