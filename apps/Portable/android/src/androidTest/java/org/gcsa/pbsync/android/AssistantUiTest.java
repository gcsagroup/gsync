package org.gcsa.pbsync.android;

import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.view.View;
import android.view.ViewGroup;
import android.widget.*;
import org.gcsa.pbsync.SpaceSession;
import okhttp3.*;
import java.nio.file.*;
import java.util.*;
import java.util.concurrent.atomic.AtomicInteger;
import static org.gcsa.pbsync.android.VaultInteropTest.*;

/** 仅用临时库验收原生导航、模型设置和分类。测试结束还原最近位置，不访问用户的库或模型。 */
final class AssistantUiTest {
    private final VaultInteropTest runner;
    private final Context app;
    private MainActivity screen;
    private boolean render;

    AssistantUiTest(VaultInteropTest runner, Context app) {
        this.runner = runner;
        this.app = app;
    }

    private void click(String title) {
        runner.untilUi(title, () -> {
            View action = visible(Button.class, title);
            if (action == null) action = visible(LinearLayout.class, title);
            if (action == null) action = visible(TextView.class, title);
            // 原生菜单的点击由 ListView 分发，文字行本身没有 OnClickListener。
            while (action != null && !action.isClickable()) {
                if (action.getParent() instanceof ListView list) {
                    int position = list.getPositionForView(action);
                    return position >= 0 && list.performItemClick(action, position, list.getItemIdAtPosition(position));
                }
                action = action.getParent() instanceof View parent ? parent : null;
            }
            return action != null && action.isEnabled() && action.performClick();
        });
    }

    private void expect(String title) {
        runner.untilUi(title, () -> visible(TextView.class, title) != null);
    }

    private static EditText field(View view, String hint) {
        if (view instanceof EditText input && hint.equals(input.getHint())) return input;
        if (view instanceof ViewGroup group) {
            for (int i = 0; i < group.getChildCount(); i++) {
                EditText found = field(group.getChildAt(i), hint);
                if (found != null) return found;
            }
        }
        return null;
    }

    private static EditText field(String hint) {
        for (View window : android.view.inspector.WindowInspector.getGlobalWindowViews()) {
            EditText result = field(window, hint);
            if (result != null && result.isShown()) return result;
        }
        return null;
    }

    private void type(String hint, String value) {
        runner.untilUi(hint, () -> {
            EditText input = field(hint);
            if (input == null) return false;
            input.setText(value);
            return true;
        });
    }

    /** 可选渲染只绘制合成内容所在的 Activity，不记录键盘、安全弹窗或其他应用窗口。 */
    private void render(String name) throws Exception {
        if (!render) return;
        android.os.SystemClock.sleep(350);
        Bitmap[] frame = new Bitmap[1];
        runner.untilUi("绘制临时界面", () -> {
            View root = screen.findViewById(android.R.id.content);
            if (root.getWidth() == 0 || root.getHeight() == 0) return false;
            frame[0] = Bitmap.createBitmap(root.getWidth()/2, root.getHeight()/2, Bitmap.Config.ARGB_8888);
            Canvas canvas = new Canvas(frame[0]);
            canvas.scale(0.5f, 0.5f);
            root.draw(canvas);
            return true;
        });
        try (var file = app.openFileOutput("fixture-" + name + ".png", Context.MODE_PRIVATE)) {
            frame[0].compress(Bitmap.CompressFormat.PNG, 100, file);
        } finally { frame[0].recycle(); }
    }

    /** 短屏和放大字号下四个快捷入口仍需完整可点；比测试设备更矮的横屏允许滚动。 */
    private void checkPresets() {
        runner.untilUi("快捷操作完整可点", () -> {
            View root = screen.findViewById(android.R.id.content);
            float density = app.getResources().getDisplayMetrics().density;
            boolean narrow = screen.getResources().getConfiguration().screenWidthDp < 360;
            TextView title = (TextView)visible(TextView.class, "AI 助手");
            TextView heading = (TextView)visible(TextView.class, "有什么可以帮你？");
            TextView model = (TextView)visible(TextView.class, "选择模型");
            EditText draft = field("输入消息…");
            if (title == null || heading == null || model == null || draft == null) return false;
            checkTextSize(title, narrow ? 17 : 20);
            checkTextSize(heading, narrow ? 16 : 19);
            checkTextSize(draft, narrow ? 14 : 15);
            checkTextSize(model, narrow ? 12 : 13);
            boolean allowScroll = root.getHeight() < 540 * density || screen.getResources().getConfiguration().fontScale > 1.3f;
            for (String label : new String[]{"整理收藏", "总结要点", "对比观点", "阅读顺序"}) {
                Button tile = (Button)visible(Button.class, label);
                if (tile == null || !tile.isClickable() || tile.getHeight() < 48 * density) return false;
                checkTextSize(tile, narrow ? 13 : 14);
                if (allowScroll) continue;
                android.graphics.Rect area = new android.graphics.Rect();
                if (!tile.getGlobalVisibleRect(area) || area.height() < tile.getHeight()) return false;
            }
            return true;
        });
    }

    /** 只有显式指定带软键盘的模拟器才验证 IME，其他测试设备可能只接了物理键盘。 */
    private void checkKeyboard(String hint, boolean editor) {
        runner.untilUi("输入框获取焦点", () -> {
            EditText input = field(hint);
            return input != null && input.hasWindowFocus() && input.requestFocus();
        });
        runner.untilUi("软键盘显示", () -> {
            EditText input = field(hint);
            if (input.getRootWindowInsets().isVisible(android.view.WindowInsets.Type.ime())) return true;
            input.getWindowInsetsController().show(android.view.WindowInsets.Type.ime());
            return false;
        });
        // 编辑面板拥有独立窗口，检查保存按钮。主页面才需要切换应用导航的可见性。
        if (editor) {
            runner.untilUi("键盘上方保留编辑操作", () -> {
                View save = visible(Button.class, "保存");
                android.graphics.Rect bounds = new android.graphics.Rect();
                return save != null && save.getGlobalVisibleRect(bounds) && bounds.height() == save.getHeight();
            });
        } else {
            runner.untilUi("输入时自动隐藏标签栏", () -> visible(LinearLayout.class, "同步") == null);
            runner.untilUi("输入时自动隐藏悬浮按钮", () -> visible(Button.class, "新增收藏") == null);
        }
        // 窄屏输入法的高度因系统镜像而异，失败时只报告像素范围，不记录字段内容。
        int[] dimensions = new int[3];
        try {
            runner.untilUi("输入框完整可见", () -> {
                EditText input = field(hint);
                android.graphics.Rect bounds = new android.graphics.Rect();
                dimensions[0] = input.getHeight();
                dimensions[1] = input.getGlobalVisibleRect(bounds) ? bounds.height() : 0;
                View scroll = find(input.getRootView(), ScrollView.class, null);
                dimensions[2] = scroll == null ? -1 : scroll.getHeight();
                if (dimensions[1] < dimensions[0] || dimensions[1] == 0) return false;
                input.getWindowInsetsController().hide(android.view.WindowInsets.Type.ime());
                return true;
            });
        } catch (AssertionError failure) {
            throw new AssertionError("输入框、可见区、滚动区高度 " + Arrays.toString(dimensions), failure);
        }
        runner.untilUi("收起软键盘", () -> !field(hint).getRootWindowInsets().isVisible(android.view.WindowInsets.Type.ime()));
        if (!editor) runner.untilUi("恢复底栏", () -> visible(LinearLayout.class, "同步") != null);
    }

    /** 在真实目录里测试筛选、长按和空回收站，防止返回后跳回根目录。 */
    private void checkFolder(boolean ime) throws Exception {
        click("收藏夹栏");
        expect("3 项");
        // 文件夹标题比一级标题小一档，搜索框和列表正文使用相同的基础字号。
        runner.untilUi("目录标题与列表字号", () -> {
            TextView row = (TextView)visible(TextView.class, "HTTP 请求");
            if (row == null) return false;
            boolean narrow = screen.getResources().getConfiguration().screenWidthDp < 360;
            checkTextSize((TextView)visible(TextView.class, "收藏夹栏"), narrow ? 16 : 18);
            checkTextSize(field("搜索标题、网址"), narrow ? 14 : 15);
            checkTextSize(row, narrow ? 14 : 15);
            return true;
        });
        render("folder");
        if (ime) checkKeyboard("搜索标题、网址", false);
        type("搜索标题、网址", "DNS");
        expect("找到 1 项");
        type("搜索标题、网址", "无匹配结果");
        expect("没有找到匹配的内容");
        click("清除搜索");
        expect("3 项");
        runner.untilUi("长按收藏", () -> {
            View row = visible(TextView.class, "HTTP 请求");
            while (row != null && !row.isLongClickable()) row = row.getParent() instanceof View p ? p : null;
            return row != null && row.performLongClick();
        });
        runner.untilUi("底部菜单受截屏保护", () -> {
            View item = visible(TextView.class, "复制网址");
            if (item == null) return false;
            var params = (android.view.WindowManager.LayoutParams)item.getRootView().getLayoutParams();
            check((params.gravity & android.view.Gravity.VERTICAL_GRAVITY_MASK) == android.view.Gravity.BOTTOM,
                "菜单没有贴底");
            check((params.flags & android.view.WindowManager.LayoutParams.FLAG_SECURE) != 0, "菜单缺少截屏保护");
            return true;
        });
        click("取消");
        click("更多操作");
        click("回收站");
        expect("回收站为空");
        click("返回列表");
        expect("3 项");
        expect("HTTP 请求");
    }

    /** 进入非默认子目录后，新建直接写入当前目录，编辑仍可改位置。 */
    private void checkNestedCreation() {
        click("收藏夹");
        click("收藏夹栏");
        click("网络基础");
        expect("0 项");
        click("更多操作");
        click("新建文件夹");
        type("请输入标题", "子目录");
        runner.untilUi("新建文件夹隐藏目录", () -> visible(TextView.class, "所在文件夹") == null);
        click("保存");
        // 标题也会出现在仍未关闭的输入框中，等待目录计数确认事务和列表刷新都已完成。
        expect("1 项");
        expect("子目录");
        click("新增收藏");
        type("请输入标题", "子目录收藏");
        type("请输入网址", "https://example.test/nested");
        runner.untilUi("新增收藏隐藏目录", () -> visible(TextView.class, "所在文件夹") == null);
        click("保存");
        expect("2 项");
        expect("子目录收藏");
        runner.untilUi("保存不显示多余状态", () -> visible(TextView.class, "已保存") == null);
        click("子目录收藏");
        expect("所在文件夹");
        click("关闭");
    }

    /** 实际弹出输入法，验证候选区与操作栏仍有点击高度，搜索键只收起输入法。 */
    private void checkPickerKeyboard(String action) {
        String hint = "搜索或输入模型名称";
        runner.untilUi("模型搜索获取焦点", () -> {
            EditText query = field(hint);
            return query != null && query.hasWindowFocus() && query.requestFocus();
        });
        // 新窗口获得焦点早于输入法绑定。等待系统真正显示，不能把一次 show 请求当成已弹出。
        runner.untilUi("模型搜索键盘显示", () -> {
            EditText query = field(hint);
            if (query.getRootWindowInsets().isVisible(android.view.WindowInsets.Type.ime())) return true;
            query.getWindowInsetsController().show(android.view.WindowInsets.Type.ime());
            return false;
        });
        runner.waitForIdleSync();
        runner.untilUi("键盘上方保留模型与确认", () -> {
            EditText query = field(hint);
            if (!query.getRootWindowInsets().isVisible(android.view.WindowInsets.Type.ime())) return false;
            ListView list = (ListView)visible(ListView.class, "可选模型");
            if (list == null || list.getCount() != 81) return false;
            View button = find(list.getRootView(), Button.class, action);
            android.graphics.Rect area = new android.graphics.Rect();
            int minimum = Math.round(48 * app.getResources().getDisplayMetrics().density);
            if (button == null || !button.getGlobalVisibleRect(area) || area.height() < minimum
                    || !list.getGlobalVisibleRect(area) || area.height() < minimum) return false;
            query.onEditorAction(android.view.inputmethod.EditorInfo.IME_ACTION_SEARCH);
            return true;
        });
        runner.untilUi("模型搜索收起键盘且保留选择页", () -> field(hint) != null
            && !field(hint).getRootWindowInsets().isVisible(android.view.WindowInsets.Type.ime()));
        runner.waitForIdleSync();
    }

    /** 两个入口必须在同一窗口内滚动，滚动后搜索与提交位置不变。 */
    private void checkModelList(String action) {
        int[] bounds = new int[2];
        runner.untilUi("长列表可滚动", () -> {
            ListView list = (ListView)visible(ListView.class, "可选模型");
            EditText input = field("搜索或输入模型名称");
            // 数据回调与 ListView 重排在不同帧。第一帧仍可能只有旧行或尚未消化筛选定位。
            if (list == null || list.getCount() != 81 || list.isLayoutRequested() || list.getChildCount() == 0
                    || list.getHeight() <= 0 || !list.canScrollVertically(1)) return false;
            View button = find(list.getRootView(), Button.class, action);
            check(button != null && list.getRootView() == input.getRootView(), "列表浮出了表单");
            int[] point = new int[2];
            input.getLocationInWindow(point);
            bounds[0] = point[1] + input.getHeight();
            button.getLocationInWindow(point);
            bounds[1] = point[1];
            list.getLocationInWindow(point);
            check(point[1] >= bounds[0] && point[1] + list.getHeight() <= bounds[1], "列表遮挡了搜索或按钮");
            list.scrollListBy(list.getHeight());
            return true;
        });
        runner.untilUi("滚动后控件仍可操作", () -> {
            ListView list = (ListView)visible(ListView.class, "可选模型");
            if (list.getFirstVisiblePosition() == 0) return false;
            View button = find(list.getRootView(), Button.class, action);
            int[] point = new int[2];
            button.getLocationInWindow(point);
            check(button.isShown() && point[1] == bounds[1], "滚动影响了按钮");
            EditText input = field("搜索或输入模型名称");
            input.getLocationInWindow(point);
            check(point[1] + input.getHeight() == bounds[0], "滚动影响了搜索框");
            list.setSelection(list.getCount() - 1);
            return true;
        });
        runner.untilUi("末行完整可见并可点选", () -> {
            ListView list = (ListView)visible(ListView.class, "可选模型");
            if (list.getLastVisiblePosition() != list.getCount() - 1) return false;
            View last = list.getChildAt(list.getChildCount() - 1);
            return last.getBottom() <= list.getHeight() && list.performItemClick(last, list.getCount() - 1, 0);
        });
        runner.untilUi("选中对应的原始模型", () -> {
            ListView list = (ListView)visible(ListView.class, "可选模型");
            return "Other Model-9，other-model-9，已选中".equals(list.getChildAt(list.getChildCount() - 1).getContentDescription());
        });
    }

    void verify(boolean render, boolean ime) throws Exception {
        this.render = render;
        VaultLocations locations = new VaultLocations(app);
        String previous = locations.recent();
        Path path = legacyFixture(locations, "Android-" + UUID.randomUUID());
        String slot = null;
        try (FixtureModel server = new FixtureModel();
             SpaceSession session = new SpaceSession(SqlVault.create(app, path, "ui-fixture".toCharArray()),
                 app.getFilesDir().toPath(), true)) {
            String identity = session.storage().identity();
            slot = AssistantStore.slot(path.toString(), identity);
            session.save(null, "folder", "网络基础", "", "", "", "", SpaceSession.TOOLBAR);
            session.save(null, "bookmark", "HTTP 请求", "https://example.test/request", "", "", "private-note", SpaceSession.TOOLBAR);
            session.save(null, "bookmark", "DNS 解析", "https://example.test/domain", "", "", "", SpaceSession.TOOLBAR);
            session.select(false);
            session.save(null, "login", "隔离账号", "", "fixture", "fixture-secret", "", null);
            locations.remember(path.toString());
            screen = (MainActivity)runner.startActivitySync(new Intent(app, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
            type("主密码或恢复密钥", "ui-fixture");
            click("解锁");
            runner.untilUi("临时库已打开", 90000, () -> visible(Button.class, "锁定") != null);
            expect("2 项");
            render("library");
            checkFolder(ime && android.os.Build.VERSION.SDK_INT >= 30);
            click("HTTP 请求 · 更多操作");
            expect("在浏览器打开");
            expect("复制网址");
            click("网页工具");
            expect("保存为 Markdown");
            click("取消");
            click("同步");
            expect("服务器同步");
            expect("开启同步");
            expect("恢复到新文件");
            expect("保存恢复密钥");
            // 导航在选中、悬停和按下时均无底板或水波纹，保留图标和标题的选中语义。
            runner.untilUi("底栏无背景", () -> {
                View tab = visible(LinearLayout.class, "AI 助手");
                if (tab == null || !(tab.getParent() instanceof ViewGroup bar) || tab.getHeight() == 0) return false;
                boolean iconsOnly = screen.getResources().getConfiguration().screenWidthDp < 360;
                int selected = 0;
                for (int i = 0; i < bar.getChildCount(); i++) {
                    ViewGroup entry = (ViewGroup)bar.getChildAt(i);
                    if (entry.isSelected()) selected++;
                    check(entry.isClickable() && entry.getContentDescription() != null, "底栏缺少点击或读屏名称");
                    check(entry.getHeight() >= 48 * screen.getResources().getDisplayMetrics().density, "底栏热区太小");
                    check(entry.getChildCount() == (iconsOnly ? 1 : 2), "底栏未按窗口宽度切换文字");
                    check(entry.getBackground() == null && entry.getChildAt(0).getBackground() == null, "底栏存在背景");
                }
                return selected == 1;
            });
            runner.untilUi("同步页标题与说明字号", () -> {
                TextView source = (TextView)visible(TextView.class, "本地保险库");
                if (source == null) return false;
                boolean narrow = screen.getResources().getConfiguration().screenWidthDp < 360;
                checkTextSize((TextView)visible(TextView.class, "同步"), narrow ? 17 : 20);
                checkTextSize(source, narrow ? 12 : 13);
                // 备份与同步的标题左侧对齐，操作行不要因分组容器叠加而被压窄。
                View backup = visible(TextView.class, "完整备份");
                View sync = visible(TextView.class, "开启同步");
                if (backup == null || sync == null || backup.getWidth() == 0) return false;
                int[] first = new int[2], second = new int[2];
                backup.getLocationInWindow(first);
                sync.getLocationInWindow(second);
                check(first[0] == second[0], "同步分组操作没有对齐");
                // 在标准测试宽度下，备份和恢复说明不应有单字落到下一行。更大字号允许折行。
                var config = screen.getResources().getConfiguration();
                if (config.screenWidthDp >= 320 && config.fontScale <= 1.3f) {
                    for (String hint : new String[]{"保存保险库的加密副本", "恢复并打开新保险库"}) {
                        TextView detail = (TextView)visible(TextView.class, hint);
                        if (detail == null || detail.getLineCount() == 0) return false;
                        check(detail.getLineCount() == 1, "同步说明意外折行");
                    }
                }
                return true;
            });
            render("sync");
            String location = "应用内 / " + path.getFileName();
            runner.untilUi("默认折叠库位置", () -> visible(TextView.class, location) == null);
            click("本地保险库");
            expect(location);
            click("本地保险库");
            runner.untilUi("再次收起库位置", () -> visible(TextView.class, location) == null);
            click("密码库");
            expect("隔离账号");
            render("accounts");
            // 两个空间分别记住本次解锁中的目录和筛选，切回时不会显示另一页的内容。
            type("搜索标题、用户名或网址", "fixture");
            expect("找到 1 项");
            click("收藏夹");
            expect("3 项");
            expect("HTTP 请求");
            click("密码库");
            expect("找到 1 项");
            expect("隔离账号");
            // 保留当前筛选直到锁定，重新解锁后应恢复到未筛选的列表。
            click("新增账号");
            // 从表单所在的窗口查找标题，避免误取主页面的同名新增入口。
            runner.untilUi("账号表单和主操作字号", () -> {
                EditText input = field("请输入用户名");
                if (input == null) return false;
                View panel = input.getRootView();
                int body = screen.getResources().getConfiguration().screenWidthDp < 360 ? 14 : 15;
                checkTextSize((TextView)find(panel, TextView.class, "新增账号"), 17);
                checkTextSize(input, body);
                checkTextSize((Button)find(panel, Button.class, "保存"), body);
                return true;
            });
            if (ime && android.os.Build.VERSION.SDK_INT >= 30) checkKeyboard("添加备注", true);
            // 弹窗关闭不改草稿，确认只填入当前预览；账号仍需显式保存。
            type("请输入密码", "fixture-only");
            click("密码生成器");
            runner.untilUi("检查账号生成器", () -> {
                TextView preview = (TextView)visible(TextView.class, "生成的密码");
                if (preview == null) return false;
                check(preview.length() == 24 && visible(Button.class, "填入密码") != null, "默认长度或填入按钮错误");
                check(visible(Button.class, "复制密码") == null, "账号生成器不应复制凭据");
                // 编辑器本身也有关闭按钮，必须操作预览所在的弹窗。
                return find(preview.getRootView(), Button.class, "关闭").performClick();
            });
            runner.untilUi("取消保留原密码", () -> visible(TextView.class, "生成的密码") == null
                && "fixture-only".contentEquals(field("请输入密码").getText()));
            click("密码生成器");
            runner.untilUi("填入当前候选密码", () -> {
                TextView preview = (TextView)visible(TextView.class, "生成的密码");
                if (preview == null) return false;
                ((SeekBar)visible(SeekBar.class, "密码长度")).setProgress(8);
                String value = preview.getText().toString();
                check(value.length() == 8 && visible(Button.class, "填入密码").performClick(), "未使用统一长度范围");
                check(value.contentEquals(field("请输入密码").getText()), "填入内容与预览不一致");
                return true;
            });
            runner.untilUi("返回账号草稿", () -> visible(Button.class, "填入密码") == null);
            click("关闭");
            // 生成的密码也是未保存修改，放弃后才能离开编辑器。
            click("放弃更改");
            click("AI 助手");
            expect("有什么可以帮你？");
            render("welcome");
            checkPresets();
            if (ime && android.os.Build.VERSION.SDK_INT >= 30) checkKeyboard("输入消息…", false);
            click("模型设置");
            click("选择或输入模型");
            type("搜索或输入模型名称", "manual-model");
            runner.untilUi("空密钥不发起模型请求", () -> visible(ProgressBar.class, "正在获取模型") == null);
            click("确定");
            expect("Manual Model");
            type("服务地址", server.address());
            type("服务密钥", "fixture-denied");
            click("选择或输入模型");
            expect("未能加载列表，可以手动输入模型名称");
            type("搜索或输入模型名称", "manual");
            runner.untilUi("手填后收起提示", () -> visible(TextView.class, "未能加载列表，可以手动输入模型名称") == null);
            click("返回");
            type("服务密钥", "fixture-key");
            click("选择或输入模型");
            if (ime && android.os.Build.VERSION.SDK_INT >= 30) checkPickerKeyboard("确定");
            checkModelList("确定");
            click("重新获取模型");
            runner.untilUi("刷新不重复模型且保留唯一选项", () -> {
                ListView list = (ListView)visible(ListView.class, "可选模型");
                return list != null && list.getCount() == 81 && visible(TextView.class, "重新获取模型") != null;
            });
            type("搜索或输入模型名称", "astra");
            runner.untilUi("模型按子串过滤", () -> {
                ListView list = (ListView)visible(ListView.class, "可选模型");
                if (list == null || list.getCount() != 1 || list.getChildCount() != 1) return false;
                return list.performItemClick(list.getChildAt(0), 0, 0);
            });
            click("确定");
            expect("GPT-6.3 Astra");
            click("保存设置");
            expect("切换模型，GPT-6.3 Astra");
            AssistantStore store = new AssistantStore(app, path.toString(), identity);
            check(store.load().model().equals("gpt-6.3-astra"), "展示名覆盖模型 ID");
            check(new AssistantStore(app, path + "-second", identity).load() == null, "模型配置串库");
            check(new AssistantStore(app, path.toString(), "different-id").load() == null, "同路径换库后沿用了旧设置");
            click("切换模型，GPT-6.3 Astra");
            expect("切换模型");
            runner.untilUi("当前模型置顶并选中", () -> {
                ListView list = (ListView)visible(ListView.class, "可选模型");
                return list != null && list.getChildCount() > 0
                    && "GPT-6.3 Astra，gpt-6.3-astra，已选中".equals(list.getChildAt(0).getContentDescription());
            });
            if (ime && android.os.Build.VERSION.SDK_INT >= 30) checkPickerKeyboard("切换");
            checkModelList("切换");
            click("取消");
            // 长消息仅送到本次本机假服务。回看历史后应可直接回到末尾，按钮不能长期遮挡内容。
            type("输入消息…", "你好\n".repeat(60).trim());
            click("发送");
            expect("你好，很高兴帮你整理收藏。");
            runner.waitForIdleSync();
            runner.untilUi("上滑回看长对话", () -> {
                ScrollView messages = (ScrollView)find(screen.findViewById(android.R.id.content), ScrollView.class, null);
                if (messages == null || !messages.canScrollVertically(-1)) return false;
                messages.scrollTo(0, 0);
                return true;
            });
            click("回到最新消息");
            runner.untilUi("末条消息可见且返回按钮隐藏", () -> {
                View reply = visible(TextView.class, "你好，很高兴帮你整理收藏。");
                android.graphics.Rect area = new android.graphics.Rect();
                return reply != null && reply.getGlobalVisibleRect(area) && area.height() == reply.getHeight()
                    && visible(TextView.class, "回到最新消息") == null;
            });
            type("输入消息…", "保留草稿");
            click("同步");
            click("AI 助手");
            expect("保留草稿");
            expect("你好，很高兴帮你整理收藏。");
            click("锁定");
            expect("解锁");
            check(server.chats.get() == 1, "普通消息触发额外请求");
            type("主密码或恢复密钥", "ui-fixture");
            click("解锁");
            runner.untilUi("重新打开", 90000, () -> visible(Button.class, "锁定") != null);
            expect("1 项");
            click("AI 助手");
            expect("切换模型，GPT-6.3 Astra");
            expect("有什么可以帮你？");
            runner.untilUi("清除草稿和历史", () -> visible(TextView.class, "保留草稿") == null
                && visible(TextView.class, "你好，很高兴帮你整理收藏。") == null);
            verifyReading(session, store, server);
            // 阅读测试用离线页面替换了整个 Activity，先恢复包含底部导航的真实页面。
            runner.runOnMainSync(screen::show);
            checkNestedCreation();
        } finally {
            if (screen != null) runner.runOnMainSync(screen::finish);
            locations.remember(previous);
            if (slot != null) app.getSharedPreferences("assistant-models", Context.MODE_PRIVATE).edit().remove(slot).commit();
            Files.deleteIfExists(path);
        }
    }

    /** 注入离线网页响应，正文提取、模型 HTTP、建议和实际 SQLCipher 提交使用正式代码。 */
    private void verifyReading(SpaceSession session, AssistantStore store, FixtureModel server) throws Exception {
        AtomicInteger fetches = new AtomicInteger();
        OkHttpClient fixture = new OkHttpClient.Builder().addInterceptor(chain -> {
            fetches.incrementAndGet();
            return new Response.Builder().request(chain.request()).protocol(Protocol.HTTP_1_1).code(200).message("OK")
                .body(ResponseBody.create("<p>网页正文，介绍域名解析与网络请求的基本原理。</p>", MediaType.get("text/html"))).build();
        }).build();
        AssistantPage[] page = new AssistantPage[1];
        try {
            runner.runOnMainSync(() -> {
                page[0] = new AssistantPage(screen, new LibraryUi(screen), session, store, new AssistantReader(fixture));
                screen.setContentView(page[0].view());
            });
            expect("切换模型，GPT-6.3 Astra");
            type("输入消息…", "保留草稿");
            click("整理收藏");
            expect("阅读 2 篇");
            expect("保留草稿");
            check(server.chats.get() == 1 && fetches.get() == 0, "未确认便读取或外发");
            render("scope");
            click("阅读 2 篇");
            expect("已读 2 篇  ›");
            expect("建议移动 2 篇收藏\n收藏夹栏 / 网络基础 · 2 篇");
            expect("查看整理结果");
            render("answer");
            check(server.chats.get() == 2 && fetches.get() == 2, "阅读数量错误");
            AssistantBooks books = new AssistantBooks(session);
            check(books.items.size() == 2 && books.items.get(0).parent().equals(SpaceSession.TOOLBAR), "预览前改库或包含密码");
            check(books.matches("整理 DNS 收藏").size() == 1, "本地关键词筛选有误");
            List<AssistantReader.Page> read = List.of(new AssistantReader.Page("a", ""), new AssistantReader.Page("b", ""));
            boolean rejected = false;
            try { books.answer("整理收藏", books.items, read, "{\"moves\":[{\"id\":1,\"folder\":3},{\"id\":1,\"folder\":3}]}"); }
            catch (java.io.IOException expected) { rejected = true; }
            check(rejected, "重复编号未拒绝");
            click("查看整理结果");
            expect("HTTP 请求 → 收藏夹栏 / 网络基础");
            click("全选");
            click("应用分类");
            expect("已应用分类 · 2 篇  ›");
            AssistantBooks after = new AssistantBooks(session);
            for (var item : after.items) check(item.parent().equals(books.folders.get(2).id()), "分类未落库");
            check(!session.bookmarks(), "分类切换了密码库视图");
            rejected = false;
            try { session.classifyBookmarks(books.generation, Map.of(books.items.get(0).id(), new SpaceSession.BookmarkTarget(SpaceSession.OTHER, null))); }
            catch (java.io.IOException expected) { rejected = true; }
            check(rejected, "接受了过期分类");
            type("输入消息…", "总结收藏");
            click("发送");
            click("阅读 2 篇");
            expect("你好，很高兴帮你整理收藏。");
            check(fetches.get() == 2, "重复阅读未使用缓存");
            // 两篇同时移动到同一个新目录，且保留原条目备注。
            String json = "{\"moves\":[{\"id\":2,\"folder\":0,\"newFolder\":\"开发参考\"},"
                + "{\"id\":1,\"folder\":0,\"newFolder\":\"开发参考\"}]}";
            var grouped = after.answer("分类收藏", after.items, read, json);
            Map<String, SpaceSession.BookmarkTarget> destinations = new LinkedHashMap<>();
            for (var move : grouped.moves()) destinations.put(move.item().id(), move.target().target());
            check(grouped.moves().get(0).item().title().equals("HTTP 请求"), "模型返回顺序覆盖了原顺序");
            session.classifyBookmarks(after.generation, destinations);
            var result = new AssistantBooks(session);
            check(result.folders.size() == 4 && result.items.get(0).parent().equals(result.items.get(1).parent())
                && result.items.get(0).parent().equals(result.folders.get(3).id()), "未按建议合并新目录");
            check(session.storage().revision(true, result.items.get(0).id()).getJSONObject("item")
                .getString("notes").equals("private-note"), "移动丢失了备注");
        } finally {
            if (page[0] != null) runner.runOnMainSync(page[0]::close);
        }
    }
}
