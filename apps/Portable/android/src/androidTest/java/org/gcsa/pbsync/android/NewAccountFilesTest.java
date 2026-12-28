package org.gcsa.pbsync.android;

import android.app.Activity;
import android.app.Instrumentation;
import android.content.ClipData;
import android.content.ContentValues;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.Uri;
import android.provider.MediaStore;
import android.view.View;
import android.widget.EditText;
import android.widget.ScrollView;
import android.widget.TextView;
import java.nio.charset.StandardCharsets;
import static org.gcsa.pbsync.android.VaultInteropTest.*;

/** 在合成库中验证选文件、取消和最终提交。仅使用本测试创建的临时媒体记录。 */
final class NewAccountFilesTest {
    private NewAccountFilesTest() {}

    private static boolean click(String label) {
        return clickAction(visible(View.class, label));
    }

    private static EditText input(MainActivity app, String name) {
        return app.findViewById(visible(TextView.class, name).getLabelFor());
    }

    // 仅替代选择器的选中动作，实际 URI 由系统提供，文件读取、摘要校验和回调均走产品路径。
    private static void pick(VaultInteropTest runner, Uri file, boolean multiple) throws Exception {
        IntentFilter filter = new IntentFilter(Intent.ACTION_OPEN_DOCUMENT);
        filter.addCategory(Intent.CATEGORY_OPENABLE);
        filter.addDataType("*/*");
        Intent result = new Intent();
        if (multiple) {
            var clips = ClipData.newRawUri("合成附件", file);
            clips.addItem(new ClipData.Item(file));
            result.setClipData(clips);
        } else result.setData(file);
        var monitor = runner.addMonitor(filter, new Instrumentation.ActivityResult(Activity.RESULT_OK, result), true);
        try {
            runner.untilUi("在原表单选择文件", () -> click("添加附件"));
            runner.untilUi("接收系统选择结果", 30000, () -> monitor.getHits() == 1);
        } finally { runner.removeMonitor(monitor); }
    }

    static void verify(VaultInteropTest runner, MainActivity app, boolean render) throws Exception {
        if (android.os.Build.VERSION.SDK_INT < 29) return;
        var resolver = app.getContentResolver();
        var info = new ContentValues();
        info.put(MediaStore.MediaColumns.DISPLAY_NAME, "新增演示.txt");
        info.put(MediaStore.MediaColumns.MIME_TYPE, "text/plain");
        info.put(MediaStore.MediaColumns.IS_PENDING, 1);
        Uri file = resolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, info);
        check(file != null, "无法创建测试附件");
        try {
            write(app, file, "选择时的内容");
            runner.untilUi("进入新增账号", () -> click("新增账号"));
            runner.untilUi("新增页直接展示附件", () -> visible(AttachmentGrid.class, null) != null);
            pick(runner, file, true);
            runner.untilUi("同名文件分别暂存", () -> {
                var grid = (AttachmentGrid) visible(AttachmentGrid.class, null);
                return grid != null && grid.getCount() == 3 && click("返回列表");
            });
            runner.untilUi("仅添加附件也要确认放弃", () -> click("放弃更改"));
            runner.untilUi("放弃不新增账号", () -> visible(TextView.class, "1 项") != null && click("新增账号"));
            runner.untilUi("填写账号草稿", () -> {
                if (visible(AttachmentGrid.class, null) == null) return false;
                input(app, "标题").setText("草稿账号");
                input(app, "密码").setText("fixture-only");
                input(app, "备注").setText("测试备注");
                return true;
            });
            pick(runner, file, true);
            runner.untilUi("移除同名文件之一", () -> click("移除附件 · 新增演示.txt"));
            runner.untilUi("再次打开真实系统文件选择器", () -> {
                var grid = (AttachmentGrid) visible(AttachmentGrid.class, null);
                return grid != null && grid.getCount() == 2 && click("添加附件");
            });
            runner.awaitDocumentPicker();
            runner.untilUi("选择时原表单不可见", () -> !app.hasWindowFocus()
                && visible(EditText.class, "草稿账号") == null);
            runner.dismissDocumentPicker();
            runner.untilUi("取消后直接恢复原草稿", () -> {
                var grid = (AttachmentGrid) visible(AttachmentGrid.class, null);
                if (grid == null || grid.getWidth() == 0 || !input(app, "标题").isEnabled()
                        || visible(TextView.class, "新增演示") == null || !app.hasWindowFocus()) return false;
                check(grid.getCount() == 2 && visible(EditText.class, "草稿账号") != null
                    && visible(EditText.class, "测试备注") != null && visible(EditText.class, "fixture-only") != null
                    && visible(View.class, "显示密码") != null, "选择器往返未恢复草稿");
                return true;
            });
            if (render) runner.runOnMainSync(() -> {
                try { renderFixture(app, app.findViewById(android.R.id.content), "new-account"); }
                catch (java.io.IOException error) { throw new AssertionError(error); }
            });
            runner.untilUi("草稿支持预览", () -> {
                if (visible(AttachmentPreview.class, null) == null) click("新增演示");
                return visible(TextView.class, "选择时的内容") != null && visible(View.class, "下载附件") == null
                    && click("返回附件");
            });
            write(app, file, "选择后文件变了");
            runner.untilUi("尝试保存已变化的来源", () -> click("保存"));
            runner.untilUi("文件变化不写入残缺账号", () ->
                visible(TextView.class, "附件内容已变化，请移除后重新选择。") != null
                && visible(EditText.class, "草稿账号") != null);
            write(app, file, "选择时的内容");
            runner.untilUi("一次保存账号和剩余附件", () -> click("保存"));
            runner.untilUi("仅创建一个完整账号", () -> visible(TextView.class, "2 项") != null && click("草稿账号"));
            runner.untilUi("已保存附件可下载和预览", () -> visible(View.class, "下载附件 · 新增演示.txt") != null
                && visible(EditText.class, "测试备注") != null && click("新增演示"));
            runner.untilUi("核对保存后的正文", () -> visible(TextView.class, "选择时的内容") != null && click("返回附件"));
            verifyEdit(runner, app, file);
        } finally { resolver.delete(file, null, null); }
    }

    // 已有账号的附件独立写入。读取失败应保留用户输入，成功后再保存字段应沿用新增附件的修订。
    private static void verifyEdit(VaultInteropTest runner, MainActivity app, Uri file) throws Exception {
        runner.untilUi("修改已有账号并保留输入", () -> {
            if (visible(AttachmentGrid.class, null) == null) return false;
            input(app, "备注").setText("继续编辑");
            return click("显示密码");
        });
        pick(runner, Uri.parse("file:///invalid"), false);
        runner.untilUi("无效选择不能丢失修改", () -> visible(TextView.class, "请重新选择附件。") != null
            && visible(EditText.class, "继续编辑") != null && visible(View.class, "显示密码") != null);
        pick(runner, file, false);
        runner.untilUi("添加后仍在编辑原账号", () -> {
            var grid = (AttachmentGrid) visible(AttachmentGrid.class, null);
            return grid != null && grid.getCount() == 3 && visible(EditText.class, "继续编辑") != null && click("保存");
        });
        runner.untilUi("重新进入已修改的账号", () -> visible(TextView.class, "2 项") != null && click("草稿账号"));
        runner.untilUi("保存未覆盖新附件", () -> {
            var grid = (AttachmentGrid) visible(AttachmentGrid.class, null);
            return grid != null && grid.getCount() == 3 && visible(EditText.class, "继续编辑") != null;
        });
        verifyDownloads(runner, app, file);
    }

    // 进入真实保存框再取消，验证系统覆盖窗口后仍回到原编辑器，未提交的输入和滚动位置不变。
    private static void verifyDownloads(VaultInteropTest runner, MainActivity app, Uri file) throws Exception {
        String card = "下载附件 · 新增演示.txt";
        int[] position = new int[1];
        runner.runOnMainSync(() -> {
            input(app, "备注").setText("下载期间保留");
            ScrollView scroll = (ScrollView) visible(ScrollView.class, null);
            scroll.scrollTo(0, scroll.getChildAt(0).getHeight());
            position[0] = scroll.getScrollY();
            check(click(card), "无法打开下载保存框");
        });
        runner.awaitDocumentPicker();
        runner.untilUi("选择保存位置时隐藏账号", () -> !app.hasWindowFocus()
            && visible(EditText.class, "下载期间保留") == null);
        runner.dismissDocumentPicker();
        runner.untilUi("取消下载直接回到原编辑位置", () -> app.hasWindowFocus()
            && visible(EditText.class, "下载期间保留") != null
            && visible(ScrollView.class, null).getScrollY() == position[0]);

        // 保存失败后仍可从原卡片重试，成功后也不会提交账号改动或重载页面。
        saveTo(runner, app, card, Uri.parse("content://invalid.pbsync.test/absent"));
        verifyFile(runner, app, card, file);
        runner.untilUi("从编辑页进入预览", () -> visible(EditText.class, "下载期间保留") != null && click("新增演示"));
        runner.untilUi("正文已显示", () -> visible(TextView.class, "选择时的内容") != null);
        verifyFile(runner, app, "下载附件", file);
        runner.untilUi("下载后仍可查看正文", () -> visible(TextView.class, "选择时的内容") != null && click("返回附件"));
        runner.untilUi("编辑草稿仍在", () -> visible(EditText.class, "下载期间保留") != null && click("返回列表"));
        runner.untilUi("未替用户提交草稿", () -> click("放弃更改"));
        runner.untilUi("定位已保存账号", () -> click("草稿账号 · 更多操作"));
        runner.untilUi("进入独立附件页", () -> click("附件"));
        verifyFile(runner, app, card, file);
        runner.untilUi("下载后仍在独立附件页", () -> visible(AttachmentSection.class, null) != null
            && visible(EditText.class, null) == null && click("返回列表"));
    }

    // 等到真实结果回调恢复原页面，再通过串行队列确认写入或失败回调已完成。
    private static void saveTo(VaultInteropTest runner, MainActivity app, String button, Uri target) {
        runner.pickExport(button, target);
        var finished = new java.util.concurrent.atomic.AtomicBoolean();
        runner.untilUi("下载任务结束", () -> visible(View.class, button) != null
            && app.work(() -> true, finished::set, false));
        runner.untilUi("可继续在原页面操作", () -> finished.get() && visible(View.class, button) != null);
    }

    // 复用本测试创建的临时文档。先改写内容，避免误把上一次成功的输出当成本次下载。
    private static void verifyFile(VaultInteropTest runner, MainActivity app, String button, Uri file) throws Exception {
        write(app, file, "待写入的临时文件");
        saveTo(runner, app, button, file);
        try (var stream = app.getContentResolver().openInputStream(file)) {
            check(stream != null && "选择时的内容".equals(new String(stream.readAllBytes(), StandardCharsets.UTF_8)),
                "下载未写出原附件正文");
        }
    }

    private static void write(MainActivity app, Uri uri, String value) throws Exception {
        try (var output = app.getContentResolver().openOutputStream(uri, "wt")) {
            check(output != null, "无法写入测试附件");
            output.write(value.getBytes(StandardCharsets.UTF_8));
        }
    }
}
