package org.gcsa.pbsync.android;

import java.io.IOException;
import java.nio.ByteBuffer;

/** 只处理应用内置的单组 format 12 字体。模板由调用方移交，不解析网页提供的字体。 */
final class PdfFontTemplate {
    private final byte[] template;
    private final int cmapEntry, head, group;

    PdfFontTemplate(byte[] template) throws IOException {
        this.template = template;
        ByteBuffer data = ByteBuffer.wrap(template);
        try {
            cmapEntry = table(data, 0x636d6170); // cmap
            head = data.getInt(table(data, 0x68656164) + 8); // head
            int cmap = data.getInt(cmapEntry + 8);
            int format12 = cmap + data.getInt(cmap + 8);
            if (data.getShort(format12) != 12 || data.getInt(format12 + 12) != 1)
                throw new IOException("PDF 选区字体映射无效");
            group = format12 + 16;
        } catch (IndexOutOfBoundsException error) {
            throw new IOException("PDF 选区字体表不完整", error);
        }
    }

    /** 字体引擎可能保留缓冲区引用，因此每组都拥有独立副本，返回时位置固定在起点。 */
    ByteBuffer map(int first, boolean direct) {
        ByteBuffer data = direct ? ByteBuffer.allocateDirect(template.length) : ByteBuffer.allocate(template.length);
        data.put(template).rewind();
        data.putInt(group, first);
        data.putInt(group + 4, first + 255);
        data.putInt(cmapEntry + 4, checksum(data, data.getInt(cmapEntry + 8), data.getInt(cmapEntry + 12)));
        data.putInt(head + 8, 0);
        data.putInt(head + 8, 0xb1b0afba - checksum(data, 0, data.capacity()));
        return data;
    }

    private static int table(ByteBuffer data, int tag) throws IOException {
        for (int i = 0; i < data.getShort(4); i++) {
            int entry = 12 + 16 * i;
            if (data.getInt(entry) == tag) return entry;
        }
        throw new IOException("PDF 选区字体表不完整");
    }

    private static int checksum(ByteBuffer data, int offset, int length) {
        int sum = 0;
        for (int i = offset; i < offset + length; i += 4) sum += data.getInt(i);
        return sum;
    }
}
