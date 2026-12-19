package org.gcsa.pbsync.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.hardware.biometrics.BiometricPrompt;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.CancellationSignal;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.ScrollView;
import android.widget.TextView;
import org.gcsa.pbsync.DavStorage;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.SpaceSession.Entry;

import org.gcsa.pbsync.RemoteVault;
import org.gcsa.pbsync.RevisionBackend;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import javax.crypto.Cipher;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 保险库首屏和当前解锁会话。保险库读写在单一工作线程执行，助手网络由独立会话管理，离开应用即锁定。 */
public final class MainActivity extends Activity {
    private static final int PICK_VAULT = 21;
    private static final int PICK_DIRECTORY = 22;
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private VaultLocations locations;
    private VaultFileActions fileActions;
    private final RecoveryKeyExport recoveryExport = new RecoveryKeyExport();
    private SpaceSession session;
    private LibraryUi ui;
    private VaultLandingView landing;
    private String chosenFile;
    private BiometricUnlock biometric;
    private BookmarkWebDialog webTools;
    private CancellationSignal biometricPrompt;
    private AlertDialog protectedDialog;
    private long sessionEpoch;
    private boolean active;
    private TextView status, count, empty;
    private EditText search;
    private EntryRows rowAdapter;
    private Button nextPage;
    private final java.util.Map<String,Entry> folderTrail=new java.util.HashMap<>();
    private boolean globalRows;
    private long directoryGeneration=-1;
    private List<Entry> allRows = java.util.Collections.emptyList();
    private boolean bookmarks = true;
    private enum Page { LIBRARY, SYNC, ASSISTANT }
    private Page currentPage = Page.LIBRARY;
    private AssistantPage assistant;
    private boolean trash;
    private boolean busy;
    private String folder;
    private String searchQuery = "";
    private String notice = "";
    private String libraryName = "";

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        BookmarkWebPDF.prepare();
        ui = new LibraryUi(this);
        webTools = new BookmarkWebDialog(this, state);
        biometric = new BiometricUnlock(this);
        locations = new VaultLocations(this);
        fileActions = new VaultFileActions(this,locations);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS | WindowManager.LayoutParams.FLAG_SECURE);
        getWindow().setStatusBarColor(CANVAS);
        getWindow().setNavigationBarColor(SURFACE);
        getWindow().getDecorView().setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR);
        if (Build.VERSION.SDK_INT >= 33) setRecentsScreenshotEnabled(false);
        show();
    }

    @Override protected void onStart() {
        super.onStart();
        active = true;
    }

    @Override protected void onStop() {
        active = false;
        lock();
        if (protectedDialog != null) protectedDialog.dismiss();
        show();
        super.onStop();
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        webTools.remember(state);
    }

    @Override protected void onDestroy() {
        SpaceSession opening = session;
        worker.execute(() -> { if (opening != null) opening.close(); });
        if (isFinishing()) webTools.clearHandoff();
        worker.shutdown();
        super.onDestroy();
    }

    boolean currentBooks(){ return bookmarks; }
    private String libraryTitle(boolean collection) { return collection ? "收藏夹" : "密码库"; }

    private void switchSpace(boolean value) {
        if (busy || (currentPage == Page.LIBRARY && bookmarks == value)) return;
        dismissKeyboard();
        if (bookmarks != value) {
            try { if (session != null) session.select(value); }
            catch (Exception error) { setStatus(message(error)); return; }
            bookmarks = value;
            folder = null;
            trash = false;
            searchQuery = "";
            allRows = java.util.Collections.emptyList();
            folderTrail.clear();
        }
        selectPage(Page.LIBRARY);
    }

    private void lock() {
        webTools.close();
        if (assistant != null) assistant.close();
        assistant = null;
        sessionEpoch++;
        cancelBiometric();
        SpaceSession closing = session;
        if (closing != null) worker.execute(closing::close);
        session = null;
        chosenFile = null;
        currentPage = Page.LIBRARY;
        folder = null;
        trash = false;
        searchQuery = "";
        notice = "";
        allRows = java.util.Collections.emptyList();
        folderTrail.clear();
    }

    /** 切换页面仅替换内容，保留原目录和本次解锁的对话。 */
    private void selectPage(Page target) {
        if (busy || session == null) return;
        cancelBiometric();
        dismissKeyboard();
        notice = "";
        if (target == Page.ASSISTANT && assistant == null) {
            try {
                assistant = new AssistantPage(this, ui, session, locations.recent(), session.storage().identity());
            } catch (Exception error) { setStatus(message(error)); return; }
        }
        currentPage = target;
        show(true);
    }

    void show() { show(false); }

    private void show(boolean animate) {
        rowAdapter = null;
        search = null;
        LinearLayout screen = ui.column();
        screen.setBackgroundColor(CANVAS);
        screen.setFocusableInTouchMode(true);

        if(session==null) {
            screen.addView(lockedContent(),new LinearLayout.LayoutParams(-1,-1));
            setContentView(screen);
            screen.requestFocus();
            return;
        }
        landing = null;
        LinearLayout page = ui.column();
        screen.addView(page, new LinearLayout.LayoutParams(-1, 0, 1f));
        page.addView(header());

        if (currentPage == Page.ASSISTANT) {
            page.setBackgroundColor(SURFACE);
            page.addView(assistant.view(), new LinearLayout.LayoutParams(-1, 0, 1f));
        } else if (currentPage == Page.SYNC) {
            page.addView(scroll(syncContent()), new LinearLayout.LayoutParams(-1, 0, 1f));
        } else {
            try {
                showLibrary(page);
            } catch (Exception error) {
                setStatus(message(error));
            }
        }

        screen.addView(ui.divider());
        LinearLayout navigation = ui.row();
        navigation.setPadding(dp(9), 0, dp(9), 0);
        navigation.setBackgroundColor(SURFACE);
        addTab(navigation, R.drawable.nav_star, R.drawable.nav_star_filled, "收藏夹",
            currentPage == Page.LIBRARY && bookmarks, () -> switchSpace(true));
        addTab(navigation, R.drawable.nav_key, R.drawable.nav_key_filled, "密码库",
            currentPage == Page.LIBRARY && !bookmarks, () -> switchSpace(false));
        addTab(navigation, R.drawable.nav_sync, R.drawable.nav_sync_filled, "同步",
            currentPage == Page.SYNC, () -> selectPage(Page.SYNC));
        addTab(navigation, R.drawable.nav_chat, R.drawable.nav_chat_filled, "AI 助手",
            currentPage == Page.ASSISTANT, () -> selectPage(Page.ASSISTANT));
        screen.addView(navigation);
        setContentView(screen);
        if (animate) {
            page.setAlpha(0.5f);
            page.setTranslationY(dp(6));
            page.animate().alpha(1).translationY(0).setDuration(170).start();
        }
        screen.requestFocus();
    }

    private void addTab(LinearLayout bar, int normal, int active, String title, boolean selected, Runnable action) {
        bar.addView(ui.nav(selected ? active : normal, title, selected, () -> {
            if (!selected) action.run();
        }), new LinearLayout.LayoutParams(0, -2, 1));
    }

    private View header() {
        LinearLayout header = ui.column();
        header.setPadding(dp(20), dp(6), dp(12), dp(12));
        LinearLayout bar = ui.row();
        String heading = switch (currentPage) {
            case SYNC -> "同步";
            case ASSISTANT -> "AI 助手";
            case LIBRARY -> trash ? "回收站" : libraryTitle(bookmarks);
        };
        TextView title = ui.text(heading, TITLE_SP, INK, true);
        title.setAccessibilityHeading(true);
        bar.addView(title, new LinearLayout.LayoutParams(0, -2, 1));
        if (currentPage == Page.ASSISTANT) {
            bar.addView(ui.iconButton(Icon.SETTINGS, "模型设置", assistant::settings), dp(48), dp(48));
        }
        Button lock = ui.button("", false, () -> {
            if (busy) return;
            dismissKeyboard();
            lock();
            show();
        });
        ui.iconAction(lock, Icon.LOCK, "锁定");
        lock.setBackground(ui.ripple(0, 16, 0));
        bar.addView(lock, dp(48), dp(48));
        header.addView(bar);
        status = ui.text("", 14, MUTED, false);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        status.setPadding(0, dp(4), 0, 0);
        header.addView(status, new LinearLayout.LayoutParams(-1, -2));
        updateStatus();
        return header;
    }

    private void updateStatus() {
        if (status == null) return;
        String label = notice;
        if (label.isEmpty() && currentPage == Page.LIBRARY && session != null) {
            label = libraryName.replaceFirst("(?i)\\.gsync$", "");
            if (VaultLocations.remote(locations.recent())) label += "  ·  WebDAV";
        }
        status.setMaxLines(notice.isEmpty() ? 1 : 3);
        status.setEllipsize(android.text.TextUtils.TruncateAt.END);
        status.setText(label);
        status.setVisibility(label.isEmpty() ? View.GONE : View.VISIBLE);
    }

    void setStatus(String label) {
        notice = label;
        updateStatus();
    }

    private LinearLayout paddedContent() {
        LinearLayout view = ui.column();
        view.setPadding(dp(22), 0, dp(22), dp(20));
        return view;
    }

    private ScrollView scroll(View content) {
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.addView(content);
        return scroll;
    }

    private void addAction(LinearLayout group, String label, boolean primary, Runnable operation) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, -2);
        p.topMargin = dp(10);
        group.addView(ui.button(label, primary, operation), p);
    }

    private LinearLayout card() {
        LinearLayout view = ui.column();
        view.setBackground(ui.shape(SURFACE, 21, BORDER));
        view.setPadding(dp(17), dp(16), dp(17), dp(17));
        return view;
    }

    private View lockedContent() {
        String target = chosenFile == null ? locations.recent() : chosenFile;
        boolean known = !target.isEmpty();
        landing = new VaultLandingView(this, ui);
        LinearLayout panel = landing.body;
        Button open = ui.button("打开保险库", !known, this::chooseLocal);
        Button create = ui.button("新建保险库", false, this::chooseDirectory);
        Button remote = ui.button("连接 WebDAV", false, () -> connect(VaultLocations.remote(target) ? target : "", null));
        if (known) {
            landing.location(target,open);
            EditText master = input("主密码或恢复密钥", "", true);
            Runnable unlock = () -> {
                if (busy || master.length() == 0) return;
                char[] password = take(master);
                if (VaultLocations.remote(target)) {
                    if (locations.hasLogin(target)) openRemote(target, null, null, password, false);
                    else connect(target, password, false);
                } else openLocal(target, password, false);
            };
            master.setImeOptions(EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
            master.setOnEditorActionListener((field, action, event) -> {
                if (action != EditorInfo.IME_ACTION_DONE) return false;
                unlock.run();
                return true;
            });
            landing.credentials(master,ui.button("解锁",true,unlock));
            if (!VaultLocations.remote(target) && biometric.available() && biometric.configured(target)) {
                addAction(panel, "使用生物识别解锁", false, () -> promptBiometric(false, target));
            }
        } else {
            landing.primary(open);
        }
        status = ui.text("", 14, 0xff8b3b2b, false);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        panel.addView(status);
        updateStatus();
        landing.alternatives(create, remote);
        return landing;
    }

    /** 远端库直接读写 WebDAV。恢复到空目录是一次性操作，独立于当前库的读写。 */
    private View syncContent() {
        LinearLayout content = paddedContent();
        String location = locations.recent();
        boolean remote = VaultLocations.remote(location);
        LinearLayout current = card();
        current.addView(ui.text(remote ? "WebDAV 保险库" : "本地保险库", 16, INK, true));
        // 应用私有路径不能由用户直接浏览，仅展示库名；外部位置保留可识别的地址。
        String display = location.startsWith(locations.directory().toString() + "/")
            ? "应用保险库目录 / " + new java.io.File(location).getName() : Uri.decode(location);
        TextView path = ui.text(display, 13, MUTED, false);
        path.setPadding(0, dp(6), 0, 0);
        current.addView(path);
        if (remote) addAction(current, "刷新远端数据", false, () -> {
            SpaceSession opened = session;
            work(() -> opened.storage().generation(), ignored -> setStatus("已刷新远端数据"));
        });
        content.addView(current);
        LinearLayout backups = card();
        backups.addView(ui.text("备份与恢复", 16, INK, true));
        addAction(backups, "完整备份", true, () -> fileActions.backup(session, true));
        addAction(backups, "恢复到新保险库", false, () -> fileActions.backup(session, false));
        if (!remote) addAction(backups, "恢复到空 WebDAV 目录", false, () -> connect("", null, true));
        content.addView(backups, sectionSize());
        LinearLayout security = card();
        security.addView(ui.text("解锁与安全", 16, INK, true));
        if (!remote && (biometric.available() || biometric.configured(location))) {
            if (biometric.configured(location)) {
                addAction(security, "关闭生物识别解锁", false, () -> work(() -> {
                    biometric.remove(location);
                    return null;
                }, ignored -> { setStatus(""); show(); }));
            } else addAction(security, "启用生物识别解锁", false, () -> promptBiometric(true, location));
        }
        addAction(security, "保存恢复密钥", false, this::verifyRecoveryPassword);
        content.addView(security, sectionSize());
        return content;
    }

    private LinearLayout.LayoutParams sectionSize() {
        LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(-1, -2);
        size.topMargin = dp(14);
        return size;
    }

    private void showLibrary(LinearLayout page) throws Exception {
        libraryName = session.name();
        updateStatus();
        LinearLayout toolbar = ui.column();
        toolbar.setPadding(dp(22), 0, dp(22), dp(4));
        toolbar.addView(searchBar());
        LinearLayout actions = ui.row();
        actions.setPadding(0, dp(10), 0, dp(7));
        View location = locationControl();
        actions.addView(location, new LinearLayout.LayoutParams(0, -2, 1));
        if (!trash) {
            Button add = ui.button(bookmarks ? "新增收藏" : "新增账号", true,
                () -> edit(null, bookmarks ? "bookmark" : "login"));
            LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-2, -2);
            p.leftMargin = dp(7);
            actions.addView(add, p);
        }
        actions.addView(ui.iconButton(Icon.MORE, "空间操作", this::showSpaceActions),
            new LinearLayout.LayoutParams(dp(48), dp(48)));
        toolbar.addView(actions);
        count = ui.text("", 13, MUTED, false);
        count.setPadding(0, 0, 0, dp(8));
        toolbar.addView(count);
        page.addView(toolbar);

        android.widget.FrameLayout listShell = new android.widget.FrameLayout(this);
        ListView list = new ListView(this);
        list.setDivider(null);
        list.setPadding(dp(22), 0, dp(22), dp(12));
        list.setClipToPadding(false);
        list.setItemsCanFocus(true);
        list.setVerticalScrollBarEnabled(false);
        rowAdapter = new EntryRows();
        list.setAdapter(rowAdapter);
        listShell.addView(list, new android.widget.FrameLayout.LayoutParams(-1, -1));
        empty = ui.text("", 15, MUTED, false);
        empty.setGravity(Gravity.CENTER);
        empty.setPadding(dp(26), dp(10), dp(26), dp(34));
        listShell.addView(empty, new android.widget.FrameLayout.LayoutParams(-1, -1));
        page.addView(listShell, new LinearLayout.LayoutParams(-1, 0, 1));
        nextPage=ui.button("显示更多收藏",false,()->loadRows(true));
        nextPage.setVisibility(View.GONE);
        page.addView(nextPage);
        refreshRows();
    }

    private View locationControl() throws Exception {
        if (trash) {
            return ui.button("返回条目", false, () -> {
                if (busy) return;
                trash = false;
                searchQuery = "";
                show();
            });
        }
        if (folder == null) return ui.text(bookmarks ? "全部收藏" : "登录条目", 16, INK, true);
        Entry current = folderSummary();
        if (current == null) return ui.button("返回根目录", false, () -> changeFolder(null));
        LinearLayout location = ui.row();
        TextView caret = ui.icon(Icon.LEFT, 21, ACCENT);
        location.addView(caret, new LinearLayout.LayoutParams(dp(25), dp(46)));
        TextView label = ui.text(current.title(), 15, ACCENT, true);
        label.setSingleLine(true);
        label.setEllipsize(android.text.TextUtils.TruncateAt.END);
        location.addView(label, new LinearLayout.LayoutParams(0, -2, 1));
        location.setMinimumHeight(dp(46));
        location.setContentDescription("返回上一级，共享目录 " + current.title());
        location.setOnClickListener(view -> changeFolder(current.parent()));
        location.setBackground(ui.ripple(CANVAS, 13, 0));
        return location;
    }

    private View searchBar() {
        LinearLayout container = ui.row();
        container.setBackground(ui.shape(SURFACE, 15, BORDER));
        container.setPadding(dp(12), 0, dp(3), 0);
        container.addView(ui.icon(Icon.SEARCH, 21, MUTED), new LinearLayout.LayoutParams(dp(28), dp(48)));
        search = new EditText(this);
        search.setTextSize(15);
        search.setSingleLine(true);
        search.setTextColor(INK);
        search.setHintTextColor(MUTED);
        search.setPadding(dp(4), 0, 0, 0);
        search.setBackgroundColor(android.graphics.Color.TRANSPARENT);
        search.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        search.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        search.setHint(bookmarks ? "搜索标题、网址" : "搜索标题、用户名或网址");
        search.setText(searchQuery);
        container.addView(search, new LinearLayout.LayoutParams(0, dp(50), 1));
        TextView clear = ui.iconButton(Icon.CLOSE, "清除搜索", () -> search.setText(""));
        clear.setVisibility(searchQuery.isEmpty() ? View.GONE : View.VISIBLE);
        container.addView(clear, new LinearLayout.LayoutParams(dp(48), dp(48)));
        search.addTextChangedListener(new android.text.TextWatcher() {
            public void beforeTextChanged(CharSequence text, int start, int count, int after) {}
            public void onTextChanged(CharSequence text, int start, int before, int count) {
                searchQuery = text.toString();
                clear.setVisibility(text.length() == 0 ? View.GONE : View.VISIBLE);
                if (bookmarks && !trash && globalRows==searchQuery.trim().isEmpty()) loadRows(false);
                else filterRows();
            }
            public void afterTextChanged(android.text.Editable text) {}
        });
        return container;
    }

    private void showSpaceActions() {
        if (busy) return;
        List<String> actions = new ArrayList<>();
        if (!trash && bookmarks) { actions.add("新建文件夹"); actions.add("网页工具"); }
        actions.add(trash ? "返回条目" : "回收站");
        protect(new AlertDialog.Builder(this).setTitle(libraryTitle(bookmarks))
            .setItems(actions.toArray(new String[0]), (dialog, which) -> {
                String action = actions.get(which);
                if (action.equals("新建文件夹")) edit(null, "folder");
                else if (action.equals("网页工具")) {
                    SpaceSession current = session;
                    if (current != null) work(current::bookmarkURLs, webTools::choose, false);
                }
                else {
                    trash = !trash;
                    searchQuery = "";
                    dismissKeyboard();
                    show();
                }
            }).create());
    }

    private void changeFolder(String id) {
        if (busy) return;
        dismissKeyboard();
        for(Entry row:allRows) if(row.id().equals(id)) folderTrail.put(id,row);
        folder = id;
        searchQuery = "";
        show();
    }

    private void refreshRows() throws Exception {
        loadRows(false);
    }

    // 目录读取 64 行，额外一行用于控制续页入口。搜索范围变化时重新读取相应索引。
    private record DirectoryResult(List<Entry> rows,long generation,boolean continuing) {}
    private void loadRows(boolean append) {
        if(rowAdapter==null || busy) return;
        SpaceSession current=session;
        boolean global=!bookmarks || trash || !searchQuery.trim().isEmpty(), deleted=trash;
        String parent=folder;
        Entry after=append && !allRows.isEmpty()?allRows.get(allRows.size()-1):null;
        long savedGeneration=directoryGeneration;
        work(()->{
            if(global) return new DirectoryResult(current.entries(deleted),-1,false);
            long generation=current.storage().generation();
            boolean continuing=after!=null && savedGeneration==generation;
            var result=current.directory(parent,continuing?after:null,65);
            if(generation!=current.storage().generation()) throw new java.io.IOException("读取期间保险库已变化，请刷新目录。");
            return new DirectoryResult(result,generation,continuing);
        },result->{
            globalRows=global;
            if(!java.util.Objects.equals(folder,parent) || trash!=deleted || global!=(!bookmarks || trash || !searchQuery.trim().isEmpty())) { loadRows(false); return; }
            var page=result.rows(); directoryGeneration=result.generation();
            boolean more=!global && page.size()>64;
            List<Entry> next=result.continuing()?new ArrayList<>(allRows):new ArrayList<>();
            next.addAll(more?page.subList(0,64):page);
            allRows=next;
            nextPage.setVisibility(more?View.VISIBLE:View.GONE);
            filterRows();
        },false);
    }

    private Entry folderSummary() {
        return folderTrail.get(folder);
    }

    private void filterRows() {
        if (rowAdapter == null) return;
        String query = searchQuery.trim().toLowerCase(java.util.Locale.ROOT);
        List<Entry> visible = new ArrayList<>();
        for (Entry entry : allRows) {
            if (query.isEmpty()) {
                if (!trash && !java.util.Objects.equals(folder, entry.parent())) continue;
            } else {
                String words = (entry.title() + "\n" + entry.url() + "\n" + entry.username())
                    .toLowerCase(java.util.Locale.ROOT);
                if (!words.contains(query)) continue;
            }
            visible.add(entry);
        }
        rowAdapter.rows = visible;
        rowAdapter.notifyDataSetChanged();
        count.setText(query.isEmpty() ? visible.size() + " 项" : "找到 " + visible.size() + " 项");
        empty.setText(!query.isEmpty() ? "没有匹配的条目" : trash ? "回收站为空" : "此处还没有条目");
        empty.setVisibility(visible.isEmpty() ? View.VISIBLE : View.GONE);
    }

    private void dismissKeyboard() {
        View focused = getCurrentFocus();
        if (focused != null) getSystemService(android.view.inputmethod.InputMethodManager.class)
            .hideSoftInputFromWindow(focused.getWindowToken(), 0);
    }

    @Override public void onBackPressed() {
        if (busy) return;
        if (currentPage != Page.LIBRARY || trash || folder != null || !searchQuery.isEmpty()) {
            dismissKeyboard();
            if (currentPage != Page.LIBRARY) { selectPage(Page.LIBRARY); return; }
            else if (!searchQuery.isEmpty()) searchQuery = "";
            else if (trash) trash = false;
            else {
                Entry current = folderSummary();
                folder = current == null ? null : current.parent();
            }
            show();
        } else super.onBackPressed();
    }

    private final class EntryRows extends android.widget.BaseAdapter {
        List<Entry> rows = java.util.Collections.emptyList();

        @Override public int getCount() { return rows.size(); }
        @Override public Entry getItem(int position) { return rows.get(position); }
        @Override public long getItemId(int position) { return position; }

        @Override public View getView(int position, View view, android.view.ViewGroup parent) {
            Entry row = getItem(position);
            ItemRow holder = view == null ? new ItemRow() : (ItemRow) view.getTag();
            holder.bind(row);
            return holder.shell;
        }
    }

    private final class ItemRow {
        final LinearLayout shell = ui.column();
        final LinearLayout open = ui.row();
        final LinearLayout labels = ui.column();
        final TextView title = ui.text("", 15, INK, true);
        final TextView detail = ui.text("", 13, MUTED, false);
        final TextView icon = ui.badge(Icon.BOOKMARK, 21, ACCENT, TINT);
        Entry item;
        final TextView menu = ui.iconButton(Icon.MORE, "", () -> choose(item));

        ItemRow() {
            LinearLayout row = ui.row();
            row.setBackground(ui.shape(SURFACE, 17, BORDER));
            open.setMinimumHeight(dp(70));
            open.setPadding(dp(12), dp(9), dp(5), dp(9));
            open.setBackground(ui.ripple(0x00000000, 16, 0));
            open.setFocusable(true);
            open.setOnClickListener(view -> {
                if (busy) return;
                if (trash) choose(item);
                else if (item.kind().equals("folder")) changeFolder(item.id());
                else edit(item, item.kind());
            });
            open.addView(icon, new LinearLayout.LayoutParams(dp(43), dp(43)));
            title.setSingleLine(true);
            title.setEllipsize(android.text.TextUtils.TruncateAt.END);
            detail.setSingleLine(true);
            detail.setEllipsize(android.text.TextUtils.TruncateAt.END);
            labels.addView(title);
            labels.addView(detail);
            LinearLayout.LayoutParams text = new LinearLayout.LayoutParams(0, -2, 1);
            text.leftMargin = dp(11);
            open.addView(labels, text);
            row.addView(open, new LinearLayout.LayoutParams(0, -2, 1));
            row.addView(menu, new LinearLayout.LayoutParams(dp(48), dp(50)));
            LinearLayout.LayoutParams item = new LinearLayout.LayoutParams(-1, -2);
            item.bottomMargin = dp(7);
            shell.addView(row, item);
            shell.setTag(this);
        }

        void bind(Entry value) {
            item = value;
            Icon emblem = item.kind().equals("folder") ? Icon.FOLDER
                : item.kind().equals("login") ? Icon.ACCOUNT : bookmarks ? Icon.WEBSITE : Icon.FILE;
            icon.setText(new String(Character.toChars(emblem.code)));
            title.setText(item.title());
            String sub = item.kind().equals("folder") ? "文件夹"
                : item.kind().equals("login") && !item.username().isEmpty() ? item.username() : item.url();
            detail.setText(sub);
            detail.setVisibility(sub.isEmpty() ? View.GONE : View.VISIBLE);
            open.setContentDescription(item.title() + (sub.isEmpty() ? "" : "，" + sub));
            menu.setContentDescription(item.title() + " · 更多操作");
        }
    }

    private void chooseLocal() {
        if (busy) return;
        java.io.File[] files = locations.directory().toFile().listFiles(f -> f.isFile() && VaultLocations.hasVaultSuffix(f.getName()));
        if (files == null || files.length == 0) { pick(); return; }
        Arrays.sort(files);
        String[] names = new String[files.length + 1];
        for (int i = 0; i < files.length; i++) names[i] = files[i].getName();
        names[files.length] = "浏览其他位置…";
        new AlertDialog.Builder(this).setTitle("打开保险库").setItems(names, (d, which) -> {
            if (which == files.length) pick(); else selectLocal(files[which].getPath());
        }).show();
    }

    private void pick() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION |
            Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(intent, PICK_VAULT);
    }

    private void chooseDirectory() {
        if (busy) return;
        new AlertDialog.Builder(this).setTitle("保存位置")
            .setItems(new String[]{"应用保险库目录", "选择本地目录…"}, (d, which) -> {
                if (which==0) { createLocal(null); return; }
                Intent intent=new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
                intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION |
                    Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
                startActivityForResult(intent,PICK_DIRECTORY);
            }).show();
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == RecoveryKeyExport.REQUEST) {
            recoveryExport.selected(result, data);
            recoveryExport.resume(this, locations.recent(), session);
            return;
        }
        if(fileActions.result(request,result,data,session)) return;
        if (request == BookmarkWebDialog.SAVE) webTools.save(result == RESULT_OK && data != null ? data.getData() : null);
        if ((request == PICK_VAULT || request == PICK_DIRECTORY) && result == RESULT_OK && data != null && data.getData() != null) {
            Uri uri = data.getData();
            try {
                int rights = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
                getContentResolver().takePersistableUriPermission(uri, rights & data.getFlags());
                if (request == PICK_DIRECTORY) createLocal(uri.toString());
                else selectLocal(uri.toString());
            } catch (SecurityException denied) { setStatus("文件提供方未授予持久读写权限。"); }
        }
    }

    char[] take(EditText field) {
        char[] result = new char[field.length()];
        field.getText().getChars(0, result.length, result, 0);
        field.getText().clear();
        return result;
    }

    // 选中的路径仅供当前首屏重试，解锁成功后才交给 enter 保存为最近位置。
    private void selectLocal(String location) {
        chosenFile = location;
        notice = "";
        show();
    }

    private void createLocal(String location) {
        if (busy) return;
        LinearLayout fields = fields();
        EditText name = input("文件名", "", false);
        EditText master = input("保险库主密码", "", true);
        addField(fields, name, "文件名");
        addField(fields, master, "主密码");
        EditText confirm = input("确认主密码", "", true);
        addField(fields, confirm, "确认主密码");
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle("新建保险库")
            .setView(scroll(fields)).setNegativeButton("取消", null).setPositiveButton("创建", null).create();
        protect(dialog);
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(view -> {
            if (busy) return;
            if (master.length() == 0 || !android.text.TextUtils.equals(master.getText(), confirm.getText())) {
                master.setError("请输入主密码并确认两次输入一致"); return;
            }
            String target;
            try { target = locations.newLocation(location,name.getText().toString()); }
            catch (Exception error) { name.setError(message(error)); return; }
            char[] password = take(master); confirm.getText().clear();
            dialog.dismiss();
            openLocal(target, password, true);
        });
    }

    private SpaceSession bind(RevisionBackend backend) throws Exception {
        try { return new SpaceSession(backend, getFilesDir().toPath(), bookmarks); }
        catch (Exception error) { backend.close(); throw error; }
    }

    private void enter(String location, SpaceSession opened) {
        chosenFile = null;
        session = opened;
        locations.remember(location);
        notice = "";
        currentPage = Page.LIBRARY;
        if (recoveryExport.resume(this, location, opened)) return;
        if(fileActions.resume(opened)) return;
        show();
    }

    private void openLocal(String target, char[] password, boolean create) {
        openSession(create ? "正在创建保险库" : "正在解锁保险库", () -> {
            try {
                Path path = locations.resolve(target);
                return bind(create ? SqlVault.create(this, path, password) : SqlVault.unlock(path, password));
            } finally {
                Arrays.fill(password, '\0');
            }
        }, opened -> {
            enter(target, opened);
            if (create) showRecoveryKey(opened, "");
        });
    }

    /** 旧库也能补存密钥。复验在现有串行后台队列执行，锁屏会使返回失效。 */
    private void verifyRecoveryPassword() {
        if (busy || session==null) return;
        SpaceSession opened=session;
        EditText input=input("保险库主密码","",true);
        LinearLayout content=fields();
        addField(content,input,"保险库主密码");
        protect(new AlertDialog.Builder(this).setTitle("保存恢复密钥").setView(scroll(content))
            .setNegativeButton("取消",null).setPositiveButton("验证",(dialog,which)->{
                char[] password=take(input);
                work(()->{
                    try { opened.storage().verifyMasterPassword(password); return true; }
                    finally { Arrays.fill(password,'\0'); }
                }, ignored->{ setStatus(""); showRecoveryKey(opened, ""); });
            }).create());
    }

    /** 创建、主密码复验和文件选择器共用同一面板；关闭或锁定时清除显示的密钥。 */
    void showRecoveryKey(SpaceSession opened, String feedback) {
        if (opened != session) return;
        try {
            byte[] key=opened.deviceKey();
            TextView value=ui.text("",15,INK,false);
            try { value.setText(java.util.Base64.getEncoder().encodeToString(key)); }
            finally { Arrays.fill(key,(byte)0); }
            value.setTypeface(android.graphics.Typeface.MONOSPACE);
            value.setTextIsSelectable(true);
            LinearLayout content=fields();
            content.addView(ui.text("此密钥可解锁保险库。导出的 TXT 文件为明文，请妥善保管。",15,MUTED,false));
            value.setPadding(0,dp(16),0,dp(8));
            content.addView(value);
            AlertDialog dialog=new AlertDialog.Builder(this).setTitle("保存恢复密钥")
                .setView(scroll(content)).setPositiveButton("我已保存",null).create();
            TextView result = ui.text(feedback, 14, MUTED, false);
            result.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
            LinearLayout actions = ui.row();
            actions.addView(ui.button("复制", false, () -> {
                try { RecoveryKeyExport.copy(this, value.getText()); result.setText("已复制"); }
                catch (RuntimeException error) { result.setText("复制失败，请重试"); }
            }), new LinearLayout.LayoutParams(0, -2, 1));
            LinearLayout.LayoutParams saveSize = new LinearLayout.LayoutParams(0, -2, 1);
            saveSize.leftMargin = dp(8);
            actions.addView(ui.button("保存到文件", false, () -> {
                try { recoveryExport.choose(this, locations.recent(), opened); dialog.dismiss(); }
                catch (Exception error) { result.setText("无法打开文件选择器"); }
            }), saveSize);
            content.addView(actions);
            content.addView(result);
            protect(dialog, () -> value.setText(""));
        } catch (Exception error) { setStatus(message(error)); }
    }

    private void cancelBiometric() {
        CancellationSignal pending = biometricPrompt;
        biometricPrompt = null;
        if (pending != null) pending.cancel();
    }

    private void promptBiometric(boolean enable, String location) {
        if (busy || biometricPrompt != null || (session != null) != enable) return;
        SpaceSession opened = session;
        CancellationSignal signal = new CancellationSignal();
        try {
            Cipher cipher = enable ? biometric.encryption(location) : biometric.decryption(location);
            biometricPrompt = signal;
            biometric.authenticate(enable ? "启用生物识别解锁" : "解锁保险库", cipher, signal,
                () -> { if (biometricPrompt == signal) cancelBiometric(); },
                new BiometricPrompt.AuthenticationCallback() {
                    @Override public void onAuthenticationError(int code, CharSequence message) {
                        if (biometricPrompt != signal) return;
                        biometricPrompt = null;
                        if (code != BiometricPrompt.BIOMETRIC_ERROR_CANCELED
                                && code != BiometricPrompt.BIOMETRIC_ERROR_USER_CANCELED) {
                            setStatus("生物识别未完成，可使用主密码。");
                        }
                    }
                    @Override public void onAuthenticationSucceeded(BiometricPrompt.AuthenticationResult result) {
                        if (biometricPrompt != signal || isDestroyed()) return;
                        biometricPrompt = null;
                        Cipher verified = result.getCryptoObject() == null ? null : result.getCryptoObject().getCipher();
                        if (verified == null || session != opened) return;
                        completeBiometric(enable, location, opened, verified);
                    }
                });
        } catch (Exception error) {
            if (biometricPrompt == signal) cancelBiometric();
            setStatus(enable ? "本机无法启用生物识别解锁。"
                : "本机生物识别密钥不可用。请使用主密码解锁，或从同步页关闭后重新启用。");
        }
    }

    private void completeBiometric(boolean enable, String location, SpaceSession opened, Cipher cipher) {
        Task<SpaceSession> verify = () -> {
            byte[] key = null;
            try {
                key = enable ? opened.deviceKey() : biometric.read(location, cipher);
                if (enable) {
                    biometric.save(location, cipher, key);
                    return opened;
                }
                return bind(SqlVault.open(locations.resolve(location), null, key));
            } catch (Exception error) {
                throw new java.io.IOException(enable ? "本机未能保存生物识别设置。"
                    : "生物识别无法打开此保险库，请使用主密码。");
            } finally {
                if (key != null) Arrays.fill(key, (byte) 0);
            }
        };
        java.util.function.Consumer<SpaceSession> finish = result -> {
            if (!enable) { enter(location, result); return; }
            notice = "已启用本机生物识别解锁";
            if(!fileActions.resume(result)) show();
        };
        if (enable) work(verify, finish);
        else openSession("正在解锁保险库", verify, finish);
    }

    private void connect(String initial,char[] supplied) { connect(initial,supplied,false); }
    private void connect(String initial, char[] supplied,boolean restore) {
        if (busy) return;
        LinearLayout fields = fields();
        EditText address = input("HTTPS WebDAV 目录", initial, false);
        EditText user = input("WebDAV 用户名", "", false);
        EditText secret = input("WebDAV 密码", "", true);
        EditText master = input("保险库主密码", "", true);
        if (supplied != null) { master.setText(supplied, 0, supplied.length); Arrays.fill(supplied, '\0'); }
        addField(fields, address, "WebDAV 目录");
        addField(fields, user, "用户名");
        addField(fields, secret, "WebDAV 密码");
        master.setHint(restore ? "保险库主密码" : "主密码或恢复密钥");
        addField(fields, master, restore ? "保险库主密码" : "解锁凭据");
        CheckBox remember = new CheckBox(this);
        remember.setText("在本机记住 WebDAV 登录信息");
        if(!restore) fields.addView(remember);
        EditText confirm=input("确认目标主密码","",true);
        if(restore) addField(fields,confirm,"确认目标主密码");
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle(restore?"恢复到空 WebDAV 目录":"连接 WebDAV").setView(scroll(fields))
            .setNegativeButton("取消",null).setPositiveButton(restore?"恢复":"连接",(d,w)->{
                String target=address.getText().toString().trim(), username=user.getText().toString();
                if(!restore) { openRemote(target,username,take(secret),take(master),remember.isChecked()); return; }
                if(master.length()==0 || !android.text.TextUtils.equals(master.getText(),confirm.getText())) {
                    setStatus("目标主密码与确认不一致。"); return;
                }
                char[] login=take(secret), key=take(master); confirm.getText().clear();
                SpaceSession source=session;
                mutate(()->{
                    try { RemoteVault.restore(new DavStorage(target,username,login),key,source.storage()); }
                    finally { Arrays.fill(login,(char)0); Arrays.fill(key,(char)0); }
                });
            }).create();
        protect(dialog);
    }

    /** 远端后端只接收 HTTP 传输，只有服务器确认解锁后才能记住地址和访问凭据。 */
    private void openRemote(String url, String user, char[] secret, char[] master, boolean remember) {
        openSession("正在连接 WebDAV", () -> {
            char[] access = secret;
            try {
                String username = user;
                if (access == null) {
                    String[] pair = locations.login(url);
                    username = pair[0];
                    access = pair[1].toCharArray();
                }
                DavStorage transport = new DavStorage(url, username, access);
                SpaceSession opened = bind(new RemoteVault(transport, master));
                try {
                    if (user != null) locations.storeLogin(url, username, access, remember);
                    return opened;
                } catch (Exception error) { opened.close(); throw error; }
            } finally {
                if (access != null) Arrays.fill(access, '\0');
                Arrays.fill(master, '\0');
            }
        }, opened -> enter(url, opened));
    }

    private void choose(Entry row) {
        if (busy) return;
        List<String> actions = new ArrayList<>();
        List<Runnable> operations = new ArrayList<>();
        if (trash) {
            actions.add("恢复条目");
            operations.add(() -> mutate(() -> session.restoreItem(row.id())));
        } else {
            if (row.kind().equals("folder")) {
                actions.add("打开文件夹");
                operations.add(() -> changeFolder(row.id()));
            }
            if (bookmarks && row.kind().equals("bookmark") && !row.url().trim().isEmpty()) {
                actions.add("在浏览器打开");
                operations.add(() -> openBookmark(row.url()));
                actions.add("复制网址");
                operations.add(() -> {
                    try {
                        getSystemService(android.content.ClipboardManager.class).setPrimaryClip(
                            android.content.ClipData.newPlainText("网址", row.url()));
                        setStatus("网址已复制");
                    } catch (RuntimeException error) { setStatus("无法复制网址"); }
                });
                actions.add("网页工具");
                operations.add(() -> webTools.tools(java.util.Collections.singletonList(new SpaceSession.BookmarkURL(row.title(), row.url()))));
            }
            actions.add("附件");
            operations.add(()->fileActions.attachments(session,row.id(),bookmarks));
            actions.add(row.editable() ? "查看与编辑" : "查看条目");
            operations.add(() -> edit(row, row.kind()));
            if (bookmarks) {
                actions.add("上移");
                operations.add(() -> mutate(() -> session.move(row.id(), -1)));
                actions.add("下移");
                operations.add(() -> mutate(() -> session.move(row.id(), 1)));
            }
            actions.add("移到回收站");
            operations.add(() -> protect(new AlertDialog.Builder(this).setTitle("移到回收站？")
                .setMessage(row.title()).setNegativeButton("取消", null)
                .setPositiveButton("移到回收站", (d, w) -> mutate(() -> session.delete(row.id()))).create()));
        }
        protect(new AlertDialog.Builder(this).setTitle(row.title())
            .setItems(actions.toArray(new String[0]), (d, w) -> operations.get(w).run()).create());
    }

    /** 只交给浏览器普通网页，不从导入的收藏启动任意应用协议。 */
    private void openBookmark(String url) {
        okhttp3.HttpUrl page = okhttp3.HttpUrl.parse(url);
        if (page == null || !page.username().isEmpty() || !page.password().isEmpty()) {
            setStatus("不支持此网址");
            return;
        }
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(page.toString())).addCategory(Intent.CATEGORY_BROWSABLE));
        } catch (android.content.ActivityNotFoundException | SecurityException error) {
            setStatus("无法打开浏览器");
        }
    }

    private void edit(Entry selected, String kind) {
        if (busy) return;
        SpaceSession current = session;
        boolean needFolders=bookmarks;
        work(()->new EditorData(selected==null?null:current.draft(selected.id()),needFolders?current.storage().folders():java.util.Collections.emptyList()),
            data->showEditor(data.draft(),kind,data.folders()),false);
    }
    private record EditorData(SpaceSession.Draft draft,List<Entry> folders) {}
    private void showEditor(SpaceSession.Draft draft, String kind,List<Entry> directoryOptions) {
        Entry row = draft == null ? null : draft.entry();
        try {
            LinearLayout fields = fields();
            EditText title = input("标题", row == null ? "" : row.title(), false);
            EditText url = input("网址", row == null ? "" : row.url(), false);
            EditText username = input("用户名", row == null ? "" : row.username(), false);
            EditText password = input("密码", row == null ? "" : row.password(), true);
            EditText notes = input("备注", row == null ? "" : row.notes(), false);
            addField(fields, title, "标题");
            if (!kind.equals("folder")) addField(fields, url, "网址");
            if (kind.equals("login")) {
                addField(fields, username, "用户名");
                addPasswordField(fields, password);
            }
            notes.setSingleLine(false);
            notes.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE);
            notes.setMaxLines(4);
            addField(fields, notes, "备注");
            List<Entry> folders = new ArrayList<>();
            android.widget.Spinner destination = new android.widget.Spinner(this);
            if (bookmarks) {
                List<String> names = new ArrayList<>();
                names.add("根目录");
                int current = 0;
                String selectedParent = row == null ? folder : row.parent();
                for (Entry entry : directoryOptions) {
                    if (!entry.kind().equals("folder") || (row != null && row.id().equals(entry.id()))) continue;
                    folders.add(entry);
                    names.add(entry.title());
                    if (entry.id().equals(selectedParent)) current = names.size() - 1;
                }
                destination.setAdapter(new android.widget.ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, names));
                destination.setSelection(current);
                fields.addView(ui.text("所在目录", 13, MUTED, true));
                fields.addView(destination);
            }
            AlertDialog.Builder builder = new AlertDialog.Builder(this).setTitle(row == null ? "新建条目" : row.title())
                .setView(scroll(fields)).setNegativeButton("关闭", null);
            if (row != null && !row.editable()) {
                disableEditor(fields);
                protect(builder.create());
                return;
            }
            builder.setPositiveButton("保存", null);
            AlertDialog dialog = builder.create();
            protect(dialog);
            // 保存失败时字段仍在安全窗口内；回执丢失后按钮只核对原提交，不会再建一条密码。
            Button submit = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
            SpaceSession current = session;
            class Submission implements View.OnClickListener {
                RemoteVault.Pending pending;
                @Override public void onClick(View view) {
                    if (busy) return;
                    int index = destination.getSelectedItemPosition() - 1;
                    String parent = index >= 0 ? folders.get(index).id() : null;
                    String name = title.getText().toString(), link = url.getText().toString();
                    String account = username.getText().toString(), value = password.getText().toString(), memo = notes.getText().toString();
                    dialog.setCancelable(false);
                    dialog.getButton(AlertDialog.BUTTON_NEGATIVE).setEnabled(false);
                    work(() -> {
                        if (pending != null) {
                            if (!current.confirmed(pending)) throw new java.io.IOException("远端历史中尚未找到本次提交，请稍后再核对。");
                        } else current.save(row == null ? null : row.id(), kind, name, link, account,
                            value, memo, parent, draft == null ? null : draft.version());
                        return null;
                    }, ignored -> {
                        password.getText().clear();
                        dialog.dismiss();
                        setStatus("已保存");
                        show();
                    }, true, error -> {
                        if (error instanceof RemoteVault.Pending unconfirmed) {
                            pending = unconfirmed;
                            submit.setText("核对提交");
                            disableEditor(fields);
                        }
                        dialog.setTitle(message(error));
                        Button cancel = dialog.getButton(AlertDialog.BUTTON_NEGATIVE);
                        cancel.setEnabled(true);
                        cancel.setOnClickListener(v -> new AlertDialog.Builder(MainActivity.this)
                            .setMessage("关闭后不能恢复当前会话中的草稿。").setNegativeButton("继续编辑", null)
                            .setPositiveButton("关闭", (d, w) -> dialog.dismiss()).show());
                    });
                }
            }
            submit.setOnClickListener(new Submission());
        } catch (Exception error) { setStatus(message(error)); }
    }

    void mutate(Mutation action) {
        work(() -> { action.run(); return null; }, ignored -> {
            setStatus("已保存");
            show();
        });
    }

    /** 进度跟随本次解锁任务；后台锁定后旧回调由 work 的会话代次检查丢弃。 */
    private void openSession(String label, Task<SpaceSession> action, java.util.function.Consumer<SpaceSession> done) {
        VaultLandingView origin = landing;
        if (busy || origin == null) return;
        View input = getCurrentFocus();
        dismissKeyboard();
        origin.setActivity(label);
        work(action, result -> {
            origin.setActivity(null);
            done.accept(result);
        }, false, error -> {
            origin.setActivity(null);
            setStatus(message(error));
            if (input instanceof EditText && input.isShown()) input.requestFocus();
        });
    }

    private <T> void work(Task<T> action, java.util.function.Consumer<T> done) {
        work(action, done, true);
    }

    // 返回是否已入队，文件选择器回调据此处理与目录加载重叠的情况。
    <T> boolean work(Task<T> action, java.util.function.Consumer<T> done, boolean showProgress) {
        return work(action, done, showProgress, error -> setStatus(message(error)));
    }

    <T> boolean work(Task<T> action, java.util.function.Consumer<T> done, boolean showProgress,
                          java.util.function.Consumer<Exception> failed) {
        if (busy) return false;
        busy = true;
        long epoch = sessionEpoch;
        if (showProgress) setStatus("正在处理…");
        worker.execute(() -> {
            try {
                T result = action.run();
                runOnUiThread(() -> {
                    busy = false;
                    if (!isDestroyed() && active && epoch == sessionEpoch) done.accept(result);
                    else if (result instanceof SpaceSession opened) opened.close();
                });
            } catch (Exception error) {
                runOnUiThread(() -> {
                    busy = false;
                    if (!isDestroyed() && active && epoch == sessionEpoch) failed.accept(error);
                });
            }
        });
        return true;
    }

    void protect(AlertDialog dialog) { protect(dialog, () -> {}); }
    void protect(AlertDialog dialog,Runnable clear) {
        protectedDialog = dialog;
        dialog.setOnDismissListener(d -> {
            clear.run();
            if (protectedDialog == dialog) protectedDialog = null;
        });
        dialog.setCanceledOnTouchOutside(false);
        dialog.getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        dialog.show();
    }

    private String message(Exception error) {
        if (error instanceof java.io.IOException && error.getMessage() != null) return error.getMessage();
        return "操作未完成，请检查文件、网络和解锁材料。";
    }

    LinearLayout fields() {
        LinearLayout layout = ui.column();
        layout.setPadding(dp(20), dp(3), dp(20), dp(12));
        return layout;
    }

    // 待核对提交和只读条目需禁用整行，包含密码输入框旁的显隐按钮。
    private static void disableEditor(View view) {
        view.setEnabled(false);
        if (view instanceof android.view.ViewGroup group) {
            for (int i = 0; i < group.getChildCount(); i++) disableEditor(group.getChildAt(i));
        }
    }

    /** 显隐只改变这个编辑框的显示方式，保留选区，不改变密码输入类型或写入系统剪贴板。 */
    private void addPasswordField(LinearLayout fields, EditText password) {
        Button eye = ui.new PasswordEye(password,"密码");
        eye.setBackground(ui.ripple(TINT,12,0));
        eye.setTextSize(22);
        addFieldLabel(fields, password, "密码");
        LinearLayout row = ui.row();
        row.addView(password, new LinearLayout.LayoutParams(0, -2, 1));
        LinearLayout.LayoutParams trailing = new LinearLayout.LayoutParams(dp(48), dp(48));
        trailing.leftMargin = dp(6);
        row.addView(eye, trailing);
        fields.addView(row);
        PasswordGenerator.attach(ui, fields, password);
    }

    void addField(LinearLayout layout, EditText field, String label) {
        addFieldLabel(layout, field, label);
        layout.addView(field, new LinearLayout.LayoutParams(-1, -2));
    }

    private void addFieldLabel(LinearLayout layout, EditText field, String label) {
        TextView title = ui.text(label, 13, MUTED, true);
        title.setPadding(0, dp(8), 0, 0);
        field.setId(View.generateViewId());
        title.setLabelFor(field.getId());
        layout.addView(title);
    }

    EditText input(String hint, String value, boolean secret) {
        EditText text = new EditText(this);
        text.setHint(hint);
        text.setTextColor(INK);
        text.setHintTextColor(MUTED);
        text.setTextSize(15);
        text.setMinimumHeight(dp(48));
        text.setSingleLine(true);
        text.setInputType(InputType.TYPE_CLASS_TEXT |
            (secret ? InputType.TYPE_TEXT_VARIATION_PASSWORD : InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS));
        // 切换密码输入类型后恢复系统 UI 字体，避免提示文字跟随默认等宽字体。
        text.setTypeface(android.graphics.Typeface.DEFAULT);
        if (secret) {
            text.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
            text.setImeOptions(android.view.inputmethod.EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
        }
        text.setText(value);
        return text;
    }

    private int dp(int value) { return ui.dp(value); }

    interface Task<T> { T run() throws Exception; }
    interface Mutation { void run() throws Exception; }
}
