package org.gcsa.pbsync.android;

// 最近位置与 WebDAV 登录凭据。保险库正文和主密码始终由当前会话持有。
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.provider.DocumentsContract;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.system.Os;
import android.system.StructStat;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.security.KeyStore;
import java.util.Arrays;
import java.util.Base64;
import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;
import org.gcsa.pbsync.VaultException;
import org.json.JSONArray;

final class VaultLocations {
    private static final String SUFFIX = ".gsync";
    private static final String ALIAS = "org.gcsa.pbsync.dav.v2";
    private final Context context;
    private final SharedPreferences preferences;

    VaultLocations(Context context) {
        this.context = context;
        preferences = context.getSharedPreferences("vault-locations-v2", Context.MODE_PRIVATE);
    }
    String recent() {
        String value=preferences.getString("recent", "");
        if (remote(value)) return value;
        if (value.startsWith("content://")) {
            // 单文件 URI 可为不含真实文件名的提供方标识，在 resolve 打开授权描述符后验证。
            String child=Uri.parse(value).getQueryParameter("pbsyncLocalName");
            return child==null || isStoredFilename(child) ? value : "";
        }
        return hasVaultSuffix(value) ? value : "";
    }
    /** 本地库名和备份名共用后缀规则，接受其他平台写入的大写后缀。 */
    static boolean hasVaultSuffix(String name) {
        if (name == null || name.length() < SUFFIX.length()) return false;
        // 仅比较文件末尾的 ASCII 扩展名，扫描最近位置时不复制完整 URI 或路径。
        int start = name.length() - SUFFIX.length();
        for (int i = 0; i < SUFFIX.length(); i++) {
            char c = name.charAt(start + i);
            if (c > 127 || Character.toLowerCase(c) != SUFFIX.charAt(i)) return false;
        }
        return true;
    }
    static boolean remote(String value) {
        return value.startsWith("https://") || value.startsWith("http://");
    }

    /** 锁屏只展示库名和来源，不显示应用目录、文件授权标识或服务器查询参数。 */
    record Label(String name, String source, boolean remote) {}

    static Label label(String location) {
        if (remote(location)) {
            Uri uri = Uri.parse(location);
            String host = uri.getHost();
            if (host == null || host.isEmpty()) return new Label("服务器上的保险库", "服务器", true);
            if (uri.getPort() > 0) host += ":" + uri.getPort();
            String directory = uri.getLastPathSegment();
            // 常用服务入口只显示主机名，实际连接和凭据查找仍使用原地址。
            if (directory == null || directory.isEmpty() || directory.equalsIgnoreCase("dav")
                    || directory.equalsIgnoreCase("webdav"))
                return new Label(host, "服务器", true);
            return new Label(directory, "服务器 · " + host, true);
        }
        String file;
        if (location.startsWith("content://")) {
            // 目录授权会记录子文件名；单文件授权可能只有不透明的文档 ID，不能把它当作文件名。
            Uri uri = Uri.parse(location);
            file = uri.getQueryParameter("pbsyncLocalName");
            if (file == null) {
                String segment = uri.getLastPathSegment();
                if (segment != null) file = segment.substring(Math.max(segment.lastIndexOf('/'), segment.lastIndexOf(':')) + 1);
            }
        } else {
            file = new java.io.File(location).getName();
        }
        String name = hasVaultSuffix(file) ? file.substring(0, file.length() - SUFFIX.length()) : "";
        return new Label(name.trim().isEmpty() ? "已选文件" : name, "本地保险库", false);
    }

    /** 只在解锁后的同步页展示路径，不把授权查询参数当作文件名。 */
    String display(String location) {
        if (location.startsWith(directory().toString() + "/"))
            return "应用内 / " + new java.io.File(location).getName();
        if (remote(location)) return location;
        Uri uri = Uri.parse(location);
        String name = uri.getQueryParameter("pbsyncLocalName");
        if (name != null && DocumentsContract.isTreeUri(uri))
            return DocumentsContract.getTreeDocumentId(uri) + "/" + name;
        return Uri.decode(location);
    }

    void remember(String value) { preferences.edit().putString("recent", value).apply(); }

    /** 与记住新位置同在主线程执行。临时改选的文件失效时，不影响上次成功打开的库或登录信息。 */
    void forgetIfRecent(String location) {
        if (location.equals(preferences.getString("recent", null))) {
            preferences.edit().remove("recent").apply();
        }
    }

    /** 仅在后台核对本地文件。无法判断是否存在时保留记录，避免把授权失效或存储临时离线当作删除。 */
    boolean missing(String location) {
        if (location.isEmpty() || remote(location)) return false;
        try {
            if (location.startsWith("content://")) {
                Uri uri = Uri.parse(location);
                if (uri.getQueryParameter("pbsyncLocalName") == null) return missingDocument(uri);
                if (usesDocuments(location)) {
                    try (VaultDocument doc = new VaultDocument(context, location)) { return !doc.exists(); }
                }
            }
            // 目录授权先由 resolve 核对目录身份。仅检查文件本身，不能以符号链接的目标不存在为由清理。
            Path file = resolve(location);
            return Files.notExists(file, LinkOption.NOFOLLOW_LINKS);
        } catch (Exception unavailable) {
            return false;
        }
    }

    /** 单文件授权只查元数据，不能用读写方式探测并意外创建空文件。只有完整且为空的查询能确认缺失。 */
    private boolean missingDocument(Uri uri) {
        if (context.checkUriPermission(uri, Process.myPid(), Process.myUid(),
                Intent.FLAG_GRANT_READ_URI_PERMISSION) != PackageManager.PERMISSION_GRANTED) return false;
        String[] columns = {DocumentsContract.Document.COLUMN_DOCUMENT_ID};
        try (var cursor = context.getContentResolver().query(uri, columns, null, null, null)) {
            if (cursor == null || cursor.moveToFirst()) return false;
            var extras = cursor.getExtras();
            return !extras.getBoolean(DocumentsContract.EXTRA_LOADING)
                && !extras.containsKey(DocumentsContract.EXTRA_ERROR);
        }
    }

    /** 仅用于查找并打开旧版的应用内保险库。 */
    Path directory() { return context.getFilesDir().toPath().resolve("vaults"); }
    /** 新建时允许省略后缀和首尾空格。先检查原始文本，避免 trim 或 URI 编码静默改名。 */
    static String filename(String name) throws IOException {
        if (name == null) throw new VaultException("请输入文件名。");
        for (int i = 0; i < name.length();) {
            int code = name.codePointAt(i);
            if (Character.isISOControl(code) || (code >= 0xd800 && code <= 0xdfff))
                throw new VaultException("保险库文件名含无效字符。");
            i += Character.charCount(code);
        }
        name = name.trim();
        if (name.isEmpty() || name.startsWith(".") || name.contains("/") || name.contains("\\"))
            throw new VaultException("请输入文件名，不要填写路径。");
        if (!hasVaultSuffix(name)) name += SUFFIX;
        if (name.getBytes(StandardCharsets.UTF_8).length > 255) throw new VaultException("保险库文件名过长。");
        return name;
    }

    /** 重新打开目录授权时只接受原样回读的子文件名，不能把已选的文件改成同目录下的另一个文件。 */
    static boolean isStoredFilename(String name) {
        if (!hasVaultSuffix(name)) return false;
        try { return name.equals(filename(name)); }
        catch (IOException invalid) { return false; }
    }
    /** 新建、备份和恢复必须指定系统目录，缺少目标时禁止回退到应用目录。 */
    String newLocation(Uri tree, String name) throws IOException {
        if (tree == null || !"content".equals(tree.getScheme()) || !DocumentsContract.isTreeUri(tree)
                || tree.getQueryParameter("pbsyncLocalName") != null)
            throw new VaultException("请选择本机上的文件夹。");
        // 单独记录文件名，重开时由 resolve 通过授权核对目录身份。
        return tree.buildUpon().appendQueryParameter("pbsyncLocalName", filename(name)).build().toString();
    }
    /** 本机系统文件提供方通过目录授权写入，不把文档 URI 转成未授权的共享路径。 */
    static boolean usesDocuments(String location) {
        Uri uri = Uri.parse(location);
        return "com.android.externalstorage.documents".equals(uri.getAuthority())
            && DocumentsContract.isTreeUri(uri) && uri.getQueryParameter("pbsyncLocalName") != null;
    }

    /** 目录只保留授权引用。工作文件完成首次发布后才交由数据库连接负责清理。 */
    SqlVault open(String value, char[] password, byte[] key, boolean create) throws Exception {
        if (!usesDocuments(value)) {
            Path path = resolve(value);
            if (create) return SqlVault.create(context, path, password);
            return key == null ? SqlVault.unlock(path, password) : SqlVault.open(path, null, key);
        }
        VaultDocument doc = new VaultDocument(context, value);
        try {
            if (create) {
                if (doc.exists()) throw new VaultException("同名保险库已经存在。");
                SqlVault initial = SqlVault.create(context, doc.file, password);
                try {
                    doc.publish();
                    initial.useDocument(doc);
                    return initial;
                } catch (Exception error) { initial.close(); throw error; }
            }
            doc.load();
            SqlVault local = key == null ? SqlVault.unlock(doc.file, password) : SqlVault.open(doc.file, null, key);
            local.useDocument(doc);
            return local;
        } catch (Exception failure) {
            doc.close();
            throw failure;
        }
    }

    boolean exists(String target) throws Exception {
        if (!usesDocuments(target)) return Files.exists(resolve(target));
        try (VaultDocument doc = new VaultDocument(context, target)) { return doc.exists(); }
    }

    /** 备份可显式确认替换，恢复仅允许新文件。禁止覆盖本次打开的原件。 */
    void backup(org.gcsa.pbsync.RevisionBackend source, String target, char[] password, boolean replace) throws Exception {
        if (!usesDocuments(target)) {
            SqlVault.backup(context, source, resolve(target), password, replace);
            return;
        }
        try (VaultDocument doc = new VaultDocument(context, target)) {
            if (source instanceof SqlVault local && doc.identity().equalsIgnoreCase(local.bindingLocation()))
                throw new VaultException("请选择其他文件，避免覆盖当前保险库。");
            if (replace) doc.load();
            SqlVault.backup(context, source, doc.file, password, replace);
            doc.publish();
        }
    }

    /** 通过授权的文件描述符确认真实文件身份。云端流无法提供 SQLite 的锁和同目录回滚日志。 */
    Path resolve(String value) throws Exception {
        if (!value.startsWith("content://")) {
            Path file = java.nio.file.Paths.get(value).toAbsolutePath().normalize();
            if (!directory().equals(file.getParent()) || !hasVaultSuffix(file.getFileName().toString()))
                throw new VaultException("请选择本地 .gsync 保险库文件。");
            return file;
        }
        Uri grantedUri=Uri.parse(value);
        String child=grantedUri.getQueryParameter("pbsyncLocalName");
        if (child!=null) {
            if (!isStoredFilename(child)) throw new VaultException("请选择 .gsync 保险库文件。");
            Uri tree=grantedUri.buildUpon().clearQuery().build();
            grantedUri=DocumentsContract.buildDocumentUriUsingTree(tree,DocumentsContract.getTreeDocumentId(tree));
        }
        try (ParcelFileDescriptor fd = context.getContentResolver().openFileDescriptor(grantedUri, child==null?"rw":"r")) {
            if (fd != null) {
                Path path = java.nio.file.Paths.get(Os.readlink("/proc/self/fd/" + fd.getFd()));
                boolean usable = child==null ? Files.isRegularFile(path) && Files.isWritable(path.getParent()) : Files.isDirectory(path);
                if (usable && Files.isWritable(path)) {
                    StructStat granted = Os.fstat(fd.getFileDescriptor());
                    StructStat named = Os.stat(path.toString());
                    if (granted.st_dev == named.st_dev && granted.st_ino == named.st_ino) {
                        if (child==null) {
                            if (hasVaultSuffix(path.getFileName().toString())) return path;
                            throw new VaultException("请选择 .gsync 保险库文件。");
                        }
                        Path file=path.resolve(child);
                        if (Files.isSymbolicLink(file)) throw new VaultException("请直接选择原保险库文件，不能使用快捷方式。");
                        return file;
                    }
                }
            }
        } catch (IOException unavailable) {
            throw unavailable;
        } catch (Exception unavailable) {
            throw new VaultException("无法在这里安全保存改动，请选择本机上可以写入的文件夹。", unavailable);
        }
        throw new VaultException("无法在这里安全保存改动，请选择本机上可以写入的文件夹。");
    }
    /** 仅使用当前地址对应的登录材料，地址作为 GCM 附加认证数据阻止跨服务器复用。 */
    boolean hasLogin(String url) { return url.equals(preferences.getString("server", null)); }
    String[] login(String url) throws Exception {
        if (!hasLogin(url)) return new String[]{"", ""};
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.DECRYPT_MODE, key(false), new GCMParameterSpec(128, unpack("iv")));
        cipher.updateAAD(url.getBytes(StandardCharsets.UTF_8));
        byte[] plain = cipher.doFinal(unpack("login"));
        try {
            JSONArray pair = new JSONArray(new String(plain, StandardCharsets.UTF_8));
            return new String[]{pair.getString(0), pair.getString(1)};
        } finally { Arrays.fill(plain, (byte) 0); }
    }
    void storeLogin(String url, String username, char[] password, boolean remember) throws Exception {
        if (!remember) {
            preferences.edit().remove("server").remove("iv").remove("login").apply();
            return;
        }
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.ENCRYPT_MODE, key(true));
        cipher.updateAAD(url.getBytes(StandardCharsets.UTF_8));
        byte[] plain = new JSONArray().put(username).put(new String(password)).toString().getBytes(StandardCharsets.UTF_8);
        try {
            preferences.edit().putString("server", url)
                .putString("iv", Base64.getEncoder().encodeToString(cipher.getIV()))
                .putString("login", Base64.getEncoder().encodeToString(cipher.doFinal(plain))).apply();
        } finally { Arrays.fill(plain, (byte) 0); }
    }
    private byte[] unpack(String field) { return Base64.getDecoder().decode(preferences.getString(field, "")); }
    /** 直连与双向同步共享本机密钥，分别使用地址和文件作用域作为认证数据。 */
    SecretKey key(boolean create) throws Exception {
        KeyStore store = KeyStore.getInstance("AndroidKeyStore");
        store.load(null);
        SecretKey existing = (SecretKey) store.getKey(ALIAS, null);
        if (existing != null) return existing;
        if (!create) throw new VaultException("请重新输入服务器用户名和密码。");
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        generator.init(new KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
            .setKeySize(256).setBlockModes(KeyProperties.BLOCK_MODE_GCM)
            .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).build());
        return generator.generateKey();
    }
}
