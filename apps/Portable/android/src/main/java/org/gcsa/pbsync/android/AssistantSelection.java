package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.widget.*;
import java.util.*;
import java.util.function.Consumer;
import static org.gcsa.pbsync.android.AssistantBooks.*;
import static org.gcsa.pbsync.android.LibraryUi.*;

/** 在当前消息内选择范围。只在点击阅读后交付快照，自定义选择与整理结果也须显式确认。 */
final class AssistantSelection {
    private final MainActivity owner;
    private final LibraryUi ui;
    private final List<Item> all;
    private final LinkedHashSet<Item> chosen = new LinkedHashSet<>();
    private final List<Button> chips = new ArrayList<>();
    private final Button read;
    final LinearLayout view;

    AssistantSelection(MainActivity owner, LibraryUi ui, AssistantBooks books, String question,
                       String destination, Consumer<List<Item>> submit) {
        this.owner = owner;
        this.ui = ui;
        all = books.items;
        view = ui.column();
        List<Item> related = books.matches(question);
        LinearLayout choices = ui.row();
        HorizontalScrollView strip = new HorizontalScrollView(owner);
        strip.setHorizontalScrollBarEnabled(false);
        strip.addView(choices);
        view.addView(strip);
        if (!related.isEmpty() && related.size() < all.size())
            chip(choices, (related.size() > LIMIT ? "最相关的 " + LIMIT : "相关 " + related.size()) + " 篇", related);
        if (all.size() > LIMIT) chip(choices, "前 " + LIMIT + " 篇", all.subList(0, LIMIT));
        else chip(choices, "全部 " + all.size() + " 篇", all);
        chip(choices, "自选", null);
        TextView disclosure = ui.text("将向 " + destination + " 发送所选标题、网页正文"
            + (classification(question) ? "和可选的文件夹名称" : ""), 13, MUTED, false);
        disclosure.setPadding(0, ui.dp(10), 0, ui.dp(10));
        view.addView(disclosure);
        read = ui.button("", true, () -> {
            List<Item> ordered = new ArrayList<>();
            for (Item item : all) if (chosen.contains(item)) ordered.add(item);
            submit.accept(ordered);
        });
        view.addView(read);
        chips.get(0).performClick();
    }

    private void chip(LinearLayout parent, String label, List<Item> items) {
        Button chip = ui.button(label, false, () -> {});
        chip.setOnClickListener(v -> {
            if (items == null) custom(chip);
            else select(chip, items.subList(0, Math.min(LIMIT, items.size())));
        });
        LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(-2, -2);
        size.rightMargin = ui.dp(8);
        parent.addView(chip, size);
        chips.add(chip);
    }

    private void select(Button active, List<Item> items) {
        for (Button chip : chips) {
            chip.setSelected(chip == active);
            chip.setBackground(ui.ripple(chip == active ? TINT : SURFACE, 15, chip == active ? ACCENT : BORDER));
        }
        chosen.clear();
        chosen.addAll(items);
        read.setEnabled(!chosen.isEmpty());
        read.setText("阅读 " + chosen.size() + " 篇");
    }

    private void custom(Button chip) {
        String[] labels = new String[all.size()];
        boolean[] checked = new boolean[all.size()];
        for (int i = 0; i < all.size(); i++) {
            labels[i] = all.get(i).title();
            checked[i] = chosen.contains(all.get(i));
        }
        AlertDialog dialog = new AlertDialog.Builder(owner).setTitle("选择收藏 · 最多 " + LIMIT + " 篇")
            .setMultiChoiceItems(labels, checked, (d, i, value) -> checked[i] = value)
            .setNegativeButton("取消", null).setPositiveButton("确定", null).create();
        owner.protect(dialog);
        dialog.getButton(-1).setOnClickListener(v -> {
            List<Item> selected = new ArrayList<>();
            for (int i = 0; i < all.size(); i++) if (checked[i]) selected.add(all.get(i));
            if (selected.isEmpty() || selected.size() > LIMIT) {
                Toast.makeText(owner, "请选择 1 至 " + LIMIT + " 篇", Toast.LENGTH_SHORT).show();
                return;
            }
            select(chip, selected);
            dialog.dismiss();
        });
    }

    /** 预览来自同一份校验过的建议，默认不勾选，避免一次误触改变目录。 */
    static void preview(MainActivity owner, List<Move> moves, Consumer<List<Move>> apply) {
        boolean[] checked = new boolean[moves.size()];
        String[] labels = new String[moves.size()];
        for (int i = 0; i < moves.size(); i++) labels[i] = moves.get(i).label();
        AlertDialog preview = new AlertDialog.Builder(owner).setTitle("整理结果")
            .setMultiChoiceItems(labels, checked, (d, index, value) -> checked[index] = value)
            .setNeutralButton("全选", null).setNegativeButton("取消", null)
            .setPositiveButton("应用分类", null).create();
        owner.protect(preview);
        preview.getButton(-3).setOnClickListener(v -> {
            boolean all = preview.getListView().getCheckedItemCount() == moves.size();
            Arrays.fill(checked, !all);
            for (int i = 0; i < checked.length; i++) preview.getListView().setItemChecked(i, !all);
            preview.getButton(-3).setText(all ? "全选" : "取消全选");
        });
        preview.getButton(-1).setOnClickListener(v -> {
            List<Move> selected = new ArrayList<>();
            for (int i = 0; i < checked.length; i++) if (checked[i]) selected.add(moves.get(i));
            if (selected.isEmpty()) {
                Toast.makeText(owner, "请勾选要移动的收藏", Toast.LENGTH_SHORT).show();
                return;
            }
            preview.dismiss();
            apply.accept(selected);
        });
    }
}
