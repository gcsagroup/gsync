package org.gcsa.pbsync;

import java.util.HashMap;
import java.util.Map;
import org.json.JSONObject;
import org.junit.Test;
import static org.junit.Assert.*;

/** 合成对象库按值保存快照，未发布的引用不能从后端读取。 */
public class RemoteLookupTest {
    private final JSONObject roots = new JSONObject();
    private final Map<String, String> blocks = new HashMap<>();
    private int reads;

    private RemoteLookup index() {
        return new RemoteLookup(roots, (ref, kind) -> {
            reads++;
            return new JSONObject(blocks.get(kind + ref));
        }, (value, kind) -> {
            String ref = "block" + blocks.size();
            blocks.put(kind + ref, value.toString());
            return ref;
        });
    }

    private JSONObject row(int order) throws Exception {
        return new JSONObject().put("id", "row" + order).put("kind", "bookmark").put("parent", "root")
            .put("title", "书签").put("url", "https://example.org").put("username", "")
            .put("order", order).put("deleted", false);
    }

    /** 两端共享的游标在负数、零和极值处保持固定宽度。 */
    @Test public void preservesSignedOrder() {
        assertEquals("0000000000000000x", RemoteLookup.key(Long.MIN_VALUE, "x"));
        assertEquals("7fffffffffffffffx", RemoteLookup.key(-1, "x"));
        assertEquals("8000000000000000x", RemoteLookup.key(0, "x"));
        assertEquals("ffffffffffffffffx", RemoteLookup.key(Long.MAX_VALUE, "x"));
    }

    /** 跨分裂页读到本事务的修改，重开索引后同一游标只读目标页，重复提交与只读查询不写块。 */
    @Test public void splitsAndCleansWithoutRewritingUnchangedPages() throws Exception {
        RemoteLookup lookup = index();
        for (int i = -25; i <= 25; i++) lookup.replace(true, null, row(i));
        assertEquals(51, lookup.query("d/root", Long.MIN_VALUE, "", 60).size());
        assertEquals(0, reads);
        lookup.flush();
        int written = blocks.size();
        lookup.flush();
        lookup = index();
        assertTrue(lookup.query("d/root", 0, "", 0).isEmpty());
        assertEquals(0, reads);
        assertEquals("row25", lookup.query("d/root", 24, "row24", 1).get(0).getString("id"));
        assertEquals(3, reads);
        lookup.replace(true, row(0), row(0).put("order", 0L).put("revision", "updated"));
        lookup.flush();
        assertEquals(written, blocks.size());
        for (int i = -25; i <= 25; i++) lookup.replace(true, row(i), row(i).put("deleted", true));
        lookup.flush();
        assertEquals(0, roots.length());
        assertTrue(index().query("d/root", Long.MIN_VALUE, "", 1).isEmpty());
    }
}
