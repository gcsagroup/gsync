package org.gcsa.pbsync.android;

import android.graphics.Bitmap;
import android.text.TextUtils;
import android.text.format.Formatter;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.AbsListView;
import android.widget.BaseAdapter;
import android.widget.GridView;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.SpaceSession.Attachment;
import org.gcsa.pbsync.SpaceSession.AttachmentList;

import java.util.HashMap;
import java.util.Map;
import java.util.function.BiConsumer;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 一次条目修订对应一组附件卡片。触屏上操作常显，图片按可见范围读取，末尾固定提供添加入口。 */
final class AttachmentGrid extends GridView {
    enum Action { PREVIEW, DOWNLOAD, DELETE }

    private final MainActivity app;
    private final LibraryUi ui;
    private final SpaceSession session;
    private final AttachmentList list;
    private final Runnable add;
    private final BiConsumer<Action, Attachment> choose;
    private final Map<String, Bitmap> thumbnails = new HashMap<>();
    private boolean loading;

    AttachmentGrid(MainActivity app, LibraryUi ui, SpaceSession session, AttachmentList list, Runnable add,
                   BiConsumer<Action, Attachment> choose) {
        super(app);
        this.app = app;
        this.ui = ui;
        this.session = session;
        this.list = list;
        this.add = add;
        this.choose = choose;
        setPadding(ui.dp(16), ui.dp(16), ui.dp(16), ui.dp(20));
        setClipToPadding(false);
        setColumnWidth(ui.dp(148));
        setNumColumns(AUTO_FIT);
        setStretchMode(STRETCH_COLUMN_WIDTH);
        setHorizontalSpacing(ui.dp(12));
        setVerticalSpacing(ui.dp(12));
        setSelector(android.R.color.transparent);
        setAdapter(new Tiles());
        setOnScrollListener(new OnScrollListener() {
            @Override public void onScrollStateChanged(AbsListView view, int state) {}
            @Override public void onScroll(AbsListView view, int start, int visible, int total) {
                loadVisibleImage();
            }
        });
    }

    // 一次只向会话队列提交一张可见图片，避免远端库的整页下载阻塞用户操作。
    // 缓存随页面和修订销毁，失败时保留类型标记，滚动不反复重试损坏的文件。
    private void loadVisibleImage() {
        if (loading || !isShown() || !isAttachedToWindow()) return;
        int last = Math.min(getLastVisiblePosition(), list.files().size() - 1);
        for (int i = getFirstVisiblePosition(); i <= last; i++) {
            Attachment file = list.files().get(i);
            if (!PreviewDocument.isImage(file.name()) || thumbnails.containsKey(file.id())) continue;
            loading = true;
            app.loadThumbnail(() -> session.attachment(list.books(), list.item(), file.id(), list.version()), image -> {
                loading = false;
                if (!isAttachedToWindow()) return;
                thumbnails.put(file.id(), image);
                if (image != null) {
                    ImageView art = findViewWithTag(file.id());
                    if (art != null) art.setImageBitmap(image);
                }
                loadVisibleImage();
            });
            break;
        }
    }

    @Override protected void onDetachedFromWindow() {
        thumbnails.clear();
        super.onDetachedFromWindow();
    }

    private final class Tiles extends BaseAdapter {
        @Override public int getCount() { return list.files().size() + 1; }
        @Override public Attachment getItem(int index) {
            return index == list.files().size() ? null : list.files().get(index);
        }
        @Override public long getItemId(int index) { return index; }

        @Override public View getView(int index, View recycled, ViewGroup parent) {
            Attachment file = getItem(index);
            LinearLayout tile = file == null ? addTile() : fileTile(file);
            // 图文和操作区共用稳定的行高，放大系统字号时为文件名和大小额外留出空间。
            float scale = Math.max(1, getResources().getConfiguration().fontScale);
            tile.setLayoutParams(new AbsListView.LayoutParams(-1, ui.dp(140 + 44 * scale)));
            return tile;
        }
    }

    private LinearLayout addTile() {
        LinearLayout tile = ui.column();
        tile.setGravity(Gravity.CENTER);
        tile.setBackground(ui.ripple(0xffeff8f5, 16, 0xffc8e4dc));
        TextView plus = ui.icon(Icon.NEW, 28, ACCENT);
        plus.setBackground(ui.shape(TINT, 24, 0));
        tile.addView(plus, ui.dp(48), ui.dp(48));
        TextView label = ui.text("添加附件", ui.bodySize(), ACCENT, true);
        label.setPadding(0, ui.dp(10), 0, 0);
        label.setGravity(Gravity.CENTER);
        tile.addView(label, -1, -2);
        tile.setContentDescription("添加附件");
        tile.setFocusable(true);
        tile.setOnClickListener(v -> add.run());
        return tile;
    }

    private LinearLayout fileTile(Attachment file) {
        LinearLayout tile = ui.column();
        tile.setBackground(ui.shape(SURFACE, 16, BORDER));
        LinearLayout details = ui.column();
        details.setGravity(Gravity.CENTER_HORIZONTAL);
        details.setPadding(ui.dp(10), ui.dp(12), ui.dp(10), ui.dp(8));
        details.addView(artwork(file), new LinearLayout.LayoutParams(-1, 0, 1));
        TextView title = ui.text(file.name(), ui.bodySize(), INK, true);
        title.setSingleLine();
        title.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        title.setGravity(Gravity.CENTER);
        title.setPadding(0, ui.dp(7), 0, 0);
        details.addView(title, -1, -2);
        String size = Formatter.formatShortFileSize(app, file.size());
        TextView caption = ui.text(size, ui.captionSize(), MUTED, false);
        caption.setGravity(Gravity.CENTER);
        details.addView(caption, -1, -2);
        tile.addView(details, new LinearLayout.LayoutParams(-1, 0, 1));

        LinearLayout.LayoutParams divider = new LinearLayout.LayoutParams(-1, ui.dp(0.65f));
        divider.setMargins(ui.dp(12), 0, ui.dp(12), 0);
        tile.addView(ui.divider(), divider);
        LinearLayout actions = ui.row();
        actions.setGravity(Gravity.CENTER);
        if (PreviewDocument.supports(file.name())) {
            OnClickListener preview = v -> choose.accept(Action.PREVIEW, file);
            details.setBackground(ui.ripple(0, 16, 0));
            details.setOnClickListener(preview);
            TextView button = ui.text("预览", ui.bodySize(), ACCENT, true);
            button.setContentDescription("预览 · " + file.name());
            button.setGravity(Gravity.CENTER);
            button.setBackground(ui.ripple(0, 14, 0));
            button.setFocusable(true);
            button.setOnClickListener(preview);
            actions.addView(button, new LinearLayout.LayoutParams(0, -1, 1));
        }
        // 按可用操作数均分整行，不能预览的文件也保留等宽的下载和删除触控区。
        actions.addView(ui.iconButton(Icon.DOWNLOAD, "下载附件 · " + file.name(),
            () -> choose.accept(Action.DOWNLOAD, file)), new LinearLayout.LayoutParams(0, -1, 1));
        TextView remove = ui.iconButton(Icon.TRASH, "删除附件 · " + file.name(),
            () -> choose.accept(Action.DELETE, file));
        remove.setTextColor(0xffb62c28);
        actions.addView(remove, new LinearLayout.LayoutParams(0, -1, 1));
        tile.addView(actions, -1, ui.dp(48));
        return tile;
    }

    private View artwork(Attachment file) {
        if (PreviewDocument.isImage(file.name())) {
            ImageView image = new ImageView(app);
            image.setScaleType(ImageView.ScaleType.FIT_CENTER);
            image.setSaveEnabled(false);
            image.setTag(file.id());
            Bitmap thumbnail = thumbnails.get(file.id());
            if (thumbnail != null) image.setImageBitmap(thumbnail);
            else image.setImageResource(android.R.drawable.ic_menu_gallery);
            return image;
        }
        return new AttachmentFileIcon(app, file.name());
    }
}
