package org.gcsa.pbsync.android;

import java.io.IOException;
import java.util.*;
import org.gcsa.pbsync.SpaceSession.*;
import org.json.*;
import org.junit.Test;

import static org.junit.Assert.*;

public class BookmarkEvidenceTest {
    private final AIItem first = item("一"), second = item("二"), old = item("旧");
    private static AIItem item(String id) { return new AIItem(id,"rev","标题"+id,null,List.of("https://example.test/"+id)); }
    private static final String INTRO = "导语提到一次旅行。", MIDDLE = "  原文保留缩进。";
    private static final String TIDE = "潮汐末段：复核后的真正结论是潮汐驱动盐度变化，研究主题属于海洋科学。";
    private static final String RAIN = "对照站点的观测显示，暴雨排水影响盐度超过潮汐。结论取决于站点与观测期。";
    private static final String SUMMARY = "复查观测后，文章将盐度的改变归因于潮汐。";
    private static final String RAIN_SUMMARY = "对照记录表明，仅在该站点和观测期内，暴雨排水作用强于潮汐。";
    private static final String COMPARED = "材料1：" + SUMMARY + " 材料2：" + RAIN_SUMMARY;
    private static final String COMMON = "两篇都讨论了哪些因素可能造成盐度改变。";
    private static final String DIFFERENCE = "材料1认为潮汐起作用，材料2则指出对照站在观测期间受暴雨排水影响更大。";
    private static final String FAB = "两项研究都在河口或近岸水域开展。";
    // 本地 JVM 无法加载 APK 内的 JNI 库。保留请求与校验路径，原生强度规则另在模拟器实测。
    private static BookmarkEvidence.Ask service(BookmarkEvidence.Ask mock) {
        return new BookmarkEvidence.Ask() {
            @Override public JSONObject request(int stage,JSONObject body) throws Exception { return mock.request(stage,body); }
            @Override public boolean strengthSupported(String text,String evidence) {
                return !text.contains("主要原因") || evidence.contains("主要原因");
            }
            @Override public String commonClaim(String relation,String subject,String object,boolean singleSource) throws IOException {
                return mock.commonClaim(relation,subject,object,singleSource);
            }
        };
    }
    private static BookmarkAI.Draft analyze(AIItem item,List<AIFolder> folders,List<String> sections,
                                            BookmarkEvidence.Ask mock,BookmarkAI.Progress progress) throws Exception {
        return BookmarkEvidence.analyze(item,folders,sections,service(mock),progress);
    }
    private static BookmarkAI.Overview overview(List<AIItem> items,List<BookmarkAI.Draft> drafts,BookmarkEvidence.Ask mock) throws Exception {
        return BookmarkEvidence.overview(items,drafts,service(mock));
    }

    private static JSONObject line(String text, Object... refs) throws Exception {
        return new JSONObject().put("text",text).put("refs",new JSONArray(Arrays.asList(refs)));
    }
    private static JSONObject classification() throws Exception {
        return new JSONObject().put("summary",line(SUMMARY,2)).put("points",new JSONArray().put(line("文章在结尾将研究归入海洋科学。",2)))
            .put("reason",2).put("newFolder","盐度").put("folderId","");
    }
    private static JSONObject approve(JSONObject payload) throws Exception {
        JSONArray checks = payload.getJSONArray("claims"), approved = new JSONArray();
        for (int i = 0; i < checks.length(); i++) {
            JSONObject check = checks.getJSONObject(i);
            assertEquals(i+1, check.getInt("index"));
            if (!check.getString("text").contains("河口")) approved.put(i+1);
        }
        return new JSONObject().put("approved", approved);
    }
    @Test public void readsEverySectionThenVerifiesEachParaphraseAndCategory() throws Exception {
        List<Integer> stages = new ArrayList<>();
        BookmarkAI.Draft draft = analyze(first,List.of(),List.of(INTRO+"\n\n"+MIDDLE,TIDE),
            (stage,payload) -> {
                stages.add(stage);
                if (stage == 0) {
                    JSONArray passages = payload.getJSONArray("passages");
                    assertEquals(2, payload.getInt("total"));
                    int i = payload.getInt("index");
                    assertEquals(i == 1 ? 2 : 1, passages.length());
                    assertEquals(i == 1 ? MIDDLE : TIDE, passages.getString(passages.length()-1));
                    return new JSONObject().put("picks",new JSONArray().put(passages.length()));
                }
                if (stage == 1) {
                    assertEquals(new JSONArray(List.of(MIDDLE,TIDE)).toString(), payload.getJSONArray("evidence").toString());
                    return classification();
                }
                JSONArray checks = payload.getJSONArray("claims");
                assertEquals(3, checks.length());
                for (int i = 0; i < checks.length(); i++) {
                    JSONObject cite = checks.getJSONObject(i).getJSONArray("evidence").getJSONObject(0);
                    assertEquals(1, cite.getInt("source"));
                    assertEquals(TIDE, cite.getString("text"));
                }
                assertEquals("分类",checks.getJSONObject(2).getString("kind"));
                return approve(payload);
            }, ignored -> {});
        assertEquals(List.of(0,0,1,3),stages);
        assertEquals(2,draft.info().getInt("evidenceVersion")); assertEquals(SUMMARY,draft.info().getString("summary"));
        assertEquals(TIDE,draft.reason()); assertEquals(TIDE,draft.info().getJSONArray("summaryQuotes").getString(0));
        assertEquals(TIDE,draft.info().getJSONArray("pointQuotes").getJSONArray(0).getString(0));
        assertEquals("盐度",draft.name()); assertFalse(draft.info().toString().contains(FAB));
    }
    @Test public void rejectsFabricationKeywordsCopiedSentencesAndMalformedRefs() throws Exception {
        List<JSONObject> invalid = new ArrayList<>();
        for (Object bad : List.of("1",1.0,1.9,true,0,3,5_000_000_000L,FAB)) {
            invalid.add(classification().put("summary",line(SUMMARY,bad)));
            invalid.add(classification().put("reason",bad));
            invalid.add(classification().put("points",new JSONArray().put(line(SUMMARY,bad))));
        }
        for (String text : List.of(FAB, "盐度", TIDE, TIDE.substring(0,12)))
            invalid.add(classification().put("summary",line(text,2)));
        invalid.add(classification().put("newFolder", FAB));
        invalid.add(classification().put("folderId","不存在").put("newFolder",""));
        for (JSONObject answer : invalid)
            assertThrows(IOException.class, () -> analyze(first,List.of(new AIFolder("允许","海洋科学")),
                List.of(INTRO+"\n"+TIDE),(stage,p) -> stage == 0 ? new JSONObject("{picks:[1,2]}") :
                    stage == 3 ? approve(p) : answer,x -> {}));
        for (JSONArray picks : List.of(new JSONArray(),new JSONArray("[1.0]"),new JSONArray("[\"1\"]"),new JSONArray("[3]")))
            assertThrows(IOException.class, () -> analyze(first,List.of(), List.of(INTRO+"\n"+TIDE),
                (stage,p) -> { assertEquals(0,stage);return new JSONObject().put("picks",picks); }, x -> {}));
    }

    @Test public void rewritesCopiedSummaryOnceAndDropsOptionalCopiedPoint() throws Exception {
        List<Integer> stages = new ArrayList<>();
        BookmarkAI.Draft result = analyze(first,List.of(),List.of(TIDE+"\n"+RAIN), (stage,p) -> {
            stages.add(stage);
            if (stage == 0) return new JSONObject("{picks:[1,2]}");
            if (stage == 3) {
                assertEquals(2,p.getJSONArray("claims").length());
                return approve(p);
            }
            if (stage == 1) return classification().put("summary",line(TIDE+"；"+RAIN,1,2)).put("points",new JSONArray().put(line(TIDE,1)));
            assertEquals(4,stage);
            assertTrue(p.getString("question").contains("摘要"));
            assertFalse(p.has("draft"));
            assertEquals(2,p.getJSONArray("evidence").length());
            return new JSONObject().put("text",SUMMARY);
        }, message -> {});
        assertEquals(List.of(0,1,4,3),stages);
        assertEquals(new JSONArray(List.of(TIDE,RAIN)).toString(),result.info().getJSONArray("summaryQuotes").toString());
        assertEquals(SUMMARY,result.info().getString("summary"));
        assertEquals(0,result.info().getJSONArray("pointQuotes").length());
    }

    @Test public void dropsOptionalPointThatJoinsTwoQuotedClauses() throws Exception {
        String observation = "对照站点的观测显示，暴雨排水影响盐度超过潮汐。";
        String scope = "作者特别限定，结论取决于站点与观测期。";
        for (String separator : List.of("，", ",", "：", ":")) {
            String copiedPoint = "暴雨排水影响盐度超过潮汐" + separator + "结论取决于站点与观测期。";
            BookmarkAI.Draft result = analyze(second, List.of(), List.of(observation, scope), (stage, payload) -> {
                if (stage == 0) return new JSONObject().put("picks", new JSONArray().put(1));
                if (stage == 1) return classification().put("reason", 1).put("summary", line(RAIN_SUMMARY, 1, 2))
                    .put("points", new JSONArray().put(line(copiedPoint, 1, 2)));
                assertEquals(3, stage);
                JSONArray checks = payload.getJSONArray("claims");
                assertEquals(2, checks.length());
                assertEquals("摘要", checks.getJSONObject(0).getString("kind"));
                assertEquals("分类", checks.getJSONObject(1).getString("kind"));
                return approve(payload);
            }, ignored -> {});
            assertEquals(RAIN_SUMMARY, result.info().getString("summary"));
            assertEquals(new JSONArray(List.of(observation, scope)).toString(), result.info().getJSONArray("summaryQuotes").toString());
            assertEquals(0, result.info().getJSONArray("points").length());
            assertEquals(0, result.info().getJSONArray("pointQuotes").length());
        }
    }

    @Test public void retriesUnsupportedSummaryAndKeepsRejectedTextOutOfFailure() throws Exception {
        List<Integer> stages = new ArrayList<>();
        IOException failure = assertThrows(IOException.class, () -> analyze(first,List.of(),List.of(TIDE,RAIN),(stage,p)->{
            stages.add(stage);
            if (stage == 0) return new JSONObject("{picks:[1]}");
            if (stage == 3) return approve(p);
            if (stage == 4) return new JSONObject().put("text",FAB);
            return classification().put("summary",line(FAB,1));
        }, ignored -> {}));
        assertEquals(List.of(0,0,1,3,4,3),stages);
        assertFalse(failure.getMessage().contains(FAB));
    }

    @Test public void dropsOptionalPointWhenOnlyThatPointFailsReview() throws Exception {
        BookmarkAI.Draft result = analyze(first,List.of(),List.of(TIDE,RAIN), (stage,p)->{
            if (stage == 0) return new JSONObject("{picks:[1]}");
            if (stage == 1) return classification().put("summary",line(SUMMARY,1))
                .put("points",new JSONArray().put(line(FAB,1)));
            assertEquals(3,stage);
            return approve(p);
        }, ignored -> {});
        assertEquals(SUMMARY,result.info().getString("summary"));
        assertEquals(0,result.info().getJSONArray("points").length());
    }

    @Test public void rewritesUnsupportedStrengthEvenWhenSemanticReviewerWouldAcceptIt() throws Exception {
        String stronger="复核后认为潮汐是盐度变化的主要原因。";
        for (boolean fixed : List.of(true,false)) {
            List<Integer> stages=new ArrayList<>();
            BookmarkEvidence.Ask mock=(stage,p)->{
                stages.add(stage);
                if (stage==0) return new JSONObject("{picks:[1,2]}");
                if (stage==1) return classification().put("summary",line(stronger,2)).put("points",new JSONArray());
                if (stage==4) {
                    assertEquals(TIDE,p.getJSONArray("evidence").getJSONObject(0).getString("text"));
                    return new JSONObject().put("text",fixed ? SUMMARY : stronger);
                }
                assertEquals(3,stage);
                return approve(p);
            };
            if (fixed) {
                assertEquals(SUMMARY,analyze(first,List.of(),List.of(INTRO+"\n"+TIDE),mock,s->{}).info().getString("summary"));
                assertEquals(List.of(0,1,4,3),stages);
            } else {
                assertThrows(IOException.class,()->analyze(first,List.of(),List.of(INTRO+"\n"+TIDE),mock,s->{}));
                assertEquals(List.of(0,1,4),stages);
            }
        }
    }

    private BookmarkAI.Draft draft(String quote, int version) throws Exception {
        return new BookmarkAI.Draft(new JSONObject().put("evidenceVersion",version).put("status","complete")
            .put("summary",quote.equals(TIDE) ? SUMMARY : RAIN_SUMMARY).put("points",new JSONArray().put("另一条摘要"))
            .put("summaryQuotes",new JSONArray().put(quote)).put("pointQuotes",new JSONArray().put(new JSONArray().put(quote))),null,"","");
    }
    private static JSONObject frame(String relation, String subject, String object) throws Exception {
        return new JSONObject().put("relation",relation).put("subject",subject).put("object",object);
    }
    private JSONObject groups(JSONObject theme, JSONObject difference) throws Exception {
        return new JSONObject().put("themes",theme==null?new JSONArray():new JSONArray().put(theme))
            .put("differences",difference==null?new JSONArray():new JSONArray().put(difference));
    }
    @Test public void distinctConclusionsCanCiteTheSameTwoSourcePassages() throws Exception {
        List<BookmarkAI.Draft> drafts = List.of(draft(TIDE,2),draft(RAIN,2),draft(FAB,1));
        BookmarkAI.Overview report = overview(List.of(first,second,old),drafts,(stage,p)-> {
            if (stage == 5) return frame("none","","");
            if (stage == 3) {
                JSONArray checks = p.getJSONArray("claims");
                assertEquals(3, checks.length());
                for (int i = 0; i < 2; i++) {
                    assertEquals("共同点（逐篇核对）",checks.getJSONObject(i).getString("kind"));
                    JSONArray cited = checks.getJSONObject(i).getJSONArray("evidence");
                    assertEquals(1,cited.length());
                    assertEquals(i+1,cited.getJSONObject(0).getInt("source"));
                }
                assertEquals(2,checks.getJSONObject(2).getJSONArray("evidence").length());
                return approve(p);
            }
            assertEquals(2,stage);
            JSONArray rows = p.getJSONArray("items"); assertEquals(2,rows.length());
            for (int i=0;i<2;i++) {
                JSONObject row = rows.getJSONObject(i);
                assertEquals(i+1,row.getInt("ref")); assertEquals(i+1,row.getInt("source"));
                assertEquals(Integer.toString(i+1),row.getString("id"));
                assertEquals(i==0 ? TIDE : RAIN, row.getString("text"));
            }
            return groups(line(COMMON,1,2),line(DIFFERENCE,1,2));
        });
        assertTrue(report.text().contains("2 / 3")); assertTrue(report.text().contains(TIDE)); assertTrue(report.text().contains(RAIN));
        assertTrue(report.text().contains("共同点\n"+COMMON)); assertTrue(report.text().contains("结论差异\n"+COMPARED));
        assertTrue(report.text().contains("材料1 · 标题一")); assertTrue(report.text().contains("材料2 · 标题二"));
        assertFalse(report.text().contains(FAB)); assertFalse(report.text().contains("文章的概括句"));
        assertEquals(List.of("一","二","一","二"),report.sources().stream().map(BookmarkAI.Source::id).toList());
    }
    private BookmarkAI.Draft withDetailQuote(String main,String detail) throws Exception {
        BookmarkAI.Draft draft = draft(main,2);
        draft.info().getJSONArray("pointQuotes").put(0,new JSONArray().put(detail));
        return draft;
    }
    @Test public void revisesUnsupportedComparisonAndRechecksBeforeRendering() throws Exception {
        List<Integer> stages = new ArrayList<>();
        BookmarkAI.Overview report = overview(List.of(first,second),List.of(withDetailQuote(TIDE,MIDDLE),draft(RAIN,2)),(stage,p)->{
            stages.add(stage);
            if (stage == 5) return frame("none","","");
            if (stage == 3) {
                // 共同点已逐篇通过，修订后只复核差异。
                assertEquals(stages.size()==3 ? 3 : 1,p.getJSONArray("claims").length());
                return approve(p);
            }
            if (stage == 2) return groups(line(COMMON,1,3),line(FAB,2,3));
            assertEquals(4,stage);
            assertFalse(p.toString().contains(FAB));
            assertTrue(p.getString("question").contains("差异"));
            assertEquals(2,p.getJSONArray("evidence").length());
            return new JSONObject().put("text",DIFFERENCE);
        });
        assertEquals(List.of(2,5,3,4,3),stages);
        assertFalse(report.text().contains(FAB));
        assertTrue(report.text().contains(COMMON));
    }

    @Test public void checksSharedContextAgainstEachSourceAlone() throws Exception {
        String mixed = "两篇文章都以海洋科学观测为研究背景。";
        assertThrows(IOException.class, () -> overview(List.of(first,second),List.of(draft(TIDE,2),draft(RAIN,2)), (stage,p)-> {
            if (stage == 5) return frame("none","","");
            if (stage == 2) return groups(line(mixed,1,2),line(DIFFERENCE,1,2));
            assertEquals(3,stage);
            JSONArray checks = p.getJSONArray("claims"), approved = new JSONArray();
            for (int i = 0; i < checks.length(); i++) {
                JSONObject check = checks.getJSONObject(i);
                if (mixed.equals(check.getString("text")) &&
                    !check.getJSONArray("evidence").getJSONObject(0).getString("text").contains("海洋科学")) continue;
                approved.put(check.getInt("index"));
            }
            return new JSONObject().put("approved",approved);
        }));
    }

    @Test public void usesCommonObjectOnlyWhenEverySourceContainsItsWords() throws Exception {
        List<AIItem> items = List.of(first,second); List<BookmarkAI.Draft> drafts = List.of(draft(TIDE,2),draft(RAIN,2));
        for (JSONObject invalid : List.of(frame("cause","海洋科学",""),frame("effect","近岸海域",""),frame("comparison","盐度","暴雨排水"),
            frame("method","盐度","潮汐"),frame("relationship","盐度","盐度"),frame("none","盐度",""),frame("unknown","盐度",""))) {
            assertThrows(IOException.class, () -> overview(items,drafts,(stage,p)->{
                if (stage == 2) return groups(line(FAB,1,2),null);
                assertEquals(5,stage);
                return invalid;
            }));
        }
        for (boolean accepted : List.of(true,false)) {
            BookmarkEvidence.Ask service = new BookmarkEvidence.Ask() {
                @Override public JSONObject request(int stage,JSONObject p) throws Exception {
                    if (stage == 2) return groups(line(FAB,1,2),null);
                    if (stage == 5) return frame("cause","盐度","");
                    assertEquals(3,stage); JSONArray checks=p.getJSONArray("claims");
                    assertEquals(2,checks.length());
                    for (int i=0;i<2;i++) {
                        assertEquals("研究问题",checks.getJSONObject(i).getString("kind"));
                        assertEquals("这篇材料讨论了影响盐度的因素。",checks.getJSONObject(i).getString("text"));
                        assertEquals(i+1,checks.getJSONObject(i).getJSONArray("evidence").getJSONObject(0).getInt("source"));
                    }
                    return new JSONObject().put("approved",new JSONArray(accepted ? "[1,2]" : "[1]"));
                }
                @Override public String commonClaim(String relation,String subject,String object,boolean singleSource) {
                    assertEquals("cause",relation);assertEquals("盐度",subject);assertTrue(object.isEmpty());
                    return singleSource ? "这篇材料讨论了影响盐度的因素。" : COMMON;
                }
            };
            if (accepted) {
                String text=overview(items,drafts,service).text();
                assertTrue(text.contains(COMMON));assertFalse(text.contains(FAB));
            } else assertThrows(IOException.class, () -> overview(items,drafts,service));
        }
    }

    @Test public void primaryComparisonRetainsScopeEvenIfModelWouldApproveAnOmission() throws Exception {
        List<AIItem> items=List.of(first,second);
        List<BookmarkAI.Draft> drafts=List.of(withDetailQuote(TIDE,MIDDLE),draft(RAIN,2));
        BookmarkAI.Overview report=overview(items,drafts,(stage,p)->{
            if (stage == 2) return groups(null,line("材料1提出潮汐影响盐度，材料2认为暴雨排水作用更强。",1,2,3));
            assertEquals(3,stage);
            JSONObject check=p.getJSONArray("claims").getJSONObject(0);
            assertEquals(COMPARED,check.getString("text"));
            JSONArray cites=check.getJSONArray("evidence");
            assertEquals(2,cites.length());
            assertEquals(List.of(TIDE,RAIN),List.of(cites.getJSONObject(0).getString("text"),cites.getJSONObject(1).getString("text")));
            return approve(p);
        });
        assertTrue(report.text().contains("仅在该站点和观测期内"));
        assertFalse(report.text().contains(MIDDLE));
    }

    @Test public void comparesOriginalsWhenModelSplitsDifferencesIntoSingleSourceLines() throws Exception {
        List<Integer> stages = new ArrayList<>();
        BookmarkAI.Overview report = overview(List.of(first,second),List.of(draft(TIDE,2),draft(RAIN,2)),(stage,p)->{
            stages.add(stage);
            if (stage == 2) return groups(null,null).put("differences",new JSONArray().put(line(FAB,1)).put(line(FAB,2)));
            if (stage == 3) {
                JSONObject rebuilt=p.getJSONArray("claims").getJSONObject(0);
                assertEquals(COMPARED,rebuilt.getString("text"));
                JSONArray evidence = rebuilt.getJSONArray("evidence");
                assertEquals(List.of(TIDE,RAIN),List.of(evidence.getJSONObject(0).getString("text"),evidence.getJSONObject(1).getString("text")));
                assertFalse(p.toString().contains(FAB));
                return approve(p);
            }
            throw new AssertionError("主摘要及引用已齐全，不能再压缩对照");
        });
        assertEquals(List.of(2,3),stages);
        assertTrue(report.text().contains(COMPARED));
        assertFalse(report.text().contains(FAB));
    }

    @Test public void rejectsUnsupportedOverviewAndInvalidVerifierApproval() throws Exception {
        List<AIItem> items = List.of(first,second); List<BookmarkAI.Draft> drafts = List.of(draft(TIDE,2),draft(RAIN,2));
        for (JSONObject safe : List.of(groups(null,null),groups(line(COMMON,1),null))) {
            BookmarkAI.Overview report = overview(items,drafts,(s,p)->safe);
            assertTrue(report.text().contains("没有可核实的共同点")); assertTrue(report.sources().isEmpty());
        }
        for (JSONObject bad : List.of(groups(line("盐度",1,2),null),groups(line(COMMON,1,"2"),null),groups(null,line(DIFFERENCE,1,1)),
            groups(null,line(DIFFERENCE,1,3)),groups(null,line(DIFFERENCE,1,1.5)),groups(line(FAB,1,2),null)))
            assertThrows(IOException.class, () -> overview(items,drafts,(s,p)->s==5?frame("none","",""):s==3?approve(p):bad));
        for (String bad : List.of("[]","[1]","[1,1]","[1,2,2]","[1,\"2\"]","[1,4]"))
            assertThrows(IOException.class, () -> overview(items,drafts,(s,p)->s==5?frame("none","",""):s==3?
                new JSONObject().put("approved",new JSONArray(bad)):groups(line(COMMON,1,2),line(DIFFERENCE,1,2))));
        assertThrows(IOException.class, () -> overview(List.of(old),List.of(draft(FAB,1)),(s,p)->{fail("旧记录不得交给模型");return null;}));
    }
}
