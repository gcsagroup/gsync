package org.gcsa.pbsync.android;

/** 单张图片或一页 PDF 的显示几何。仅在主线程更新，不保留位图或在手势回调中分配对象。 */
final class PreviewViewport {
    private final int imageWidth, imageHeight;
    private int width, height;
    private float fit, zoom = 1, left, top;

    PreviewViewport(int imageWidth, int imageHeight) {
        if (imageWidth <= 0 || imageHeight <= 0) throw new IllegalArgumentException("图片尺寸无效");
        this.imageWidth = imageWidth;
        this.imageHeight = imageHeight;
    }

    float factor() { return fit * zoom; }
    float left() { return left; }
    float top() { return top; }
    float zoom() { return zoom; }

    // 分屏或控件重排时保留中心对应的图片位置。临时零尺寸不能覆盖最后一次有效几何。
    void resize(int w, int h) {
        if (w <= 0 || h <= 0) return;
        float nextFit = Math.min((float) w / imageWidth, (float) h / imageHeight);
        if (fit > 0) {
            float ratio = nextFit / fit;
            left = w / 2f + (left - width / 2f) * ratio;
            top = h / 2f + (top - height / 2f) * ratio;
        }
        width = w;
        height = h;
        fit = nextFit;
        constrain();
    }

    // 双指同时移动与缩放时，旧焦点下的内容应跟到新焦点；双击时两个焦点相同。
    void scaleTo(float value, float fromX, float fromY, float x, float y) {
        if (fit == 0 || !Float.isFinite(value) || value <= 0) return;
        float next = Math.max(1, Math.min(6, value));
        float ratio = next / zoom;
        float movedLeft = x + (left - fromX) * ratio;
        float movedTop = y + (top - fromY) * ratio;
        if (!Float.isFinite(movedLeft) || !Float.isFinite(movedTop)) return;
        left = movedLeft;
        top = movedTop;
        zoom = next;
        constrain();
    }

    void drag(float dx, float dy) {
        if (fit == 0 || !Float.isFinite(dx) || !Float.isFinite(dy)) return;
        left -= dx;
        top -= dy;
        constrain();
    }

    // 大图不露出边缘之外的空白，小于视口的方向固定居中。
    private void constrain() {
        left = clamp(left, width - imageWidth * factor());
        top = clamp(top, height - imageHeight * factor());
    }

    private static float clamp(float start, float space) {
        return space >= 0 ? space / 2 : Math.min(0, Math.max(space, start));
    }
}
