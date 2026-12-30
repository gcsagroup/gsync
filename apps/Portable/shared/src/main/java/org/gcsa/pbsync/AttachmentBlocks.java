package org.gcsa.pbsync;

// 附件上限与现有条目一致。摘要核验先于交付调用方，旧修订继续引用原块。
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.IOException;
import java.security.MessageDigest;
import java.util.*;

/** 统一库的附件清单与正文转换。块引用只在所属后端有效，单次读取结束后不缓存明文。 */
public final class AttachmentBlocks {
    public static final int WIDTH=262144, MAX=10*1024*1024;
    private AttachmentBlocks() {}
    private static String hash(byte[] bytes) throws Exception {
        byte[] digest=MessageDigest.getInstance("SHA-256").digest(bytes);
        StringBuilder out=new StringBuilder(64);
        for(byte b:digest) out.append(Character.forDigit((b&255)>>>4,16)).append(Character.forDigit(b&15,16));
        return out.toString();
    }
    /** 由存储后端在交付不可变块前核对长度和内容身份。 */
    public static void verify(String digest,byte[] data) throws Exception {
        if(data.length==0 || data.length>WIDTH || !hash(data).equals(digest)) throw new IOException("附件块校验失败。");
    }
    static JSONObject create(RevisionBackend store,String id,String name,byte[] data,JSONObject prior) throws Exception {
        if(name.isEmpty() || name.getBytes(java.nio.charset.StandardCharsets.UTF_8).length>1024 || data.length>MAX)
            throw new VaultException("请检查附件名称，文件大小不能超过 10 MB。");
        Map<String,String> refs=new HashMap<>();
        JSONArray previous=prior==null?null:prior.optJSONArray("chunks");
        if(previous!=null) for(int i=0;i<previous.length();i++) {
            JSONObject part=previous.getJSONObject(i); refs.put(part.getString("digest"),part.getString("ref"));
        }
        JSONArray chunks=new JSONArray();
        for(int pos=0;pos<data.length;pos+=WIDTH) {
            byte[] block=Arrays.copyOfRange(data,pos,Math.min(data.length,pos+WIDTH));
            String digest=hash(block);
            if(!refs.containsKey(digest)) refs.put(digest,store.putChunk(digest,block));
            chunks.put(new JSONObject().put("digest",digest).put("size",block.length).put("ref",refs.get(digest)));
        }
        JSONObject result=new JSONObject().put("id",id).put("name",name).put("mediaType","application/octet-stream")
            .put("data","").put("digest",hash(data)).put("chunks",chunks);
        if(data.length>0) result.put("remoteSize",data.length);
        return result;
    }
    // JSON 的 optInt 会截断大整数并接受数字字符串。先按协议整数核对，再缩窄为数组下标。
    private static int length(Object value) throws IOException {
        if (!(value instanceof Integer || value instanceof Long)) throw new IOException("附件长度无效。");
        long size=((Number)value).longValue();
        if (size<0 || size>MAX) throw new IOException("附件长度无效。");
        return (int)size;
    }

    private record Chunk(String digest,String ref) {}

    /** 仅复用同一清单内具有相同摘要和引用的完整块。返回值由调用方接管，失败时清空已拼接的正文。 */
    public static byte[] read(RevisionBackend store,JSONObject metadata) throws Exception {
        int size=metadata.has("remoteSize")?length(metadata.get("remoteSize")):0;
        JSONArray chunks=metadata.getJSONArray("chunks");
        if(chunks.length()!=(size+WIDTH-1)/WIDTH) throw new IOException("附件块清单无效。");
        List<Chunk> parts=new ArrayList<>(chunks.length());
        for(int i=0;i<chunks.length();i++) {
            JSONObject part=chunks.getJSONObject(i);
            if(length(part.get("size"))!=Math.min(WIDTH,size-i*WIDTH)) throw new IOException("附件块长度错误。");
            parts.add(new Chunk(part.getString("digest"),part.getString("ref")));
        }
        byte[] data=new byte[size];
        Map<Chunk,Integer> offsets=new HashMap<>();
        try {
            int pos=0;
            for(Chunk part:parts) {
                int count=Math.min(WIDTH,size-pos);
                Integer previous=offsets.putIfAbsent(part,pos);
                if(previous==null) {
                    byte[] block=store.getChunk(part.digest(),part.ref());
                    if(block.length!=count) throw new IOException("附件块长度错误。");
                    System.arraycopy(block,0,data,pos,count);
                } else {
                    if(count!=WIDTH) throw new IOException("附件块长度错误。");
                    System.arraycopy(data,previous,data,pos,count);
                }
                pos+=count;
            }
            if(!hash(data).equals(metadata.getString("digest"))) throw new IOException("附件校验失败。");
            return data;
        } catch(Exception | Error failure) {
            Arrays.fill(data,(byte)0);
            throw failure;
        }
    }
}
