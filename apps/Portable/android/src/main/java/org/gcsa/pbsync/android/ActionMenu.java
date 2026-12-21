package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ArrayAdapter;
import android.widget.LinearLayout;
import java.util.ArrayList;
import java.util.List;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 条目和空间共用的底部菜单。动作与行直接绑定，不依赖文案或动态菜单中的固定位置。 */
final class ActionMenu {
    private record Action(Icon icon, String label, Runnable callback, boolean destructive) {}
    private final List<Action> actions = new ArrayList<>();

    void add(Icon icon, String label, Runnable run) {
        actions.add(new Action(icon, label, run, false));
    }

    void trash(Runnable confirm) {
        actions.add(new Action(Icon.TRASH, "移到回收站", confirm, true));
    }

    void show(MainActivity owner, LibraryUi ui, String title) {
        ArrayAdapter<Action> adapter = new ArrayAdapter<>(owner, 0, actions) {
            @Override public View getView(int index, View recycled, ViewGroup parent) {
                Action item = getItem(index);
                LinearLayout row = ui.row();
                row.setBaselineAligned(false);
                row.setMinimumHeight(ui.dp(54));
                row.setPadding(ui.dp(14), ui.dp(3), ui.dp(20), ui.dp(3));
                int warning = 0xffb62c28;
                row.addView(ui.icon(item.icon(), 22, item.destructive() ? warning : ACCENT), ui.dp(44), ui.dp(48));
                row.addView(ui.text(item.label(), ui.bodySize(), item.destructive() ? warning : INK, false));
                return row;
            }
        };
        owner.protect(new AlertDialog.Builder(owner).setTitle(title)
            .setAdapter(adapter, (dialog, index) -> actions.get(index).callback().run())
            .setNegativeButton("取消", null).create());
    }
}
