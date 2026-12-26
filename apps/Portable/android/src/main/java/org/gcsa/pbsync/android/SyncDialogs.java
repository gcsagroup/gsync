package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.widget.EditText;
import android.widget.LinearLayout;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 本地双向同步的两步连接。服务器凭据只用于已探测的地址，主密码在确认步骤单独收集。 */
final class SyncDialogs {
    private final MainActivity app;
    private final LibraryUi ui;
    private final WebDavSync channel;

    SyncDialogs(MainActivity app, LibraryUi ui, WebDavSync channel) {
        this.app = app;
        this.ui = ui;
        this.channel = channel;
    }

    void begin() { begin("", ""); }

    // 从确认页返回时仅恢复地址和用户名，重新连接必须重新输入服务器密码。
    private void begin(String url, String username) {
        ServerLoginDialog login = ServerLoginDialog.forSync(app, ui, url, username);
        login.show((address, user, secret, master, remember) ->
            channel.inspect(address, user.trim(), secret, candidate -> {
                login.dismiss();
                confirm(candidate);
            }, login::failed));
    }

    private void confirm(WebDavSync.Candidate candidate) {
        boolean existing = candidate.existing;
        LinearLayout form = app.fields();
        form.addView(ui.text("同步文件夹", ui.captionSize(), MUTED, true));
        form.addView(ui.text(candidate.dav.address(), ui.bodySize(), ACCENT, true));
        form.addView(ui.text(existing ? "请确认是同一保险库，解锁后将合并改动。"
            : "使用同一主密码，解锁后自动同步。", ui.bodySize(), MUTED, false));
        EditText master = app.input(existing ? "主密码或恢复密钥" : "当前主密码", "", true);
        app.addPasswordField(form, master, existing ? "解锁服务器上的保险库" : "确认当前主密码",
            existing ? "主密码或恢复密钥" : "当前主密码");
        // 系统返回和按钮都先释放登录密码。锁定或确认后迟到的返回事件不能重建表单。
        Runnable back = () -> {
            if (channel.cancel(candidate)) begin(candidate.dav.address(), candidate.user);
        };
        AlertDialog dialog = new AlertDialog.Builder(app).setTitle(existing ? "连接已有保险库" : "同步到空文件夹")
            .setView(app.scroll(form)).setNegativeButton("返回", (d, which) -> back.run())
            .setPositiveButton("确认", null).create();
        app.protect(dialog, () -> {
            master.getText().clear();
            channel.cancel(candidate);
        });
        dialog.setOnCancelListener(d -> back.run());
        var submit = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
        keyboardOrder(submit, master);
        submit.setOnClickListener(v -> {
            if (master.length() == 0) {
                master.setError(existing ? "请输入主密码或恢复密钥" : "请输入主密码");
                master.requestFocus();
                return;
            }
            channel.confirm(candidate, app.take(master));
            dialog.dismiss();
        });
    }

    void unlink() {
        app.protect(new AlertDialog.Builder(app).setTitle("断开同步？")
            .setMessage("此设备将停止同步并删除保存的登录信息。手机和服务器上的文件都会保留。")
            .setNegativeButton("取消", null).setPositiveButton("断开同步", (dialog, which) -> channel.unlink()).create());
    }
}
