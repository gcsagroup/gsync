package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;
import java.util.function.BooleanSupplier;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.SpaceSession.Attachment;
import org.gcsa.pbsync.SpaceSession.AttachmentList;
import org.gcsa.pbsync.VaultException;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 独立附件页和账号末尾的附件区共用清单、修订检查与文件操作，不持有账号字段的副本。 */
final class AttachmentSection extends LinearLayout {
    private final MainActivity app;
    private final LibraryUi ui;
    private final SpaceSession session;
    private final VaultFileActions actions;
    private final BooleanSupplier hasChanges;
    private final TextView feedback;
    private final TextView heading;
    private AttachmentList list;
    private AttachmentGrid grid;
    private boolean updating;

    AttachmentSection(MainActivity app, LibraryUi ui, SpaceSession session, VaultFileActions actions,
                      AttachmentList list, BooleanSupplier hasChanges) {
        super(app);
        this.app = app;
        this.ui = ui;
        this.session = session;
        this.actions = actions;
        this.hasChanges = hasChanges;
        setOrientation(VERTICAL);
        setBackgroundColor(CANVAS);
        if (inline()) {
            heading = inlineHeading(ui);
            addView(heading);
        } else {
            heading = null;
            addView(ui.pageHeader("附件", "返回列表", app::onBackPressed, null));
            addView(ui.divider());
        }
        feedback = ui.text("", ui.captionSize(), MUTED, false);
        feedback.setPadding(ui.dp(16), ui.dp(8), ui.dp(16), ui.dp(8));
        feedback.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        feedback.setVisibility(GONE);
        addView(feedback);
        display(list);
    }

    private boolean inline() { return hasChanges != null; }

    /** 新增与编辑账号的备注下方使用相同的附件分区。 */
    static TextView inlineHeading(LibraryUi ui) {
        TextView title = ui.text("", ui.bodySize(), INK, true);
        title.setPadding(ui.dp(18), ui.dp(16), ui.dp(16), ui.dp(8));
        title.setAccessibilityHeading(true);
        return title;
    }

    private SpaceSession.AttachmentSource source(AttachmentList current, Attachment file) {
        return () -> session.attachment(current.books(), current.item(), file.id(), current.version());
    }

    /** 表单只跟进本页添加或删除成功后的新版本，外部同步不能悄悄更新保存基线。 */
    String version() { return list.version(); }

    private void display(AttachmentList current) {
        int position = grid == null ? 0 : grid.getFirstVisiblePosition();
        if (grid != null) removeView(grid);
        list = current;
        if (inline()) heading.setText(list.files().isEmpty() ? "附件" : "附件  ·  " + list.files().size());
        var mode = inline() ? AttachmentGrid.Mode.INLINE : AttachmentGrid.Mode.PAGE;
        grid = new AttachmentGrid(app, ui, list.files(), file -> source(current, file), mode, () -> {
            if (!updating && isEnabled() && !actions.addAttachment(list, this)) {
                feedback.setText("无法打开文件选择器。");
                feedback.setVisibility(VISIBLE);
            }
        }, this::choose);
        if (inline()) {
            addView(grid, -1, -2);
        } else {
            addView(grid, new LayoutParams(-1, 0, 1));
            grid.setSelection(Math.min(position, list.files().size()));
        }
    }

    // 下载使用系统保存框，仍会触发后台锁定。先保护未提交的账号输入。
    private void download(Attachment file) {
        if (inline() && hasChanges.getAsBoolean()) {
            Toast.makeText(app, "请先保存账号更改，再下载附件。", Toast.LENGTH_SHORT).show();
            return;
        }
        actions.downloadAttachment(list, file);
    }

    private void choose(AttachmentGrid.Action action, Attachment file) {
        if (updating || !isEnabled()) return;
        switch (action) {
            case PREVIEW -> app.previewAttachment(file, source(list, file), () -> download(file));
            case DOWNLOAD -> download(file);
            case DELETE -> confirmRemoval(file);
        }
    }

    private void confirmRemoval(Attachment file) {
        AlertDialog dialog = new AlertDialog.Builder(app).setTitle("删除附件？")
            .setMessage("将从当前条目中删除“" + file.name() + "”。历史版本仍保留此附件。")
            .setNegativeButton("取消", null)
            .setPositiveButton("删除", (d, i) -> remove(file)).create();
        app.protect(dialog);
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setBackground(ui.ripple(0xffb62c28, 15, 0));
    }

    private void remove(Attachment file) {
        AttachmentList source = list;
        update("正在删除…", () -> {
            if (session.bookmarks() != source.books()) throw new VaultException("请重新选择附件。");
            return session.removeAttachment(source.item(), file.id(), source.version());
        });
    }

    /** 在原页面更新附件清单，保留尚未提交的账号字段及滚动位置。 */
    void add(MainActivity.Task<AttachmentList> write) {
        update("正在添加…", write);
    }

    private void update(String message, MainActivity.Task<AttachmentList> write) {
        updating = true;
        feedback.setVisibility(VISIBLE);
        feedback.setText(message);
        boolean started = app.work(write, updated -> {
            updating = false;
            feedback.setVisibility(GONE);
            display(updated);
        }, false, error -> {
            updating = false;
            feedback.setText(MainActivity.message(error));
        });
        if (!started) {
            updating = false;
            feedback.setText("正在处理其他操作，请稍后重试。");
        }
    }
}
