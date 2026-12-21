package org.gcsa.pbsync.android;

// Android 本地保险库。SQLCipher 负责文件锁、回滚日志和分页写入，打不开的文件永不自动删除。
import android.content.Context;
import android.database.Cursor;
import android.database.sqlite.SQLiteException;
import android.system.OsConstants;
import net.zetetic.database.sqlcipher.SQLiteDatabase;
import net.zetetic.database.sqlcipher.SQLiteNotADatabaseException;
import org.gcsa.pbsync.RevisionBackend;
import org.gcsa.pbsync.RecoveryKey;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.VaultException;
import org.gcsa.pbsync.VaultWire;
import org.gcsa.pbsync.VaultExchange;
import org.gcsa.pbsync.VaultExchange.Head;
import java.util.HashMap;
import java.util.Map;
import org.json.JSONArray;
import org.json.JSONObject;
import java.io.IOException;
import java.io.InputStream;
import java.net.URI;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.SecureRandom;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;
import java.util.UUID;
import javax.crypto.SecretKeyFactory;
import javax.crypto.spec.PBEKeySpec;

final class SqlVault implements VaultExchange.Local {
    static { System.loadLibrary("sqlcipher"); System.loadLibrary("vault_files"); }
    private static native int publish(byte[] source, byte[] target);
    private final SQLiteDatabase db;
    private final byte[] key,salt;
    private final String name,identity;
    private final Path file;
    private SqlVault(SQLiteDatabase db,byte[] key,byte[] salt,String name,String identity,Path file) { this.db=db; this.key=key.clone(); this.salt=salt.clone(); this.name=name; this.identity=identity; this.file=file; }

    private static byte[] derive(char[] password,byte[] salt) throws Exception {
        if(password.length==0) throw new VaultException("请输入保险库主密码。");
        PBEKeySpec kdf=new PBEKeySpec(password,salt,256000,256);
        try { return SecretKeyFactory.getInstance("PBKDF2WithHmacSHA512").generateSecret(kdf).getEncoded(); }
        finally { kdf.clearPassword(); }
    }
    private static SQLiteDatabase connect(Path file,byte[] salt,byte[] key) throws IOException {
        if(key.length!=32 || salt.length!=16) throw new IOException("保险库密钥长度无效。");
        byte[] raw=new byte[99];
        byte[] digits="0123456789abcdef".getBytes(StandardCharsets.US_ASCII);
        raw[0]='x'; raw[1]=39; raw[98]=39;
        for(int i=0;i<48;i++) {
            int b=(i<32?key[i]:salt[i-32])&255;
            raw[2+2*i]=digits[b>>>4]; raw[3+2*i]=digits[b&15];
        }
        try {
            // 默认损坏处理器可能删除文件。错误口令和损坏都需要保留原件供用户恢复。
            return SQLiteDatabase.openDatabase(file.toString(),raw,null,SQLiteDatabase.OPEN_READWRITE |
                SQLiteDatabase.NO_LOCALIZED_COLLATORS,(broken,error)->{throw error;},null);
        } catch(SQLiteException e) { throw new VaultException("主密码错误或保险库文件损坏。",e); }
        finally { Arrays.fill(raw,(byte)0); }
    }
    /** 仅用户输入的解锁流程尝试两种解释；创建、口令复验及生物识别各自使用明确的密钥类型。 */
    static SqlVault unlock(Path file,char[] credential) throws Exception {
        byte[] candidate=RecoveryKey.candidate(credential);
        if (candidate!=null) {
            try { return open(file,null,candidate); }
            catch (IOException rejected) {
                if (!(rejected.getCause() instanceof SQLiteNotADatabaseException))
                    throw rejected;
            } finally { Arrays.fill(candidate,(byte)0); }
        }
        return open(file,credential,null);
    }
    /** 在能提供真实文件锁和持久事务日志的目录原地打开。只借用传入的恢复密钥。 */
    static SqlVault open(Path file,char[] password,byte[] recovery) throws Exception {
        byte[] salt=new byte[16];
        try(InputStream in=Files.newInputStream(file)) {
            new java.io.DataInputStream(in).readFully(salt);
        }
        byte[] key=recovery!=null?recovery.clone():derive(password,salt);
        try {
            SQLiteDatabase db=connect(file,salt,key);
            try {
                if(scalar(db,"PRAGMA application_id")!=0x50425332 || scalar(db,"PRAGMA user_version")!=3)
                    throw new VaultException("保险库格式不受支持。");
                try(Cursor row=db.rawQuery("SELECT name,identity FROM vault_info WHERE singleton=1",null)) {
                    if(!row.moveToFirst()) throw new VaultException("无法识别这个保险库，请检查文件是否完整。");
                    return new SqlVault(db,key,salt,row.getString(0),row.getString(1),file);
                }
            } catch(Exception e) { db.close(); throw e; }
        } finally { Arrays.fill(key,(byte)0); }
    }
    /** 临时文件完整初始化并关闭后在同目录发布。同名文件存在时保留原件。 */
    static SqlVault create(Context context,Path file,char[] password) throws Exception {
        byte[] salt=new byte[16]; new SecureRandom().nextBytes(salt);
        byte[] key=derive(password,salt);
        Path temp=null;
        try {
            temp=Files.createTempFile(file.getParent(),".pbsync-",".tmp");
            try(SQLiteDatabase db=connect(temp,salt,key)) {
                db.beginTransaction();
                try(InputStream in=context.getAssets().open("schema.sql");
                    java.util.Scanner scanner=new java.util.Scanner(in,"UTF-8").useDelimiter(";")) {
                    while(scanner.hasNext()) {
                        String sql=scanner.next().trim();
                        if(!sql.isEmpty()) db.execSQL(sql);
                    }
                    db.execSQL("INSERT INTO vault_info(singleton,identity,name) VALUES(1,?,?)",
                        new Object[]{UUID.randomUUID().toString(),file.getFileName().toString()});
                    int order=0;
                    for(String[] system : new String[][]{{SpaceSession.TOOLBAR,"toolbar","收藏夹栏"},{SpaceSession.OTHER,"other","其他收藏夹"}}) {
                        JSONObject item=new JSONObject().put("id",system[0]).put("kind","folder").put("order",order++)
                            .put("title",system[2]).put("notes","").put("fields",new JSONObject().put("browserRoot",system[1]))
                            .put("urls",new JSONArray()).put("attachments",new JSONArray()).put("tags",new JSONArray()).put("sourceData",new JSONObject());
                        append(db,true,new JSONObject().put("id",UUID.randomUUID().toString()).put("deviceID",new UUID(0,0).toString())
                            .put("time",new JSONObject().put("milliseconds",0).put("counter",0)).put("item",item)
                            .put("parents",new JSONArray()).put("deleted",false));
                    }
                    db.setTransactionSuccessful();
                } finally { db.endTransaction(); }
            }
            int result = publish(temp.toString().getBytes(StandardCharsets.UTF_8), file.toString().getBytes(StandardCharsets.UTF_8));
            if (result == OsConstants.EEXIST) throw new VaultException("同名保险库已经存在。");
            if (result != 0) throw new VaultException("无法在此目录创建保险库，请选择其他位置。");
            return open(file,null,key);
        } finally { Arrays.fill(key,(byte)0); if(temp!=null) Files.deleteIfExists(temp); }
    }
    /** 将本地或远端的一致快照导出为可直接打开的统一保险库。任何失败都保留上一次备份。 */
    static void backup(Context context,RevisionBackend source,Path destination,char[] password,boolean replace) throws Exception {
        if(source instanceof SqlVault local && Files.exists(destination) && Files.isSameFile(local.file,destination))
            throw new VaultException("请换一个文件保存备份，避免覆盖正在使用的保险库。");
        Path temp=destination.resolveSibling(".pbsync-backup-"+UUID.randomUUID()+".tmp");
        SqlVault created=create(context,temp,password);
        try {
            try(SqlVault stage=created) {
                stage.db.beginTransaction();
                try {
                    stage.db.execSQL("DELETE FROM items"); stage.db.execSQL("DELETE FROM versions");
                    stage.db.execSQL("UPDATE vault_info SET identity=?, name=?, generation=1 WHERE singleton=1",new Object[]{source.identity(),source.name()});
                    java.util.Map<String,String> needed=new java.util.HashMap<>();
                    source.visitHistory((books,winner,revision)->{
                        JSONObject item=revision.getJSONObject("item");
                        byte[] body=VaultWire.encode(revision);
                        try { stage.db.execSQL("INSERT INTO versions(revision,item,body) VALUES(?,?,?)",new Object[]{revision.getString("id"),item.getString("id"),body}); }
                        finally { Arrays.fill(body,(byte)0); }
                        if(winner) writeIndex(stage.db,books,revision);
                        JSONArray parts=item.getJSONArray("attachments");
                        for(int i=0;i<parts.length();i++) {
                            JSONArray chunks=parts.getJSONObject(i).getJSONArray("chunks");
                            for(int j=0;j<chunks.length();j++) {
                                JSONObject block=chunks.getJSONObject(j); needed.put(block.getString("digest"),block.getString("ref"));
                            }
                        }
                    });
                    for(var entry:needed.entrySet()) stage.putChunk(entry.getKey(),source.getChunk(entry.getKey(),entry.getValue()));
                    stage.db.setTransactionSuccessful();
                } finally { stage.db.endTransaction(); }
            }
            try(SqlVault verified=open(temp,password,null);
                Cursor integrity=verified.db.rawQuery("PRAGMA integrity_check",null)) {
                if(!integrity.moveToFirst() || !"ok".equals(integrity.getString(0)) || integrity.moveToNext() ||
                   scalar(verified.db,"SELECT count(*) FROM versions v LEFT JOIN items i ON v.item=i.id WHERE i.id IS NULL")!=0)
                    throw new VaultException("无法确认备份是否完整，请重新备份。");
                verified.visitHistory((books,current,row)->{
                    JSONObject item=row.getJSONObject("item"); JSONArray parents=row.getJSONArray("parents");
                    for(int i=0;i<parents.length();i++) if(scalar(verified.db,"SELECT count(*) FROM versions WHERE revision=? AND item=?",
                        parents.getString(i),item.getString("id"))!=1) throw new IOException("备份的父修订缺失。");
                    JSONArray parts=item.getJSONArray("attachments");
                    for(int i=0;i<parts.length();i++) org.gcsa.pbsync.AttachmentBlocks.read(verified,parts.getJSONObject(i));
                });
            }
            if(replace) Files.move(temp,destination,java.nio.file.StandardCopyOption.ATOMIC_MOVE,java.nio.file.StandardCopyOption.REPLACE_EXISTING);
            else if(publish(temp.toString().getBytes(StandardCharsets.UTF_8),destination.toString().getBytes(StandardCharsets.UTF_8))!=0)
                throw new VaultException("无法创建恢复文件，目标可能已存在。");
        } finally { Files.deleteIfExists(temp); }
    }

    private static long scalar(SQLiteDatabase db,String sql,String... args) throws IOException {
        try(Cursor row=db.rawQuery(sql,args)) {
            if(!row.moveToFirst()) throw new IOException("保险库索引缺失。");
            return row.getLong(0);
        }
    }
    public String identity(){return identity;}
    public String putChunk(String digest,byte[] data) throws Exception {
        org.gcsa.pbsync.AttachmentBlocks.verify(digest,data);
        synchronized (document == null ? this : document) {
            if (document != null) document.check();
            db.execSQL("INSERT INTO chunks(digest,data) VALUES(?,?) ON CONFLICT(digest) DO NOTHING",new Object[]{digest,data});
        }
        return digest;
    }
    public byte[] getChunk(String digest,String ref) throws Exception {
        try(Cursor row=db.rawQuery("SELECT data FROM chunks WHERE digest=?",new String[]{digest})) {
            if(!row.moveToFirst()) throw new IOException("附件块缺失。");
            byte[] data=row.getBlob(0);
            org.gcsa.pbsync.AttachmentBlocks.verify(digest,data); return data;
        }
    }
    public void visitHistory(Visitor visitor) throws Exception {
        if (document != null) document.checkSource();
        // Android 的 CursorWindow 换页时可重新执行查询，在事务中固定一次备份的快照。
        db.beginTransactionNonExclusive();
        try(Cursor rows=db.rawQuery("SELECT bookmarks,versions.revision=items.revision,body,versions.item,versions.revision FROM versions JOIN items ON versions.item=items.id ORDER BY versions.item,2,versions.revision",null)) {
            try(Cursor invalid=db.rawQuery("PRAGMA foreign_key_check",null)) {
                if(invalid.moveToFirst() || scalar(db,"SELECT count(*) FROM versions v LEFT JOIN items i ON v.item=i.id WHERE i.id IS NULL")!=0)
                    throw new IOException("源保险库索引不完整。");
            }
            while(rows.moveToNext()) {
                JSONObject revision=(JSONObject)VaultWire.decode(rows.getBlob(2));
                if(!revision.getString("id").equals(rows.getString(4)) || !revision.getJSONObject("item").getString("id").equals(rows.getString(3)))
                    throw new IOException("修订内容与索引不一致。");
                visitor.row(rows.getInt(0)!=0,rows.getInt(1)!=0,revision);
            }
            db.setTransactionSuccessful();
        } finally { db.endTransaction(); }
    }
    public String name(){return name;}
    public void verifyMasterPassword(char[] password) throws Exception {
        byte[] candidate=derive(password,salt);
        try {
            if(!java.security.MessageDigest.isEqual(candidate,key)) throw new VaultException("主密码不正确。");
        } finally { Arrays.fill(candidate,(byte)0); }
    }
    public byte[] deviceKey(){return key.clone();}
    public long generation() throws IOException {return scalar(db,"SELECT generation FROM vault_info WHERE singleton=1");}
    public long maxOrder(boolean books) throws IOException {return scalar(db,"SELECT coalesce(max(position),0) FROM items WHERE bookmarks=?",books?"1":"0");}
    private static final String BODIES="SELECT body FROM versions JOIN items ON versions.revision=items.revision WHERE bookmarks=?";
    public JSONObject revision(boolean books,String id) throws Exception {
        try(Cursor row=db.rawQuery(BODIES+" AND items.id=?",new String[]{books?"1":"0",id})) {
            if(!row.moveToFirst()) throw new VaultException("这条记录已不存在。");
            return (JSONObject)VaultWire.decode(row.getBlob(0));
        }
    }
    public JSONArray current(boolean books) throws Exception {
        JSONArray values=new JSONArray();
        try(Cursor row=db.rawQuery(BODIES,new String[]{books?"1":"0"})) {
            while(row.moveToNext()) values.put(VaultWire.decode(row.getBlob(0)));
        }
        return values;
    }
    public List<SpaceSession.Entry> entries(boolean books,boolean deleted) {
        List<SpaceSession.Entry> values=new ArrayList<>();
        try(Cursor row=db.rawQuery("SELECT id,title,kind,parent,position,url,username FROM items WHERE bookmarks=? AND deleted=? ORDER BY position,id",
            new String[]{books?"1":"0",deleted?"1":"0"})) {
            while(row.moveToNext()) values.add(new SpaceSession.Entry(row.getString(0),row.getString(1),row.getString(2),
                row.getString(3).isEmpty()?null:row.getString(3),row.getLong(4),row.getString(5),row.getString(6),"","",deleted));
        }
        return values;
    }
    public List<SpaceSession.Entry> directory(String parent,long order,String after,int limit) throws IOException {
        if(limit<1 || limit>256) throw new IOException("目录页大小无效。");
        List<SpaceSession.Entry> rows=new ArrayList<>();
        try(Cursor row=db.rawQuery("SELECT id,title,kind,parent,position,url,username FROM items WHERE bookmarks=1 AND deleted=0 "+
            "AND parent=? AND (position,id)>(CAST(? AS INTEGER),?) ORDER BY position,id LIMIT ?",
            new String[]{parent,Long.toString(order),after,Integer.toString(limit)})) {
            while(row.moveToNext()) rows.add(new SpaceSession.Entry(row.getString(0),row.getString(1),row.getString(2),
                parent.isEmpty()?null:parent,row.getLong(4),row.getString(5),row.getString(6),"","",false));
        }
        return rows;
    }
    public List<SpaceSession.Entry> folders() {
        return queryRows("bookmarks=1 AND deleted=0 AND kind='folder' ORDER BY position,id",new String[]{});
    }
    public List<SpaceSession.Entry> site(String origin) {
        if(origin.isEmpty() || !origin(origin).equals(origin)) return List.of();
        return queryRows("bookmarks=0 AND deleted=0 AND kind='login' AND origin=? ORDER BY id",new String[]{origin});
    }
    private List<SpaceSession.Entry> queryRows(String filter,String[] args) {
        List<SpaceSession.Entry> rows=new ArrayList<>();
        try(Cursor row=db.rawQuery("SELECT id,title,kind,parent,position,url,username FROM items WHERE "+filter,args)) {
            while(row.moveToNext()) rows.add(new SpaceSession.Entry(row.getString(0),row.getString(1),row.getString(2),
                row.getString(3).isEmpty()?null:row.getString(3),row.getLong(4),row.getString(5),row.getString(6),"","",false));
        }
        return rows;
    }
    private static String origin(String address) {
        try {
            URI uri=new URI(address);
            if(!"https".equalsIgnoreCase(uri.getScheme()) || uri.getHost()==null || uri.getRawUserInfo()!=null) return "";
            int port=uri.getPort();
            return "https://"+uri.getHost().toLowerCase(Locale.ROOT)+(port<0 || port==443?"":":"+port);
        } catch(Exception e) { return ""; }
    }
    private static void append(SQLiteDatabase db,boolean books,JSONObject row) throws Exception {
        JSONObject item=row.getJSONObject("item"); String id=item.getString("id"), revision=row.getString("id");
        JSONArray parents=row.getJSONArray("parents"), urls=item.getJSONArray("urls");
        try(Cursor prior=db.rawQuery("SELECT revision,bookmarks FROM items WHERE id=?",new String[]{id})) {
            if(prior.moveToFirst() ? parents.length()!=1 || !prior.getString(0).equals(parents.getString(0)) || (prior.getInt(1)!=0)!=books
                                  : parents.length()!=0) throw new VaultException("内容已更改，请重新打开后再保存。");
        }
        byte[] body=VaultWire.encode(row);
        try { db.execSQL("INSERT INTO versions(revision,item,body) VALUES(?,?,?)",new Object[]{revision,id,body}); }
        finally { Arrays.fill(body,(byte)0); }
        writeIndex(db,books,row);
    }
    private static void writeIndex(SQLiteDatabase db,boolean books,JSONObject row) throws Exception {
        JSONObject item=row.getJSONObject("item"); String id=item.getString("id"),revision=row.getString("id");
        String url=item.getJSONArray("urls").optString(0,"");
        db.execSQL("INSERT INTO items(id,revision,bookmarks,kind,parent,position,deleted,title,url,username,origin) VALUES(?,?,?,?,?,?,?,?,?,?,?) "+
            "ON CONFLICT(id) DO UPDATE SET revision=excluded.revision,parent=excluded.parent,position=excluded.position,deleted=excluded.deleted,"+
            "title=excluded.title,url=excluded.url,username=excluded.username,origin=excluded.origin",
            new Object[]{id,revision,books?1:0,item.getString("kind"),item.optString("parentID",""),item.getLong("order"),
                row.getBoolean("deleted")?1:0,item.getString("title"),url,item.getJSONObject("fields").optString("username",""),books?"":origin(url)});
    }
    // 两条连接共用同一加密工作文件。编辑、导入与回写串行，避免复制事务中间状态。
    private VaultDocument document;
    void useDocument(VaultDocument value) { document = value; }
    String bindingLocation() { return document == null ? file.toString() : document.identity(); }

    /** 后台同步独占连接，最后一条连接关闭后才能清理共享密文工作文件。 */
    SqlVault parallel(byte[] recovery) throws Exception {
        if (document != null) document.retain();
        try {
            SqlVault copy = open(file, null, recovery);
            copy.useDocument(document);
            return copy;
        } catch (Exception error) {
            if (document != null) document.close();
            throw error;
        }
    }

    private volatile Runnable changed;
    void onChange(Runnable listener) { changed = listener; }

    public void commit(boolean books,long generation,JSONArray revisions,int start) throws Exception {
        if(start==revisions.length()) return;
        synchronized (document == null ? this : document) {
            if (document != null) document.check();
            commitRows(books, generation, revisions, start);
            if (document != null) document.publish();
        }
        Runnable listener = changed;
        if (listener != null) listener.run();
    }

    private void commitRows(boolean books,long generation,JSONArray revisions,int start) throws Exception {
        db.beginTransaction();
        try {
            if(generation()!=generation) throw new VaultException("保险库已在别处更改，请刷新后再试。");
            for(int i=start;i<revisions.length();i++) append(db,books,revisions.getJSONObject(i));
            db.execSQL("UPDATE vault_info SET generation=generation+1 WHERE singleton=1");
            db.setTransactionSuccessful();
        } finally { db.endTransaction(); }
    }


    /** 先只读索引，未变化的条目不解码历史正文。 */
    public Map<String, Head> syncHeads() throws Exception {
        if (document != null) document.checkSource();
        if (scalar(db, "SELECT EXISTS(SELECT 1 FROM versions v LEFT JOIN items i ON v.item=i.id WHERE i.id IS NULL)") != 0)
            throw new VaultException("本机保险库数据不完整，请检查备份。");
        Map<String, Head> heads = new HashMap<>();
        try (Cursor rows = db.rawQuery("SELECT id,bookmarks,revision FROM items", null)) {
            while (rows.moveToNext()) heads.put(rows.getString(0), new Head(rows.getInt(1) != 0, rows.getString(2)));
        }
        return heads;
    }

    /** 历史包含冲突分支，正文身份必须与 SQL 索引一致。 */
    public List<JSONObject> itemHistory(String id) throws Exception {
        List<JSONObject> history = new ArrayList<>();
        try (Cursor rows = db.rawQuery("SELECT revision,body FROM versions WHERE item=?", new String[]{id})) {
            while (rows.moveToNext()) {
                JSONObject row = (JSONObject)VaultWire.decode(rows.getBlob(1));
                if (!rows.getString(0).equals(row.getString("id"))) throw new VaultException("历史记录不一致，请检查备份。");
                history.add(row);
            }
        }
        return history;
    }

    /** 网络交换期间前台可以继续编辑。代次变化必须整批放弃，禁止覆盖新编辑。 */
    public void importChanges(long base, List<JSONObject> missing, Map<String, Head> winners) throws Exception {
        if (missing.isEmpty() && winners.isEmpty()) return;
        synchronized (document == null ? this : document) {
            if (document != null) document.check();
            importRows(base, missing, winners);
            if (document != null) document.publish();
        }
    }

    private void importRows(long base, List<JSONObject> missing, Map<String, Head> winners) throws Exception {
        db.beginTransaction();
        try {
            if (generation() != base) throw new VaultException("本地有新改动，将重新同步。");
            for (JSONObject row : missing) {
                byte[] body = VaultWire.encode(row);
                try {
                    db.execSQL("INSERT INTO versions(revision,item,body) VALUES(?,?,?)",
                        new Object[]{row.getString("id"), row.getJSONObject("item").getString("id"), body});
                } finally { Arrays.fill(body, (byte)0); }
            }
            for (var entry : winners.entrySet()) {
                Head head = entry.getValue();
                try (Cursor row = db.rawQuery("SELECT body FROM versions WHERE item=? AND revision=?",
                        new String[]{entry.getKey(), head.revision()})) {
                    if (!row.moveToFirst()) throw new VaultException("找不到最新版本，请检查备份。");
                    writeIndex(db, head.books(), (JSONObject)VaultWire.decode(row.getBlob(0)));
                }
            }
            db.execSQL("UPDATE vault_info SET generation=generation+1 WHERE singleton=1");
            db.setTransactionSuccessful();
        } finally { db.endTransaction(); }
    }

    public void close() {
        changed = null;
        try { db.close(); }
        finally {
            Arrays.fill(key, (byte)0);
            if (document != null) document.close();
        }
    }
}
