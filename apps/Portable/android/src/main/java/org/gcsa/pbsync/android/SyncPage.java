package org.gcsa.pbsync.android;

import android.content.res.ColorStateList;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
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
        int inset = ui.dp(16);
        content.setPadding(inset, ui.dp(4), inset, ui.dp(16));
        // 只有当前库使用浅色底，下面的操作直接在页面上分组。
        LinearLayout summary = ui.column();
        summary.setBackground(ui.shape(TINT, 12, 0));
        summary.setPadding(ui.dp(8), ui.dp(8), ui.dp(8), ui.dp(8));
        LinearLayout current = ui.row();
        current.setBaselineAligned(false);
        current.setFocusable(true);
        current.setMinimumHeight(ui.dp(54));
        current.addView(ui.icon(vault.remote() ? Icon.CLOUD : Icon.FOLDER, 23, ACCENT), ui.dp(32), ui.dp(48));
        LinearLayout labels = ui.column();
        labels.setPadding(ui.dp(8), 0, ui.dp(8), 0);
        TextView name = ui.text(vault.name(), ui.headingSize(), INK, true);
        name.setSingleLine();
        name.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        labels.addView(name);
        TextView source = ui.text(vault.source(), ui.captionSize(), MUTED, false);
        source.setPadding(0, ui.dp(4), 0, 0);
        source.setSingleLine();
        source.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        labels.addView(source);
        current.addView(labels, new LinearLayout.LayoutParams(0, -2, 1));
        TextView arrow = ui.icon(Icon.DOWN, 22, ACCENT);
        current.addView(arrow, ui.dp(28), ui.dp(48));
        TextView path = ui.text(location, ui.captionSize(), MUTED, false);
        path.setPadding(ui.dp(8), ui.dp(4), ui.dp(8), ui.dp(6));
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
        heading.setPadding(0, ui.dp(ui.compact() ? 14 : 20), 0, ui.dp(4));
        content.addView(heading);
        group = ui.column();
        content.addView(group);
    }

    /** 未绑定、已连接、正在交换与离线重试使用同一块状态区，不干扰本地库使用。 */
    void connection(WebDavSync sync, SyncDialogs dialogs) {
        section("服务器同步");
        if (!sync.linked()) {
            action(Icon.CLOUD, sync.busy() ? "正在连接…" : "开启同步", "手机和服务器上的改动会自动同步",
                sync.busy() ? null : dialogs::begin);
        } else {
            connected(sync, dialogs);
        }
        if (!sync.error().isEmpty()) {
            TextView error = ui.text(sync.error(), ui.captionSize(), 0xffa63b31, false);
            error.setPadding(ui.dp(6), ui.dp(6), ui.dp(6), ui.dp(6));
            group.addView(error);
        }
    }

    // 自动同步始终由会话调度。手动刷新只提前检查一次，断开仍需确认。
    private void connected(WebDavSync sync, SyncDialogs dialogs) {
        group.setBackground(ui.shape(SURFACE, 14, BORDER));
        group.setPadding(ui.dp(14), ui.dp(4), ui.dp(6), ui.dp(2));
        LinearLayout header = ui.row();
        header.setMinimumHeight(ui.dp(64));
        header.setBaselineAligned(false);
        View symbol = sync.busy() ? progress() : ui.icon(Icon.CLOUD, 22, ACCENT);
        symbol.setBackground(ui.shape(TINT, 20, 0));
        header.addView(symbol, ui.dp(40), ui.dp(40));
        LinearLayout labels = ui.column();
        labels.setPadding(ui.dp(12), ui.dp(8), ui.dp(4), ui.dp(8));
        String state = sync.busy() ? "正在同步…" : sync.error().isEmpty() ? "已开启自动同步" : "同步未完成";
        TextView title = ui.text(state, ui.bodySize(), INK, true);
        title.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        labels.addView(title);
        if (sync.completed() != 0) {
            String pattern = android.text.format.DateUtils.isToday(sync.completed()) ? "HH:mm:ss" : "MM-dd HH:mm:ss";
            TextView last = ui.text("上次同步  " + android.text.format.DateFormat.format(pattern, sync.completed()),
                ui.captionSize(), MUTED, false);
            last.setPadding(0, ui.dp(3), 0, 0);
            labels.addView(last);
        }
        header.addView(labels, new LinearLayout.LayoutParams(0, -2, 1));
        Button refresh = ui.button("立即同步", false, sync::synchronize);
        ui.iconAction(refresh, Icon.RELOAD, "立即同步");
        refresh.setEnabled(!sync.busy());
        refresh.setAlpha(sync.busy() ? 0.4f : 1);
        header.addView(refresh, ui.dp(48), ui.dp(48));
        group.addView(header);

        LinearLayout.LayoutParams line = new LinearLayout.LayoutParams(-1, ui.dp(0.65f));
        line.setMarginEnd(ui.dp(8));
        group.addView(ui.divider(), line);
        LinearLayout details = ui.row();
        details.setBaselineAligned(false);
        // 地址可换行，保留完整目录名，避免断开前无法区分同一服务器上的多个库。
        TextView address = ui.text(sync.address(), ui.captionSize(), MUTED, false);
        address.setPadding(0, ui.dp(8), ui.dp(6), ui.dp(8));
        details.addView(address, new LinearLayout.LayoutParams(0, -2, 1));
        Button unlink = ui.button("断开同步", false, dialogs::unlink);
        unlink.setBackground(ui.ripple(0, 10, 0));
        unlink.setTextSize(ui.captionSize());
        unlink.setPadding(ui.dp(8), 0, ui.dp(8), 0);
        unlink.setEnabled(!sync.busy());
        unlink.setAlpha(sync.busy() ? 0.45f : 1);
        details.addView(unlink);
        group.addView(details);
    }

    // 只在忙碌状态创建原生进度圈。系统随视图可见性管理动画，不给同步通道额外注册定时器。
    private View progress() {
        FrameLayout slot = new FrameLayout(content.getContext());
        ProgressBar spinner = new ProgressBar(content.getContext());
        spinner.setIndeterminate(true);
        spinner.setIndeterminateTintList(ColorStateList.valueOf(ACCENT));
        spinner.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        slot.addView(spinner, new FrameLayout.LayoutParams(ui.dp(24), ui.dp(24), Gravity.CENTER));
        return slot;
    }

    /** 整行均可点击，读屏一次报告动作和后果。 */
    void action(Icon icon, String label, String detail, Runnable run) {
        if (group.getChildCount() > 0) {
            LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(-1, ui.dp(0.65f));
            size.setMarginStart(ui.dp(48));
            group.addView(ui.divider(), size);
        }
        LinearLayout row = ui.row();
        row.setBaselineAligned(false);
        row.setBackground(ui.ripple(0, 10, 0));
        row.setMinimumHeight(ui.dp(64));
        int vertical = ui.dp(8);
        row.setPadding(0, vertical, 0, vertical);
        // 连接期间保持图标槽宽度，隐藏无法操作的导航箭头。
        row.addView(run == null ? progress() : ui.icon(icon, 22, ACCENT), ui.dp(36), ui.dp(48));
        LinearLayout labels = ui.column();
        labels.setPadding(ui.dp(12), 0, ui.dp(6), 0);
        labels.addView(ui.text(label, ui.bodySize(), INK, true));
        TextView sub = ui.text(detail, ui.captionSize(), MUTED, false);
        sub.setPadding(0, ui.dp(4), 0, 0);
        labels.addView(sub);
        row.addView(labels, new LinearLayout.LayoutParams(0, -2, 1));
        if (run != null) row.addView(ui.icon(Icon.RIGHT, 20, MUTED), ui.dp(24), ui.dp(36));
        row.setContentDescription(label + "，" + detail);
        row.setFocusable(true);
        if (run != null) row.setOnClickListener(v -> run.run());
        group.addView(row);
    }
}
