package org.gcsa.pbsync.android;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.view.View;
import android.widget.Button;
import android.widget.EditText;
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
            return button.performClick();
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
        click("同步");
    }

    private void ready() {
        runner.untilUi("同步完成", 90000, () -> {
            check(visible(TextView.class, "同步需要处理") == null, "同步连接失败");
            return visible(TextView.class, "已开启双向同步") != null;
        });
    }

    void verify(Context app, Path run, String url) throws Exception {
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
            enter("连接", "服务器地址", url, "用户名", "fixture", "密码", "fixture-only");
            // 返回后重查目录，旧的主密码和已探测授权不能复用。
            click("返回");
            enter("连接", "服务器地址", url, "用户名", "fixture", "密码", "fixture-only");
            enter("确认", "确认当前主密码", MASTER);
            ready();
            check(binding.exists(), "未保存本机授权");
            click("立即同步");
            ready();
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
            click("密码库");
            runner.untilUi("自动拉取远端账号", () -> visible(TextView.class, "sync test") != null);
            click("同步");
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
        } finally {
            runner.runOnMainSync(activity::finish);
            locations.remember(previous);
            if (binding.exists()) binding.remove();
            Files.deleteIfExists(file);
        }
    }
}
