package org.gcsa.pbsync.android;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.Charset;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/** 只保存一份解码后的文本和页边界。输入字节由预览窗口在解码后清空。 */
final class PreviewText {
    private static final int PAGE = 16 * 1024;
    private final String value;
    private final List<Integer> ends = new ArrayList<>();

    PreviewText(byte[] data) throws IOException {
        value = decodeText(data);
        if (value.indexOf('\0') >= 0) throw new IOException("不是可读文本");
        int start = 0;
        do {
            int end = Math.min(start + PAGE, value.length());
            if (end < value.length()) end = boundary(end);
            ends.add(end);
            start = end;
        } while (start < value.length());
    }

    // 只在本页后半段寻找换行，避免无换行的大文件每页都回扫到开头。
    // 强制分页不能拆开 UTF-16 代理对或 Windows 换行符。
    private int boundary(int end) {
        for (int i = end - 1; i >= end - PAGE / 2; i--)
            if (value.charAt(i) == '\n') return i + 1;
        char last = value.charAt(end - 1);
        return Character.isHighSurrogate(last) || (last == '\r' && value.charAt(end) == '\n') ? end - 1 : end;
    }

    int count() { return ends.size(); }

    /** 仅在翻页时按需切出当前页，空文本始终有一页。 */
    String page(int index) {
        return value.substring(index == 0 ? 0 : ends.get(index - 1), ends.get(index));
    }

    private static String decodeText(byte[] data) throws CharacterCodingException {
        ByteBuffer input = ByteBuffer.wrap(data);
        if (data.length >= 2 && (input.getShort(0) == (short) 0xfeff || input.getShort(0) == (short) 0xfffe))
            return StandardCharsets.UTF_16.newDecoder().decode(input).toString();
        boolean bom = data.length >= 3 && data[0] == (byte) 0xef && data[1] == (byte) 0xbb && data[2] == (byte) 0xbf;
        if (bom) input.position(3);
        try {
            return StandardCharsets.UTF_8.newDecoder().decode(input).toString();
        } catch (CharacterCodingException invalid) {
            // 无标记的旧版中文文本允许 GB18030；声明了 UTF-8 的损坏文本不猜测编码。
            if (bom) throw invalid;
            return Charset.forName("GB18030").newDecoder().decode(ByteBuffer.wrap(data)).toString();
        }
    }
}
