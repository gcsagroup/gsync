package org.gcsa.pbsync.android;

import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.UUID;
import org.gcsa.pbsync.AttachmentBlocks;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.VaultException;
import org.gcsa.pbsync.VaultWire;
import org.json.JSONArray;
import org.json.JSONObject;

/** 新账号只暂存所选文档的引用和摘要。文件正文不随草稿保留，保存前检查是否被修改或撤权。 */
record NewAccountDraft(String title, String url, String username, String password, String notes,
                       int scroll, List<File> files) {
    @Override public String toString() { return "NewAccountDraft"; }

    /** 同名文件分别分配临时 ID。缩略图、预览和保存均只按选择时得到的内容读取。 */
    record File(SpaceSession.Attachment card, Uri uri, byte[] digest) {
        static File pick(ContentResolver resolver, Uri uri) throws Exception {
            if (uri == null || !ContentResolver.SCHEME_CONTENT.equals(uri.getScheme()))
                throw new VaultException("请选择系统文件提供方中的文件。");
            String name = "附件";
            try (Cursor meta = resolver.query(uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
                if (meta != null && meta.moveToFirst() && !meta.isNull(0)) name = meta.getString(0);
            }
            if (name.isEmpty() || name.getBytes(StandardCharsets.UTF_8).length > 1024)
                throw new VaultException("附件名称无效或过长，请重新选择。");
            return inspect(name, uri, resolver.openInputStream(uri));
        }

        /** 接管选择器返回的流。提供方的大小可能过期，只按实际字节计数，首次选择不分配整份正文。 */
        static File inspect(String name, Uri uri, InputStream input) throws Exception {
            try (input) {
                if (input == null) throw new VaultException("无法读取附件，请重新选择。");
                MessageDigest hash = MessageDigest.getInstance("SHA-256");
                byte[] buffer = new byte[16 * 1024];
                int size = 0;
                try {
                    while (true) {
                        int remaining = AttachmentBlocks.MAX - size;
                        int count = input.read(buffer, 0, Math.min(buffer.length, remaining + 1));
                        if (count == -1) break;
                        if (count <= 0) throw new VaultException("无法继续读取文件。");
                        if (count > remaining) throw new VaultException("文件超过大小上限。");
                        hash.update(buffer, 0, count);
                        size += count;
                    }
                    var card = new SpaceSession.Attachment(UUID.randomUUID().toString(), name, size);
                    return new File(card, uri, hash.digest());
                } finally { Arrays.fill(buffer, (byte) 0); }
            }
        }

        /** 按选择时的大小直接读到最终数组。短读、变长、同长替换及关闭失败都不能交付或保留正文。 */
        byte[] verified(InputStream input) throws Exception {
            byte[] bytes = null;
            boolean delivered = false;
            try {
                try (input) {
                    if (input == null || card.size() < 0 || card.size() > AttachmentBlocks.MAX)
                        throw new VaultException("无法读取附件，请重新选择。");
                    bytes = new byte[(int) card.size()];
                    int offset = 0;
                    while (offset < bytes.length) {
                        int count = input.read(bytes, offset, bytes.length - offset);
                        if (count <= 0) break;
                        offset += count;
                    }
                    if (offset != bytes.length || input.read() != -1 ||
                            !MessageDigest.isEqual(digest, MessageDigest.getInstance("SHA-256").digest(bytes)))
                        throw new VaultException("附件内容已变化，请移除后重新选择。");
                }
                delivered = true;
                return bytes;
            } finally {
                if (!delivered && bytes != null) Arrays.fill(bytes, (byte) 0);
            }
        }

        /** 只使用系统选择器授予的临时访问权，缓冲区交给解码器或写入端负责清空。 */
        SpaceSession.AttachmentSource source(ContentResolver resolver) {
            return () -> verified(resolver.openInputStream(uri));
        }
    }

    /** 只在工作线程读取选择结果。同一批有任意文件失败时保留选择前的原草稿。 */
    NewAccountDraft adding(ContentResolver resolver, List<Uri> selected) throws Exception {
        if (selected.isEmpty()) return this;
        if (files.size() + selected.size() > 100) throw new VaultException("每个账号最多添加 100 个附件。");
        List<File> updated = new ArrayList<>(files);
        for (Uri uri : selected) updated.add(File.pick(resolver, uri));
        return new NewAccountDraft(title, url, username, password, notes, scroll, updated);
    }

    /** 仅用于系统选择器往返的内存密封，不能将序列化结果写入实例状态或文件。 */
    byte[] encode() throws Exception {
        JSONArray items = new JSONArray();
        for (File file : files) {
            items.put(new JSONObject().put("id", file.card.id()).put("name", file.card.name())
                .put("size", file.card.size()).put("uri", file.uri.toString()).put("digest", file.digest));
        }
        return VaultWire.encode(new JSONObject().put("title", title).put("url", url).put("username", username)
            .put("password", password).put("notes", notes).put("scroll", scroll).put("files", items));
    }

    /** 调用者必须先校验原库和密文完整性，再恢复字段及临时授权引用。 */
    static NewAccountDraft decode(byte[] bytes) throws Exception {
        JSONObject data = (JSONObject) VaultWire.decode(bytes);
        JSONArray items = data.getJSONArray("files");
        List<File> files = new ArrayList<>();
        for (int i = 0; i < items.length(); i++) {
            JSONObject item = items.getJSONObject(i);
            var card = new SpaceSession.Attachment(item.getString("id"), item.getString("name"), item.getLong("size"));
            files.add(new File(card, Uri.parse(item.getString("uri")), (byte[]) item.get("digest")));
        }
        return new NewAccountDraft(data.getString("title"), data.getString("url"), data.getString("username"),
            data.getString("password"), data.getString("notes"), data.getInt("scroll"), files);
    }
}
