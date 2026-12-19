package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.graphics.Typeface;
import android.text.Layout;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.TextView;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 首页与账号共用的本机生成器。每次打开独立生成，只有用户确认才复制或填入。 */
final class PasswordGeneratorDialog {
    private final MainActivity owner;
    private final LibraryUi ui;
    private final TextView preview, lengthLabel;
    private final SeekBar length;
    private Button primary;
    private Runnable restoreCaption;
    private int groups = PasswordGenerator.ALL_GROUPS;

    PasswordGeneratorDialog(MainActivity owner, LibraryUi ui) {
        this.owner = owner;
        this.ui = ui;
        preview = ui.text("", 18, INK, false);
        preview.setTypeface(Typeface.MONOSPACE);
        preview.setGravity(Gravity.CENTER);
        preview.setTextDirection(View.TEXT_DIRECTION_LTR);
        preview.setBreakStrategy(Layout.BREAK_STRATEGY_SIMPLE);
        preview.setHyphenationFrequency(Layout.HYPHENATION_FREQUENCY_NONE);
        preview.setSaveEnabled(false);
        preview.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        preview.setContentDescription("生成的密码");
        lengthLabel = ui.text("", 15, INK, true);
        length = new SeekBar(owner);
        length.setContentDescription("密码长度");
        length.setMin(PasswordGenerator.MIN_LENGTH);
        length.setMax(PasswordGenerator.MAX_LENGTH);
        length.setProgress(PasswordGenerator.DEFAULT_LENGTH);
    }

    /** 复用解锁弹窗的防截屏和后台关闭策略，不把候选值放入可恢复的 Activity 状态。 */
    void show() {
        show(null);
    }

    /** 提供目标时只允许填入当前草稿，不经过剪贴板，也不触发账号保存。 */
    void show(EditText target) {
        LinearLayout form = owner.fields();
        LinearLayout panel = ui.row();
        panel.setBackground(ui.shape(TINT, 16, 0));
        panel.setMinimumHeight(ui.dp(88));
        panel.setPadding(ui.dp(12), ui.dp(12), ui.dp(8), ui.dp(12));
        panel.addView(preview, new LinearLayout.LayoutParams(0, -2, 1));
        Button refresh = ui.button("", false, this::regenerate);
        ui.iconAction(refresh, Icon.RELOAD, "重新生成");
        panel.addView(refresh, ui.dp(48), ui.dp(48));
        form.addView(panel);

        LinearLayout slider = ui.row();
        slider.setPadding(0, ui.dp(12), 0, ui.dp(6));
        slider.addView(ui.text("长度", 15, INK, true));
        slider.addView(length, new LinearLayout.LayoutParams(0, ui.dp(48), 1));
        slider.addView(lengthLabel);
        form.addView(slider);
        length.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int value, boolean user) { regenerate(); }
            @Override public void onStartTrackingTouch(SeekBar bar) {}
            @Override public void onStopTrackingTouch(SeekBar bar) {}
        });

        LinearLayout options = ui.row();
        addGroup(options, "a–z", "小写字母");
        addGroup(options, "A–Z", "大写字母");
        addGroup(options, "0–9", "数字");
        addGroup(options, "@#%", "符号");
        form.addView(options);

        AlertDialog dialog = new AlertDialog.Builder(owner).setTitle("密码生成器")
            .setView(owner.scroll(form)).create();
        LinearLayout actions = ui.row();
        actions.setPadding(0, ui.dp(22), 0, ui.dp(8));
        actions.addView(ui.button("关闭", false, dialog::dismiss), new LinearLayout.LayoutParams(0, -2, 1));
        LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(0, -2, 2);
        size.leftMargin = ui.dp(12);
        String caption = target == null ? "复制密码" : "填入密码";
        primary = ui.button(caption, true, () -> {
            if (target == null) {
                copyPassword();
                return;
            }
            target.setText(preview.getText());
            target.setSelection(target.length());
            dialog.dismiss();
        });
        restoreCaption = () -> primary.setText(caption);
        actions.addView(primary, size);
        form.addView(actions);
        regenerate();
        owner.protect(dialog, () -> {
            primary.removeCallbacks(restoreCaption);
            preview.setText("");
        });
    }

    /** 最后一组不能取消；无效点击保留候选值，避免用户刚复制的密码意外变化。 */
    private void addGroup(LinearLayout row, String text, String description) {
        int bit = 1 << row.getChildCount();
        CheckBox option = new CheckBox(owner);
        option.setButtonDrawable(null);
        option.setText(text);
        option.setContentDescription(description);
        option.setChecked(true);
        option.setTextSize(15);
        option.setGravity(Gravity.CENTER);
        option.setPadding(0, 0, 0, 0);
        option.setMinimumHeight(ui.dp(48));
        styleOption(option);
        option.setOnClickListener(v -> {
            if (!option.isChecked() && groups == bit) {
                option.setChecked(true);
                return;
            }
            groups = option.isChecked() ? groups | bit : groups & ~bit;
            styleOption(option);
            regenerate();
        });
        LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(0, -2, 1);
        if (row.getChildCount() > 0) size.leftMargin = ui.dp(8);
        row.addView(option, size);
    }

    private void styleOption(CheckBox option) {
        option.setTextColor(option.isChecked() ? SURFACE : INK);
        option.setBackground(ui.ripple(option.isChecked() ? ACCENT : CANVAS, 16, 0));
    }

    private void regenerate() {
        primary.removeCallbacks(restoreCaption);
        restoreCaption.run();
        lengthLabel.setText(length.getProgress() + " 位");
        preview.setText(PasswordGenerator.generate(length.getProgress(), groups));
    }

    private void copyPassword() {
        primary.removeCallbacks(restoreCaption);
        try {
            // 预览只由 TextView 换行，复制保留原始长度，不追加换行或空格。
            ui.copySensitive("密码", preview.getText());
            primary.setText("已复制");
        } catch (RuntimeException denied) {
            primary.setText("复制失败，请重试");
        }
        primary.postDelayed(restoreCaption, 1600);
    }
}
