package org.gcsa.pbsync.android;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.os.PersistableBundle;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;

/** 已解锁页面与首屏共用的原生控件和颜色，尺寸随设备密度调整。 */
final class LibraryUi {
    static final int CANVAS = 0xfff5f8f7;
    static final int SURFACE = 0xffffffff;
    static final int INK = 0xff172826;
    static final int MUTED = 0xff4b625e;
    static final int ACCENT = 0xff006b59;
    static final int TINT = 0xffe0f1ec;
    static final int BORDER = 0xffdbe6e2;

    /** 码位对应 scripts/make-mobile-icons.py，发送与上移共用上箭头。 */
    enum Icon {
        SETTINGS(0xe8b8), SEND(0xe5d8), STOP(0xe047), SEARCH(0xe8b6), CLOSE(0xe5cd),
        FOLDER(0xe2c7), WEBSITE(0xe894), ACCOUNT(0xe853), MORE(0xe5d4),
        NEW(0xe145), TRASH(0xe872), RELOAD(0xe5d5), RESTORE(0xe8b3), COPY(0xe14d),
        EDIT(0xe3c9), ATTACH(0xe226), OPEN(0xe89e), UP(0xe5d8), MOVE_DOWN(0xe5db),
        BACKUP(0xe2c3), KEY(0xe0da), FINGERPRINT(0xe90d), FOLDER_ADD(0xe2cc),
        TOOLS(0xe869), SORT(0xe164), COMPARE(0xe915), READING(0xe242),
        CLOUD(0xe2c2), DOWN(0xe5cf), RIGHT(0xe5cc),
        LEFT(0xe5cb), FILE(0xe873), DOWNLOAD(0xe2c4), LOCK(0xe897), EYE(0xe8f4), EYE_OFF(0xe8f5);
        final int code;
        Icon(int code) { this.code = code; }
    }

    private final Context context;
    private final Typeface icons;

    LibraryUi(Context context) {
        this.context = context;
        icons = Typeface.createFromAsset(context.getAssets(), "PBsyncActions.ttf");
    }

    int dp(float value) { return Math.round(value * context.getResources().getDisplayMetrics().density); }

    /** 只用窗口宽度选择窄屏版式，键盘弹出或调大系统字体时不切换字号档位。 */
    boolean narrow() {
        return context.getResources().getConfiguration().screenWidthDp < 360;
    }

    // 各页共用同一组基础字号（sp），字体缩放交给系统。图标、触控高度和间距独立设置。
    int pageTitleSize() { return narrow() ? 17 : 20; }
    int headingSize() { return narrow() ? 16 : 18; }
    int bodySize() { return narrow() ? 14 : 15; }
    int captionSize() { return narrow() ? 12 : 13; }

    /** 短屏和放大字体优先保留操作区。只缩减装饰与边距，字体仍跟随系统。 */
    boolean compact() {
        var config = context.getResources().getConfiguration();
        return config.screenHeightDp <= 680 || config.screenWidthDp < 350 || config.fontScale >= 1.25f;
    }

    /** 手动拖动列表时收起键盘，不在程序定位、过滤结果或惯性滚动时抢走焦点。 */
    void dismissOnDrag(android.widget.AbsListView list, EditText input) {
        list.setOnScrollListener(new android.widget.AbsListView.OnScrollListener() {
            @Override public void onScrollStateChanged(android.widget.AbsListView view, int state) {
                if (state != SCROLL_STATE_TOUCH_SCROLL || !input.hasFocus()) return;
                context.getSystemService(android.view.inputmethod.InputMethodManager.class)
                    .hideSoftInputFromWindow(input.getWindowToken(), 0);
                input.clearFocus();
            }
            @Override public void onScroll(android.widget.AbsListView view, int first, int count, int total) {}
        });
    }

    /** 在交给系统前标记敏感内容，避免支持该标记的系统在剪贴板预览中显示明文。 */
    static ClipData sensitiveClip(String label, CharSequence value) {
        ClipData clip = ClipData.newPlainText(label, value.toString());
        PersistableBundle extras = new PersistableBundle();
        extras.putBoolean(ClipDescription.EXTRA_IS_SENSITIVE, true);
        clip.getDescription().setExtras(extras);
        return clip;
    }

    /** 仅在用户主动复制凭据时写入，禁止后台重写已被其他应用替换的剪贴板。 */
    void copySensitive(String label, CharSequence value) {
        context.getSystemService(ClipboardManager.class).setPrimaryClip(sensitiveClip(label, value));
    }

    LinearLayout column() {
        LinearLayout view = new LinearLayout(context);
        view.setOrientation(LinearLayout.VERTICAL);
        return view;
    }

    LinearLayout row() {
        LinearLayout view = new LinearLayout(context);
        view.setGravity(Gravity.CENTER_VERTICAL);
        return view;
    }

    TextView text(String label, int size, int color, boolean emphasized) {
        TextView view = new TextView(context);
        view.setText(label);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setTypeface(Typeface.create(emphasized ? "sans-serif-medium" : "sans-serif", Typeface.NORMAL));
        return view;
    }

    /** 图标按 22dp 绘制，避免系统文字缩放或按钮字体加粗改变线宽。账号首字母仍随文字缩放。 */
    void applyIcon(TextView view, Icon icon) {
        view.setTypeface(icons);
        view.setIncludeFontPadding(false);
        view.setLetterSpacing(0);
        view.setTextSize(TypedValue.COMPLEX_UNIT_DIP, 22);
        view.setGravity(Gravity.CENTER);
        view.setText(new String(Character.toChars(icon.code)));
    }

    TextView icon(Icon icon, int color) {
        TextView view = new TextView(context);
        applyIcon(view, icon);
        view.setTextColor(color);
        view.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        return view;
    }

    // 图标按钮保留原生按钮语义；读屏和悬停共用动作名称。
    void iconAction(Button button, Icon icon, String label) {
        labelIcon(button,icon,label);
        button.setPadding(0,0,0,0);
        button.setBackground(ripple(SURFACE,10,0));
    }

    private void labelIcon(Button button,Icon icon,String label) {
        applyIcon(button, icon);
        button.setContentDescription(label);
        button.setTooltipText(label);
    }

    /** 仅切换字段回显，保留选区；窗口失焦时重新遮盖口令。 */
    final class PasswordEye extends Button {
        private final android.widget.EditText field;
        private final String subject;

        PasswordEye(android.widget.EditText field,String subject) {
            super(context);
            this.field=field;
            this.subject=subject;
            setAllCaps(false);
            setStateListAnimator(null);
            iconAction(this,Icon.EYE,"显示"+subject);
            setOnClickListener(v->reveal(field.getTransformationMethod()!=null));
        }

        private void reveal(boolean visible) {
            int start=field.getSelectionStart(), end=field.getSelectionEnd();
            field.setTransformationMethod(visible ? null : android.text.method.PasswordTransformationMethod.getInstance());
            if (start>=0 && end>=0) field.setSelection(start,end);
            labelIcon(this,visible ? Icon.EYE_OFF : Icon.EYE,(visible ? "隐藏" : "显示")+subject);
        }

        void mask() {
            if (field!=null && field.getTransformationMethod()==null) reveal(false);
        }

        @Override public void onWindowFocusChanged(boolean focused) {
            super.onWindowFocusChanged(focused);
            if (!focused) mask();
        }

        // 同一窗口切到附件预览时不会失焦。返回页面前也要收起临时展开的口令。
        @Override protected void onVisibilityChanged(View changedView, int visibility) {
            super.onVisibilityChanged(changedView, visibility);
            if (visibility != VISIBLE) mask();
        }
    }

    /** 各类口令共用同行按钮，显隐只影响传入的字段。 */
    LinearLayout passwordRow(EditText field, String label) {
        LinearLayout row = row();
        row.setBaselineAligned(false);
        row.addView(field, new LinearLayout.LayoutParams(0, -2, 1));
        Button eye = new PasswordEye(field, label);
        eye.setBackground(ripple(TINT, 12, 0));
        LinearLayout.LayoutParams trailing = new LinearLayout.LayoutParams(dp(48), dp(48));
        trailing.setMarginStart(dp(6));
        row.addView(eye, trailing);
        return row;
    }

    /** 按实际可见字段接力，跳过显隐按钮和开关。多行备注保留换行，不把回车当作保存。 */
    static void keyboardOrder(Button submit, EditText... fields) {
        for (int i = 0; i < fields.length; i++) {
            EditText field = fields[i];
            EditText next = i + 1 < fields.length ? fields[i + 1] : null;
            if (next == null && submit == null) continue;
            int action = next == null ? EditorInfo.IME_ACTION_DONE : EditorInfo.IME_ACTION_NEXT;
            field.setImeOptions((field.getImeOptions() & ~EditorInfo.IME_MASK_ACTION) | action);
            field.setOnEditorActionListener((v, requested, event) -> {
                if (requested != action) return false;
                if (next != null) next.requestFocus();
                else if (submit.isEnabled() && submit.isShown()) submit.performClick();
                return true;
            });
        }
    }

    /** 提交时同时锁住输入和同行按钮，先隐藏已展开的口令，失败后也保持遮盖。 */
    static void enableForm(View view, boolean enabled) {
        if (!enabled && view instanceof PasswordEye eye) eye.mask();
        view.setEnabled(enabled);
        if (view instanceof android.view.ViewGroup group) {
            for (int i = 0; i < group.getChildCount(); i++) enableForm(group.getChildAt(i), enabled);
        }
    }

    TextView badge(Icon icon, int color, int fill) {
        TextView view = icon(icon, color);
        view.setBackground(shape(fill, 13, 0));
        return view;
    }

    GradientDrawable shape(int fill, int corner, int line) {
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(fill);
        shape.setCornerRadius(dp(corner));
        if (line != 0) shape.setStroke(dp(1), line);
        return shape;
    }

    RippleDrawable ripple(int fill, int corner, int line) {
        return new RippleDrawable(ColorStateList.valueOf(0x18006b59),
            shape(fill, corner, line), shape(SURFACE, corner, 0));
    }

    /** 底部弹窗使用上圆角，底边直接衔接系统导航。 */
    GradientDrawable sheetBackground() {
        GradientDrawable background = shape(SURFACE, 0, 0);
        float radius = dp(18);
        background.setCornerRadii(new float[]{radius, radius, radius, radius, 0, 0, 0, 0});
        return background;
    }

    /** 统一输入字号和触控边界，保留输入类型、显隐与系统自动填充策略。 */
    void styleField(TextView field) {
        field.setTextSize(bodySize());
        // 地址输入框和模型选择入口共用聚焦边框，保留各自的点击与焦点处理。
        android.graphics.drawable.StateListDrawable background = new android.graphics.drawable.StateListDrawable();
        background.addState(new int[]{android.R.attr.state_focused}, shape(SURFACE, 13, ACCENT));
        background.addState(new int[0], shape(CANVAS, 13, BORDER));
        field.setBackground(background);
        field.setPadding(dp(14), dp(11), dp(12), dp(11));
        field.setMinimumHeight(dp(50));
        field.setTextColor(INK);
        field.setHintTextColor(MUTED);
    }

    View divider() {
        View line = new View(context);
        line.setBackgroundColor(BORDER);
        line.setLayoutParams(new LinearLayout.LayoutParams(-1, dp(1)));
        return line;
    }

    /** 欢迎页和账号编辑器共用骰子入口，调用方决定生成结果的用途。 */
    Button generatorButton(Runnable generate) {
        Button generator = button("密码生成器", false, generate);
        generator.setTextSize(bodySize());
        generator.setBackground(ripple(0, 16, 0));
        generator.setCompoundDrawablesRelativeWithIntrinsicBounds(R.drawable.vault_dice, 0, 0, 0);
        generator.setCompoundDrawablePadding(dp(8));
        return generator;
    }

    Button button(String label, boolean primary, Runnable click) {
        Button view = new Button(context);
        view.setAllCaps(false);
        view.setText(label);
        view.setTextSize(14);
        view.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        view.setTextColor(primary ? SURFACE : ACCENT);
        view.setMinHeight(dp(48));
        view.setMinimumHeight(dp(48));
        view.setMinWidth(dp(48));
        view.setMinimumWidth(dp(48));
        view.setPadding(dp(13), dp(7), dp(13), dp(7));
        view.setStateListAnimator(null);
        view.setBackground(ripple(primary ? ACCENT : SURFACE, 15, primary ? 0 : BORDER));
        view.setOnClickListener(v -> click.run());
        return view;
    }

    /** 解锁表单的三个按钮共用字号、圆角和最小高度，只用配色区分主次。 */
    void styleUnlockButton(Button button, boolean primary) {
        button.setTextSize(bodySize());
        button.setMinimumHeight(dp(52));
        button.setMinHeight(dp(52));
        button.setBackground(ripple(primary ? ACCENT : TINT, 12, 0));
    }

    TextView iconButton(Icon icon, String title, Runnable click) {
        TextView view = icon(icon, ACCENT);
        view.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_YES);
        view.setContentDescription(title);
        view.setFocusable(true);
        view.setBackground(ripple(0x00000000, 16, 0));
        view.setOnClickListener(v -> click.run());
        return view;
    }

    /** 独立页面共用单行标题与系统返回入口。右侧操作由具体页面提供，长标题保留首尾。 */
    LinearLayout pageHeader(String title, String backLabel, Runnable back, View action) {
        LinearLayout header = row();
        header.setBackgroundColor(SURFACE);
        header.setPadding(dp(2), dp(4), dp(8), dp(4));
        header.addView(iconButton(Icon.LEFT, backLabel, back), dp(48), dp(48));
        TextView heading = text(title, headingSize(), INK, true);
        heading.setAccessibilityHeading(true);
        heading.setSingleLine();
        heading.setEllipsize(android.text.TextUtils.TruncateAt.MIDDLE);
        header.addView(heading, new LinearLayout.LayoutParams(0, -2, 1));
        if (action != null) header.addView(action, -2, -2);
        return header;
    }

    LinearLayout nav(int icon, String label, boolean selected, Runnable click) {
        LinearLayout view = column();
        view.setGravity(Gravity.CENTER);
        boolean iconsOnly = narrow();
        view.setMinimumHeight(dp(52));
        if (!iconsOnly) view.setPadding(0, dp(compact() ? 5 : 8), 0, dp(compact() ? 4 : 7));
        android.widget.ImageView plate = new android.widget.ImageView(context);
        plate.setImageResource(icon);
        plate.setColorFilter(selected ? ACCENT : MUTED);
        plate.setScaleType(android.widget.ImageView.ScaleType.CENTER);
        // 小屏仅保留图标，整格仍可点，选中、按下和悬停均不绘制背景。
        view.addView(plate, new LinearLayout.LayoutParams(-1, dp(31)));
        if (!iconsOnly) {
            TextView title = text(label, 12, selected ? ACCENT : MUTED, selected);
            title.setPadding(0, dp(3), 0, 0);
            title.setGravity(Gravity.CENTER);
            view.addView(title, new LinearLayout.LayoutParams(-1, -2));
        }
        view.setSelected(selected);
        view.setContentDescription(label);
        if (iconsOnly) view.setTooltipText(label);
        view.setFocusable(true);
        view.setDefaultFocusHighlightEnabled(false);
        view.setOnClickListener(v -> click.run());
        return view;
    }

    /** 复用系统按钮及其关闭、校验回调。按可用宽度排版，长文案和大字号改为纵排。 */
    void sheetActions(android.app.AlertDialog dialog, int width) {
        // 标准消息正文有系统布局内置的字号，仅调整这个控件，避免覆盖自定义表单的层级。
        TextView message = dialog.findViewById(android.R.id.message);
        if (message != null) message.setTextSize(bodySize());
        Button primary = dialog.getButton(android.app.AlertDialog.BUTTON_POSITIVE);
        Button cancel = dialog.getButton(android.app.AlertDialog.BUTTON_NEGATIVE);
        Button extra = dialog.getButton(android.app.AlertDialog.BUTTON_NEUTRAL);
        java.util.List<Button> actions = new java.util.ArrayList<>();
        int widest = 0;
        for (Button button : new Button[]{cancel, extra, primary}) {
            if (button == null || button.getVisibility() != View.VISIBLE) continue;
            actions.add(button);
            button.setAllCaps(false);
            button.setTextSize(bodySize());
            widest = Math.max(widest, (int)Math.ceil(button.getPaint().measureText(button.getText().toString())) + dp(26));
        }
        if (actions.isEmpty() || !(actions.get(0).getParent() instanceof LinearLayout bar)) return;
        boolean stack = actions.size() > 1 && widest * actions.size() + dp(40 + 10 * (actions.size()-1)) > width;
        bar.removeAllViews();
        bar.setOrientation(stack ? LinearLayout.VERTICAL : LinearLayout.HORIZONTAL);
        bar.setPadding(dp(20), dp(compact() ? 6 : 12), dp(20), dp(compact() ? 10 : 16));
        for (Button button : actions) {
            boolean main = button == primary;
            button.setBackgroundTintList(null);
            button.setStateListAnimator(null);
            button.setBackground(ripple(main ? ACCENT : SURFACE, 15, main ? 0 : BORDER));
            button.setTextColor(new ColorStateList(new int[][]{{-android.R.attr.state_enabled},{}},
                new int[]{main ? 0x99ffffff : MUTED, main ? SURFACE : ACCENT}));
            button.setGravity(Gravity.CENTER);
            button.setSingleLine(false);
            button.setMinWidth(0);
            button.setMinimumWidth(0);
            button.setMinHeight(dp(50));
            button.setMinimumHeight(dp(50));
            button.setPadding(dp(8), dp(8), dp(8), dp(8));
            LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(stack ? -1 : 0, -2, stack ? 0 : 1);
            if (bar.getChildCount() > 0) {
                if (stack) params.topMargin = dp(10);
                else params.setMarginStart(dp(10));
            }
            bar.addView(button, params);
        }
    }
}
