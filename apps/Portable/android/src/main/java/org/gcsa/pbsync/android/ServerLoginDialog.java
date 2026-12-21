package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.text.InputType;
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

/** 直连服务器的受保护表单。只负责本次输入、原位进度和失败重试，会话由 Activity 管理。 */
final class ServerLoginDialog {
    /** 返回 true 表示任务已入队，接收方必须在工作线程释放两个口令副本。 */
    interface Submit {
        boolean start(String url, String user, char[] password, char[] master, boolean remember);
    }

    private final MainActivity app;
    private final LibraryUi ui;
    private final EditText address, user, password, master;
    private final Switch remember;
    private final TextView feedback;
    private final ScrollView scroll;
    private final AlertDialog dialog;
    private ProgressButton progress;

    ServerLoginDialog(MainActivity app, LibraryUi ui, String initial, char[] supplied) {
        this.app = app;
        this.ui = ui;
        LinearLayout fields = app.fields();
        address = app.input("https://example.com/dav/", initial, false);
        address.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        user = app.input("请输入用户名", "", false);
        password = app.input("请输入密码", "", true);
        master = app.input("主密码或恢复密钥", "", true);
        // 只在活动弹窗中保留遮盖的输入供重试，禁止系统保存表单后在重建时恢复口令。
        password.setSaveEnabled(false);
        master.setSaveEnabled(false);
        if (supplied != null) {
            try { master.setText(supplied, 0, supplied.length); }
            finally { Arrays.fill(supplied, '\0'); }
        }
        app.addField(fields, address, "服务器地址");
        app.addField(fields, user, "用户名");
        app.addField(fields, password, "密码");
        // 开关只作用于服务器账号。保险库主密码在分隔线下面单独输入，永不随账号保存。
        remember = new Switch(app);
        remember.setText("记住用户名和密码");
        remember.setTextSize(ui.bodySize());
        remember.setTextColor(LibraryUi.INK);
        remember.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
        remember.setPadding(ui.dp(2), ui.dp(6), ui.dp(2), ui.dp(6));
        remember.setSwitchPadding(ui.dp(12));
        remember.setMinimumHeight(ui.dp(52));
        remember.setBackground(ui.ripple(0, 12, 0));
        fields.addView(remember, -1, -2);
        fields.addView(ui.divider(), -1, ui.dp(1));
        app.addField(fields, master, "解锁保险库");
        feedback = ui.text("", ui.captionSize(), 0xffa32b1e, false);
        feedback.setPadding(ui.dp(2), ui.dp(10), ui.dp(2), 0);
        feedback.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        feedback.setVisibility(View.GONE);
        fields.addView(feedback);
        scroll = app.scroll(fields);
        dialog = new AlertDialog.Builder(app).setTitle("登录服务器").setView(scroll)
            .setNegativeButton("取消", null).setPositiveButton("连接", null).create();
    }

    /** 接管系统默认的提交即关闭行为，保留底部按钮原有的等宽或纵排布局。 */
    void show(Submit submit) {
        app.protect(dialog, () -> {
            password.getText().clear();
            master.getText().clear();
        });
        Button button = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
        LinearLayout bar = (LinearLayout)button.getParent();
        int index = bar.indexOfChild(button);
        var size = button.getLayoutParams();
        bar.removeViewAt(index);
        progress = new ProgressButton(button, ui);
        bar.addView(progress, index, size);
        button.setOnClickListener(v -> {
            if (!button.isEnabled()) return;
            String url = address.getText().toString().trim();
            if (url.isEmpty()) { address.setError("请输入服务器地址"); address.requestFocus(); return; }
            if (master.length() == 0) { master.setError("请输入主密码或恢复密钥"); master.requestFocus(); return; }
            app.getSystemService(InputMethodManager.class).hideSoftInputFromWindow(button.getWindowToken(), 0);
            feedback.setVisibility(View.GONE);
            setConnecting(true);
            char[] login = copy(password), key = copy(master);
            if (!submit.start(url, user.getText().toString(), login, key, remember.isChecked())) {
                Arrays.fill(login, '\0');
                Arrays.fill(key, '\0');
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
        for (View view : new View[]{address, user, password, remember, master, dialog.getButton(AlertDialog.BUTTON_NEGATIVE)})
            view.setEnabled(!busy);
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
