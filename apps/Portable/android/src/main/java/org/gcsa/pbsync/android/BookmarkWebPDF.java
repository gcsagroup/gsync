package org.gcsa.pbsync.android;

import android.app.Activity;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.pdf.PdfDocument;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.View;
import android.view.ViewGroup;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;
import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.InterruptedIOException;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicLong;
import java.util.stream.Collectors;
import org.json.JSONArray;
import org.json.JSONException;

/** 系统 WebView 保留网页画面，原生 PDF 文字按同一组坐标提供搜索与选择。 */
final class BookmarkWebPDF {
    private static final long PAGE_TIMEOUT_MS = TimeUnit.SECONDS.toMillis(60);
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
        private final String layoutScript;
        private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
        private final PdfSelectionFont fonts;
        private final int width, height, pageHeight;
        private final CompletableFuture<Void> complete;
        private final AtomicBoolean cancelled;
        private final AtomicLong lastProgress;
        private final PdfDocument pdf = new PdfDocument();
        private int top, number;
        private boolean closed;

        Pages(WebView web, File target, String layoutScript, PdfSelectionFont fonts, int width, int height, int pageHeight,
              CompletableFuture<Void> complete, AtomicBoolean cancelled, AtomicLong lastProgress) {
            this.web = web;
            this.target = target;
            this.layoutScript = layoutScript;
            this.fonts = fonts;
            textPaint.setColor(Color.WHITE); // 分页边缘的抗锯齿像素也保持与纸张底色一致。
            textPaint.setTextSize(100);
            this.width = width;
            this.height = height;
            this.pageHeight = pageHeight;
            this.complete = complete;
            this.cancelled = cancelled;
            this.lastProgress = lastProgress;
        }

        void next() {
            if (closed || cancelled.get()) return;
            // 到达文档末尾后 Chromium 会夹紧底层画面，显式使用同一滚动位置。
            int lastScreen = Math.max(0, height - web.getHeight());
            web.scrollTo(0, Math.min(top, lastScreen));
            web.postVisualStateCallback(++number, new WebView.VisualStateCallback() {
                @Override public void onComplete(long requestId) {
                    if (closed || cancelled.get()) return;
                    int remaining = Math.min(height - top, pageHeight);
                    int scroll = web.getScrollY();
                    String call = layoutScript + "(" + width + "," + (top - scroll) + "," + remaining + "," +
                        (top + remaining == height) + ")";
                    web.evaluateJavascript(call, result -> {
                        if (closed || cancelled.get()) return;
                        try {
                            JSONArray layout = new JSONArray(result);
                            int advance = layout.getInt(1);
                            if (advance < 1 || advance > remaining || number > 1000) throw new IOException("网页分页失败");
                            drawPage(layout.getJSONArray(2), (float) layout.getDouble(0), scroll, advance);
                            top += advance;
                            lastProgress.set(SystemClock.elapsedRealtime());
                            if (top < height) {
                                web.post(Pages.this::next);
                            } else {
                                try (OutputStream out = Files.newOutputStream(target.toPath())) { pdf.writeTo(out); }
                                close();
                                complete.complete(null);
                            }
                        } catch (JSONException e) {
                            close();
                            complete.completeExceptionally(new IOException("无法读取网页文字排版", e));
                        } catch (Exception e) {
                            close();
                            complete.completeExceptionally(e);
                        }
                    });
                }
            });
        }

        private void drawPage(JSONArray runs, float scale, int scroll, int advance) throws JSONException, IOException {
            PdfDocument.Page sheet = pdf.startPage(new PdfDocument.PageInfo.Builder(595, 842, number).create());
            try {
                Canvas canvas = sheet.getCanvas();
                canvas.drawColor(Color.WHITE);
                canvas.clipRect(18, 18, 577, 18 + advance * 559f / width);
                canvas.translate(18, 18);
                canvas.scale(559f / width, 559f / width);
                canvas.translate(0, -top);

                // 先在真实字框内嵌入文字，再用 WebView 的不透明画面覆盖，保持网页外观。
                canvas.save();
                canvas.translate(0, scroll);
                canvas.scale(scale, scale);
                for (int i = 0; i < runs.length(); i++) drawRun(canvas, runs.getJSONArray(i));
                canvas.restore();
                web.draw(canvas);
            } finally {
                pdf.finishPage(sheet);
            }
        }

        private void drawRun(Canvas canvas, JSONArray run) throws JSONException, IOException {
            String text = run.getString(0);
            textPaint.setTypeface(fonts.forCodePoint(text.codePointAt(0)));
            canvas.save();
            canvas.translate((float) run.getDouble(1), (float) run.getDouble(2));
            // 模板的前进宽度为 100%，基线位于字框高度的 80%。
            canvas.scale((float) run.getDouble(3) / 100f, (float) run.getDouble(4) / 100f);
            canvas.drawText(text, 0, text.length(), 0, 80, textPaint);
            canvas.restore();
        }

        void close() {
            if (!closed) { closed = true; pdf.close(); }
        }
    }

    private static WebView offlineView(Activity owner) {
        FrameLayout root = owner.findViewById(android.R.id.content);
        WebView web = new WebView(owner);
        web.getSettings().setBlockNetworkLoads(true);
        web.getSettings().setJavaScriptEnabled(true);
        web.getSettings().setAllowFileAccess(false);
        web.getSettings().setAllowContentAccess(false);
        web.setBackgroundColor(Color.WHITE);
        web.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
        web.setFocusable(false);
        web.setVerticalScrollBarEnabled(false);
        web.setHorizontalScrollBarEnabled(false);
        int width = Math.round(960 * owner.getResources().getDisplayMetrics().density);
        root.addView(web, 0, new FrameLayout.LayoutParams(width, Math.round(806f * width / 559f)));
        return web;
    }

    private static void dispose(WebView web) {
        if (web == null) return;
        if (web.getParent() instanceof ViewGroup) ((ViewGroup) web.getParent()).removeView(web);
        web.destroy();
    }

    static synchronized int[] missingStyles(Activity owner, String probe) throws InterruptedIOException {
        Handler main = new Handler(Looper.getMainLooper());
        CompletableFuture<int[]> result = new CompletableFuture<>();
        WebView[] holder = new WebView[1];
        main.post(() -> {
            if (result.isDone()) return;
            try {
                WebView web = offlineView(owner);
                holder[0] = web;
                web.setWebViewClient(new WebViewClient() {
                    @Override public void onPageFinished(WebView view, String url) { readUsage(); }
                    private void readUsage() {
                        if (result.isDone()) return;
                        web.evaluateJavascript("window.pbArchiveUsage ? (pbArchiveUsage.checked ? pbArchiveUsage.ids : false) : null", value -> {
                            if (result.isDone()) return;
                            if ("null".equals(value) || value == null) { main.postDelayed(this::readUsage, 60); return; }
                            if ("false".equals(value)) { result.complete(null); return; }
                            try {
                                JSONArray used = new JSONArray(value);
                                int[] ids = new int[used.length()];
                                for (int i = 0; i < ids.length; i++) ids[i] = used.getInt(i);
                                result.complete(ids);
                            } catch (JSONException error) { result.complete(null); }
                        });
                    }
                    @Override public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
                        result.complete(null);
                        return true;
                    }
                });
                web.loadDataWithBaseURL("https://pbsync.invalid/", probe, "text/html", "UTF-8", null);
            } catch (RuntimeException e) { result.complete(null); }
        });
        try { return result.get(10, TimeUnit.SECONDS); }
        catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            throw new InterruptedIOException();
        } catch (TimeoutException | ExecutionException e) { return null; }
        finally {
            result.complete(null);
            main.post(() -> dispose(holder[0]));
        }
    }

    // 下载和解析可以并发。每次只把一份待打印网页接入当前窗口，避免争用绘制资源。
    static synchronized void save(Activity owner, String html, File file) throws Exception {
        if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
        String layoutScript;
        try (BufferedReader source = new BufferedReader(new InputStreamReader(
                owner.getResources().openRawResource(R.raw.pdf_text_layout), StandardCharsets.UTF_8))) {
            layoutScript = source.lines().collect(Collectors.joining("\n"));
        }
        PdfSelectionFont fonts = new PdfSelectionFont(owner);
        Handler main = new Handler(Looper.getMainLooper());
        CompletableFuture<Void> complete = new CompletableFuture<>();
        AtomicBoolean cancelled = new AtomicBoolean();
        AtomicLong lastProgress = new AtomicLong(SystemClock.elapsedRealtime());
        WebView[] holder = new WebView[1];
        Pages[] pages = new Pages[1];
        main.post(() -> {
            if (cancelled.get()) return;
            try {
                WebView web = offlineView(owner);
                holder[0] = web;
                float density = owner.getResources().getDisplayMetrics().density;
                int width = web.getLayoutParams().width, pageHeight = web.getLayoutParams().height;
                web.setWebViewClient(new WebViewClient() {
                    private boolean started;
                    @Override public void onPageFinished(WebView view, String url) {
                        if (!started && !cancelled.get()) waitForLayout();
                    }
                    @Override public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
                        cancelled.set(true);
                        complete.completeExceptionally(new IOException("网页渲染进程已关闭"));
                        return true;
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
                                    pages[0] = new Pages(web, file, layoutScript, fonts, width, height, pageHeight,
                                        complete, cancelled, lastProgress);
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
            // 长文章只要还在输出新页就继续，某页长时间无响应才让出批处理队列。
            while (true) {
                long remaining = PAGE_TIMEOUT_MS - (SystemClock.elapsedRealtime() - lastProgress.get());
                try {
                    complete.get(Math.max(1, remaining), TimeUnit.MILLISECONDS);
                    break;
                } catch (TimeoutException e) {
                    if (SystemClock.elapsedRealtime() - lastProgress.get() >= PAGE_TIMEOUT_MS) throw e;
                }
            }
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
                dispose(holder[0]);
            });
        }
    }
}
