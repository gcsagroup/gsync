package org.gcsa.pbsync.android;

import android.graphics.drawable.GradientDrawable;
import android.text.TextUtils;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.Button;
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
        int inset = ui.dp(ui.compact() ? 14 : 18);
        content.setPadding(inset, ui.dp(4), inset, ui.dp(24));
        LinearLayout summary = ui.column();
        GradientDrawable background = new GradientDrawable(GradientDrawable.Orientation.TL_BR,
            new int[]{0xff073e36, ACCENT});
        background.setCornerRadius(ui.dp(22));
        summary.setBackground(background);
        int vertical = ui.dp(ui.compact() ? 12 : 20);
        summary.setPadding(ui.dp(16), vertical, ui.dp(12), vertical);
        LinearLayout current = ui.row();
        current.setBaselineAligned(false);
        current.setFocusable(true);
        current.setMinimumHeight(ui.dp(54));
        current.addView(ui.badge(vault.remote() ? Icon.CLOUD : Icon.FOLDER, 25, SURFACE, 0x26ffffff),
            ui.dp(46), ui.dp(46));
        LinearLayout labels = ui.column();
        labels.setPadding(ui.dp(14), 0, ui.dp(8), 0);
        TextView name = ui.text(vault.name(), ui.headingSize(), SURFACE, true);
        name.setSingleLine();
        name.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        labels.addView(name);
        TextView source = ui.text(vault.source(), ui.captionSize(), 0xffc4eae2, false);
        source.setPadding(0, ui.dp(4), 0, 0);
        source.setSingleLine();
        source.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        labels.addView(source);
        current.addView(labels, new LinearLayout.LayoutParams(0, -2, 1));
        TextView arrow = ui.icon(Icon.DOWN, 23, SURFACE);
        current.addView(arrow, ui.dp(28), ui.dp(48));
        TextView path = ui.text(location, ui.captionSize(), SURFACE, false);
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
        TextView heading = ui.text(title, ui.captionSize(), MUTED, true);
        heading.setAccessibilityHeading(true);
        heading.setPadding(ui.dp(5), ui.dp(ui.compact() ? 16 : 24), 0, ui.dp(8));
        content.addView(heading);
        group = ui.column();
        group.setPadding(ui.dp(12), ui.dp(4), ui.dp(10), ui.dp(4));
        group.setBackground(ui.shape(SURFACE, 19, 0));
        content.addView(group);
    }

    /** 未绑定、已连接、正在交换与离线重试使用同一块状态区，不干扰本地库使用。 */
    void connection(WebDavSync sync, SyncDialogs dialogs) {
        section("WebDAV 同步");
        if (!sync.linked()) {
            action(Icon.CLOUD, sync.busy() ? "正在连接…" : "开启同步", "本地与远端自动双向同步",
                sync.busy() ? null : dialogs::begin);
        } else {
            String state = sync.busy() ? "正在同步…" : sync.error().isEmpty() ? "已开启双向同步" : "同步需要处理";
            TextView title = ui.text(state, ui.bodySize(), INK, true);
            title.setPadding(ui.dp(6), ui.dp(12), 0, ui.dp(4));
            title.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
            group.addView(title);
            if (!sync.address().isEmpty()) note(sync.address(), MUTED);
            if (sync.completed() != 0) note("上次同步  " + android.text.format.DateFormat.format(
                "MM-dd HH:mm:ss", sync.completed()), MUTED);
            LinearLayout actions = ui.row();
            actions.setPadding(ui.dp(4), ui.dp(10), ui.dp(4), ui.dp(12));
            Button now = ui.button("立即同步", true, sync::synchronize);
            Button unlink = ui.button("断开同步", false, dialogs::unlink);
            now.setEnabled(!sync.busy());
            unlink.setEnabled(!sync.busy());
            now.setAlpha(sync.busy() ? 0.55f : 1);
            actions.addView(now, new LinearLayout.LayoutParams(0, -2, 1));
            LinearLayout.LayoutParams trailing = new LinearLayout.LayoutParams(0, -2, 1);
            trailing.setMarginStart(ui.dp(12));
            actions.addView(unlink, trailing);
            group.addView(actions);
        }
        if (!sync.error().isEmpty()) note(sync.error(), 0xffa63b31);
    }

    private void note(String message, int color) {
        TextView text = ui.text(message, ui.captionSize(), color, false);
        text.setPadding(ui.dp(6), 0, ui.dp(6), ui.dp(6));
        group.addView(text);
    }

    /** 整行均可点击，读屏一次报告动作和后果。 */
    void action(Icon icon, String label, String detail, Runnable run) {
        if (group.getChildCount() > 0) {
            LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(-1, ui.dp(0.65f));
            size.setMarginStart(ui.dp(56));
            group.addView(ui.divider(), size);
        }
        LinearLayout row = ui.row();
        row.setBaselineAligned(false);
        row.setBackground(ui.ripple(SURFACE, 14, 0));
        row.setMinimumHeight(ui.dp(ui.compact() ? 68 : 76));
        int vertical = ui.dp(ui.compact() ? 8 : 12);
        row.setPadding(ui.dp(4), vertical, ui.dp(4), vertical);
        row.addView(ui.badge(icon, 22, ACCENT, TINT), ui.dp(40), ui.dp(40));
        LinearLayout labels = ui.column();
        labels.setPadding(ui.dp(12), 0, ui.dp(6), 0);
        labels.addView(ui.text(label, ui.bodySize(), INK, true));
        TextView sub = ui.text(detail, ui.captionSize(), MUTED, false);
        sub.setPadding(0, ui.dp(4), 0, 0);
        labels.addView(sub);
        row.addView(labels, new LinearLayout.LayoutParams(0, -2, 1));
        row.addView(ui.icon(Icon.RIGHT, 20, MUTED), ui.dp(24), ui.dp(36));
        row.setContentDescription(label + "，" + detail);
        row.setFocusable(true);
        if (run != null) row.setOnClickListener(v -> run.run());
        group.addView(row);
    }
}
