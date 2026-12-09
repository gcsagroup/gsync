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
        if(type.isInstance(view) && (label==null || (view instanceof TextView text && label.contentEquals(text.getText())))) return view;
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
        check(find(root,TextView.class,recent?"解锁保险库":"我的保险库")!=null,"首屏标题与当前状态不符");
        for(String action:new String[]{"打开保险库","新建保险库","连接 WebDAV"})
            check(find(root,Button.class,action)!=null,"首屏缺少"+action);
        check((find(root,EditText.class,null)!=null)==recent,"密码框与最近位置状态不符");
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
            long deadline=android.os.SystemClock.elapsedRealtime()+12000;
            boolean[] locked={false};
            while(!locked[0] && android.os.SystemClock.elapsedRealtime()<deadline) {
                runOnMainSync(()->{
                    View root=screen.getWindow().getDecorView();
                    View lock=find(root,Button.class,"锁定");
                    if(lock!=null) lock.performClick();
                    locked[0]=find(root,Button.class,"解锁")!=null && find(root,TextView.class,file.toString())!=null && lock!=null;
                });
                if(!locked[0]) android.os.SystemClock.sleep(150);
            }
            runOnMainSync(() -> {
                try { verifyLockedHome(screen.getWindow().getDecorView(), true); }
                catch (Throwable failure) { problem.set(failure); }
            });
            if (problem.get() != null) throw new AssertionError(problem.get());
            check(locked[0],"最近保险库未能经首屏解锁并重新锁定");
        } finally {
            runOnMainSync(screen::finish);
            locations.remember(previous);
            Files.deleteIfExists(file);
        }
    }
    // 等待可交互的下一帧；从当前进程窗口树操作合成表单，不截图、不使用系统剪贴板。
    private void untilUi(String label, java.util.function.BooleanSupplier action) {
        long end=android.os.SystemClock.elapsedRealtime()+12000;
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
        throw new AssertionError(label);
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
            untilUi("新建后展示恢复材料",()->{
                View saved=visible(Button.class,"我已保存");
                if(saved==null) return false;
                // 在系统实际呈现的可选中文本中读取，验证用户拿到的材料可以解锁同一库。
                for(View v:saved.getRootView().getTouchables()) {
                    if(v instanceof TextView text && text.isTextSelectable() && text.length()==44) {
                        material.set(text.getText().toString()); break;
                    }
                }
                check(material.get()!=null,"没有可保存的 32 字节恢复密钥");
                return saved.performClick();
            });
            untilUi("锁定创建的保险库",()->clickButton("锁定"));
            untilUi("恢复密钥解锁",()->{
                View mode=visible(android.widget.CheckBox.class,"使用恢复密钥");
                if(mode==null) return false;
                mode.performClick();
                EditText input=(EditText)visible(EditText.class,null);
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
            untilUi("补存得到原密钥",()->{
                View saved=visible(Button.class,"我已保存");
                if(saved==null) return false;
                check(find(saved.getRootView(),TextView.class,material.get())!=null,"补存返回了不同密钥");
                return saved.performClick();
            });
        } finally {
            material.set(null);
            runOnMainSync(screen::finish);
            locations.remember(previous);
            Files.deleteIfExists(file);
        }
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

    @Override public void onStart() {
        Bundle report = new Bundle();
        try {
            Context app = getTargetContext();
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
                        try(var same=new RemoteVault(transport,null,recovery)) {
                            check(same.identity().equals(session.storage().identity()),"恢复密钥打开了错误的远端库");
                        }
                        recovery[0]^=1;
                        boolean rejected=false;
                        try(var invalid=new RemoteVault(transport,null,recovery)) { }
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
                char[] password = (windows ? "测试口令" : "fixture-master").toCharArray();
                if (!windows) {
                    try (var created = SqlVault.create(app, file, password)) { check(created != null, "未能创建文件"); }
                    boolean duplicate=false;
                    try (var existing=SqlVault.create(app,file,"other".toCharArray())) { }
                    catch (java.io.IOException expected) { duplicate=true; }
                    check(duplicate,"重复创建覆盖了已有保险库");
                }
                try (SpaceSession session = new SpaceSession(SqlVault.open(file, password, null), run, true)) {
                    check(session.entries(false).size() >= 2, "系统文件夹缺失");
                    if (windows) check(session.entries(false).stream().anyMatch(row -> row.title().equals("changed bookmark")), "Windows 收藏不匹配");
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
                try (SpaceSession session = new SpaceSession(SqlVault.open(file, password, null), run, false)) {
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
