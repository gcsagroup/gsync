package org.gcsa.pbsync.android;

import static java.nio.charset.StandardCharsets.UTF_8;

import android.content.Context;
import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;
import java.io.IOException;
import java.security.KeyStore;
import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;
import okhttp3.HttpUrl;
import org.json.JSONObject;

record AISettings(AIProvider provider, String endpoint, String model, String token) {
    private static final String ALIAS = "pbsync.bookmarks.ai";
    private static SecretKey key(boolean create) throws Exception {
        KeyStore store = KeyStore.getInstance("AndroidKeyStore");
        store.load(null);
        SecretKey existing = (SecretKey) store.getKey(ALIAS, null);
        if (existing != null)
            return existing;
        if (!create)
            throw new IOException("本机 AI 密钥已失效，请重新配置。");
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        generator.init(new KeyGenParameterSpec
                .Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .build());
        return generator.generateKey();
    }
    static AISettings empty(AIProvider provider) { return new AISettings(provider, provider.endpoint, "", ""); }

    private static JSONObject read(Context context) throws Exception {
        SharedPreferences prefs = context.getSharedPreferences(ALIAS, Context.MODE_PRIVATE);
        String encrypted = prefs.getString("cipher", "");
        if (encrypted.isEmpty())
            return new JSONObject();
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.DECRYPT_MODE, key(false),
            new GCMParameterSpec(128, Base64.decode(prefs.getString("iv", ""), 0)));
        JSONObject value = new JSONObject(new String(cipher.doFinal(Base64.decode(encrypted, 0)), UTF_8));
        return migrate(value);
    }
    static JSONObject migrate(JSONObject value) throws Exception {
        if (value.has("endpoint") && !value.has("profiles")) {
            return new JSONObject().put("active", "openai").put("profiles", new JSONObject().put("openai", value));
        }
        // 本机／自定义属于 OpenAI 兼容格式，升级时优先保留原先启用的那组配置。
        JSONObject profiles = value.optJSONObject("profiles");
        if (profiles != null && profiles.has("custom") &&
            ("custom".equals(value.optString("active")) || !profiles.has("openai"))) {
            profiles.put("openai", profiles.getJSONObject("custom"));
        }
        if ("custom".equals(value.optString("active"))) value.put("active", "openai");
        return value;
    }
    static AISettings profile(JSONObject all, AIProvider provider) throws Exception {
        JSONObject profiles = all.optJSONObject("profiles");
        JSONObject value = profiles == null ? null : profiles.optJSONObject(provider.id);
        return value == null ? empty(provider) :
            new AISettings(provider, value.getString("endpoint"), value.getString("model"), value.getString("token"));
    }
    static AISettings load(Context context) throws Exception {
        JSONObject all = read(context);
        return profile(all, AIProvider.from(all.optString("active", "openai")));
    }
    static AISettings load(Context context, AIProvider provider) throws Exception {
        return profile(read(context), provider);
    }
    static boolean loopback(HttpUrl url) {
        return url != null && (url.host().equals("localhost") || url.host().equals("127.0.0.1") || url.host().equals("::1"));
    }
    HttpUrl checkedURL(boolean needsModel) throws IOException {
        HttpUrl url = HttpUrl.parse(endpoint);
        if (url == null || (!url.isHttps() && !loopback(url)) || !url.username().isEmpty()
            || !url.password().isEmpty() || url.fragment() != null || (needsModel && model.isEmpty()) || token.contains("\n")
            || token.contains("\r"))
            throw new IOException("请输入 HTTPS 或本机回环端点，以及模型名称。");
        if (!url.isHttps() && !android.security.NetworkSecurityPolicy.getInstance().isCleartextTrafficPermitted(url.host()))
            throw new IOException("此版本使用 HTTPS 模型接口。");
        return url;
    }
    void store(Context context) throws Exception {
        checkedURL(true);
        JSONObject all = read(context);
        JSONObject profiles = all.optJSONObject("profiles");
        if (profiles == null) profiles = new JSONObject();
        profiles.put(provider.id, new JSONObject().put("endpoint", endpoint).put("model", model).put("token", token));
        String value = all.put("active", provider.id).put("profiles", profiles).toString();
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.ENCRYPT_MODE, key(true));
        if (!context.getSharedPreferences(ALIAS, Context.MODE_PRIVATE)
                .edit()
                .putString("iv", Base64.encodeToString(cipher.getIV(), Base64.NO_WRAP))
                .putString(
                    "cipher", Base64.encodeToString(cipher.doFinal(value.getBytes(UTF_8)), Base64.NO_WRAP))
                .commit())
            throw new IOException("无法保存本机 AI 配置。");
    }
}
