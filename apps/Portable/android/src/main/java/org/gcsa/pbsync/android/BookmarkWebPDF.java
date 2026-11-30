package org.gcsa.pbsync.android;

import android.app.Activity;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.pdf.PdfDocument;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;
import java.io.File;
import java.io.IOException;
import java.io.InterruptedIOException;
import java.io.OutputStream;
import java.nio.file.Files;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicBoolean;

/** 用系统 WebView 的实际布局和图像绘制可离线查看的 PDF。 */
final class BookmarkWebPDF {
    private static boolean prepared;

    static void prepare() {
        if (!prepared) {
            WebView.enableSlowWholeDocumentDraw();
            prepared = true;
        }
    }

    private static final class Pages {
        private final WebView web;
        private final File target;
        private final int width, height, pageHeight;
        private final CompletableFuture<Void> complete;
        private final AtomicBoolean cancelled;
        private final PdfDocument pdf = new PdfDocument();
        private int top, number;
        private boolean closed;

        Pages(WebView web, File target, int width, int height, int pageHeight,
              CompletableFuture<Void> complete, AtomicBoolean cancelled) {
            this.web = web;
            this.target = target;
            this.width = width;
            this.height = height;
            this.pageHeight = pageHeight;
            this.complete = complete;
            this.cancelled = cancelled;
        }

        void next() {
            if (closed || cancelled.get()) return;
            // 到达文档末尾后 Chromium 会夹紧底层画面，显式使用同一滚动位置。
            int lastScreen = Math.max(0, height - web.getHeight());
            web.scrollTo(0, Math.min(top, lastScreen));
            web.postVisualStateCallback(++number, new WebView.VisualStateCallback() {
                @Override public void onComplete(long requestId) {
                    if (closed || cancelled.get()) return;
                    try {
                        PdfDocument.Page sheet = pdf.startPage(new PdfDocument.PageInfo.Builder(595, 842, number).create());
                        try {
                            Canvas canvas = sheet.getCanvas();
                            canvas.drawColor(Color.WHITE);
                            // WebView 把可见内容绘制在文档坐标中。最后一页只保留本页剩余高度。
                            canvas.clipRect(18, 18, 577, 18 + Math.min(height - top, pageHeight) * 559f / width);
                            canvas.translate(18, 18);
                            canvas.scale(559f / width, 559f / width);
                            canvas.translate(0, -top);
                            web.draw(canvas);
                        } finally { pdf.finishPage(sheet); }
                        top += pageHeight;
                        if (top < height) {
                            web.post(Pages.this::next);
                        } else {
                            try (OutputStream out = Files.newOutputStream(target.toPath())) { pdf.writeTo(out); }
                            close();
                            complete.complete(null);
                        }
                    } catch (Exception e) {
                        close();
                        complete.completeExceptionally(e);
                    }
                }
            });
        }

        void close() {
            if (!closed) { closed = true; pdf.close(); }
        }
    }

    // 下载和解析可以并发。每次只把一份待打印网页接入当前窗口，避免争用绘制资源。
    static synchronized void save(Activity owner, String html, File file) throws Exception {
        if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
        Handler main = new Handler(Looper.getMainLooper());
        CompletableFuture<Void> complete = new CompletableFuture<>();
        AtomicBoolean cancelled = new AtomicBoolean();
        WebView[] holder = new WebView[1];
        Pages[] pages = new Pages[1];
        main.post(() -> {
            if (cancelled.get()) return;
            try {
                FrameLayout root = owner.findViewById(android.R.id.content);
                WebView web = new WebView(owner);
                holder[0] = web;
                web.getSettings().setBlockNetworkLoads(true);
                web.getSettings().setAllowFileAccess(false);
                web.getSettings().setAllowContentAccess(false);
                web.setBackgroundColor(Color.WHITE);
                web.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
                web.setFocusable(false);
                web.setVerticalScrollBarEnabled(false);
                web.setHorizontalScrollBarEnabled(false);
                float density = owner.getResources().getDisplayMetrics().density;
                int width = Math.round(960 * density);
                int pageHeight = Math.round(806f * width / 559f);
                root.addView(web, 0, new FrameLayout.LayoutParams(width, pageHeight));
                web.setWebViewClient(new WebViewClient() {
                    private boolean started;
                    @Override public void onPageFinished(WebView view, String url) {
                        if (!started && !cancelled.get()) waitForLayout();
                    }
                    private void waitForLayout() {
                        if (started || cancelled.get() || complete.isDone()) return;
                        web.postVisualStateCallback(0, new WebView.VisualStateCallback() {
                            @Override public void onComplete(long requestId) {
                                if (started || cancelled.get() || complete.isDone()) return;
                                try {
                                    int height = Math.round(web.getContentHeight() * density);
                                    if (height < 1 || web.getWidth() == 0 || web.getHeight() == 0) {
                                        main.postDelayed(() -> waitForLayout(), 60);
                                        return;
                                    }
                                    if ((long) height > 1000L * pageHeight) throw new IOException("网页分页失败");
                                    started = true;
                                    pages[0] = new Pages(web, file, width, height, pageHeight, complete, cancelled);
                                    pages[0].next();
                                } catch (Exception e) {
                                    complete.completeExceptionally(e);
                                }
                            }
                        });
                    }
                });
                web.loadDataWithBaseURL("https://pbsync.invalid/", html, "text/html", "UTF-8", null);
            } catch (Exception e) {
                complete.completeExceptionally(e);
            }
        });
        try {
            complete.get(60, TimeUnit.SECONDS);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            throw new InterruptedIOException();
        } catch (TimeoutException e) {
            throw new IOException("网页排版超时", e);
        } catch (ExecutionException e) {
            Throwable cause = e.getCause();
            if (cause instanceof IOException) throw (IOException) cause;
            throw new IOException("无法生成网页 PDF", cause);
        } finally {
            cancelled.set(true);
            main.post(() -> {
                if (pages[0] != null) pages[0].close();
                WebView web = holder[0];
                if (web == null) return;
                web.stopLoading();
                if (web.getParent() instanceof ViewGroup) ((ViewGroup) web.getParent()).removeView(web);
                web.destroy();
            });
        }
    }
}
