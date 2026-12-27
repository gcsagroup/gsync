package org.gcsa.pbsync.android;

import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.drawable.BitmapDrawable;
import android.view.View;
import android.widget.Button;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.io.ByteArrayOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.UUID;
import org.gcsa.pbsync.SpaceSession;

import static org.gcsa.pbsync.android.VaultInteropTest.*;

/** 使用独立测试库检查附件导航与卡片操作。只渲染合成数据，退出时还原最近位置。 */
final class AttachmentPageTest {
    private AttachmentPageTest() {}

    // 顶栏与卡片采用相同的物理尺寸和字形，且每个功能码位都必须在随包字体中可用。
    private static void checkActionIcons(Context context) {
        LibraryUi ui = new LibraryUi(context);
        TextView reference = ui.icon(LibraryUi.Icon.DOWNLOAD, LibraryUi.ACCENT);
        for (LibraryUi.Icon icon : LibraryUi.Icon.values()) {
            String glyph = new String(Character.toChars(icon.code));
            check(reference.getPaint().hasGlyph(glyph), "缺少操作图标 " + icon.name());
        }
        for (String label : new String[]{"返回列表", "下载附件 · 资料.zip", "删除附件 · 资料.zip"}) {
            TextView view = (TextView) visible(TextView.class, label);
            check(view != null && view.getTypeface().equals(reference.getTypeface())
                && Math.abs(view.getTextSize() - ui.dp(22)) < 1, "操作图标不一致 " + label);
        }
        // 图标集中排放，但两个点击区域之间必须留有空隙，不能共用一条触摸边界。
        View download = visible(TextView.class, "下载附件 · 资料.zip");
        View remove = visible(TextView.class, "删除附件 · 资料.zip");
        View row = (View) download.getParent();
        int left = Math.min(download.getLeft(), remove.getLeft());
        int right = Math.max(download.getRight(), remove.getRight());
        check(remove.getParent() == row && Math.abs(left + right - row.getWidth()) <= 1
            && right - left - download.getWidth() - remove.getWidth() >= ui.dp(8), "卡片操作区未居中或间距过小");
        for (View action : new View[]{download, remove}) {
            check(action.getHeight() >= ui.dp(48) && action.getWidth() >= ui.dp(48), "卡片操作热区过小");
        }
    }

    private static boolean click(String label) {
        View view = visible(View.class, label);
        while (view != null && !view.isClickable()) view = view.getParent() instanceof View parent ? parent : null;
        return view != null && view.isEnabled() && view.performClick();
    }

    // 只检查当前页面的标题，避免把网格里同名文件误判为预览标题。
    private static void checkHeading(View page, String expected) {
        TextView title = (TextView) find(page, TextView.class, expected);
        check(title != null && title.isAccessibilityHeading() && title.getMaxLines() == 1,
            "附件页和预览页应使用单行标题");
        check(find(page, TextView.class, "周末出行") == null
            && find(page, TextView.class, "周末出行 · 4 个文件") == null, "不应显示账号副标题");
    }

    private static void renderPage(MainActivity activity, String name) {
        try { renderFixture(activity, activity.findViewById(android.R.id.content), name); }
        catch (java.io.IOException error) { throw new AssertionError(error); }
    }

    private static void prepare(Context app, Path file) throws Exception {
        try (var session = new SpaceSession(SqlVault.create(app, file, "attachments-fixture".toCharArray()),
                app.getFilesDir().toPath(), false)) {
            session.save(null, "login", "周末出行", "", "", "", "", null);
            String item = session.entries(false).get(0).id();
            var icon = app.getDrawable(app.getApplicationInfo().icon);
            var bitmap = Bitmap.createBitmap(360, 360, Bitmap.Config.ARGB_8888);
            icon.setBounds(0, 0, 360, 360);
            icon.draw(new Canvas(bitmap));
            var data = new ByteArrayOutputStream();
            bitmap.compress(Bitmap.CompressFormat.PNG, 100, data);
            bitmap.recycle();
            session.attach(item, null, "应用图标.png", data.toByteArray());
            session.attach(item, null, "行程备注.txt", "合成内容".getBytes(StandardCharsets.UTF_8));
            session.attach(item, null, "资料.zip", new byte[]{1});
            session.attach(item, null, "行程.pdf", new byte[]{0});
        }
    }

    static void verify(VaultInteropTest runner, Context app, boolean render) throws Exception {
        VaultLocations locations = new VaultLocations(app);
        String previous = locations.recent();
        Path file = legacyFixture(locations, "attachments-" + UUID.randomUUID());
        MainActivity screen = null;
        try {
            prepare(app, file);
            locations.remember(file.toString());
            screen = (MainActivity) runner.startActivitySync(
                new Intent(app, MainActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
            MainActivity activity = screen;
            runner.untilUi("解锁测试库", () -> {
                EditText password = (EditText) visible(EditText.class, null);
                if (password == null) return false;
                password.setText("attachments-fixture");
                return click("解锁");
            });
            // 首批收藏加载期间点击导航会被忽略，必须等待目标页和账号真正出现。
            runner.untilUi("进入密码库", 90000, () -> {
                if (visible(Button.class, "新增账号") == null) click("密码库");
                return visible(TextView.class, "周末出行") != null;
            });
            runner.untilUi("打开账号", () -> click("周末出行"));
            // 底栏用同一份草稿的附件数量。未保存时拦截跳转，还原内容后允许打开。
            runner.untilUi("检查编辑草稿", () -> {
                View save = visible(Button.class, "保存");
                if (save == null || save.getWidth() == 0) return false;
                View root = save.getRootView();
                View shortcut = find(root, LinearLayout.class, "附件，4 个文件");
                View close = find(root, Button.class, "关闭");
                check(shortcut != null && close != null && shortcut.getParent() == close.getParent()
                    && find(shortcut, TextView.class, "4") != null && find(root, Button.class, "附件") == null,
                    "附件入口应带数量且与关闭按钮共用底栏");
                if (render) {
                    try { renderFixture(activity, root, "attachment-editor"); }
                    catch (java.io.IOException error) { throw new AssertionError(error); }
                }
                EditText notes = root.findViewById(find(root, TextView.class, "备注").getLabelFor());
                notes.setText("未保存的修改");
                check(shortcut.performClick() && visible(TextView.class, "请先保存更改，再打开附件。") != null,
                    "打开附件时丢失未保存的修改");
                notes.setText("");
                return shortcut.performClick();
            });
            runner.untilUi("检查缩略图和独立附件页", () -> {
                View page = activity.findViewById(android.R.id.content);
                AttachmentGrid grid = (AttachmentGrid) find(page, AttachmentGrid.class, null);
                if (grid == null || grid.getWidth() == 0) return false;
                var image = (ImageView) find(grid, ImageView.class, null);
                if (image == null || !(image.getDrawable() instanceof BitmapDrawable art)
                        || art.getBitmap().getWidth() != 216) return false;
                check(grid.getCount() == 5 && visible(LinearLayout.class, "添加附件") != null, "缺少添加附件卡片");
                checkHeading(page, "附件");
                checkActionIcons(activity);
                check(find(grid, AttachmentFileIcon.class, null) != null, "文档应使用文件图标");
                check(visible(TextView.class, "替换") == null && visible(TextView.class, "预览") == null,
                    "卡片不应重复提供预览或替换按钮");
                // 只有可预览文件的图文区域响应点击，下载和删除不依赖预览能力。
                View zip = visible(TextView.class, "资料");
                check(zip != null && !((View) zip.getParent()).isClickable(), "未知文件不应响应预览点击");
                check(visible(View.class, "下载附件 · 资料.zip") != null, "未知格式仍须支持下载");
                if (render) renderPage(activity, "attachments");
                return click("行程备注");
            });
            runner.untilUi("验证全文预览", () -> {
                View content = visible(TextView.class, "合成内容");
                if (content == null || content.getWidth() == 0) return false;
                check(find(activity.findViewById(android.R.id.content), AttachmentPreview.class, null) != null,
                    "预览没有在主窗口打开");
                checkHeading(activity.findViewById(android.R.id.content), "行程备注");
                if (render) renderPage(activity, "attachment-preview");
                activity.onBackPressed();
                return true;
            });
            runner.untilUi("点击文件名预览图片", () -> click("应用图标"));
            runner.untilUi("返回附件页", () -> visible(PreviewImage.class, null) != null && click("返回附件"));
            runner.untilUi("打开损坏的 PDF", () -> click("行程"));
            runner.untilUi("预览失败保留下载", () -> visible(TextView.class, "无法预览此文件，请检查格式或下载后查看。") != null
                && visible(View.class, "下载附件") != null && click("返回附件"));
            runner.untilUi("确认删除", () -> click("删除附件 · 资料.zip"));
            runner.untilUi("取消删除", () -> {
                View cancel = visible(Button.class, "取消");
                if (cancel == null) return false;
                TextView message = cancel.getRootView().findViewById(android.R.id.message);
                check(message != null && message.getText().toString().contains("资料.zip"), "删除确认应保留完整文件名");
                return cancel.performClick();
            });
            runner.untilUi("再次选择同一文件", () -> click("删除附件 · 资料.zip"));
            runner.untilUi("执行删除", () -> click("删除"));
            runner.untilUi("仅移除指定卡片", () -> {
                var grid = (AttachmentGrid) visible(AttachmentGrid.class, null);
                return grid != null && grid.getCount() == 4 && visible(View.class, "资料") == null
                    && visible(View.class, "行程备注") != null && click("返回列表");
            });
            runner.untilUi("返回原条目", () -> visible(TextView.class, "周末出行") != null);
        } finally {
            if (screen != null) runner.runOnMainSync(screen::finish);
            runner.waitForIdleSync();
            locations.remember(previous);
            Files.deleteIfExists(file);
        }
    }
}
