package org.gcsa.pbsync.android;

import java.io.IOException;
import java.util.*;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.SpaceSession.*;
import org.json.*;

import static java.nio.charset.StandardCharsets.UTF_8;

final class BookmarkEvidence {
    interface Ask {
        JSONObject request(int stage, JSONObject payload) throws Exception;
        default boolean strengthSupported(String text, String evidence) {
            return BookmarkAI.strengthSupported(text.getBytes(UTF_8), evidence.getBytes(UTF_8));
        }
        default String commonClaim(String relation, String subject, String object, boolean singleSource) throws IOException {
            return BookmarkAI.commonClaim(relation, subject, object, singleSource);
        }
    }

    // Android 的 getInt 会接受数字字符串和小数。只允许 JSON 的整数字面量，再检查范围。
    private static int index(Object raw, int count) throws IOException {
        if (raw instanceof Integer || raw instanceof Long) {
            long n = ((Number) raw).longValue();
            if (n >= 1 && n <= count) return (int) n - 1;
        }
        throw new IOException("模型引用的原文编号无效");
    }
    private static String string(JSONObject data, String key) throws IOException {
        if (data.opt(key) instanceof String s) return s;
        throw new IOException("模型响应的文本字段格式无效");
    }
    private static boolean shortPhrase(String value) {
        return !value.isEmpty() && value.equals(value.trim()) && value.getBytes(UTF_8).length <= 64
            && value.codePoints().noneMatch(Character::isISOControl);
    }
    private static Set<Integer> indices(JSONArray refs, int count) throws Exception {
        Set<Integer> valid = new LinkedHashSet<>();
        for (int i = 0; i < refs.length(); i++) valid.add(index(refs.get(i), count));
        if (valid.isEmpty()) throw new IOException("模型没有选出原文依据");
        return valid;
    }

    static BookmarkAI.Draft analyze(AIItem item, List<AIFolder> folders, List<String> sections, Ask ask,
                                    BookmarkAI.Progress progress) throws Exception {
        List<String> evidence = new ArrayList<>();
        long bytes = 0;
        for (int i = 0; i < sections.size(); i++) {
            progress.set("阅读正文 " + (i + 1) + " / " + sections.size());
            List<String> lines = new ArrayList<>();
            for (String line : sections.get(i).split("\\n")) {
                if (!line.trim().isEmpty()) lines.add(line);
            }
            if (lines.isEmpty()) throw new IOException("段落没有可核验的原文");
            JSONObject selection = ask.request(0, new JSONObject().put("index", i + 1).put("total", sections.size())
                .put("passages", new JSONArray(lines)));
            Set<Integer> picks = indices(selection.getJSONArray("picks"), lines.size());
            for (int j : new TreeSet<>(picks)) {
                String quote = lines.get(j);
                evidence.add(quote);
                bytes += quote.getBytes(UTF_8).length;
            }
            if (bytes > 4 * 1024 * 1024) throw new IOException("分段依据超过一次归纳上限");
        }
        if (evidence.isEmpty()) throw new IOException("没有可核验的正文依据");
        JSONArray candidates = new JSONArray();
        Set<String> ids = new HashSet<>();
        for (AIFolder folder : folders) {
            ids.add(folder.id());
            candidates.put(new JSONObject().put("id", folder.id()).put("name", folder.name()));
        }
        JSONObject payload = new JSONObject().put("evidence", new JSONArray(evidence)).put("folders", candidates);
        List<Quote> quotes = new ArrayList<>();
        for (String passage : evidence) quotes.add(new Quote(item, 1, passage));
        JSONObject result = ask.request(1, payload);
        Entry summary = new Entry("摘要", claim(result.getJSONObject("summary"), quotes));
        JSONArray rows = result.getJSONArray("points");
        if (rows.length() > 32) throw new IOException("摘要要点数量无效");
        Map<String, Set<Integer>> pointRefs = new LinkedHashMap<>();
        for (int i = 0; i < rows.length(); i++) {
            Claim point = claim(rows.getJSONObject(i), quotes);
            if (!point.text().equals(summary.claim().text()) && paraphrased(point, quotes, ask))
                pointRefs.computeIfAbsent(point.text(), key -> new LinkedHashSet<>()).addAll(point.refs());
        }
        int reasonIndex = index(result.opt("reason"), evidence.size());
        String reason = evidence.get(reasonIndex);
        String folder = string(result, "folderId"), name = string(result, "newFolder");
        if (folder.isEmpty() == name.isEmpty() || (!folder.isEmpty() && !ids.contains(folder))
            || (!name.isEmpty() && (!shortPhrase(name) || name.contains("/") || !reason.contains(name))))
            throw new IOException("分类目录无法与原文或已有目录对应");
        String category = name;
        for (AIFolder candidate : folders) if (candidate.id().equals(folder)) category = candidate.name();

        List<Entry> entries = new ArrayList<>(List.of(summary));
        JSONArray pointTexts = new JSONArray(), pointQuotes = new JSONArray();
        for (var entry : pointRefs.entrySet())
            entries.add(new Entry("要点", new Claim(entry.getKey(), entry.getValue())));
        entries.add(new Entry("分类", new Claim(category, Set.of(reasonIndex))));
        Map<Entry,Claim> verified = verified(entries, quotes, ask);
        Claim main = verified.get(summary);
        for (Entry entry : verified.keySet()) if (entry.kind().equals("要点") && !entry.claim().text().equals(main.text())) {
            pointTexts.put(entry.claim().text());
            pointQuotes.put(originals(entry.claim(), quotes));
        }
        JSONObject info = new JSONObject().put("status", "complete").put("evidenceVersion", 2)
            .put("urls", new JSONArray(item.urls())).put("summary", main.text()).put("points", pointTexts)
            .put("summaryQuotes", originals(main, quotes)).put("pointQuotes", pointQuotes);
        return new BookmarkAI.Draft(info, folder.isEmpty() ? null : folder, name, reason);
    }

    private record Quote(AIItem item, int source, String text) {}
    private record Claim(String text, Set<Integer> refs) {}
    private record Entry(String kind, Claim claim, boolean fixed) {
        Entry(String kind, Claim claim) { this(kind, claim, false); }
    }

    private static Claim claim(JSONObject row, List<Quote> quotes) throws Exception {
        Set<Integer> refs = indices(row.getJSONArray("refs"), quotes.size());
        return new Claim(string(row, "text").trim(), refs);
    }

    private static boolean paraphrased(Claim claim, List<Quote> quotes, Ask ask) {
        String text = claim.text(), words = normalized(text);
        if (text.length() > 3000 || words.codePointCount(0, words.length()) < 4 || !supportedStrength(claim,quotes,ask)) return false;
        List<String> cited = new ArrayList<>();
        for (int ref : claim.refs()) cited.add(normalized(quotes.get(ref).text()));
        if (cited.stream().anyMatch(q -> q.contains(words))) return false;
        // 整句摘抄再加上一句套话，也不能算作改写。
        int copied = 0;
        for (String part : text.split("[。！？；.!?;，,：:\n]+")) {
            String phrase = normalized(part);
            int length = phrase.codePointCount(0, phrase.length());
            if (length >= 8 && cited.stream().anyMatch(q -> q.contains(phrase))) copied += length;
        }
        return copied * 2 < words.codePointCount(0, words.length());
    }

    private static boolean supportedStrength(Claim claim, List<Quote> quotes, Ask ask) {
        List<String> cited = new ArrayList<>();
        for (int ref : claim.refs()) cited.add(quotes.get(ref).text());
        return ask.strengthSupported(claim.text(),String.join("\n",cited));
    }

    private static String normalized(String text) {
        return text.replaceAll("[^\\p{L}\\p{N}]", "").toLowerCase(Locale.ROOT);
    }

    private static JSONArray originals(Claim claim, List<Quote> quotes) {
        Set<String> values = new LinkedHashSet<>();
        for (int ref : claim.refs()) values.add(quotes.get(ref).text());
        return new JSONArray(values);
    }

    private static JSONArray evidence(Set<Integer> refs, List<Quote> quotes) throws Exception {
        JSONArray original = new JSONArray();
        for (int ref : refs) {
            Quote q = quotes.get(ref);
            original.put(new JSONObject().put("source", q.source()).put("text", q.text()));
        }
        return original;
    }

    private static Claim repair(Entry entry, List<Quote> quotes, Ask ask) throws Exception {
        String question = switch (entry.kind()) {
            case "摘要" -> "摘要：请换句式，从现象倒述解释。若原文给出了因果解释，可用“观察到的……，文章用……来解释。”。若原文作比较，可用“在……条件下，……比……更……”。照原文保持强度，原文没排序，不能使用“主要”“主导”“唯一”。实际写一句即可。";
            case "共同点" -> throw new IOException("共同问题无法从所引各篇原文分别得到支持");
            case "差异" -> "差异：各篇在这一问题上分别得出了什么答案？按材料编号说明归属，保留各自条件。";
            default -> throw new IOException("要点或分类缺少充分的原文依据");
        };
        Set<Integer> refs = entry.claim().refs();
        JSONObject answer = ask.request(4, new JSONObject().put("question", question).put("evidence", evidence(refs, quotes)));
        Claim rewritten = new Claim(string(answer, "text").trim(), refs);
        if (!paraphrased(rewritten, quotes, ask)) throw new IOException("修订后的表述仍是摘录、关键词或超出了原文的判断强度");
        return rewritten;
    }

    private record CommonClaim(Claim display, String singleSource) {}

    private static CommonClaim commonClaim(Claim candidate, List<Quote> quotes, Ask ask) throws Exception {
        JSONObject result = ask.request(5, new JSONObject().put("evidence", evidence(candidate.refs(), quotes)));
        String relation = string(result,"relation"), subject = string(result,"subject"), object = string(result,"object");
        if (relation.equals("none") && subject.isEmpty() && object.isEmpty()) return null;
        boolean pair = relation.equals("comparison") || relation.equals("relationship");
        if (!pair && !Set.of("cause","effect","method","change").contains(relation))
            throw new IOException("模型给出的共同关系无效");
        if (!shortPhrase(subject) || (pair ? !shortPhrase(object) || subject.equals(object) : !object.isEmpty()))
            throw new IOException("共同研究对象无效");
        Set<Integer> sources = new HashSet<>(), subjectFound = new HashSet<>(), objectFound = new HashSet<>();
        for (int ref : candidate.refs()) {
            Quote q = quotes.get(ref);
            sources.add(q.source());
            if (q.text().contains(subject)) subjectFound.add(q.source());
            if (pair && q.text().contains(object)) objectFound.add(q.source());
        }
        if (!sources.equals(subjectFound) || (pair && !sources.equals(objectFound)))
            throw new IOException("共同研究对象无法在每篇原文中找到");
        Claim display = new Claim(ask.commonClaim(relation,subject,object,false), candidate.refs());
        return new CommonClaim(display,ask.commonClaim(relation,subject,object,true));
    }

    private static Map<Entry,Claim> verified(List<Entry> entries, List<Quote> quotes, Ask ask) throws Exception {
        Map<Entry,Claim> results = new LinkedHashMap<>();
        Set<Entry> revised = new HashSet<>();
        Map<Entry,String> sourceQuestions = new HashMap<>();
        for (Entry entry : entries) {
            Claim line = entry.claim();
            if (entry.fixed()) {
                revised.add(entry);
                results.put(entry,line);
                continue;
            }
            if (entry.kind().equals("共同点")) {
                CommonClaim grounded = commonClaim(line, quotes, ask);
                if (grounded != null) {
                    results.put(entry, grounded.display());
                    sourceQuestions.put(entry, grounded.singleSource());
                    // 经原词限定的关系句仍须逐篇核验；若不成立，不回退到自由扩写。
                    revised.add(entry);
                    continue;
                }
            }
            if (!entry.kind().equals("分类") && !paraphrased(line, quotes, ask)) {
                line = repair(entry, quotes, ask);
                revised.add(entry);
            }
            results.put(entry, line);
        }
        List<Entry> pending = entries;
        while (!pending.isEmpty()) {
            JSONArray checks = new JSONArray();
            List<Entry> owners = new ArrayList<>();
            for (Entry entry : pending) {
                Claim line = results.get(entry);
                Map<Integer, Set<Integer>> groups = new LinkedHashMap<>();
                boolean shared = entry.kind().equals("共同点");
                // 一篇独有的限定不能作为多篇的共同背景。
                for (int ref : line.refs()) groups.computeIfAbsent(shared ? quotes.get(ref).source() : 0, key -> new LinkedHashSet<>()).add(ref);
                String kind = sourceQuestions.containsKey(entry) ? "研究问题" : shared ? "共同点（逐篇核对）" : entry.kind();
                for (Set<Integer> refs : groups.values()) {
                    if (shared && !sourceQuestions.containsKey(entry) && !supportedStrength(new Claim(line.text(),refs),quotes,ask))
                        throw new IOException("共同点的判断强度缺少各篇原文支持");
                    owners.add(entry);
                    checks.put(new JSONObject().put("index", owners.size()).put("kind", kind)
                        .put("text", sourceQuestions.getOrDefault(entry,line.text())).put("evidence", evidence(refs, quotes)));
                }
            }
            JSONArray approved = ask.request(3, new JSONObject().put("claims", checks)).getJSONArray("approved");
            Set<Integer> valid = new HashSet<>();
            for (int i = 0; i < approved.length(); i++)
                if (!valid.add(index(approved.get(i), checks.length()))) throw new IOException("核验编号重复");
            Set<Entry> rejected = new LinkedHashSet<>();
            for (int i = 0; i < owners.size(); i++) if (!valid.contains(i)) rejected.add(owners.get(i));
            pending = new ArrayList<>();
            for (Entry entry : rejected) {
                if (entry.kind().equals("要点")) {
                    results.remove(entry);
                    continue;
                }
                if (!revised.add(entry)) throw new IOException("修订后的结论仍无法从原文核实");
                results.put(entry, repair(entry, quotes, ask));
                pending.add(entry);
            }
        }
        return results;
    }

    static BookmarkAI.Overview overview(List<AIItem> items, List<BookmarkAI.Draft> drafts, Ask ask) throws Exception {
        List<Quote> quotes = new ArrayList<>();
        Set<String> covered = new HashSet<>();
        List<Claim> primary = new ArrayList<>();
        JSONArray payload = new JSONArray();
        for (int i = 0; i < items.size(); i++) {
            AIItem item = items.get(i);
            JSONObject info = drafts.get(i).info();
            if (!SpaceSession.verifiedBookmarkAI(info)) continue;
            if (!covered.add(item.id())) throw new IOException("请选择不重复的已读收藏");
            Set<String> passages = new LinkedHashSet<>();
            addPassages(passages, info.getJSONArray("summaryQuotes"));
            Set<Integer> mainRefs = new LinkedHashSet<>();
            for (int j = 0; j < passages.size(); j++) mainRefs.add(quotes.size() + j);
            primary.add(new Claim(info.getString("summary"),mainRefs));
            JSONArray pointQuotes = info.getJSONArray("pointQuotes");
            for (int j = 0; j < pointQuotes.length(); j++) addPassages(passages, pointQuotes.getJSONArray(j));
            for (String text : passages) {
                quotes.add(new Quote(item, covered.size(), text));
                payload.put(new JSONObject().put("id", Integer.toString(covered.size())).put("source", covered.size())
                    .put("ref", quotes.size()).put("text", text));
            }
        }
        if (quotes.isEmpty()) throw new IOException("尚无已核对原文的收藏");
        JSONObject result = ask.request(2, new JSONObject().put("items", payload));
        Set<Claim> themes = groups(result.getJSONArray("themes"), quotes, covered.size(), false);
        Set<Claim> differences = groups(result.getJSONArray("differences"), quotes, covered.size(), true);
        String themeKind = covered.size() > 1 ? "共同点" : "摘要";
        List<Entry> entries = new ArrayList<>();
        for (Claim theme : themes) entries.add(new Entry(themeKind,theme));
        for (Claim difference : differences) {
            if (primary.size() == 2 && differences.size() == 1 &&
                primary.stream().allMatch(main -> difference.refs().containsAll(main.refs()))) {
                // 已核过的主结论包含各自的前提，保留这些措辞，核验时仍只提交绑定的原文。
                for (Claim main : primary) if (!supportedStrength(main, quotes, ask))
                    throw new IOException("请重新核对单篇摘要中的判断强度");
                String comparison = "材料1：" + primary.get(0).text() + " 材料2：" + primary.get(1).text();
                Set<Integer> refs = new LinkedHashSet<>(primary.get(0).refs());
                refs.addAll(primary.get(1).refs());
                entries.add(new Entry("差异", new Claim(comparison,refs), true));
            } else {
                entries.add(new Entry("差异",difference));
            }
        }
        Map<Entry,Claim> lines = verified(entries,quotes,ask);
        themes.clear();
        differences.clear();
        for (var row : lines.entrySet()) {
            if (row.getKey().kind().equals("差异")) differences.add(row.getValue());
            else themes.add(row.getValue());
        }
        StringBuilder out = new StringBuilder("已归纳 " + covered.size() + " / " + items.size() + " 篇收藏。\n\n");
        List<BookmarkAI.Source> sources = new ArrayList<>();
        render(covered.size() > 1 ? "共同点" : "主要结论", themes, quotes, out, sources);
        if (themes.isEmpty()) out.append("没有可核实的共同点。\n");
        render("结论差异", differences, quotes, out, sources);
        if (differences.isEmpty()) out.append("没有可核实的结论差异。\n");
        return new BookmarkAI.Overview(out.toString(), sources);
    }

    private static void addPassages(Set<String> passages, JSONArray refs) throws Exception {
        for (int i = 0; i < refs.length(); i++) passages.add(refs.getString(i));
    }

    private static Set<Claim> groups(JSONArray rows, List<Quote> quotes, int covered, boolean difference) throws Exception {
        if (rows.length() > 32) throw new IOException("归纳结论过多");
        Set<Claim> groups = new LinkedHashSet<>();
        Set<Integer> splitRefs = new LinkedHashSet<>(), splitSources = new HashSet<>();
        Set<String> splitTexts = new HashSet<>();
        for (int i = 0; i < rows.length(); i++) {
            Claim line = claim(rows.getJSONObject(i), quotes);
            Set<Integer> owners = new HashSet<>();
            Set<String> texts = new HashSet<>();
            for (int j : line.refs()) {
                Quote q = quotes.get(j);
                owners.add(q.source());
                texts.add(q.text());
            }
            if (difference && owners.size() == 1) {
                splitRefs.addAll(line.refs());
                splitSources.addAll(owners);
                splitTexts.addAll(texts);
                continue;
            }
            if (difference && texts.size() < 2) throw new IOException("跨文差异需要至少两篇收藏的不同原文");
            if (!difference && covered > 1 && owners.size() < 2) continue;
            groups.add(line);
        }
        if (!splitRefs.isEmpty()) {
            if (splitSources.size() >= 2 && splitTexts.size() >= 2) {
                // 每行只分析了一篇。丢弃这些单篇草稿，请模型根据合并的原文重新写出对照。
                groups.add(new Claim("",splitRefs));
            } else if (groups.isEmpty()) {
                throw new IOException("跨文差异需要至少两篇收藏的不同原文");
            }
        }
        return groups;
    }

    private static void render(String heading, Set<Claim> groups, List<Quote> quotes, StringBuilder out,
                               List<BookmarkAI.Source> sources) {
        if (groups.isEmpty()) return;
        out.append(heading).append('\n');
        for (Claim g : groups) {
            out.append(g.text()).append('\n');
            for (int j : g.refs()) {
                Quote q = quotes.get(j);
                out.append("「").append(q.text()).append("」\n");
                int start = out.length();
                out.append("材料").append(q.source()).append(" · ").append(q.item().title())
                    .append('\n').append(String.join("\n", q.item().urls()));
                sources.add(new BookmarkAI.Source(start, out.length(), q.item().id()));
                out.append('\n');
            }
            out.append('\n');
        }
    }
}
