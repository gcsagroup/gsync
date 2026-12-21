package org.gcsa.pbsync.android;

import android.content.Context;
import android.widget.Button;
import android.widget.LinearLayout;

/** 解锁下方的两个次按钮平分整行，图标与标题一起居中，放不下时才改为纵排。 */
final class VaultUnlockActions extends LinearLayout {
    private final int gap;
    private final int minimumInset;
    private int contentWidth;

    VaultUnlockActions(Context context, LibraryUi ui, Runnable create, Runnable connect) {
        super(context);
        setBaselineAligned(false);
        // 仅在按钮之间留空，横排和纵排都与上方解锁按钮的两端对齐。
        gap = ui.dp(12);
        minimumInset = ui.dp(4);
        var spacer = ui.shape(0, 0, 0);
        spacer.setSize(gap, gap);
        setDividerDrawable(spacer);
        setShowDividers(SHOW_DIVIDER_MIDDLE);
        addShortcut(ui, "新建保险库", R.drawable.vault_add_outline, create);
        addShortcut(ui, "连接服务器", R.drawable.vault_server_outline, connect);
    }

    private void addShortcut(LibraryUi ui, String title, int icon, Runnable action) {
        Button button = ui.button(title, false, action);
        ui.styleUnlockButton(button, false);
        button.setSingleLine(false);
        button.setCompoundDrawablesRelativeWithIntrinsicBounds(icon, 0, 0, 0);
        button.setCompoundDrawablePadding(ui.dp(6));
        int iconWidth = button.getCompoundDrawablesRelative()[0].getIntrinsicWidth();
        int textWidth = (int)Math.ceil(button.getPaint().measureText(title));
        contentWidth = Math.max(contentWidth, iconWidth + button.getCompoundDrawablePadding() + textWidth);
        addView(button, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
    }

    // 原生按钮将图标放在内边距起点。随按钮宽度调整内边距，避免宽屏上图标和标题分离。
    @Override protected void onMeasure(int widthSpec, int heightSpec) {
        int width = MeasureSpec.getSize(widthSpec);
        int half = (width - gap) / 2;
        boolean stack = half < contentWidth + 2 * minimumInset;
        int inset = Math.max(minimumInset, ((stack ? width : half) - contentWidth) / 2);
        setOrientation(stack ? VERTICAL : HORIZONTAL);
        for (int i = 0; i < getChildCount(); i++) {
            Button button = (Button)getChildAt(i);
            LayoutParams size = (LayoutParams)button.getLayoutParams();
            size.width = stack ? LayoutParams.MATCH_PARENT : 0;
            size.weight = stack ? 0 : 1;
            button.setPadding(inset, button.getPaddingTop(), inset, button.getPaddingBottom());
        }
        super.onMeasure(widthSpec, heightSpec);
    }
}
