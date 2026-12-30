package org.gcsa.pbsync;

import java.io.IOException;
import java.lang.reflect.Proxy;
import java.util.HashMap;
import java.util.Map;
import org.json.JSONObject;
import org.junit.Test;

import static org.junit.Assert.*;

/** 以合成的不可变块代替数据库和网络，核对读取次数及清单拒绝边界。 */
public class AttachmentBlocksTest {
    private final Map<String,byte[]> blocks=new HashMap<>();
    private int reads;
    private final RevisionBackend store=(RevisionBackend) Proxy.newProxyInstance(
        RevisionBackend.class.getClassLoader(), new Class<?>[]{RevisionBackend.class}, (proxy,method,args)->{
            String digest=(String)args[0];
            if(method.getName().equals("putChunk")) {
                blocks.put(digest,(byte[])args[1]);
                return digest;
            }
            if(!method.getName().equals("getChunk")) throw new AssertionError(method.getName());
            reads++;
            byte[] data=blocks.get(args[1]);
            if(data==null) throw new IOException("块缺失");
            AttachmentBlocks.verify(digest,data);
            return data;
        });

    /** 三个相同整块和一个短尾块只读取两次，引用变化后不可借用之前的缓存。 */
    @Test public void reusesVerifiedBlocksWithinOneRead() throws Exception {
        byte[] bytes=new byte[3*AttachmentBlocks.WIDTH+5];
        JSONObject metadata=AttachmentBlocks.create(store,"file","重复.bin",bytes,null);
        assertArrayEquals(bytes,AttachmentBlocks.read(store,metadata));
        assertEquals(2,reads);
        metadata.getJSONArray("chunks").getJSONObject(1).put("ref","missing");
        assertThrows(IOException.class,()->AttachmentBlocks.read(store,metadata));
    }

    /** 空文件允许省略长度，超宽和小数不能因截断成为合法长度。错误的尾块在下载前拦截。 */
    @Test public void validatesLengthsBeforeReading() throws Exception {
        JSONObject empty=AttachmentBlocks.create(store,"file","empty",new byte[0],null);
        assertArrayEquals(new byte[0],AttachmentBlocks.read(store,empty));
        for(Object invalid:new Object[]{1L<<32,0.5,"0",-1,JSONObject.NULL}) {
            empty.put("remoteSize",invalid);
            assertThrows(IOException.class,()->AttachmentBlocks.read(store,empty));
        }
        JSONObject data=AttachmentBlocks.create(store,"file","two",new byte[AttachmentBlocks.WIDTH+1],null);
        data.getJSONArray("chunks").getJSONObject(1).put("size",(1L<<32)+1);
        assertThrows(IOException.class,()->AttachmentBlocks.read(store,data));
        assertEquals(0,reads);
    }
}
