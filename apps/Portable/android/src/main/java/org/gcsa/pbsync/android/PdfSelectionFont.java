package org.gcsa.pbsync.android;

import android.content.Context;
import android.graphics.Typeface;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.Map;

/** 为文字层的每个 Unicode 字符分配独立字形，避免系统字体把「日」回写成「⽇」。 */
final class PdfSelectionFont {
    private final byte[] template;
    private final File cache;
    private final int cmapEntry, head, group;
    private final Map<Integer, Typeface> fonts = new HashMap<>();

    PdfSelectionFont(Context owner) throws IOException {
        cache = owner.getCacheDir();
        try (InputStream in = owner.getResources().openRawResource(R.raw.pdf_text_font)) {
            ByteArrayOutputStream bytes = new ByteArrayOutputStream();
            byte[] buffer = new byte[4096];
            int count;
            while ((count = in.read(buffer)) != -1) bytes.write(buffer, 0, count);
            template = bytes.toByteArray();
        }
        ByteBuffer data = ByteBuffer.wrap(template).order(ByteOrder.BIG_ENDIAN);
        cmapEntry = table(data, 0x636d6170); // cmap
        head = data.getInt(table(data, 0x68656164) + 8); // head
        int cmap = data.getInt(cmapEntry + 8);
        int format12 = cmap + data.getInt(cmap + 8);
        if (data.getShort(format12) != 12 || data.getInt(format12 + 12) != 1)
            throw new IOException("PDF 选区字体映射无效");
        group = format12 + 16;
    }

    Typeface forCodePoint(int codePoint) throws IOException {
        int first = codePoint & ~255;
        Typeface font = fonts.get(first);
        if (font != null) return font;
        ByteBuffer data = ByteBuffer.wrap(template.clone()).order(ByteOrder.BIG_ENDIAN);
        data.putInt(group, first);
        data.putInt(group + 4, first + 255);
        data.putInt(cmapEntry + 4, checksum(data, data.getInt(cmapEntry + 8), data.getInt(cmapEntry + 12)));
        data.putInt(head + 8, 0);
        data.putInt(head + 8, 0xb1b0afba - checksum(data, 0, data.capacity()));
        File temp = File.createTempFile("pdf-selection-", ".ttf", cache);
        try {
            Files.write(temp.toPath(), data.array());
            font = Typeface.createFromFile(temp);
            fonts.put(first, font);
            return font;
        } finally {
            Files.deleteIfExists(temp.toPath());
        }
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
