package org.gcsa.pbsync.android;

import android.content.Context;
import android.content.SharedPreferences;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.Base64;
import javax.crypto.Cipher;
import javax.crypto.spec.GCMParameterSpec;
import org.gcsa.pbsync.VaultException;
import org.gcsa.pbsync.VaultWire;
import org.json.JSONObject;

/** 按本机文件、库身份和本地密钥隔离授权。只保存加密的服务器凭据及远端密钥，不保存主密码。 */
final class SyncBinding {
    private final VaultLocations locations;
    private final SharedPreferences prefs;
    private final String slot;

    SyncBinding(Context context, SqlVault local) throws Exception {
        locations = new VaultLocations(context);
        prefs = context.getSharedPreferences("vault-sync-v1", Context.MODE_PRIVATE);
        byte[] key = local.deviceKey();
        try {
            MessageDigest digest = MessageDigest.getInstance("SHA-256");
            digest.update(("sync-v1|" + local.identity() + "|" + local.bindingLocation()).getBytes(StandardCharsets.UTF_8));
            slot = Base64.getEncoder().encodeToString(digest.digest(key));
        } finally { Arrays.fill(key, (byte)0); }
    }

    boolean exists() { return prefs.contains(slot); }

    /** 路径与库密钥只参与本机作用域绑定，复制另一库的密文不能获得其同步权限。 */
    void save(String address, String user, char[] login, byte[] remoteKey, long generation) throws Exception {
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.ENCRYPT_MODE, locations.key(true));
        cipher.updateAAD(slot.getBytes(StandardCharsets.UTF_8));
        byte[] plain = VaultWire.encode(new JSONObject().put("address", address).put("user", user)
            .put("login", new String(login)).put("key", remoteKey).put("generation", generation));
        try {
            String sealed = Base64.getEncoder().encodeToString(cipher.getIV()) + "." +
                Base64.getEncoder().encodeToString(cipher.doFinal(plain));
            if (!prefs.edit().putString(slot, sealed).commit()) throw new VaultException("无法保存同步设置，请重新连接。");
        } finally { Arrays.fill(plain, (byte)0); }
    }

    /** 只在本地库已解锁期间读取，调用者在本轮结束后清除远端密钥。 */
    JSONObject read() throws Exception {
        String[] parts = prefs.getString(slot, "").split("[.]", 2);
        if (parts.length != 2) throw new VaultException("登录信息已失效，请断开同步后重新连接。");
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.DECRYPT_MODE, locations.key(false),
            new GCMParameterSpec(128, Base64.getDecoder().decode(parts[0])));
        cipher.updateAAD(slot.getBytes(StandardCharsets.UTF_8));
        byte[] plain = cipher.doFinal(Base64.getDecoder().decode(parts[1]));
        try { return (JSONObject)VaultWire.decode(plain); }
        finally { Arrays.fill(plain, (byte)0); }
    }

    /** 断开只删除当前文件对应的授权，不修改任何一端的保险库。 */
    void remove() throws VaultException {
        if (!prefs.edit().remove(slot).commit()) throw new VaultException("未能断开同步，请重试。");
    }
}
