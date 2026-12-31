package org.gcsa.pbsync.android;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.file.Files;
import java.nio.file.Paths;
import org.junit.Test;
import static org.junit.Assert.*;

/** 使用随包字体验证内存与旧版文件两条路径，测试不需要 Android 字体服务。 */
public class PdfFontTemplateTest {
    @Test public void bothBackendsProduceIndependentFonts() throws Exception {
        byte[] source = Files.readAllBytes(Paths.get("src/main/res/raw/pdf_text_font.ttf"));
        byte[] original = source.clone();
        var template = new PdfFontTemplate(source);
        var first = template.map(0x6500, true);
        var second = template.map(0x1f600, true);
        assertTrue(first.isDirect());
        assertEquals(0, first.position());
        assertEquals(source.length, first.remaining());
        assertEquals(first, template.map(0x6500, false));
        assertNotEquals(first, second);
        assertArrayEquals(original, source);
        // 每组字体的整表校验和必须固定，旧的映射副本不能随下一页改变。
        for (ByteBuffer data : new ByteBuffer[] {first, second}) {
            int sum = 0;
            while (data.hasRemaining()) sum += data.getInt();
            assertEquals(0xb1b0afba, sum);
        }
    }

    @Test public void rejectsTruncatedDirectory() {
        assertThrows(IOException.class, () -> new PdfFontTemplate(new byte[5]));
    }
}
