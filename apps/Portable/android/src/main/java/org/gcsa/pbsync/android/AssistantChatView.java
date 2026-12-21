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
        boolean compact = ui.compact();
        // 窄屏只降低基础字号，保留系统字体缩放与原有按钮热区。
        boolean narrow = ui.narrow();
        root.setPadding(ui.dp(16), 0, ui.dp(16), ui.dp(compact ? 8 : 12));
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
        FrameLayout messages = new FrameLayout(owner);
        messages.addView(scroll, new FrameLayout.LayoutParams(-1, -1));
        root.addView(messages, new LinearLayout.LayoutParams(-1, 0, 1));

        welcome = ui.column();
        welcome.setGravity(Gravity.CENTER_HORIZONTAL);
        welcome.setPadding(0, ui.dp(compact ? 6 : 14), 0, ui.dp(compact ? 8 : 16));
        if (!compact) {
            TextView mark = ui.text("✦", 32, ACCENT, false);
            mark.setGravity(Gravity.CENTER);
            mark.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
            welcome.addView(mark);
        }
        TextView heading = ui.text("有什么可以帮你？", narrow ? 16 : 19, INK, true);
        heading.setGravity(Gravity.CENTER);
        heading.setPadding(0, ui.dp(compact ? 4 : 8), 0, ui.dp(compact ? 12 : 16));
        welcome.addView(heading);
        LinearLayout actions = ui.row();
        actions.addView(preset(Icon.SORT, "整理收藏", "帮我整理收藏夹，按主题分类。", ACCENT, 0xffeaf6f2));
        actions.addView(new Space(owner), ui.dp(10), 0);
        actions.addView(preset(Icon.FILE, "总结要点", "总结我收藏的文章，列出关键要点。", 0xff3c6595, 0xffedf3fb));
        welcome.addView(actions);
        LinearLayout more = ui.row();
        more.addView(preset(Icon.COMPARE, "对比观点", "对比我收藏的文章，找出相同与不同的观点。", 0xff725593, 0xfff4eff9));
        more.addView(new Space(owner), ui.dp(10), 0);
        more.addView(preset(Icon.READING, "阅读顺序", "根据我的收藏推荐阅读顺序，并说明理由。", 0xff976027, 0xfffbf3e8));
        welcome.addView(more);
        thread.addView(welcome);

        // 仅离开底部较远时提供回到底部按钮，避免遮挡新消息和分类操作。
        TextView latest = ui.iconButton(Icon.MOVE_DOWN, "回到最新消息", this::bottom);
        latest.setBackground(ui.ripple(SURFACE, 24, BORDER));
        latest.setElevation(ui.dp(3));
        latest.setVisibility(View.GONE);
        FrameLayout.LayoutParams jump = new FrameLayout.LayoutParams(ui.dp(48), ui.dp(48), Gravity.END | Gravity.BOTTOM);
        jump.bottomMargin = ui.dp(10);
        jump.setMarginEnd(ui.dp(6));
        messages.addView(latest, jump);
        Runnable updateJump = () -> {
            int remaining = thread.getHeight() - scroll.getHeight() - scroll.getScrollY();
            latest.setVisibility(welcome.getParent() == null && remaining > ui.dp(96) ? View.VISIBLE : View.GONE);
        };
        scroll.setOnScrollChangeListener((v, x, y, oldX, oldY) -> updateJump.run());
        thread.addOnLayoutChangeListener((v, l, t, r, b, oldL, oldT, oldR, oldB) -> updateJump.run());

        LinearLayout composer = ui.column();
        composer.setBackground(ui.shape(CANVAS, 14, BORDER));
        composer.setPadding(ui.dp(10), ui.dp(3), ui.dp(6), ui.dp(5));
        draft = owner.input("输入消息…", "", false);
        draft.setSingleLine(false);
        draft.setInputType(android.text.InputType.TYPE_CLASS_TEXT | android.text.InputType.TYPE_TEXT_FLAG_MULTI_LINE);
        draft.setMaxLines(4);
        draft.setImeOptions(EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        draft.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO);
        draft.setBackground(null);
        draft.setPadding(ui.dp(5), ui.dp(8), ui.dp(6), ui.dp(4));
        draft.setOnFocusChangeListener((v, focused) ->
            composer.setBackground(ui.shape(CANVAS, 14, focused ? ACCENT : BORDER)));
        composer.addView(draft);
        LinearLayout controls = ui.row();
        model = ui.text("选择模型", ui.captionSize(), ACCENT, true);
        model.setSingleLine();
        model.setEllipsize(TextUtils.TruncateAt.END);
        model.setGravity(Gravity.CENTER_VERTICAL);
        model.setPadding(ui.dp(5), 0, ui.dp(8), 0);
        // 箭头按图标居中，文字超长时只截短名称，右侧发送按钮不被挤出。
        model.setCompoundDrawablesRelativeWithIntrinsicBounds(0, 0, R.drawable.model_chevron, 0);
        model.setCompoundDrawablePadding(ui.dp(5));
        model.setBackground(ui.ripple(0, 12, 0));
        model.setFocusable(true);
        model.setOnClickListener(v -> settings.run());
        FrameLayout modelSlot = new FrameLayout(owner);
        modelSlot.addView(model, new FrameLayout.LayoutParams(-2, -1, Gravity.START));
        controls.addView(modelSlot, new LinearLayout.LayoutParams(0, ui.dp(48), 1));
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
        boolean compact = ui.compact();
        action.setTextSize(ui.narrow() ? 13 : 14);
        action.setMinHeight(ui.dp(compact ? 78 : 86));
        action.setTextColor(INK);
        action.setSingleLine(false);
        action.setPadding(ui.dp(14), ui.dp(compact ? 39 : 48), ui.dp(10), ui.dp(compact ? 12 : 14));
        action.setBackground(ui.ripple(fill, 12, 0));
        tile.addView(action, new FrameLayout.LayoutParams(-1, -2));
        FrameLayout.LayoutParams glyph = new FrameLayout.LayoutParams(ui.dp(26), ui.dp(30));
        glyph.setMarginStart(ui.dp(15));
        glyph.topMargin = ui.dp(compact ? 6 : 11);
        tile.addView(ui.icon(icon, 21, color), glyph);
        LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(0, -2, 1);
        // 行内仅保留两列之间的间隔，外沿与下方输入框对齐。
        size.setMargins(0, ui.dp(5), 0, ui.dp(5));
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
        model.setText(title);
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
        TextView message = ui.text(question, ui.bodySize(), INK, false);
        message.setTextIsSelectable(true);
        message.setBackground(ui.shape(TINT, 12, 0));
        message.setPadding(ui.dp(14), ui.dp(10), ui.dp(14), ui.dp(10));
        LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(-2, -2);
        size.gravity = Gravity.END;
        size.setMargins(ui.dp(32), ui.dp(12), 0, ui.dp(12));
        thread.addView(message, size);
        bottom();
    }

    void reply(String text) {
        TextView message = ui.text(text, ui.bodySize(), INK, false);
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
        toggle.setMinHeight(ui.dp(48));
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
