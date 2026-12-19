package org.gcsa.pbsync.android;

import android.view.View;
import android.widget.Button;
import android.widget.TextView;
import android.widget.Toast;
import org.gcsa.pbsync.SpaceSession;
import java.util.*;
import java.util.concurrent.*;
import static org.gcsa.pbsync.android.AssistantApi.*;
import static org.gcsa.pbsync.android.AssistantBooks.*;
import static org.gcsa.pbsync.android.AssistantReader.Page;
import static org.gcsa.pbsync.android.LibraryUi.*;

/** 一次解锁对应一个对话。仅索引快照和确认写入使用保险库串行队列，网络等待不占用其他页签。 */
final class AssistantPage implements AutoCloseable {
    private final MainActivity owner;
    private final LibraryUi ui;
    private final SpaceSession session;
    private final AssistantChatView chat;
    private final AssistantStore store;
    private final AssistantApi api = new AssistantApi();
    private final AssistantReader reader;
    private final ExecutorService network = Executors.newSingleThreadExecutor();
    private final List<Message> history = new ArrayList<>();
    private Config config;
    private View selector;
    private TextView progress;
    private Future<?> job;
    private int sequence;
    private boolean loading = true;
    private boolean closed;
    private record Analysis(long generation, String question, List<Item> items, List<Page> pages, Answer answer) {}
    private Analysis last;

    AssistantPage(MainActivity owner, LibraryUi ui, SpaceSession session, String location, String identity) {
        this(owner, ui, session, new AssistantStore(owner, location, identity), new AssistantReader());
    }

    AssistantPage(MainActivity owner, LibraryUi ui, SpaceSession session, AssistantStore store, AssistantReader reader) {
        this.owner = owner;
        this.ui = ui;
        this.session = session;
        this.store = store;
        this.reader = reader;
        chat = new AssistantChatView(owner, ui, this::submit, () -> configure(true, null), this::stop);
        network.execute(() -> {
            try {
                Config saved = store.load();
                owner.runOnUiThread(() -> {
                    if (closed) return;
                    config = saved;
                    loading = false;
                    chat.model(saved);
                });
            } catch (Exception error) {
                owner.runOnUiThread(() -> {
                    if (closed) return;
                    loading = false;
                    toast("无法读取模型设置，请重新配置");
                });
            }
        });
    }

    View view() { return chat.view(); }
    void settings() { configure(false, null); }

    private void configure(boolean switchOnly, String pending) {
        if (loading || job != null) { toast("请稍后再切换模型"); return; }
        new AssistantSettings(owner, ui).show(config, switchOnly && config != null, store, result -> {
            if (closed) return;
            if (!result.equals(config)) {
                // 服务切换时保留屏幕上的消息，但不把旧对话和授权过的收藏转交给新服务。
                history.clear();
                last = null;
                clearSelector();
            }
            config = result;
            chat.model(config);
            if (pending != null) submit(pending);
        });
    }

    private void submit(String question) {
        if (loading || job != null) { toast("请稍后再发送"); return; }
        if (question.length() > 8000) { toast("请缩短消息"); return; }
        if (config == null) { configure(false, question); return; }
        clearSelector();
        chat.user(question, true);
        if (requested(question)) {
            loading = true;
            if (!owner.work(() -> new AssistantBooks(session), books -> {
                loading = false;
                choose(question, books);
            }, false, error -> {
                loading = false;
                chat.reply("无法取得收藏，请刷新后重试。");
            })) {
                loading = false;
                chat.reply("保险库正忙，请稍后重试。");
            }
            return;
        }
        List<Message> messages = new ArrayList<>(history);
        messages.add(new Message(true, question));
        Config model = config;
        start("正在思考…", token -> {
            String reply = api.chat(model, messages);
            complete(token, () -> respond(question, reply));
        });
    }

    private void choose(String question, AssistantBooks books) {
        if (books.items.isEmpty()) { chat.reply("收藏夹中还没有可阅读的网址。"); return; }
        chat.reply("要阅读哪些收藏？");
        okhttp3.HttpUrl endpoint = okhttp3.HttpUrl.get(config.address());
        String destination = endpoint.host() + (endpoint.port() == 443 ? "" : ":" + endpoint.port());
        AssistantSelection selection = new AssistantSelection(owner, ui, books, question, destination, selected -> {
            clearSelector();
            chat.user("阅读 " + selected.size() + " 篇", false);
            read(question, books, selected);
        });
        selector = selection.view;
        chat.append(selector);
    }

    private void clearSelector() {
        if (selector != null) chat.remove(selector);
        selector = null;
    }

    private void read(String question, AssistantBooks books, List<Item> items) {
        Config model = config;
        Analysis cached = last;
        if (cached != null && cached.generation == books.generation && cached.question.equals(question)
                && cached.items.equals(items)) {
            showReading(items, cached.pages);
            showAnswer(cached);
            return;
        }
        start("正在阅读 " + items.size() + " 篇…", token -> {
            List<String> urls = new ArrayList<>();
            for (Item item : items) urls.add(item.url());
            List<Page> pages = reader.read(urls);
            owner.runOnUiThread(() -> {
                if (token != sequence) return;
                chat.remove(progress);
                showReading(items, pages);
                progress.setText("正在思考…");
                chat.append(progress);
            });
            boolean any = false;
            for (Page page : pages) any |= page.ready();
            if (!any) {
                complete(token, () -> chat.reply("没有取得完整正文，展开待补读记录可查看原因。"));
                return;
            }
            String prompt = books.prompt(question, items, pages);
            String reply = api.chat(model, Collections.singletonList(new Message(true, prompt)));
            Answer answer;
            try { answer = books.answer(question, items, pages, reply); }
            catch (Exception invalid) {
                complete(token, () -> chat.reply("分类结果不完整或编号无效，未移动任何收藏。"));
                return;
            }
            Analysis result = new Analysis(books.generation, question, items, pages, answer);
            complete(token, () -> {
                // 失败网页下次仍需补读，只有全部成功才复用分析。
                if (pages.stream().allMatch(Page::ready)) last = result;
                showAnswer(result);
            });
        });
    }

    private void showReading(List<Item> items, List<Page> pages) {
        StringJoiner lines = new StringJoiner("\n");
        int read = 0;
        for (int i = 0; i < items.size(); i++) {
            Page page = pages.get(i);
            if (page.ready()) read++;
            lines.add(items.get(i).title() + " · " + (page.ready() ? "已读" : page.reason()));
        }
        int pending = items.size() - read;
        chat.details("已读 " + read + " 篇" + (pending == 0 ? "" : " · " + pending + " 篇待补读"), lines.toString());
    }

    private void showAnswer(Analysis result) {
        // 目录、分组和条目标题属于本机预览，后续普通对话不再携带这些字段。
        if (classification(result.question)) chat.reply(result.answer.text());
        else respond(result.question, result.answer.text());
        List<Move> moves = result.answer.moves();
        if (moves.isEmpty()) return;
        Button preview = ui.button("查看整理结果", false, () -> {});
        preview.setOnClickListener(v -> {
            if (job != null) { toast("请等待当前回答完成"); return; }
            AssistantSelection.preview(owner, moves, chosen -> apply(preview, result.generation, chosen));
        });
        chat.append(preview);
    }

    private void apply(Button preview, long generation, List<Move> chosen) {
        Map<String, SpaceSession.BookmarkTarget> targets = new LinkedHashMap<>();
        StringJoiner lines = new StringJoiner("\n");
        for (Move move : chosen) {
            targets.put(move.item().id(), move.target().target());
            lines.add(move.label());
        }
        loading = true;
        if (owner.work(() -> {
            session.classifyBookmarks(generation, targets);
            return targets.size();
        }, count -> {
            loading = false;
            last = null;
            chat.remove(preview);
            chat.details("已应用分类 · " + count + " 篇", lines.toString());
        }, false, error -> {
            loading = false;
            preview.setEnabled(true);
            chat.reply("无法确认分类已保存，请检查保险库是否有变化，刷新后重新整理。");
        })) preview.setEnabled(false);
        else { loading = false; toast("保险库正忙，请稍后重试"); }
    }

    private void respond(String question, String reply) {
        chat.reply(reply);
        history.add(new Message(true, question));
        history.add(new Message(false, reply));
        int length = 0;
        for (Message message : history) length += message.text().length();
        while (history.size() > 12 || length > 24000) {
            length -= history.remove(0).text().length();
            length -= history.remove(0).text().length();
        }
    }

    private interface Request { void run(int token) throws Exception; }

    /** 取消或锁定后迟到的响应不再改动对话；失败提示不回显请求内容、地址参数或密钥。 */
    private void start(String label, Request request) {
        int token = ++sequence;
        chat.waiting(true);
        progress = ui.text(label, 14, MUTED, false);
        chat.append(progress);
        job = network.submit(() -> {
            try { request.run(token); }
            catch (Exception failure) {
                String reason = failure instanceof java.io.IOException && failure.getMessage() != null
                    && (failure.getMessage().startsWith("模型服务响应异常") || failure.getMessage().startsWith("正文过长"))
                    ? failure.getMessage() : "请求未完成，请检查网络和模型设置。";
                complete(token, () -> chat.reply(reason));
            }
        });
    }

    private void complete(int token, Runnable result) {
        owner.runOnUiThread(() -> {
            if (token != sequence) return;
            job = null;
            chat.remove(progress);
            chat.waiting(false);
            result.run();
        });
    }

    private void stop() {
        sequence++;
        if (job == null) return;
        job.cancel(true);
        api.cancel();
        reader.cancel();
        job = null;
        chat.remove(progress);
        chat.waiting(false);
        if (!closed) chat.reply("已停止");
    }

    private void toast(String message) { Toast.makeText(owner, message, Toast.LENGTH_SHORT).show(); }

    @Override public void close() {
        closed = true;
        stop();
        reader.close();
        network.shutdownNow();
        history.clear();
        config = null;
        last = null;
    }
}
