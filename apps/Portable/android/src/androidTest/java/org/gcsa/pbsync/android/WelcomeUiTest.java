package org.gcsa.pbsync.android;

import android.app.Activity;
import android.content.Context;
import android.graphics.Rect;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.SeekBar;
import android.widget.TextView;

import static org.gcsa.pbsync.android.VaultInteropTest.*;

/** 在专用测试模拟器检查欢迎页布局和生成器。不导出候选密码，只渲染未连接保险库的合成首页。 */
final class WelcomeUiTest {
    /** 手机三张卡片纵向排列，横屏并排；旋转后仍可点击，常用尺寸下生成器无需滚动。 */
    static void checkLayout(Activity screen, boolean render) throws Exception {
        LibraryUi ui = new LibraryUi(screen);
        VaultLandingView card = new VaultLandingView(screen, ui, true);
        card.actions(() -> {}, () -> {}, () -> {}, () -> {});
        VaultWelcomeActions actions = (VaultWelcomeActions)card.body.getChildAt(0);
        check(actions.getChildCount() == 3, "欢迎页应提供三个入口");
        // 模拟卡片尺寸不改变窗口字号档位，按实际运行设备验证系统缩放。
        int body = screen.getResources().getConfiguration().screenWidthDp < 360 ? 14 : 15;
        checkTextSize((Button)actions.getChildAt(0), body);
        checkTextSize((Button)find(card, Button.class, "密码生成器"), body);
        for (int[] viewport : new int[][]{{448, 920}, {320, 600}, {240, 380}, {640, 340}, {900, 400}, {390, 800}}) {
            int width = ui.dp(viewport[0]), height = ui.dp(viewport[1]);
            card.measure(View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY));
            card.layout(0, 0, width, height);
            boolean wide = viewport[0] >= 640;
            int end = 0;
            for (int i = 0; i < actions.getChildCount(); i++) {
                Button item = (Button)actions.getChildAt(i);
                check(item.getHeight() >= ui.dp(48) && item.getWidth() > 0, "欢迎入口触控范围不足");
                check((wide ? item.getLeft() : item.getTop()) >= end, "欢迎入口重叠或方向错误");
                check(item.getLayout().getEllipsisCount(item.getLineCount() - 1) == 0, "入口说明被截断");
                float scale = screen.getResources().getConfiguration().fontScale;
                if (scale == 1f || (wide && scale <= 1.3f))
                    check(item.getLineCount() == 2, "常规字号及横屏 130% 字号下标题和说明应各占一行");
                end = wide ? item.getRight() : item.getBottom();
            }
            if (viewport[0] >= 320) {
                View generator = find(card, Button.class, "密码生成器");
                Rect area = new Rect();
                generator.getDrawingRect(area);
                card.offsetDescendantRectToMyCoords(generator, area);
                check(area.bottom <= height && area.height() >= ui.dp(48), "密码生成器超出首屏");
            }
            if (render) renderFixture(screen, card, "start-" + viewport[0]);
        }
    }

    /** 调整长度、刷新和切换组只改变候选值，手动复制后检查敏感标记，退出后预览必须清空。 */
    static void checkGenerator(VaultInteropTest runner, Context app) {
        runner.untilUi("从欢迎页打开生成器", () -> {
            View button = visible(Button.class, "密码生成器");
            return button != null && button.performClick();
        });
        TextView[] candidate = new TextView[1];
        runner.untilUi("检查独立生成器", () -> {
            TextView preview = (TextView)visible(TextView.class, "生成的密码");
            if (preview == null || !preview.hasWindowFocus()) return false;
            checkTextSize(preview, preview.getResources().getConfiguration().screenWidthDp < 360 ? 14 : 15);
            candidate[0] = preview;
            var window = (WindowManager.LayoutParams)preview.getRootView().getLayoutParams();
            check((window.flags & WindowManager.LayoutParams.FLAG_SECURE) != 0, "生成器缺少安全窗口保护");
            SeekBar length = (SeekBar)visible(SeekBar.class, "密码长度");
            check(length.getMin() == 8 && length.getMax() == 64 && preview.length() == 24, "长度范围或初始值错误");
            String before = preview.getText().toString();
            visible(Button.class, "重新生成").performClick();
            check(!before.contentEquals(preview.getText()), "重新生成未更新预览");
            length.setProgress(64);
            for (String label : new String[]{"小写字母", "大写字母", "符号", "数字"})
                visible(CheckBox.class, label).performClick();
            check(((CheckBox)visible(CheckBox.class, "数字")).isChecked()
                && preview.getText().toString().matches("[0-9]{64}"), "必须保留最后一种字符");
            check(checkSensitiveCopy(app, "复制密码", "密码", preview.getText().toString()), "未触发密码复制");
            return visible(Button.class, "关闭").performClick();
        });
        runner.untilUi("关闭后释放候选值", () -> candidate[0].length() == 0 && visible(Button.class, "重新生成") == null);
    }
}
