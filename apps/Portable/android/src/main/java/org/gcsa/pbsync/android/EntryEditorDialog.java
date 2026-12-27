package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.os.Build;
import android.text.InputType;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.List;
import org.gcsa.pbsync.RemoteVault;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.SpaceSession.Entry;
import org.gcsa.pbsync.VaultException;

/** 单次受保护的账号、收藏或文件夹编辑。草稿只存在当前窗口，锁定和销毁直接清理，不触发放弃确认。 */
final class EntryEditorDialog {
    private final MainActivity app;
    private final LibraryUi ui;
    private final SpaceSession session;
    private final SpaceSession.Draft draft;
    private final Entry original;
    private final String kind, initialParent;
    private final List<Entry> folders = new ArrayList<>();
    private final Spinner destination;
    private final EditText title, url, username, password, notes;
    private final LinearLayout fields;
    private final ScrollView scroll;
    private final TextView feedback;
    private final AlertDialog dialog;
    private LinearLayout attachments;
    private boolean saving;
    private RemoteVault.Pending pending;
    private ProgressButton progress;

    EntryEditorDialog(MainActivity app, LibraryUi ui, SpaceSession session, SpaceSession.Draft draft,
                      String kind, List<Entry> options, String parentAtOpen) {
        this.app = app;
        this.ui = ui;
        this.session = session;
        this.draft = draft;
        this.kind = kind;
        original = draft == null ? null : draft.entry();
        initialParent = original == null ? parentAtOpen : original.parent();
        fields = app.fields();
        title = app.input("请输入标题", original == null ? "" : original.title(), false);
        url = app.input("请输入网址", original == null ? "" : original.url(), false);
        username = app.input("请输入用户名", original == null ? "" : original.username(), false);
        password = app.input("请输入密码", original == null ? "" : original.password(), true);
        notes = app.input("添加备注", original == null ? "" : original.notes(), false);
        url.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        app.addField(fields, title, "标题");
        if (!kind.equals("folder")) app.addField(fields, url, "网址");
        if (kind.equals("login")) {
            app.addField(fields, username, "用户名");
            app.addPasswordField(fields, password, "密码", "密码");
            LinearLayout.LayoutParams generator = new LinearLayout.LayoutParams(-2, ui.dp(48));
            generator.gravity = Gravity.END;
            fields.addView(ui.generatorButton(() -> new PasswordGeneratorDialog(app, ui).show(password)), generator);
            LibraryUi.keyboardOrder(null, title, url, username, password, notes);
        } else if (kind.equals("folder")) LibraryUi.keyboardOrder(null, title, notes);
        else LibraryUi.keyboardOrder(null, title, url, notes);
        notes.setSingleLine(false);
        notes.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE);
        notes.setMaxLines(4);
        notes.setGravity(Gravity.TOP | Gravity.START);
        notes.setMinLines(2);
        app.addField(fields, notes, "备注");
        destination = options == null ? null : folderPicker(options);
        feedback = ui.text("", ui.captionSize(), 0xffa32b1e, false);
        feedback.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        feedback.setPadding(0, ui.dp(8), 0, 0);
        feedback.setVisibility(View.GONE);
        fields.addView(feedback);
        scroll = app.scroll(fields);
        String heading = switch (kind) {
            case "folder" -> original == null ? "新建文件夹" : "编辑文件夹";
            case "login" -> original == null ? "新增账号" : "编辑账号";
            case "bookmark" -> original == null ? "新增收藏" : "编辑收藏";
            default -> "条目详情";
        };
        AlertDialog.Builder builder = new AlertDialog.Builder(app).setTitle(heading)
            .setView(scroll).setNegativeButton("关闭", null);
        if (editable()) builder.setPositiveButton("保存", null);
        else LibraryUi.enableForm(fields, false);
        dialog = builder.create();
    }

    private boolean editable() { return original == null || original.editable(); }

    // 用目录标识判断变动，避免把同名目录当成相同位置。
    private Spinner folderPicker(List<Entry> options) {
        Spinner picker = new Spinner(app);
        List<String> names = new ArrayList<>();
        names.add("最外层");
        int selected = 0;
        for (Entry entry : options) {
            if (!entry.kind().equals("folder") || (original != null && entry.id().equals(original.id()))) continue;
            folders.add(entry);
            names.add(entry.title());
            if (entry.id().equals(initialParent)) selected = folders.size();
        }
        if (selected == 0 && initialParent != null && !initialParent.isEmpty()) {
            // 目录可能在打开表单期间被同步移除。保留原位置，由保存时的版本检查裁决。
            names.add("原文件夹");
            selected = names.size() - 1;
        }
        ArrayAdapter<String> adapter = new ArrayAdapter<>(app, android.R.layout.simple_spinner_item, names);
        adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        picker.setAdapter(adapter);
        picker.setSelection(selected);
        picker.setMinimumHeight(ui.dp(48));
        app.addFieldLabel(fields, picker, "所在文件夹");
        fields.addView(picker);
        return picker;
    }

    private String parent() {
        if (destination == null) return initialParent;
        int index = destination.getSelectedItemPosition();
        if (index > folders.size() || index < 0) return initialParent;
        return index > 0 ? folders.get(index - 1).id() : null;
    }

    /** 直接比较可编辑内容，撤回到原值或只切换密码可见性时允许直接关闭，不另存一份口令。 */
    static boolean changed(Entry original, String initialParent, String parent, CharSequence title, CharSequence url,
                           CharSequence username, CharSequence password, CharSequence notes) {
        return !java.util.Objects.equals(parent, initialParent)
            || !(original == null ? "" : original.title()).contentEquals(title)
            || !(original == null ? "" : original.url()).contentEquals(url)
            || !(original == null ? "" : original.username()).contentEquals(username)
            || !(original == null ? "" : original.password()).contentEquals(password)
            || !(original == null ? "" : original.notes()).contentEquals(notes);
    }

    /** 系统返回和关闭按钮使用同一保护流程。输入法先消费返回，只在关闭表单时检查修改。 */
    void show(Runnable saved) {
        if (editable()) dialog.setCancelable(false);
        app.protect(dialog, () -> password.getText().clear());
        if (!editable()) return;
        Button close = dialog.getButton(AlertDialog.BUTTON_NEGATIVE);
        close.setOnClickListener(v -> requestClose());
        dialog.setOnKeyListener((d, key, event) -> {
            if (key != KeyEvent.KEYCODE_BACK) return false;
            if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled()) requestClose();
            return true;
        });
        if (Build.VERSION.SDK_INT >= 33) {
            dialog.getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT, this::requestClose);
        }
        Button submit = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
        if (draft != null && kind.equals("login")) addAttachmentShortcut(close, submit);
        progress = ProgressButton.wrap(submit, ui);
        submit.setOnClickListener(v -> save(saved));
    }

    // 附件入口固定在操作栏起始侧，打开键盘后仍然可用。只有已保存账号才有稳定的附件目标。
    private void addAttachmentShortcut(Button close, Button submit) {
        LinearLayout bar = (LinearLayout) close.getParent();
        int count = draft.attachmentCount();
        attachments = ui.row();
        attachments.setMinimumHeight(ui.dp(50));
        attachments.setPadding(ui.dp(4), 0, ui.dp(8), 0);
        attachments.setBackground(ui.ripple(0, 12, 0));
        attachments.setFocusable(true);
        attachments.setContentDescription(count == 0 ? "附件" : "附件，" + count + " 个文件");
        attachments.setOnClickListener(v -> openAttachments());
        attachments.addView(ui.icon(LibraryUi.Icon.ATTACH, LibraryUi.ACCENT), ui.dp(24), ui.dp(32));
        TextView label = ui.text("附件", ui.bodySize(), LibraryUi.ACCENT, true);
        label.setPadding(ui.dp(5), 0, 0, 0);
        attachments.addView(label, -2, -2);
        if (count > 0) {
            TextView badge = ui.text(Integer.toString(count), ui.captionSize(), LibraryUi.ACCENT, true);
            badge.setGravity(Gravity.CENTER);
            badge.setMinWidth(ui.dp(22));
            badge.setMinHeight(ui.dp(22));
            badge.setPadding(ui.dp(5), 0, ui.dp(5), 0);
            badge.setBackground(ui.shape(LibraryUi.TINT, 11, 0));
            LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(-2, -2);
            size.setMarginStart(ui.dp(6));
            attachments.addView(badge, size);
        }
        // 先为关闭和保存保留等宽空间。窄屏大字时收起附件文字，保留图标、数量和读屏名称。
        LinearLayout.LayoutParams slot = new LinearLayout.LayoutParams(-2, -2);
        if (bar.getOrientation() == LinearLayout.HORIZONTAL) {
            slot.setMarginEnd(ui.dp(16));
            attachments.measure(0, 0);
            int available = Math.min(app.getWindow().getDecorView().getWidth(), ui.dp(520))
                - bar.getPaddingLeft() - bar.getPaddingRight() - slot.getMarginEnd();
            float actionWidth = Math.max(close.getPaint().measureText(close.getText().toString()),
                submit.getPaint().measureText(submit.getText().toString())) + ui.dp(16);
            if (attachments.getMeasuredWidth() + 2 * Math.max(ui.dp(48), actionWidth) + ui.dp(10) > available) {
                label.setVisibility(View.GONE);
                attachments.setMinimumWidth(ui.dp(48));
                attachments.setTooltipText("附件");
            }
        }
        bar.addView(attachments, 0, slot);
    }

    private boolean hasChanges() {
        return pending != null || changed(original, initialParent, parent(), title.getText(), url.getText(),
            username.getText(), password.getText(), notes.getText());
    }

    // 独立页面可能改变条目修订或打开系统选择器，不能把口令草稿留在返回栈中。
    private void openAttachments() {
        if (saving || !dialog.isShowing()) return;
        if (hasChanges()) {
            feedback.setText("请先保存更改，再打开附件。");
            feedback.setVisibility(View.VISIBLE);
            scroll.post(() -> scroll.fullScroll(View.FOCUS_DOWN));
            return;
        }
        dialog.dismiss();
        app.openAttachments(original.id());
    }

    private void requestClose() {
        if (saving || !dialog.isShowing()) return;
        if (!hasChanges()) {
            dialog.dismiss();
            return;
        }
        boolean uncertain = pending != null;
        app.protect(new AlertDialog.Builder(app)
            .setTitle(uncertain ? "尚未确认保存结果" : "放弃未保存的更改？")
            .setMessage(uncertain ? "服务器可能已保存本次修改，关闭后请刷新核对。" : "关闭后将丢失本次修改。")
            .setNegativeButton(uncertain ? "继续检查" : "继续编辑", null)
            .setPositiveButton(uncertain ? "关闭" : "放弃更改", (d, w) -> dialog.dismiss()).create());
    }

    private void setSaving(boolean active) {
        saving = active;
        LibraryUi.enableForm(fields, !active && pending == null);
        if (attachments != null) {
            attachments.setEnabled(!active && pending == null);
            attachments.setAlpha(attachments.isEnabled() ? 1f : 0.45f);
        }
        dialog.getButton(AlertDialog.BUTTON_NEGATIVE).setEnabled(!active);
        progress.showProgress(active ? (pending == null ? "正在保存" : "正在检查") : null);
        if (!active && pending != null) dialog.getButton(AlertDialog.BUTTON_POSITIVE).setText("检查是否已保存");
    }

    // 后台只使用提交时的快照。回执不明时只检查原提交，禁止重复新增条目。
    private void save(Runnable saved) {
        if (saving) return;
        String name = title.getText().toString();
        if (name.trim().isEmpty()) {
            title.setError("请输入标题");
            title.requestFocus();
            scroll.post(() -> scroll.scrollTo(0, 0));
            return;
        }
        String link = url.getText().toString(), account = username.getText().toString();
        String value = password.getText().toString(), memo = notes.getText().toString(), target = parent();
        RemoteVault.Pending check = pending;
        feedback.setVisibility(View.GONE);
        setSaving(true);
        boolean started = app.work(() -> {
            if (check != null) {
                if (!session.confirmed(check)) throw new VaultException("还无法确认服务器是否已保存这次改动，请稍后再检查。");
            } else session.save(original == null ? null : original.id(), kind, name, link, account,
                value, memo, target, draft == null ? null : draft.version());
            return null;
        }, ignored -> {
            dialog.dismiss();
            saved.run();
        }, false, error -> {
            if (error instanceof RemoteVault.Pending unconfirmed) pending = unconfirmed;
            failed(MainActivity.message(error));
        });
        if (!started) failed("正在处理其他操作，请稍后重试。");
    }

    private void failed(String message) {
        setSaving(false);
        feedback.setText(message);
        feedback.setVisibility(View.VISIBLE);
        scroll.post(() -> scroll.fullScroll(View.FOCUS_DOWN));
    }
}
