package org.gcsa.pbsync;

import org.gcsa.pbsync.SpaceSession.*;
import org.json.JSONArray;
import org.json.JSONObject;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

import java.io.InputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Set;

import static org.junit.Assert.*;

public class BookmarkAIStoreTest {
    @Rule public TemporaryFolder files = new TemporaryFolder();
    private LegacySpaceSession open() throws Exception {
        Path archive = files.getRoot().toPath().resolve("sample.pbsync");
        try (InputStream seed = getClass().getResourceAsStream("/ai-bookmarks.pbsync")) { Files.copy(seed, archive); }
        return LegacySpaceSession.openLocal(archive, "AndroidAIExample-42".toCharArray(), false);
    }
    private String record(AIItem item, boolean complete) throws Exception {
        JSONObject info = new JSONObject().put("status", complete ? "complete" : "pending").put("urls", new JSONArray(item.urls()));
        if (complete) info.put("evidenceVersion", 2).put("summary", "末段结论").put("points", new JSONArray().put("要点"))
            .put("summaryQuotes",new JSONArray().put("末段原文")).put("pointQuotes",new JSONArray().put(new JSONArray().put("原文")));
        else info.put("reason", "后续分页缺失");
        return info.toString();
    }
    @Test public void oldOrNonIntegerEvidenceVersionIsPendingAndCannotMove() throws Exception {
        try (LegacySpaceSession store = open()) {
            AIItem item = store.aiInput(null, null).items().get(0);
            byte[] before = Files.readAllBytes(files.getRoot().toPath().resolve("sample.pbsync"));
            for (Object version : new Object[]{null, "2", false, 0, 1, 3, 2.5}) {
                JSONObject old = new JSONObject(record(item, true)).put("evidenceVersion", version);
                JSONObject visible = new JSONObject(SpaceSession.visibleBookmarkAI(old.toString(), new JSONArray(item.urls())));
                assertEquals("pending", visible.getString("status"));
                assertFalse(visible.has("summary"));
                assertThrows(IOException.class, () -> store.applyAI(List.of(new AIChange(item, old.toString(), null, "伪造目录")), () -> false));
            }
            assertArrayEquals(before, Files.readAllBytes(files.getRoot().toPath().resolve("sample.pbsync")));
            assertFalse(SpaceSession.verifiedBookmarkAI(new JSONObject(record(item, true).replace("\"evidenceVersion\":2","\"evidenceVersion\":2.0"))));
        }
    }
    @Test public void pendingNeverMovesAndStaleBatchCreatesNoFolder() throws Exception {
        try (LegacySpaceSession store = open()) {
            AIInput input = store.aiInput(null, null);
            AIItem one = input.items().get(0), two = input.items().get(1);
            assertEquals(3, store.aiInput(null, input.folders().get(0).id()).items().size());
            assertThrows(IOException.class, () -> store.applyAI(List.of(new AIChange(one, record(one,false), new AIFolder("", "根目录"), "")), () -> false));
            assertEquals("", store.bookmarkAI(one.id()));
            store.save(two.id(), "bookmark", "手动编辑", two.urls().get(0), "", "", "我的备注", two.parent());
            assertThrows(IOException.class, () -> store.applyAI(List.of(new AIChange(one, record(one,true), null, "测试目录"),
                new AIChange(two, record(two,true), null, "测试目录")), () -> false));
            assertEquals(1, store.aiInput(null, null).folders().size());
            assertEquals("", store.bookmarkAI(one.id()));
            assertEquals("我的备注", store.detail(two.id()).notes());
        }
    }
    @Test public void cancellationBeforeFileReplacementKeepsArchiveUntouched() throws Exception {
        try (LegacySpaceSession store = open()) {
            AIItem item = store.aiInput(null, null).items().get(0);
            byte[] before = Files.readAllBytes(files.getRoot().toPath().resolve("sample.pbsync"));
            java.util.concurrent.atomic.AtomicInteger checks = new java.util.concurrent.atomic.AtomicInteger();
            assertThrows(java.io.InterruptedIOException.class, () -> store.applyAI(
                List.of(new AIChange(item, record(item, true), null, "测试目录")), () -> checks.incrementAndGet() > 1));
            assertArrayEquals(before, Files.readAllBytes(files.getRoot().toPath().resolve("sample.pbsync")));
            assertEquals("", store.bookmarkAI(item.id()));
        }
    }
    @Test public void confirmedBatchCreatesOneFolderAndKeepsNotesAndSources() throws Exception {
        try (LegacySpaceSession store = open()) {
            List<AIItem> items = store.aiInput(null, null).items();
            AIItem one = items.get(0), two = items.get(1), pending = items.get(2);
            store.save(one.id(), "bookmark", one.title(), one.urls().get(0), "", "", "手写备注", one.parent());
            one = store.aiInput(Set.of(one.id()), null).items().get(0);
            store.applyAI(List.of(new AIChange(one, record(one,true), null, "测试目录"),
                new AIChange(two, record(two,true), null, "测试目录"), new AIChange(pending, record(pending,false), null, "")), () -> false);
            assertEquals(2, store.aiInput(null, null).folders().size());
            assertEquals(store.detail(one.id()).parent(), store.detail(two.id()).parent());
            assertEquals(pending.parent(), store.detail(pending.id()).parent());
            assertEquals("手写备注", store.detail(one.id()).notes());
            assertEquals("complete", new JSONObject(store.bookmarkAI(one.id())).getString("status"));
            assertEquals("pending", new JSONObject(store.bookmarkAI(pending.id())).getString("status"));
            store.save(one.id(), "bookmark", one.title(), "https://example.com/changed", "", "", "手写备注", one.parent());
            assertEquals("", store.bookmarkAI(one.id()));
        }
    }
}
