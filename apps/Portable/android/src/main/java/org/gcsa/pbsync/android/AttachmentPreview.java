package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.util.Arrays;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 一次预览对应一个受保护的窗口。解码与翻页串行执行，关闭后不再接收异步结果。 */
final class AttachmentPreview {
    private final MainActivity app;
    private final LibraryUi ui;
    private final String name;
    private final ExecutorService renderer = Executors.newSingleThreadExecutor();
    private final FrameLayout content;
    private final LinearLayout navigation;
    private final TextView previous, next, counter;
    private AlertDialog dialog;
    private int index;
    private PreviewDocument document; // 仅在 renderer 上访问。

    AttachmentPreview(MainActivity app, LibraryUi ui, String name) {
        this.app = app;
        this.ui = ui;
        this.name = name;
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
    }

    /** 只接收当前解锁会话校验过的字节。关闭、返回和应用锁定共用清理路径。 */
    void show(byte[] data) {
        LinearLayout panel = ui.column();
        panel.addView(content, new LinearLayout.LayoutParams(-1, 0, 1));
        panel.addView(navigation);
        FrameLayout frame = new FrameLayout(app);
        int height = app.getWindow().getDecorView().getHeight();
        frame.addView(panel, -1, Math.max(ui.dp(120), Math.min(height * 7 / 10, height - ui.dp(180))));
        dialog = new AlertDialog.Builder(app).setTitle(name).setView(frame).setNegativeButton("关闭", null).create();
        app.protect(dialog, () -> {
            content.removeAllViews();
            // 关闭排在正在进行的渲染之后，避免在原生解码器使用文件描述符时释放它。
            renderer.execute(() -> { if (document != null) document.close(); });
            renderer.shutdown();
        });
        renderer.execute(() -> {
            if (renderer.isShutdown()) {
                Arrays.fill(data, (byte) 0);
                return;
            }
            try {
                document = PreviewDocument.open(app, name, data);
            } catch (Exception | OutOfMemoryError error) {
                failed();
            }
        });
        load(0);
    }

    private void load(int page) {
        previous.setEnabled(false);
        next.setEnabled(false);
        content.removeAllViews();
        content.addView(new ProgressBar(app), new FrameLayout.LayoutParams(-2, -2, Gravity.CENTER));
        renderer.execute(() -> {
            if (renderer.isShutdown() || document == null) return;
            try {
                int count = document.count();
                PreviewDocument.Page result = document.page(page);
                app.runOnUiThread(() -> {
                    if (!dialog.isShowing()) return;
                    index = page;
                    content.removeAllViews();
                    if (result.bitmap() != null) {
                        content.setBackgroundColor(CANVAS);
                        content.addView(new PreviewImage(app, result.bitmap(), name + "，双击或双指缩放"));
                    } else {
                        TextView text = ui.text(result.text().isEmpty() ? "空文本文件" : result.text(), ui.bodySize(), INK, false);
                        text.setSaveEnabled(false);
                        text.setPadding(ui.dp(20), ui.dp(12), ui.dp(20), ui.dp(12));
                        text.setLineSpacing(0, 1.3f);
                        text.setBreakStrategy(android.text.Layout.BREAK_STRATEGY_SIMPLE);
                        content.addView(app.scroll(text));
                    }
                    navigation.setVisibility(count > 1 ? View.VISIBLE : View.GONE);
                    counter.setText((page + 1) + " / " + count);
                    previous.setEnabled(page > 0);
                    next.setEnabled(page + 1 < count);
                    previous.setAlpha(previous.isEnabled() ? 1 : .35f);
                    next.setAlpha(next.isEnabled() ? 1 : .35f);
                });
            } catch (Exception | OutOfMemoryError error) {
                failed();
            }
        });
    }

    private void failed() {
        app.runOnUiThread(() -> {
            if (!dialog.isShowing()) return;
            navigation.setVisibility(View.GONE);
            content.removeAllViews();
            TextView error = ui.text("无法预览此文件，请检查格式或导出后查看。", ui.bodySize(), MUTED, false);
            error.setGravity(Gravity.CENTER);
            error.setPadding(ui.dp(20), 0, ui.dp(20), 0);
            content.addView(error);
        });
    }
}
