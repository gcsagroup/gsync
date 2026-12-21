package org.gcsa.pbsync.android;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.drawable.GradientDrawable;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 欢迎页与解锁页均为连续的单页布局。位置授权、口令和解锁任务归 Activity 管理。 */
final class VaultLandingView extends ScrollView {
    private final LibraryUi ui;
    private final boolean welcome;
    private final LinearLayout header, controls, fields, footer, progress;
    private final ImageView mark;
    private final TextView title, operation;
    private LibraryUi.PasswordEye eye;
    private Button unlockButton;
    private ProgressBar unlockSpinner;

    /** 区分原位验证与需要从其他弹窗返回的操作，不依赖提示文字判断状态。 */
    enum Operation {
        UNLOCK("正在解锁…"), CREATE("正在创建保险库"), CONNECT("正在连接 WebDAV");
        final String label;
        Operation(String label) { this.label = label; }
    }
    final LinearLayout body;

    VaultLandingView(Context context, LibraryUi ui, boolean welcome) {
        super(context);
        this.ui = ui;
        this.welcome = welcome;
        setFillViewport(true);
        setVerticalScrollBarEnabled(false);
        // 两种首屏共用连续底色，浅绿只留在标识周围。
        setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
            new int[]{CANVAS, 0xffedf8f5, SURFACE, SURFACE}));

        LinearLayout page = ui.column();
        // 整组内容居中，余量留在页面两端，避免高屏拉开应用名、库名和解锁按钮。
        page.setGravity(Gravity.CENTER_VERTICAL);
        addView(page);
        header = ui.column();
        header.setGravity(Gravity.CENTER);
        // 启动器和解锁页共用同一张图，应用名由相邻文字朗读。
        mark = new ImageView(context);
        mark.setImageResource(R.drawable.gsync);
        mark.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        header.addView(mark, ui.dp(104), ui.dp(104));
        title = ui.text(context.getString(R.string.app_name), ui.pageTitleSize(), INK, true);
        title.setAccessibilityHeading(true);
        header.addView(title, -2, -2);
        page.addView(header, -1, -2);

        controls = ui.column();
        page.addView(controls, -1, -2);
        FrameLayout content = new FrameLayout(context);
        controls.addView(content);
        body = ui.column();
        content.addView(body, new FrameLayout.LayoutParams(-1, -2));
        progress = ui.row();
        progress.setGravity(Gravity.CENTER);
        ProgressBar spinner = new ProgressBar(context);
        spinner.setIndeterminateTintList(ColorStateList.valueOf(ACCENT));
        spinner.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        progress.addView(spinner, ui.dp(20), ui.dp(20));
        operation = ui.text("", ui.bodySize(), INK, true);
        operation.setPadding(ui.dp(10), 0, 0, 0);
        operation.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        progress.addView(operation);
        progress.setVisibility(GONE);
        content.addView(progress, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER));

        // 库选择和口令是同一份表单，分隔线只划分两行，焦点边框由口令框统一控制。
        fields = ui.column();
        if (!welcome) {
            fields.setBackground(ui.shape(SURFACE, 12, BORDER));
            body.addView(fields);
        }
        footer = ui.column();
        controls.addView(footer);
    }

    /** 只调整品牌区和边距，键盘开合不重建凭据控件，避免中断输入法或丢失选区。 */
    @Override protected void onMeasure(int widthSpec, int heightSpec) {
        int width = MeasureSpec.getSize(widthSpec);
        int height = MeasureSpec.getSize(heightSpec);
        int welcomeHeight = getResources().getConfiguration().fontScale >= 1.25f ? 740 : 660;
        boolean compact = height < ui.dp(welcome ? welcomeHeight : 600);
        int maxWidth = welcome && width >= ui.dp(600) ? 800 : 460;
        int margin = Math.max(ui.dp(width < ui.dp(360) ? 16 : 24), (width - ui.dp(maxWidth)) / 2);
        // 高屏只把部分余量分给快捷操作，主表单保持紧凑。键盘出现时这段间距自动收起。
        int extra = welcome ? 0 : Math.max(0, Math.min(ui.dp(56), (height - ui.dp(680)) / 4));
        int bottom = compact ? ui.dp(10) : welcome ? ui.dp(56) : ui.dp(20) + extra / 2;
        controls.setPadding(margin, 0, margin, bottom);
        if (!welcome) footer.setPadding(0, ui.dp(compact ? 16 : 24) + extra, 0, 0);
        header.setOrientation(compact ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        int inset = ui.dp(compact ? 12 : height < ui.dp(730) ? 22 : 32) + extra / 8;
        header.setPadding(0, inset, 0, inset);
        int size = ui.dp(compact ? 48 : height < ui.dp(730) ? 76 : 88) + extra / 4;
        mark.getLayoutParams().width = size;
        mark.getLayoutParams().height = size;
        title.setTextSize(compact || ui.narrow() ? ui.pageTitleSize() : 22);
        title.setPadding(compact ? ui.dp(10) : 0, compact ? 0 : ui.dp(10), 0, 0);
        super.onMeasure(widthSpec, heightSpec);
    }

    /** 解锁时保留库名和凭据布局，仅更新原按钮。新建和连接沿用各自的进度提示。 */
    void setActivity(Operation task) {
        boolean unlocking = task == Operation.UNLOCK;
        if (task != null && eye != null) eye.mask();
        if (unlockButton != null) {
            unlockButton.setText(unlocking ? "" : "解锁");
            unlockButton.setContentDescription(unlocking ? task.label : null);
            unlockSpinner.setVisibility(unlocking ? VISIBLE : GONE);
            setControlsEnabled(controls, !unlocking);
        }
        boolean overlay = task != null && !unlocking;
        body.setVisibility(overlay ? INVISIBLE : VISIBLE);
        footer.setVisibility(overlay ? INVISIBLE : VISIBLE);
        progress.setVisibility(overlay ? VISIBLE : GONE);
        operation.setText(overlay ? task.label : "");
    }

    // Android 不会把父容器的禁用状态传给子控件。验证期间也要阻止切库和编辑凭据。
    private static void setControlsEnabled(View view, boolean enabled) {
        if (view.isClickable() || view instanceof EditText) view.setEnabled(enabled);
        if (view instanceof ViewGroup group) {
            for (int i = 0; i < group.getChildCount(); i++) setControlsEnabled(group.getChildAt(i), enabled);
        }
    }

    private void primary(Button button) {
        button.setTextSize(ui.bodySize());
        button.setMinimumHeight(ui.dp(52));
        button.setMinHeight(ui.dp(52));
        button.setBackground(ui.ripple(ACCENT, 12, 0));
        // 动画覆盖在原按钮中央，按钮保留触控范围和读屏焦点，进度不额外占一行。
        FrameLayout slot = new FrameLayout(getContext());
        slot.addView(button, new FrameLayout.LayoutParams(-1, -2));
        unlockSpinner = new ProgressBar(getContext());
        unlockSpinner.setIndeterminate(true);
        unlockSpinner.setIndeterminateTintList(ColorStateList.valueOf(SURFACE));
        unlockSpinner.setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        unlockSpinner.setVisibility(GONE);
        slot.addView(unlockSpinner, new FrameLayout.LayoutParams(ui.dp(24), ui.dp(24), Gravity.CENTER));
        LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(-1, -2);
        size.topMargin = ui.dp(16);
        body.addView(slot, size);
    }

    /** 整个库名区域都可以切换，读屏只报告一项操作。展示名称不能作为文件或服务器地址回传。 */
    void location(VaultLocations.Label label, Runnable browse) {
        LinearLayout row = ui.row();
        row.setBaselineAligned(false);
        row.setMinimumHeight(ui.dp(64));
        row.setPadding(ui.dp(14), ui.dp(6), ui.dp(10), ui.dp(6));
        row.setFocusable(true);
        row.setBackground(ui.ripple(0, 12, 0));
        row.setOnClickListener(v -> browse.run());
        row.setContentDescription(label.name() + "，" + label.source() + "，切换保险库");
        row.addView(ui.icon(label.remote() ? Icon.CLOUD : Icon.FOLDER, 21, ACCENT), ui.dp(24), ui.dp(48));
        LinearLayout labels = ui.column();
        labels.setPadding(ui.dp(10), 0, ui.dp(6), 0);
        TextView name = ui.text(label.name(), ui.bodySize(), INK, true);
        name.setSingleLine();
        name.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        TextView source = ui.text(label.source(), ui.captionSize(), MUTED, false);
        source.setSingleLine();
        source.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        source.setPadding(0, ui.dp(3), 0, 0);
        labels.addView(name);
        labels.addView(source);
        row.addView(labels, new LinearLayout.LayoutParams(0, -2, 1));
        row.addView(ui.text("切换", ui.captionSize(), ACCENT, true), -2, -2);
        row.addView(ui.icon(Icon.DOWN, 20, ACCENT), ui.dp(24), ui.dp(48));
        fields.addView(row);
        LinearLayout.LayoutParams line = new LinearLayout.LayoutParams(-1, ui.dp(1));
        line.setMarginStart(ui.dp(48));
        line.setMarginEnd(ui.dp(14));
        fields.addView(ui.divider(), line);
    }

    void credentials(EditText field, Button unlock) {
        LinearLayout box = ui.row();
        box.setBaselineAligned(false);
        box.setMinimumHeight(ui.dp(56));
        box.setPadding(ui.dp(14), ui.dp(2), ui.dp(4), ui.dp(2));
        box.addView(ui.icon(Icon.LOCK, 19, MUTED), ui.dp(24), ui.dp(48));
        field.setBackground(null);
        field.setPadding(ui.dp(10), 0, 0, 0);
        field.setOnFocusChangeListener((v, focused) ->
            fields.setBackground(ui.shape(SURFACE, 12, focused ? ACCENT : BORDER)));
        box.addView(field, new LinearLayout.LayoutParams(0, -2, 1));
        eye = ui.new PasswordEye(field, "解锁凭据");
        eye.setBackground(ui.ripple(0, 14, 0));
        box.addView(eye, ui.dp(48), ui.dp(48));
        fields.addView(box);
        unlockButton = unlock;
        unlock.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        primary(unlock);
    }

    /** 两种首页共用新建、连接和独立生成器。解锁页通过库名切换文件，避免重复提供打开入口。 */
    void actions(Runnable open, Runnable create, Runnable connect, Runnable generate) {
        if (!welcome) {
            footer.addView(new VaultUnlockActions(getContext(), ui, create, connect, generate));
            return;
        }
        body.addView(new VaultWelcomeActions(getContext(), ui, open, create, connect));
        Button generator = ui.generatorButton(generate);
        LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(-2, -2);
        size.gravity = Gravity.CENTER_HORIZONTAL;
        size.topMargin = ui.dp(16);
        footer.addView(generator, size);
    }
}
