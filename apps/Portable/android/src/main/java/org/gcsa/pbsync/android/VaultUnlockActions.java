package org.gcsa.pbsync.android;

import android.content.Context;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;

/** 解锁页的三个辅助操作。每项使用原生按钮保留整格触控、焦点和读屏名称。 */
final class VaultUnlockActions extends LinearLayout {
    private final LibraryUi ui;
    private int minimumCell;
    private int lastWidth;

    VaultUnlockActions(Context context, LibraryUi ui, Runnable create, Runnable connect, Runnable generate) {
        super(context);
        this.ui = ui;
        setBaselineAligned(false);
        addShortcut("新建保险库", R.drawable.vault_add_outline, create);
        addShortcut("连接服务器", R.drawable.vault_server_outline, connect);
        addShortcut("密码生成器", R.drawable.vault_dice, generate);
    }

    private void addShortcut(String title, int icon, Runnable action) {
        Button button = ui.button(title, false, action);
        button.setTextSize(ui.captionSize());
        button.setTextColor(LibraryUi.MUTED);
        button.setBackground(ui.ripple(0, 10, 0));
        button.setSingleLine(false);
        button.setPadding(ui.dp(4), ui.dp(8), ui.dp(4), ui.dp(8));
        button.setCompoundDrawablesRelativeWithIntrinsicBounds(0, icon, 0, 0);
        minimumCell = Math.max(minimumCell, (int)Math.ceil(button.getPaint().measureText(title)) + ui.dp(10));
        addView(button);
    }

    // 窄屏和大字号按文字实测宽度改为纵排，切换时复用按钮，不打断读屏焦点。
    @Override protected void onMeasure(int widthSpec, int heightSpec) {
        int width = MeasureSpec.getSize(widthSpec);
        if (width != lastWidth) {
            lastWidth = width;
            boolean stack = width < minimumCell * getChildCount();
            setOrientation(stack ? VERTICAL : HORIZONTAL);
            for (int i = 0; i < getChildCount(); i++) {
                Button button = (Button)getChildAt(i);
                var icons = button.getCompoundDrawablesRelative();
                var icon = icons[0] != null ? icons[0] : icons[1];
                icon.setBounds(0, 0, ui.dp(24), ui.dp(24));
                button.setCompoundDrawablesRelative(stack ? icon : null, stack ? null : icon, null, null);
                button.setCompoundDrawablePadding(ui.dp(stack ? 12 : 8));
                button.setGravity(stack ? Gravity.START | Gravity.CENTER_VERTICAL : Gravity.CENTER);
                LayoutParams size = (LayoutParams)button.getLayoutParams();
                size.width = stack ? LayoutParams.MATCH_PARENT : 0;
                size.weight = stack ? 0 : 1;
            }
        }
        super.onMeasure(widthSpec, heightSpec);
    }
}
