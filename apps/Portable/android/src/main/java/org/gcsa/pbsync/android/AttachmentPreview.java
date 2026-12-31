package org.gcsa.pbsync.android;

import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import org.gcsa.pbsync.SpaceSession.Attachment;

import java.util.Arrays;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.function.IntFunction;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 账号编辑与独立附件页共用全屏预览。解码与翻页串行执行，返回或锁定后丢弃异步结果。 */
final class AttachmentPreview extends LinearLayout {
    private final MainActivity app;
    private final LibraryUi ui;
    private final Attachment file;
    private final ExecutorService renderer = Executors.newSingleThreadExecutor();
    private final FrameLayout content;
    private final LinearLayout navigation;
    private final TextView previous, next, counter;
    private int index;
    private PreviewDocument document; // 仅在 renderer 上访问。

    AttachmentPreview(MainActivity app, LibraryUi ui, Attachment file, Runnable download) {
        super(app);
        this.app = app;
        this.ui = ui;
        this.file = file;
        content = new FrameLayout(app);
        navigation = ui.row();
        navigation.setVisibility(View.GONE);
        counter = ui.text("", ui.captionSize(), MUTED, false);
        counter.setGravity(Gravity.CENTER);
        counter.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        previous = ui.iconButton(Icon.LEFT, "上一页", () -> load(index - 1));
        next = ui.iconButton(Icon.RIGHT, "下一页", () -> load(index + 1));
        navigation.addView(previous, ui.dp(56), ui.dp(48));
        navigation.addView(counter, new LinearLayout.LayoutParams(0, -2, 1));
        navigation.addView(next, ui.dp(56), ui.dp(48));
        setOrientation(VERTICAL);
        setBackgroundColor(SURFACE);
        // 草稿还没有库内文件可供导出，预览只提供返回。
        TextView export = null;
        if (download != null) {
            export = ui.iconButton(Icon.DOWNLOAD, "下载附件", download);
            export.setMinWidth(ui.dp(48));
            export.setMinHeight(ui.dp(48));
        }
        addView(ui.pageHeader(file.displayName(), "返回附件", app::onBackPressed, export));
        addView(ui.divider());
        addView(content, new LayoutParams(-1, 0, 1));
        addView(navigation);
    }

    /** 读取在原会话队列校验，页面可立即返回。读取晚于返回时不能再创建解码任务。 */
    void open(MainActivity.Task<byte[]> read) {
        content.addView(new ProgressBar(app), new FrameLayout.LayoutParams(-2, -2, Gravity.CENTER));
        if (!app.work(read, this::decode, false, error -> failed(MainActivity.message(error)))) {
            failed("正在处理其他操作，请稍后重试。");
        }
    }

    /** 关闭排在当前渲染之后，避免在原生解码器仍使用文件描述符时释放它。 */
    void close() {
        if (renderer.isShutdown()) return;
        content.removeAllViews();
        renderer.execute(() -> { if (document != null) document.close(); });
        renderer.shutdown();
    }

    private void decode(byte[] data) {
        if (renderer.isShutdown()) {
            Arrays.fill(data, (byte) 0);
            return;
        }
        renderer.execute(() -> {
            if (renderer.isShutdown()) {
                Arrays.fill(data, (byte) 0);
                return;
            }
            try {
                document = PreviewDocument.open(app, file.name(), data);
                render(0);
            } catch (Exception | OutOfMemoryError error) {
                failed("无法预览此文件，请检查格式或下载后查看。");
            }
        });
    }

    private void load(int page) {
        if (renderer.isShutdown()) return;
        previous.setEnabled(false);
        next.setEnabled(false);
        content.removeAllViews();
        content.addView(new ProgressBar(app), new FrameLayout.LayoutParams(-2, -2, Gravity.CENTER));
        renderer.execute(() -> render(page));
    }

    // 文档已打开时，单页损坏只影响这一页。保留请求页的位置，允许继续翻页或返回上一页。
    record Rendered(int index, int count, PreviewDocument.Page content) {
        static Rendered read(int index, int count, IntFunction<PreviewDocument.Page> decode) {
            if (index < 0 || index >= count) throw new IndexOutOfBoundsException();
            try {
                return new Rendered(index, count, decode.apply(index));
            } catch (RuntimeException | OutOfMemoryError error) {
                return new Rendered(index, count, null);
            }
        }

        boolean hasPrevious() { return index > 0; }
        boolean hasNext() { return index + 1 < count; }
    }

    // 仅渲染队列访问文档。结果排入主线程后，锁库或关闭页面仍可撤销展示。
    private void render(int page) {
        if (renderer.isShutdown() || document == null) return;
        try {
            Rendered result = Rendered.read(page, document.count(), document::page);
            app.runOnUiThread(() -> showPage(result));
        } catch (RuntimeException | OutOfMemoryError error) {
            failed("无法读取附件页数，请重新打开。");
        }
    }

    private void showPage(Rendered page) {
        if (renderer.isShutdown()) return;
        index = page.index();
        content.removeAllViews();
        PreviewDocument.Page result = page.content();
        if (result == null) {
            showError(page.count() > 1 ? "无法显示此页，可切换到其他页。" : "无法显示此页，请检查文件格式。");
        } else if (result.bitmap() != null) {
            content.setBackgroundColor(CANVAS);
            content.addView(new PreviewImage(app, result.bitmap(), file.name() + "，双击或双指缩放"));
        } else {
            TextView text = ui.text(result.text().isEmpty() ? "空文本文件" : result.text(), ui.bodySize(), INK, false);
            text.setSaveEnabled(false);
            text.setPadding(ui.dp(20), ui.dp(12), ui.dp(20), ui.dp(12));
            text.setLineSpacing(0, 1.3f);
            text.setBreakStrategy(android.text.Layout.BREAK_STRATEGY_SIMPLE);
            content.addView(app.scroll(text));
        }
        navigation.setVisibility(page.count() > 1 ? View.VISIBLE : View.GONE);
        counter.setText((index + 1) + " / " + page.count());
        previous.setEnabled(page.hasPrevious());
        next.setEnabled(page.hasNext());
        previous.setAlpha(page.hasPrevious() ? 1 : .35f);
        next.setAlpha(page.hasNext() ? 1 : .35f);
    }

    private void failed(String message) {
        app.runOnUiThread(() -> {
            if (renderer.isShutdown()) return;
            navigation.setVisibility(View.GONE);
            content.removeAllViews();
            showError(message);
        });
    }

    private void showError(String message) {
        TextView error = ui.text(message, ui.bodySize(), MUTED, false);
        error.setGravity(Gravity.CENTER);
        error.setPadding(ui.dp(20), 0, ui.dp(20), 0);
        content.addView(error);
    }
}
