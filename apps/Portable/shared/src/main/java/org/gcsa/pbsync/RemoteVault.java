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

/** 一个已解锁的远端库，串行使用。清单只在响应校验通过后替换，关闭后不再交付会话状态。 */
public final class RemoteVault implements RevisionBackend {
    private final DavStorage dav;
    private final String id;
    private final byte[] salt,key;
    private JSONObject root;
    private String etag;
    private boolean writable;
    private final Map<String,byte[]> indexBytes=new HashMap<>();
    private int indexSize;
    /** 条件提交缺少回执。调用方保留这个对象，只读核对同一个操作。 */
    public static final class Pending extends VaultException {
        private final String operation;
        private final long base;
        Pending(String operation,long base,IOException cause) {
            super("还不能确认是否保存成功，请重新连接后检查。",cause);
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
        this(dav,password,null);
    }
    /** 恢复密钥仅替代主密码派生；仍验证 WebDAV 访问权限及在线清单的认证标签。 */
    public RemoteVault(DavStorage dav,char[] password,byte[] recovery) throws Exception {
        this.dav=dav;
        var reply=dav.objectRequest(MANIFEST,null,null);
        // 首次读取清单时尚未验证主密码。按服务器状态提示下一步，不回显响应正文或重定向地址。
        if (reply.code() != 200) throw new VaultException(switch (reply.code()) {
            case 401 -> "登录失败，请核对服务器用户名和密码。";
            case 403 -> "此账号无权访问该保险库，请检查服务器权限。";
            case 404 -> "此目录下未找到保险库，请检查服务器地址和目录。";
            case 408, 504 -> "连接服务器超时，请稍后重试。";
            case 429 -> "请求过于频繁，请稍后重试。";
            case 301, 302, 303, 307, 308 -> "服务器要求跳转，请填写最终的保险库地址。";
            default -> reply.code() >= 500 ? "服务器暂时不可用，请稍后重试。" : "无法读取保险库，请检查服务器地址。";
        });
        JSONObject header=(JSONObject)VaultWire.decode(reply.data());
        id=header.getString("id"); salt=(byte[])header.get("salt");
        check(salt.length==32 && UUID.fromString(id).toString().equals(id),"无法识别这个保险库，请检查文件是否完整。");
        check(recovery==null || recovery.length==32,"恢复密钥不完整，请检查后重新输入。");
        byte[] candidate=recovery==null ? RecoveryKey.candidate(password) : null;
        key=recovery!=null ? recovery.clone() : candidate!=null ? candidate : derive(password,salt);
        try {
            try { install(reply,header); }
            catch (javax.crypto.AEADBadTagException mismatch) {
                if (candidate==null) throw mismatch;
                // 合法主密码也可能与恢复密钥同形。在同一份在线清单上验证，不重复下载。
                byte[] derived=derive(password,salt);
                try { System.arraycopy(derived,0,key,0,key.length); }
                finally { Arrays.fill(derived,(byte)0); }
                install(reply,header);
            }
        } catch(Exception e) { Arrays.fill(key,(byte)0); throw e; }
    }
    private static byte[] derive(char[] password,byte[] salt) throws Exception {
        check(password.length>0,"请输入主密码。");
        PBEKeySpec spec=new PBEKeySpec(password,salt,600000,256);
        try { return SecretKeyFactory.getInstance("PBKDF2WithHmacSHA256").generateSecret(spec).getEncoded(); }
        finally { spec.clearPassword(); }
    }
    private RemoteVault(DavStorage dav,char[] password,String id,String name) throws Exception {
        this.dav=dav; this.id=id;
        check(dav.objectRequest(MANIFEST,null,null).code()==404,"目标目录已有保险库或无法访问。");
        salt=new byte[32]; new SecureRandom().nextBytes(salt); key=derive(password,salt);
        root=new JSONObject().put("name",name).put("generation",0).put("pages",new JSONObject())
            .put("lookup",new JSONObject()).put("max",new JSONArray().put(0).put(0));
    }
    /** 将本地备份恢复到空目录，最后一次仅创建清单才使新库可打开。 */
    public static void restore(DavStorage target,char[] password,RevisionBackend source) throws Exception {
        if(source instanceof RemoteVault) throw new VaultException("请先打开本地备份。");
        try(RemoteVault destination=new RemoteVault(target,password,source.identity(),source.name())) {
            destination.checkWrites();
            new RemoteRestore(destination,source).publish(destination.root);
        }
    }
    void publishRestored(JSONObject next) throws Exception {
        byte[] packet=VaultWire.encode(new JSONObject().put("format",3).put("epoch",1).put("id",id)
            .put("salt",salt).put("sealed",pack(next,"manifest")));
        int code;
        try { code=dav.objectRequest(MANIFEST,packet,null).code(); }
        catch(IOException error) {
            var checkBack=dav.objectRequest(MANIFEST,null,null);
            check(checkBack.code()==200 && Arrays.equals(packet,checkBack.data()),"还不能确认是否恢复成功，请重新打开保险库检查。");
            return;
        }
        check(code==201 || code==204,"文件已存在，或恢复未完成。请检查保存位置。");
    }
    private static void check(boolean valid,String message) throws IOException { if(!valid) throw new VaultException(message); }
    static String hash(byte[] data) throws Exception {
        byte[] digest=MessageDigest.getInstance("SHA-256").digest(data);
        StringBuilder name=new StringBuilder(68);
        for(byte b:digest) name.append(Character.forDigit((b&255)>>>4,16)).append(Character.forDigit(b&15,16));
        return name+".pbo";
    }
    static String slot(boolean books,String id) throws IOException {
        check(UUID.fromString(id).toString().equals(id),"无法识别这条记录。");
        return (books?"b/":"p/")+id.substring(0,2);
    }
    private Cipher cipher(int mode,String kind,byte[] iv) throws Exception {
        Cipher cipher=Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(mode,new SecretKeySpec(key,"AES"),new GCMParameterSpec(128,iv));
        cipher.updateAAD(("PBsync|3|"+id+"|1|"+kind).getBytes(StandardCharsets.UTF_8));
        return cipher;
    }
    private JSONObject unpack(byte[] sealed,String kind) throws Exception {
        check(sealed.length>=28,"服务器上的数据不完整。");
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
        check(header.getInt("format")==3 && header.getInt("epoch")==1 && id.equals(header.getString("id")) &&
            Arrays.equals(salt,(byte[])header.get("salt")),"服务器上的保险库已更换，请重新连接。");
        JSONObject next=unpack((byte[])header.get("sealed"),"manifest");
        Object generation = next.get("generation");
        // JSON 的 getLong 会截断或转换其他类型。仅接受协议中的非负整数，不能用旧清单降低会话基线。
        check((generation instanceof Long || generation instanceof Integer) && ((Number)generation).longValue() >= 0
            && next.getJSONObject("pages").length()<=512,"无法读取服务器上的保险库，请检查备份。");
        if (root != null) check(next.getLong("generation") >= snapshotGeneration(),
            "服务器上的版本比上次更旧，请检查同步文件夹。");
        check(next.has("lookup") && next.getJSONObject("lookup").length()<=256,"服务器上的保险库格式过旧，请先更新保险库。");
        root=next; etag=reply.tag();
    }
    private void refresh() throws Exception {
        var reply=dav.objectRequest(MANIFEST,null,etag);
        if(reply.code()==304) return;
        check(reply.code()==200,"连接已中断，无法检查服务器上的改动。");
        install(reply,(JSONObject)VaultWire.decode(reply.data()));
    }
    JSONObject block(String ref,String kind) throws Exception {
        boolean index=kind.startsWith("lookup/") || kind.startsWith("group/") || kind.startsWith("rows/");
        if(index && indexBytes.containsKey(ref)) return unpack(indexBytes.get(ref),kind);
        var reply=dav.objectRequest(ref,null,null);
        check(reply.code()==200 && hash(reply.data()).equals(ref),"服务器上的部分数据缺失或损坏。");
        JSONObject value=unpack(reply.data(),kind);
        if(index) {
            if(indexSize+reply.data().length>8*1024*1024 || indexBytes.size()>=128) { indexSize=0; indexBytes.clear(); }
            indexSize+=reply.data().length; indexBytes.put(ref,reply.data());
        }
        return value;
    }
    String put(JSONObject value,String kind) throws Exception {
        byte[] bytes=pack(value,kind); String ref=hash(bytes);
        int code=dav.objectRequest(ref,bytes,null).code();
        if(code==412) {
            var found=dav.objectRequest(ref,null,null);
            check(found.code()==200 && Arrays.equals(found.data(),bytes),"服务器上已有不同的内容，请刷新后再试。");
        } else check(code==201 || code==204,"未能上传到服务器，请稍后重试。");
        return ref;
    }
    private JSONObject page(String slot) throws Exception {
        String h=root.getJSONObject("pages").optString(slot,"");
        if(h.isEmpty()) return new JSONObject();
        Page p=cache.get(slot);
        if(p==null || !h.equals(p.hash)) { p=new Page(h,block(h,"index/"+slot)); cache.put(slot,p); }
        return p.value;
    }
    public String identity(){ return id; }
    public String putChunk(String digest,byte[] data) throws Exception {
        AttachmentBlocks.verify(digest,data); checkWrites();
        return put(new JSONObject().put("data",data),"chunk/"+digest);
    }
    public byte[] getChunk(String digest,String ref) throws Exception {
        byte[] data=(byte[])block(ref,"chunk/"+digest).get("data"); AttachmentBlocks.verify(digest,data); return data;
    }
    public void visitHistory(Visitor visitor) throws Exception {
        refresh();
        // 固定一次解密清单，遍历不可变对象期间不再刷新当前指针。
        for (boolean books : new boolean[]{true, false})
            for (JSONObject row : indexAtRoot(books)) visitItem(books, row, visitor);
    }

    /** 只读已固定清单下的历史。同步结束前必须再次核对清单代次。 */
    void visitItem(boolean books, JSONObject row, Visitor visitor) throws Exception {
        String head=row.getString("hash"), item=row.getString("id");
        Deque<String> pending=new ArrayDeque<>(); Set<String> seen=new HashSet<>();
        JSONArray branches=row.getJSONArray("branches");
        for(int i=0;i<branches.length();i++) pending.push(branches.getString(i));
        pending.push(head);
        while(!pending.isEmpty()) {
            String ref=pending.pop(); if(!seen.add(ref)) continue;
            JSONObject entry=block(ref,"entry/"+item),revision=entry.getJSONObject("revision");
            check(item.equals(revision.getJSONObject("item").getString("id")),"历史记录与当前内容不符。");
            visitor.row(books,ref.equals(head),revision);
            JSONArray parents=entry.getJSONArray("previous");
            for(int i=0;i<parents.length();i++) pending.push(parents.getString(i));
        }
    }
    public String name(){ return root.optString("name"); }
    public void verifyMasterPassword(char[] password) throws Exception {
        byte[] candidate=derive(password,salt);
        try { check(MessageDigest.isEqual(candidate,key),"主密码不正确。"); }
        finally { Arrays.fill(candidate,(byte)0); }
    }
    public byte[] deviceKey(){ return key.clone(); }
    /** 仅读取已验收的清单快照，不发请求。只在刚打开连接或完成精确代次交换后用作该轮回执。 */
    public long snapshotGeneration() throws VaultException {
        if (root == null) throw new VaultException("保险库已锁定。");
        return root.optLong("generation");
    }
    /** 查询服务器当前代次。网络检查失败时不能返回本地的旧代次。 */
    public long generation() throws Exception { refresh(); return snapshotGeneration(); }
    public long maxOrder(boolean books) throws Exception { return root.getJSONArray("max").getLong(books?0:1); }
    public JSONObject revision(boolean books,String id) throws Exception {
        refresh();
        String ref=page(slot(books,id)).getJSONObject(id).getString("hash");
        return block(ref,"entry/"+id).getJSONObject("revision");
    }
    private List<JSONObject> index(boolean books) throws Exception { refresh(); return indexAtRoot(books); }
    List<JSONObject> indexAtRoot(boolean books) throws Exception {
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
            rows.add(summary(r,deleted));
        }
        rows.sort(Comparator.comparingLong(SpaceSession.Entry::order).thenComparing(SpaceSession.Entry::id));
        return rows;
    }
    private static SpaceSession.Entry summary(JSONObject r,boolean deleted) throws Exception {
            String parent=r.optString("parent","");
            return new SpaceSession.Entry(r.getString("id"),r.getString("title"),r.getString("kind"),parent.isEmpty()?null:parent,
                r.getLong("order"),r.getString("url"),r.getString("username"),"","",deleted);
    }
    public List<SpaceSession.Entry> directory(String parent,long order,String after,int limit) throws Exception {
        if(limit<1 || limit>256) throw new IOException("目录页大小无效。");
        refresh();
        List<SpaceSession.Entry> rows=new ArrayList<>();
        for(JSONObject r:new RemoteLookup(this,root.getJSONObject("lookup")).query("d/"+parent,order,after,limit))
            rows.add(summary(r,false));
        return rows;
    }
    public List<SpaceSession.Entry> folders() throws Exception { return group("folders"); }
    public List<SpaceSession.Entry> site(String origin) throws Exception {
        return !origin.isEmpty() && RemoteLookup.origin(origin).equals(origin)?group("s/"+origin):List.of();
    }
    private List<SpaceSession.Entry> group(String group) throws Exception {
        refresh();
        List<SpaceSession.Entry> rows=new ArrayList<>();
        for(JSONObject row:new RemoteLookup(this,root.getJSONObject("lookup")).query(group,Long.MIN_VALUE,"",Integer.MAX_VALUE))
            rows.add(summary(row,false));
        return rows;
    }
    private void checkWrites() throws Exception {
        if(writable) return;
        byte[] probe=MessageDigest.getInstance("SHA-256").digest(salt); String ref=hash(probe);
        int first=dav.objectRequest(ref,probe,null).code();
        check(first==201 || first==204 || first==412,"无法确认服务器能否安全保存改动，请检查写入权限。");
        check(dav.objectRequest(ref,probe,null).code()==412,"服务器无法防止覆盖已有文件，此连接只读。");
        int stale=dav.objectRequest(ref,probe,"\"pbsync-impossible-probe-tag\"").code();
        check(stale==412 || stale==428,"服务器无法防止覆盖较新的改动，此连接只读。");
        writable=true;
    }
    static JSONObject indexRow(JSONObject rev,String hash,JSONArray branches) throws Exception {
        JSONObject item=rev.getJSONObject("item");
        return new JSONObject().put("id",item.getString("id")).put("revision",rev.getString("id")).put("hash",hash).put("branches",branches)
            .put("time",rev.getJSONObject("time")).put("deviceID",rev.getString("deviceID")).put("kind",item.getString("kind"))
            .put("parent",item.optString("parentID","")).put("title",item.getString("title")).put("order",item.getLong("order"))
            .put("url",item.getJSONArray("urls").optString(0,"")).put("username",item.getJSONObject("fields").optString("username",""))
            .put("deleted",rev.getBoolean("deleted"));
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
        publish(books, base, revisions, start, false);
    }

    /** 分类预览绑定整份目录快照。发生并发写入后要求用户重新预览，不能自动合并到另一个目录版本。 */
    void commitClassification(long generation, JSONArray revisions) throws Exception {
        publish(true, generation, revisions, 0, true);
    }

    /** 同步计划依赖整份清单，不允许把过期计划重放到不同的清单上。 */
    void publishSync(boolean books, long generation, JSONArray rows) throws Exception {
        publish(books, generation, rows, 0, true);
    }

    private void publish(boolean books, long base, JSONArray revisions, int start, boolean exactGeneration) throws Exception {
        if(start==revisions.length()) return;
        checkWrites();
        String operation=revisions.getJSONObject(revisions.length()-1).getString("id");
        for(int attempt=0;attempt<4;attempt++) {
            refresh();
            check(etag!=null && root.getLong("generation")>=base,"无法确认服务器上的版本是否最新，已停止保存。");
            long seq=root.getLong("generation");
            if (exactGeneration && seq != base) throw new VaultException("服务器上的内容已更改，请重试。");
            JSONObject next=new JSONObject(root.toString());
            RemoteLookup lookup=new RemoteLookup(this,next.getJSONObject("lookup"));
            Map<String,JSONObject> changes=new HashMap<>();
            for(int i=start;i<revisions.length();i++) {
                JSONObject rev=revisions.getJSONObject(i),item=rev.getJSONObject("item");
                String id=item.getString("id"),slot=slot(books,id);
                if(!changes.containsKey(slot)) changes.put(slot,new JSONObject(page(slot).toString()));
                JSONObject p=changes.get(slot),old=p.optJSONObject(id);
                if(old != null && rev.getString("id").equals(old.getString("revision"))) continue;
                check(old != null || rev.getJSONArray("parents").length() == 0, "服务器上的历史记录不完整。");
                JSONArray history=new JSONArray(),branches=old==null?new JSONArray():old.getJSONArray("branches");
                if(old!=null) history.put(old.getString("hash"));
                String h=put(new JSONObject().put("revision",rev).put("previous",history),"entry/"+id);
                if(old!=null && !old.getString("revision").equals(rev.getJSONArray("parents").optString(0))) {
                    if(compare(rev,old)<0) { branches.put(h); continue; }
                    branches.put(old.getString("hash"));
                }
                p.put(id,indexRow(rev,h,branches));
                lookup.replace(books,old,p.getJSONObject(id));
                JSONArray max=next.getJSONArray("max"); int k=books?0:1;
                max.put(k,Math.max(max.getLong(k),item.getLong("order")));
            }
            lookup.flush();
            for(var change:changes.entrySet()) next.getJSONObject("pages").put(change.getKey(),put(change.getValue(),"index/"+change.getKey()));
            next.put("generation",Math.addExact(seq,1)).put("operation",operation).put("previous",put(root,"manifest-history"));
            byte[] packet=VaultWire.encode(new JSONObject().put("format",3).put("epoch",1).put("id",id).put("salt",salt).put("sealed",pack(next,"manifest")));
            int result;
            try { result=dav.objectRequest(MANIFEST,packet,etag).code(); }
            catch(IOException failure) {
                Pending pending=new Pending(operation,seq,failure);
                try { if(confirmed(pending)) return; }
                catch(Exception ignored) { }
                throw pending;
            }
            if(result==412) continue;
            check(result==201 || result==204,"无法确认改动是否已保存，请重新连接后检查。");
            root=next; etag=null; return;
        }
        throw new VaultException("服务器上的内容正在更新，请稍后重试。");
    }
    public void close(){Arrays.fill(key,(byte)0); cache.clear(); indexBytes.clear(); indexSize=0; root=null; etag=null;}
}
