package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.content.Intent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.BaseExpandableListAdapter;
import android.widget.ExpandableListView;
import android.widget.TextView;
import android.widget.Toast;
import android.net.Uri;
import org.gcsa.pbsync.SpaceSession.BookmarkURL;
import java.io.*;
import java.nio.file.Files;
import java.util.*;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.zip.*;

/** 在当前解锁窗口发起单条或批量网页操作，导出只经系统选择器交付。 */
final class BookmarkWebDialog {
    static final int SAVE = 32;
    private static final String[] FORMATS = {"check", "md", "pdf", "html"};
    private static final String[] ACTIONS = {"检查链接", "保存为 Markdown", "保存为 PDF", "保存为 HTML"};
    private final MainActivity owner;
    private final LibraryUi ui;
    private AlertDialog dialog;
    private Runnable cancel = () -> {};
    private File handoff;

    BookmarkWebDialog(MainActivity owner, LibraryUi ui, android.os.Bundle state) {
        this.owner = owner;
        this.ui = ui;
        if (state != null) {
            String name = state.getString("bookmarkExport");
            if (name != null && name.matches("bookmark-save-[a-zA-Z0-9-]+\\.tmp")) {
                File file = new File(owner.getCacheDir(), name);
                if (file.isFile()) handoff = file;
            }
        }
        // 进程被系统回收时，未交付的导出稍后从私有缓存移除。
        File[] stale = owner.getCacheDir().listFiles(file -> !file.equals(handoff) &&
            (file.getName().startsWith("bookmark-pages-") || file.getName().startsWith("bookmark-save-")) &&
            System.currentTimeMillis() - file.lastModified() > TimeUnit.DAYS.toMillis(1));
        if (stale != null) for (File file : stale) discard(file);
    }
    void remember(android.os.Bundle state) {
        if (handoff != null) state.putString("bookmarkExport", handoff.getName());
    }
    private static void discard(File file) {
        File[] children = file.listFiles();
        if (children != null) for (File child : children) discard(child);
        file.delete();
    }
    void close() {
        if (dialog != null) dialog.dismiss();
        cancel.run();
    }

    /** 从条目进入时已有明确范围，直接选择操作。 */
    void tools(List<BookmarkURL> pages) {
        String label = pages.size() == 1 ? "网页工具" : "处理 " + pages.size() + " 个网址";
        dialog = new AlertDialog.Builder(owner).setTitle(label)
            .setItems(ACTIONS, (d, which) -> start(pages, FORMATS[which])).setNegativeButton("取消", null).create();
        owner.protect(dialog);
    }

    void choose(List<BookmarkURL> pages) {
        if (pages.isEmpty()) { toast("收藏夹中没有网址"); return; }
        boolean[] checked = new boolean[pages.size()];
        String[] labels = new String[pages.size()];
        for (int i = 0; i < pages.size(); i++) labels[i] = pages.get(i).title() + "\n" + pages.get(i).url();
        dialog = new AlertDialog.Builder(owner).setTitle("网页工具")
            .setMultiChoiceItems(labels, checked, (d, i, value) -> checked[i] = value)
            .setNeutralButton("全选", null).setNegativeButton("取消", null).setPositiveButton("选择操作", null).create();
        owner.protect(dialog);
        AlertDialog pick = dialog;
        pick.getButton(-3).setOnClickListener(v -> {
            boolean all = true;
            for (boolean value : checked) all &= value;
            Arrays.fill(checked, !all);
            for (int i = 0; i < checked.length; i++) pick.getListView().setItemChecked(i, !all);
            pick.getButton(-3).setText(all ? "全选" : "取消全选");
        });
        pick.getButton(-1).setOnClickListener(v -> {
            List<BookmarkURL> selected = new ArrayList<>();
            for (int i = 0; i < checked.length; i++) if (checked[i]) selected.add(pages.get(i));
            if (selected.isEmpty()) { toast("请勾选网址"); return; }
            pick.dismiss();
            tools(selected);
        });
    }

    private final class ResultList extends BaseExpandableListAdapter {
        final List<BookmarkURL> rows;
        final BookmarkPages.Result[] results;
        ResultList(List<BookmarkURL> rows) {
            this.rows = rows;
            results = new BookmarkPages.Result[rows.size()];
        }
        @Override public int getGroupCount() { return rows.size(); }
        @Override public int getChildrenCount(int g) { return results[g] == null ? 0 : results[g].issues().size(); }
        @Override public BookmarkURL getGroup(int g) { return rows.get(g); }
        @Override public BookmarkPages.MissingResource getChild(int g, int c) { return results[g].issues().get(c); }
        @Override public long getGroupId(int g) { return g; }
        @Override public long getChildId(int g, int c) { return c; }
        @Override public boolean hasStableIds() { return true; }
        @Override public boolean isChildSelectable(int g, int c) { return false; }
        private TextView label(View old, int inset) {
            if (old instanceof TextView) return (TextView) old;
            TextView text = ui.text("", ui.bodySize(), LibraryUi.INK, false);
            text.setPadding(ui.dp(inset), ui.dp(10), ui.dp(16), ui.dp(10));
            return text;
        }
        @Override public View getGroupView(int g, boolean open, View old, ViewGroup parent) {
            TextView text = label(old, 16);
            String summary = results[g] == null ? "等待处理" : results[g].status();
            int count = getChildrenCount(g);
            String toggle = count == 0 ? "" : "\n" + (open ? "收起" : "展开") + "未保存的内容（" + count + " 项）";
            text.setText(getGroup(g).title() + "\n" + summary + toggle);
            return text;
        }
        @Override public View getChildView(int g, int c, boolean last, View old, ViewGroup parent) {
            TextView text = label(old, 32);
            BookmarkPages.MissingResource issue = getChild(g, c);
            text.setText(issue.name() + "\n" + issue.url() + "\n" + issue.explanation());
            text.setTextIsSelectable(true);
            return text;
        }
    }

    private void start(List<BookmarkURL> rows, String format) {
        File directory;
        try { directory = Files.createTempDirectory(owner.getCacheDir().toPath(), "bookmark-pages-").toFile(); }
        catch (IOException error) { toast("无法准备导出文件，请检查剩余空间"); return; }
        BookmarkPages pages = new BookmarkPages(owner);
        ExecutorService pool = Executors.newFixedThreadPool(Math.min(4, rows.size()));
        AtomicInteger next = new AtomicInteger();
        ResultList adapter = new ResultList(rows);
        ExpandableListView view = new ExpandableListView(owner);
        view.setGroupIndicator(null);
        view.setAdapter(adapter);
        view.setOnGroupClickListener((list, item, group, id) -> adapter.getChildrenCount(group) == 0);
        AlertDialog progress = new AlertDialog.Builder(owner).setTitle("网页工具 · 0 / " + rows.size()).setView(view)
            .setNegativeButton("关闭", null).setPositiveButton("保存文件…", null).create();
        dialog = progress;
        List<File> files = new ArrayList<>();
        Map<File,File> imageFolders = new HashMap<>();
        boolean[] closed = {false};
        int[] done = {0};
        cancel = () -> {
            if (closed[0]) return;
            closed[0] = true;
            pool.shutdownNow();
            pages.client.dispatcher().cancelAll();
            // 等工作线程释放文件，再清理本次缓存。
            new Thread(() -> {
                try { pool.awaitTermination(30, TimeUnit.SECONDS); } catch (InterruptedException e) { Thread.currentThread().interrupt(); }
                discard(directory);
            }).start();
        };
        owner.protect(progress, () -> { cancel.run(); cancel = () -> {}; });
        progress.getButton(-1).setEnabled(false);
        progress.getButton(-1).setVisibility(format.equals("check") ? android.view.View.GONE : android.view.View.VISIBLE);
        progress.getButton(-1).setOnClickListener(v -> {
            progress.getButton(-1).setEnabled(false);
            pool.execute(() -> {
                File prepared = null;
                try {
                    prepared = File.createTempFile("bookmark-save-", ".tmp", owner.getCacheDir());
                    String name, mime;
                    if (files.size() == 1 && imageFolders.isEmpty()) {
                        File file = files.get(0); name = file.getName();
                        Files.copy(file.toPath(), prepared.toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING);
                        mime = format.equals("pdf") ? "application/pdf" : format.equals("html") ? "text/html" : "text/markdown";
                    } else {
                        name = "Gsync-网页-" + format + ".zip"; mime = "application/zip";
                        try (ZipOutputStream zip = new ZipOutputStream(new FileOutputStream(prepared))) {
                            for (File file : files) {
                                zip.putNextEntry(new ZipEntry(file.getName())); Files.copy(file.toPath(), zip); zip.closeEntry();
                                File images = imageFolders.get(file);
                                if (images != null) for (File image : Objects.requireNonNull(images.listFiles())) {
                                    zip.putNextEntry(new ZipEntry(images.getName() + "/" + image.getName()));
                                    Files.copy(image.toPath(), zip); zip.closeEntry();
                                }
                            }
                        }
                    }
                    File ready = prepared;
                    owner.runOnUiThread(() -> {
                        if (closed[0]) { ready.delete(); return; }
                        clearHandoff(); handoff = ready;
                        progress.dismiss();
                        Intent intent = new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
                            .setType(mime).putExtra(Intent.EXTRA_TITLE, name);
                        try { owner.startActivityForResult(intent, SAVE); }
                        catch (android.content.ActivityNotFoundException error) { clearHandoff(); toast("系统文件选择器不可用"); }
                    });
                } catch (IOException e) {
                    if (prepared != null) prepared.delete();
                    owner.runOnUiThread(() -> { if (!closed[0]) { toast("无法打包文件"); progress.getButton(-1).setEnabled(true); } });
                }
            });
        });
        for (int w = 0; w < Math.min(4, rows.size()); w++) pool.execute(() -> {
            int i;
            while (!Thread.currentThread().isInterrupted() && (i = next.getAndIncrement()) < rows.size()) {
                int index = i;
                BookmarkURL row = rows.get(i);
                BookmarkPages.Result result;
                try { result = pages.process(row, i, format, directory); }
                catch (InterruptedIOException e) { result = new BookmarkPages.Result("请求超时或已取消", null); }
                catch (java.net.UnknownHostException e) { result = new BookmarkPages.Result("找不到这个网站，请检查网址", null); }
                catch (javax.net.ssl.SSLException e) { result = new BookmarkPages.Result("无法与网站建立安全连接", null); }
                catch (Exception e) {
                    String message = "无法处理这个网页，请检查网络和保存位置";
                    if (e instanceof BookmarkPages.PageFailure) message = e.getMessage();
                    else if (e.getMessage() != null && e.getMessage().contains("CLEARTEXT"))
                        message = "系统已阻止不安全的连接，请使用以 https:// 开头的网址";
                    result = new BookmarkPages.Result(message, null);
                }
                BookmarkPages.Result answer = result;
                owner.runOnUiThread(() -> {
                    if (closed[0]) return;
                    adapter.results[index] = answer;
                    adapter.notifyDataSetChanged();
                    if (answer.file() != null) {
                        files.add(answer.file());
                        if (answer.images() != null) imageFolders.put(answer.file(), answer.images());
                    }
                    progress.setTitle("网页工具 · " + (++done[0]) + " / " + rows.size());
                    if (done[0] == rows.size() && !files.isEmpty()) progress.getButton(-1).setEnabled(true);
                });
            }
        });
    }

    void save(Uri uri) {
        File file = handoff; handoff = null;
        if (file == null) return;
        if (uri == null) { file.delete(); return; }
        new Thread(() -> {
            try {
                try (OutputStream output = owner.getContentResolver().openOutputStream(uri, "wt")) {
                    if (output == null) throw new IOException();
                    Files.copy(file.toPath(), output);
                }
                owner.runOnUiThread(() -> toast("网页文件已保存"));
            } catch (IOException e) { owner.runOnUiThread(() -> toast("保存失败，请检查所选位置")); }
            finally { file.delete(); }
        }).start();
    }
    void clearHandoff() { if (handoff != null) { handoff.delete(); handoff = null; } }
    private void toast(String text) { Toast.makeText(owner, text, Toast.LENGTH_SHORT).show(); }
}
