package org.gcsa.pbsync.android;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.view.View;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.UUID;
import org.gcsa.pbsync.*;
import static org.gcsa.pbsync.android.VaultInteropTest.*;

/** 使用临时回环服务和合成数据操作真实同步页，确认锁定停止调度、解锁重新加载授权及主动断开。 */
final class TestSyncUi {
    private static final String MASTER = "fixture-master";
    private final VaultInteropTest runner;

    TestSyncUi(VaultInteropTest runner) { this.runner = runner; }

    private void click(String label) {
        runner.untilUi(label, 90000, () -> {
            View view = visible(android.widget.LinearLayout.class, label);
            if (view == null) view = visible(TextView.class, label);
            while (view != null && !view.isClickable()) view = view.getParent() instanceof View parent ? parent : null;
            return view != null && view.isEnabled() && view.performClick();
        });
    }

    // 首批列表加载时导航会暂缓切换。以目标页真正选中为准，避免把点击回调当作切换成功。
    private void selectTab(String label) {
        runner.untilUi("切换到" + label, 90000, () -> {
            View tab = visible(android.widget.LinearLayout.class, label);
            if (tab == null) return false;
            if (tab.isSelected()) return true;
            if (tab.isEnabled()) tab.performClick();
            return false;
        });
    }

    private void enter(String action, String... pairs) {
        runner.untilUi(action, 90000, () -> {
            View button = visible(Button.class, action);
            if (button == null || !button.hasWindowFocus()) return false;
            // 主操作应占据至少三分之一的弹窗宽度，避免回退到右下角小文字按钮。
            View root = button.getRootView();
            if (button.getWidth() == 0) return false;
            check(button.getWidth() * 3 >= root.getWidth(), "弹窗主按钮过窄");
            for (int i = 0; i < pairs.length; i += 2) {
                TextView label = (TextView)find(root, TextView.class, pairs[i]);
                EditText input = root.findViewById(label.getLabelFor());
                input.setText(pairs[i + 1]);
            }
            boolean initializing = find(root, TextView.class, "确认当前主密码") != null;
            if (initializing) {
                check(find(root, TextView.class, "使用同一主密码，解锁后自动同步。") != null
                    && find(root, TextView.class, "本机会保存登录信息，用于自动同步。") == null, "同步确认说明重复");
            }
            if (!button.performClick()) return false;
            // 在同一主线程回调中检查连接动画，避免依赖测试服务器的响应速度。
            if (initializing) checkProgress("正在连接…");
            return true;
        });
    }

    private void unlock() {
        runner.untilUi("解锁测试库", () -> {
            EditText input = (EditText)visible(EditText.class, null);
            View button = visible(Button.class, "解锁");
            if (input == null || button == null) return false;
            input.setText(MASTER);
            return button.performClick();
        });
        selectTab("同步");
    }

    private void ready() {
        runner.untilUi("同步完成", 90000, () -> {
            check(visible(TextView.class, "同步未完成") == null, "同步连接失败");
            return visible(TextView.class, "已开启自动同步") != null;
        });
    }

    /** 进度动画和状态文案同属一个页面，不能在已就绪后残留。 */
    private void checkProgress(String state) {
        View title = visible(TextView.class, state);
        check(title != null, "同步忙碌状态未展示");
        ProgressBar spinner = (ProgressBar)find(title.getRootView(), ProgressBar.class, null);
        check(spinner != null && spinner.isShown() && spinner.isIndeterminate(), "同步进度圈未展示");
    }

    private void refresh(Activity activity, boolean render) {
        runner.untilUi("自动同步状态卡", () -> {
            Button refresh = (Button)visible(Button.class, "立即同步");
            if (refresh == null || !refresh.isEnabled() || refresh.getWidth() == 0) return false;
            check(refresh.getContentDescription().equals("立即同步") && !refresh.getText().toString().equals("立即同步"),
                "刷新应为带读屏说明的图标按钮");
            check(visible(ProgressBar.class, null) == null, "同步完成后进度未消失");
            // 仅在本次合成库已同步、密码弹窗已关闭后渲染测试页面。
            if (render) {
                try { renderFixture(activity, activity.findViewById(android.R.id.content), "sync"); }
                catch (java.io.IOException error) { throw new AssertionError(error); }
            }
            check(refresh.performClick(), "手动刷新不可用");
            checkProgress("正在同步…");
            check(!visible(Button.class, "立即同步").isEnabled() && !visible(Button.class, "断开同步").isEnabled(),
                "同步期间仍可重复操作");
            return true;
        });
    }

    /** 用独立控件模拟分屏和恢复宽度，不修改整机字号，也不改变真实同步卡的布局。 */
    private static void checkDetailsLayout(Activity activity) {
        LibraryUi ui = new LibraryUi(activity);
        TextView address = ui.text("https://example.test/dav/fixture/", 20, LibraryUi.MUTED, false);
        Button unlink = ui.button("断开同步", false, () -> {});
        unlink.setTextSize(20);
        var details = new SyncPage.ConnectionDetails(address, unlink);
        int height = View.MeasureSpec.makeMeasureSpec(0, View.MeasureSpec.UNSPECIFIED);
        int narrow = ui.dp(220);
        details.measure(View.MeasureSpec.makeMeasureSpec(narrow, View.MeasureSpec.EXACTLY), height);
        details.layout(0, 0, narrow, details.getMeasuredHeight());
        check(details.getOrientation() == LinearLayout.VERTICAL && address.getWidth() == narrow
            && unlink.getTop() >= address.getBottom() && unlink.getHeight() >= ui.dp(48),
            "大字号下地址与断开按钮未分行或触控区过小");
        int wide = ui.dp(1200);
        details.measure(View.MeasureSpec.makeMeasureSpec(wide, View.MeasureSpec.EXACTLY), height);
        check(details.getOrientation() == LinearLayout.HORIZONTAL && address.getMeasuredWidth() + unlink.getMeasuredWidth() == wide,
            "恢复宽度后仍分行或按钮被挤出");
    }

    void verify(Context app, Path run, String url, boolean render) throws Exception {
        check(url.startsWith("http://127.0.0.1:"), "仅允许测试服务");
        VaultLocations locations = new VaultLocations(app);
        String previous = locations.recent();
        Path file = legacyFixture(locations, "sync-" + UUID.randomUUID());
        SyncBinding binding;
        try (var local = SqlVault.create(app, file, MASTER.toCharArray())) {
            binding = new SyncBinding(app, local);
        }
        locations.remember(file.toString());
        Activity activity = runner.startActivitySync(new Intent(app, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        try {
            unlock();
            click("开启同步");
            // 先提交无法通过本地校验的地址，确认修正时保留原表单且不会向公网发送凭据。
            enter("连接", "服务器地址", "http://example.test/dav/", "用户名", "fixture", "密码", "fixture-only");
            runner.untilUi("同步地址原位纠错", () -> {
                View warning = visible(TextView.class, "HTTP 仅支持局域网 IP 地址，其他地址请使用 HTTPS。");
                if (warning == null) return false;
                View form = warning.getRootView();
                EditText secret = form.findViewById(find(form, TextView.class, "密码").getLabelFor());
                check(secret.isEnabled() && secret.getTransformationMethod() != null && secret.length() > 0,
                    "地址校验后丢失口令或未隐藏");
                check(find(form, Button.class, "连接").isEnabled(), "同步表单不能重试");
                return true;
            });
            enter("连接", "服务器地址", url);
            click("返回");
            runner.untilUi("返回重新输入登录密码", () -> {
                View button = visible(Button.class, "连接");
                if (button == null || !button.hasWindowFocus()) return false;
                View form = button.getRootView();
                EditText password = form.findViewById(find(form, TextView.class, "密码").getLabelFor());
                check(password.length() == 0, "返回仍保留服务器密码");
                return true;
            });
            enter("连接", "服务器地址", url, "用户名", "fixture", "密码", "fixture-only");
            enter("确认", "确认当前主密码", MASTER);
            ready();
            check(binding.exists(), "未保存本机授权");
            runner.runOnMainSync(() -> checkDetailsLayout(activity));
            // 定时或手动刷新只允许替换服务器区，不能折叠用户正在查看的位置。
            click("本地保险库");
            String location = "应用内 / " + file.getFileName();
            runner.untilUi("查看当前库位置", () -> visible(TextView.class, location) != null);
            refresh(activity, render);
            ready();
            runner.untilUi("刷新保留展开位置", () -> visible(TextView.class, location) != null);
            click("锁定");
            runner.untilUi("锁定后回到解锁页", () -> visible(Button.class, "解锁") != null);
            DavStorage dav = new DavStorage(url, "fixture", "fixture-only".toCharArray());
            try (var remote = new SpaceSession(new RemoteVault(dav, MASTER.toCharArray()), run, false)) {
                remote.save(null, "login", "sync test", "https://example.test/", "demo", "secret", "", null);
            }
            try (var local = SqlVault.open(file, MASTER.toCharArray(), null)) {
                check(local.entries(false, false).isEmpty(), "锁定期间仍导入数据");
            }
            unlock();
            ready();
            selectTab("密码库");
            runner.untilUi("自动拉取远端账号", () -> visible(TextView.class, "sync test") != null);
            selectTab("同步");
            click("断开同步");
            runner.untilUi("确认仅移除本机授权", () -> {
                View title = visible(TextView.class, "断开同步？");
                return title != null && find(title.getRootView(), Button.class, "断开同步").performClick();
            });
            runner.untilUi("断开完成", () -> visible(TextView.class, "开启同步") != null && !binding.exists());
            try (var local = SqlVault.open(file, MASTER.toCharArray(), null);
                 var remote = new RemoteVault(dav, MASTER.toCharArray())) {
                check(local.entries(false, false).size() == 1 && remote.entries(false, false).size() == 1, "断开误删数据");
            }
            // 直连成功且未开启记住密码时会清除历史登录。仅在没有已存账号的专用模拟器验证此路径。
            if (!app.getSharedPreferences("vault-locations-v2", Context.MODE_PRIVATE).contains("server")) {
                verifyServerLogin(url, locations);
            }
        } finally {
            runner.runOnMainSync(activity::finish);
            locations.remember(previous);
            if (binding.exists()) binding.remove();
            Files.deleteIfExists(file);
        }
    }

    /** 登录正确但主密码错误时留在弹窗，只改主密码即可打开刚同步的服务器保险库。 */
    private void verifyServerLogin(String url, VaultLocations locations) {
        click("锁定");
        click("连接服务器");
        enter("连接", "服务器地址", url, "用户名", "fixture", "密码", "fixture-only", "解锁保险库", "wrong-fixture");
        runner.untilUi("区分服务器密码和保险库主密码", 90000,
            () -> visible(TextView.class, "无法解锁，请核对主密码或恢复密钥。") != null);
        enter("连接", "解锁保险库", MASTER);
        runner.untilUi("成功后关闭登录表单并进入服务器保险库", 90000, () ->
            visible(Button.class, "锁定") != null && visible(Button.class, "连接") == null
                && url.equals(locations.recent()) && !locations.hasLogin(url));
        selectTab("密码库");
        runner.untilUi("读取服务器条目", () -> visible(TextView.class, "sync test") != null);
    }
}
