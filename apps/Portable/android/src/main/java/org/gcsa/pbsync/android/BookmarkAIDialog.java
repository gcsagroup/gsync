package org.gcsa.pbsync.android;

import android.app.AlertDialog;
import android.text.InputType;
import android.view.WindowManager;
import android.widget.*;
import java.io.IOException;
import java.util.*;
import java.util.concurrent.*;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.BookmarkAIStore;
import org.gcsa.pbsync.SpaceSession.*;
import org.json.*;

final class BookmarkAIDialog {
    private static String rootName(BookmarkAIStore session) {
        return session instanceof SpaceSession ? "收藏夹栏" : "根目录";
    }
    private final BookmarkActivity owner;
    private AlertDialog dialog;
    private AlertDialog rootDialog;
    private BookmarkAI engine;
    private ExecutorService executor;
    private volatile int generation;
    BookmarkAIDialog(BookmarkActivity owner) {
        this.owner = owner;
    }

    void close() {
        generation++;
        if (engine != null)
            engine.close();
        if (executor != null)
            executor.shutdownNow();
        if (dialog != null)
            dialog.dismiss();
        if (rootDialog != null)
            rootDialog.dismiss();
        rootDialog = null;
        dialog = null;
        engine = null;
        executor = null;
    }
    private AlertDialog show(AlertDialog.Builder builder) {
        if (dialog != null)
            dialog.dismiss();
        dialog = builder.create();
        rootDialog = dialog;
        dialog.getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        dialog.setOnCancelListener(d -> close());
        dialog.show();
        return dialog;
    }
    private void toast(String message) {
        Toast.makeText(owner, message, Toast.LENGTH_LONG).show();
    }
    private LinearLayout column() {
        LinearLayout box = new LinearLayout(owner);
        box.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (16 * owner.getResources().getDisplayMetrics().density);
        box.setPadding(pad, pad / 2, pad, pad / 2);
        return box;
    }
    private ScrollView scroll(LinearLayout box) {
        ScrollView view = new ScrollView(owner);
        view.addView(box);
        return view;
    }
    private TextView text(LinearLayout box, String value) {
        TextView label = new TextView(owner);
        label.setText(value);
        label.setTextSize(16);
        label.setTextIsSelectable(true);
        box.addView(label);
        return label;
    }
    private EditText input(LinearLayout box, String hint, String value, boolean secret) {
        EditText edit = new EditText(owner);
        edit.setSingleLine(true);
        edit.setHint(hint);
        edit.setInputType(InputType.TYPE_CLASS_TEXT
            | (secret ? InputType.TYPE_TEXT_VARIATION_PASSWORD : InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS));
        edit.setImportantForAutofill(android.view.View.IMPORTANT_FOR_AUTOFILL_NO);
        edit.setText(value);
        box.addView(edit);
        return edit;
    }
    private void configureWith(AISettings previous, Runnable done) {
        LinearLayout box = column();
        text(box, "AI 服务与密钥分别加密保存在本机。");
        text(box, "API 兼容格式");
        Spinner providers = new Spinner(owner);
        providers.setContentDescription("API 兼容格式");
        ArrayAdapter<AIProvider> options = new ArrayAdapter<>(owner,
            android.R.layout.simple_spinner_item, AIProvider.FORMATS);
        options.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        providers.setAdapter(options);
        providers.setSelection(Arrays.asList(AIProvider.FORMATS).indexOf(previous.provider()));
        box.addView(providers);
        EditText endpoint = input(box, "服务地址或版本前缀", previous.endpoint(), false);
        EditText token = input(box, "API 密钥（本机服务可留空）", previous.token(), true);
        EditText model = input(box, "模型 ID，可手动填写", previous.model(), false);
        Button load = new Button(owner);
        load.setText("加载模型列表");
        box.addView(load);
        TextView feedback = text(box, "");
        class Form {
            AIProvider provider = previous.provider();
            BookmarkAI lookup;

            AISettings draft() {
                return new AISettings(provider, endpoint.getText().toString().trim(),
                    model.getText().toString().trim(), token.getText().toString().trim());
            }
            void stopLookup() {
                if (lookup != null) lookup.close();
                lookup = null;
                load.setEnabled(true);
                feedback.setText("");
            }
            void switchTo(AIProvider selected) {
                if (selected == provider) return;
                stopLookup();
                provider = selected;
                AISettings target;
                try { target = AISettings.load(owner, selected); }
                catch (Exception e) { target = AISettings.empty(selected); }
                endpoint.setText(target.endpoint());
                token.setText(target.token());
                model.setText(target.model());
            }
        }
        Form fields = new Form();
        endpoint.addTextChangedListener(new android.text.TextWatcher() {
            public void beforeTextChanged(CharSequence t, int start, int count, int after) {}
            public void onTextChanged(CharSequence t, int start, int before, int after) {
                token.getText().clear();
                fields.stopLookup();
            }
            public void afterTextChanged(android.text.Editable e) {}
        });
        providers.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            public void onNothingSelected(AdapterView<?> parent) {}
            public void onItemSelected(AdapterView<?> parent, android.view.View view, int position, long id) {
                fields.switchTo(AIProvider.FORMATS[position]);
            }
        });
        AlertDialog form = show(new AlertDialog.Builder(owner)
                .setTitle("AI 服务设置")
                .setView(scroll(box))
                .setNegativeButton("取消", (d, w) -> close())
                .setPositiveButton("保存", null));
        form.setOnDismissListener(d -> fields.stopLookup());
        load.setOnClickListener(v -> {
            AISettings draft = fields.draft();
            try { draft.checkedURL(false); }
            catch (Exception e) { feedback.setText(e.getMessage()); return; }
            BookmarkAI query = new BookmarkAI(draft);
            fields.lookup = query;
            load.setEnabled(false);
            feedback.setText("正在加载模型…");
            new Thread(() -> {
                try {
                    List<String> names = query.listModels();
                    owner.runOnUiThread(() -> {
                        if (fields.lookup != query || !form.isShowing()) return;
                        fields.stopLookup();
                        if (!fields.draft().token().equals(draft.token())) return;
                        if (names.isEmpty()) { feedback.setText("没有可用模型，可以手动填写模型 ID。"); return; }
                        child(new AlertDialog.Builder(owner).setTitle("选择模型")
                                .setItems(names.toArray(new String[0]), (d, i) -> model.setText(names.get(i)))
                                .setNegativeButton("取消", null), form);
                    });
                } catch (Exception e) {
                    owner.runOnUiThread(() -> {
                        if (fields.lookup != query || !form.isShowing()) return;
                        fields.stopLookup();
                        feedback.setText(reason(e) + "。可以手动填写模型 ID。");
                    });
                }
            }, "PBsync-AI-models").start();
        });
        form.getButton(-1).setOnClickListener(v -> {
            try {
                fields.draft().store(owner);
                token.getText().clear();
                form.dismiss();
                if (done != null)
                    done.run();
            } catch (Exception e) {
                toast(e instanceof IOException ? e.getMessage() : "无法保存本机 AI 设置");
            }
        });
    }
    void configure(Runnable done) {
        AISettings previous;
        try {
            previous = AISettings.load(owner);
        } catch (Exception e) {
            previous = AISettings.empty(AIProvider.OPENAI);
            toast("原配置无法解密，请重新输入");
        }
        configureWith(previous, done);
    }
    void start(BookmarkAIStore session, AIInput selection) {
        close();
        if (selection.items().isEmpty()) {
            toast("此范围没有收藏");
            return;
        }
        AISettings settings;
        try {
            settings = AISettings.load(owner);
        } catch (Exception e) {
            configure(() -> start(session, selection));
            return;
        }
        if (settings.endpoint().isEmpty() || settings.model().isEmpty()) {
            configure(() -> start(session, selection));
            return;
        }
        show(new AlertDialog.Builder(owner)
                .setTitle("AI 分类与总结")
                .setMessage("共 " + selection.items().size()
                    + " 项。读取完整正文后，将分段内容与候选目录名发送至 " + settings.endpoint()
                    + "，并在加密收藏夹中保存摘要或待补读原因。目录移动需要你另行确认。")
                .setNegativeButton("取消", (d, w) -> close())
                .setNeutralButton("服务设置", (d, w) -> configure(() -> start(session, selection)))
                .setPositiveButton("开始阅读全文", (d, w) -> run(session, selection, settings)));
    }
    private static String reason(Exception e) {
        if (e instanceof java.nio.charset.CharacterCodingException)
            return "无法完整解码网页正文";
        if (e instanceof java.io.InterruptedIOException)
            return "读取或模型请求超时";
        if (e instanceof org.json.JSONException)
            return "模型响应缺失或格式无效";
        if ((e.getClass() == IOException.class || e instanceof BookmarkAI.ModelStatus) && e.getMessage() != null)
            return e.getMessage();
        return "网页或模型服务暂时无法读取";
    }
    static String summary(JSONObject info) {
        if (!SpaceSession.verifiedBookmarkAI(info))
            return "待补读 · " + info.optString("reason", "请重新阅读全文并核对原文");
        StringBuilder title = new StringBuilder("AI 总结\n").append(info.optString("summary"));
        appendQuotes(title, info.optJSONArray("summaryQuotes"));
        JSONArray points = info.optJSONArray("points"), pointQuotes = info.optJSONArray("pointQuotes");
        for (int i = 0; i < points.length(); i++) {
            title.append("\n• ").append(points.optString(i));
            appendQuotes(title, pointQuotes.optJSONArray(i));
        }
        return title.toString();
    }
    private static void appendQuotes(StringBuilder out, JSONArray quotes) {
        for (int i = 0; i < quotes.length(); i++)
            out.append("\n原文 · 「").append(quotes.optString(i)).append("」");
    }
    private void report(int token, BookmarkAIStore session, String message) {
        owner.runOnUiThread(() -> {
            if (token == generation && owner.activeSpace(session))
                dialog.setMessage(message);
        });
    }
    private void run(BookmarkAIStore session, AIInput selection, AISettings settings) {
        if (!owner.activeSpace(session))
            return;
        int token = generation;
        BookmarkAI task = new BookmarkAI(settings);
        engine = task;
        executor = Executors.newSingleThreadExecutor();
        show(new AlertDialog.Builder(owner)
                .setTitle("正在阅读全文")
                .setMessage("准备读取…")
                .setNegativeButton("取消", (d, w) -> close()));
        executor.execute(() -> {
            List<AIItem> items = selection.items();
            List<BookmarkAI.Draft> drafts = new ArrayList<>();
            List<AIChange> saves = new ArrayList<>();
            try {
                for (int i = 0; i < items.size(); i++) {
                    AIItem item = items.get(i);
                    String prefix = (i + 1) + " / " + items.size() + " · " + item.title() + "\n";
                    task.check();
                    report(token, session, prefix + "获取完整页面…");
                    BookmarkAI.Draft draft;
                    try {
                        draft = task.analyze(
                            item, selection.folders(), stage -> report(token, session, prefix + stage));
                    } catch (Exception e) {
                        task.check();
                        JSONObject info = new JSONObject()
                                              .put("status", "pending")
                                              .put("reason", reason(e))
                                              .put("urls", new JSONArray(item.urls()));
                        draft = new BookmarkAI.Draft(info, null, "", "");
                    }
                    drafts.add(draft);
                    saves.add(new AIChange(item, draft.info().toString(), null, ""));
                }
                task.check();
                Map<String, String> revisions = session.applyAI(saves, task::cancelled);
                List<AIItem> current = new ArrayList<>();
                for (AIItem item : items)
                    current.add(new AIItem(
                        item.id(), revisions.get(item.id()), item.title(), item.parent(), item.urls()));
                owner.runOnUiThread(() -> {
                    if (token != generation || !owner.activeSpace(session))
                        return;
                    owner.aiSaved();
                    preview(session, current, selection.folders(), drafts, task);
                });
            } catch (Exception e) {
                failure(token, session, e);
            }
        });
    }
    private void failure(int token, BookmarkAIStore session, Exception e) {
        owner.runOnUiThread(() -> {
            if (token != generation || !owner.activeSpace(session))
                return;
            show(new AlertDialog.Builder(owner)
                    .setTitle("处理未完成")
                    .setMessage(reason(e))
                    .setPositiveButton("关闭", (d, w) -> close()));
        });
    }

    private static final class Choice {
        String folder, name;
        Choice(String folder, String name) {
            this.folder = folder;
            this.name = name;
        }
    }
    private void preview(BookmarkAIStore session, List<AIItem> items, List<AIFolder> folders,
        List<BookmarkAI.Draft> drafts, BookmarkAI task) {
        int token = generation;
        List<Choice> choices = new ArrayList<>();
        LinearLayout box = column();
        int complete = 0;
        for (int i = 0; i < items.size(); i++) {
            AIItem item = items.get(i);
            BookmarkAI.Draft draft = drafts.get(i);
            Choice choice = new Choice(draft.target(), draft.name());
            choices.add(choice);
            text(box, item.title() + "\n" + summary(draft.info()));
            if (!SpaceSession.verifiedBookmarkAI(draft.info()))
                continue;
            complete++;
            text(box, "分类依据 · " + draft.reason());
            Button button = new Button(owner);
            box.addView(button);
            Runnable rename = () -> {
                String label = "保留原目录";
                if (!choice.name.isEmpty())
                    label = "新建文件夹 · " + choice.name;
                else if ("".equals(choice.folder))
                    label = rootName(session);
                else
                    for (AIFolder dir : folders)
                        if (dir.id().equals(choice.folder)) {
                            label = dir.name();
                            break;
                        }
                button.setText("目标 · " + label);
            };
            rename.run();
            button.setOnClickListener(v -> selectTarget(session, folders, choice, rename));
        }
        AlertDialog.Builder b = new AlertDialog.Builder(owner)
                                    .setTitle("分类预览 · 已读 " + complete + " / " + items.size())
                                    .setView(scroll(box))
                                    .setNegativeButton("关闭", (d, w) -> close());
        if (complete > 0)
            b.setPositiveButton("确认移动", null);
        if (items.size() > 1 && complete > 0)
            b.setNeutralButton("多篇归纳", null);
        AlertDialog page = show(b);
        if (items.size() > 1 && complete > 0)
            page.getButton(-3).setOnClickListener(v -> {
                page.getButton(-3).setEnabled(false);
                executor.execute(() -> {
                    try {
                        BookmarkAI.Overview result = task.overview(items, drafts);
                        owner.runOnUiThread(() -> {
                            if (token != generation || !owner.activeSpace(session))
                                return;
                            page.getButton(-3).setEnabled(true);
                            LinearLayout content = column();
                            TextView body = text(content, "");
                            android.text.SpannableString value =
                                new android.text.SpannableString(result.text());
                            for (BookmarkAI.Source source : result.sources()) {
                                value.setSpan(new android.text.style.ClickableSpan() {
                                    @Override
                                    public void onClick(android.view.View view) {
                                        if (token == generation && owner.activeSpace(session)) {
                                            close();
                                            owner.openAIItem(source.id());
                                        }
                                    }
                                }, source.start(), source.end(), android.text.Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                            }
                            body.setText(value);
                            body.setMovementMethod(android.text.method.LinkMovementMethod.getInstance());
                            child(new AlertDialog.Builder(owner)
                                      .setTitle("多篇归纳")
                                      .setView(scroll(content))
                                      .setPositiveButton("返回", null),
                                page);
                        });
                    } catch (Exception e) {
                        owner.runOnUiThread(() -> {
                            if (token == generation && owner.activeSpace(session)) {
                                page.getButton(-3).setEnabled(true);
                                toast(reason(e));
                            }
                        });
                    }
                });
            });
        if (complete > 0)
            page.getButton(-1).setOnClickListener(v -> {
                List<AIChange> moves = new ArrayList<>();
                for (int i = 0; i < items.size(); i++) {
                    Choice choice = choices.get(i);
                    AIItem item = items.get(i);
                    if (!SpaceSession.verifiedBookmarkAI(drafts.get(i).info())) continue;
                    if (choice.name.isEmpty()
                        && (choice.folder == null || Objects.equals(item.parent(), choice.folder)))
                        continue;
                    AIFolder target = "".equals(choice.folder) ? new AIFolder("", rootName(session)) : null;
                    for (AIFolder f : folders) if (f.id().equals(choice.folder)) { target = f; break; }
                    moves.add(new AIChange(item, drafts.get(i).info().toString(), target, choice.name));
                }
                if (moves.isEmpty()) {
                    toast("已保留原目录");
                    close();
                    return;
                }
                page.getButton(-1).setEnabled(false);
                executor.execute(() -> {
                    try {
                        task.check();
                        session.applyAI(moves, task::cancelled);
                        owner.runOnUiThread(() -> {
                            if (token == generation && owner.activeSpace(session)) {
                                toast("已移动 " + moves.size() + " 项");
                                close();
                                owner.aiSaved();
                            }
                        });
                    } catch (Exception e) {
                        failure(token, session, e);
                    }
                });
            });
    }
    private void child(AlertDialog.Builder builder, AlertDialog parent) {
        AlertDialog nested = builder.create();
        nested.getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        int token = generation;
        nested.setOnDismissListener(d -> {
            if (token == generation && dialog == nested)
                dialog = parent;
        });
        dialog = nested;
        nested.show();
    }
    private void selectTarget(BookmarkAIStore session, List<AIFolder> folders, Choice choice, Runnable update) {
        List<String> names = new ArrayList<>(Arrays.asList("保留原目录", rootName(session), "新建文件夹…"));
        for (AIFolder f : folders) names.add(f.name());
        AlertDialog page = dialog;
        child(new AlertDialog.Builder(owner)
                  .setTitle("选择目标目录")
                  .setItems(names.toArray(new String[0]),
                      (d, i) -> {
                          if (i == 2) {
                              LinearLayout box = column();
                              EditText name = input(box, "目录名", choice.name, false);
                              child(new AlertDialog.Builder(owner)
                                        .setTitle("新建文件夹")
                                        .setView(box)
                                        .setNegativeButton("取消", null)
                                        .setPositiveButton("使用",
                                            (p, w) -> {
                                                String value = name.getText().toString().trim();
                                                if (value.isEmpty() || value.contains("/")
                                                    || value.contains("\n") || value.length() > 180) {
                                                    toast("请输入有效目录名");
                                                    return;
                                                }
                                                choice.folder = null;
                                                choice.name = value;
                                                update.run();
                                            }),
                                  page);
                              return;
                          }
                          choice.name = "";
                          choice.folder = i == 0 ? null : i == 1 ? "" : folders.get(i - 3).id();
                          update.run();
                      })
                  .setNegativeButton("取消", null),
            page);
    }
}
