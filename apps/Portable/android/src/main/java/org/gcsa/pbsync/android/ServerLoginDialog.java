package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.view.Gravity;
import android.view.View;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;

import java.util.Arrays;

/** 直连和同步共用受保护的服务器表单。同步探测只收集服务器凭据，后续确认才要求主密码。 */
final class ServerLoginDialog {
    /** 返回 true 时由接收方释放口令副本。同步探测不提供主密码，也不写入直连账号。 */
    interface Submit {
        boolean start(String url, String user, char[] password, char[] master, boolean remember);
    }

    private final MainActivity app;
    private final LibraryUi ui;
    private final LinearLayout fields;
    private final EditText address, user, password, master;
    private final Switch remember;
    private final TextView feedback;
    private final ScrollView scroll;
    private final AlertDialog dialog;
    private ProgressButton progress;

    ServerLoginDialog(MainActivity app, LibraryUi ui, String initial, char[] supplied) {
        this(app, ui, initial, "", true);
        if (supplied != null) {
            try { master.setText(supplied, 0, supplied.length); }
            finally { Arrays.fill(supplied, '\0'); }
        }
    }

    /** 同步返回上一步只恢复地址与用户名，重新探测时须重新输入登录密码。 */
    static ServerLoginDialog forSync(MainActivity app, LibraryUi ui, String initial, String username) {
        return new ServerLoginDialog(app, ui, initial, username, false);
    }

    private ServerLoginDialog(MainActivity app, LibraryUi ui, String initial, String username, boolean direct) {
        this.app = app;
        this.ui = ui;
        fields = app.fields();
        address = app.addServerAddress(fields, initial);
        user = app.input("请输入用户名", username, false);
        password = app.input("请输入密码", "", true);
        app.addField(fields, user, "用户名");
        app.addPasswordField(fields, password, "密码", "服务器密码");
        remember = direct ? rememberSwitch() : null;
        master = direct ? app.input("主密码或恢复密钥", "", true) : null;
        if (direct) {
            fields.addView(remember, -1, -2);
            fields.addView(ui.divider(), -1, ui.dp(1));
            app.addPasswordField(fields, master, "解锁保险库", "主密码或恢复密钥");
        }
        feedback = ui.text("", ui.captionSize(), 0xffa32b1e, false);
        feedback.setPadding(ui.dp(2), ui.dp(10), ui.dp(2), 0);
        feedback.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        feedback.setVisibility(View.GONE);
        fields.addView(feedback);
        scroll = app.scroll(fields);
        dialog = new AlertDialog.Builder(app).setTitle(direct ? "登录服务器" : "开启同步").setView(scroll)
            .setNegativeButton("取消", null).setPositiveButton("连接", null).create();
    }

    // 开关只作用于直连的服务器账号，保险库主密码永不随账号保存。
    private Switch rememberSwitch() {
        Switch toggle = new Switch(app);
        toggle.setText("记住用户名和密码");
        toggle.setTextSize(ui.bodySize());
        toggle.setTextColor(LibraryUi.INK);
        toggle.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
        toggle.setPadding(ui.dp(2), ui.dp(6), ui.dp(2), ui.dp(6));
        toggle.setSwitchPadding(ui.dp(12));
        toggle.setMinimumHeight(ui.dp(52));
        toggle.setBackground(ui.ripple(0, 12, 0));
        return toggle;
    }

    /** 接管系统默认的提交即关闭行为，保留底部按钮原有的等宽或纵排布局。 */
    void show(Submit submit) {
        app.protect(dialog, () -> {
            password.getText().clear();
            if (master != null) master.getText().clear();
        });
        Button button = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
        progress = ProgressButton.wrap(button, ui);
        if (master == null) LibraryUi.keyboardOrder(button, address, user, password);
        else LibraryUi.keyboardOrder(button, address, user, password, master);
        button.setOnClickListener(v -> {
            if (!button.isEnabled()) return;
            String url = address.getText().toString().trim();
            if (url.isEmpty()) { address.setError("请输入服务器地址"); address.requestFocus(); return; }
            if (master != null && master.length() == 0) {
                master.setError("请输入主密码或恢复密钥"); master.requestFocus(); return;
            }
            app.getSystemService(InputMethodManager.class).hideSoftInputFromWindow(button.getWindowToken(), 0);
            feedback.setVisibility(View.GONE);
            setConnecting(true);
            char[] login = copy(password), key = master == null ? null : copy(master);
            if (!submit.start(url, user.getText().toString(), login, key, remember != null && remember.isChecked())) {
                Arrays.fill(login, '\0');
                if (key != null) Arrays.fill(key, '\0');
                failed("正在处理其他操作，请稍后重试。");
            }
        });
    }

    // 后台任务只读取独立副本，不跨线程持有或修改输入框里的文本。
    private static char[] copy(EditText input) {
        char[] value = new char[input.length()];
        input.getText().getChars(0, value.length, value, 0);
        return value;
    }

    private void setConnecting(boolean busy) {
        LibraryUi.enableForm(fields, !busy);
        dialog.getButton(AlertDialog.BUTTON_NEGATIVE).setEnabled(!busy);
        dialog.setCancelable(!busy);
        progress.showProgress(busy ? "正在连接服务器" : null);
    }

    /** 失败只在原表单内显示安全提示，短屏滚动到提示处，保持重试入口可见。 */
    void failed(String message) {
        setConnecting(false);
        feedback.setText(message);
        feedback.setVisibility(View.VISIBLE);
        scroll.post(() -> scroll.fullScroll(View.FOCUS_DOWN));
    }

    void dismiss() { dialog.dismiss(); }
}
