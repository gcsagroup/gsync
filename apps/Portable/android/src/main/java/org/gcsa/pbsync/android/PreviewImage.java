package org.gcsa.pbsync.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Matrix;
import android.view.GestureDetector;
import android.view.MotionEvent;
import android.view.ScaleGestureDetector;
import android.widget.ImageView;

/** 图片和 PDF 当前页共用的只读画布。缩放只改变显示矩阵，不按手势重复解码。 */
final class PreviewImage extends ImageView {
    private final Matrix transform = new Matrix();
    private final ScaleGestureDetector pinch;
    private final GestureDetector drag;
    private float zoom = 1, left, top, fit;

    PreviewImage(Context context, Bitmap bitmap, String description) {
        super(context);
        setScaleType(ScaleType.MATRIX);
        setImageBitmap(bitmap);
        setContentDescription(description);
        setSaveEnabled(false);
        pinch = new ScaleGestureDetector(context, new ScaleGestureDetector.SimpleOnScaleGestureListener() {
            @Override public boolean onScale(ScaleGestureDetector detector) {
                scale(zoom * detector.getScaleFactor(), detector.getFocusX(), detector.getFocusY());
                return true;
            }
        });
        drag = new GestureDetector(context, new GestureDetector.SimpleOnGestureListener() {
            @Override public boolean onDown(MotionEvent event) { return true; }
            @Override public boolean onDoubleTap(MotionEvent event) {
                scale(zoom > 1 ? 1 : 2.5f, event.getX(), event.getY());
                return true;
            }
            @Override public boolean onScroll(MotionEvent start, MotionEvent end, float dx, float dy) {
                if (!pinch.isInProgress()) {
                    left -= dx;
                    top -= dy;
                    position();
                }
                return true;
            }
        });
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        pinch.onTouchEvent(event);
        drag.onTouchEvent(event);
        return true;
    }

    @Override protected void onSizeChanged(int w, int h, int oldWidth, int oldHeight) {
        super.onSizeChanged(w, h, oldWidth, oldHeight);
        zoom = 1;
        fit = Math.min((float) w / getDrawable().getIntrinsicWidth(), (float) h / getDrawable().getIntrinsicHeight());
        position();
    }

    // 保持手指下的内容不动，缩小时把比视口短的一边重新居中。
    private void scale(float value, float x, float y) {
        float next = Math.max(1, Math.min(6, value));
        left = x + (left - x) * next / zoom;
        top = y + (top - y) * next / zoom;
        zoom = next;
        position();
    }

    private void position() {
        float factor = fit * zoom;
        left = clamp(left, getWidth() - getDrawable().getIntrinsicWidth() * factor);
        top = clamp(top, getHeight() - getDrawable().getIntrinsicHeight() * factor);
        transform.setScale(factor, factor);
        transform.postTranslate(left, top);
        setImageMatrix(transform);
    }

    private static float clamp(float start, float space) {
        return space >= 0 ? space / 2 : Math.min(0, Math.max(space, start));
    }
}
