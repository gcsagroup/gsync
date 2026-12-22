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
        LinearLayout form = app.fields();
        EditText address = app.addServerAddress(form, url);
        EditText user = app.input("请输入用户名", username, false);
        EditText secret = app.input("请输入密码", "", true);
        app.addField(form, user, "用户名");
        app.addField(form, secret, "密码");
        AlertDialog dialog = new AlertDialog.Builder(app).setTitle("开启同步").setView(app.scroll(form))
            .setNegativeButton("取消", null).setPositiveButton("连接", null).create();
        app.protect(dialog, () -> secret.getText().clear());
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            if (address.getText().toString().trim().isEmpty()) { address.setError("请输入服务器地址"); return; }
            channel.inspect(address.getText().toString().trim(), user.getText().toString().trim(), app.take(secret), this::confirm);
            dialog.dismiss();
        });
    }

    private void confirm(WebDavSync.Candidate candidate) {
        boolean existing = candidate.existing;
        LinearLayout form = app.fields();
        form.addView(ui.text("同步文件夹", ui.captionSize(), MUTED, true));
        form.addView(ui.text(candidate.dav.address(), ui.bodySize(), ACCENT, true));
        form.addView(ui.text(existing ? "请确认是同一保险库，解锁后将合并改动。"
            : "使用同一主密码，解锁后自动同步。", ui.bodySize(), MUTED, false));
        EditText master = app.input(existing ? "主密码或恢复密钥" : "当前主密码", "", true);
        app.addField(form, master, existing ? "解锁服务器上的保险库" : "确认当前主密码");
        AlertDialog dialog = new AlertDialog.Builder(app).setTitle(existing ? "连接已有保险库" : "同步到空文件夹")
            .setView(app.scroll(form)).setNegativeButton("返回", (d, which) -> begin(candidate.dav.address(), candidate.user))
            .setPositiveButton("确认", null).create();
        app.protect(dialog, () -> {
            master.getText().clear();
            channel.cancel(candidate);
        });
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            if (master.length() == 0) { master.setError(existing ? "请输入主密码或恢复密钥" : "请输入主密码"); return; }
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
