package org.gcsa.pbsync.android;

import android.text.TextUtils;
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
        scroll.addView(thread);
        root.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));

        welcome = ui.column();
        welcome.setGravity(Gravity.CENTER_HORIZONTAL);
        TextView mark = ui.text("✦", 30, ACCENT, false);
        mark.setGravity(Gravity.CENTER);
        mark.setBackground(ui.shape(TINT, 18, 0));
        welcome.addView(mark, ui.dp(56), ui.dp(56));
        TextView heading = ui.text("有什么可以帮你？", 21, INK, true);
        heading.setGravity(Gravity.CENTER);
        heading.setPadding(0, ui.dp(14), 0, ui.dp(22));
        welcome.addView(heading);
        LinearLayout actions = ui.row();
        actions.setGravity(Gravity.CENTER);
        actions.addView(preset("整理收藏", "帮我整理收藏夹，按主题分类。"));
        actions.addView(preset("总结要点", "总结我收藏的文章，列出关键要点。"));
        welcome.addView(actions);
        LinearLayout more = ui.row();
        more.setGravity(Gravity.CENTER);
        more.addView(preset("对比观点", "对比我收藏的文章，找出相同与不同的观点。"));
        more.addView(preset("阅读顺序", "根据我的收藏推荐阅读顺序，并说明理由。"));
        welcome.addView(more);
        thread.addView(welcome);

        LinearLayout composer = ui.column();
        composer.setBackground(ui.shape(CANVAS, 20, BORDER));
        composer.setPadding(ui.dp(10), ui.dp(3), ui.dp(6), ui.dp(5));
        draft = owner.input("输入消息…", "", false);
        draft.setSingleLine(false);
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
        send.setTextColor(SURFACE);
        send.setBackground(ui.ripple(ACCENT, 24, 0));
        controls.addView(send, ui.dp(46), ui.dp(46));
        composer.addView(controls);
        root.addView(composer);
    }

    private View preset(String title, String question) {
        Button action = ui.button(title, false, () -> submit.accept(question));
        LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(-2, -2);
        size.setMargins(ui.dp(4), ui.dp(4), ui.dp(4), ui.dp(4));
        action.setLayoutParams(size);
        return action;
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
        send.setText(new String(Character.toChars((value ? Icon.STOP : Icon.SEND).code)));
        send.setContentDescription(value ? "停止" : "发送");
    }

    void user(String question, boolean submitted) {
        if (submitted && draft.getText().toString().trim().equals(question)) draft.setText("");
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
        thread.addView(view);
        bottom();
    }

    void remove(View view) { thread.removeView(view); }

    private void bottom() { scroll.post(() -> scroll.scrollTo(0, thread.getBottom())); }
}
