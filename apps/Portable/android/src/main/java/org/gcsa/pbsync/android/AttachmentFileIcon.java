package org.gcsa.pbsync.android;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Typeface;
import android.view.View;
import java.util.Locale;

/** 文档卡片的折角文件图标。只根据末尾扩展名绘制，不打开文件或请求系统关联应用。 */
final class AttachmentFileIcon extends View {
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path page = new Path();
    private final Path fold = new Path();
    private final String type;
    private final int color;

    AttachmentFileIcon(Context context, String name) {
        super(context);
        // 文件名已由卡片读出。未知、过长或含控制字符的后缀统一使用普通文件标记。
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        int dot = name.lastIndexOf('.');
        String suffix = dot < 0 ? "" : name.substring(dot + 1);
        type = suffix.matches("[a-zA-Z0-9]{1,5}") ? suffix.toUpperCase(Locale.ROOT) : "FILE";
        color = switch (type) {
            case "PDF" -> 0xffce3f39;
            case "TXT" -> 0xff3268b6;
            case "ZIP", "RAR", "7Z" -> 0xff98601c;
            default -> LibraryUi.MUTED;
        };
        paint.setTypeface(Typeface.DEFAULT_BOLD);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(type.length() > 3 ? 10 : 13);

        // 统一在 64 × 64 的坐标系内构造图形，缩放时保持纸张、折角和类型标签的比例。
        page.moveTo(18, 3);
        page.lineTo(40, 3);
        page.lineTo(55, 18);
        page.lineTo(55, 55);
        page.quadTo(55, 61, 49, 61);
        page.lineTo(18, 61);
        page.quadTo(12, 61, 12, 55);
        page.lineTo(12, 9);
        page.quadTo(12, 3, 18, 3);
        page.close();
        fold.moveTo(40, 3);
        fold.lineTo(40, 14);
        fold.quadTo(40, 18, 44, 18);
        fold.lineTo(55, 18);
        fold.close();
    }

    @Override protected void onDraw(Canvas canvas) {
        float scale = Math.min(getWidth(), getHeight()) / 64f;
        canvas.save();
        canvas.translate((getWidth() - 64 * scale) / 2, (getHeight() - 64 * scale) / 2);
        canvas.scale(scale, scale);
        paint.setColor(color);
        paint.setAlpha(35);
        canvas.drawPath(page, paint);
        paint.setAlpha(120);
        canvas.drawPath(fold, paint);
        canvas.drawRoundRect(20, 22, 45, 25, 1.5f, 1.5f, paint);
        canvas.drawRoundRect(20, 29, 37, 32, 1.5f, 1.5f, paint);
        paint.setAlpha(255);
        canvas.drawRoundRect(6, 36, 49, 55, 4, 4, paint);
        paint.setColor(LibraryUi.SURFACE);
        canvas.drawText(type, 27.5f, 45.5f - (paint.ascent() + paint.descent()) / 2, paint);
        canvas.restore();
    }
}
