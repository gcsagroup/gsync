package org.gcsa.pbsync.android;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import org.junit.Test;
import static org.junit.Assert.*;

/** 验证分页可原样拼回正文、长行边界完整，声明的编码错误不会静默转换。 */
public class PreviewTextTest {
    @Test public void handlesLongLinesAndPageBoundaries() throws Exception {
        String prefix = "字".repeat(16383);
        for (String joint : new String[]{"😀", "\r\n"}) {
            String input = prefix + joint + "x".repeat(65536);
            PreviewText text = new PreviewText(input.getBytes(StandardCharsets.UTF_8));
            assertEquals(prefix, text.page(0));
            StringBuilder result = new StringBuilder();
            for (int i = 0; i < text.count(); i++) result.append(text.page(i));
            assertEquals(input, result.toString());
        }
        String first = "a".repeat(12000) + "\n";
        PreviewText text = new PreviewText((first + "b".repeat(9000)).getBytes(StandardCharsets.UTF_16));
        assertEquals(first, text.page(0));
        assertEquals(2, text.count());
    }

    @Test public void distinguishesEmptyTextFromDamagedData() throws Exception {
        assertEquals("", new PreviewText(new byte[0]).page(0));
        assertThrows(IOException.class, () -> new PreviewText(new byte[]{65,0,66}));
        assertThrows(IOException.class, () -> new PreviewText(new byte[]{-17,-69,-65,-1}));
    }
}
