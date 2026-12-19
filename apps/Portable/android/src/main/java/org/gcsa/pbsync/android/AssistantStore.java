package org.gcsa.pbsync.android;

import android.content.Context;
import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import org.json.JSONArray;

import java.security.KeyStore;
import java.util.Arrays;
import java.util.Base64;
import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

import static java.nio.charset.StandardCharsets.UTF_8;
import static org.gcsa.pbsync.android.AssistantApi.*;

/** 本机模型配置按保险库位置隔离，只在后台队列使用。不向库文件、备份或远端写入服务密钥。 */
final class AssistantStore {
    private static final String ALIAS = "org.gcsa.pbsync.assistant.v1";
    private final SharedPreferences preferences;
    private final String slot;

    /** 即使同一位置换成另一个库，也不能继承前一个库的密钥和模型。 */
    static String slot(String location, String identity) {
        return okio.ByteString.encodeUtf8(identity + "\n" + location).sha256().hex();
    }

    AssistantStore(Context context, String location, String identity) {
        preferences = context.getSharedPreferences("assistant-models", Context.MODE_PRIVATE);
        slot = slot(location, identity);
    }

    /** 配置整体加密，地址与密钥不可单独替换；位置摘要作为附加认证数据。 */
    Config load() throws Exception {
        String stored = preferences.getString(slot, null);
        if (stored == null) return null;
        byte[] data = Base64.getDecoder().decode(stored);
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.DECRYPT_MODE, key(false), new GCMParameterSpec(128, data, 0, 12));
        cipher.updateAAD(slot.getBytes(UTF_8));
        byte[] plain = cipher.doFinal(data, 12, data.length - 12);
        try {
            JSONArray fields = new JSONArray(new String(plain, UTF_8));
            return new Config(Provider.valueOf(fields.getString(0)), fields.getString(1),
                fields.getString(2), fields.getString(3));
        } finally { Arrays.fill(plain, (byte)0); }
    }

    void save(Config config) throws Exception {
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.ENCRYPT_MODE, key(true));
        cipher.updateAAD(slot.getBytes(UTF_8));
        byte[] plain = new JSONArray().put(config.provider().name()).put(config.address())
            .put(config.key()).put(config.model()).toString().getBytes(UTF_8);
        try {
            byte[] encrypted = cipher.doFinal(plain);
            byte[] record = Arrays.copyOf(cipher.getIV(), 12 + encrypted.length);
            System.arraycopy(encrypted, 0, record, 12, encrypted.length);
            if (!preferences.edit().putString(slot, Base64.getEncoder().encodeToString(record)).commit())
                throw new java.io.IOException("无法保存模型设置");
        } finally { Arrays.fill(plain, (byte)0); }
    }

    private SecretKey key(boolean create) throws Exception {
        KeyStore store = KeyStore.getInstance("AndroidKeyStore");
        store.load(null);
        SecretKey existing = (SecretKey)store.getKey(ALIAS, null);
        if (existing != null) return existing;
        if (!create) throw new java.io.IOException("请重新配置模型");
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        generator.init(new KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
            .setKeySize(256).setBlockModes(KeyProperties.BLOCK_MODE_GCM)
            .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).build());
        return generator.generateKey();
    }
}
