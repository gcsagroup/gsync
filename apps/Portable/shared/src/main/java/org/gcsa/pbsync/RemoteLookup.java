package org.gcsa.pbsync;

// 远端目录、文件夹树和站点索引共享相同分片与有序叶页格式。所有缓存仅属于本次读或写事务。
import org.json.JSONObject;
import java.net.URI;
import java.nio.charset.StandardCharsets;
import java.util.*;

final class RemoteLookup {
    private record Group(String id, JSONObject part, TreeMap<String,String> bounds, Map<String,JSONObject> dirty) {}
    private final RemoteVault vault;
    private final JSONObject roots;
    private final Map<String,JSONObject> shards=new HashMap<>();
    private final Map<String,Group> groups=new HashMap<>();
    RemoteLookup(RemoteVault vault,JSONObject roots) { this.vault=vault; this.roots=roots; }
    static String origin(String address) {
        try {
            URI uri=new URI(address);
            if(!"https".equalsIgnoreCase(uri.getScheme()) || uri.getHost()==null || uri.getRawUserInfo()!=null) return "";
            int port=uri.getPort();
            if(port==0 || port>65535) return "";
            return "https://"+uri.getHost().toLowerCase(Locale.ROOT)+(port<0 || port==443?"":":"+port);
        } catch(Exception invalid) { return ""; }
    }
    private static List<String> scopes(boolean books,JSONObject row) throws Exception {
        if(row==null || row.getBoolean("deleted")) return List.of();
        if(books) {
            String scope="d/"+row.getString("parent");
            return row.getString("kind").equals("folder")?List.of(scope,"folders"):List.of(scope);
        }
        String origin=origin(row.getString("url"));
        return row.getString("kind").equals("login") && !origin.isEmpty()?List.of("s/"+origin):List.of();
    }
    private static String key(long order,String id) {
        return String.format(Locale.ROOT,"%016x",order ^ Long.MIN_VALUE)+id;
    }
    private Group group(String scope) throws Exception {
        String id=RemoteVault.hash(scope.getBytes(StandardCharsets.UTF_8)).substring(0,64);
        Group known=groups.get(id);
        if(known!=null) return known;
        String prefix=id.substring(0,2);
        if(!shards.containsKey(prefix)) shards.put(prefix,roots.has(prefix)?vault.block(roots.getString(prefix),"lookup/"+prefix):new JSONObject());
        JSONObject part=shards.get(prefix);
        TreeMap<String,String> bounds=new TreeMap<>();
        if(part.has(id)) {
            JSONObject manifest=vault.block(part.getString(id),"group/"+id);
            for(Iterator<String> it=manifest.keys();it.hasNext();) { String b=it.next(); bounds.put(b,manifest.getString(b)); }
        }
        Group value=new Group(id,part,bounds,new HashMap<>()); groups.put(id,value); return value;
    }
    List<JSONObject> query(String scope,long order,String id,int limit) throws Exception {
        Group g=group(scope); String k=key(order,id);
        String start=Objects.requireNonNullElse(g.bounds.floorKey(k),"");
        List<JSONObject> rows=new ArrayList<>();
        for(String ref:g.bounds.tailMap(start).values()) {
            JSONObject leaf=vault.block(ref,"rows/"+g.id);
            List<String> positions=new ArrayList<>(); leaf.keys().forEachRemaining(positions::add);
            Collections.sort(positions);
            for(String pos:positions) if(pos.compareTo(k)>0) {
                rows.add(leaf.getJSONObject(pos));
                if(rows.size()==limit) return rows;
            }
        }
        return rows;
    }
    private void change(String scope,JSONObject row,boolean remove) throws Exception {
        Group g=group(scope);
        String k=key(row.getLong("order"),row.getString("id")), bound=Objects.requireNonNullElse(g.bounds.floorKey(k),"");
        if(!g.bounds.containsKey(bound)) {
            if(remove) return;
            g.bounds.put(bound,""); g.dirty.put(bound,new JSONObject());
        }
        if(!g.dirty.containsKey(bound)) g.dirty.put(bound,vault.block(g.bounds.get(bound),"rows/"+g.id));
        JSONObject leaf=g.dirty.get(bound);
        if(remove) {
            leaf.remove(k);
            if(leaf.length()==0) { g.bounds.remove(bound); g.dirty.remove(bound); }
        } else {
            leaf.put(k,row);
            if(leaf.length()>48) {
                List<String> keys=new ArrayList<>(); leaf.keys().forEachRemaining(keys::add); Collections.sort(keys);
                JSONObject right=new JSONObject();
                for(String pos:keys.subList(24,keys.size())) right.put(pos,leaf.remove(pos));
                g.bounds.put(keys.get(24),""); g.dirty.put(keys.get(24),right);
            }
        }
    }
    void replace(boolean books,JSONObject old,JSONObject row) throws Exception {
        String[] fields={"id","kind","title","url","username","parent","order"};
        JSONObject before=old==null?null:new JSONObject(old,fields),after=new JSONObject(row,fields);
        if(old!=null && old.getBoolean("deleted")==row.getBoolean("deleted") && before.toString().equals(after.toString())) return;
        for(String scope:scopes(books,old)) change(scope,before,true);
        for(String scope:scopes(books,row)) change(scope,after,false);
    }
    void flush() throws Exception {
        for(Group g:groups.values()) {
            for(var leaf:g.dirty.entrySet()) g.bounds.put(leaf.getKey(),vault.put(leaf.getValue(),"rows/"+g.id));
            if(g.bounds.isEmpty()) g.part.remove(g.id);
            else g.part.put(g.id,vault.put(new JSONObject(g.bounds),"group/"+g.id));
        }
        for(var part:shards.entrySet()) {
            if(part.getValue().length()==0) roots.remove(part.getKey());
            else roots.put(part.getKey(),vault.put(part.getValue(),"lookup/"+part.getKey()));
        }
    }
}
