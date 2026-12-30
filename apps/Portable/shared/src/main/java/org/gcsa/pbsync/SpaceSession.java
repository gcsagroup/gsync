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
public final class SpaceSession implements AutoCloseable {
    private static final int ATTACHMENT_LIMIT = 10 * 1024 * 1024;
    private static final Pattern UUID_PATTERN = Pattern.compile("[0-9a-fA-F]{8}(?:-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}");
    private static final String[] VAULT_TYPES = {"login", "totp", "passkey", "recoveryCodes", "card", "identity", "note"};

    public record Entry(String id, String title, String kind, String parent, long order,
                        String url, String username, String password, String notes, boolean deleted) {
        public boolean editable() { return kind.equals("bookmark") || kind.equals("folder") || kind.equals("login"); }
        @Override public String toString() { return title; }
    }

    public record BookmarkURL(String title, String url) {}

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
        if(backend==null) throw new VaultException("请先解锁。");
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
            for (int i = 0; i < urls.length(); i++) result.add(new BookmarkURL(item.getString("title"), urls.getString(i)));
        }
        result.sort(Comparator.comparing(BookmarkURL::title).thenComparing(BookmarkURL::url));
        return result;
    }

    /** 附件卡片只持有展示信息，读取正文必须重新核对所属条目、版本和附件 ID。 */
    public record Attachment(String id, String name, long size) {
        /** 卡片和预览标题只隐藏末尾扩展名，点文件保留原名。格式识别、删除确认和下载仍使用 name。 */
        public String displayName() {
            int dot = name.lastIndexOf('.');
            int start = Math.max(name.lastIndexOf('/'), name.lastIndexOf('\\')) + 1;
            if (dot <= start || dot == name.length() - 1 || name.substring(start, dot).trim().isEmpty()) return name;
            return name.substring(0, dot);
        }
    }
    /** 编辑页与独立附件页共用的快照，不携带账号口令、备注或附件正文。 */
    public record AttachmentList(String vault, boolean books, String item, String version, List<Attachment> files) {}

    /** 文件名、大小与操作目标从同一修订读取，后续操作使用该版本防止误读同步后的文件。 */
    public synchronized AttachmentList attachmentList(boolean bookmarks, String itemID) throws Exception {
        JSONObject row = checked().revision(bookmarks, id(itemID));
        if (row.getBoolean("deleted")) throw changed();
        return attachmentList(bookmarks, itemID, row);
    }

    private AttachmentList attachmentList(boolean bookmarks, String itemID, JSONObject row) throws Exception {
        JSONArray parts = row.getJSONObject("item").getJSONArray("attachments");
        List<Attachment> files = new ArrayList<>();
        for (int i = 0; i < parts.length(); i++) {
            JSONObject part = parts.getJSONObject(i);
            files.add(new Attachment(part.getString("id"), part.getString("name"), part.optLong("remoteSize")));
        }
        return new AttachmentList(backend.identity(), bookmarks, itemID, row.getString("id"),
            java.util.Collections.unmodifiableList(files));
    }

    /** 表单和附件元数据取自同一修订，不读取文件正文，避免同步期间拼接不同版本。 */
    public record Draft(Entry entry, AttachmentList attachments) {
        /** 初始保存基线与附件预览共用同一个版本号。 */
        public String version() { return attachments.version(); }
    }
    /** 打开时只读一次修订，保存字段时应携带该版本或本页附件操作返回的新版本。 */
    public synchronized Draft draft(String itemID) throws Exception {
        JSONObject row=checked().revision(books,id(itemID)), item=row.getJSONObject("item");
        return new Draft(entry(item, parentID(item), row.getBoolean("deleted"), true),
            attachmentList(books, itemID, row));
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
        save(itemID, kind, title, url, username, password, notes, parent, expected, java.util.Collections.emptyList());
    }

    /** 新账号的附件逐件读取。调用方交出独占的正文缓冲区，写块结束后由会话清空。 */
    @FunctionalInterface public interface AttachmentSource {
        byte[] read() throws Exception;
    }

    /** 待添加文件仅在用户提交时才分配正式附件 ID，同名文件各自独立。 */
    public record NewAttachment(String name, AttachmentSource source) {}

    /** 新账号与附件只发布一条修订。任何正文读取或写块失败都不能发布缺少附件的账号。 */
    public synchronized void save(String itemID, String kind, String title, String url, String username,
                                  String password, String notes, String parent, String expected,
                                  List<NewAttachment> files) throws Exception {
        if (!files.isEmpty() && (books || itemID != null || !"login".equals(kind) || files.size() > 100))
            throw new VaultException("仅新增账号可随表单提交附件，最多 100 件。");
        if(bookmarks() && parent==null) parent=TOOLBAR;
        if(TOOLBAR.equals(itemID) || OTHER.equals(itemID)) throw new VaultException("内置收藏夹不能编辑。");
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
            throw new VaultException("请填写标题。");
        }
        item.put("title", title).put("notes", notes);
        if (!kind.equals("folder")) {
            JSONArray urls = item.getJSONArray("urls");
            if (urls.length() > 0 || !url.isEmpty()) urls.put(0, url);
        }
        if (kind.equals("login")) {
            item.getJSONObject("fields").put("username", username).put("password", password);
            for (NewAttachment file : files) {
                byte[] data = file.source().read();
                try {
                    item.getJSONArray("attachments").put(AttachmentBlocks.create(backend, newID(), file.name(), data, null));
                } finally { Arrays.fill(data, (byte) 0); }
            }
        }
        if (bookmarks()) {
            if (parent == null) item.remove("parentID");
            else {
                item.put("parentID", id(parent));
                if (effectiveParent(item, latest) == null) throw new VaultException("请重新选择文件夹。");
            }
        }
        append(next, history, previous, item, false);
        persist(next);
    }

    /** 指定条目附件的独立修订，正文不进入条目版本。 */
    public synchronized void attach(String itemID,String attachment,String name,byte[] data) throws Exception {
        attach(itemID, attachment, name, data, null);
    }

    /** 文件选择可能跨越同步，写入前核对预期版本。返回本次提交的清单，编辑器只能跟进这条修订。 */
    public synchronized AttachmentList attach(String itemID, String attachment, String name, byte[] data, String expected) throws Exception {
        return editAttachments(itemID, expected, parts -> {
            int pos = attachment == null ? parts.length() : attachmentIndex(parts, attachment);
            if (pos >= 100) throw new VaultException("附件不存在或数量已达上限。");
            parts.put(pos, AttachmentBlocks.create(backend, attachment == null ? newID() : attachment,
                name, data, parts.optJSONObject(pos)));
        });
    }

    /** 只解除已确认修订中指定 ID 的引用，保留历史块。回传此次提交的精确修订，不能让旧表单接管其他同步修改。 */
    public synchronized AttachmentList removeAttachment(String itemID, String attachment, String expected) throws Exception {
        if (expected == null || expected.isEmpty()) throw new VaultException("请重新选择附件。");
        return editAttachments(itemID, expected, parts -> parts.remove(attachmentIndex(parts, attachment)));
    }

    private interface AttachmentEdit { void apply(JSONArray parts) throws Exception; }

    // 校验和修改共用同一份父修订。读取后若发生同步，由提交时的库版本检查拒绝覆盖。
    private AttachmentList editAttachments(String itemID, String expected, AttachmentEdit edit) throws Exception {
        JSONObject next = editState(itemID, null, false);
        Map<String, JSONObject> history = revisions(next);
        JSONObject prior = latest(history).get(id(itemID));
        if (prior == null || prior.getBoolean("deleted") || (expected != null && !expected.equals(prior.getString("id"))))
            throw new VaultException("内容已更改，请重新选择附件。");
        JSONObject item = copy(prior.getJSONObject("item"));
        edit.apply(item.getJSONArray("attachments"));
        JSONObject revision = append(next, history, prior, item, false);
        AttachmentList result = attachmentList(books, itemID, revision);
        persist(next);
        return result;
    }

    private static int attachmentIndex(JSONArray parts, String attachment) throws org.json.JSONException, VaultException {
        for (int i = 0; i < parts.length(); i++)
            if (parts.getJSONObject(i).getString("id").equals(attachment)) return i;
        throw new VaultException("附件不存在。");
    }

    public synchronized JSONArray attachments(String itemID) throws Exception {
        return checked().revision(books,itemID).getJSONObject("item").getJSONArray("attachments");
    }
    /** 读取当前视图的最新附件。需要和菜单一致的调用方应指定修订。 */
    public synchronized byte[] attachment(String itemID,String id) throws Exception {
        return attachment(books, itemID, id, null);
    }

    /** 用同一修订校验版本并读取附件清单，避免同步替换后用旧文件名预览或导出新内容。 */
    public synchronized byte[] attachment(boolean bookmarks, String itemID, String id, String expected) throws Exception {
        JSONObject row = checked().revision(bookmarks, itemID);
        if (row.getBoolean("deleted") || (expected != null && !expected.equals(row.getString("id"))))
            throw new VaultException("内容已更改，请重新选择附件。");
        JSONArray parts = row.getJSONObject("item").getJSONArray("attachments");
        return AttachmentBlocks.read(backend, parts.getJSONObject(attachmentIndex(parts, id)));
    }
    public synchronized RevisionBackend storage() throws Exception { return checked(); }
    public synchronized void delete(String itemID) throws Exception {
        if(TOOLBAR.equals(itemID) || OTHER.equals(itemID)) throw new VaultException("内置收藏夹不能删除。");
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
        if(TOOLBAR.equals(itemID) || OTHER.equals(itemID)) throw new VaultException("内置收藏夹不能移动。");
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

    /** 已确认的分类目标。已有目录用 ID，新建目录只允许收藏夹栏下的单层名称。 */
    public record BookmarkTarget(String folderID, String newFolder) {
        public BookmarkTarget {
            if ((folderID == null) == (newFolder == null)) throw new IllegalArgumentException("目标目录不唯一");
            if (newFolder != null && (newFolder.trim().isEmpty() || !newFolder.equals(newFolder.trim())
                    || newFolder.length() > 64 || newFolder.matches("(?s).*[\\\\/\\p{C}].*")))
                throw new IllegalArgumentException("目录名称无效");
        }
    }

    /**
     * 按预览时的代次一次提交全部勾选项。已有收藏仅修改父目录，保留附加网址、标签与附件。
     * 固定访问收藏区，不依赖用户当前打开的页签。中途校验失败不发布任何修订。
     */
    public synchronized void classifyBookmarks(long generation, Map<String, BookmarkTarget> destinations) throws Exception {
        RevisionBackend store = checked();
        if (destinations.isEmpty()) return;
        if (generation != store.generation()) throw changed();
        JSONObject next = new JSONObject().put("kind", "bookmarks").put("revisions", new JSONArray());
        Map<String, JSONObject> history = new HashMap<>();
        Map<String, String> created = new HashMap<>();
        long order = store.maxOrder(true);
        for (var entry : destinations.entrySet()) {
            JSONObject prior = store.revision(true, id(entry.getKey()));
            JSONObject item = copy(prior.getJSONObject("item"));
            if (prior.getBoolean("deleted") || !"bookmark".equals(item.getString("kind"))) throw changed();
            BookmarkTarget target = entry.getValue();
            String parent = target.folderID();
            if (parent == null) {
                parent = created.get(target.newFolder());
                if (parent == null) {
                    parent = newID();
                    order = Math.addExact(order, 1);
                    JSONObject folder = new JSONObject().put("id", parent).put("kind", "folder")
                        .put("parentID", TOOLBAR).put("title", target.newFolder()).put("order", order)
                        .put("notes", "").put("fields", new JSONObject()).put("urls", new JSONArray())
                        .put("tags", new JSONArray()).put("sourceData", new JSONObject()).put("attachments", new JSONArray());
                    append(next, history, null, folder, false);
                    created.put(target.newFolder(), parent);
                }
            } else {
                JSONObject folder = store.revision(true, id(parent));
                if (folder.getBoolean("deleted") || !"folder".equals(folder.getJSONObject("item").getString("kind")))
                    throw changed();
            }
            add(history, prior);
            item.put("parentID", parent);
            append(next, history, prior, item, false);
        }
        // 本地事务或远端清单条件写入再次比较代次，拒绝预览之后的并发编辑。
        JSONArray revisions = next.getJSONArray("revisions");
        if (store instanceof RemoteVault remote) remote.commitClassification(generation, revisions);
        else store.commit(true, generation, revisions, 0);
    }

    private JSONObject append(JSONObject next, Map<String, JSONObject> history, JSONObject parent,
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

    private static Map<String, JSONObject> revisions(JSONObject state) throws Exception {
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

    private static Map<String, JSONObject> latest(Map<String, JSONObject> history) throws Exception {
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

    /** 本地编辑及导入远端历史共用相同的条目与附件约束。 */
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

    private static void bounded(String text, int limit) throws IOException {
        if (text.getBytes(UTF_8).length > limit) throw damaged();
    }

    private static Entry entry(JSONObject item, String parent, boolean deleted, boolean details) throws Exception {
        JSONObject fields = item.getJSONObject("fields");
        return new Entry(id(item.getString("id")), item.getString("title"), item.getString("kind"), parent,
            item.getLong("order"), item.getJSONArray("urls").optString(0, ""), fields.optString("username", ""),
            details ? fields.optString("password", "") : "", details ? item.getString("notes") : "", deleted);
    }

    private static String parentID(JSONObject item) throws Exception {
        return item.isNull("parentID") ? null : id(item.getString("parentID"));
    }

    private static String effectiveParent(JSONObject item, Map<String, JSONObject> latest) throws Exception {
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

    private static boolean equivalent(Object left, Object right) throws Exception {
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

    /** 读取到 EOF，调用方负责关闭。只多读一个字节区分恰好达限与超限，短读不代表结束。 */
    public static byte[] readLimited(InputStream stream, int limit) throws IOException {
        if (limit < 0) throw new IllegalArgumentException("读取上限不能为负数。");
        int capacity = Math.min(limit, 16384);
        ByteArrayOutputStream result = new ByteArrayOutputStream(Math.min(capacity, 1024));
        byte[] block = new byte[Math.max(1, capacity)];
        while (true) {
            int remaining = limit - result.size();
            int count = stream.read(block, 0, remaining >= block.length ? block.length : remaining + 1);
            if (count == -1) break;
            // 部分文件提供方发生故障时持续返回零，继续循环只会占用工作线程。
            if (count <= 0) throw new VaultException("无法继续读取文件。");
            if (count > remaining) throw new VaultException("文件超过大小上限。");
            result.write(block, 0, count);
        }
        return result.toByteArray();
    }

    private static JSONObject copy(JSONObject json) throws Exception { return new JSONObject(json.toString()); }
    private static byte[] digest(byte[] input) throws Exception { return MessageDigest.getInstance("SHA-256").digest(input); }
    private static byte[] bytes(JSONObject json, String key) throws Exception { return Base64.getDecoder().decode(json.getString(key)); }
    private static String newID() { return UUID.randomUUID().toString(); }
    private static String id(String value) throws IOException {
        if (!UUID_PATTERN.matcher(value).matches()) throw damaged();
        return value.toLowerCase(Locale.ROOT);
    }
    private static String requireID(String value) throws IOException {
        if (value == null) throw new VaultException("请先选择一条记录。");
        return id(value);
    }
    private static String hex(byte[] bytes) {
        StringBuilder text = new StringBuilder(bytes.length * 2);
        for (byte value : bytes) text.append(Character.forDigit((value >>> 4) & 15, 16)).append(Character.forDigit(value & 15, 16));
        return text.toString();
    }
    private static IOException damaged() { return new IOException("保险库校验失败。"); }
    private static IOException changed() { return new IOException("保险库或版本已变化，请重新打开。"); }
}
