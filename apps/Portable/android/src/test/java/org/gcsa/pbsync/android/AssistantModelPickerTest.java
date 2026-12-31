package org.gcsa.pbsync.android;

import java.util.Arrays;
import java.util.List;
import org.gcsa.pbsync.android.AssistantModelPicker.Option;
import org.junit.Test;
import static org.junit.Assert.*;

/** 仅测试内存中的模型候选，搜索词和显示名不能意外成为服务请求的模型 ID。 */
public class AssistantModelPickerTest {
    @Test public void searchesWithoutJoiningIdAndLabel() {
        var model = new Option("gpt-6.3-astra");
        List<Option> all = Arrays.asList(model, new Option("vendor/model:small"));
        assertSame(all, Option.filter(all, "   "));
        assertEquals(List.of(model), Option.filter(all, "GPT  6.3_Astra"));
        assertTrue(Option.filter(all, "astra gpt").isEmpty());
        assertEquals("", Option.resolve(Option.filter(all, "gpt 6.3"), "gpt 6.3"));
        assertEquals(model.id(), Option.resolve(List.of(model), "GPT-6.3 Astra"));
        assertEquals("custom/New", Option.resolve(Option.filter(all, "custom/New"), " custom/New "));
    }

    /** 同名候选不能凭分隔符自动决定。用户明确输入原始 ID 时保留大小写和标点。 */
    @Test public void duplicateLabelsRequireAnExplicitChoice() {
        List<Option> options = List.of(new Option("model_one"), new Option("model-one"));
        assertEquals(2, Option.filter(options, "Model One").size());
        assertEquals("", Option.resolve(options, "Model One"));
        assertEquals("model_one", Option.resolve(options, "model_one"));
    }
}
