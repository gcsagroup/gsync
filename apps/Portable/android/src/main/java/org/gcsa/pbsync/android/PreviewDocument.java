package org.gcsa.pbsync.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.ImageDecoder;
import android.graphics.pdf.PdfRenderer;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.ParcelFileDescriptor;
import android.os.ProxyFileDescriptorCallback;
import android.os.storage.StorageManager;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.Charset;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/** 单个预览窗口的只读文档。打开、翻页和释放在同一后台队列内执行，不把明文交给外部查看器。 */
final class PreviewDocument implements AutoCloseable {
    private static final int MAX_EDGE = 2560;
    private static final int TEXT_PAGE = 16 * 1024;
    private PdfRenderer pdf;
    private Bitmap image;
    private final List<String> text = new ArrayList<>();

    private enum Kind { IMAGE, PDF, TEXT, UNKNOWN }

    private static Kind kind(String name) {
        int dot = name.lastIndexOf('.');
        if (dot < 0) return Kind.UNKNOWN;
        return switch (name.substring(dot + 1).toLowerCase(Locale.ROOT)) {
            case "png", "jpg", "jpeg", "gif", "webp", "bmp", "heic", "heif", "avif" -> Kind.IMAGE;
            case "pdf" -> Kind.PDF;
            case "txt" -> Kind.TEXT;
            default -> Kind.UNKNOWN;
        };
    }

    /** 只用扩展名决定入口，实际格式由解码器验证。 */
    static boolean supports(String name) { return kind(name) != Kind.UNKNOWN; }

    /** 仅图片在卡片可见时读取缩略图，文档和未知格式不自动读取正文。 */
    static boolean isImage(String name) { return kind(name) == Kind.IMAGE; }

    /** 缩略图只在当前窗口内使用。与大图共用降采样策略，解码失败也要清除输入。 */
    static Bitmap thumbnail(byte[] data) throws IOException {
        try { return decodeImage(data, 216); }
        finally { Arrays.fill(data, (byte) 0); }
    }

    private static Bitmap decodeImage(byte[] data, int edge) throws IOException {
        return ImageDecoder.decodeBitmap(ImageDecoder.createSource(ByteBuffer.wrap(data)),
            (decoder, info, source) -> {
                int width = info.getSize().getWidth(), height = info.getSize().getHeight();
                double factor = Math.min(1, scale(width, height, edge));
                decoder.setTargetSize(scaled(width, factor), scaled(height, factor));
                decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
            });
    }

    /** 接管一次性读取的字节。失败时同样释放已创建的渲染器并清空输入。 */
    static PreviewDocument open(Context context, String name, byte[] data) throws IOException {
        PreviewDocument doc = new PreviewDocument();
        try {
            switch (kind(name)) {
                case IMAGE -> doc.image = decodeImage(data, MAX_EDGE);
                case PDF -> {
                    doc.pdf = openPdf(context, data);
                    if (doc.pdf.getPageCount() < 1) throw new IOException("PDF 没有可显示的页面");
                }
                case TEXT -> doc.paginate(decodeText(data));
                case UNKNOWN -> throw new IOException("暂不支持此格式");
            }
            return doc;
        } catch (Exception | OutOfMemoryError error) {
            doc.close();
            throw error;
        } finally {
            Arrays.fill(data, (byte) 0);
        }
    }

    /** 限制单次解码像素数和长边，长图或大页面不会按原始尺寸申请整张位图。 */
    private static double scale(int width, int height, int edge) {
        return Math.min((double) edge / Math.max(width, height),
            Math.sqrt(4_000_000d / ((double) width * height)));
    }

    private static int scaled(int value, double scale) { return Math.max(1, (int) (value * scale)); }

    // PdfRenderer 需要可定位的描述符。所有支持的系统都用只读代理从内存按需取字节；
    // 读取回调不能和正在等待数据的渲染任务共用线程，否则翻页会互相等待。
    private static PdfRenderer openPdf(Context context, byte[] data) throws IOException {
        StorageManager storage = context.getSystemService(StorageManager.class);
        HandlerThread reader = new HandlerThread("pdf-preview");
        byte[] bytes = data.clone();
        reader.start();
        ProxyFileDescriptorCallback callback = new ProxyFileDescriptorCallback() {
            @Override public long onGetSize() { return bytes.length; }
            @Override public int onRead(long offset, int size, byte[] buffer) {
                if (offset < 0 || offset >= bytes.length) return 0;
                int count = Math.min(size, bytes.length - (int) offset);
                System.arraycopy(bytes, (int) offset, buffer, 0, count);
                return count;
            }
            @Override public void onRelease() {
                Arrays.fill(bytes, (byte) 0);
                reader.quitSafely();
            }
        };
        ParcelFileDescriptor source;
        try {
            source = storage.openProxyFileDescriptor(ParcelFileDescriptor.MODE_READ_ONLY,
                callback, new Handler(reader.getLooper()));
        } catch (Exception | OutOfMemoryError error) {
            callback.onRelease();
            throw error;
        }
        // 构造成功后描述符归 PdfRenderer；加密、损坏等构造失败路径由调用方关闭。
        try {
            return new PdfRenderer(source);
        } catch (Exception | OutOfMemoryError error) {
            source.close();
            throw error;
        }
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

    // 限制一次排版的文本量，优先按换行分页，超长行不能拆开代理对或丢失内容。
    private void paginate(String value) throws IOException {
        if (value.indexOf('\0') >= 0) throw new IOException("不是可读文本");
        int start = 0;
        do {
            int end = Math.min(start + TEXT_PAGE, value.length());
            if (end < value.length()) {
                int newline = value.lastIndexOf('\n', end - 1);
                if (newline >= start + TEXT_PAGE / 2) end = newline + 1;
                else if (Character.isHighSurrogate(value.charAt(end - 1))) end--;
            }
            text.add(value.substring(start, end));
            start = end;
        } while (start < value.length());
    }

    int count() { return pdf != null ? pdf.getPageCount() : Math.max(1, text.size()); }

    /** 每次仅交付当前页，位图由窗口持有至换页或关闭。 */
    record Page(Bitmap bitmap, String text) {}

    Page page(int index) {
        if (index < 0 || index >= count()) throw new IndexOutOfBoundsException();
        if (pdf == null) return new Page(image, text.isEmpty() ? null : text.get(index));
        try (PdfRenderer.Page page = pdf.openPage(index)) {
            int width = page.getWidth(), height = page.getHeight();
            double scale = scale(width, height, MAX_EDGE);
            Bitmap bitmap = Bitmap.createBitmap(scaled(width, scale), scaled(height, scale), Bitmap.Config.ARGB_8888);
            bitmap.eraseColor(Color.WHITE);
            page.render(bitmap, null, null, PdfRenderer.Page.RENDER_MODE_FOR_DISPLAY);
            return new Page(bitmap, null);
        }
    }

    @Override public void close() {
        image = null;
        text.clear();
        if (pdf != null) {
            pdf.close();
            pdf = null;
        }
    }
}
