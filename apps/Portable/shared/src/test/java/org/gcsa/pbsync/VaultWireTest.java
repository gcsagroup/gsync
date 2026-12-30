package org.gcsa.pbsync;

import java.io.IOException;
import org.json.JSONArray;
import org.json.JSONObject;
import org.junit.Test;
import static org.junit.Assert.*;

/** 线格式的键和值都必须可逆。这里只构造内存数据，不连接真实远端。 */
public class VaultWireTest {
    @Test public void rejectsLossyTextAndPreservesBinary() throws Exception {
        String bad = String.valueOf((char)0xd800);
        assertThrows(IOException.class, () -> VaultWire.encode(bad));
        assertThrows(IOException.class, () -> VaultWire.encode(new JSONObject().put(bad, 1)));
        assertThrows(IOException.class, () -> VaultWire.decode(new byte[]{10, 2, (byte)0xc0, (byte)0x80}));
        var value = new JSONObject().put("目录😀", new JSONArray().put("零\u0000尾").put(Long.MIN_VALUE));
        var restored = (JSONObject)VaultWire.decode(VaultWire.encode(value));
        assertEquals(value.toString(), restored.toString());
        byte[] raw = {(byte)0xff, 0};
        assertArrayEquals(raw, (byte[])VaultWire.decode(VaultWire.encode(raw)));
    }

    /** 根容器也占一个节点，限制包含长度前缀。禁止生成解码器无法回读的对象。 */
    @Test public void countsContainersAndFieldHeaders() throws Exception {
        JSONArray rows = new JSONArray();
        for (int i = 0; i < 99999; ++i) rows.put(false);
        assertEquals(99999, ((JSONArray)VaultWire.decode(VaultWire.encode(rows))).length());
        rows.put(false);
        assertThrows(IOException.class, () -> VaultWire.encode(rows));
        rows.remove(0);
        assertThrows(IOException.class, () -> VaultWire.encode(new JSONArray().put(rows)));
        int limit = 2 * 1024 * 1024;
        assertEquals(limit, VaultWire.encode(new byte[limit - 4]).length);
        assertThrows(IOException.class, () -> VaultWire.encode(new byte[limit - 3]));
    }
}
