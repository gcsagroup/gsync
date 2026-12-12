package org.gcsa.pbsync.android;

// 只处理宿主测试传入的合成数据，在真实 Android SQLCipher、Keystore 和网络实现上验证互读。
import android.app.Activity;
import android.app.Instrumentation;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.concurrent.atomic.AtomicReference;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.TextView;
import org.gcsa.pbsync.DavStorage;
import org.gcsa.pbsync.RemoteVault;
import org.gcsa.pbsync.SpaceSession;

public final class VaultInteropTest extends Instrumentation {
    private Bundle options;
    @Override public void onCreate(Bundle arguments) { super.onCreate(arguments); options = arguments; start(); }

    private static void check(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }
    private static View find(View view, Class<?> type,String label) {
        if(type.isInstance(view) && (label==null || label.equals(view.getContentDescription()) || (view instanceof TextView text && label.contentEquals(text.getText())))) return view;
        if(view instanceof ViewGroup group) for(int i=0;i<group.getChildCount();i++) {
            View result=find(group.getChildAt(i),type,label);
            if(result!=null) return result;
        }
        return null;
    }
    // 首屏不创建底部资料库导航；避免不可见控件仍被读屏或键盘访问。
    private static void verifyLockedHome(View root,boolean recent) {
        for(String tab:new String[]{"收藏夹","密码库","连接"})
            check(find(root,TextView.class,tab)==null,"锁定时仍出现导航："+tab);
        check(find(root,TextView.class,"Gsync")!=null,"首屏缺少产品名");
        check((find(root,TextView.class,"数据库路径")!=null)==recent,"路径标签与当前状态不符");
        for(String action:new String[]{"打开保险库","新建保险库","连接 WebDAV","打开旧版独立空间"})
            check(find(root,Button.class,action)!=null,"首屏缺少"+action);
        check((find(root,EditText.class,null)!=null)==recent,"密码框与最近位置状态不符");
    }
    // 同一份凭据控件在宽屏横排、窄屏纵排，旋转重排不得丢失输入及选区。
    private static void verifyUnlockWidths(Activity screen) {
        LibraryUi ui=new LibraryUi(screen);
        VaultLandingView card=new VaultLandingView(screen,ui);
        View title=find(card,TextView.class,"Gsync");
        ViewGroup header=(ViewGroup)title.getParent();
        View mark=header.getChildAt(0);
        Button browse=ui.button("打开保险库",false,()->{});
        String path="/data/fixture.pbsync";
        card.location(path,browse);
        View value=find(card,TextView.class,path);
        EditText field=new EditText(screen);
        field.setTextSize(15); field.setHint("主密码或恢复密钥"); field.setText("layout-fixture"); field.setSelection(2,4);
        Button submit=ui.button("解锁",true,()->{});
        card.credentials(field,submit);
        for(int width:new int[]{640,240,640}) {
            card.measure(View.MeasureSpec.makeMeasureSpec(ui.dp(width),View.MeasureSpec.EXACTLY),
                    View.MeasureSpec.makeMeasureSpec(ui.dp(600),View.MeasureSpec.EXACTLY));
            card.layout(0,0,ui.dp(width),ui.dp(600));
            // 图标和字标共用中轴，并在不同宽度下保持上下顺序。
            check(mark.getBottom()<=title.getTop() && Math.abs(mark.getLeft()+mark.getRight()-header.getWidth())<=1 &&
                    Math.abs(title.getLeft()+title.getRight()-header.getWidth())<=1,"品牌未在卡片上方居中");
            // 路径与文件夹按钮在同一行，奇数像素取整最多相差半个像素。
            check(value.getParent()==browse.getParent() &&
                    Math.abs(value.getTop()+value.getBottom()-browse.getTop()-browse.getBottom())<=1,
                    "文件夹按钮未与路径文字居中对齐");
            View box=(View)field.getParent();
            check(width<300 ? box.getBottom()<=submit.getTop() : box.getRight()<=submit.getLeft(),"凭据框与按钮布局错误");
            check(field.getSelectionStart()==2 && field.getSelectionEnd()==4 && "layout-fixture".contentEquals(field.getText()),
                    "重排丢失输入或选区");
        }
    }

    /** 通过实际首屏控件打开 APK 内的保险库并锁定，两次进入都须看到同一位置。 */
    private void checkLanding(Context app) throws Exception {
        VaultLocations locations = new VaultLocations(app);
        Path file = java.nio.file.Paths.get(locations.newLocation(null,"ui-"+java.util.UUID.randomUUID()));
        String previous = locations.recent();
        try (var fixture=SqlVault.create(app,file,"ui-fixture".toCharArray())) {
            locations.remember("");
        }
        Activity screen=startActivitySync(new Intent(app,MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        try {
            AtomicReference<Throwable> problem = new AtomicReference<>();
            runOnMainSync(() -> {
                try {
                    verifyUnlockWidths(screen);
                    verifyLockedHome(screen.getWindow().getDecorView(), false);
                    locations.remember(file.toString());
                    ((MainActivity)screen).show();
                } catch (Throwable failure) { problem.set(failure); }
            });
            if (problem.get() != null) throw new AssertionError(problem.get());
            waitForIdleSync();
            runOnMainSync(()->{
                try {
                    View root=screen.getWindow().getDecorView();
                    verifyLockedHome(root,true);
                    check(find(root,TextView.class,file.toString())!=null,"最近位置未显示");
                    check(find(root, Button.class, "解锁") != null, "最近位置缺少解锁操作");
                    EditText password = (EditText)find(root, EditText.class, null);
                    password.setText("ui-fixture");
                    password.setSelection(1,4);
                    View eye=find(root,Button.class,"显示解锁凭据");
                    check(eye!=null && eye.performClick() && password.getTransformationMethod()==null,"解锁凭据未显示");
                    check(password.getSelectionStart()==1 && password.getSelectionEnd()==4,"显隐丢失选区");
                    check(eye.performClick() && password.getTransformationMethod()!=null,"解锁凭据未遮盖");
                    View form = find(root, Button.class, "打开保险库");
                    int height = form.getHeight();
                    password.onEditorAction(android.view.inputmethod.EditorInfo.IME_ACTION_DONE);
                    // 在同一 UI 回调中检查提交帧，任务完成快慢不影响验收。
                    View waiting = find(root, TextView.class, "正在解锁保险库");
                    check(waiting != null && waiting.isShown(), "提交后缺少解锁状态");
                    check(!password.isShown() && !form.isShown() && form.getHeight() == height, "等待时表单仍可见或脱离布局");
                } catch(Throwable t) { problem.set(t); }
            });
            if(problem.get()!=null) throw new AssertionError(problem.get());
            // 软件模拟器上的口令派生可能跨越多帧；分别等待解锁完成和锁定返回。
            untilUi("最近保险库完成解锁",90000,()->visible(Button.class,"锁定")!=null);
            untilUi("锁定后回到原位置",()->{
                clickButton("锁定");
                if (visible(Button.class,"解锁")==null || visible(TextView.class,file.toString())==null) return false;
                verifyLockedHome(screen.getWindow().getDecorView(), true);
                return true;
            });
            ActivityMonitor legacy = addMonitor(LegacyLibraryActivity.class.getName(), null, false);
            try {
                runOnMainSync(() -> find(screen.getWindow().getDecorView(), Button.class, "打开旧版独立空间").performClick());
                Activity previousScreen = waitForMonitorWithTimeout(legacy, 10000);
                check(previousScreen != null, "旧版独立空间入口未启动");
                runOnMainSync(previousScreen::finish);
            } finally { removeMonitor(legacy); }
        } finally {
            runOnMainSync(screen::finish);
            locations.remember(previous);
            Files.deleteIfExists(file);
        }
    }
    // 等待可交互的下一帧；直接访问专用模拟器中的合成表单，不截图或记录文本。
    private void untilUi(String label, java.util.function.BooleanSupplier action) {
        untilUi(label, 12000, action);
    }

    // 软件模拟器执行真实密钥派生可能跨过普通 UI 操作的期限。生产参数保持与设备一致。
    private void untilUi(String label, long timeoutMillis, java.util.function.BooleanSupplier action) {
        long end=android.os.SystemClock.elapsedRealtime()+timeoutMillis;
        while(android.os.SystemClock.elapsedRealtime()<end) {
            boolean[] completed={false};
            AtomicReference<Throwable> failure=new AtomicReference<>();
            runOnMainSync(()->{
                try { completed[0]=action.getAsBoolean(); }
                catch(Throwable error){ failure.set(error); }
            });
            if(failure.get()!=null) throw new AssertionError(label,failure.get());
            if(completed[0]) return;
            android.os.SystemClock.sleep(50);
        }
        // 超时只记录预定义的界面状态，便于区分创建失败和展示失败，避免把凭据带入日志。
        var states = new java.util.ArrayList<String>();
        runOnMainSync(() -> {
            for (String state : new String[]{"Gsync","数据库路径","新建保险库","创建","正在创建保险库",
                    "锁定","我已保存","复制","文件已保存","操作未完成，请检查文件、网络和解锁材料。"}) {
                if (visible(TextView.class,state) != null) states.add(state);
            }
        });
        throw new AssertionError(label + " " + states);
    }

    private static View visible(Class<?> type,String label) {
        for(View window:android.view.inspector.WindowInspector.getGlobalWindowViews()) {
            View view=find(window,type,label);
            if(view!=null && view.isShown()) return view;
        }
        return null;
    }
    private static boolean clickButton(String label) {
        View view=visible(Button.class,label);
        return view!=null && view.performClick();
    }

    /** 真实账号编辑器的眼睛与密码同行，切换后保留原文和选区，重新打开编辑器时默认遮盖。 */
    private void checkPasswordEditor(Context app) throws Exception {
        VaultLocations locations = new VaultLocations(app);
        String previous = locations.recent();
        Path file = java.nio.file.Paths.get(locations.newLocation(null, "detail-" + java.util.UUID.randomUUID()));
        Activity screen = null;
        try {
            try (var fixture = SqlVault.create(app, file, "editor-fixture".toCharArray())) { locations.remember(file.toString()); }
            screen = startActivitySync(new Intent(app, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
            untilUi("打开临时保险库", () -> {
                EditText field = (EditText)visible(EditText.class,null);
                if (field == null) return false;
                field.setText("editor-fixture");
                return clickButton("解锁");
            });
            untilUi("切换密码库", 90000, () -> {
                View nav = visible(TextView.class,"密码库");
                while (nav != null && !nav.isClickable()) nav = nav.getParent() instanceof View p ? p : null;
                return nav != null && nav.performClick() && visible(Button.class,"新增账号") != null;
            });
            for (int attempt = 0; attempt < 2; attempt++) {
                untilUi("打开账号编辑器", () -> {
                    if (visible(Button.class,"保存") != null) return true;
                    clickButton("新增账号");
                    return false;
                });
                untilUi("密码行显隐", () -> {
                    View save = visible(Button.class, "保存");
                    View root = save.getRootView();
                    var label = (TextView)find(root,TextView.class,"密码");
                    EditText password = root.findViewById(label.getLabelFor());
                    View eye = ((ViewGroup)password.getParent()).getChildAt(1);
                    check(password.getTransformationMethod() != null && "显示密码".contentEquals(eye.getContentDescription()), "初始密码未遮盖");
                    password.setText("fixture-only"); password.setSelection(2,4);
                    eye.performClick();
                    check(password.getTransformationMethod() == null && "隐藏密码".contentEquals(eye.getContentDescription()), "未展开密码");
                    check(password.getSelectionStart() == 2 && password.getSelectionEnd() == 4, "密码选区丢失");
                    eye.performClick();
                    check(password.getTransformationMethod() != null && "fixture-only".contentEquals(password.getText()), "隐藏更改了密码");
                    return clickButton("关闭");
                });
                untilUi("关闭编辑器", () -> visible(Button.class,"保存") == null);
            }
        } finally {
            if (screen != null) runOnMainSync(screen::finish);
            locations.remember(previous);
            Files.deleteIfExists(file);
        }
    }

    private void checkCreationKey(Context app) throws Exception {
        VaultLocations locations=new VaultLocations(app);
        String previous=locations.recent(), name="creation-"+java.util.UUID.randomUUID();
        Path file=java.nio.file.Paths.get(locations.newLocation(null,name));
        Activity screen=startActivitySync(new Intent(app,MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        AtomicReference<String> material=new AtomicReference<>();
        try {
            untilUi("进入新建",()->clickButton("新建保险库"));
            untilUi("选择临时应用目录",()->{
                var list=(android.widget.ListView)visible(android.widget.ListView.class,null);
                return list!=null && list.getChildCount()>0 && list.performItemClick(list.getChildAt(0),0,0);
            });
            untilUi("提交创建表单",()->{
                View create=visible(Button.class,"创建");
                if(create==null) return false;
                View root=create.getRootView();
                String[] labels={"文件名","主密码","确认主密码"};
                for(String label:labels) {
                    TextView title=(TextView)find(root,TextView.class,label);
                    ((EditText)root.findViewById(title.getLabelFor())).setText(label.equals("文件名") ? name : "ui-fixture");
                }
                return create.performClick();
            });
            untilUi("新建后展示恢复材料",90000,()->{
                View saved=visible(Button.class,"我已保存");
                if(saved==null) return false;
                // 在系统实际呈现的可选中文本中读取，验证用户拿到的材料可以解锁同一库。
                for(View v:saved.getRootView().getTouchables()) {
                    if(v instanceof TextView text && text.isTextSelectable() && text.length()==44) {
                        material.set(text.getText().toString()); break;
                    }
                }
                check(material.get()!=null,"没有可保存的 32 字节恢复密钥");
                return true;
            });
            verifyKeyActions(screen, material.get());
            untilUi("确认已保存", () -> clickButton("我已保存"));
            untilUi("锁定创建的保险库",()->clickButton("锁定"));
            untilUi("恢复密钥解锁",()->{
                EditText input=(EditText)visible(EditText.class,null);
                if(input==null || visible(Button.class,"解锁")==null) return false;
                check(visible(android.widget.CheckBox.class,"使用恢复密钥")==null,"解锁仍需选择模式");
                input.setText(material.get());
                return clickButton("解锁");
            });
            untilUi("恢复后可访问保险库",()->visible(Button.class,"锁定")!=null);
            untilUi("进入连接设置",()->{
                View nav=visible(TextView.class,"连接");
                while(nav!=null && !nav.isClickable()) nav=nav.getParent() instanceof View p ? p:null;
                return nav!=null && nav.performClick();
            });
            untilUi("补存密钥入口",()->clickButton("保存恢复密钥"));
            untilUi("复验主密码",()->{
                EditText input=(EditText)visible(EditText.class,null);
                if(input==null) return false;
                input.setText("ui-fixture"); return clickButton("验证");
            });
            untilUi("补存得到原密钥",90000,()->{
                View saved=visible(Button.class,"我已保存");
                if(saved==null) return false;
                check(find(saved.getRootView(),TextView.class,material.get())!=null,"补存返回了不同密钥");
                check(visible(Button.class,"复制") != null && visible(Button.class,"保存到文件") != null, "补存缺少导出操作");
                return saved.performClick();
            });
        } finally {
            material.set(null);
            runOnMainSync(screen::finish);
            locations.remember(previous);
            Files.deleteIfExists(file);
        }
    }

    /** 用专用模拟器的剪贴板和临时文档验证两个按钮；取消或文档不可写时仍可重试。 */
    private void verifyKeyActions(Activity app, String key) throws Exception {
        var clipboard = app.getSystemService(android.content.ClipboardManager.class);
        untilUi("显式复制完整密钥", () -> {
            if (!clickButton("复制")) return false;
            var clip = clipboard.getPrimaryClip();
            check(clip != null && key.contentEquals(clip.getItemAt(0).getText()), "复制的密钥不完整");
            check(clip.getDescription().getExtras().getBoolean(android.content.ClipDescription.EXTRA_IS_SENSITIVE), "剪贴板缺少敏感标记");
            clipboard.clearPrimaryClip();
            return true;
        });
        var values = new android.content.ContentValues();
        values.put(android.provider.MediaStore.MediaColumns.DISPLAY_NAME, "pbsync-test-" + java.util.UUID.randomUUID() + ".txt");
        values.put(android.provider.MediaStore.MediaColumns.MIME_TYPE, "text/plain");
        var resolver = app.getContentResolver();
        var file = resolver.insert(android.provider.MediaStore.Downloads.EXTERNAL_CONTENT_URI, values);
        check(file != null, "测试文档创建失败");
        try {
            cancelInSystemPicker(app,key);
            pickExport(Activity.RESULT_OK, android.net.Uri.parse("content://invalid.pbsync.test/absent"));
            untilUi("失败可重试", () -> visible(TextView.class,"保存失败，请检查目标位置后重试") != null);
            pickExport(Activity.RESULT_OK, file);
            untilUi("导出成功", () -> visible(TextView.class,"文件已保存") != null);
            try (var input = resolver.openInputStream(file)) {
                check(input != null && java.util.Arrays.equals(input.readAllBytes(), key.getBytes(java.nio.charset.StandardCharsets.UTF_8)),
                    "TXT 与显示的密钥不同");
            }
        } finally { resolver.delete(file, null, null); }
    }

    /** 真实文件选择器会让应用转入后台，取消后须先解锁同一保险库才能再次看到密钥。 */
    private void cancelInSystemPicker(Activity app,String key) {
        untilUi("打开系统文件选择器", () -> clickButton("保存到文件"));
        var automation = getUiAutomation();
        long deadline = android.os.SystemClock.elapsedRealtime() + 20000;
        boolean opened = false;
        while (android.os.SystemClock.elapsedRealtime() < deadline) {
            var root = automation.getRootInActiveWindow();
            if (root != null && String.valueOf(root.getPackageName()).endsWith(".documentsui")) { opened = true; break; }
            android.os.SystemClock.sleep(100);
        }
        check(opened, "未进入系统文件选择器");
        // DocumentsUI 已可交互时，宿主可能仍在退场动画中。等待 onStop 真正清空会话再返回。
        untilUi("文件选择器覆盖后宿主已锁定",()->find(app.getWindow().getDecorView(),Button.class,"解锁")!=null);
        check(automation.performGlobalAction(android.accessibilityservice.AccessibilityService.GLOBAL_ACTION_BACK), "无法取消选址");
        untilUi("返回后须解锁", () -> {
            if (visible(EditText.class,null)==null || visible(Button.class,"解锁")==null) return false;
            check(visible(Button.class,"我已保存") == null, "在锁定界面展示了密钥");
            ((EditText)visible(EditText.class,null)).setText(key);
            return clickButton("解锁");
        });
        untilUi("解锁后仍能保存", () -> visible(Button.class,"保存到文件") != null);
    }

    // 替系统选择器注入结果；真实 Activity 回调和 ContentResolver 完成实际文档写入。
    private void pickExport(int code, android.net.Uri target) {
        var filter = new android.content.IntentFilter(Intent.ACTION_CREATE_DOCUMENT);
        filter.addCategory(Intent.CATEGORY_OPENABLE);
        try { filter.addDataType("text/plain"); }
        catch (android.content.IntentFilter.MalformedMimeTypeException error) { throw new AssertionError(error); }
        var monitor = addMonitor(filter, new ActivityResult(code, target == null ? null : new Intent().setData(target)), true);
        try {
            untilUi("打开文本保存选择器", () -> clickButton("保存到文件"));
            check(checkMonitorHit(monitor, 1), "未使用系统文本文档选择器");
        } finally { removeMonitor(monitor); }
    }

    /** 验证 Windows 生成的分页索引和附件块，替换一个块后导出，再从加密备份读回。 */
    private void checkFeatures(Context context,SpaceSession session,Path run,boolean windows) throws Exception {
        session.select(true);
        var store=session.storage();
        if(windows) {
            var folder=store.folders().stream().filter(e->e.title().equals("Paged folder")).findFirst().orElseThrow();
            var first=session.directory(folder.id(),null,64);
            var next=session.directory(folder.id(),first.get(63),64);
            check(first.size()==64 && next.size()==39,"Android 读取 Windows 目录分页失败");
            java.util.HashSet<String> seen=new java.util.HashSet<>();
            for(var row:first) seen.add(row.id());
            for(var row:next) check(seen.add(row.id()),"跨页重复");
        }
        session.select(false);
        if(!windows) session.save(null,"login","attachment sample","https://moved.example.test:8443/","user","pass","",null);
        var matches=store.site("https://moved.example.test:8443");
        check(matches.size()==1 && store.site("https://moved.example.test").isEmpty(),"站点索引范围错误");
        var id=matches.get(0).id();
        if(windows) {
            var p=session.attachments(id).getJSONObject(0);
            var old=session.attachment(id,p.getString("id"));
            check(old.length==524301 && old[262149]==(0x64^7),"Windows 附件未能解密");
        }
        byte[] bytes=new byte[262161]; java.util.Arrays.fill(bytes,(byte)73);
        session.attach(id,null,"Android.bin",bytes);
        var parts=session.attachments(id);
        var part=parts.getJSONObject(parts.length()-1);
        String aid=part.getString("id");
        bytes[4]=7; session.attach(id,aid,"Android.bin",bytes);
        var after=session.attachments(id).getJSONObject(parts.length()-1);
        check(part.getJSONArray("chunks").getJSONObject(1).getString("ref").equals(
            after.getJSONArray("chunks").getJSONObject(1).getString("ref")),"Android 重写了未变化的块");
        Path backup=run.resolve("export.pbsync");
        try {
            SqlVault.backup(context,store,backup,"android-backup".toCharArray(),false);
            try(var restored=new SpaceSession(SqlVault.open(backup,"android-backup".toCharArray(),null),run,false)) {
                check(java.util.Arrays.equals(bytes,restored.attachment(id,aid)),"Android 备份缺少附件");
                long[] counts={0,0};
                store.visitHistory((b,c,r)->counts[0]++);
                restored.storage().visitHistory((b,c,r)->counts[1]++);
                check(counts[0]==counts[1],"Android 备份遗漏历史");
            }
        } finally { Files.deleteIfExists(backup); }
    }

    /** 通过真实 SQLCipher 索引检查批量分类、根目录位置和取消回滚。 */
    private static void verifyBookmarkAI(SpaceSession session) throws Exception {
        session.save(null, "bookmark", "全文样例", "https://example.test/full", "", "", "保留备注", null);
        session.save(null, "bookmark", "缺页样例", "https://example.test/partial", "", "", "", null);
        var items = session.aiInput(null, SpaceSession.TOOLBAR).items();
        var full = items.stream().filter(item -> item.title().equals("全文样例")).findFirst().orElseThrow();
        var partial = items.stream().filter(item -> item.title().equals("缺页样例")).findFirst().orElseThrow();
        String summary = new org.json.JSONObject().put("status", "complete").put("evidenceVersion", 2)
            .put("urls", new org.json.JSONArray(full.urls())).put("summary", "后期水温低于初期。")
            .put("summaryQuotes", new org.json.JSONArray().put("从二十度下降至十度"))
            .put("points", new org.json.JSONArray()).put("pointQuotes", new org.json.JSONArray()).toString();
        String pending = new org.json.JSONObject().put("status", "pending").put("reason", "末页未读取")
            .put("urls", new org.json.JSONArray(partial.urls())).toString();
        var batch = java.util.List.of(new SpaceSession.AIChange(full, summary, null, "数据观察"),
            new SpaceSession.AIChange(partial, pending, null, ""));
        long generation = session.storage().generation();
        java.util.concurrent.atomic.AtomicInteger checks = new java.util.concurrent.atomic.AtomicInteger();
        boolean cancelled = false;
        try { session.applyAI(batch, () -> checks.incrementAndGet() == 2); }
        catch (java.io.InterruptedIOException expected) { cancelled = true; }
        check(cancelled && session.storage().generation() == generation && session.bookmarkAI(full.id()).isEmpty(),
            "取消的 AI 分类写入了数据库");
        session.applyAI(batch, () -> false);
        var folder = session.storage().folders().stream().filter(entry -> entry.title().equals("数据观察")).findFirst().orElseThrow();
        check(SpaceSession.TOOLBAR.equals(folder.parent()) && folder.id().equals(session.detail(full.id()).parent()), "分类目录缺失");
        check("保留备注".equals(session.detail(full.id()).notes()) && summary.equals(session.draft(full.id()).analysis()),
            "归纳或原备注未保留");
        check(SpaceSession.TOOLBAR.equals(session.detail(partial.id()).parent()) && pending.equals(session.bookmarkAI(partial.id())),
            "待补读条目被移动或丢失原因");
    }
    @Override public void onStart() {
        Bundle report = new Bundle();
        try {
            Context app = getTargetContext();
            if (options.containsKey("detail")) {
                checkPasswordEditor(app);
                report.putString("verification","detail-passed");
                finish(Activity.RESULT_OK,report);
                return;
            }
            if(options.containsKey("recovery")) {
                checkCreationKey(app);
                report.putString("verification","recovery-passed");
                finish(Activity.RESULT_OK,report);
                return;
            }
            if(options.containsKey("landing")) {
                checkLanding(app);
                report.putString("verification","landing-passed");
                finish(Activity.RESULT_OK,report);
                return;
            }
            Path root = app.getCacheDir().toPath();
            Path run = Files.createTempDirectory(root, "interop-");
            boolean remote = options.containsKey("server");
            if(options.containsKey("restoreServer")) {
                String address=options.getString("restoreServer");
                // 由 Android 产生完整历史并发布到空服务目录，再交给独立 Windows 客户端解密。
                Path local=run.resolve("source.pbsync");
                try(var source=new SpaceSession(SqlVault.create(app,local,"restore-fixture".toCharArray()),run,false)) {
                    checkFeatures(app,source,run,false);
                    source.save(null,"login","Android remote","https://android.example.test/","android","device-test","",null);
                    RemoteVault.restore(new DavStorage(address,"fixture","fixture-only".toCharArray()),"fixture-master".toCharArray(),source.storage());
                    try(var reopened=new RemoteVault(new DavStorage(address,"fixture","fixture-only".toCharArray()),"fixture-master".toCharArray())) {
                        long[] counts={0,0};
                        source.storage().visitHistory((b,c,r)->counts[0]++);
                        reopened.visitHistory((b,c,r)->counts[1]++);
                        check(counts[0]==counts[1] && reopened.identity().equals(source.storage().identity()),"恢复遗漏身份或历史");
                    }
                } finally { Files.deleteIfExists(local); }
                report.putString("verification","remote-restore-passed");
                finish(Activity.RESULT_OK,report);
                return;
            }
            if (remote) {
                String url = options.getString("server");
                DavStorage transport = new DavStorage(url, "fixture", "fixture-only".toCharArray());
                try (SpaceSession session = new SpaceSession(new RemoteVault(transport, "fixture-master".toCharArray()), run, true)) {
                    check(session.entries(false).stream().anyMatch(row -> row.title().equals("concurrent")), "远端收藏不匹配");
                    // Windows 创建的远端库在 Android 使用相同的材料校验清单；错误密钥不能打开它。
                    session.storage().verifyMasterPassword("fixture-master".toCharArray());
                    byte[] recovery=session.deviceKey();
                    try {
                        try(var same=new RemoteVault(transport,java.util.Base64.getEncoder().encodeToString(recovery).toCharArray())) {
                            check(same.identity().equals(session.storage().identity()),"恢复密钥打开了错误的远端库");
                        }
                        recovery[0]^=1;
                        boolean rejected=false;
                        try(var invalid=new RemoteVault(transport,java.util.Base64.getEncoder().encodeToString(recovery).toCharArray())) { }
                        catch(Exception expected) { rejected=true; }
                        check(rejected,"错误的远端恢复密钥获准访问");
                    } finally { java.util.Arrays.fill(recovery,(byte)0); }
                    checkFeatures(app,session,run,true);
                    session.save(null, "login", "Android remote", "https://android.example.test/", "android", "device-test", "", null);
                    check(session.entries(false).stream().anyMatch(row -> row.title().equals("Android remote")), "远端保存失败");
                }
                try (var files = Files.list(run)) {
                    check(files.allMatch(p -> p.getFileName().toString().matches("device-id(\\.lock)?")), "发现远端副本");
                }
            } else {
                Path original = root.resolve("windows-fixture.pbsync");
                boolean windows = Files.exists(original);
                Path file = windows ? original : run.resolve("test.pbsync");
                char[] password = (windows ? "测试口令" : java.util.Base64.getEncoder().encodeToString(new byte[32])).toCharArray();
                if (!windows) {
                    try (var created = SqlVault.create(app, file, password)) { check(created != null, "未能创建文件"); }
                    boolean duplicate=false;
                    try (var existing=SqlVault.create(app,file,"other".toCharArray())) { }
                    catch (java.io.IOException expected) { duplicate=true; }
                    check(duplicate,"重复创建覆盖了已有保险库");
                }
                try (SpaceSession session = new SpaceSession(SqlVault.unlock(file, password), run, true)) {
                    check(session.entries(false).size() >= 2, "系统文件夹缺失");
                    if (windows) check(session.entries(false).stream().anyMatch(row -> row.title().equals("changed bookmark")), "Windows 收藏不匹配");
                    else verifyBookmarkAI(session);
                    session.select(false);
                    checkFeatures(app,session,run,windows);
                    if (windows) {
                        var row = session.entries(false).stream().filter(e -> e.title().equals("synthetic credential")).findFirst().get();
                        check(session.detail(row.id()).password().equals("synthetic-local-secret-80519"), "Windows 密码不匹配");
                    }
                    session.save(null,"login","Android local","https://android.example.test/","android","device-test","",null);
                }
                boolean refused = false;
                try (var invalid = SqlVault.open(file, "wrong".toCharArray(), null)) { }
                catch (Exception expected) { refused = true; }
                check(refused && Files.exists(file), "错误口令处理异常");
                try (SpaceSession session = new SpaceSession(SqlVault.unlock(file, password), run, false)) {
                    var row = session.entries(false).stream().filter(e -> e.title().equals("Android local")).findFirst().get();
                    check(session.detail(row.id()).password().equals("device-test"), "重开后密码不匹配");
                }
            }
            report.putString("verification", remote ? "direct-webdav-passed" : "local-vault-passed");
            finish(Activity.RESULT_OK, report);
        } catch (Throwable error) {
            report.putString("failure", android.util.Log.getStackTraceString(error));
            finish(Activity.RESULT_CANCELED, report);
        }
    }
}
