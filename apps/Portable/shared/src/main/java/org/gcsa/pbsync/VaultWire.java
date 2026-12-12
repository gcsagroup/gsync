package org.gcsa.pbsync;

// 四端统一的 Protobuf 值协议，字段编号见 docs/format/vault-value.proto。仅接受有界的完整值。
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.math.BigInteger;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;

public final class VaultWire {
    private static final int LIMIT = 2 * 1024 * 1024;
    private VaultWire() {}

    /** 以单一类型编码每个字段，正文与密码均由上层在加密后持久化。 */
    public static byte[] encode(Object value) throws Exception { return write(value, 0); }
    /** 保留超出 long 正值范围的无符号整数，拒绝重复字段、截断及过深的递归。 */
    public static Object decode(byte[] bytes) throws Exception {
        require(bytes.length <= LIMIT);
        return read(ByteBuffer.wrap(bytes), 0, new int[]{100000});
    }

    private static void require(boolean valid) throws IOException {
        if (!valid) throw new IOException("保险库二进制字段无效或过大。");
    }
    private static void number(ByteArrayOutputStream out, long n) {
        while ((n & ~127L) != 0) { out.write((int)n | 128); n >>>= 7; }
        out.write((int)n);
    }
    private static void field(ByteArrayOutputStream out, int tag, byte[] data) throws IOException {
        require(data.length <= LIMIT && out.size() <= LIMIT - data.length);
        out.write(tag); number(out, data.length); out.write(data, 0, data.length);
    }
    private static byte[] write(Object value, int depth) throws Exception {
        require(depth <= 32);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        if (value == null || value == JSONObject.NULL) { out.write(64); out.write(1); }
        else if (value instanceof String s) field(out, 10, s.getBytes(StandardCharsets.UTF_8));
        else if (value instanceof Boolean b) { out.write(32); out.write(b ? 1 : 0); }
        else if (value instanceof byte[] bytes) field(out, 42, bytes);
        else if (value instanceof BigInteger n) {
            require(n.signum() >= 0 && n.bitLength() <= 64);
            out.write(16); number(out, n.longValue());
        } else if (value instanceof Integer || value instanceof Long || value instanceof Short) {
            long n = ((Number)value).longValue();
            out.write(n < 0 ? 24 : 16); number(out, n < 0 ? (n << 1) ^ (n >> 63) : n);
        } else if (value instanceof JSONArray array) {
            ByteArrayOutputStream content = new ByteArrayOutputStream();
            for (int i=0; i<array.length(); i++) field(content, 10, write(array.get(i), depth+1));
            field(out, 50, content.toByteArray());
        } else if (value instanceof JSONObject object) {
            var keys = new ArrayList<String>();
            object.keys().forEachRemaining(keys::add);
            Collections.sort(keys);
            ByteArrayOutputStream content = new ByteArrayOutputStream();
            for (String key : keys) {
                ByteArrayOutputStream pair = new ByteArrayOutputStream();
                field(pair, 10, key.getBytes(StandardCharsets.UTF_8));
                field(pair, 18, write(object.get(key), depth+1));
                field(content, 10, pair.toByteArray());
            }
            field(out, 58, content.toByteArray());
        } else throw new IOException("保险库字段类型不受支持。");
        require(out.size() <= LIMIT);
        return out.toByteArray();
    }
    private static long number(ByteBuffer in) throws IOException {
        long n=0;
        for (int shift=0; shift<64; shift+=7) {
            require(in.hasRemaining());
            int b=in.get() & 255;
            require(shift != 63 || b <= 1);
            n |= (long)(b & 127) << shift;
            if (b < 128) return n;
        }
        throw new IOException("保险库整数溢出。");
    }
    private static ByteBuffer block(ByteBuffer in) throws IOException {
        long len=number(in);
        require(len >= 0 && len <= in.remaining());
        ByteBuffer sub=in.slice();
        sub.limit((int)len); in.position(in.position()+(int)len);
        return sub;
    }
    private static String text(ByteBuffer bytes) throws IOException {
        return StandardCharsets.UTF_8.newDecoder().decode(bytes).toString();
    }
    private static Object read(ByteBuffer in, int depth, int[] budget) throws Exception {
        require(depth <= 32 && --budget[0] >= 0);
        long tag = number(in);
        require(tag > 0 && tag <= 64);
        Object result;
        switch ((int)tag) {
            case 10 -> result=text(block(in));
            case 16 -> { long n=number(in); result=n>=0 ? n : new BigInteger(Long.toUnsignedString(n)); }
            case 24 -> { long n=number(in); result=(n >>> 1) ^ -(n & 1); }
            case 32 -> { long n=number(in); require(n==0 || n==1); result=n==1; }
            case 64 -> { require(number(in)==1); result=JSONObject.NULL; }
            case 42 -> { ByteBuffer data=block(in); byte[] bytes=new byte[data.remaining()]; data.get(bytes); result=bytes; }
            case 50,58 -> {
                ByteBuffer items=block(in);
                JSONArray list=new JSONArray();
                JSONObject map=new JSONObject();
                while(items.hasRemaining()) {
                    require(number(items)==10);
                    ByteBuffer entry=block(items);
                    if(tag==50) list.put(read(entry,depth+1,budget));
                    else {
                        require(number(entry)==10);
                        String key=text(block(entry));
                        require(!map.has(key) && number(entry)==18);
                        map.put(key,read(block(entry),depth+1,budget));
                        require(!entry.hasRemaining());
                    }
                }
                result=tag==50 ? list : map;
            }
            default -> throw new IOException("不支持的保险库字段编号。");
        }
        require(!in.hasRemaining());
        return result;
    }
}
