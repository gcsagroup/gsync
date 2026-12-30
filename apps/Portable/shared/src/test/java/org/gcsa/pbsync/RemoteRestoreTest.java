package org.gcsa.pbsync;

import java.util.*;
import org.json.JSONArray;
import org.json.JSONObject;
import org.junit.Test;
import static org.junit.Assert.*;

/** 以本地历史模拟首次同步，校验失败不能触发当前条目的附件读取或网络写入。 */
public class RemoteRestoreTest {
    private static final String ITEM = UUID.randomUUID().toString();
    private static final String OLD = UUID.randomUUID().toString();
    private static final String HEAD = UUID.randomUUID().toString();
    private static final VaultExchange.Head CURRENT = new VaultExchange.Head(false, HEAD);

    private static JSONObject row(String id, long time, String... parents) throws Exception {
        JSONObject item = new JSONObject().put("id", ITEM).put("kind", "login").put("order", 0)
            .put("title", "示例").put("notes", "").put("fields", new JSONObject())
            .put("urls", new JSONArray()).put("tags", new JSONArray()).put("sourceData", new JSONObject())
            .put("attachments", new JSONArray());
        return new JSONObject().put("id", id).put("deviceID", ITEM).put("item", item).put("deleted", false)
            .put("time", new JSONObject().put("milliseconds", time).put("counter", 0))
            .put("parents", new JSONArray(parents));
    }

    @Test public void publishesCurrentLastRegardlessOfInputOrder() throws Exception {
        List<String> visited = new ArrayList<>();
        RemoteRestore.visitLocalItem(ITEM, CURRENT, List.of(row(HEAD, 2, OLD), row(OLD, 1)),
            (books, current, revision) -> {
                assertFalse(books);
                assertEquals(current, revision.getString("id").equals(HEAD));
                visited.add(revision.getString("id"));
            });
        assertEquals(List.of(OLD, HEAD), visited);
    }

    @Test public void rejectsBrokenHistoryBeforeFirstCallback() throws Exception {
        JSONObject old = row(OLD, 1), head = row(HEAD, 2, OLD);
        for (var invalid : List.of(List.of(head), List.of(old), List.of(old, head, head),
                List.of(old, row(HEAD, 2, OLD, OLD)), List.of(row(OLD, 1, HEAD), head),
                List.of(row(OLD, 3), head), List.of(row(HEAD, 2, HEAD)))) {
            assertThrows(VaultException.class, () -> RemoteRestore.visitLocalItem(ITEM, CURRENT, invalid,
                (books, current, revision) -> fail("未校验完整历史就开始上传")));
        }
    }
}
