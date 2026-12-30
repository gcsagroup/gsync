package org.gcsa.pbsync.android;

import java.io.IOException;
import java.lang.reflect.Proxy;
import java.util.ArrayList;
import java.util.List;
import org.gcsa.pbsync.RevisionBackend;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.SpaceSession.Entry;
import org.junit.Test;
import static org.junit.Assert.*;

/** 只提供合成目录快照，筛选与建议都不能触发写入、网络或读取账号正文。 */
public class AssistantBooksTest {
    private static AssistantBooks snapshot(List<Entry> rows) throws Exception {
        RevisionBackend backend = (RevisionBackend) Proxy.newProxyInstance(
            RevisionBackend.class.getClassLoader(), new Class<?>[]{RevisionBackend.class},
            (proxy, method, args) -> switch (method.getName()) {
                case "generation" -> 7L;
                case "entries" -> rows;
                default -> throw new AssertionError(method.getName());
            });
        return new AssistantBooks(backend);
    }

    private static Entry folder(String id, String title, String parent) {
        return new Entry(id, title, "folder", parent, 0, "", "", "", "", false);
    }

    private static Entry bookmark(String id, String parent) {
        return new Entry(id, "示例文章", "bookmark", parent, 0, "https://example.org/", "", "", "", false);
    }

    /** 本地搜索不受模型的 32 项目录上限影响。环形父链有界，斜杠不是层级分隔符。 */
    @Test public void matchesDescendantsByIdentity() throws Exception {
        List<Entry> rows = new ArrayList<>();
        for (int i = 0; i < 35; i++) rows.add(folder("f" + i, "目录" + i, ""));
        rows.addAll(List.of(folder("a", "设计/产品", "b"), folder("b", "下级", "a"),
            bookmark("first", "b"), bookmark("outside", "f0"), bookmark("last", "a")));
        AssistantBooks books = snapshot(rows);
        assertEquals(List.of(books.items.get(0), books.items.get(2)), books.matches("阅读设计/产品"));
        assertTrue(books.matches("产品").isEmpty());
        assertEquals(32, books.folders.size());
    }

    /** 同名顶层目录不得按首个结果猜测，明确的目录编号仍能唯一选择。 */
    @Test public void refusesAmbiguousNewFolder() throws Exception {
        AssistantBooks books = snapshot(List.of(folder("a", "参考", SpaceSession.TOOLBAR),
            folder("b", "参考", SpaceSession.TOOLBAR), bookmark("article", "")));
        var pages = List.of(new AssistantReader.Page("内容", ""));
        for (String name : List.of("参考", "新\\n目录")) {
            String reply = "{\"moves\":[{\"id\":1,\"folder\":0,\"newFolder\":\"" + name + "\"}]}";
            assertThrows(IOException.class, () -> books.answer("整理收藏", books.items, pages, reply));
        }
        var result = books.answer("整理收藏", books.items, pages, "{\"moves\":[{\"id\":1,\"folder\":2}]}");
        assertEquals("b", result.moves().get(0).target().id());
    }
}
