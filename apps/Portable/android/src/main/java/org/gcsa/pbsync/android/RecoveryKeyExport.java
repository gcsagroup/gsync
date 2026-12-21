package org.gcsa.pbsync.android;

// 只响应密钥面板中的显式操作。系统选择器在前台时，仅保留库标识和输出目标，不保留密钥。
import android.app.Activity;
import android.app.AlertDialog;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;
import static org.gcsa.pbsync.android.LibraryUi.*;
import android.content.Intent;
import android.net.Uri;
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

    /** 密钥只在受保护的底部面板内显示；复制经敏感剪贴板，禁止系统选区菜单绕过标记。 */
    void show(MainActivity app, LibraryUi ui, String current, SpaceSession session, String feedback) throws Exception {
        LinearLayout form = app.fields();
        form.setPadding(ui.dp(22), ui.dp(22), ui.dp(22), ui.dp(18));
        LinearLayout heading = ui.row();
        heading.addView(ui.badge(Icon.KEY, 26, ACCENT, TINT), ui.dp(48), ui.dp(48));
        LinearLayout labels = ui.column();
        labels.setPadding(ui.dp(14), 0, 0, 0);
        TextView title = ui.text("保存恢复密钥", ui.headingSize(), INK, true);
        title.setAccessibilityHeading(true);
        labels.addView(title);
        TextView name = ui.text(VaultLocations.label(current).name(), ui.captionSize(), MUTED, false);
        name.setSingleLine();
        name.setEllipsize(android.text.TextUtils.TruncateAt.MIDDLE);
        labels.addView(name);
        heading.addView(labels, new LinearLayout.LayoutParams(0, -2, 1));
        form.addView(heading);

        TextView value = ui.text("", ui.bodySize(), INK, true);
        value.setSaveEnabled(false);
        value.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        value.setContentDescription("保险库恢复密钥");
        value.setTextDirection(View.TEXT_DIRECTION_LTR);
        value.setTypeface(android.graphics.Typeface.MONOSPACE);
        value.setGravity(Gravity.CENTER);
        value.setBreakStrategy(android.text.Layout.BREAK_STRATEGY_SIMPLE);
        value.setHyphenationFrequency(android.text.Layout.HYPHENATION_FREQUENCY_NONE);
        value.setBackground(ui.shape(TINT, 16, 0));
        value.setPadding(ui.dp(16), ui.dp(18), ui.dp(16), ui.dp(18));
        value.setLineSpacing(ui.dp(4), 1);
        byte[] key = session.deviceKey();
        try { value.setText(Base64.getEncoder().encodeToString(key)); }
        finally { Arrays.fill(key, (byte)0); }
        LinearLayout.LayoutParams block = new LinearLayout.LayoutParams(-1, -2);
        block.topMargin = ui.dp(20);
        form.addView(value, block);
        TextView note = ui.text("持有密钥即可解锁此保险库。导出的 TXT 文件未加密，请与保险库分开保管。", 14, MUTED, false);
        note.setPadding(0, ui.dp(14), 0, ui.dp(18));
        note.setLineSpacing(ui.dp(3), 1);
        form.addView(note);

        AlertDialog dialog = new AlertDialog.Builder(app).setView(app.scroll(form)).create();
        TextView result = ui.text(feedback, 14, MUTED, false);
        result.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        result.setGravity(Gravity.CENTER);
        result.setVisibility(feedback.isEmpty() ? View.GONE : View.VISIBLE);
        result.setPadding(0, ui.dp(10), 0, 0);
        LinearLayout actions = ui.row();
        actions.addView(ui.button("复制", false, () -> {
            try { ui.copySensitive("恢复密钥", value.getText()); result.setText("已复制"); }
            catch (RuntimeException denied) { result.setText("复制失败，请重试"); }
            result.setVisibility(View.VISIBLE);
        }), new LinearLayout.LayoutParams(0, -2, 1));
        LinearLayout.LayoutParams save = new LinearLayout.LayoutParams(0, -2, 1);
        save.setMarginStart(ui.dp(12));
        actions.addView(ui.button("保存到文件", false, () -> {
            try { choose(app, current, session); dialog.dismiss(); }
            catch (Exception failure) { result.setText("无法打开文件选择器"); result.setVisibility(View.VISIBLE); }
        }), save);
        form.addView(actions);
        form.addView(result);
        LinearLayout.LayoutParams done = new LinearLayout.LayoutParams(-1, -2);
        done.topMargin = ui.dp(14);
        form.addView(ui.button("我已保存", true, dialog::dismiss), done);
        app.protect(dialog, () -> value.setText(""));
    }

    private void choose(Activity activity, String current, SpaceSession session) throws Exception {
        String identity = session.storage().identity();
        Intent pick = new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
            .setType("text/plain").putExtra(Intent.EXTRA_TITLE, "Gsync 恢复密钥.txt");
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
