package org.gcsa.pbsync.android;

// 最近位置与 WebDAV 登录凭据。保险库正文和主密码始终由当前会话持有。
import android.content.Context;
import android.content.SharedPreferences;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.system.Os;
import android.system.StructStat;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.KeyStore;
import java.util.Arrays;
import java.util.Base64;
import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;
import org.json.JSONArray;

final class VaultLocations {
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
            return child==null || hasVaultSuffix(child) ? value : "";
        }
        return hasVaultSuffix(value) ? value : "";
    }
    /** 本地库名和备份名共用后缀规则，接受其他平台写入的大写后缀。 */
    static boolean hasVaultSuffix(String name) { return name.toLowerCase(java.util.Locale.ROOT).endsWith(".gsync"); }
    static boolean remote(String value) {
        return value.startsWith("https://") || value.startsWith("http://");
    }
    void remember(String value) { preferences.edit().putString("recent", value).apply(); }
    Path directory() { return context.getFilesDir().toPath().resolve("vaults"); }
    private static String filename(String name) throws IOException {
        name = name.trim();
        if (name.isEmpty() || name.startsWith(".") || name.contains("/") || name.contains("\\"))
            throw new IOException("请输入单个保险库文件名。");
        if (!hasVaultSuffix(name)) name += ".gsync";
        return name;
    }
    String newLocation(String tree,String name) throws IOException {
        name=filename(name);
        if (tree!=null) {
            // 目录 URI 是系统授予的持久权限。单独保存单个文件名，重开时重新核对目录身份。
            return Uri.parse(tree).buildUpon().appendQueryParameter("pbsyncLocalName", name).build().toString();
        }
        Files.createDirectories(directory());
        return directory().resolve(name).toString();
    }
    /** 通过授权的文件描述符确认真实文件身份。云端流无法提供 SQLite 的锁和同目录回滚日志。 */
    Path resolve(String value) throws Exception {
        if (!value.startsWith("content://")) {
            Path file = java.nio.file.Paths.get(value).toAbsolutePath().normalize();
            if (!directory().equals(file.getParent()) || !hasVaultSuffix(file.getFileName().toString()))
                throw new IOException("请选择本地 .gsync 保险库文件。");
            return file;
        }
        Uri grantedUri=Uri.parse(value);
        String child=grantedUri.getQueryParameter("pbsyncLocalName");
        if (child!=null) {
            if (!hasVaultSuffix(child)) throw new IOException("请选择 .gsync 保险库文件。");
            child=filename(child);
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
                            throw new IOException("请选择 .gsync 保险库文件。");
                        }
                        Path file=path.resolve(child);
                        if (Files.isSymbolicLink(file)) throw new IOException("保险库路径不能是符号链接。");
                        return file;
                    }
                }
            }
        } catch (IOException unavailable) {
            throw unavailable;
        } catch (Exception unavailable) {
            throw new IOException("该文件位置不支持原地事务读写，请选择可写的本地目录。", unavailable);
        }
        throw new IOException("该文件位置不支持原地事务读写，请选择可写的本地目录。");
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
    private SecretKey key(boolean create) throws Exception {
        KeyStore store = KeyStore.getInstance("AndroidKeyStore");
        store.load(null);
        SecretKey existing = (SecretKey) store.getKey(ALIAS, null);
        if (existing != null) return existing;
        if (!create) throw new IOException("请重新输入 WebDAV 登录信息。");
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        generator.init(new KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
            .setKeySize(256).setBlockModes(KeyProperties.BLOCK_MODE_GCM)
            .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).build());
        return generator.generateKey();
    }
}
