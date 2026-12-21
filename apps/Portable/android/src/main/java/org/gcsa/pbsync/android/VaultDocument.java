package org.gcsa.pbsync.android;

import android.content.ContentResolver;
import android.content.Context;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import java.io.*;
import java.nio.file.*;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.UUID;
import org.gcsa.pbsync.VaultException;

/** Android 分区存储的本地文档适配。SQLCipher 临时工作文件始终加密，正式文件只发布到用户授权目录。 */
final class VaultDocument implements AutoCloseable {
    private final ContentResolver resolver;
    private final Uri tree, parent;
    private final String name;
    final Path file;
    private byte[] baseline;
    private boolean failed;
    private int users = 1;

    /** 已选单文件必须能匹配此前授予的父目录。不能靠文件名猜测另一个提供方的授权。 */
    static String withTree(Context context, Uri file) {
        if (!"com.android.externalstorage.documents".equals(file.getAuthority()) ||
                !DocumentsContract.isDocumentUri(context, file)) return file.toString();
        String id = DocumentsContract.getDocumentId(file);
        int slash = id.lastIndexOf('/');
        if (slash < 0) return file.toString();
        for (var grant : context.getContentResolver().getPersistedUriPermissions()) {
            Uri tree = grant.getUri();
            if (grant.isReadPermission() && grant.isWritePermission() && file.getAuthority().equals(tree.getAuthority())
                    && DocumentsContract.isTreeUri(tree) && id.substring(0, slash).equals(DocumentsContract.getTreeDocumentId(tree)))
                return tree.buildUpon().appendQueryParameter("pbsyncLocalName", id.substring(slash + 1)).build().toString();
        }
        return file.toString();
    }

    VaultDocument(Context app, String location) throws Exception {
        Uri uri = Uri.parse(location);
        name = uri.getQueryParameter("pbsyncLocalName");
        if (!"com.android.externalstorage.documents".equals(uri.getAuthority()) || !DocumentsContract.isTreeUri(uri)
                || name == null || !VaultLocations.hasVaultSuffix(name) || !name.equals(VaultLocations.filename(name)))
            throw new VaultException("请选择本机上的文件夹，并允许读写。");
        resolver = app.getContentResolver();
        tree = uri.buildUpon().clearQuery().build();
        parent = DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree));
        file = Files.createTempDirectory(app.getCacheDir().toPath(), "vault-work-").resolve(name);
    }

    String identity() { return parent.toString() + "/" + name; }

    /** 查询完整目录，拒绝把提供方尚在加载、同名歧义或遗留事务日志当成空目录。 */
    private Uri find(String wanted) throws Exception {
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree));
        Uri result = null;
        try (var cursor = resolver.query(children, new String[]{Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME},
                null, null, null)) {
            if (cursor == null || cursor.getExtras().getBoolean(DocumentsContract.EXTRA_LOADING)
                    || cursor.getExtras().containsKey(DocumentsContract.EXTRA_ERROR)) throw new IOException();
            while (cursor.moveToNext()) {
                String entry = cursor.getString(1);
                if ((name + "-journal").equals(entry) || (name + "-wal").equals(entry))
                    throw new VaultException("上次保存未完成，请先在原设备上关闭并重新打开保险库。");
                if (!wanted.equalsIgnoreCase(entry)) continue;
                if (result != null || !wanted.equals(entry)) throw new VaultException("有同名或仅大小写不同的文件，请先重命名。");
                result = DocumentsContract.buildDocumentUriUsingTree(tree, cursor.getString(0));
            }
        }
        return result;
    }

    boolean exists() throws Exception { return find(name) != null; }

    private byte[] fingerprint(Uri document, OutputStream copy) throws Exception {
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        try (InputStream in = resolver.openInputStream(document)) {
            if (in == null) throw new IOException();
            byte[] buffer = new byte[65536];
            for (int n; (n = in.read(buffer)) != -1;) {
                digest.update(buffer, 0, n);
                if (copy != null) copy.write(buffer, 0, n);
            }
        }
        return digest.digest();
    }

    void load() throws Exception {
        Uri current = find(name);
        if (current == null) throw new VaultException("未找到所选保险库。");
        try (OutputStream out = Files.newOutputStream(file, StandardOpenOption.CREATE_NEW)) {
            baseline = fingerprint(current, out);
        }
    }

    /** 工作副本曾写回失败，或用户在外部替换了文件时，不允许继续向服务器发布缓存里的版本。 */
    synchronized void checkSource() throws Exception {
        check();
        Uri current = find(name);
        if (current == null || !Arrays.equals(baseline, fingerprint(current, null)))
            throw new VaultException("原文件已被移动或修改，请重新打开。");
    }

    private Uri rename(Uri original, String target) throws Exception {
        Uri renamed = DocumentsContract.renameDocument(resolver, original, target);
        if (renamed == null) throw new IOException("文档改名失败");
        return renamed;
    }

    /** 先完整写入、落盘并回读新密文。旧文件在新文件就位前保留，发布失败则尝试还原原名。 */
    synchronized void publish() throws Exception {
        check();
        Uri temp = null, previous = null;
        String token = "Gsync-" + UUID.randomUUID();
        try {
            Uri current = find(name);
            if (baseline == null && current != null) throw new VaultException("同名保险库已经存在。");
            temp = DocumentsContract.createDocument(resolver, parent, "application/octet-stream", token + ".tmp");
            if (temp == null) throw new IOException();
            MessageDigest digest = MessageDigest.getInstance("SHA-256");
            var fd = resolver.openFileDescriptor(temp, "wt");
            if (fd == null) throw new IOException();
            try (var out = new android.os.ParcelFileDescriptor.AutoCloseOutputStream(fd);
                 InputStream in = Files.newInputStream(file)) {
                byte[] buffer = new byte[65536];
                for (int n; (n = in.read(buffer)) != -1;) {
                    digest.update(buffer, 0, n);
                    out.write(buffer, 0, n);
                }
                out.getFD().sync();
            }
            byte[] next = digest.digest();
            if (!Arrays.equals(next, fingerprint(temp, null))) throw new VaultException("无法确认文件已完整保存，原文件已保留。");
            if (baseline != null) {
                if (current == null || !Arrays.equals(baseline, fingerprint(current, null)))
                    throw new VaultException("原文件已被移动或修改，请重新打开。");
                previous = rename(current, token + ".previous.gsync");
            }
            if (find(name) != null) throw new VaultException("同名保险库已经存在。");
            Uri published = rename(temp, name);
            temp = null;
            if (!published.equals(find(name))) throw new VaultException("文件名发生冲突，请检查目录中的副本。");
            byte[] original = baseline;
            baseline = next;
            if (previous != null) {
                // 文档提供方可能在两次改名之间允许其他应用写入。旧副本发生变化时保留两份供核对。
                if (!Arrays.equals(original, fingerprint(previous, null)))
                    throw new VaultException("原文件同时被修改，请核对目录中的 .previous.gsync 副本。");
                if (!DocumentsContract.deleteDocument(resolver, previous))
                    throw new VaultException("新文件已保存，目录中还保留着 .previous.gsync 副本。");
            }
        } catch (Exception error) {
            failed = true;
            if (previous != null) {
                try { if (find(name) == null) rename(previous, name); }
                catch (Exception rollback) { error.addSuppressed(rollback); }
            }
            if (error instanceof VaultException known) throw known;
            throw new VaultException("保存未确认，请检查目录中的原文件和 .previous.gsync 副本。", error);
        } finally {
            if (temp != null) {
                try { DocumentsContract.deleteDocument(resolver, temp); }
                catch (Exception ignored) { /* 只清理本次未发布的随机临时文件，不触碰原件。 */ }
            }
        }
    }

    synchronized void check() throws VaultException {
        if (failed || users == 0) throw new VaultException("文件已变化或未保存，请重新打开保险库。");
    }

    synchronized void retain() throws VaultException { check(); users++; }

    /** 编辑与同步的连接都释放后清理工作文件。异常退出留下的缓存绝不作为下次打开的来源。 */
    @Override public synchronized void close() {
        if (--users != 0) return;
        try {
            for (String suffix : new String[]{"-journal", "-wal", "-shm", ""})
                Files.deleteIfExists(file.resolveSibling(name + suffix));
            Files.deleteIfExists(file.getParent());
        } catch (IOException ignored) { /* 已加密的缓存仍由系统回收。 */ }
    }
}
