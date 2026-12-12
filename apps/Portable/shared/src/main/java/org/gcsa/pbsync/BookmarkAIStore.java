package org.gcsa.pbsync;

import java.io.IOException;
import java.util.*;
import java.util.function.BooleanSupplier;
import org.json.*;
import static org.gcsa.pbsync.SpaceSession.*;

/** 两种存储格式共享的全文证据校验、预览和批量写入规则。 */
public abstract class BookmarkAIStore {
    public abstract boolean bookmarks() throws Exception;
    abstract JSONObject readAIState() throws Exception;
    abstract JSONObject editAIState() throws Exception;
    abstract String aiRoot();
    String storedID(String id) { return id; }
    abstract JSONObject append(JSONObject next, Map<String, JSONObject> history, JSONObject parent,
                               JSONObject item, boolean deleted) throws Exception;
    abstract void persistAI(JSONObject next, BooleanSupplier cancelled) throws Exception;

    public synchronized AIInput aiInput(Set<String> selected, String folder) throws Exception {
        if (!bookmarks()) throw changed();
        Map<String, JSONObject> latest = latest(revisions(readAIState()));
        List<AIItem> items = new ArrayList<>();
        List<AIFolder> folders = new ArrayList<>();
        for (JSONObject revision : latest.values()) {
            if (revision.getBoolean("deleted")) continue;
            JSONObject item = revision.getJSONObject("item");
            String uid = id(item.getString("id")), name = item.getString("title");
            String parent = effectiveParent(item, latest);
            List<String> ancestors = new ArrayList<>();
            List<String> path = new ArrayList<>();
            for (String at = parent; at != null; ) {
                ancestors.add(at);
                JSONObject dir = latest.get(at).getJSONObject("item");
                path.add(0, dir.getString("title")); at = parentID(dir);
            }
            if (item.getString("kind").equals("folder")) {
                path.add(name);
                folders.add(new AIFolder(uid, String.join(" / ", path)));
            } else if ((selected == null || selected.contains(uid)) && (folder == null || ancestors.contains(folder))) {
                JSONArray values = item.getJSONArray("urls");
                List<String> urls = new ArrayList<>();
                for (int i = 0; i < values.length(); i++) urls.add(values.getString(i));
                items.add(new AIItem(uid, id(revision.getString("id")), name, parent, urls));
            }
        }
        folders.sort(Comparator.comparing(AIFolder::name).thenComparing(AIFolder::id));
        items.sort(Comparator.comparing(AIItem::title).thenComparing(AIItem::id));
        return new AIInput(items, folders);
    }

    public synchronized String bookmarkAI(String uid) throws Exception {
        if (!bookmarks()) throw changed();
        JSONObject rev = latest(revisions(readAIState())).get(requireID(uid));
        if (rev == null || rev.getBoolean("deleted")) throw changed();
        JSONObject item = rev.getJSONObject("item");
        return visibleBookmarkAI(item.getJSONObject("fields").optString("bookmarkAI"), item.getJSONArray("urls"));
    }

    static String visibleBookmarkAI(String raw, JSONArray urls) throws Exception {
        if (raw.isEmpty()) return "";
        try {
            JSONObject record = new JSONObject(raw);
            if (!equivalent(record.getJSONArray("urls"), urls)) return "";
            if ("pending".equals(record.optString("status"))) return record.optString("reason").trim().isEmpty() ? "" : raw;
            if (!"complete".equals(record.opt("status"))) return "";
            if (!verifiedBookmarkAI(record)) return new JSONObject().put("status", "pending")
                .put("urls", urls).put("reason", record.optInt("evidenceVersion") == 1 ? "旧记录仅保存原文摘录，请重新归纳。" : "旧摘要未核对原文，请重新阅读全文。").toString();
            return raw;
        } catch (org.json.JSONException ignored) { }
        return "";
    }

    public static boolean verifiedBookmarkAI(JSONObject info) {
        Object version = info.opt("evidenceVersion");
        if (!"complete".equals(info.opt("status")) || !(version instanceof Integer || version instanceof Long)
            || ((Number)version).longValue() != 2 || !(info.opt("summary") instanceof String text) || text.trim().isEmpty()) return false;
        JSONArray points = info.optJSONArray("points"), quotes = info.optJSONArray("pointQuotes");
        if (points == null || (points.length() > 0 && !validTexts(points)) || !validTexts(info.optJSONArray("summaryQuotes"))
            || quotes == null || quotes.length() != points.length()) return false;
        for (int i = 0; i < quotes.length(); i++) if (!validTexts(quotes.optJSONArray(i))) return false;
        return true;
    }

    private static boolean validTexts(JSONArray values) {
        if (values == null || values.length() == 0) return false;
        for (int i = 0; i < values.length(); i++)
            if (!(values.opt(i) instanceof String value) || value.trim().isEmpty()) return false;
        return true;
    }

    // 在一个加密版本内创建目录、应用选中的移动并写入摘要。并发编辑时整批保留原样。
    public synchronized Map<String,String> applyAI(List<AIChange> changes, BooleanSupplier cancelled) throws Exception {
        if (cancelled.getAsBoolean()) throw new java.io.InterruptedIOException("任务已取消");
        if (!bookmarks()) throw changed();
        JSONObject next = editAIState();
        Map<String, JSONObject> history = revisions(next), latest = latest(history);
        Map<String, String> rootFolders = new HashMap<>(), written = new HashMap<>();
        Set<String> requested = new HashSet<>();
        long order = 0;
        for (JSONObject row : latest.values()) {
            JSONObject item = row.getJSONObject("item");
            order = Math.max(order, item.getLong("order"));
            if (!row.getBoolean("deleted") && item.getString("kind").equals("folder") && java.util.Objects.equals(parentID(item), aiRoot()))
                rootFolders.putIfAbsent(item.getString("title"), id(item.getString("id")));
        }
        for (AIChange change : changes) {
            AIItem source = change.item();
            JSONObject previous = latest.get(requireID(source.id()));
            if (!requested.add(source.id()) || previous == null || previous.getBoolean("deleted") ||
                !id(previous.getString("id")).equals(source.revision())) throw new IOException("收藏已改变，请重新读取后再确认。");
            JSONObject item = copy(previous.getJSONObject("item"));
            JSONObject info = new JSONObject(change.analysis());
            if (!item.getString("kind").equals("bookmark") || !equivalent(info.getJSONArray("urls"), item.getJSONArray("urls"))) throw changed();
            if (!verifiedBookmarkAI(info) && (!"pending".equals(info.opt("status"))
                || !(info.opt("reason") instanceof String reason) || reason.trim().isEmpty()
                || change.folder() != null || !change.newFolder().isEmpty())) throw changed();
            String target = change.folder() == null ? null : change.folder().id(), name = change.newFolder().trim();
            if (target != null && !target.isEmpty()) {
                String cursor = target;
                List<String> path = new ArrayList<>();
                Set<String> visited = new HashSet<>();
                while (cursor != null) {
                    JSONObject row = latest.get(cursor);
                    if (!visited.add(cursor) || row == null || row.getBoolean("deleted")) throw changed();
                    JSONObject dir = row.getJSONObject("item");
                    if (!dir.getString("kind").equals("folder")) throw changed();
                    path.add(0, dir.getString("title")); cursor = parentID(dir);
                }
                if (!String.join(" / ", path).equals(change.folder().name())) throw new IOException("目标目录已改变，请重新选择。");
            }
            if (!name.isEmpty()) {
                if (name.length() > 180 || name.contains("/") || name.contains("\n")) throw new IOException("请输入单个有效目录名称。");
                target = rootFolders.get(name);
                if (target == null) {
                    target = id(newID());
                    JSONObject dir = new JSONObject().put("id", storedID(target)).put("kind", "folder").put("fields", new JSONObject())
                        .put("urls", new JSONArray()).put("tags", new JSONArray()).put("sourceData", new JSONObject()).put("attachments", new JSONArray())
                        .put("title", name).put("notes", "").put("order", Math.addExact(order, 1));
                    if (aiRoot() != null) dir.put("parentID", aiRoot());
                    order++;
                    latest.put(target, append(next, history, null, dir, false));
                    rootFolders.put(name, target);
                }
            }
            if (target != null) {
                String destination = target.isEmpty() ? aiRoot() : target;
                if (!java.util.Objects.equals(parentID(item), destination)) item.put("order", order = Math.addExact(order, 1));
                if (destination == null) item.remove("parentID");
                else {
                    item.put("parentID", storedID(requireID(destination)));
                    if (effectiveParent(item, latest) == null) throw new IOException("目标目录已改变，请重新选择。");
                }
            }
            item.getJSONObject("fields").put("bookmarkAI", change.analysis());
            written.put(source.id(), id(append(next, history, previous, item, false).getString("id")));
        }
        if (!changes.isEmpty()) persistAI(next, cancelled);
        return written;
    }

}
