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
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import org.gcsa.pbsync.android.VaultLandingView.Operation;
import org.gcsa.pbsync.DavStorage;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.SpaceSession.Entry;

import org.gcsa.pbsync.RemoteVault;
import org.gcsa.pbsync.RevisionBackend;
import org.gcsa.pbsync.VaultException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import javax.crypto.Cipher;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 保险库首屏和当前解锁会话。保险库读写在单一工作线程执行，只有添加或下载附件可短暂保留后台会话。 */
public final class MainActivity extends Activity {
    private static final int PICK_VAULT = 21;
    private static final int PICK_DIRECTORY = 22;
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private VaultLocations locations;
    private VaultFileActions fileActions;
    private AttachmentPicker attachmentPicker;
    private NewAccountPicker newAccountPicker;
    private WebDavSync syncChannel;
    private SyncPage syncPage;
    private final RecoveryKeyExport recoveryExport = new RecoveryKeyExport();
    private SpaceSession session;
    private LibraryUi ui;
    private VaultLandingView landing;
    private String chosenFile;
    private BiometricUnlock biometric;
    private BookmarkWebDialog webTools;
    private CancellationSignal biometricPrompt;
    // 嵌套确认窗口与原表单均属于本次解锁，会话结束时需要一起关闭。
    private final java.util.Set<AlertDialog> protectedDialogs = new java.util.HashSet<>();
    private long sessionEpoch;
    private boolean active;
    private TextView status, count;
    private LibraryPage library;
    private View libraryScreen;
    private FrameLayout detailScreen;
    private EntryEditor accountEditor;
    private AttachmentPreview attachmentPreview;
    private record BrowseState(String folder, boolean trash, String query) {}
    private BrowseState otherSpace = new BrowseState(null, false, "");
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
        webTools = new BookmarkWebDialog(this, ui, state);
        biometric = new BiometricUnlock(this);
        locations = new VaultLocations(this);
        fileActions = new VaultFileActions(this, locations);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_DRAWS_SYSTEM_BAR_BACKGROUNDS | WindowManager.LayoutParams.FLAG_SECURE);
        getWindow().setStatusBarColor(CANVAS);
        getWindow().setNavigationBarColor(SURFACE);
        getWindow().getDecorView().setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR);
        if (Build.VERSION.SDK_INT >= 33) setRecentsScreenshotEnabled(false);
    }

    @Override protected void onStart() {
        super.onStart();
        active = true;
        if (session == null) show();
    }

    @Override protected void onResume() {
        super.onResume();
        // 正常返回先收到 onActivityResult。通过其他入口回到前台时不能显示仍在等待结果的账号。
        if (attachmentPicker != null) lockAndClear();
    }

    @Override protected void onStop() {
        active = false;
        if (attachmentPicker == null || !attachmentPicker.valid()) lockAndClear();
        super.onStop();
    }

    private void lockAndClear() {
        lock();
        for (AlertDialog dialog : new ArrayList<>(protectedDialogs)) dialog.dismiss();
        show();
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        webTools.remember(state);
    }

    @Override protected void onDestroy() {
        closeAttachmentPicker();
        if (syncChannel != null) syncChannel.close();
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
        if (bookmarks != value) {
            try { if (session != null) session.select(value); }
            catch (Exception error) { setStatus(message(error)); return; }
            // 收藏目录和两页筛选条件分别保留；数据本身从当前后端重新读取。
            BrowseState previous = new BrowseState(folder, trash, searchQuery);
            bookmarks = value;
            folder = otherSpace.folder();
            trash = otherSpace.trash();
            searchQuery = otherSpace.query();
            otherSpace = previous;
            allRows = java.util.Collections.emptyList();
        }
        selectPage(Page.LIBRARY);
    }

    private void lock() {
        closeAttachmentPicker();
        webTools.close();
        if (assistant != null) assistant.close();
        assistant = null;
        sessionEpoch++;
        if (syncChannel != null) syncChannel.close();
        syncChannel = null;
        cancelBiometric();
        SpaceSession closing = session;
        if (closing != null) worker.execute(closing::close);
        session = null;
        chosenFile = null;
        currentPage = Page.LIBRARY;
        folder = null;
        trash = false;
        searchQuery = "";
        otherSpace = new BrowseState(null, false, "");
        libraryName = "";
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
        // 锁定、切库或重新加载主界面时，不再保留可返回的旧页面及其图片。
        closeDetails();
        libraryScreen = null;
        library = null;
        syncPage = null;
        count = null;
        LinearLayout screen = ui.column();
        screen.setBackgroundColor(CANVAS);
        screen.setFocusableInTouchMode(true);

        if (session == null) {
            // 退到后台先移除上一个窗口的内容。回到前台核对位置后才挂载表单，避免闪现旧库和密码框。
            status = null;
            landing = null;
            setContentView(screen);
            screen.requestFocus();
            if (active) {
                String target = lockedLocation();
                landing = new VaultLandingView(this, ui, target.isEmpty());
                checkLockedLocation(target, () -> {
                    fillLanding(target);
                    screen.addView(landing, new LinearLayout.LayoutParams(-1, -1));
                });
            }
            return;
        }
        landing = null;
        // 三个内容页都从标题连续铺到导航，分组只用行间距与细分隔线。
        LinearLayout page = ui.column();
        page.setBackgroundColor(SURFACE);
        screen.addView(page, new LinearLayout.LayoutParams(-1, 0, 1f));
        page.addView(header());

        if (currentPage == Page.ASSISTANT) {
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

        View divider = ui.divider();
        screen.addView(divider);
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
        // adjustResize 下系统可能在分发给子视图前消费了输入法边距。只读取窗口原值，
        // 让系统调整可用高度，页面不再重复扣减键盘高度。
        LibraryPage list = library;
        screen.addOnLayoutChangeListener((view, l, t, r, b, oldL, oldT, oldR, oldB) -> {
            android.view.WindowInsets insets = view.getRootWindowInsets();
            if (insets == null) return;
            boolean keyboard = Build.VERSION.SDK_INT >= 30
                ? insets.isVisible(android.view.WindowInsets.Type.ime())
                : insets.getSystemWindowInsetBottom() > insets.getStableInsetBottom() + dp(80);
            int visibility = keyboard ? View.GONE : View.VISIBLE;
            if (navigation.getVisibility() == visibility) return;
            navigation.setVisibility(visibility);
            divider.setVisibility(visibility);
            if (list != null) list.keyboard(keyboard);
        });
        if (currentPage == Page.LIBRARY) libraryScreen = screen;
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
        boolean browsing = currentPage == Page.LIBRARY;
        boolean nested = browsing && (folder != null || trash);
        int inset = dp(nested || ui.compact() ? 4 : 6);
        header.setPadding(dp(nested ? 2 : 16), inset, dp(8), inset);
        LinearLayout bar = ui.row();
        bar.setBaselineAligned(false);
        Entry current = browsing ? folderSummary() : null;
        String heading = switch (currentPage) {
            case SYNC -> "同步";
            case ASSISTANT -> "AI 助手";
            case LIBRARY -> trash ? "回收站" : current == null ? libraryTitle(bookmarks) : current.title();
        };
        if (nested) {
            bar.addView(ui.iconButton(Icon.LEFT, trash ? "返回列表" : "返回上一级", () -> {
                if (busy) return;
                if (trash) setTrash(false);
                else changeFolder(current == null ? null : current.parent());
            }), dp(48), dp(48));
        }
        LinearLayout headingGroup = ui.column();
        LinearLayout titleLine = ui.row();
        TextView title = ui.text(heading, nested ? ui.headingSize() : ui.pageTitleSize(), INK, true);
        title.setSingleLine();
        title.setEllipsize(android.text.TextUtils.TruncateAt.END);
        title.setAccessibilityHeading(true);
        titleLine.setGravity(Gravity.START | Gravity.CENTER_VERTICAL);
        titleLine.addView(title, new LinearLayout.LayoutParams(-2, -2, 1));
        if (browsing) {
            count = ui.text("", ui.captionSize(), MUTED, false);
            count.setPadding(dp(6), 0, dp(8), 0);
            titleLine.addView(count, -2, -2);
        }
        headingGroup.addView(titleLine, -2, -2);
        status = ui.text("", ui.captionSize(), MUTED, false);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        status.setPadding(0, dp(2), dp(8), 0);
        headingGroup.addView(status);
        bar.addView(headingGroup, new LinearLayout.LayoutParams(0, -2, 1));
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
        if (browsing && !trash) {
            bar.addView(ui.iconButton(Icon.MORE, "更多操作", this::showSpaceActions), dp(48), dp(48));
        }
        header.addView(bar);
        updateStatus();
        return header;
    }

    private void updateStatus() {
        if (status == null) return;
        String label = notice;
        if (label.isEmpty() && currentPage == Page.LIBRARY && folder == null && !trash && session != null) {
            label = libraryName.replaceFirst("(?i)\\.gsync$", "");
            if (VaultLocations.remote(locations.recent())) label += "  ·  服务器";
        }
        status.setMaxLines(notice.isEmpty() ? 1 : 3);
        status.setEllipsize(notice.isEmpty() ? android.text.TextUtils.TruncateAt.MIDDLE : android.text.TextUtils.TruncateAt.END);
        status.setText(label);
        status.setVisibility(label.isEmpty() ? View.GONE : View.VISIBLE);
    }

    void setStatus(String label) {
        notice = label;
        updateStatus();
    }

    ScrollView scroll(View content) {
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

    private String lockedLocation() {
        return chosenFile == null ? locations.recent() : chosenFile;
    }

    /** 展示本地解锁页或报错前先核对目标。旧页面返回的结果不得清除新选择或干扰已经打开的会话。 */
    private void checkLockedLocation(String target, Runnable available) {
        VaultLandingView origin = landing;
        if (target.isEmpty() || VaultLocations.remote(target)) {
            available.run();
            return;
        }
        worker.execute(() -> {
            boolean missing = locations.missing(target);
            runOnUiThread(() -> {
                if (!active || isDestroyed() || origin != landing || !target.equals(lockedLocation())) return;
                if (!missing) {
                    available.run();
                    return;
                }
                // 仅撤销失效位置。若失效的是临时选择，仍可回到之前成功打开的库。
                locations.forgetIfRecent(target);
                chosenFile = null;
                dismissKeyboard();
                notice = "";
                show();
            });
        });
    }

    private void fillLanding(String target) {
        LinearLayout panel = landing.body;
        if (!target.isEmpty()) {
            landing.location(VaultLocations.label(target), this::chooseLocal);
            EditText master = input("主密码或恢复密钥", "", true);
            Runnable unlock = () -> {
                if (busy) return;
                if (master.length() == 0) {
                    master.requestFocus();
                    getSystemService(android.view.inputmethod.InputMethodManager.class)
                        .showSoftInput(master, android.view.inputmethod.InputMethodManager.SHOW_IMPLICIT);
                    return;
                }
                char[] password = take(master);
                if (VaultLocations.remote(target)) {
                    if (locations.hasLogin(target)) openSession(Operation.UNLOCK,
                        () -> openRemote(target, null, null, password, false), opened -> enter(target, opened));
                    else connect(target, password);
                } else openLocal(target, password, false);
            };
            Button submit = ui.button("解锁", true, unlock);
            keyboardOrder(submit, master);
            landing.credentials(master, submit);
            if (!VaultLocations.remote(target) && biometric.available() && biometric.configured(target)) {
                addAction(panel, "使用生物识别解锁", false, () -> promptBiometric(false, target));
            }
        }
        landing.actions(this::chooseLocal, this::chooseDirectory,
            () -> connect(VaultLocations.remote(target) ? target : "", null),
            () -> new PasswordGeneratorDialog(this, ui).show());
        status = ui.text("", 14, 0xff8b3b2b, false);
        status.setPadding(0, dp(12), 0, 0);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        panel.addView(status);
        updateStatus();
    }

    /** 同步回调保留编辑页和助手草稿。只有下载使索引变化时才刷新当前列表。 */
    private void syncChanged(boolean imported) {
        if (syncPage != null) syncPage.refreshConnection();
        else if (imported && currentPage == Page.LIBRARY) loadRows(false);
    }

    private View syncContent() {
        String location = locations.recent();
        boolean remote = VaultLocations.remote(location);
        SyncPage sync = new SyncPage(ui, VaultLocations.label(location), locations.display(location));
        if (remote) {
            sync.section("服务器");
            sync.action(Icon.RELOAD, "刷新服务器数据", "改动直接保存在服务器上", () -> {
                SpaceSession opened = session;
                work(() -> opened.storage().generation(), ignored -> setStatus("已刷新服务器数据"));
            });
        } else if (syncChannel != null) {
            sync.connection(syncChannel, new SyncDialogs(this, ui, syncChannel));
            syncPage = sync;
        }
        sync.section("备份与恢复");
        sync.action(Icon.BACKUP, "完整备份", "保存保险库的加密副本", () -> fileActions.backup(session, true));
        sync.action(Icon.RESTORE, "恢复到新文件", "恢复并打开新保险库", () -> fileActions.backup(session, false));
        sync.action(Icon.KEY, "保存恢复密钥", "忘记主密码时用它解锁", this::verifyRecoveryPassword);
        if (!remote && (biometric.available() || biometric.configured(location))) {
            sync.section("本机安全");
            if (biometric.configured(location)) {
                sync.action(Icon.FINGERPRINT, "关闭生物识别解锁", "仅在这台设备上关闭", () -> work(() -> {
                    biometric.remove(location);
                    return null;
                }, ignored -> { setStatus(""); show(); }));
            } else sync.action(Icon.FINGERPRINT, "启用生物识别解锁", "使用本机生物识别快速解锁", () -> promptBiometric(true, location));
        }
        return sync.content;
    }

    private void showLibrary(LinearLayout page) throws Exception {
        libraryName = session.name();
        updateStatus();
        library = new LibraryPage(this, ui, bookmarks, trash, searchQuery, query -> {
            searchQuery = query;
            // 只有从目录切换到全库搜索或清空搜索时才重新读取索引。
            boolean globalSearch = !query.trim().isEmpty();
            if (bookmarks && !trash && globalRows != globalSearch) loadRows(false);
            else filterRows();
        }, row -> {
            if (busy) return;
            if (trash) choose(row);
            else if (row.kind().equals("folder")) changeFolder(row.id());
            else edit(row, row.kind());
        }, this::choose, () -> edit(null, bookmarks ? "bookmark" : "login"), () -> loadRows(true));
        page.addView(library, new LinearLayout.LayoutParams(-1, 0, 1));
        loadRows(false);
    }

    private void setTrash(boolean deleted) {
        trash = deleted;
        searchQuery = "";
        notice = "";
        dismissKeyboard();
        show();
    }

    private void showSpaceActions() {
        if (busy) return;
        dismissKeyboard();
        ActionMenu menu = new ActionMenu();
        if (bookmarks) {
            menu.add(Icon.FOLDER_ADD, "新建文件夹", () -> edit(null, "folder"));
            menu.add(Icon.TOOLS, "网页工具", () -> {
                SpaceSession current = session;
                if (current != null) work(current::bookmarkURLs, webTools::choose, false);
            });
        }
        menu.add(Icon.TRASH, "回收站", () -> setTrash(true));
        menu.show(this, ui, libraryTitle(bookmarks));
    }

    private void changeFolder(String id) {
        if (busy) return;
        dismissKeyboard();
        for(Entry row:allRows) if(row.id().equals(id)) folderTrail.put(id,row);
        folder = id;
        notice = "";
        searchQuery = "";
        show();
    }

    // 目录读取 64 行，额外一行用于控制续页入口。搜索范围变化时重新读取相应索引。
    private record DirectoryResult(List<Entry> rows,long generation,boolean continuing) {}
    private void loadRows(boolean append) {
        // 选择器返回时先处理所选文件，避免后台同步刷新占用唯一的交互任务。
        if (library == null || busy || attachmentPicker != null) return;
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
            if(generation!=current.storage().generation()) throw new VaultException("保险库内容已更改，请刷新后重试。");
            return new DirectoryResult(result,generation,continuing);
        },result->{
            globalRows=global;
            if(!java.util.Objects.equals(folder,parent) || trash!=deleted || global!=(!bookmarks || trash || !searchQuery.trim().isEmpty())) { loadRows(false); return; }
            var page=result.rows(); directoryGeneration=result.generation();
            boolean more=!global && page.size()>64;
            List<Entry> next=result.continuing()?new ArrayList<>(allRows):new ArrayList<>();
            next.addAll(more?page.subList(0,64):page);
            allRows=next;
            library.pagination(more);
            filterRows();
        },false);
    }

    private Entry folderSummary() {
        return folderTrail.get(folder);
    }

    private void filterRows() {
        if (library == null) return;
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
        count.setText(library.display(visible, !query.isEmpty()));
    }

    private void dismissKeyboard() {
        View focused = getCurrentFocus();
        if (focused != null) getSystemService(android.view.inputmethod.InputMethodManager.class)
            .hideSoftInputFromWindow(focused.getWindowToken(), 0);
    }

    @Override public void onBackPressed() {
        if (attachmentPreview != null) {
            closePreview();
            return;
        }
        if (busy) return;
        if (detailScreen != null) {
            if (accountEditor != null) accountEditor.requestClose();
            else leaveDetails();
            return;
        }
        if (currentPage != Page.LIBRARY) { selectPage(Page.LIBRARY); return; }
        if (!searchQuery.isEmpty()) {
            searchQuery = "";
            dismissKeyboard();
            show();
        } else if (trash) {
            setTrash(false);
        } else if (folder != null) {
            Entry current = folderSummary();
            changeFolder(current == null ? null : current.parent());
        } else super.onBackPressed();
    }

    private void chooseLocal() {
        if (busy) return;
        java.io.File[] files = locations.directory().toFile().listFiles(f -> f.isFile() && VaultLocations.hasVaultSuffix(f.getName()));
        if (files == null || files.length == 0) { pick(); return; }
        Arrays.sort(files);
        String[] names = new String[files.length + 1];
        for (int i = 0; i < files.length; i++) names[i] = VaultLocations.label(files[i].getPath()).name();
        names[files.length] = "浏览其他位置…";
        protect(new AlertDialog.Builder(this).setTitle("打开保险库").setItems(names, (d, which) -> {
            if (which == files.length) pick(); else selectLocal(files[which].getPath());
        }).setNegativeButton("取消", null).create());
    }

    private void pick() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION |
            Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(intent, PICK_VAULT);
    }

    private void chooseDirectory() {
        if (busy) return;
        // 取消选目录时保留当前页面，取得授权后再询问文件名和主密码。
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION |
            Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        startActivityForResult(intent, PICK_DIRECTORY);
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        AttachmentSection target = null;
        if (attachmentPicker != null) {
            if (request == attachmentPicker.request && attachmentPicker.valid()) {
                target = attachmentPicker.target;
                closeAttachmentPicker();
                detailScreen.setVisibility(View.VISIBLE);
            } else lockAndClear();
        }
        if (request == AttachmentPicker.NEW_ACCOUNT) {
            if (newAccountPicker != null) {
                newAccountPicker.result(result, data);
                if (session != null) resumeNewAccount();
                else setStatus("请解锁原保险库以继续新增账号。");
            }
            return;
        }
        if (request == RecoveryKeyExport.REQUEST) {
            recoveryExport.selected(result, data);
            recoveryExport.resume(this, locations.recent(), session);
            return;
        }
        if (fileActions.result(request, result, data, session, target)) return;
        if (request == BookmarkWebDialog.SAVE) webTools.save(result == RESULT_OK && data != null ? data.getData() : null);
        if ((request == PICK_VAULT || request == PICK_DIRECTORY) && result == RESULT_OK && data != null && data.getData() != null) {
            Uri uri = data.getData();
            try {
                int rights = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION;
                getContentResolver().takePersistableUriPermission(uri, rights & data.getFlags());
                if (request == PICK_DIRECTORY) createLocal(name -> locations.newLocation(uri, name));
                else selectLocal(VaultDocument.withTree(this, uri));
            } catch (SecurityException denied) { setStatus("无法长期访问这个文件，请选择本机上可读写的文件。"); }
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

    /** 根据表单文件名生成所选目录下的位置，校验失败时保留表单。 */
    interface CreationTarget {
        String location(String name) throws java.io.IOException;
    }

    /** 新建表单处理输入，目录由选择器回调绑定。 */
    void createLocal(CreationTarget destination) {
        if (busy) return;
        LinearLayout fields = fields();
        EditText name = input("文件名", "", false);
        EditText master = input("保险库主密码", "", true);
        addField(fields, name, "文件名");
        addPasswordField(fields, master, "主密码", "主密码");
        EditText confirm = input("确认主密码", "", true);
        addPasswordField(fields, confirm, "确认主密码", "确认主密码");
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle("新建保险库")
            .setView(scroll(fields)).setNegativeButton("取消", null).setPositiveButton("创建", null).create();
        protect(dialog, () -> {
            master.getText().clear();
            confirm.getText().clear();
        });
        Button create = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
        keyboardOrder(create, name, master, confirm);
        create.setOnClickListener(view -> {
            if (busy) return;
            if (master.length() == 0) { master.setError("请输入主密码"); master.requestFocus(); return; }
            if (!android.text.TextUtils.equals(master.getText(), confirm.getText())) {
                confirm.setError("两次输入的主密码不一致");
                confirm.requestFocus();
                confirm.selectAll();
                return;
            }
            String target;
            try { target = destination.location(name.getText().toString()); }
            catch (Exception error) { name.setError(message(error)); name.requestFocus(); return; }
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
        try {
            if (opened.storage() instanceof SqlVault local)
                syncChannel = new WebDavSync(this, local, this::syncChanged);
        } catch (Exception failure) {
            notice = "无法读取同步设置，仍可使用本机保险库。";
        }
        if (recoveryExport.resume(this, location, opened)) return;
        if (newAccountPicker != null) {
            resumeNewAccount();
            return;
        }
        if(fileActions.resume(opened)) return;
        show();
    }

    /** 先写入并验证新文件，再切换会话。失败时保持原库，后台锁定则由 work 关闭迟到的新连接。 */
    void restoreFile(SpaceSession source, String target, char[] password) {
        if (!work(() -> {
            try {
                locations.backup(source.storage(), target, password, false);
                return bind(locations.open(target, password, null, false));
            } finally { Arrays.fill(password, (char)0); }
        }, opened -> {
            lock();
            enter(target, opened);
        }, true)) Arrays.fill(password, (char)0);
    }

    private void openLocal(String target, char[] password, boolean create) {
        openSession(create ? Operation.CREATE : Operation.UNLOCK, () -> {
            try {
                return bind(locations.open(target, password, null, create));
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

    /** 创建、主密码复验和文件选择器共用同一面板，仅允许展示当前会话的密钥。 */
    void showRecoveryKey(SpaceSession opened, String feedback) {
        if (opened != session) return;
        try { recoveryExport.show(this, ui, locations.recent(), opened, feedback); }
        catch (Exception error) { setStatus(message(error)); }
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
                : "无法使用生物识别解锁。请使用主密码解锁，或从同步页关闭后重新启用。");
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
                return bind(locations.open(location, null, key, false));
            } catch (Exception error) {
                throw new VaultException(enable ? "本机未能保存生物识别设置。"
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
        else openSession(Operation.UNLOCK, verify, finish);
    }

    /** 直连只在打开成功后关闭登录窗口，失败由当前窗口接收，不能覆盖首屏的状态。 */
    private void connect(String initial, char[] supplied) {
        if (busy) {
            if (supplied != null) Arrays.fill(supplied, '\0');
            return;
        }
        setStatus("");
        ServerLoginDialog login = new ServerLoginDialog(this, ui, initial, supplied);
        login.show((url, user, secret, master, remember) -> work(
            () -> openRemote(url, user, secret, master, remember),
            opened -> {
                login.dismiss();
                enter(url, opened);
            }, false, error -> login.failed(message(error))));
    }

    /** 工作线程独占凭据副本。仅在服务器确认解锁后保存登录信息，复用已保存账号时不覆盖授权。 */
    private SpaceSession openRemote(String url, String user, char[] secret, char[] master, boolean remember)
            throws VaultException {
        char[] access = secret;
        try {
            boolean saved = user == null;
            if (saved) {
                try {
                    String[] pair = locations.login(url);
                    user = pair[0];
                    access = pair[1].toCharArray();
                } catch (Exception error) {
                    throw new VaultException("无法读取已保存的登录信息，请重新连接服务器。", error);
                }
            }
            DavStorage transport = new DavStorage(url, user, access);
            SpaceSession opened = bind(new RemoteVault(transport, master));
            try {
                if (!saved) locations.storeLogin(url, user, access, remember);
                return opened;
            } catch (Exception error) {
                opened.close();
                throw new VaultException("无法保存登录信息，请关闭“记住用户名和密码”后重试。", error);
            }
        } catch (VaultException failure) {
            throw failure;
        } catch (Exception error) {
            throw new VaultException(ServerLoginFeedback.message(error), error);
        } finally {
            if (access != null) Arrays.fill(access, '\0');
            Arrays.fill(master, '\0');
        }
    }

    private void choose(Entry row) {
        if (busy) return;
        dismissKeyboard();
        ActionMenu menu = new ActionMenu();
        if (trash) {
            menu.add(Icon.RESTORE, "恢复", () -> mutate(() -> session.restoreItem(row.id())));
        } else {
            if (row.kind().equals("folder")) {
                menu.add(Icon.FOLDER, "打开文件夹", () -> changeFolder(row.id()));
            }
            if (bookmarks && row.kind().equals("bookmark") && !row.url().trim().isEmpty()) {
                menu.add(Icon.OPEN, "在浏览器打开", () -> openBookmark(row.url()));
                menu.add(Icon.COPY, "复制网址", () -> {
                    try {
                        getSystemService(android.content.ClipboardManager.class).setPrimaryClip(
                            android.content.ClipData.newPlainText("网址", row.url()));
                        setStatus("网址已复制");
                    } catch (RuntimeException error) { setStatus("无法复制网址"); }
                });
                menu.add(Icon.TOOLS, "网页工具", () -> webTools.tools(
                    java.util.Collections.singletonList(new SpaceSession.BookmarkURL(row.title(), row.url()))));
            }
            menu.add(Icon.ATTACH, "附件", () -> openAttachments(row.id()));
            menu.add(Icon.EDIT, row.editable() ? "查看与编辑" : "查看详情", () -> edit(row, row.kind()));
            if (bookmarks) {
                menu.add(Icon.UP, "上移", () -> mutate(() -> session.move(row.id(), -1)));
                menu.add(Icon.MOVE_DOWN, "下移", () -> mutate(() -> session.move(row.id(), 1)));
            }
            menu.trash(() -> protect(new AlertDialog.Builder(this).setTitle("移到回收站？")
                .setMessage(row.title()).setNegativeButton("取消", null)
                .setPositiveButton("移到回收站", (d, w) -> mutate(() -> session.delete(row.id()))).create()));
        }
        menu.show(this, ui, row.title());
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

    /** 附件页沿用当前受保护的 Activity，返回时恢复列表原有的滚动位置、目录与搜索条件。 */
    void openAttachments(String item) {
        if (libraryScreen == null || session == null || busy) return;
        SpaceSession current = session;
        boolean books = bookmarks;
        dismissKeyboard();
        work(() -> current.attachmentList(books, item), list -> {
            setStatus("");
            showDetails(new AttachmentSection(this, ui, current, fileActions, list, AttachmentGrid.Mode.PAGE));
        }, true);
    }

    /** 仅附件选择和另存使用临时会话。连同预览一起隐藏原页面，收到匹配结果后原样显示。 */
    boolean startAttachmentPicker(AttachmentSection target, Intent saveAs) {
        if (!active || session == null || detailScreen == null || busy || attachmentPicker != null) return false;
        dismissKeyboard();
        AttachmentPicker picker = new AttachmentPicker(this, target, saveAs, this::lockAndClear);
        try {
            picker.launch();
        } catch (RuntimeException failure) {
            return false;
        }
        attachmentPicker = picker;
        detailScreen.setVisibility(View.INVISIBLE);
        return true;
    }

    private void closeAttachmentPicker() {
        if (attachmentPicker == null) return;
        attachmentPicker.close();
        attachmentPicker = null;
    }

    /** 新账号选择文件时另存一份内存密文，遇到锁屏或超时仍可在原库解锁后恢复。 */
    void pickNewAccountFiles(NewAccountDraft draft, java.util.function.Consumer<String> failed) {
        SpaceSession current = session;
        boolean started = work(() -> NewAccountPicker.seal(draft, locations, current), picker -> {
            newAccountPicker = picker;
            if (!startAttachmentPicker(null, null)) {
                newAccountPicker = null;
                failed.accept("无法打开文件选择器。");
            }
        }, false, error -> failed.accept("无法保护账号草稿，请稍后重试。"));
        if (!started) failed.accept("正在处理其他操作，请稍后重试。");
    }

    // 通常直接回填原编辑器。只有选择期间发生锁定，才需在重新解锁后重建页面。
    private void resumeNewAccount() {
        NewAccountPicker picker = newAccountPicker;
        newAccountPicker = null;
        SpaceSession current = session;
        work(() -> picker.restore(locations, current, getContentResolver()), result -> {
            if (accountEditor == null) {
                show();
                showEditor(null, "login", null, null);
            }
            if (accountEditor != null) accountEditor.restore(result);
        }, false, error -> {
            if (accountEditor != null) accountEditor.pickerFailed(message(error));
            else {
                notice = message(error);
                show();
            }
        });
    }

    /** 账号页与独立附件页都在当前安全窗口内导航，锁定或重建时不恢复视图状态。 */
    void showAccount(EntryEditor editor, View page) {
        accountEditor = editor;
        showDetails(page);
    }

    private void showDetails(View page) {
        detailScreen = new FrameLayout(this);
        detailScreen.setSaveFromParentEnabled(false);
        detailScreen.addView(page, -1, -1);
        setContentView(detailScreen);
        page.requestFocus();
    }

    /** 预览只隐藏来源页，保留滚动位置和未提交的输入，正文仍按打开时的修订读取。 */
    void previewAttachment(SpaceSession.Attachment file, SpaceSession.AttachmentSource read, Runnable download) {
        if (detailScreen == null || attachmentPreview != null || session == null || busy) return;
        dismissKeyboard();
        View source = detailScreen.getChildAt(0);
        source.requestFocus();
        source.setVisibility(View.INVISIBLE);
        attachmentPreview = new AttachmentPreview(this, ui, file, download);
        detailScreen.addView(attachmentPreview, -1, -1);
        attachmentPreview.open(read::read);
    }

    private void closePreview() {
        if (attachmentPreview == null) return;
        attachmentPreview.close();
        detailScreen.removeView(attachmentPreview);
        attachmentPreview = null;
        detailScreen.getChildAt(0).setVisibility(View.VISIBLE);
    }

    private void closeDetails() {
        closePreview();
        if (accountEditor != null) accountEditor.clear();
        accountEditor = null;
        detailScreen = null;
    }

    /** 确认可离开后复用原列表，保留搜索、目录和滚动位置。 */
    void leaveDetails() {
        dismissKeyboard();
        closeDetails();
        setContentView(libraryScreen);
    }

    private void edit(Entry selected, String kind) {
        if (busy) return;
        SpaceSession current = session;
        dismissKeyboard();
        // 已进入具体目录时直接沿用其标识，避免新建时枚举整库或因同名目录选错位置。
        String parent = bookmarks ? folder : null;
        if (selected == null && (!bookmarks || parent != null)) {
            showEditor(null, kind, null, parent);
            return;
        }
        boolean needFolders = bookmarks;
        work(() -> new EditorData(selected == null ? null : current.draft(selected.id()),
                needFolders ? current.storage().folders() : null),
            data -> showEditor(data.draft(), kind, data.folders(), parent), false);
    }
    private record EditorData(SpaceSession.Draft draft,List<Entry> folders) {}
    private void showEditor(SpaceSession.Draft draft, String kind, List<Entry> directoryOptions, String parentAtOpen) {
        try {
            new EntryEditor(this, ui, session, draft, kind, directoryOptions, parentAtOpen).show(() -> {
                dismissKeyboard();
                notice = "";
                show();
            }, fileActions);
        } catch (Exception error) { setStatus(message(error)); }
    }

    void mutate(Mutation action) {
        work(() -> { action.run(); return null; }, ignored -> {
            notice = "";
            show();
        });
    }

    /** 进度跟随本次解锁任务；后台锁定后旧回调由 work 的会话代次检查丢弃。 */
    private void openSession(Operation operation, Task<SpaceSession> action, java.util.function.Consumer<SpaceSession> done) {
        VaultLandingView origin = landing;
        if (busy || origin == null) return;
        View input = getCurrentFocus();
        dismissKeyboard();
        setStatus("");
        origin.setActivity(operation);
        work(action, result -> {
            origin.setActivity(null);
            done.accept(result);
        }, false, error -> checkLockedLocation(lockedLocation(), () -> {
            origin.setActivity(null);
            setStatus(message(error));
            if (input instanceof EditText && input.isShown()) input.requestFocus();
        }));
    }

    private <T> void work(Task<T> action, java.util.function.Consumer<T> done) {
        work(action, done, true);
    }

    /** 缩略图复用保险库串行队列，不占用交互任务的 busy 标记。旧会话的图片不能交回界面。 */
    void loadThumbnail(Task<byte[]> read, java.util.function.Consumer<android.graphics.Bitmap> done) {
        long epoch = sessionEpoch;
        worker.execute(() -> {
            android.graphics.Bitmap image = null;
            try { image = PreviewDocument.thumbnail(read.run()); }
            catch (Exception | OutOfMemoryError unavailable) {
                // 单张图片无法读取时保留类型图标，允许用户继续预览或下载其他附件。
            }
            var result = image;
            runOnUiThread(() -> {
                if (active && epoch == sessionEpoch && !isDestroyed()) done.accept(result);
            });
        });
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
                    // 解锁会话结束时，尚未交给预览窗口的明文也须清空。
                    else if (result instanceof byte[] bytes) Arrays.fill(bytes, (byte) 0);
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
    /** 所有弹窗沿用主窗口的保护策略，关闭时由调用方清理临时数据。 */
    void protect(AlertDialog dialog, Runnable clear) {
        // 表单、列表和二次确认都从底部打开。每个窗口独立防截屏，并保留各自的清理回调。
        protectedDialogs.add(dialog);
        dialog.setOnDismissListener(d -> {
            protectedDialogs.remove(dialog);
            clear.run();
        });
        dialog.setCanceledOnTouchOutside(false);
        android.view.Window window = dialog.getWindow();
        window.setGravity(Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        window.setBackgroundDrawable(ui.sheetBackground());
        window.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        window.addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        dialog.show();
        int width = getWindow().getDecorView().getWidth();
        ui.sheetActions(dialog, Math.min(width, dp(520)));
        window.setLayout(width > 0 ? Math.min(width, dp(520)) : -1, -2);
    }

    /** 仅展示应用定义的业务提示，系统和提供方异常可能携带完整路径、授权 URI 或服务器信息。 */
    static String message(Exception error) {
        if (error instanceof VaultException problem) return problem.getMessage();
        if (error instanceof java.nio.file.FileSystemException || error instanceof java.io.FileNotFoundException
                || error instanceof SecurityException) return "无法访问文件，请检查位置和读写权限。";
        if (error instanceof java.io.EOFException) return "文件内容不完整，请检查所选文件。";
        return "操作未完成，请检查文件、网络或主密码。";
    }

    LinearLayout fields() {
        LinearLayout layout = ui.column();
        layout.setPadding(dp(20), dp(3), dp(20), dp(ui.compact() ? 6 : 12));
        return layout;
    }

    /** 标签始终关联实际输入框，显隐按钮独立命名，避免同一表单内几个口令混淆。 */
    void addPasswordField(LinearLayout layout, EditText field, String label, String subject) {
        addFieldLabel(layout, field, label);
        layout.addView(ui.passwordRow(field, subject));
    }

    void addField(LinearLayout layout, EditText field, String label) {
        addFieldLabel(layout, field, label);
        layout.addView(field, new LinearLayout.LayoutParams(-1, -2));
    }

    void addFieldLabel(LinearLayout layout, View field, String label) {
        TextView title = ui.text(label, ui.captionSize(), MUTED, true);
        title.setPadding(dp(2), dp(ui.compact() ? 6 : 10), 0, dp(5));
        field.setId(View.generateViewId());
        title.setLabelFor(field.getId());
        layout.addView(title);
    }

    /** 直连和同步共用地址框。占位文字不作为默认地址，明确选择 HTTP 时才提示明文风险。 */
    EditText addServerAddress(LinearLayout fields, String initial) {
        EditText address = input("请输入服务器地址", initial, false);
        address.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        address.setHintTextColor(0xff65736f);
        addField(fields, address, "服务器地址");
        TextView warning = ui.text("HTTP 会明文传输用户名和密码，请仅在可信局域网使用。", ui.captionSize(), 0xff905300, false);
        warning.setPadding(dp(2), dp(6), dp(2), 0);
        warning.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        fields.addView(warning);
        Runnable update = () -> warning.setVisibility(address.getText().toString().trim()
            .regionMatches(true, 0, "http://", 0, 7) ? View.VISIBLE : View.GONE);
        address.addTextChangedListener(new android.text.TextWatcher() {
            @Override public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            @Override public void onTextChanged(CharSequence s, int start, int before, int count) {}
            @Override public void afterTextChanged(android.text.Editable s) { update.run(); }
        });
        update.run();
        return address;
    }

    EditText input(String hint, String value, boolean secret) {
        EditText text = new EditText(this);
        text.setHint(hint);
        text.setSingleLine(true);
        text.setInputType(InputType.TYPE_CLASS_TEXT |
            (secret ? InputType.TYPE_TEXT_VARIATION_PASSWORD : InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS));
        // 切换密码输入类型后恢复系统 UI 字体，避免提示文字跟随默认等宽字体。
        text.setTypeface(android.graphics.Typeface.DEFAULT);
        if (secret) {
            text.setSaveEnabled(false);
            text.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
            text.setImeOptions(EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
        }
        // 横屏禁止输入法全屏接管，仍可看到表单上下文和主操作。
        text.setImeOptions(text.getImeOptions() | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        text.setText(value);
        ui.styleField(text);
        return text;
    }

    private int dp(int value) { return ui.dp(value); }

    interface Task<T> { T run() throws Exception; }
    interface Mutation { void run() throws Exception; }
}
