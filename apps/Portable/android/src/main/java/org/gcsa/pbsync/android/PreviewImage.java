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
    private final PreviewViewport viewport;

    PreviewImage(Context context, Bitmap bitmap, String description) {
        super(context);
        setScaleType(ScaleType.MATRIX);
        setImageBitmap(bitmap);
        viewport = new PreviewViewport(getDrawable().getIntrinsicWidth(), getDrawable().getIntrinsicHeight());
        setContentDescription(description);
        setSaveEnabled(false);
        pinch = new ScaleGestureDetector(context, new ScaleGestureDetector.SimpleOnScaleGestureListener() {
            private float x, y;
            @Override public boolean onScaleBegin(ScaleGestureDetector detector) {
                x = detector.getFocusX();
                y = detector.getFocusY();
                return true;
            }
            @Override public boolean onScale(ScaleGestureDetector detector) {
                float nextX = detector.getFocusX(), nextY = detector.getFocusY();
                viewport.scaleTo(viewport.zoom() * detector.getScaleFactor(), x, y, nextX, nextY);
                x = nextX;
                y = nextY;
                position();
                return true;
            }
        });
        drag = new GestureDetector(context, new GestureDetector.SimpleOnGestureListener() {
            @Override public boolean onDown(MotionEvent event) { return true; }
            @Override public boolean onDoubleTap(MotionEvent event) {
                float x = event.getX(), y = event.getY();
                viewport.scaleTo(viewport.zoom() > 1 ? 1 : 2.5f, x, y, x, y);
                position();
                return true;
            }
            @Override public boolean onScroll(MotionEvent start, MotionEvent end, float dx, float dy) {
                if (!pinch.isInProgress()) {
                    viewport.drag(dx, dy);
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
        viewport.resize(w, h);
        position();
    }

    private void position() {
        transform.setScale(viewport.factor(), viewport.factor());
        transform.postTranslate(viewport.left(), viewport.top());
        setImageMatrix(transform);
    }
}
