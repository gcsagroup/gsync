package org.gcsa.pbsync;

// 附件上限与现有条目一致。摘要核验先于交付调用方，旧修订继续引用原块。
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.security.MessageDigest;
import java.util.*;

public final class AttachmentBlocks {
    public static final int WIDTH=262144, MAX=10*1024*1024;
    private AttachmentBlocks() {}
    private static String hash(byte[] bytes) throws Exception {
        byte[] digest=MessageDigest.getInstance("SHA-256").digest(bytes);
        StringBuilder out=new StringBuilder(64);
        for(byte b:digest) out.append(Character.forDigit((b&255)>>>4,16)).append(Character.forDigit(b&15,16));
        return out.toString();
    }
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
    public static byte[] read(RevisionBackend store,JSONObject metadata) throws Exception {
        int size=metadata.optInt("remoteSize",0); JSONArray chunks=metadata.getJSONArray("chunks");
        if(size<0 || size>MAX || chunks.length()!=(size+WIDTH-1)/WIDTH) throw new IOException("附件块清单无效。");
        ByteArrayOutputStream output=new ByteArrayOutputStream(size);
        for(int i=0;i<chunks.length();i++) {
            JSONObject part=chunks.getJSONObject(i);
            byte[] block=store.getChunk(part.getString("digest"),part.getString("ref"));
            if(block.length!=Math.min(WIDTH,size-output.size()) || block.length!=part.getInt("size")) throw new IOException("附件块长度错误。");
            output.write(block);
        }
        byte[] data=output.toByteArray();
        if(!hash(data).equals(metadata.getString("digest"))) throw new IOException("附件校验失败。");
        return data;
    }
}
