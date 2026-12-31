package org.gcsa.pbsync.android;

import android.content.Context;
import android.graphics.Typeface;
import android.graphics.fonts.Font;
import android.graphics.fonts.FontFamily;
import android.os.Build;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.Map;

/** 为文字层的每个 Unicode 字符分配独立字形，避免系统字体把「日」回写成「⽇」。 */
final class PdfSelectionFont {
    private final PdfFontTemplate template;
    private final File cache;
    private final Map<Integer, Typeface> fonts = new HashMap<>();

    PdfSelectionFont(Context owner) throws IOException {
        cache = owner.getCacheDir();
        try (InputStream in = owner.getResources().openRawResource(R.raw.pdf_text_font)) {
            ByteArrayOutputStream bytes = new ByteArrayOutputStream();
            byte[] buffer = new byte[4096];
            int count;
            while ((count = in.read(buffer)) != -1) bytes.write(buffer, 0, count);
            template = new PdfFontTemplate(bytes.toByteArray());
        }
    }

    /** 每 256 个码位共用一个字形映射。Android 10 起直接交给字体引擎，避免绘制时反复写入缓存目录。 */
    Typeface forCodePoint(int codePoint) throws IOException {
        int first = codePoint & ~255;
        Typeface font = fonts.get(first);
        if (font != null) return font;
        if (Build.VERSION.SDK_INT >= 29) {
            Font mapped = new Font.Builder(template.map(first, true)).build();
            font = new Typeface.CustomFallbackBuilder(new FontFamily.Builder(mapped).build()).build();
        } else {
            font = fromFile(template.map(first, false).array());
        }
        fonts.put(first, font);
        return font;
    }

    // Android 9 没有公开的内存字体构建接口，文件仅在应用私有缓存中短暂存在。
    private Typeface fromFile(byte[] data) throws IOException {
        File temp = File.createTempFile("pdf-selection-", ".ttf", cache);
        try {
            Files.write(temp.toPath(), data);
            return Typeface.createFromFile(temp);
        } finally {
            Files.deleteIfExists(temp.toPath());
        }
    }
}
