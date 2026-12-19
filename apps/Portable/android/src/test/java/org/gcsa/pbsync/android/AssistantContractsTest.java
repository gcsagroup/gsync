package org.gcsa.pbsync.android;

import org.junit.Test;
import java.io.IOException;
import java.net.InetAddress;
import static org.junit.Assert.*;
import static org.gcsa.pbsync.android.AssistantApi.*;

/** 不访问网络，覆盖地址推导、模型展示、密码生成及不应读取的站点。 */
public class AssistantContractsTest {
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

    @Test public void generatedPasswordContainsAllSelectedTypes() {
        for (int length : new int[]{12, 20, 64}) {
            for (boolean symbols : new boolean[]{false, true}) {
                String value = PasswordGenerator.generate(length, symbols);
                assertEquals(length, value.length());
                assertTrue(value.matches(".*[A-Z].*") && value.matches(".*[a-z].*") && value.matches(".*[0-9].*"));
                assertEquals(symbols, value.matches(".*[^A-Za-z0-9].*"));
            }
        }
        assertThrows(IllegalArgumentException.class, () -> PasswordGenerator.generate(11, false));
    }
}
