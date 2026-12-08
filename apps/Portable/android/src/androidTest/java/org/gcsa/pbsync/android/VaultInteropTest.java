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
    /** 通过实际首屏控件打开 APK 内的保险库并锁定，两次进入都须看到同一位置。 */
    private void checkLanding(Context app) throws Exception {
        VaultLocations locations = new VaultLocations(app);
        Path file = java.nio.file.Paths.get(locations.newLocation(null,"ui-"+java.util.UUID.randomUUID()));
        String previous = locations.recent();
        try (var fixture=SqlVault.create(app,file,"ui-fixture".toCharArray())) {
            locations.remember(file.toString());
        }
        Activity screen=startActivitySync(new Intent(app,MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        try {
            AtomicReference<Throwable> problem=new AtomicReference<>();
            runOnMainSync(()->{
                try {
                    View root=screen.getWindow().getDecorView();
                    for(String label:new String[]{"打开保险库","新建保险库","连接 WebDAV","解锁"})
                        check(find(root,Button.class,label)!=null,"首屏缺少"+label);
                    check(find(root,TextView.class,file.toString())!=null,"最近位置未显示");
                    ((EditText)find(root,EditText.class,null)).setText("ui-fixture");
                    find(root,Button.class,"解锁").performClick();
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
            check(locked[0],"最近保险库未能经首屏解锁并重新锁定");
        } finally {
            runOnMainSync(screen::finish);
            locations.remember(previous);
            Files.deleteIfExists(file);
        }
    }
    @Override public void onStart() {
        Bundle report = new Bundle();
        try {
            Context app = getTargetContext();
            if(options.containsKey("landing")) {
                checkLanding(app);
                report.putString("verification","landing-passed");
                finish(Activity.RESULT_OK,report);
                return;
            }
            Path root = app.getCacheDir().toPath();
            Path run = Files.createTempDirectory(root, "interop-");
            boolean remote = options.containsKey("server");
            if (remote) {
                String url = options.getString("server");
                DavStorage transport = new DavStorage(url, "fixture", "fixture-only".toCharArray());
                try (SpaceSession session = new SpaceSession(new RemoteVault(transport, "fixture-master".toCharArray()), run, true)) {
                    check(session.entries(false).stream().anyMatch(row -> row.title().equals("concurrent")), "远端收藏不匹配");
                    session.select(false);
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
