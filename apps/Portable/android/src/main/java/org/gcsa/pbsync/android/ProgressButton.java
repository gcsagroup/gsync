package org.gcsa.pbsync.android;

import android.content.res.ColorStateList;
import android.view.Gravity;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ProgressBar;

/** 解锁、服务器连接和编辑保存共用的原位进度。保留原生按钮、触控范围和读屏焦点。 */
final class ProgressButton extends FrameLayout {
    private final Button button;
    private final CharSequence title;
    private final ProgressBar spinner;

    /** 在系统表单完成按钮排版后原位包裹主操作，保留窄屏纵排和等宽布局。 */
    static ProgressButton wrap(Button button, LibraryUi ui) {
        var bar = (android.view.ViewGroup)button.getParent();
        int index = bar.indexOfChild(button);
        var size = button.getLayoutParams();
        bar.removeViewAt(index);
        ProgressButton progress = new ProgressButton(button, ui);
        bar.addView(progress, index, size);
        return progress;
    }

    ProgressButton(Button button, LibraryUi ui) {
        super(button.getContext());
        this.button = button;
        title = button.getText();
        button.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        addView(button, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        spinner = new ProgressBar(getContext());
        spinner.setIndeterminate(true);
        spinner.setIndeterminateTintList(ColorStateList.valueOf(LibraryUi.SURFACE));
        spinner.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        spinner.setVisibility(GONE);
        addView(spinner, new LayoutParams(ui.dp(24), ui.dp(24), Gravity.CENTER));
    }

    /** 非空状态由读屏朗读，视觉上只显示旋转动画。传入 null 恢复原按钮。 */
    void showProgress(String status) {
        button.setEnabled(status == null);
        button.setText(status == null ? title : "");
        button.setContentDescription(status);
        spinner.setVisibility(status == null ? GONE : VISIBLE);
    }
}
