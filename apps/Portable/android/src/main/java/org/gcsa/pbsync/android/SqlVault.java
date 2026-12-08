package org.gcsa.pbsync.android;

// Android 本地保险库。SQLCipher 负责文件锁、回滚日志和分页写入，打不开的文件永不自动删除。
import android.content.Context;
import android.database.Cursor;
import android.database.sqlite.SQLiteException;
import android.system.OsConstants;
import net.zetetic.database.sqlcipher.SQLiteDatabase;
import org.gcsa.pbsync.RevisionBackend;
import org.gcsa.pbsync.SpaceSession;
import org.gcsa.pbsync.VaultWire;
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

final class SqlVault implements RevisionBackend {
    static { System.loadLibrary("sqlcipher"); System.loadLibrary("vault_files"); }
    private static native int publish(byte[] source, byte[] target);
    private final SQLiteDatabase db;
    private final byte[] key;
    private final String name;
    private SqlVault(SQLiteDatabase db,byte[] key,String name) { this.db=db; this.key=key.clone(); this.name=name; }

    private static byte[] derive(char[] password,byte[] salt) throws Exception {
        if(password.length==0) throw new IOException("请输入保险库主密码。");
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
        } catch(SQLiteException e) { throw new IOException("主密码错误或保险库文件损坏。",e); }
        finally { Arrays.fill(raw,(byte)0); }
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
                if(scalar(db,"PRAGMA application_id")!=0x50425332 || scalar(db,"PRAGMA user_version")!=2)
                    throw new IOException("保险库格式不受支持。");
                try(Cursor row=db.rawQuery("SELECT name FROM vault_info WHERE singleton=1",null)) {
                    if(!row.moveToFirst()) throw new IOException("保险库缺少身份信息。");
                    return new SqlVault(db,key,row.getString(0));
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
            if (result == OsConstants.EEXIST) throw new IOException("同名保险库已经存在。");
            if (result != 0) throw new IOException("无法在此目录原子创建保险库（" + result + "）。");
            return open(file,null,key);
        } finally { Arrays.fill(key,(byte)0); if(temp!=null) Files.deleteIfExists(temp); }
    }
    private static long scalar(SQLiteDatabase db,String sql,String... args) throws IOException {
        try(Cursor row=db.rawQuery(sql,args)) {
            if(!row.moveToFirst()) throw new IOException("保险库索引缺失。");
            return row.getLong(0);
        }
    }
    public String name(){return name;}
    public byte[] deviceKey(){return key.clone();}
    public long generation() throws IOException {return scalar(db,"SELECT generation FROM vault_info WHERE singleton=1");}
    public long maxOrder(boolean books) throws IOException {return scalar(db,"SELECT coalesce(max(position),0) FROM items WHERE bookmarks=?",books?"1":"0");}
    private static final String BODIES="SELECT body FROM versions JOIN items ON versions.revision=items.revision WHERE bookmarks=?";
    public JSONObject revision(boolean books,String id) throws Exception {
        try(Cursor row=db.rawQuery(BODIES+" AND items.id=?",new String[]{books?"1":"0",id})) {
            if(!row.moveToFirst()) throw new IOException("条目不存在。");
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
                                  : parents.length()!=0) throw new IOException("条目已被修改。");
        }
        String url=urls.optString(0,"");
        byte[] body=VaultWire.encode(row);
        try { db.execSQL("INSERT INTO versions(revision,item,body) VALUES(?,?,?)",new Object[]{revision,id,body}); }
        finally { Arrays.fill(body,(byte)0); }
        db.execSQL("INSERT INTO items(id,revision,bookmarks,kind,parent,position,deleted,title,url,username,origin) VALUES(?,?,?,?,?,?,?,?,?,?,?) "+
            "ON CONFLICT(id) DO UPDATE SET revision=excluded.revision,parent=excluded.parent,position=excluded.position,deleted=excluded.deleted,"+
            "title=excluded.title,url=excluded.url,username=excluded.username,origin=excluded.origin",
            new Object[]{id,revision,books?1:0,item.getString("kind"),item.optString("parentID",""),item.getLong("order"),
                row.getBoolean("deleted")?1:0,item.getString("title"),url,item.getJSONObject("fields").optString("username",""),books?"":origin(url)});
    }
    public void commit(boolean books,long generation,JSONArray revisions,int start) throws Exception {
        if(start==revisions.length()) return;
        db.beginTransaction();
        try {
            if(generation()!=generation) throw new IOException("保险库已被其他会话修改，请刷新。");
            for(int i=start;i<revisions.length();i++) append(db,books,revisions.getJSONObject(i));
            db.execSQL("UPDATE vault_info SET generation=generation+1 WHERE singleton=1");
            db.setTransactionSuccessful();
        } finally { db.endTransaction(); }
    }
    public void close(){ try { db.close(); } finally { Arrays.fill(key,(byte)0); } }
}
