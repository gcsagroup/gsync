package org.gcsa.pbsync.android;

import android.graphics.Typeface;
import android.text.Editable;
import android.text.InputType;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.*;
import org.gcsa.pbsync.SpaceSession.Entry;

import java.util.Collections;
import java.util.List;
import java.util.function.Consumer;

import static org.gcsa.pbsync.android.LibraryUi.*;

/** 收藏夹和密码库共用的触屏列表。只绑定目录摘要，详情和写操作由当前解锁会话处理。 */
final class LibraryPage extends LinearLayout {
    private final LibraryUi ui;
    private final boolean bookmarks;
    private final boolean trash;
    private final Consumer<Entry> open, menu;
    private final ListView list;
    private final EditText searchInput;
    private final Rows adapter = new Rows();
    private final TextView empty;
    private final Button add;
    private final LinearLayout footer;
    private boolean moreAvailable;

    LibraryPage(MainActivity owner, LibraryUi ui, boolean bookmarks, boolean trash, String query,
                Consumer<String> search, Consumer<Entry> open, Consumer<Entry> menu,
                Runnable create, Runnable next) {
        super(owner);
        this.ui = ui;
        this.bookmarks = bookmarks;
        this.trash = trash;
        this.open = open;
        this.menu = menu;
        setOrientation(VERTICAL);
        LayoutParams searchSize = new LayoutParams(-1, -2);
        searchSize.setMargins(dp(18), dp(4), dp(18), dp(4));
        searchInput = new EditText(owner);
        addView(searchBar(query, search), searchSize);

        FrameLayout surface = new FrameLayout(owner);
        addView(surface, new LayoutParams(-1, 0, 1));
        list = new ListView(owner);
        list.setDivider(null);
        list.setItemsCanFocus(true);
        ui.dismissOnDrag(list, searchInput);
        list.setClipToPadding(false);
        list.setVerticalScrollBarEnabled(false);
        // 分页按钮跟着末行滚动，长列表不会常驻一条占用空间的工具栏。
        footer = ui.column();
        footer.setPadding(dp(18), dp(8), dp(18), 0);
        footer.addView(ui.button("显示更多收藏", false, next));
        footer.setVisibility(GONE);
        list.addFooterView(footer, null, false);
        list.setAdapter(adapter);
        surface.addView(list, new FrameLayout.LayoutParams(-1, -1));

        empty = ui.text("", ui.bodySize(), MUTED, false);
        empty.setGravity(Gravity.CENTER);
        empty.setVisibility(GONE);
        empty.setPadding(dp(20), 0, dp(20), dp(40));
        surface.addView(empty, new FrameLayout.LayoutParams(-1, -1));

        add = ui.button("", true, create);
        ui.iconAction(add, Icon.NEW, bookmarks ? "新增收藏" : "新增账号");
        add.setTextColor(SURFACE);
        add.setTextSize(28);
        add.setElevation(dp(4));
        add.setBackground(ui.ripple(ACCENT, 20, 0));
        FrameLayout.LayoutParams corner = new FrameLayout.LayoutParams(dp(58), dp(58), Gravity.END | Gravity.BOTTOM);
        corner.setMarginEnd(dp(20));
        corner.bottomMargin = dp(18);
        surface.addView(add, corner);
        keyboard(false);
    }

    /** 键盘弹出时让列表占用剩余高度，避免新增按钮遮住搜索结果。 */
    void keyboard(boolean visible) {
        add.setVisibility(visible || trash ? GONE : VISIBLE);
        list.setPadding(0, dp(4), 0, dp(visible || trash ? 12 : 92));
    }

    private LinearLayout searchBar(String query, Consumer<String> search) {
        LinearLayout bar = ui.row();
        bar.setBaselineAligned(false);
        bar.setPadding(dp(12), 0, dp(3), 0);
        bar.setBackground(ui.shape(CANVAS, 17, BORDER));
        bar.addView(ui.icon(Icon.SEARCH, 22, MUTED), dp(28), dp(48));
        EditText input = searchInput;
        input.setTextSize(ui.bodySize());
        input.setSingleLine(true);
        input.setTextColor(INK);
        input.setHintTextColor(MUTED);
        input.setPadding(dp(6), dp(10), 0, dp(10));
        input.setBackground(null);
        input.setMinHeight(dp(48));
        input.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        input.setImportantForAutofill(IMPORTANT_FOR_AUTOFILL_NO);
        input.setImeOptions(EditorInfo.IME_ACTION_SEARCH | EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
        input.setHint(trash ? "搜索回收站" : bookmarks ? "搜索标题、网址" : "搜索标题、用户名或网址");
        input.setText(query);
        input.setSelection(input.length());
        input.setOnFocusChangeListener((v, focused) -> bar.setBackground(ui.shape(focused ? SURFACE : CANVAS, 17, focused ? ACCENT : BORDER)));
        input.setOnEditorActionListener((v, action, event) -> {
            if (action != EditorInfo.IME_ACTION_SEARCH) return false;
            getContext().getSystemService(InputMethodManager.class).hideSoftInputFromWindow(v.getWindowToken(), 0);
            input.clearFocus();
            return true;
        });
        bar.addView(input, new LayoutParams(0, -2, 1));
        TextView clear = ui.iconButton(Icon.CLOSE, "清除搜索", () -> input.setText(""));
        clear.setVisibility(query.isEmpty() ? GONE : VISIBLE);
        bar.addView(clear, dp(48), dp(48));
        input.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence text, int start, int count, int after) {}
            public void onTextChanged(CharSequence text, int start, int before, int count) {
                clear.setVisibility(text.length() == 0 ? GONE : VISIBLE);
                search.accept(text.toString());
                list.setSelection(0);
            }
            public void afterTextChanged(Editable text) {}
        });
        return bar;
    }

    void pagination(boolean available) {
        moreAvailable = available;
        footer.setVisibility(available ? VISIBLE : GONE);
    }

    /** 列表、空态和标题计数使用同一批数据；分页尚未读完时避免将已加载数标成总量。 */
    String display(List<Entry> entries, boolean searching) {
        adapter.entries = entries;
        adapter.notifyDataSetChanged();
        empty.setText(searching ? "没有匹配的条目" : trash ? "回收站为空"
            : bookmarks ? "这里还没有收藏" : "还没有保存账号");
        empty.setVisibility(entries.isEmpty() ? VISIBLE : GONE);
        return (searching ? "找到 " : "") + entries.size() + (moreAvailable ? "+ 项" : " 项");
    }

    private int dp(int value) { return ui.dp(value); }

    private final class Rows extends BaseAdapter {
        private List<Entry> entries = Collections.emptyList();
        @Override public int getCount() { return entries.size(); }
        @Override public Entry getItem(int index) { return entries.get(index); }
        @Override public long getItemId(int index) { return index; }
        @Override public View getView(int index, View recycled, ViewGroup parent) {
            ItemRow holder = recycled == null ? new ItemRow() : (ItemRow)recycled.getTag();
            holder.bind(getItem(index), index == entries.size() - 1);
            return holder.root;
        }
    }

    private final class ItemRow {
        final LinearLayout root = ui.column();
        final LinearLayout main = ui.row();
        final TextView title = ui.text("", ui.bodySize(), INK, true);
        final TextView detail = ui.text("", ui.captionSize(), MUTED, false);
        final TextView icon = ui.icon(Icon.FOLDER, 22, ACCENT);
        final Typeface icons = icon.getTypeface();
        private Entry item;
        final TextView options = ui.iconButton(Icon.MORE, "", () -> menu.accept(item));
        final View line = ui.divider();

        ItemRow() {
            LinearLayout row = ui.row();
            row.setPadding(dp(8), 0, dp(8), 0);
            main.setPadding(dp(12), dp(11), dp(4), dp(11));
            main.setMinimumHeight(dp(70));
            main.setBackground(ui.ripple(SURFACE, 16, 0));
            main.setFocusable(true);
            main.setOnClickListener(v -> open.accept(item));
            main.setOnLongClickListener(v -> { menu.accept(item); return true; });
            main.addView(icon, dp(42), dp(42));
            LinearLayout labels = ui.column();
            // 同站点的链接以及相似的账号名经常只在结尾不同。
            title.setMaxLines(2);
            title.setEllipsize(TextUtils.TruncateAt.END);
            detail.setSingleLine();
            detail.setEllipsize(TextUtils.TruncateAt.MIDDLE);
            labels.addView(title);
            labels.addView(detail);
            detail.setPadding(0, dp(3), 0, 0);
            LayoutParams text = new LayoutParams(0, -2, 1);
            text.setMarginStart(dp(ui.compact() ? 10 : 14));
            main.addView(labels, text);
            row.addView(main, new LayoutParams(0, -2, 1));
            row.addView(options, dp(48), dp(54));
            root.addView(row);
            LayoutParams divider = new LayoutParams(-1, ui.dp(0.65f));
            divider.setMarginStart(dp(ui.compact() ? 72 : 76));
            divider.setMarginEnd(dp(18));
            root.addView(line, divider);
            root.setTag(this);
        }

        void bind(Entry value, boolean last) {
            item = value;
            boolean folder = item.kind().equals("folder");
            boolean login = item.kind().equals("login");
            String label = item.title().trim();
            // 账号标识只取本地标题首字符，浏览密码库时不向站点发送请求。
            if (login && !label.isEmpty() && Character.isLetterOrDigit(label.codePointAt(0))) {
                icon.setTypeface(Typeface.DEFAULT_BOLD);
                icon.setTextSize(ui.headingSize());
                icon.setText(new String(Character.toChars(Character.toUpperCase(label.codePointAt(0)))));
            } else {
                Icon glyph = folder ? Icon.FOLDER : login ? Icon.ACCOUNT : bookmarks ? Icon.WEBSITE : Icon.FILE;
                icon.setTypeface(icons);
                icon.setTextSize(22);
                icon.setText(new String(Character.toChars(glyph.code)));
            }
            icon.setBackground(ui.shape(folder || login ? TINT : 0xffedf1f8, login ? 21 : 13, 0));
            icon.setTextColor(folder || login ? ACCENT : 0xff466481);
            title.setText(item.title());
            String sub = folder ? "" : login && !item.username().isEmpty() ? item.username() : item.url();
            // 仅省略展示用的 HTTPS 前缀，非加密协议始终可见，点击、复制和读屏使用原值。
            detail.setText(sub.equals(item.url()) && sub.startsWith("https://") ? sub.substring(8) : sub);
            detail.setVisibility(sub.isEmpty() ? GONE : VISIBLE);
            String description = folder ? "文件夹，" + item.title() : item.title();
            main.setContentDescription(sub.isEmpty() ? description : description + "，" + sub);
            options.setContentDescription(item.title() + " · 更多操作");
            line.setVisibility(last ? INVISIBLE : VISIBLE);
        }
    }
}
