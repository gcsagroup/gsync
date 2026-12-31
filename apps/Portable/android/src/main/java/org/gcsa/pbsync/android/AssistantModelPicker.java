package org.gcsa.pbsync.android;

import android.content.res.ColorStateList;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.InputMethodManager;
import android.widget.*;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.regex.Pattern;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

import static org.gcsa.pbsync.android.AssistantApi.*;
import static org.gcsa.pbsync.android.LibraryUi.*;

/** 两个入口共用的模型选择页。搜索框在列表外，只有列表参与纵向滚动，操作栏由弹窗固定。 */
final class AssistantModelPicker extends LinearLayout implements AutoCloseable {
    private final MainActivity owner;
    private final LibraryUi ui;
    private final Config source;
    private final AssistantApi api = new AssistantApi();
    private final ExecutorService queue = Executors.newSingleThreadExecutor();
    private final EditText query;
    private final TextView status, clear, retry;
    private final ProgressBar progress;
    private final ListView list;
    private final Rows rows = new Rows();
    private final List<Option> all = new ArrayList<>();
    private String selected;
    private boolean closed;

    /** 展示与提交分开。分隔符只影响搜索，不能据此猜测服务端的真实 ID。 */
    record Option(String id, String label, String searchable) {
        private static final Pattern SEPARATORS = Pattern.compile("[\\s:_-]+");

        Option(String id) {
            this(id, display(id), searchKey(id));
        }

        // 显示名将 ID 中的分隔符改为空格或连字符。只索引一次，避免匹配到 ID 和标签的拼接边界。
        static String searchKey(String value) {
            return SEPARATORS.matcher(value.toLowerCase(Locale.ROOT)).replaceAll(" ").trim();
        }

        static List<Option> filter(List<Option> options, String query) {
            String term = searchKey(query);
            if (term.isEmpty()) return options;
            List<Option> matches = new ArrayList<>();
            for (Option option : options) if (option.searchable.contains(term)) matches.add(option);
            return matches;
        }

        /** 原始 ID 精确匹配优先。标签重名或只输入搜索片段时必须点选，无匹配时才允许自定义。 */
        static String resolve(List<Option> matches, String query) {
            String typed = query.trim();
            if (typed.isEmpty()) return "";
            for (Option option : matches) if (option.id.equals(typed)) return typed;
            if (matches.size() == 1 && matches.get(0).label.equalsIgnoreCase(typed))
                return matches.get(0).id;
            return matches.isEmpty() ? typed : "";
        }
    }

    AssistantModelPicker(MainActivity owner, LibraryUi ui, Config source) {
        super(owner);
        this.owner = owner;
        this.ui = ui;
        this.source = source;
        selected = source.model();
        setOrientation(VERTICAL);
        setPadding(ui.dp(20), ui.dp(4), ui.dp(20), 0);
        setFocusableInTouchMode(true);
        LinearLayout bar = ui.row();
        bar.setBackground(ui.shape(CANVAS, 14, BORDER));
        bar.addView(ui.icon(Icon.SEARCH, MUTED), ui.dp(42), ui.dp(50));
        query = owner.input("搜索或输入模型名称", "", false);
        query.setBackground(null);
        query.setPadding(0, 0, 0, 0);
        query.setImeOptions(android.view.inputmethod.EditorInfo.IME_ACTION_SEARCH |
            android.view.inputmethod.EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        query.setOnEditorActionListener((v, action, event) -> {
            if (action != android.view.inputmethod.EditorInfo.IME_ACTION_SEARCH) return false;
            // 键盘上的搜索只收键盘，避免把部分关键词提交成模型 ID。
            hideKeyboard();
            return true;
        });
        bar.addView(query, new LayoutParams(0, -2, 1));
        clear = ui.iconButton(Icon.CLOSE, "清除模型搜索", () -> query.setText(""));
        clear.setVisibility(GONE);
        bar.addView(clear, ui.dp(48), ui.dp(48));
        progress = new ProgressBar(owner);
        progress.setIndeterminateTintList(ColorStateList.valueOf(ACCENT));
        progress.setContentDescription("正在获取模型");
        progress.setVisibility(GONE);
        LayoutParams size = new LayoutParams(ui.dp(20), ui.dp(20));
        size.setMarginEnd(ui.dp(14));
        bar.addView(progress, size);
        retry = ui.iconButton(Icon.RELOAD, "重新获取模型", this::load);
        retry.setVisibility(GONE);
        bar.addView(retry, ui.dp(48), ui.dp(48));
        addView(bar);
        status = ui.text("", 14, MUTED, false);
        status.setPadding(ui.dp(4), ui.dp(10), 0, 0);
        status.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        status.setVisibility(GONE);
        addView(status);
        list = new ListView(owner);
        list.setContentDescription("可选模型");
        list.setDivider(new android.graphics.drawable.ColorDrawable(BORDER));
        list.setDividerHeight(Math.max(1, ui.dp(0.5f)));
        list.setAdapter(rows);
        ui.dismissOnDrag(list, query);
        // 由窗口分配剩余高度，软键盘出现时缩短列表，不挤出搜索框和底部按钮。
        addView(list, new LayoutParams(-1, ui.dp(320), 1));
        list.setOnItemClickListener((parent, view, position, id) -> {
            selected = rows.getItem(position).id();
            hideKeyboard();
            rows.notifyDataSetChanged();
            feedback("");
        });
        query.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}
            public void onTextChanged(CharSequence s, int start, int before, int count) {}
            public void afterTextChanged(Editable text) {
                selected = text.length() == 0 ? source.model() : "";
                clear.setVisibility(text.length() == 0 ? GONE : VISIBLE);
                filter();
            }
        });
        // 已保存的自定义模型可能不在服务端列表中，始终允许继续选用。
        if (!selected.isEmpty()) all.add(new Option(selected));
        filter();
        if (source.canListModels()) load();
    }

    private void hideKeyboard() {
        owner.getSystemService(InputMethodManager.class).hideSoftInputFromWindow(query.getWindowToken(), 0);
        query.clearFocus();
    }

    /** 搜索词不覆盖已经点选的模型。手填完整 ID 时按原文提交，绝不把格式化名称发给服务。 */
    String choice() {
        if (!selected.isEmpty()) return selected;
        // 首次加载中还不能确定输入的是新 ID 还是已有模型的搜索片段。
        if (progress.getVisibility() == VISIBLE) return "";
        return Option.resolve(rows.matches, query.getText().toString());
    }

    void feedback(String text) {
        status.setText(text);
        status.setVisibility(text.isEmpty() ? GONE : VISIBLE);
    }

    private void filter() {
        rows.matches = Option.filter(all, query.getText().toString());
        rows.notifyDataSetChanged();
        if (list.getFirstVisiblePosition() != 0 || (list.getChildCount() > 0 && list.getChildAt(0).getTop() < 0)) list.setSelection(0);
        // 搜索无匹配时保持窗口高度，避免用户连续输入时面板上下跳动。
        list.setVisibility(all.isEmpty() && progress.getVisibility() != VISIBLE ? GONE : VISIBLE);
        // 请求完成后重新计算提示，避免还在显示加载期间的“手动输入”。
        feedback(!all.isEmpty() && rows.matches.isEmpty() && progress.getVisibility() != VISIBLE
            ? "可以直接使用输入的模型名称" : "");
    }

    private void load() {
        retry.setVisibility(GONE);
        feedback("");
        progress.setVisibility(VISIBLE);
        list.setVisibility(VISIBLE);
        queue.execute(() -> {
            try {
                List<Option> result = new ArrayList<>();
                for (String id : api.models(source)) {
                    if (!id.equals(source.model())) result.add(new Option(id));
                }
                owner.runOnUiThread(() -> {
                    if (closed) return;
                    progress.setVisibility(GONE);
                    // 手动刷新替换服务器结果，保留当前模型在首行和输入框内的筛选词。
                    all.clear();
                    if (!source.model().isEmpty()) all.add(new Option(source.model()));
                    all.addAll(result);
                    if (all.stream().noneMatch(option -> option.id().equals(selected))) selected = "";
                    retry.setVisibility(VISIBLE);
                    filter();
                    if (all.isEmpty() && query.length() == 0) {
                        feedback("暂无可选模型，请手动输入");
                    }
                });
            } catch (Exception error) {
                owner.runOnUiThread(() -> {
                    if (closed) return;
                    progress.setVisibility(GONE);
                    filter();
                    retry.setVisibility(VISIBLE);
                    if (query.length() == 0) feedback("未能加载列表，可以手动输入模型名称");
                });
            }
        });
    }

    /** 返回设置、取消或锁定时终止请求，迟到的响应不能写入下次选择。 */
    @Override public void close() {
        closed = true;
        api.cancel();
        queue.shutdownNow();
    }

    private final class Rows extends BaseAdapter {
        List<Option> matches = java.util.Collections.emptyList();
        @Override public int getCount() { return matches.size(); }
        @Override public Option getItem(int index) { return matches.get(index); }
        @Override public long getItemId(int index) { return index; }

        @Override public View getView(int index, View recycled, ViewGroup parent) {
            Row row = recycled instanceof Row ? (Row)recycled : new Row();
            Option item = getItem(index);
            boolean chosen = selected.equals(item.id());
            row.title.setText(item.label());
            row.title.setTextColor(chosen ? ACCENT : INK);
            row.code.setText(item.id());
            row.code.setVisibility(item.label().equals(item.id()) ? GONE : VISIBLE);
            row.check.setVisibility(chosen ? VISIBLE : INVISIBLE);
            row.setActivated(chosen);
            row.setContentDescription(item.label() + "，" + item.id() + (chosen ? "，已选中" : ""));
            return row;
        }
    }

    /** 名称和原始 ID 分行，避免同名模型混淆，长版本号允许自然换行。 */
    private final class Row extends LinearLayout {
        final TextView title = ui.text("", ui.bodySize(), INK, true);
        final TextView code = ui.text("", ui.captionSize(), MUTED, false);
        final TextView check = ui.text("✓", 19, ACCENT, true);
        Row() {
            super(AssistantModelPicker.this.owner);
            setGravity(Gravity.CENTER_VERTICAL);
            setMinimumHeight(ui.dp(64));
            setPadding(ui.dp(6), ui.dp(10), ui.dp(6), ui.dp(10));
            LinearLayout labels = ui.column();
            labels.addView(title);
            labels.addView(code);
            addView(labels, new LayoutParams(0, -2, 1));
            check.setGravity(Gravity.CENTER);
            addView(check, ui.dp(32), -2);
        }
    }
}
