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

    void verify(boolean render) throws Exception {
        this.render = render;
        VaultLocations locations = new VaultLocations(app);
        String previous = locations.recent();
        Path path = Paths.get(locations.newLocation(null, "Android-" + UUID.randomUUID()));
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
            click("收藏夹栏");
            expect("3 项");
            click("HTTP 请求 · 更多操作");
            expect("在浏览器打开");
            expect("复制网址");
            click("网页工具");
            expect("保存为 Markdown");
            click("取消");
            click("同步");
            expect("恢复到空 WebDAV 目录");
            render("sync");
            click("密码库");
            expect("隔离账号");
            click("新增账号");
            click("密码生成器");
            click("生成并填入 20 位密码");
            runner.untilUi("生成器只填入编辑器", () -> field("密码") != null && field("密码").length() == 20);
            click("关闭");
            click("AI 助手");
            expect("有什么可以帮你？");
            render("welcome");
            click("模型设置");
            type("API 地址", server.address());
            type("API 密钥", "fixture-key");
            runner.untilUi("点击加载模型", () -> {
                View model = field("选择或输入模型");
                if (model == null) return false;
                model.requestFocus();
                model.performClick();
                return true;
            });
            runner.untilUi("返回可筛选列表", () -> {
                var model = (AutoCompleteTextView)field("选择或输入模型");
                if (model.getAdapter() == null || model.getAdapter().getCount() != 2) return false;
                model.setText("astra");
                return true;
            });
            runner.untilUi("模型按子串过滤", () -> {
                var model = (AutoCompleteTextView)field("选择或输入模型");
                if (model.getAdapter().getCount() != 1) return false;
                model.setText(model.getAdapter().getItem(0).toString(), false);
                model.dismissDropDown();
                return true;
            });
            click("保存设置");
            expect("切换模型，GPT-6.3 Astra");
            AssistantStore store = new AssistantStore(app, path.toString(), identity);
            check(store.load().model().equals("gpt-6.3-astra"), "展示名覆盖模型 ID");
            check(new AssistantStore(app, path + "-second", identity).load() == null, "模型配置串库");
            check(new AssistantStore(app, path.toString(), "different-id").load() == null, "同路径换库后沿用了旧设置");
            click("切换模型，GPT-6.3 Astra");
            expect("切换模型");
            click("取消");
            type("输入消息…", "你好");
            click("发送");
            expect("你好，很高兴帮你整理收藏。");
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
