package org.gcsa.pbsync.android;

import android.text.Editable;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.widget.*;
import java.util.function.Consumer;
import static org.gcsa.pbsync.android.LibraryUi.*;

/** 单次解锁期间复用同一消息容器，按事件发生顺序追加，草稿和滚动位置随页签保留。 */
final class AssistantChatView {
    private final LibraryUi ui;
    private final LinearLayout root, thread, welcome;
    private final ScrollView scroll;
    private final TextView model, send;
    private final EditText draft;
    private final Consumer<String> submit;
    private boolean waiting;

    AssistantChatView(MainActivity owner, LibraryUi ui, Consumer<String> submit, Runnable settings, Runnable stop) {
        this.ui = ui;
        this.submit = submit;
        root = ui.column();
        root.setBackgroundColor(SURFACE);
        root.setPadding(ui.dp(16), 0, ui.dp(16), ui.dp(12));
        thread = ui.column();
        thread.setGravity(Gravity.CENTER_VERTICAL);
        scroll = new ScrollView(owner);
        scroll.setFillViewport(true);
        scroll.setVerticalScrollBarEnabled(false);
        // 键盘或多行草稿挤压消息区时，仅让原本位于末尾的对话跟随底部。
        scroll.addOnLayoutChangeListener((v, l, t, r, b, oldL, oldT, oldR, oldB) -> {
            int oldHeight = oldB - oldT;
            if (oldHeight > b - t && thread.getHeight() <= scroll.getScrollY() + oldHeight + ui.dp(12)) bottom();
        });
        scroll.addView(thread);
        root.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));

        welcome = ui.column();
        welcome.setGravity(Gravity.CENTER_HORIZONTAL);
        welcome.setPadding(0, ui.dp(14), 0, ui.dp(16));
        TextView mark = ui.text("✦", 38, ACCENT, false);
        mark.setGravity(Gravity.CENTER);
        mark.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        mark.setBackground(ui.shape(TINT, 24, 0));
        welcome.addView(mark, ui.dp(66), ui.dp(66));
        TextView heading = ui.text("有什么可以帮你？", 25, INK, true);
        heading.setGravity(Gravity.CENTER);
        heading.setPadding(0, ui.dp(18), 0, ui.dp(26));
        welcome.addView(heading);
        LinearLayout actions = ui.row();
        actions.addView(preset(Icon.SORT, "整理收藏", "帮我整理收藏夹，按主题分类。", ACCENT, 0xffeaf6f2));
        actions.addView(preset(Icon.FILE, "总结要点", "总结我收藏的文章，列出关键要点。", 0xff3c6595, 0xffedf3fb));
        welcome.addView(actions);
        LinearLayout more = ui.row();
        more.addView(preset(Icon.COMPARE, "对比观点", "对比我收藏的文章，找出相同与不同的观点。", 0xff725593, 0xfff4eff9));
        more.addView(preset(Icon.READING, "阅读顺序", "根据我的收藏推荐阅读顺序，并说明理由。", 0xff976027, 0xfffbf3e8));
        welcome.addView(more);
        thread.addView(welcome);

        LinearLayout composer = ui.column();
        composer.setBackground(ui.shape(CANVAS, 20, BORDER));
        composer.setPadding(ui.dp(10), ui.dp(3), ui.dp(6), ui.dp(5));
        draft = owner.input("输入消息…", "", false);
        draft.setSingleLine(false);
        draft.setInputType(android.text.InputType.TYPE_CLASS_TEXT | android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE);
        draft.setMaxLines(4);
        draft.setImeOptions(EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
        draft.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        draft.setBackground(null);
        draft.setPadding(ui.dp(5), ui.dp(8), ui.dp(6), ui.dp(4));
        draft.setOnFocusChangeListener((v, focused) ->
            composer.setBackground(ui.shape(CANVAS, 20, focused ? ACCENT : BORDER)));
        composer.addView(draft);
        LinearLayout controls = ui.row();
        model = ui.text("选择模型", 14, ACCENT, true);
        model.setSingleLine();
        model.setEllipsize(TextUtils.TruncateAt.END);
        model.setGravity(Gravity.CENTER_VERTICAL);
        model.setPadding(ui.dp(5), 0, ui.dp(8), 0);
        model.setBackground(ui.ripple(0, 12, 0));
        model.setOnClickListener(v -> settings.run());
        controls.addView(model, new LinearLayout.LayoutParams(0, ui.dp(48), 1));
        send = ui.iconButton(Icon.SEND, "发送", () -> {
            if (waiting) stop.run();
            else if (!draft.getText().toString().trim().isEmpty()) submit.accept(draft.getText().toString().trim());
        });
        controls.addView(send, ui.dp(48), ui.dp(48));
        draft.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence text, int start, int count, int after) {}
            public void onTextChanged(CharSequence text, int start, int before, int count) {}
            public void afterTextChanged(Editable text) { updateSend(); }
        });
        updateSend();
        composer.addView(controls);
        root.addView(composer);
    }

    /** 整块预设都是一个按钮。装饰图标不单独拦截点击，文字可随系统字号增高。 */
    private View preset(Icon icon, String title, String question, int color, int fill) {
        FrameLayout tile = new FrameLayout(root.getContext());
        Button action = ui.button(title, false, () -> submit.accept(question));
        action.setGravity(Gravity.START | Gravity.BOTTOM);
        action.setTextSize(16);
        action.setTextColor(INK);
        action.setPadding(ui.dp(16), ui.dp(48), ui.dp(12), ui.dp(14));
        action.setBackground(ui.ripple(fill, 18, 0));
        tile.addView(action, new FrameLayout.LayoutParams(-1, -2));
        FrameLayout.LayoutParams glyph = new FrameLayout.LayoutParams(ui.dp(26), ui.dp(30));
        glyph.setMarginStart(ui.dp(15));
        glyph.topMargin = ui.dp(11);
        tile.addView(ui.icon(icon, 23, color), glyph);
        LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(0, -2, 1);
        size.setMargins(ui.dp(5), ui.dp(5), ui.dp(5), ui.dp(5));
        tile.setLayoutParams(size);
        return tile;
    }

    private void updateSend() {
        boolean enabled = waiting || !draft.getText().toString().trim().isEmpty();
        if (send.isEnabled() == enabled) return;
        send.setEnabled(enabled);
        send.setTextColor(enabled ? SURFACE : MUTED);
        send.setBackground(ui.ripple(enabled ? ACCENT : BORDER, 24, 0));
    }

    View view() {
        if (root.getParent() instanceof ViewGroup previous) previous.removeView(root);
        return root;
    }

    void model(AssistantApi.Config config) {
        String title = config == null ? "选择模型" : AssistantApi.display(config.model());
        model.setText(title + "  ⌄");
        model.setContentDescription("切换模型，" + title);
    }

    void waiting(boolean value) {
        waiting = value;
        updateSend();
        send.setText(new String(Character.toChars((value ? Icon.STOP : Icon.SEND).code)));
        send.setContentDescription(value ? "停止" : "发送");
    }

    void user(String question, boolean submitted) {
        if (submitted && draft.getText().toString().trim().equals(question)) draft.setText("");
        if (draft.hasFocus()) {
            draft.getContext().getSystemService(android.view.inputmethod.InputMethodManager.class)
                .hideSoftInputFromWindow(draft.getWindowToken(), 0);
            draft.clearFocus();
        }
        thread.removeView(welcome);
        thread.setGravity(Gravity.TOP);
        TextView message = ui.text(question, 16, INK, false);
        message.setTextIsSelectable(true);
        message.setBackground(ui.shape(TINT, 16, 0));
        message.setPadding(ui.dp(14), ui.dp(10), ui.dp(14), ui.dp(10));
        LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(-2, -2);
        size.gravity = Gravity.END;
        size.setMargins(ui.dp(32), ui.dp(12), 0, ui.dp(12));
        thread.addView(message, size);
        bottom();
    }

    void reply(String text) {
        TextView message = ui.text(text, 16, INK, false);
        message.setLineSpacing(ui.dp(4), 1);
        message.setTextIsSelectable(true);
        message.setPadding(ui.dp(2), ui.dp(6), ui.dp(2), ui.dp(12));
        append(message);
    }

    /** 阅读和应用记录原位折叠，不把结果按钮插回阅读步骤。 */
    void details(String title, String body) {
        LinearLayout group = ui.column();
        TextView toggle = ui.text(title + "  ›", 14, MUTED, false);
        toggle.setGravity(Gravity.CENTER_VERTICAL);
        toggle.setMinHeight(ui.dp(44));
        TextView detail = ui.text(body, 14, MUTED, false);
        detail.setVisibility(View.GONE);
        detail.setLineSpacing(ui.dp(4), 1);
        toggle.setOnClickListener(v -> {
            boolean expand = detail.getVisibility() == View.GONE;
            toggle.setText(title + (expand ? "  ⌄" : "  ›"));
            detail.setVisibility(expand ? View.VISIBLE : View.GONE);
        });
        group.addView(toggle);
        group.addView(detail);
        append(group);
    }

    void append(View view) {
        boolean following = !scroll.canScrollVertically(1);
        thread.addView(view);
        if (following) bottom();
    }

    void remove(View view) { thread.removeView(view); }

    private void bottom() {
        scroll.post(() -> scroll.scrollTo(0, thread.getBottom()));
    }
}
