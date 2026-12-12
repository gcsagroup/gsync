package org.gcsa.pbsync;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.channels.FileChannel;
import java.nio.channels.FileLock;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Base64;
import java.util.Comparator;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.UUID;
import java.util.regex.Pattern;
import org.json.JSONArray;
import org.json.JSONObject;

import static java.nio.charset.StandardCharsets.UTF_8;

/** 持有两个业务视图的解锁会话。修订交给所选后端提交，设备身份保存在独立配置目录。 */
public final class SpaceSession extends BookmarkAIStore implements AutoCloseable {
    private static final int ATTACHMENT_LIMIT = 10 * 1024 * 1024;
    static final Pattern UUID_PATTERN = Pattern.compile("[0-9a-fA-F]{8}(?:-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}");
    private static final String[] VAULT_TYPES = {"login", "totp", "passkey", "recoveryCodes", "card", "identity", "note"};

    public record Entry(String id, String title, String kind, String parent, long order,
                        String url, String username, String password, String notes, boolean deleted) {
        public boolean editable() { return kind.equals("bookmark") || kind.equals("folder") || kind.equals("login"); }
        @Override public String toString() { return title; }
    }

    public record BookmarkURL(String title, String url, String id) {}
    public record AIItem(String id, String revision, String title, String parent, List<String> urls) {}
    public record AIFolder(String id, String name) {}
    public record AIInput(List<AIItem> items, List<AIFolder> folders) {}
    public record AIChange(AIItem item, String analysis, AIFolder folder, String newFolder) {}

    private final String deviceID;
    private boolean books;
    private RevisionBackend backend;
    private long editGeneration;
    private int editStart;
    public static final String TOOLBAR = "62b3a4bb-4826-4856-8fb2-cff155b7d801";
    public static final String OTHER = "62b3a4bb-4826-4856-8fb2-cff155b7d802";

    /** 绑定统一保险库。设备标识仅位于应用配置目录，后端独自管理保险库的保存位置。 */
    public SpaceSession(RevisionBackend backend,Path profile,boolean books) throws Exception {
        this.backend=backend;
        deviceID=deviceID(profile);
        this.books=books;
    }
    /** 一个解锁会话同时拥有收藏夹和密码，切换页只改变读写类型。 */
    public synchronized void select(boolean books) throws IOException {
        checked();
        this.books=books;
    }
    private RevisionBackend checked() throws IOException {
        if(backend==null) throw new IOException("请先解锁。");
        return backend;
    }
    private JSONObject editState(String target,String parent,boolean all) throws Exception {
        checked();
        editGeneration=backend.generation();
        JSONArray rows=all?backend.current(books):new JSONArray();
        if(!all && target!=null) rows.put(backend.revision(books,id(target)));
        Set<String> seen=new HashSet<>();
        while(!all && books && parent!=null && seen.add(parent)) {
            JSONObject ancestor=backend.revision(true,id(parent));
            rows.put(ancestor); parent=parentID(ancestor.getJSONObject("item"));
        }
        editStart=rows.length();
        return new JSONObject().put("kind", books ? "bookmarks" : "vault").put("revisions",rows);
    }

    public synchronized byte[] deviceKey() throws Exception { return checked().deviceKey(); }
    public synchronized String name() throws Exception { return checked().name(); }
    public synchronized boolean bookmarks() throws Exception { checked(); return books; }

    /** 列表只读取导航字段，密码通过指定条目的详情接口读取。 */
    public synchronized List<Entry> entries(boolean deleted) throws Exception {
        return checked().entries(books,deleted);
    }

    public synchronized List<Entry> directory(String parent,Entry after,int limit) throws Exception {
        return checked().directory(parent==null?"":parent,after==null?Long.MIN_VALUE:after.order(),after==null?"":after.id(),limit);
    }
    public synchronized List<BookmarkURL> bookmarkURLs() throws Exception {
        List<BookmarkURL> result = new ArrayList<>();
        JSONObject snapshot = new JSONObject().put("revisions", checked().current(true));
        for (JSONObject revision : latest(revisions(snapshot)).values()) {
            JSONObject item = revision.getJSONObject("item");
            if (revision.getBoolean("deleted") || !item.getString("kind").equals("bookmark")) continue;
            JSONArray urls = item.getJSONArray("urls");
            for (int i = 0; i < urls.length(); i++) result.add(new BookmarkURL(item.getString("title"), urls.getString(i), id(item.getString("id"))));
        }
        result.sort(Comparator.comparing(BookmarkURL::title).thenComparing(BookmarkURL::url));
        return result;
    }

    /** 编辑表单同时获得条目和版本，两者来自同一次后端读取。 */
    public record Draft(Entry entry,String version,String analysis) {}
    public synchronized Draft draft(String itemID) throws Exception {
        JSONObject row=checked().revision(books,id(itemID)), item=row.getJSONObject("item");
        String analysis = books && item.getString("kind").equals("bookmark")
            ? visibleBookmarkAI(item.getJSONObject("fields").optString("bookmarkAI"), item.getJSONArray("urls")) : "";
        return new Draft(entry(item,parentID(item),row.getBoolean("deleted"),true),row.getString("id"),analysis);
    }
    public synchronized Entry detail(String itemID) throws Exception { return draft(itemID).entry(); }
    public synchronized boolean confirmed(RemoteVault.Pending pending) throws Exception {
        return backend instanceof RemoteVault remote && remote.confirmed(pending);
    }

    public synchronized void save(String itemID, String kind, String title, String url, String username,
                                  String password, String notes, String parent) throws Exception {
        save(itemID,kind,title,url,username,password,notes,parent,null);
    }
    /** 表单在打开时捕获修订身份。凭据已被其他会话编辑时明确拒绝过期草稿。 */
    public synchronized void save(String itemID, String kind, String title, String url, String username,
                                  String password, String notes, String parent,String expected) throws Exception {
        if(bookmarks() && parent==null) parent=TOOLBAR;
        if(TOOLBAR.equals(itemID) || OTHER.equals(itemID)) throw new IOException("内置收藏夹不能编辑。");
        JSONObject next = editState(itemID,parent,false);
        Map<String, JSONObject> history = revisions(next);
        Map<String, JSONObject> latest = latest(history);
        JSONObject previous = itemID == null ? null : latest.get(id(itemID));
        if(expected!=null && (previous==null || !expected.equals(previous.getString("id")))) throw changed();
        if (itemID != null && (previous == null || previous.getBoolean("deleted"))) throw changed();
        JSONObject item;
        if (previous == null) {
            item = new JSONObject().put("id", newID()).put("kind", kind).put("fields", new JSONObject())
                .put("urls", new JSONArray()).put("tags", new JSONArray()).put("sourceData", new JSONObject())
                .put("attachments", new JSONArray());
            long order = backend.maxOrder(bookmarks());
            for (JSONObject row : latest.values()) {
                order = Math.max(order, row.getJSONObject("item").getLong("order"));
            }
            item.put("order", Math.addExact(order, 1));
        } else {
            item = copy(previous.getJSONObject("item"));
            kind = item.getString("kind");
        }
        if (!Arrays.asList("bookmark", "folder", "login").contains(kind) || title.trim().isEmpty()) {
            throw new IOException("请输入有效的条目标题。");
        }
        item.put("title", title).put("notes", notes);
        if (!kind.equals("folder")) {
            JSONArray urls = item.getJSONArray("urls");
            if (urls.length() > 0 || !url.isEmpty()) urls.put(0, url);
        }
        if (kind.equals("login")) {
            item.getJSONObject("fields").put("username", username).put("password", password);
        }
        if (bookmarks()) {
            if (parent == null) item.remove("parentID");
            else {
                item.put("parentID", id(parent));
                if (effectiveParent(item, latest) == null) throw new IOException("目标目录无效。");
            }
        }
        append(next, history, previous, item, false);
        persist(next);
    }

    /** 指定条目附件的独立修订，正文不进入条目版本。 */
    public synchronized void attach(String itemID,String attachment,String name,byte[] data) throws Exception {
        JSONObject next=editState(itemID,null,false);
        Map<String,JSONObject> history=revisions(next);
        JSONObject prior=latest(history).get(id(itemID));
        if(prior==null || prior.getBoolean("deleted")) throw changed();
        JSONObject item=copy(prior.getJSONObject("item"));
        JSONArray parts=item.getJSONArray("attachments");
        int pos=0;
        while(pos<parts.length() && !parts.getJSONObject(pos).getString("id").equals(attachment)) pos++;
        if(attachment!=null && pos==parts.length() || pos==100) throw new IOException("附件不存在或数量已达上限。");
        parts.put(pos,AttachmentBlocks.create(backend,attachment==null?newID():attachment,name,data,parts.optJSONObject(pos)));
        append(next,history,prior,item,false); persist(next);
    }
    public synchronized JSONArray attachments(String itemID) throws Exception {
        return checked().revision(books,itemID).getJSONObject("item").getJSONArray("attachments");
    }
    public synchronized byte[] attachment(String itemID,String id) throws Exception {
        JSONArray parts=attachments(itemID);
        for(int i=0;i<parts.length();i++) if(parts.getJSONObject(i).getString("id").equals(id))
            return AttachmentBlocks.read(backend,parts.getJSONObject(i));
        throw new IOException("附件不存在。");
    }
    public synchronized RevisionBackend storage() throws Exception { return checked(); }
    public synchronized void delete(String itemID) throws Exception {
        if(TOOLBAR.equals(itemID) || OTHER.equals(itemID)) throw new IOException("内置收藏夹不能删除。");
        boolean tree=detail(itemID).kind().equals("folder");
        JSONObject next = editState(itemID,null,tree);
        Map<String, JSONObject> history = revisions(next);
        Map<String, JSONObject> latest = latest(history);
        JSONObject revision = latest.get(requireID(itemID));
        if (revision == null || revision.getBoolean("deleted")) throw changed();
        Set<String> deleting = new HashSet<>();
        deleting.add(id(itemID));
        boolean changed;
        do {
            changed = false;
            for (Map.Entry<String, JSONObject> row : latest.entrySet()) {
                JSONObject item = row.getValue().getJSONObject("item");
                if (!row.getValue().getBoolean("deleted") && deleting.contains(parentID(item))) {
                    changed |= deleting.add(row.getKey());
                }
            }
        } while (changed);
        for (String target : deleting) {
            JSONObject previous = latest.get(target);
            append(next, history, previous, previous.getJSONObject("item"), true);
        }
        persist(next);
    }

    public synchronized void restoreItem(String itemID) throws Exception {
        JSONObject next = editState(itemID,null,false);
        Map<String, JSONObject> history = revisions(next);
        JSONObject revision = latest(history).get(requireID(itemID));
        if (revision == null || !revision.getBoolean("deleted")) throw changed();
        append(next, history, revision, revision.getJSONObject("item"), false);
        persist(next);
    }

    public synchronized void move(String itemID, int offset) throws Exception {
        if(TOOLBAR.equals(itemID) || OTHER.equals(itemID)) throw new IOException("内置收藏夹不能移动。");
        JSONObject next = editState(itemID,null,true);
        Map<String, JSONObject> history = revisions(next);
        Map<String, JSONObject> latest = latest(history);
        Entry entry = detail(itemID);
        if (!bookmarks() || entry.deleted() || (offset != -1 && offset != 1)) throw changed();
        List<Entry> siblings = new ArrayList<>();
        for (Entry row : entries(false)) if (java.util.Objects.equals(row.parent(), entry.parent())) siblings.add(row);
        int from = 0;
        while (from < siblings.size() && !siblings.get(from).id().equals(entry.id())) from++;
        int to = from + offset;
        if (to < 0 || to >= siblings.size()) return;
        java.util.Collections.swap(siblings, from, to);
        // 重新分配同级顺序，避免原有条目具有相同 order 时交换无效。
        for (int index = 0; index < siblings.size(); index++) {
            Entry row = siblings.get(index);
            if (row.order() == index) continue;
            JSONObject previous = latest.get(row.id());
            JSONObject item = copy(previous.getJSONObject("item")).put("order", index);
            append(next, history, previous, item, false);
        }
        persist(next);
    }

    @Override JSONObject append(JSONObject next, Map<String, JSONObject> history, JSONObject parent,
                        JSONObject item, boolean deleted) throws Exception {
        long time = 0, counter = 0;
        for (JSONObject revision : history.values()) {
            JSONObject clock = revision.getJSONObject("time");
            long ms = clock.getLong("milliseconds"), tick = clock.getLong("counter");
            if (ms > time || (ms == time && tick > counter)) {
                time = ms;
                counter = tick;
            }
        }
        long now = System.currentTimeMillis();
        JSONObject clock = new JSONObject().put("milliseconds", Math.max(now, time))
            .put("counter", now > time ? 0 : Math.addExact(counter, 1));
        JSONObject revision = new JSONObject().put("id", newID()).put("deviceID", deviceID)
            .put("time", clock).put("parents", parent == null ? new JSONArray() : new JSONArray().put(parent.getString("id")))
            .put("item", item).put("deleted", deleted);
        validate(revision, next.getString("kind"));
        next.getJSONArray("revisions").put(revision);
        add(history, revision);
        return revision;
    }

    static Map<String, JSONObject> revisions(JSONObject state) throws Exception {
        Map<String, JSONObject> revisions = new HashMap<>();
        JSONArray list = state.getJSONArray("revisions");
        for (int i = 0; i < list.length(); i++) add(revisions, list.getJSONObject(i));
        return revisions;
    }

    private static void add(Map<String, JSONObject> map, JSONObject revision) throws Exception {
        String key = id(revision.getString("id"));
        JSONObject existing = map.putIfAbsent(key, revision);
        if (existing != null && !equivalent(existing, revision)) throw damaged();
    }

    static Map<String, JSONObject> latest(Map<String, JSONObject> history) throws Exception {
        Map<String, JSONObject> latest = new HashMap<>();
        for (JSONObject revision : history.values()) {
            String item = id(revision.getJSONObject("item").getString("id"));
            JSONObject previous = latest.get(item);
            if (previous == null || compare(previous, revision) < 0) latest.put(item, revision);
        }
        return latest;
    }

    // 顺序与 Swift 的逻辑时钟、设备 ID、版本 ID 保持一致。
    static int compare(JSONObject a, JSONObject b) {
        JSONObject left = a.optJSONObject("time"), right = b.optJSONObject("time");
        int result = Long.compare(left.optLong("milliseconds"), right.optLong("milliseconds"));
        if (result == 0) result = Long.compare(left.optLong("counter"), right.optLong("counter"));
        if (result == 0) result = a.optString("deviceID").compareToIgnoreCase(b.optString("deviceID"));
        if (result == 0) result = a.optString("id").compareToIgnoreCase(b.optString("id"));
        return result;
    }

    static void validate(JSONObject revision, String space) throws Exception {
        id(revision.getString("id"));
        id(revision.getString("deviceID"));
        revision.getBoolean("deleted");
        JSONObject clock = revision.getJSONObject("time");
        if (clock.getLong("milliseconds") < 0 || clock.getLong("counter") < 0 ||
                revision.getJSONArray("parents").length() > 10_000) throw damaged();
        JSONObject item = revision.getJSONObject("item");
        String itemID = id(item.getString("id"));
        String type = item.getString("kind");
        boolean bookmark = type.equals("folder") || type.equals("bookmark");
        if (bookmark != space.equals("bookmarks") || (!bookmark && !Arrays.asList(VAULT_TYPES).contains(type))
                || itemID.equals(parentID(item))) throw damaged();
        item.getLong("order");
        bounded(item.getString("title"), 8192);
        bounded(item.getString("notes"), 1_048_576);
        JSONObject fields = item.getJSONObject("fields");
        if (fields.length() > 256) throw damaged();
        for (java.util.Iterator<String> keys = fields.keys(); keys.hasNext();) bounded(fields.getString(keys.next()), 1_048_576);
        JSONArray urls = item.getJSONArray("urls");
        if (urls.length() > 100) throw damaged();
        for (int i = 0; i < urls.length(); i++) bounded(urls.getString(i), 32768);
        JSONArray attachments = item.getJSONArray("attachments");
        if (attachments.length() > 100) throw damaged();
        Set<String> seen = new HashSet<>();
        for (int i = 0; i < attachments.length(); i++) {
            JSONObject ref = attachments.getJSONObject(i);
            byte[] data = bytes(ref, "data");
            String hash = ref.getString("digest");
            if (!seen.add(id(ref.getString("id"))) || !hash.matches("[a-f0-9]{64}")) throw damaged();
            bounded(ref.getString("name"), 1024);
            ref.getString("mediaType");
            if (ref.isNull("remoteSize")) {
                if (data.length > ATTACHMENT_LIMIT || !hex(digest(data)).equals(hash)) throw damaged();
            } else if (data.length != 0 || ref.getInt("remoteSize") < 1 || ref.getInt("remoteSize") > ATTACHMENT_LIMIT) {
                throw damaged();
            }
        }
        JSONArray tags = item.getJSONArray("tags");
        for (int i = 0; i < tags.length(); i++) tags.getString(i);
        JSONObject source = item.getJSONObject("sourceData");
        for (java.util.Iterator<String> keys = source.keys(); keys.hasNext();) bytes(source, keys.next());
    }

    static void bounded(String text, int limit) throws IOException {
        if (text.getBytes(UTF_8).length > limit) throw damaged();
    }

    static Entry entry(JSONObject item, String parent, boolean deleted, boolean details) throws Exception {
        JSONObject fields = item.getJSONObject("fields");
        return new Entry(id(item.getString("id")), item.getString("title"), item.getString("kind"), parent,
            item.getLong("order"), item.getJSONArray("urls").optString(0, ""), fields.optString("username", ""),
            details ? fields.optString("password", "") : "", details ? item.getString("notes") : "", deleted);
    }

    static String parentID(JSONObject item) throws Exception {
        return item.isNull("parentID") ? null : id(item.getString("parentID"));
    }

    static String effectiveParent(JSONObject item, Map<String, JSONObject> latest) throws Exception {
        String parent = parentID(item);
        String cursor = parent;
        Set<String> seen = new HashSet<>();
        seen.add(id(item.getString("id")));
        while (cursor != null) {
            JSONObject revision = latest.get(cursor);
            if (!seen.add(cursor) || revision == null || revision.getBoolean("deleted")) return null;
            JSONObject folder = revision.getJSONObject("item");
            if (!folder.getString("kind").equals("folder")) return null;
            cursor = parentID(folder);
        }
        return parent;
    }

    static boolean equivalent(Object left, Object right) throws Exception {
        if (left instanceof JSONObject && right instanceof JSONObject) {
            JSONObject a = (JSONObject) left, b = (JSONObject) right;
            if (a.length() != b.length()) return false;
            for (java.util.Iterator<String> keys = a.keys(); keys.hasNext();) {
                String name = keys.next();
                if (!b.has(name) || !equivalent(a.get(name), b.get(name))) return false;
            }
            return true;
        }
        if (left instanceof JSONArray && right instanceof JSONArray) {
            JSONArray a = (JSONArray) left, b = (JSONArray) right;
            if (a.length() != b.length()) return false;
            for (int i = 0; i < a.length(); i++) if (!equivalent(a.get(i), b.get(i))) return false;
            return true;
        }
        return left.equals(right);
    }

    @Override JSONObject readAIState() throws Exception {
        return new JSONObject().put("revisions", checked().current(true));
    }
    @Override JSONObject editAIState() throws Exception { return editState(null, null, true); }
    @Override String aiRoot() { return TOOLBAR; }
    @Override void persistAI(JSONObject next, java.util.function.BooleanSupplier cancelled) throws Exception {
        backend.commit(books, editGeneration, next.getJSONArray("revisions"), editStart, cancelled);
    }

    private void persist(JSONObject next) throws Exception {
        backend.commit(books,editGeneration,next.getJSONArray("revisions"),editStart);
    }
    @Override public synchronized void close() {
        if(backend!=null) { backend.close(); backend=null; }
    }

    private static String deviceID(Path directory) throws Exception {
        Files.createDirectories(directory);
        Path file = directory.resolve("device-id");
        Path lock = directory.resolve("device-id.lock");
        try (FileChannel channel = FileChannel.open(lock, StandardOpenOption.CREATE, StandardOpenOption.WRITE);
             FileLock ignored = channel.lock()) {
            if (!Files.exists(file)) Files.write(file, newID().getBytes(UTF_8), StandardOpenOption.CREATE_NEW);
            try (InputStream in=Files.newInputStream(file)) { return id(new String(readLimited(in,36), UTF_8)); }
        }
    }

    public static byte[] readLimited(InputStream stream, int limit) throws IOException {
        ByteArrayOutputStream result = new ByteArrayOutputStream();
        byte[] block = new byte[16384];
        int count;
        while ((count = stream.read(block)) != -1) {
            if (result.size() > limit - count) throw new IOException("文件超过大小上限。");
            result.write(block, 0, count);
        }
        return result.toByteArray();
    }

    static JSONObject copy(JSONObject json) throws Exception { return new JSONObject(json.toString()); }
    static byte[] digest(byte[] input) throws Exception { return MessageDigest.getInstance("SHA-256").digest(input); }
    static byte[] bytes(JSONObject json, String key) throws Exception { return Base64.getDecoder().decode(json.getString(key)); }
    static String newID() { return UUID.randomUUID().toString(); }
    static String id(String value) throws IOException {
        if (!UUID_PATTERN.matcher(value).matches()) throw damaged();
        return value.toLowerCase(Locale.ROOT);
    }
    static String requireID(String value) throws IOException {
        if (value == null) throw new IOException("请选择条目。");
        return id(value);
    }
    static String hex(byte[] bytes) {
        StringBuilder text = new StringBuilder(bytes.length * 2);
        for (byte value : bytes) text.append(Character.forDigit((value >>> 4) & 15, 16)).append(Character.forDigit(value & 15, 16));
        return text.toString();
    }
    static IOException damaged() { return new IOException("保险库校验失败。"); }
    static IOException changed() { return new IOException("保险库或版本已变化，请重新打开。"); }
}
