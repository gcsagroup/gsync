package org.gcsa.pbsync;

import org.json.JSONArray;
import org.json.JSONObject;
import java.util.*;

/** 单轮本地与 WebDAV 双向交换。沿用桌面端修订顺序，绝不按文件时间或两个库的代次比较新旧。 */
public final class VaultExchange {
    /** 一个条目的空间及当前修订，不能把同一条目移到另一类空间。 */
    public record Head(boolean books, String revision) {}

    /** 本地存储需提供独立历史快照，并在一个事务中检查代次、追加修订、切换获胜指针。 */
    public interface Local extends RevisionBackend {
        Map<String, Head> syncHeads() throws Exception;
        List<JSONObject> itemHistory(String id) throws Exception;
        void importChanges(long base, List<JSONObject> missing, Map<String, Head> winners) throws Exception;
    }

    private final Local local;
    private final RemoteVault peer;
    private final Map<String, String> refs = new HashMap<>();
    private final List<JSONObject> missing = new ArrayList<>();
    private final Map<String, Head> winners = new HashMap<>();
    private final JSONArray bookmarks = new JSONArray(), passwords = new JSONArray();

    private VaultExchange(Local local, RemoteVault peer) {
        this.local = local;
        this.peer = peer;
    }

    /** 仅交换同一保险库的历史。并发变化、未知回执或锁定中断时，下一轮从两边当前指针重新计算。 */
    public static boolean synchronize(Local local, RemoteVault remote, long remoteBase) throws Exception {
        if (!local.identity().equals(remote.identity())) throw new VaultException("这个文件夹里是另一个保险库。");
        return new VaultExchange(local, remote).run(remoteBase);
    }

    private boolean run(long base) throws Exception {
        long version = local.generation();
        Map<String, Head> heads = local.syncHeads();
        Set<String> seen = new HashSet<>();
        for (boolean books : new boolean[]{true, false}) {
            for (JSONObject index : peer.indexAtRoot(books)) {
                String id = index.getString("id");
                Head head = heads.get(id);
                if (!seen.add(id) || (head != null && head.books != books)) throw inconsistent();
                String current = index.getString("revision");
                if (head != null && current.equals(head.revision) && index.getJSONArray("branches").length() == 0) continue;
                Map<String, JSONObject> remote = new HashMap<>();
                peer.visitItem(books, index, (space, winner, row) -> {
                    if (winner && !current.equals(row.getString("id"))) throw inconsistent();
                    add(remote, row, id, books);
                });
                compare(books, id, head, current, remote);
            }
        }
        for (var entry : heads.entrySet()) {
            if (seen.contains(entry.getKey())) continue;
            Head head = entry.getValue();
            compare(head.books, entry.getKey(), head, null, Collections.emptyMap());
        }
        if (local.generation() != version) throw new VaultException("本地有新改动，将重新同步。");
        // 两个空间分别按精确代次条件提交。部分提交后仅由下一轮修订去重恢复，不回滚另一端。
        if (bookmarks.length() > 0) peer.publishSync(true, base++, bookmarks);
        if (passwords.length() > 0) peer.publishSync(false, base++, passwords);
        if (peer.generation() != base) throw new VaultException("服务器上有新改动，将重新同步。");
        local.importChanges(version, missing, winners);
        return !winners.isEmpty();
    }

    private static VaultException inconsistent() {
        return new VaultException("两边的历史记录不一致，已停止本次同步。");
    }

    private static void add(Map<String, JSONObject> history, JSONObject row, String id, boolean books) throws Exception {
        SpaceSession.validate(row, books ? "bookmarks" : "vault");
        if (!id.equals(row.getJSONObject("item").getString("id")) ||
                history.put(row.getString("id"), row) != null) throw inconsistent();
    }

    private static void checkParents(Map<String, JSONObject> history) throws Exception {
        for (JSONObject row : history.values()) {
            JSONArray parents = row.getJSONArray("parents");
            Set<String> seen = parents.length() > 1 ? new HashSet<>() : null;
            for (int i = 0; i < parents.length(); i++) {
                String id = parents.getString(i);
                if (seen != null && !seen.add(id)) throw inconsistent();
                JSONObject parent = history.get(id);
                if (parent == null || SpaceSession.compare(parent, row) >= 0) throw inconsistent();
            }
        }
    }

    /** 首次发布与日常交换共用单条历史校验。先收齐本条修订，再核对父链，允许 SQL 无序返回。 */
    static Map<String, JSONObject> localHistory(String id, boolean books, Head head,
                                                List<JSONObject> rows) throws Exception {
        Map<String, JSONObject> history = new LinkedHashMap<>();
        for (JSONObject row : rows) add(history, row, id, books);
        if (head != null && (head.books != books || !history.containsKey(head.revision))) throw inconsistent();
        checkParents(history);
        return history;
    }

    private void compare(boolean books, String id, Head head, String current,
                         Map<String, JSONObject> remote) throws Exception {
        Map<String, JSONObject> here = localHistory(id, books, head, local.itemHistory(id));
        JSONObject winner = current == null ? null : remote.get(current);
        if (current != null && winner == null) throw inconsistent();
        checkParents(remote);
        for (var entry : remote.entrySet()) {
            JSONObject row = entry.getValue(), existing = here.get(entry.getKey());
            if (existing == null) continue;
            // 同一修订的块在远端是密文对象名，在本地是摘要。比较前只规范化引用，不能忽略内容差异。
            normalize(existing, false);
            normalize(row, true);
            if (!Arrays.equals(VaultWire.encode(existing), VaultWire.encode(row))) throw inconsistent();
        }
        for (var entry : remote.entrySet()) {
            if (here.containsKey(entry.getKey())) continue;
            transfer(entry.getValue(), false);
            missing.add(entry.getValue());
        }
        here.keySet().removeAll(remote.keySet());
        List<JSONObject> outgoing = new ArrayList<>(here.values());
        outgoing.sort(SpaceSession::compare);
        for (JSONObject row : outgoing) {
            transfer(row, true);
            (books ? bookmarks : passwords).put(row);
            if (winner == null || SpaceSession.compare(winner, row) < 0) winner = row;
        }
        if (winner == null) throw inconsistent();
        String revision = winner.getString("id");
        if (head == null || !head.revision.equals(revision)) winners.put(id, new Head(books, revision));
    }

    private void normalize(JSONObject row, boolean remote) throws Exception {
        JSONArray parts = row.getJSONObject("item").getJSONArray("attachments");
        for (int i = 0; i < parts.length(); i++) {
            JSONArray chunks = parts.getJSONObject(i).getJSONArray("chunks");
            for (int j = 0; j < chunks.length(); j++) {
                JSONObject chunk = chunks.getJSONObject(j);
                String digest = chunk.getString("digest");
                if (remote) refs.put(digest, chunk.getString("ref"));
                chunk.put("ref", digest);
            }
        }
    }

    // 先验证整件附件再写入不可变块；失败时没有新索引引用这些块，下一轮可按摘要复用。
    private void transfer(JSONObject row, boolean upload) throws Exception {
        JSONArray parts = row.getJSONObject("item").getJSONArray("attachments");
        for (int i = 0; i < parts.length(); i++) {
            JSONObject part = parts.getJSONObject(i);
            byte[] data = AttachmentBlocks.read(upload ? local : peer, part);
            try {
                int offset = 0;
                JSONArray chunks = part.getJSONArray("chunks");
                for (int j = 0; j < chunks.length(); j++) {
                    JSONObject chunk = chunks.getJSONObject(j);
                    String digest = chunk.getString("digest");
                    int end = offset + chunk.getInt("size");
                    if (!upload || !refs.containsKey(digest)) {
                        byte[] block = Arrays.copyOfRange(data, offset, end);
                        try {
                            if (upload) refs.put(digest, peer.putChunk(digest, block));
                            else {
                                local.putChunk(digest, block);
                                refs.put(digest, chunk.getString("ref"));
                            }
                        } finally { Arrays.fill(block, (byte)0); }
                    }
                    chunk.put("ref", upload ? refs.get(digest) : digest);
                    offset = end;
                }
            } finally { Arrays.fill(data, (byte)0); }
        }
    }
}
