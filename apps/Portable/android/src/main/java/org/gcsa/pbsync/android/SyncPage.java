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
    private Runnable updateConnection;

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
        LinearLayout server = group;
        updateConnection = () -> {
            server.removeAllViews();
            renderConnection(server, sync, dialogs);
        };
        refreshConnection();
    }

    /** 只替换服务器区，定时检查和手动刷新都保留库路径展开状态与页面滚动位置。 */
    void refreshConnection() {
        updateConnection.run();
    }

    private void renderConnection(LinearLayout server, WebDavSync sync, SyncDialogs dialogs) {
        if (!sync.linked()) {
            action(server, Icon.CLOUD, sync.busy() ? "正在连接…" : "开启同步", "手机和服务器上的改动会自动同步",
                sync.busy() ? null : dialogs::begin);
        } else {
            LinearLayout card = ui.column();
            connected(card, sync, dialogs);
            server.addView(card);
        }
        if (!sync.error().isEmpty()) {
            TextView error = ui.text(sync.error(), ui.captionSize(), 0xffa63b31, false);
            error.setPadding(ui.dp(6), ui.dp(6), ui.dp(6), ui.dp(6));
            server.addView(error);
        }
    }

    // 自动同步始终由会话调度。手动刷新只提前检查一次，断开仍需确认。
    private void connected(LinearLayout card, WebDavSync sync, SyncDialogs dialogs) {
        card.setBackground(ui.shape(SURFACE, 14, BORDER));
        card.setPadding(ui.dp(14), ui.dp(4), ui.dp(6), ui.dp(2));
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
        card.addView(header);

        LinearLayout.LayoutParams line = new LinearLayout.LayoutParams(-1, ui.dp(0.65f));
        line.setMarginEnd(ui.dp(8));
        card.addView(ui.divider(), line);
        TextView address = ui.text(sync.address(), ui.captionSize(), MUTED, false);
        address.setPadding(0, ui.dp(8), ui.dp(6), ui.dp(8));
        Button unlink = ui.button("断开同步", false, dialogs::unlink);
        unlink.setBackground(ui.ripple(0, 10, 0));
        unlink.setTextSize(ui.captionSize());
        unlink.setPadding(ui.dp(8), 0, ui.dp(8), 0);
        unlink.setEnabled(!sync.busy());
        unlink.setAlpha(sync.busy() ? 0.45f : 1);
        card.addView(new ConnectionDetails(address, unlink));
    }

    /** 按当前字号和实际卡片宽度排版。放不下时地址独占一行并可换行，断开按钮靠右。 */
    static final class ConnectionDetails extends LinearLayout {
        private final int inlineWidth;

        ConnectionDetails(TextView address, Button unlink) {
            super(address.getContext());
            setBaselineAligned(false);
            setGravity(Gravity.END | Gravity.CENTER_VERTICAL);
            inlineWidth = labelWidth(address) + labelWidth(unlink);
            addView(address, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
            addView(unlink, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));
        }

        private static int labelWidth(TextView label) {
            int width = (int)Math.ceil(label.getPaint().measureText(label.getText().toString()));
            return Math.max(label.getMinimumWidth(), width + label.getCompoundPaddingLeft() + label.getCompoundPaddingRight());
        }

        @Override protected void onMeasure(int widthSpec, int heightSpec) {
            boolean stack = MeasureSpec.getMode(widthSpec) != MeasureSpec.UNSPECIFIED
                && inlineWidth > MeasureSpec.getSize(widthSpec);
            if (stack != (getOrientation() == VERTICAL)) {
                setOrientation(stack ? VERTICAL : HORIZONTAL);
                LayoutParams address = (LayoutParams)getChildAt(0).getLayoutParams();
                address.width = stack ? LayoutParams.MATCH_PARENT : 0;
                address.weight = stack ? 0 : 1;
            }
            super.onMeasure(widthSpec, heightSpec);
        }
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
        action(group, icon, label, detail, run);
    }

    private void action(LinearLayout group, Icon icon, String label, String detail, Runnable run) {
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
