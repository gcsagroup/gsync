package org.gcsa.pbsync;

// Android WebDAV 会话仅依赖对象传输。解密的索引与凭据随会话关闭释放，不接受本地文件路径。
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.util.*;
import javax.crypto.Cipher;
import javax.crypto.SecretKeyFactory;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.PBEKeySpec;
import javax.crypto.spec.SecretKeySpec;

public final class RemoteVault implements RevisionBackend {
    private final DavStorage dav;
    private final String id;
    private final byte[] salt,key;
    private JSONObject root;
    private String etag;
    private boolean writable;
    /** 条件提交缺少回执。调用方保留这个对象，只读核对同一个操作。 */
    public static final class Pending extends IOException {
        private final String operation;
        private final long base;
        Pending(String operation,long base,IOException cause) {
            super("保存结果待确认，请重连后核对。",cause);
            this.operation=operation;
            this.base=base;
        }
    }
    public boolean confirmed(Pending pending) throws Exception {
        refresh();
        JSONObject proof=root;
        for(int i=0;i<64 && proof.getLong("generation")>pending.base;i++) {
            if(pending.operation.equals(proof.getString("operation"))) return true;
            if(!proof.has("previous")) break;
            proof=block(proof.getString("previous"),"manifest-history");
        }
        return false;
    }
    private record Page(String hash,JSONObject value) {}
    private final Map<String,Page> cache=new HashMap<>();
    private static final String MANIFEST="manifest.pbv";

    /** 仅凭在线清单解锁，错误主密码、缺文件和认证失败都不会初始化新库。 */
    public RemoteVault(DavStorage dav,char[] password) throws Exception {
        this.dav=dav;
        var reply=dav.objectRequest(MANIFEST,null,null);
        check(reply.code()==200,"远端保险库不存在或无法访问。");
        JSONObject header=(JSONObject)VaultWire.decode(reply.data());
        id=header.getString("id"); salt=(byte[])header.get("salt");
        check(salt.length==32 && UUID.fromString(id).toString().equals(id),"保险库标识无效。");
        PBEKeySpec spec=new PBEKeySpec(password,salt,600000,256);
        try { key=SecretKeyFactory.getInstance("PBKDF2WithHmacSHA256").generateSecret(spec).getEncoded(); }
        finally { spec.clearPassword(); }
        try { install(reply,header); } catch(Exception e) { Arrays.fill(key,(byte)0); throw e; }
    }
    private static void check(boolean valid,String message) throws IOException { if(!valid) throw new IOException(message); }
    private static String hash(byte[] data) throws Exception {
        byte[] digest=MessageDigest.getInstance("SHA-256").digest(data);
        StringBuilder name=new StringBuilder(68);
        for(byte b:digest) name.append(Character.forDigit((b&255)>>>4,16)).append(Character.forDigit(b&15,16));
        return name+".pbo";
    }
    private static String slot(boolean books,String id) throws IOException {
        check(UUID.fromString(id).toString().equals(id),"条目标识无效。");
        return (books?"b/":"p/")+id.substring(0,2);
    }
    private Cipher cipher(int mode,String kind,byte[] iv) throws Exception {
        Cipher cipher=Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(mode,new SecretKeySpec(key,"AES"),new GCMParameterSpec(128,iv));
        cipher.updateAAD(("PBsync|2|"+id+"|1|"+kind).getBytes(StandardCharsets.UTF_8));
        return cipher;
    }
    private JSONObject unpack(byte[] sealed,String kind) throws Exception {
        check(sealed.length>=28,"远端密文不完整。");
        byte[] clear=cipher(Cipher.DECRYPT_MODE,kind,Arrays.copyOf(sealed,12)).doFinal(sealed,12,sealed.length-12);
        try { return (JSONObject)VaultWire.decode(clear); } finally { Arrays.fill(clear,(byte)0); }
    }
    private byte[] pack(JSONObject value,String kind) throws Exception {
        byte[] iv=new byte[12], clear=VaultWire.encode(value); new SecureRandom().nextBytes(iv);
        try {
            byte[] out=Arrays.copyOf(iv,clear.length+28);
            cipher(Cipher.ENCRYPT_MODE,kind,iv).doFinal(clear,0,clear.length,out,12);
            return out;
        } finally { Arrays.fill(clear,(byte)0); }
    }
    private void install(DavStorage.ObjectReply reply,JSONObject header) throws Exception {
        check(header.getInt("format")==2 && header.getInt("epoch")==1 && id.equals(header.getString("id")) &&
            Arrays.equals(salt,(byte[])header.get("salt")),"远端保险库身份已变化。");
        JSONObject next=unpack((byte[])header.get("sealed"),"manifest");
        check(next.getLong("generation")>=0 && next.getJSONObject("pages").length()<=512,"远端清单结构无效。");
        root=next; etag=reply.tag();
    }
    private void refresh() throws Exception {
        var reply=dav.objectRequest(MANIFEST,null,etag);
        if(reply.code()==304) return;
        check(reply.code()==200,"连接中断，无法核对远端版本。");
        install(reply,(JSONObject)VaultWire.decode(reply.data()));
    }
    private JSONObject block(String ref,String kind) throws Exception {
        var reply=dav.objectRequest(ref,null,null);
        check(reply.code()==200 && hash(reply.data()).equals(ref),"远端对象缺失或摘要错误。");
        return unpack(reply.data(),kind);
    }
    private String put(JSONObject value,String kind) throws Exception {
        byte[] bytes=pack(value,kind); String ref=hash(bytes);
        int code=dav.objectRequest(ref,bytes,null).code();
        if(code==412) {
            var found=dav.objectRequest(ref,null,null);
            check(found.code()==200 && Arrays.equals(found.data(),bytes),"远端对象摘要冲突。");
        } else check(code==201 || code==204,"上传远端对象失败。");
        return ref;
    }
    private JSONObject page(String slot) throws Exception {
        String h=root.getJSONObject("pages").optString(slot,"");
        if(h.isEmpty()) return new JSONObject();
        Page p=cache.get(slot);
        if(p==null || !h.equals(p.hash)) { p=new Page(h,block(h,"index/"+slot)); cache.put(slot,p); }
        return p.value;
    }
    public String name(){ return root.optString("name"); }
    public byte[] deviceKey(){ return key.clone(); }
    public long generation() throws Exception { refresh(); return root.getLong("generation"); }
    public long maxOrder(boolean books) throws Exception { return root.getJSONArray("max").getLong(books?0:1); }
    public JSONObject revision(boolean books,String id) throws Exception {
        refresh();
        String ref=page(slot(books,id)).getJSONObject(id).getString("hash");
        return block(ref,"entry/"+id).getJSONObject("revision");
    }
    private List<JSONObject> index(boolean books) throws Exception {
        refresh();
        List<JSONObject> rows=new ArrayList<>();
        for(Iterator<String> it=root.getJSONObject("pages").keys();it.hasNext();) {
            String slot=it.next();
            if(!slot.startsWith(books?"b/":"p/")) continue;
            JSONObject p=page(slot);
            for(Iterator<String> ids=p.keys();ids.hasNext();) rows.add(p.getJSONObject(ids.next()));
        }
        return rows;
    }
    public JSONArray current(boolean books) throws Exception {
        JSONArray rows=new JSONArray();
        for(JSONObject r:index(books)) rows.put(block(r.getString("hash"),"entry/"+r.getString("id")).getJSONObject("revision"));
        return rows;
    }
    public List<SpaceSession.Entry> entries(boolean books,boolean deleted) throws Exception {
        List<SpaceSession.Entry> rows=new ArrayList<>();
        for(JSONObject r:index(books)) if(r.getBoolean("deleted")==deleted) {
            String parent=r.optString("parent","");
            rows.add(new SpaceSession.Entry(r.getString("id"),r.getString("title"),r.getString("kind"),parent.isEmpty()?null:parent,
                r.getLong("order"),r.getString("url"),r.getString("username"),"","",deleted));
        }
        rows.sort(Comparator.comparingLong(SpaceSession.Entry::order).thenComparing(SpaceSession.Entry::id));
        return rows;
    }
    private void checkWrites() throws Exception {
        if(writable) return;
        byte[] probe=MessageDigest.getInstance("SHA-256").digest(salt); String ref=hash(probe);
        int first=dav.objectRequest(ref,probe,null).code();
        check(first==201 || first==204 || first==412,"服务拒绝条件探针。");
        check(dav.objectRequest(ref,probe,null).code()==412,"WebDAV 未执行仅创建条件，此连接只读。");
        int stale=dav.objectRequest(ref,probe,"\"pbsync-impossible-probe-tag\"").code();
        check(stale==412 || stale==428,"WebDAV 未拒绝过期提交，此连接只读。");
        writable=true;
    }
    private static int compare(JSONObject rev,JSONObject previous) throws Exception {
        JSONObject a=rev.getJSONObject("time"),b=previous.getJSONObject("time");
        int order=Long.compare(a.getLong("milliseconds"),b.getLong("milliseconds"));
        if(order==0) order=Long.compare(a.getLong("counter"),b.getLong("counter"));
        if (order == 0) order = rev.getString("deviceID").compareTo(previous.getString("deviceID"));
        return order==0?rev.getString("id").compareTo(previous.getString("revision")):order;
    }
    /** CAS 重试复用原修订 ID，并发版本保留为分支。未知回执只依赖已认证的远端历史。 */
    public void commit(boolean books,long base,JSONArray revisions,int start) throws Exception {
        if(start==revisions.length()) return;
        checkWrites();
        String operation=revisions.getJSONObject(revisions.length()-1).getString("id");
        for(int attempt=0;attempt<4;attempt++) {
            refresh();
            check(etag!=null && root.getLong("generation")>=base,"服务缺少强版本标识或清单已回退。");
            long seq=root.getLong("generation");
            JSONObject next=new JSONObject(root.toString());
            Map<String,JSONObject> changes=new HashMap<>();
            for(int i=start;i<revisions.length();i++) {
                JSONObject rev=revisions.getJSONObject(i),item=rev.getJSONObject("item");
                String id=item.getString("id"),slot=slot(books,id);
                if(!changes.containsKey(slot)) changes.put(slot,new JSONObject(page(slot).toString()));
                JSONObject p=changes.get(slot),old=p.optJSONObject(id);
                if(old != null && rev.getString("id").equals(old.getString("revision"))) continue;
                check(old != null || rev.getJSONArray("parents").length() == 0, "远端条目的父版本缺失。");
                JSONArray history=new JSONArray(),branches=old==null?new JSONArray():old.getJSONArray("branches");
                if(old!=null) history.put(old.getString("hash"));
                String h=put(new JSONObject().put("revision",rev).put("previous",history),"entry/"+id);
                if(old!=null && !old.getString("revision").equals(rev.getJSONArray("parents").optString(0))) {
                    if(compare(rev,old)<0) { branches.put(h); continue; }
                    branches.put(old.getString("hash"));
                }
                p.put(id,new JSONObject().put("id",id).put("revision",rev.getString("id")).put("hash",h).put("branches",branches)
                    .put("time",rev.getJSONObject("time")).put("deviceID",rev.getString("deviceID")).put("kind",item.getString("kind")).put("parent",item.optString("parentID",""))
                    .put("title",item.getString("title")).put("order",item.getLong("order")).put("url",item.getJSONArray("urls").optString(0,""))
                    .put("username",item.getJSONObject("fields").optString("username","")).put("deleted",rev.getBoolean("deleted")));
                JSONArray max=next.getJSONArray("max"); int k=books?0:1;
                max.put(k,Math.max(max.getLong(k),item.getLong("order")));
            }
            for(var change:changes.entrySet()) next.getJSONObject("pages").put(change.getKey(),put(change.getValue(),"index/"+change.getKey()));
            next.put("generation",Math.addExact(seq,1)).put("operation",operation).put("previous",put(root,"manifest-history"));
            byte[] packet=VaultWire.encode(new JSONObject().put("format",2).put("epoch",1).put("id",id).put("salt",salt).put("sealed",pack(next,"manifest")));
            int result;
            try { result=dav.objectRequest(MANIFEST,packet,etag).code(); }
            catch(IOException failure) {
                Pending pending=new Pending(operation,seq,failure);
                try { if(confirmed(pending)) return; }
                catch(Exception ignored) { }
                throw pending;
            }
            if(result==412) continue;
            check(result==201 || result==204,"清单更新失败，修改尚未确认。");
            root=next; etag=null; return;
        }
        throw new IOException("远端正在变化，请稍后重试。");
    }
    public void close(){Arrays.fill(key,(byte)0); cache.clear(); root=null; etag=null;}
}
