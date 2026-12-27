package org.gcsa.pbsync.android;

import android.app.Activity;
import android.content.ContentResolver;
import android.content.Intent;
import android.net.Uri;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import javax.crypto.Cipher;
import javax.crypto.spec.GCMParameterSpec;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.VaultException;

/** 仅为一次系统选文件操作暂存密文。应用照常锁库，重新解锁原库后才能取回草稿，进程退出即失效。 */
final class NewAccountPicker {
    static final int REQUEST = 40;
    private final byte[] iv, sealed;
    private final List<Uri> selected = new ArrayList<>();

    private NewAccountPicker(byte[] iv, byte[] sealed) {
        this.iv = iv;
        this.sealed = sealed;
    }

    // 复制的库可能具有同一身份。把位置、库密钥和独立用途一起绑定到本机密钥的认证数据。
    private static byte[] scope(SpaceSession session, String location) throws Exception {
        byte[] key = session.deviceKey();
        try {
            MessageDigest hash = MessageDigest.getInstance("SHA-256");
            hash.update(("new-account-picker-v1|" + session.storage().identity() + "|" + location)
                .getBytes(StandardCharsets.UTF_8));
            return hash.digest(key);
        } finally { Arrays.fill(key, (byte) 0); }
    }

    /** 先完成加密再允许离开页面，失败时原输入仍留在编辑器。 */
    static NewAccountPicker seal(NewAccountDraft draft, VaultLocations locations, SpaceSession session) throws Exception {
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.ENCRYPT_MODE, locations.key(true));
        cipher.updateAAD(scope(session, locations.recent()));
        byte[] plain = draft.encode();
        try { return new NewAccountPicker(cipher.getIV(), cipher.doFinal(plain)); }
        finally { Arrays.fill(plain, (byte) 0); }
    }

    static Intent intent() {
        return new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
            .setType("*/*").putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
    }

    /** 取消选择同样要恢复原输入。只记录临时 URI，不保留 Intent 或请求持久授权。 */
    void result(int code, Intent data) {
        if (code != Activity.RESULT_OK || data == null) return;
        var clips = data.getClipData();
        if (clips != null) {
            for (int i = 0; i < clips.getItemCount() && i <= 100; i++) selected.add(clips.getItemAt(i).getUri());
        } else if (data.getData() != null) selected.add(data.getData());
    }

    /** 文件读取失败仍交回原草稿，认证失败则不能向另一保险库披露字段或打开文件。 */
    record Result(NewAccountDraft draft, String error) {}

    Result restore(VaultLocations locations, SpaceSession session, ContentResolver resolver) throws Exception {
        NewAccountDraft draft;
        try {
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.DECRYPT_MODE, locations.key(false), new GCMParameterSpec(128, iv));
            cipher.updateAAD(scope(session, locations.recent()));
            byte[] plain = cipher.doFinal(sealed);
            try { draft = NewAccountDraft.decode(plain); }
            finally { Arrays.fill(plain, (byte) 0); }
        } catch (Exception failure) {
            throw new VaultException("无法在当前保险库恢复新增账号草稿。", failure);
        } finally { Arrays.fill(sealed, (byte) 0); }
        try { return new Result(draft.adding(resolver, selected), ""); }
        catch (Exception failure) { return new Result(draft, MainActivity.message(failure)); }
    }
}
