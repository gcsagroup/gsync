package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.text.TextUtils;
import android.widget.LinearLayout;
import android.widget.TextView;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.SpaceSession.Attachment;
import org.gcsa.pbsync.SpaceSession.AttachmentList;
import org.gcsa.pbsync.VaultException;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 当前解锁会话的附件页。预览与网格共用受保护的窗口，返回时保留原来的卡片位置。 */
final class AttachmentPage extends LinearLayout {
    private final MainActivity app;
    private final LibraryUi ui;
    private final SpaceSession session;
    private final VaultFileActions actions;
    private final TextView back, title, download, feedback;
    private AttachmentList list;
    private AttachmentGrid grid;
    private AttachmentPreview preview;
    private boolean updating;

    AttachmentPage(MainActivity app, LibraryUi ui, SpaceSession session, VaultFileActions actions, AttachmentList list) {
        super(app);
        this.app = app;
        this.ui = ui;
        this.session = session;
        this.actions = actions;
        setOrientation(VERTICAL);
        setBackgroundColor(CANVAS);
        LinearLayout header = ui.row();
        header.setBackgroundColor(SURFACE);
        header.setPadding(ui.dp(2), ui.dp(4), ui.dp(8), ui.dp(4));
        back = ui.iconButton(Icon.LEFT, "返回列表", app::onBackPressed);
        header.addView(back, ui.dp(48), ui.dp(48));
        // 网格和预览共用单行标题，长文件名从中间省略以保留首尾的区分信息。
        title = ui.text("附件", ui.headingSize(), INK, true);
        title.setAccessibilityHeading(true);
        title.setSingleLine();
        title.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        header.addView(title, new LayoutParams(0, -2, 1));
        download = ui.iconButton(Icon.DOWNLOAD, "下载附件", () -> {
            if (preview != null) actions.downloadAttachment(this.list, preview.file());
        });
        header.addView(download, ui.dp(48), ui.dp(48));
        addView(header);
        addView(ui.divider());
        feedback = ui.text("", ui.bodySize(), MUTED, false);
        feedback.setPadding(ui.dp(16), ui.dp(10), ui.dp(16), 0);
        feedback.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        feedback.setVisibility(GONE);
        addView(feedback);
        display(list);
    }

    private void display(AttachmentList current) {
        int position = grid == null ? 0 : grid.getFirstVisiblePosition();
        if (grid != null) removeView(grid);
        list = current;
        grid = new AttachmentGrid(app, ui, session, list, () -> {
            if (!updating) actions.addAttachment(list);
        }, this::choose);
        addView(grid, new LayoutParams(-1, 0, 1));
        grid.setSelection(Math.min(position, list.files().size()));
        showHeading();
    }

    private void showHeading() {
        title.setText("附件");
        title.setContentDescription(null);
        back.setContentDescription("返回列表");
        download.setVisibility(GONE);
    }

    private void choose(AttachmentGrid.Action action, Attachment file) {
        if (updating || preview != null) return;
        switch (action) {
            case PREVIEW -> openPreview(file);
            case DOWNLOAD -> actions.downloadAttachment(list, file);
            case DELETE -> confirmRemoval(file);
        }
    }

    private void openPreview(Attachment file) {
        feedback.setVisibility(GONE);
        grid.setVisibility(GONE);
        title.setText(file.displayName());
        title.setContentDescription(file.name());
        back.setContentDescription("返回附件");
        download.setVisibility(VISIBLE);
        preview = new AttachmentPreview(app, ui, file);
        addView(preview, new LayoutParams(-1, 0, 1));
        AttachmentList source = list;
        preview.open(() -> session.attachment(source.books(), source.item(), file.id(), source.version()));
    }

    /** 系统返回和页首返回共用这一层导航，不离开保险库或重新读取整个清单。 */
    boolean closePreview() {
        if (preview == null) return false;
        preview.close();
        removeView(preview);
        preview = null;
        showHeading();
        grid.setVisibility(VISIBLE);
        return true;
    }

    private void confirmRemoval(Attachment file) {
        AlertDialog dialog = new AlertDialog.Builder(app).setTitle("删除附件？")
            .setMessage("将从当前条目中删除“" + file.name() + "”。历史版本仍保留此附件。")
            .setNegativeButton("取消", null)
            .setPositiveButton("删除", (d, i) -> remove(file)).create();
        app.protect(dialog);
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setBackground(ui.ripple(0xffb62c28, 15, 0));
    }

    // 即使同名也只操作用户确认的 ID。写入和刷新分开报错，避免把刷新失败当成删除失败。
    private void remove(Attachment file) {
        AttachmentList source = list;
        updating = true;
        feedback.setVisibility(VISIBLE);
        feedback.setText("正在删除…");
        boolean started = app.work(() -> {
            if (session.bookmarks() != source.books()) throw new VaultException("请重新选择附件。");
            session.removeAttachment(source.item(), file.id(), source.version());
            return null;
        }, ignored -> refreshAfterRemoval(source), false, error -> {
            updating = false;
            feedback.setText(MainActivity.message(error));
        });
        if (!started) {
            updating = false;
            feedback.setText("正在处理其他操作，请稍后重试。");
        }
    }

    private void refreshAfterRemoval(AttachmentList source) {
        app.work(() -> session.attachmentList(source.books(), source.item()), updated -> {
            updating = false;
            feedback.setVisibility(GONE);
            display(updated);
        }, false, error -> {
            grid.setVisibility(GONE);
            feedback.setText("附件已删除，请返回列表后重新打开附件。");
        });
    }

    /** 锁定或退出时一并释放预览解码器与缩略图，不保留返回到旧会话的入口。 */
    void close() {
        if (preview != null) preview.close();
        removeAllViews();
    }
}
