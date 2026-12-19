package org.gcsa.pbsync.android;

import android.graphics.drawable.GradientDrawable;
import android.text.TextUtils;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 同步页只展示当前库的实际位置和可用操作。远端刷新、恢复与本机认证仍由会话执行。 */
final class SyncPage {
    final LinearLayout content;
    private final LibraryUi ui;
    private LinearLayout group;

    SyncPage(LibraryUi ui, VaultLocations.Label vault, String location) {
        this.ui = ui;
        content = ui.column();
        content.setPadding(ui.dp(18), ui.dp(4), ui.dp(18), ui.dp(24));
        LinearLayout summary = ui.column();
        GradientDrawable background = new GradientDrawable(GradientDrawable.Orientation.TL_BR,
            new int[]{0xff073e36, ACCENT});
        background.setCornerRadius(ui.dp(22));
        summary.setBackground(background);
        summary.setPadding(ui.dp(18), ui.dp(20), ui.dp(14), ui.dp(20));
        LinearLayout current = ui.row();
        current.setBaselineAligned(false);
        current.setFocusable(true);
        current.setMinimumHeight(ui.dp(54));
        current.addView(ui.badge(vault.remote() ? Icon.CLOUD : Icon.FOLDER, 25, SURFACE, 0x26ffffff),
            ui.dp(46), ui.dp(46));
        LinearLayout labels = ui.column();
        labels.setPadding(ui.dp(14), 0, ui.dp(8), 0);
        TextView name = ui.text(vault.name(), 20, SURFACE, true);
        name.setSingleLine();
        name.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        labels.addView(name);
        TextView source = ui.text(vault.source(), 14, 0xffc4eae2, false);
        source.setPadding(0, ui.dp(4), 0, 0);
        source.setSingleLine();
        source.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        labels.addView(source);
        current.addView(labels, new LinearLayout.LayoutParams(0, -2, 1));
        TextView arrow = ui.icon(Icon.DOWN, 23, SURFACE);
        current.addView(arrow, ui.dp(28), ui.dp(48));
        TextView path = ui.text(location, 14, SURFACE, false);
        path.setPadding(0, ui.dp(16), 0, 0);
        path.setVisibility(View.GONE);
        String label = vault.name() + "，" + vault.source();
        current.setContentDescription(label + "，查看位置");
        current.setOnClickListener(v -> {
            boolean expand = path.getVisibility() == View.GONE;
            path.setVisibility(expand ? View.VISIBLE : View.GONE);
            arrow.animate().rotation(expand ? 180 : 0).setDuration(160).start();
            current.setContentDescription(label + (expand ? "，收起位置" : "，查看位置"));
        });
        summary.addView(current);
        summary.addView(path);
        content.addView(summary);
    }

    void section(String title) {
        TextView heading = ui.text(title, 14, MUTED, true);
        heading.setAccessibilityHeading(true);
        heading.setPadding(ui.dp(5), ui.dp(24), 0, ui.dp(9));
        content.addView(heading);
        group = ui.column();
        group.setPadding(ui.dp(12), ui.dp(4), ui.dp(10), ui.dp(4));
        group.setBackground(ui.shape(SURFACE, 19, 0));
        content.addView(group);
    }

    void action(Icon icon, String label, Runnable run) {
        if (group.getChildCount() > 0) {
            LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(-1, ui.dp(0.65f));
            size.setMarginStart(ui.dp(44));
            group.addView(ui.divider(), size);
        }
        group.addView(ui.actionRow(ui.button(label, false, run), icon));
    }
}
