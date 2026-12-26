package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.text.TextUtils;
import android.text.format.Formatter;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ArrayAdapter;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.List;
import java.util.function.BiConsumer;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 附件列表只展示当前修订的元数据，点击可预览的文件才读取正文。 */
final class AttachmentMenu {
    private static final int DESTRUCTIVE = 0xffb62c28;
    record File(String id, String name, long size) {}
    enum Action { PREVIEW, EXPORT, REPLACE, DELETE }
    private AttachmentMenu() {}

    /** 每个文件单独绑定操作，同名文件不按名称查找。只有明确确认才提交删除。 */
    static void show(MainActivity app, LibraryUi ui, List<File> files, Runnable add, BiConsumer<Action, File> selected) {
        AlertDialog.Builder builder = new AlertDialog.Builder(app).setTitle("附件")
            .setNegativeButton("关闭", null).setPositiveButton("添加附件", (d, i) -> add.run());
        if (files.isEmpty()) builder.setMessage("暂无附件");
        AlertDialog dialog = builder.create();
        if (!files.isEmpty()) {
            BiConsumer<Action, File> choose = (action, file) -> {
                dialog.dismiss();
                selected.accept(action, file);
            };
            ArrayAdapter<File> rows = new ArrayAdapter<>(app, 0, files) {
                @Override public View getView(int position, View recycled, ViewGroup parent) {
                    File file = getItem(position);
                    LinearLayout row = ui.row();
                    row.setPadding(ui.dp(16), ui.dp(6), ui.dp(12), ui.dp(6));
                    boolean supported = PreviewDocument.supports(file.name);
                    LinearLayout details = ui.column();
                    details.setGravity(Gravity.CENTER_VERTICAL);
                    details.setMinimumHeight(ui.dp(52));
                    TextView title = ui.text(file.name, ui.bodySize(), INK, true);
                    title.setSingleLine();
                    title.setEllipsize(TextUtils.TruncateAt.MIDDLE);
                    details.addView(title);
                    String size = Formatter.formatShortFileSize(app, file.size);
                    details.addView(ui.text(supported ? "预览 · " + size : size, ui.captionSize(), supported ? ACCENT : MUTED, false));
                    if (supported) {
                        details.setContentDescription("预览 · " + file.name);
                        details.setFocusable(true);
                        details.setOnClickListener(v -> choose.accept(Action.PREVIEW, file));
                    }
                    row.addView(details, new LinearLayout.LayoutParams(0, -2, 1));
                    row.addView(action(ui, "导出", file, () -> choose.accept(Action.EXPORT, file)));
                    row.addView(action(ui, "替换", file, () -> choose.accept(Action.REPLACE, file)));
                    TextView remove = ui.iconButton(Icon.TRASH, "删除附件 · " + file.name,
                        () -> confirmRemoval(app, ui, file, () -> choose.accept(Action.DELETE, file)));
                    remove.setTextColor(DESTRUCTIVE);
                    row.addView(remove, ui.dp(48), ui.dp(48));
                    return row;
                }
            };
            android.widget.ListView list = new android.widget.ListView(app);
            list.setItemsCanFocus(true);
            list.setAdapter(rows);
            dialog.setView(list);
        }
        app.protect(dialog);
    }

    // 保留下面的列表，取消、系统返回或点空白处只关闭确认框。锁定时两个窗口一起销毁。
    private static void confirmRemoval(MainActivity app, LibraryUi ui, File file, Runnable confirmed) {
        AlertDialog dialog = new AlertDialog.Builder(app).setTitle("删除附件？")
            .setMessage("将从当前条目中删除“" + file.name + "”。历史版本仍保留此附件。")
            .setNegativeButton("取消", null)
            .setPositiveButton("删除", (d, i) -> confirmed.run()).create();
        app.protect(dialog);
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setBackground(ui.ripple(DESTRUCTIVE, 15, 0));
    }

    private static TextView action(LibraryUi ui, String label, File file, Runnable selected) {
        TextView view = ui.text(label, ui.bodySize(), ACCENT, false);
        view.setGravity(Gravity.CENTER);
        view.setMinWidth(ui.dp(52));
        view.setMinHeight(ui.dp(48));
        view.setContentDescription(label + " · " + file.name);
        view.setFocusable(true);
        view.setOnClickListener(v -> selected.run());
        return view;
    }
}
