package org.gcsa.pbsync.android;

import android.content.Context;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.ForegroundColorSpan;
import android.text.style.RelativeSizeSpan;
import android.text.style.TypefaceSpan;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 欢迎页的三个等权入口。手机竖排，宽屏横排；每个入口是一个可聚焦的原生按钮。 */
final class VaultWelcomeActions extends LinearLayout {
    private final LibraryUi ui;
    private int layoutWidth;

    VaultWelcomeActions(Context context, LibraryUi ui, Runnable open, Runnable create, Runnable connect) {
        super(context);
        this.ui = ui;
        setBaselineAligned(false);
        // 原生分隔线随排列方向切换，不在三个入口外重复绘制卡片边框。
        var divider = ui.shape(BORDER, 0, 0);
        divider.setSize(1, 1);
        setDividerDrawable(divider);
        setShowDividers(SHOW_DIVIDER_MIDDLE);
        addAction("打开保险库", "选择本地保险库", R.drawable.vault_open, open);
        addAction("新建保险库", "创建本地加密文件", R.drawable.vault_create, create);
        addAction("连接服务器", "打开服务器上的保险库", R.drawable.vault_cloud, connect);
    }

    private void addAction(String title, String hint, int artwork, Runnable action) {
        Button button = ui.button(title, false, action);
        SpannableString text = new SpannableString(title + "\n" + hint);
        int start = title.length() + 1;
        float detailScale = (float)ui.captionSize() / ui.bodySize();
        text.setSpan(new RelativeSizeSpan(detailScale), start, text.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        text.setSpan(new ForegroundColorSpan(MUTED), start, text.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        text.setSpan(new TypefaceSpan("sans-serif"), start, text.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        button.setText(text);
        button.setContentDescription(title);
        button.setTextColor(INK);
        button.setTextSize(ui.bodySize());
        button.setSingleLine(false);
        button.setLineSpacing(ui.dp(4), 1);
        button.setBackground(ui.ripple(0, 10, 0));
        button.setCompoundDrawablesRelativeWithIntrinsicBounds(artwork, 0, 0, 0);
        addView(button);
    }

    /** 按实际内容宽度及字号决定是否并排，分屏或旋转时只移动图标，保留按钮及焦点。 */
    @Override protected void onMeasure(int widthSpec, int heightSpec) {
        int width = MeasureSpec.getSize(widthSpec);
        if (width != layoutWidth) {
            layoutWidth = width;
            // 矮横屏优先保留三列，放大字号时缩短图文间距，允许说明自然折行。
            // 极大字号无法容纳标题时恢复纵排，仍可通过外层滚动访问全部入口。
            float scale = Math.max(1f, getResources().getConfiguration().fontScale);
            boolean wide = width >= ui.dp(Math.max(552, 28 + 3 * (28 + 102 * scale)));
            boolean denseColumns = wide && width < ui.dp(552 * scale);
            boolean narrow = width < ui.dp(340);
            boolean tiny = width < ui.dp(270);
            setOrientation(wide ? HORIZONTAL : VERTICAL);
            setDividerPadding(ui.dp(wide ? 18 : 4));
            for (int i = 0; i < getChildCount(); i++) {
                Button button = (Button)getChildAt(i);
                var icons = button.getCompoundDrawablesRelative();
                var icon = icons[0] != null ? icons[0] : icons[1];
                int size = ui.dp(tiny ? 32 : narrow || denseColumns ? 38 : 46);
                icon.setBounds(0, 0, size, size);
                var arrow = wide || tiny ? null : getContext().getDrawable(R.drawable.vault_next);
                if (arrow != null) arrow.setBounds(0, 0, ui.dp(20), ui.dp(20));
                button.setCompoundDrawablesRelative(wide ? null : icon, wide ? icon : null, arrow, null);
                button.setCompoundDrawablePadding(ui.dp(denseColumns ? 6 : narrow ? 10 : 16));
                button.setGravity(wide ? Gravity.CENTER : Gravity.START | Gravity.CENTER_VERTICAL);
                int side = ui.dp(wide ? 12 : 4);
                int vertical = ui.dp(denseColumns ? 8 : 14);
                button.setPadding(side, vertical, side, vertical);
                int height = ui.dp(wide ? 136 : narrow ? 76 : 82);
                button.setMinHeight(height);
                button.setMinimumHeight(height);
                LayoutParams params = (LayoutParams)button.getLayoutParams();
                params.width = wide ? 0 : LayoutParams.MATCH_PARENT;
                params.height = wide ? LayoutParams.MATCH_PARENT : LayoutParams.WRAP_CONTENT;
                params.weight = wide ? 1 : 0;
            }
        }
        super.onMeasure(widthSpec, heightSpec);
    }
}
