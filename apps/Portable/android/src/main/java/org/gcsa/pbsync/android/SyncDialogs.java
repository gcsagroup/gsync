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

    void begin() {
        LinearLayout form = app.fields();
        EditText address = app.input("https://", "", false);
        EditText user = app.input("用户名", "", false);
        EditText secret = app.input("服务器密码", "", true);
        app.addField(form, address, "WebDAV 目录地址");
        app.addField(form, user, "用户名");
        app.addField(form, secret, "服务器密码");
        form.addView(ui.text("请选择空目录，或存有同一保险库的目录。连接后仍使用本地文件。", 14, MUTED, false));
        AlertDialog dialog = new AlertDialog.Builder(app).setTitle("开启同步").setView(app.scroll(form))
            .setNegativeButton("取消", null).setPositiveButton("连接", null).create();
        app.protect(dialog, () -> secret.getText().clear());
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            if (address.length() == 0) { address.setError("请输入服务器地址"); return; }
            channel.inspect(address.getText().toString().trim(), user.getText().toString().trim(), app.take(secret), this::confirm);
            dialog.dismiss();
        });
    }

    private void confirm(WebDavSync.Candidate candidate) {
        boolean existing = candidate.existing;
        LinearLayout form = app.fields();
        form.addView(ui.text(candidate.dav.address(), 15, ACCENT, true));
        form.addView(ui.text(existing ? "将合并本地与远端的修改，并在本机记住连接。"
            : "远端将沿用当前主密码。本机会记住连接，解锁后自动双向同步。", 15, MUTED, false));
        EditText master = app.input(existing ? "远端主密码或恢复密钥" : "当前主密码", "", true);
        app.addField(form, master, existing ? "远端解锁凭据" : "确认当前主密码");
        AlertDialog dialog = new AlertDialog.Builder(app).setTitle(existing ? "连接已有保险库" : "同步到空目录？")
            .setView(app.scroll(form)).setNegativeButton("取消", null).setPositiveButton("确认", null).create();
        app.protect(dialog, () -> {
            master.getText().clear();
            channel.cancel(candidate);
        });
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(v -> {
            if (master.length() == 0) { master.setError("请输入解锁凭据"); return; }
            channel.confirm(candidate, app.take(master));
            dialog.dismiss();
        });
    }

    void unlink() {
        app.protect(new AlertDialog.Builder(app).setTitle("断开同步？")
            .setMessage("停止此设备的自动同步并移除连接授权。本地和远端文件都会保留。")
            .setNegativeButton("取消", null).setPositiveButton("断开同步", (dialog, which) -> channel.unlink()).create());
    }
}
