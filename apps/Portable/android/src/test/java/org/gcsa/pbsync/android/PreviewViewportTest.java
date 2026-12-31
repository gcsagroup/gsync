package org.gcsa.pbsync.android;

import org.junit.Test;
import static org.junit.Assert.*;

/** 纯几何测试，覆盖连续手势、临时空布局与图片边界，不依赖设备像素密度。 */
public class PreviewViewportTest {
    @Test public void followsMovingFocusAndPreservesCenterAcrossResize() {
        PreviewViewport view = new PreviewViewport(200, 200);
        view.resize(100, 100);
        view.scaleTo(3, 50, 50, 60, 40);
        assertEquals(-90, view.left(), .001);
        assertEquals(-110, view.top(), .001);
        view.resize(0, 0);
        view.resize(200, 200);
        assertEquals(3, view.factor(), .001);
        assertEquals(-180, view.left(), .001);
        assertEquals(-220, view.top(), .001);
    }

    @Test public void clampsDragAndRejectsInvalidGesture() {
        PreviewViewport view = new PreviewViewport(400, 200);
        view.resize(100, 100);
        assertEquals(25, view.top(), .001);
        view.scaleTo(10, 50, 50, 50, 50);
        view.drag(999, -999);
        view.scaleTo(Float.NaN, 0, 0, 0, 0);
        view.drag(Float.NaN, 8);
        assertEquals(6, view.zoom(), .001);
        assertEquals(-500, view.left(), .001);
        assertEquals(0, view.top(), .001);
        view.scaleTo(1, 20, 40, 20, 40);
        assertEquals(0, view.left(), .001);
        assertEquals(25, view.top(), .001);
    }
}
