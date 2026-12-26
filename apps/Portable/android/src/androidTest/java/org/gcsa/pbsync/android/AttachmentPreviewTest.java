package org.gcsa.pbsync.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.pdf.PdfDocument;
import java.io.ByteArrayOutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

import static org.gcsa.pbsync.android.VaultInteropTest.check;

/** 在 Android 真正的图片、PDF 解码器上验证预览，只构造内存样本，不申请用户文件权限。 */
final class AttachmentPreviewTest {
    private AttachmentPreviewTest() {}

    static void verify(Context context) throws Exception {
        check(PreviewDocument.supports("图片.JpG") && !PreviewDocument.supports("图片.jpg.zip"), "预览类型识别错误");
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        Bitmap large = Bitmap.createBitmap(3200, 400, Bitmap.Config.ARGB_8888);
        large.eraseColor(Color.BLUE);
        large.compress(Bitmap.CompressFormat.PNG, 100, out);
        large.recycle();
        byte[] input = out.toByteArray();
        try (var image = PreviewDocument.open(context, "图.PNG", input)) {
            Bitmap display = image.page(0).bitmap();
            check(display.getWidth() <= 2560 && display.getPixel(20, 20) == Color.BLUE, "大图未限制尺寸或颜色错误");
            check(Arrays.equals(input, new byte[input.length]), "预览后仍持有原始图片");
        }

        // 两页使用不同的纯色以检查真实翻页，不能只校验页数或重复显示第一页。
        out.reset();
        PdfDocument fixture = new PdfDocument();
        try {
            for (int i = 0; i < 2; i++) {
                var page = fixture.startPage(new PdfDocument.PageInfo.Builder(240, 320, i + 1).create());
                page.getCanvas().drawColor(i == 0 ? Color.RED : Color.GREEN);
                fixture.finishPage(page);
            }
            fixture.writeTo(out);
        } finally {
            fixture.close();
        }
        try (var pdf = PreviewDocument.open(context, "行程.pdf", out.toByteArray())) {
            check(pdf.count() == 2 && pdf.page(0).bitmap().getPixel(50, 50) == Color.RED
                && pdf.page(1).bitmap().getPixel(50, 50) == Color.GREEN, "PDF 翻页失败");
        }

        // 文本跨页边界不拆开代理对，保留 BOM 后的首字、空行和换行符。
        char[] row = new char[16383];
        Arrays.fill(row, '中');
        String text = new String(row) + "🌟\n\n末行";
        try (var doc = PreviewDocument.open(context, "文本.TXT", ("\ufeff" + text).getBytes(StandardCharsets.UTF_8))) {
            check(doc.count() == 2 && doc.page(0).text().length() == row.length
                && text.equals(doc.page(0).text() + doc.page(1).text()), "长文本内容有丢失");
        }
        try (var doc = PreviewDocument.open(context, "备注.txt", "中文".getBytes(StandardCharsets.UTF_16))) {
            check("中文".equals(doc.page(0).text()), "UTF-16 解码错误");
        }
        try (var doc = PreviewDocument.open(context, "空.txt", new byte[0])) {
            check(doc.page(0).text().isEmpty(), "空文件预览失败");
        }
        for (String broken : new String[]{"坏.pdf", "坏.png", "坏.txt", "未知.zip"}) {
            byte[] invalid = {1, 2, 0, 3};
            try (var ignored = PreviewDocument.open(context, broken, invalid)) {
                throw new AssertionError("误接受损坏或不支持的文件");
            } catch (java.io.IOException | IllegalArgumentException failure) {
                check(Arrays.equals(invalid, new byte[4]), "失败后未清空明文");
            }
        }
    }
}
