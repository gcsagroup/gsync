package org.gcsa.pbsync;

import static org.gcsa.pbsync.SpaceSession.*;
import java.io.IOException;
import java.io.InputStream;
import java.nio.channels.FileChannel;
import java.nio.channels.FileLock;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Base64;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.UUID;
import java.util.function.BooleanSupplier;
import javax.crypto.AEADBadTagException;
import javax.crypto.Cipher;
import javax.crypto.SecretKeyFactory;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.PBEKeySpec;
import javax.crypto.spec.SecretKeySpec;
import org.json.JSONArray;
import org.json.JSONObject;

import static java.nio.charset.StandardCharsets.UTF_8;

/** 独立空间 V1 的文件包络和 WebDAV 修订同步，沿用原有设备标识与加密格式。 */
public final class LegacySpaceSession extends BookmarkAIStore implements AutoCloseable {
    static final int MAX_BYTES = 128 * 1024 * 1024;
    private static final SecureRandom RANDOM = new SecureRandom();

    public record Changes(int downloaded, int uploaded) {}

    private final Path file;
    private final JSONObject header;
    private final String prefix;
    private final String deviceID;
    private final byte[] key;
    private JSONObject state;
    private byte[] knownDigest;

    private LegacySpaceSession(Path file, byte[] knownBytes, byte[] archiveBytes,
                         char[] secret, boolean recovery) throws Exception {
        this(file, knownBytes, archiveBytes, secret, recovery, null);
    }

    private LegacySpaceSession(Path file, byte[] knownBytes, byte[] archiveBytes,
                         char[] secret, boolean recovery, byte[] localKey) throws Exception {
        this.file = file;
        // 同一份本地副本始终有稳定的设备 ID。不同安装目录独立生成。
        this.deviceID = deviceID(file.getParent());
        JSONObject archive = json(archiveBytes);
        header = archive.getJSONObject("header");
        String spaceID = id(header.getString("spaceID"));
        int epoch = header.getInt("keyEpoch");
        int iterations = header.getInt("iterations");
        byte[] salt = bytes(header, "salt");
        if (header.getInt("format") != 1 || epoch < 1 || iterations < 600_000 || iterations > 2_000_000
                || salt.length != 32 || bytes(header, "passwordSlot").length != 60
                || bytes(header, "recoverySlot").length != 60) throw damaged();
        prefix = "PBsync|1|" + spaceID + "|" + epoch + "|";
        key = localKey == null ? unwrap(secret, recovery, salt, iterations) : localKey.clone();
        try {
            state = decodeState(archive);
            knownDigest = knownBytes == null ? null : digest(knownBytes);
        } catch (Exception error) {
            Arrays.fill(key, (byte) 0);
            throw error;
        }
    }

    private byte[] unwrap(char[] secret, boolean recovery, byte[] salt, int iterations) throws Exception {
        String slot = recovery ? "recovery" : "password";
        byte[] wrapping;
        if (recovery) {
            try {
                wrapping = Base64.getDecoder().decode(new String(secret).trim());
                if (wrapping.length != 32) throw new IllegalArgumentException();
            } catch (IllegalArgumentException error) {
                throw new IOException("恢复密钥无效。");
            }
        } else {
            if (new String(secret).getBytes(UTF_8).length > 4096) throw new IOException("主密码过长。");
            PBEKeySpec spec = new PBEKeySpec(secret, salt, iterations, 256);
            try {
                wrapping = SecretKeyFactory.getInstance("PBKDF2WithHmacSHA256").generateSecret(spec).getEncoded();
            } finally {
                spec.clearPassword();
            }
        }
        try {
            return open(wrapping, bytes(header, slot + "Slot"), prefix + slot);
        } catch (AEADBadTagException error) {
            throw new IOException("解锁材料错误，或保险库已损坏。");
        } finally {
            Arrays.fill(wrapping, (byte) 0);
        }
    }

    public static LegacySpaceSession openLocal(Path file, char[] secret, boolean recovery) throws Exception {
        byte[] data = readFile(file);
        return new LegacySpaceSession(file, data, data, secret, recovery);
    }

    public static LegacySpaceSession openWithDeviceKey(Path file, byte[] localKey) throws Exception {
        if (localKey.length != 32) throw new IOException("本机解锁密钥无效。");
        byte[] data = readFile(file);
        return new LegacySpaceSession(file, data, data, null, false, localKey);
    }

    public synchronized byte[] deviceKey() throws Exception {
        active();
        return key.clone();
    }

    public static LegacySpaceSession restore(Path file, byte[] backup, char[] secret, boolean recovery, boolean bookmarks) throws Exception {
        LegacySpaceSession session = new LegacySpaceSession(file, null, backup, secret, recovery);
        try {
            session.checkKind(bookmarks);
            session.persist(session.state);
            return session;
        } catch (Exception error) {
            session.close();
            throw error;
        }
    }

    public static LegacySpaceSession connect(Path file, DavStorage dav, char[] password, boolean bookmarks) throws Exception {
        LegacySpaceSession session = new LegacySpaceSession(file, null, dav.read("space.pbsync"), password, false);
        try {
            session.checkKind(bookmarks);
            session.exchange(dav, false);
            return session;
        } catch (Exception error) {
            session.close();
            throw error;
        }
    }

    private void checkKind(boolean bookmarks) throws Exception {
        if (bookmarks() != bookmarks) throw new IOException("请选择与此备份类型对应的空间。");
    }

    public synchronized String name() throws Exception { return active().getString("name"); }
    public synchronized boolean bookmarks() throws Exception { return active().getString("kind").equals("bookmarks"); }

    // 列表只读取导航字段。密码只在用户打开指定条目时交给界面。
    public synchronized List<Entry> entries(boolean deleted) throws Exception {
        Map<String, JSONObject> latest = latest(revisions(active()));
        List<Entry> rows = new ArrayList<>();
        for (JSONObject revision : latest.values()) {
            if (revision.getBoolean("deleted") != deleted) continue;
            JSONObject item = revision.getJSONObject("item");
            rows.add(entry(item, effectiveParent(item, latest), deleted, false));
        }
        rows.sort(Comparator.comparingLong(Entry::order).thenComparing(Entry::id));
        return rows;
    }

    public synchronized List<BookmarkURL> bookmarkURLs() throws Exception {
        List<BookmarkURL> result = new ArrayList<>();
        for (JSONObject revision : latest(revisions(active())).values()) {
            JSONObject item = revision.getJSONObject("item");
            if (revision.getBoolean("deleted") || !item.getString("kind").equals("bookmark")) continue;
            JSONArray urls = item.getJSONArray("urls");
            for (int i = 0; i < urls.length(); i++) result.add(new BookmarkURL(item.getString("title"), urls.getString(i), id(item.getString("id"))));
        }
        result.sort(Comparator.comparing(BookmarkURL::title).thenComparing(BookmarkURL::url));
        return result;
    }

    @Override JSONObject readAIState() throws Exception { return active(); }
    @Override JSONObject editAIState() throws Exception { return copy(writable()); }
    @Override String aiRoot() { return null; }
    @Override String storedID(String id) { return id.toUpperCase(Locale.ROOT); }
    @Override void persistAI(JSONObject next, BooleanSupplier cancelled) throws Exception { persist(next, cancelled); }

    public synchronized Entry detail(String itemID) throws Exception {
        Map<String, JSONObject> latest = latest(revisions(active()));
        JSONObject revision = latest.get(requireID(itemID));
        if (revision == null) throw new IOException("条目不存在。");
        JSONObject item = revision.getJSONObject("item");
        return entry(item, effectiveParent(item, latest), revision.getBoolean("deleted"), true);
    }

    public synchronized void save(String itemID, String kind, String title, String url, String username,
                                  String password, String notes, String parent) throws Exception {
        JSONObject next = copy(writable());
        Map<String, JSONObject> history = revisions(next);
        Map<String, JSONObject> latest = latest(history);
        JSONObject previous = itemID == null ? null : latest.get(id(itemID));
        if (itemID != null && (previous == null || previous.getBoolean("deleted"))) throw changed();
        JSONObject item;
        if (previous == null) {
            item = new JSONObject().put("id", newID()).put("kind", kind).put("fields", new JSONObject())
                .put("urls", new JSONArray()).put("tags", new JSONArray()).put("sourceData", new JSONObject())
                .put("attachments", new JSONArray());
            long order = 0;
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
                item.put("parentID", id(parent).toUpperCase(Locale.ROOT));
                if (effectiveParent(item, latest) == null) throw new IOException("目标目录无效。");
            }
        }
        append(next, history, previous, item, false);
        persist(next);
    }

    public synchronized void delete(String itemID) throws Exception {
        JSONObject next = copy(writable());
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
        JSONObject next = copy(writable());
        Map<String, JSONObject> history = revisions(next);
        JSONObject revision = latest(history).get(requireID(itemID));
        if (revision == null || !revision.getBoolean("deleted")) throw changed();
        append(next, history, revision, revision.getJSONObject("item"), false);
        persist(next);
    }

    public synchronized void move(String itemID, int offset) throws Exception {
        JSONObject next = copy(writable());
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

    public synchronized Changes sync(DavStorage dav) throws Exception { return exchange(dav, true); }

    private Changes exchange(DavStorage dav, boolean push) throws Exception {
        JSONObject before = writable();
        JSONObject remote = decodeState(json(dav.read("space.pbsync")));
        if (remote.getBoolean("retired") || remote.getLong("generation") != before.getLong("generation")
                || !remote.getString("kind").equals(before.getString("kind"))) throw changed();

        Map<String, JSONObject> incoming = revisions(remote);
        Set<String> names = dav.list();
        for (String name : names) {
            if (!name.endsWith(".pbop")) continue;
            JSONObject revision = operation(dav.read(name), name);
            validate(revision, before.getString("kind"));
            add(incoming, revision);
        }
        for (JSONObject revision : incoming.values()) {
            JSONArray attachments = revision.getJSONObject("item").getJSONArray("attachments");
            for (int i = 0; i < attachments.length(); i++) {
                JSONObject attachment = attachments.getJSONObject(i);
                if (!attachment.isNull("remoteSize") && !names.contains(id(attachment.getString("id")) + ".pbatt")) {
                    throw new IOException("远端附件缺失。");
                }
            }
        }
        JSONObject next = copy(before);
        Map<String, JSONObject> combined = revisions(next);
        int oldCount = combined.size();
        for (JSONObject revision : incoming.values()) add(combined, revision);
        validateChain(combined, before.getString("kind"));
        next.put("revisions", new JSONArray(combined.values()));
        int downloaded = combined.size() - oldCount;
        if (downloaded > 0 || knownDigest == null) persist(next);

        int uploaded = 0;
        if (push) {
            List<JSONObject> outgoing = new ArrayList<>();
            for (Map.Entry<String, JSONObject> row : combined.entrySet()) {
                if (!incoming.containsKey(row.getKey())) outgoing.add(row.getValue());
            }
            outgoing.sort(SpaceSession::compare); // 先提交父版本，网络中断后可重试。
            for (JSONObject revision : outgoing) {
                JSONArray attachments = revision.getJSONObject("item").getJSONArray("attachments");
                for (int i = 0; i < attachments.length(); i++) {
                    JSONObject attachment = attachments.getJSONObject(i);
                    if (!attachment.isNull("remoteSize")) validateRemoteAttachment(dav, attachment, names);
                }
                String revisionID = id(revision.getString("id"));
                String name = revisionID + ".pbop";
                JSONObject encrypted = new JSONObject().put("id", revision.getString("id"))
                    .put("spaceID", header.getString("spaceID")).put("keyEpoch", header.getInt("keyEpoch"))
                    .put("sealed", encode(seal(jsonBytes(revision), prefix + "operation:" + revisionID)));
                if (!dav.create(name, jsonBytes(encrypted)) &&
                        !sameRevision(revision, operation(dav.read(name), name))) throw damaged();
                uploaded++;
            }
        }
        return new Changes(downloaded, uploaded);
    }

    private void validateRemoteAttachment(DavStorage dav, JSONObject attachment, Set<String> names) throws Exception {
        String attachmentID = id(attachment.getString("id"));
        String name = attachmentID + ".pbatt";
        if (!names.contains(name)) throw new IOException("附件只存在于来源空间，当前修改已保存在本机。");
        byte[] data = open(key, dav.read(name), prefix + name);
        try {
            if (data.length != attachment.getInt("remoteSize") ||
                    !hex(digest(data)).equals(attachment.getString("digest"))) throw damaged();
        } finally {
            Arrays.fill(data, (byte) 0);
        }
    }

    private JSONObject operation(byte[] data, String name) throws Exception {
        JSONObject object = json(data);
        String revisionID = id(object.getString("id"));
        if (!(revisionID + ".pbop").equals(name) || object.getInt("keyEpoch") != header.getInt("keyEpoch")
                || !id(object.getString("spaceID")).equals(id(header.getString("spaceID")))) throw damaged();
        JSONObject revision = json(open(key, bytes(object, "sealed"), prefix + "operation:" + revisionID));
        if (!id(revision.getString("id")).equals(revisionID)) throw damaged();
        return revision;
    }

    private JSONObject decodeState(JSONObject archive) throws Exception {
        JSONObject remoteHeader = archive.getJSONObject("header");
        if (!equivalent(header, remoteHeader)) throw new IOException("同步位置的保险库标识或密钥已更改。");
        JSONObject decoded = json(open(key, bytes(archive, "sealedState"), prefix + "state"));
        decoded.getString("name");
        if (decoded.getLong("generation") < 1) throw damaged();
        decoded.getBoolean("retired");
        validateChain(revisions(decoded), decoded.getString("kind"));
        return decoded;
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

    private static void add(Map<String, JSONObject> map, JSONObject revision) throws Exception {
        String key = id(revision.getString("id"));
        JSONObject existing = map.putIfAbsent(key, revision);
        if (existing != null && !sameRevision(existing, revision)) throw damaged();
    }

    private static boolean sameRevision(JSONObject first, JSONObject second) throws Exception {
        if (equivalent(first, second)) return true;
        JSONObject projected = copy(second);
        JSONArray left = first.getJSONObject("item").getJSONArray("attachments");
        JSONArray right = projected.getJSONObject("item").getJSONArray("attachments");
        if (left.length() != right.length()) return false;
        for (int i = 0; i < left.length(); i++) {
            JSONObject a = left.getJSONObject(i), b = right.getJSONObject(i);
            if (a.isNull("remoteSize") == b.isNull("remoteSize")) continue;
            int aSize = a.isNull("remoteSize") ? bytes(a, "data").length : a.getInt("remoteSize");
            int bSize = b.isNull("remoteSize") ? bytes(b, "data").length : b.getInt("remoteSize");
            if (aSize != bSize) return false;
            if (a.isNull("remoteSize")) b.remove("remoteSize");
            else b.put("remoteSize", aSize);
            b.put("data", a.getString("data"));
        }
        return equivalent(first, projected);
    }

    private static void validateChain(Map<String, JSONObject> history, String kind) throws Exception {
        if (!kind.equals("bookmarks") && !kind.equals("vault")) throw damaged();
        for (JSONObject revision : history.values()) {
            validate(revision, kind);
            String item = id(revision.getJSONObject("item").getString("id"));
            JSONArray parents = revision.getJSONArray("parents");
            Set<String> seen = new HashSet<>();
            for (int i = 0; i < parents.length(); i++) {
                String parentID = id(parents.getString(i));
                JSONObject parent = history.get(parentID);
                if (!seen.add(parentID) || parent == null || !id(parent.getJSONObject("item").getString("id")).equals(item)
                        || compareTime(parent.getJSONObject("time"), revision.getJSONObject("time")) >= 0) throw damaged();
            }
        }
    }

    private static int compareTime(JSONObject a, JSONObject b) throws Exception {
        int cmp = Long.compare(a.getLong("milliseconds"), b.getLong("milliseconds"));
        return cmp != 0 ? cmp : Long.compare(a.getLong("counter"), b.getLong("counter"));
    }

    private void persist(JSONObject next) throws Exception { persist(next, () -> false); }

    private void persist(JSONObject next, BooleanSupplier cancelled) throws Exception {
        byte[] encrypted = jsonBytes(new JSONObject().put("header", header)
            .put("sealedState", encode(seal(jsonBytes(next), prefix + "state"))));
        if (encrypted.length > MAX_BYTES) throw new IOException("保险库超过本地大小上限。");
        Path lock = file.resolveSibling(file.getFileName() + ".lock");
        try (FileChannel channel = FileChannel.open(lock, StandardOpenOption.CREATE, StandardOpenOption.WRITE);
             FileLock ignored = channel.lock()) {
            if (Files.exists(file) != (knownDigest != null) ||
                (knownDigest != null && !Arrays.equals(knownDigest, digest(readFile(file))))) throw changed();
            Path temporary = Files.createTempFile(file.getParent(), ".pbsync-", ".tmp");
            try {
                Files.write(temporary, encrypted);
                try (FileChannel stream = FileChannel.open(temporary, StandardOpenOption.WRITE)) { stream.force(true); }
                if (cancelled.getAsBoolean()) throw new java.io.InterruptedIOException("任务已取消");
                Files.move(temporary, file, StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
            } finally {
                Files.deleteIfExists(temporary);
            }
            knownDigest = digest(encrypted);
            state = next;
        }
    }

    private JSONObject active() throws IOException {
        if (state == null) throw new IOException("请先解锁。");
        return state;
    }

    private JSONObject writable() throws Exception {
        JSONObject current = active();
        if (current.getBoolean("retired")) throw new IOException("此同步位置已冻结。");
        return current;
    }

    @Override public synchronized void close() {
        Arrays.fill(key, (byte) 0);
        state = null;
    }

    private static String deviceID(Path directory) throws Exception {
        Files.createDirectories(directory);
        Path file = directory.resolve("device-id");
        Path lock = directory.resolve("device-id.lock");
        try (FileChannel channel = FileChannel.open(lock, StandardOpenOption.CREATE, StandardOpenOption.WRITE);
             FileLock ignored = channel.lock()) {
            if (!Files.exists(file)) Files.write(file, newID().getBytes(UTF_8), StandardOpenOption.CREATE_NEW);
            return id(new String(readFile(file), UTF_8)).toUpperCase(Locale.ROOT);
        }
    }

    public static byte[] readFile(Path file) throws IOException {
        try (InputStream stream = Files.newInputStream(file)) { return readLimited(stream, MAX_BYTES); }
    }


    private byte[] seal(byte[] clear, String context) throws Exception {
        try {
            byte[] nonce = new byte[12];
            RANDOM.nextBytes(nonce);
            Cipher cipher = cipher(Cipher.ENCRYPT_MODE, key, nonce, context);
            byte[] body = cipher.doFinal(clear);
            byte[] packed = Arrays.copyOf(nonce, nonce.length + body.length);
            System.arraycopy(body, 0, packed, nonce.length, body.length);
            return packed;
        } finally {
            Arrays.fill(clear, (byte) 0);
        }
    }

    private static byte[] open(byte[] key, byte[] input, String context) throws Exception {
        if (input.length < 28) throw damaged();
        return cipher(Cipher.DECRYPT_MODE, key, Arrays.copyOf(input, 12), context)
            .doFinal(input, 12, input.length - 12);
    }

    private static Cipher cipher(int mode, byte[] key, byte[] nonce, String context) throws Exception {
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(mode, new SecretKeySpec(key, "AES"), new GCMParameterSpec(128, nonce));
        cipher.updateAAD(context.getBytes(UTF_8));
        return cipher;
    }

    private static JSONObject json(byte[] data) throws Exception { return new JSONObject(new String(data, UTF_8)); }
    private static byte[] jsonBytes(JSONObject json) { return json.toString().getBytes(UTF_8); }
    private static String encode(byte[] bytes) { return Base64.getEncoder().encodeToString(bytes); }
    private static String newID() { return UUID.randomUUID().toString().toUpperCase(Locale.ROOT); }
    static boolean isObjectName(String name) {
        return (name.endsWith(".pbop") || name.endsWith(".pbatt")) &&
            UUID_PATTERN.matcher(name.substring(0, name.lastIndexOf('.'))).matches() &&
            name.equals(name.toLowerCase(Locale.ROOT));
    }
}
