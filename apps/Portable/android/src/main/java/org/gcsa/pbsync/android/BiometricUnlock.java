package org.gcsa.pbsync.android;

import android.app.Activity;
import android.content.SharedPreferences;
import android.hardware.biometrics.BiometricManager;
import android.hardware.biometrics.BiometricPrompt;
import android.os.Build;
import android.os.CancellationSignal;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import org.gcsa.pbsync.VaultException;

import java.io.IOException;
import java.security.KeyStore;
import java.util.Base64;
import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

/** 管理本机生物识别解锁。空间密钥的加解密由系统认证绑定的 Android Keystore 密钥保护。 */
final class BiometricUnlock {
    private final Activity activity;
    private final SharedPreferences preferences;

    BiometricUnlock(Activity activity) {
        this.activity = activity;
        preferences = activity.getSharedPreferences("local-biometric-unlock", Activity.MODE_PRIVATE);
    }

    /** 仅判断是否显示生物识别入口，解锁仍需系统提示框为本次密码操作授权。 */
    @SuppressWarnings("deprecation")
    boolean available() {
        if (Build.VERSION.SDK_INT >= 29) {
            BiometricManager manager = activity.getSystemService(BiometricManager.class);
            if (manager == null) return false;
            int result = Build.VERSION.SDK_INT >= 30
                ? manager.canAuthenticate(BiometricManager.Authenticators.BIOMETRIC_STRONG)
                : manager.canAuthenticate();
            return result == BiometricManager.BIOMETRIC_SUCCESS;
        }
        return hasEnrolledFingerprintOnApi28(activity.getSystemService("fingerprint"));
    }

    /** Android 9 的公开指纹查询接口已从新版编译 SDK 移除，只在旧系统运行时调用。 */
    static boolean hasEnrolledFingerprintOnApi28(Object service) {
        if (service == null) return false;
        try {
            return Boolean.TRUE.equals(service.getClass().getMethod("hasEnrolledFingerprints").invoke(service));
        } catch (ReflectiveOperationException | SecurityException unavailable) {
            // 设备未提供该接口或拒绝查询时，仍允许用户用主密码打开空间。
            return false;
        }
    }

    boolean configured(String location) { return preferences.contains(alias(location)); }

    /** 解锁前尚未取得库内身份，用授权位置区分本机密钥。旧版本的唯一槽位仅对原位置可见。 */
    private String alias(String location) {
        String previous = preferences.contains(LEGACY_ALIAS) ? activity.getSharedPreferences(
            "vault-locations-v2", Activity.MODE_PRIVATE).getString("biometric", null) : null;
        return keyAlias(location, previous);
    }

    private static final String LEGACY_ALIAS = "org.gcsa.pbsync.bio.v1.bookmarks";

    /** 旧槽位失效或被删除后改用独立别名，避免在系统密钥列表暴露库名。 */
    static String keyAlias(String location, String previous) {
        if (location.equals(previous)) return LEGACY_ALIAS;
        return "org.gcsa.pbsync.bio.v2." + okio.ByteString.encodeUtf8(location).sha256().hex();
    }

    private KeyStore keyStore() throws Exception {
        KeyStore store = KeyStore.getInstance("AndroidKeyStore");
        store.load(null);
        return store;
    }

    Cipher encryption(String location) throws Exception {
        String alias = alias(location);
        KeyGenParameterSpec.Builder options = new KeyGenParameterSpec.Builder(alias,
            KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
            .setKeySize(256).setBlockModes(KeyProperties.BLOCK_MODE_GCM)
            .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
            .setUserAuthenticationRequired(true).setInvalidatedByBiometricEnrollment(true);
        if (Build.VERSION.SDK_INT >= 30) {
            options.setUserAuthenticationParameters(0, KeyProperties.AUTH_BIOMETRIC_STRONG);
        }
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        generator.init(options.build());
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.ENCRYPT_MODE, generator.generateKey());
        return cipher;
    }

    Cipher decryption(String location) throws Exception {
        String alias = alias(location);
        byte[] nonce = Base64.getDecoder().decode(preferences.getString(alias + ".nonce", ""));
        SecretKey key = (SecretKey) keyStore().getKey(alias, null);
        if (key == null || nonce.length != 12) throw new IOException("本机生物识别密钥不可用。");
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.DECRYPT_MODE, key, new GCMParameterSpec(128, nonce));
        return cipher;
    }

    void save(String location, Cipher cipher, byte[] key) throws Exception {
        String alias = alias(location);
        Base64.Encoder encoder = Base64.getEncoder();
        if (!preferences.edit().putString(alias, encoder.encodeToString(cipher.doFinal(key)))
                .putString(alias + ".nonce", encoder.encodeToString(cipher.getIV())).commit()) {
            throw new IOException("无法保存本机生物识别设置。");
        }
    }

    byte[] read(String location, Cipher cipher) throws Exception {
        return cipher.doFinal(Base64.getDecoder().decode(preferences.getString(alias(location), "")));
    }

    void remove(String location) throws Exception {
        String alias = alias(location);
        keyStore().deleteEntry(alias);
        if (!preferences.edit().remove(alias).remove(alias + ".nonce").commit()) {
            throw new VaultException("无法清除本机生物识别设置。");
        }
    }

    void authenticate(String title, Cipher cipher, CancellationSignal signal,
                      Runnable cancel, BiometricPrompt.AuthenticationCallback callback) {
        BiometricPrompt.Builder prompt = new BiometricPrompt.Builder(activity).setTitle(title)
            .setNegativeButton("取消", activity.getMainExecutor(), (dialog, button) -> cancel.run());
        if (Build.VERSION.SDK_INT >= 30) {
            prompt.setAllowedAuthenticators(BiometricManager.Authenticators.BIOMETRIC_STRONG);
        }
        prompt.build().authenticate(new BiometricPrompt.CryptoObject(cipher), signal,
            activity.getMainExecutor(), callback);
    }
}
