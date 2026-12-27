package org.gcsa.pbsync.android;

import android.graphics.Bitmap;
import android.graphics.drawable.InsetDrawable;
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
import org.gcsa.pbsync.SpaceSession.Attachment;
import org.gcsa.pbsync.SpaceSession.AttachmentSource;

import java.util.HashMap;
import java.util.Map;
import java.util.List;
import java.util.function.BiConsumer;
import java.util.function.Function;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 一次条目修订对应一组附件卡片。触屏上操作常显，图片按可见范围读取，末尾固定提供添加入口。 */
final class AttachmentGrid extends GridView {
    enum Action { PREVIEW, DOWNLOAD, DELETE }
    enum Mode { PAGE, INLINE, DRAFT }

    private final MainActivity app;
    private final LibraryUi ui;
    private final List<Attachment> files;
    private final Function<Attachment, AttachmentSource> source;
    private final boolean draft;
    private final Runnable add;
    private final BiConsumer<Action, Attachment> choose;
    private final Map<String, Bitmap> thumbnails = new HashMap<>();
    private boolean loading;
    private final boolean inline;
    private final android.graphics.Rect viewport = new android.graphics.Rect();
    private final android.view.ViewTreeObserver.OnScrollChangedListener onScroll = this::loadVisibleImage;

    /** 草稿和库内卡片仅共享展示，缩略图和预览均从调用方提供的同一来源读取。 */
    AttachmentGrid(MainActivity app, LibraryUi ui, List<Attachment> files, Function<Attachment, AttachmentSource> source,
                   Mode mode, Runnable add,
                   BiConsumer<Action, Attachment> choose) {
        super(app);
        this.app = app;
        this.ui = ui;
        this.files = files;
        this.source = source;
        draft = mode == Mode.DRAFT;
        inline = mode != Mode.PAGE;
        this.add = add;
        this.choose = choose;
        setPadding(ui.dp(16), ui.dp(inline ? 4 : 16), ui.dp(16), ui.dp(20));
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

    // 内嵌时只由账号页滚动。附件上限 100 件，按行测量实际总高，避免两层滚动抢手势。
    @Override protected void onMeasure(int width, int height) {
        super.onMeasure(width, inline ? MeasureSpec.makeMeasureSpec(0x00ffffff, MeasureSpec.AT_MOST) : height);
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        if (inline) {
            getViewTreeObserver().addOnScrollChangedListener(onScroll);
            // 首屏能直接看到卡片时也要在父滚动容器布局完成后检查可见范围。
            post(this::loadVisibleImage);
        }
    }

    @Override protected void onVisibilityChanged(View changedView, int visibility) {
        super.onVisibilityChanged(changedView, visibility);
        if (visibility == VISIBLE && isAttachedToWindow()) post(this::loadVisibleImage);
    }

    // 一次只向会话队列提交一张可见图片，避免远端库的整页下载阻塞用户操作。
    // 缓存随页面和修订销毁，失败时保留类型标记，滚动不反复重试损坏的文件。
    private void loadVisibleImage() {
        if (loading || !isShown() || !isAttachedToWindow()) return;
        if (inline && !getLocalVisibleRect(viewport)) return;
        int last = Math.min(getLastVisiblePosition(), files.size() - 1);
        for (int i = getFirstVisiblePosition(); i <= last; i++) {
            if (inline) {
                View tile = getChildAt(i - getFirstVisiblePosition());
                if (tile == null || tile.getBottom() <= viewport.top || tile.getTop() >= viewport.bottom) continue;
            }
            Attachment file = files.get(i);
            if (!PreviewDocument.isImage(file.name()) || thumbnails.containsKey(file.id())) continue;
            loading = true;
            app.loadThumbnail(source.apply(file)::read, image -> {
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
        if (inline) getViewTreeObserver().removeOnScrollChangedListener(onScroll);
        thumbnails.clear();
        super.onDetachedFromWindow();
    }

    private final class Tiles extends BaseAdapter {
        @Override public int getCount() { return files.size() + 1; }
        @Override public Attachment getItem(int index) {
            return index == files.size() ? null : files.get(index);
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
        TextView plus = ui.icon(Icon.NEW, ACCENT);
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
        details.setPadding(ui.dp(10), ui.dp(12), ui.dp(10), ui.dp(5));
        details.addView(artwork(file), new LinearLayout.LayoutParams(-1, 0, 1));
        TextView title = ui.text(file.displayName(), ui.bodySize(), INK, true);
        title.setContentDescription(file.name());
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

        if (PreviewDocument.supports(file.name())) {
            // 图片、文件名和大小共用一个预览热区，下载与删除独立响应，避免一次点击触发两个动作。
            details.setBackground(ui.ripple(0, 16, 0));
            details.setContentDescription("预览附件 · " + file.name() + "，" + size);
            details.setFocusable(true);
            details.setOnClickListener(v -> choose.accept(Action.PREVIEW, file));
        }
        LinearLayout actions = ui.row();
        actions.setGravity(Gravity.CENTER);
        actions.setPadding(0, 0, 0, ui.dp(4));
        if (!draft) {
            actions.addView(cardAction(Icon.DOWNLOAD, "下载附件 · " + file.name(), ACCENT, 0xffeaf6f2,
                () -> choose.accept(Action.DOWNLOAD, file)), ui.dp(56), ui.dp(48));
        }
        LinearLayout.LayoutParams remove = new LinearLayout.LayoutParams(ui.dp(56), ui.dp(48));
        if (!draft) remove.setMarginStart(ui.dp(12));
        actions.addView(cardAction(Icon.TRASH, (draft ? "移除附件 · " : "删除附件 · ") + file.name(), 0xffb62c28, 0xfffdf0ef,
            () -> choose.accept(Action.DELETE, file)), remove);
        tile.addView(actions, -1, -2);
        return tile;
    }

    // 只把底色向内收，实际按钮仍有 48dp 高。两块独立热区之间留空，减少误触删除。
    private TextView cardAction(Icon icon, String label, int color, int fill, Runnable click) {
        TextView button = ui.iconButton(icon, label, click);
        button.setTextColor(color);
        button.setBackground(new InsetDrawable(ui.ripple(fill, 11, 0), 0, ui.dp(6), 0, ui.dp(6)));
        return button;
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
