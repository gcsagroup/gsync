package org.gcsa.pbsync.android;

// 只响应密钥面板中的显式操作。系统选择器在前台时，仅保留库标识和输出目标，不保留密钥。
import android.app.Activity;
import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.PersistableBundle;
import org.gcsa.pbsync.SpaceSession;
import java.io.IOException;
import java.io.OutputStream;
import java.util.Arrays;
import java.util.Base64;

final class RecoveryKeyExport {
    static final int REQUEST = 39;
    private String vaultId, location;
    private Uri destination;
    private boolean returned;

    /** 给系统剪贴板标记敏感文本，避免支持此标记的系统预览密钥内容。 */
    static void copy(Context context, CharSequence key) {
        ClipData clip = ClipData.newPlainText("恢复密钥", key.toString());
        PersistableBundle extras = new PersistableBundle();
        extras.putBoolean(ClipDescription.EXTRA_IS_SENSITIVE, true);
        clip.getDescription().setExtras(extras);
        context.getSystemService(ClipboardManager.class).setPrimaryClip(clip);
    }

    void choose(Activity activity, String current, SpaceSession session) throws Exception {
        String identity = session.storage().identity();
        Intent pick = new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
            .setType("text/plain").putExtra(Intent.EXTRA_TITLE, "PB Sync 恢复密钥.txt");
        activity.startActivityForResult(pick, REQUEST);
        vaultId = identity;
        location = current;
        returned = false;
        destination = null;
    }

    void selected(int result, Intent data) {
        if (vaultId == null) return;
        returned = true;
        destination = result == Activity.RESULT_OK && data != null ? data.getData() : null;
    }

    /** 选择器触发后台锁定时，等待原库重新解锁。换库或进程重建会丢弃先前的导出授权。 */
    boolean resume(MainActivity app, String current, SpaceSession session) {
        if (!returned) return false;
        if (session == null) {
            app.setStatus(destination == null ? "" : "请解锁原保险库以完成密钥导出。");
            return true;
        }
        Uri target = destination;
        boolean matches;
        try { matches = location.equals(current) && vaultId.equals(session.storage().identity()); }
        catch (Exception locked) { matches = false; }
        returned = false;
        vaultId = location = null;
        destination = null;
        if (!matches) { app.setStatus("已取消原保险库的密钥导出。"); return false; }
        if (target == null) { app.show(); app.showRecoveryKey(session, ""); return true; }
        boolean queued = app.work(() -> {
            // 不申请持久 URI 权限。只向本次选择器返回的内容提供方写入，无临时明文文件。
            try {
                if (!"content".equals(target.getScheme())) throw new IOException("无效的文档位置");
                try (OutputStream out = app.getContentResolver().openOutputStream(target, "wt")) {
                    if (out == null) throw new IOException("无法打开目标文件");
                    byte[] raw = session.deviceKey();
                    try {
                        byte[] text = Base64.getEncoder().encode(raw);
                        try { out.write(text); } finally { Arrays.fill(text, (byte)0); }
                    } finally { Arrays.fill(raw, (byte)0); }
                }
                return "文件已保存";
            } catch (Exception error) { return "保存失败，请检查目标位置后重试"; }
        }, feedback -> { app.show(); app.showRecoveryKey(session, feedback); }, false);
        if (!queued) app.showRecoveryKey(session, "保险库正忙，请稍后重试");
        return true;
    }
}
