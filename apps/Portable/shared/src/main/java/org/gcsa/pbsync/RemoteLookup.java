package org.gcsa.pbsync;

// 远端目录、文件夹树和站点索引共享相同分片与有序叶页格式。所有缓存仅属于本次读或写事务。
import org.json.JSONObject;
import java.net.URI;
import java.nio.charset.StandardCharsets;
import java.util.*;

final class RemoteLookup {
    // 调用方按块名和用途校验不可变对象。索引只维护本次事务的目录和叶页。
    interface Load { JSONObject read(String ref, String kind) throws Exception; }
    interface Save { String write(JSONObject value, String kind) throws Exception; }
    private static final String[] FIELDS = {"id","kind","title","url","username","parent","order"};
    private record Group(String id, JSONObject part, TreeMap<String,String> bounds, Map<String,JSONObject> dirty) {}
    private final Load load;
    private final Save save;
    private final JSONObject roots;
    private final Map<String,JSONObject> shards=new HashMap<>();
    private final Map<String,Group> groups=new HashMap<>();
    private final Set<String> changed = new HashSet<>();
    RemoteLookup(RemoteVault vault,JSONObject roots) { this(roots, vault::block, vault::put); }
    RemoteLookup(JSONObject roots, Load load, Save save) {
        this.roots = roots;
        this.load = load;
        this.save = save;
    }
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
    // 与 C++ 端共享按有符号序号、身份排序的固定宽度键，避免每行构造 Formatter。
    static String key(long order,String id) {
        String hex = Long.toHexString(order ^ Long.MIN_VALUE);
        return "0000000000000000".substring(hex.length()) + hex + id;
    }
    private Group group(String scope) throws Exception {
        Group known=groups.get(scope);
        if(known!=null) return known;
        String id=RemoteVault.hash(scope.getBytes(StandardCharsets.UTF_8)).substring(0,64);
        String prefix=id.substring(0,2);
        if(!shards.containsKey(prefix)) shards.put(prefix,roots.has(prefix)?load.read(roots.getString(prefix),"lookup/"+prefix):new JSONObject());
        JSONObject part=shards.get(prefix);
        TreeMap<String,String> bounds=new TreeMap<>();
        if(part.has(id)) {
            JSONObject manifest=load.read(part.getString(id),"group/"+id);
            for(Iterator<String> it=manifest.keys();it.hasNext();) { String b=it.next(); bounds.put(b,manifest.getString(b)); }
        }
        Group value=new Group(id,part,bounds,new HashMap<>()); groups.put(scope,value); return value;
    }
    // 新分裂的页还没有远端引用。事务内查询和后续修改必须看到同一份暂存内容。
    private JSONObject leaf(Group group, String bound) throws Exception {
        JSONObject pending = group.dirty.get(bound);
        return pending != null ? pending : load.read(group.bounds.get(bound), "rows/" + group.id);
    }
    List<JSONObject> query(String scope,long order,String id,int limit) throws Exception {
        if (limit <= 0) return List.of();
        Group g=group(scope); String k=key(order,id);
        String start=Objects.requireNonNullElse(g.bounds.floorKey(k),"");
        List<JSONObject> rows=new ArrayList<>();
        for(String bound:g.bounds.tailMap(start).keySet()) {
            JSONObject leaf=leaf(g, bound);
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
        JSONObject leaf=leaf(g, bound);
        if (remove && !leaf.has(k)) return;
        changed.add(scope);
        g.dirty.put(bound, leaf);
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
        // 相同投影只更新主索引。逐字段比较，不依赖 JSON 字段序或整数的装箱宽度。
        if (old != null && old.getBoolean("deleted") == row.getBoolean("deleted")) {
            boolean same = true;
            for (String field : FIELDS) {
                if (field.equals("order") ? old.getLong(field) != row.getLong(field)
                        : !old.getString(field).equals(row.getString(field))) { same = false; break; }
            }
            if (same) return;
        }
        JSONObject before=old==null?null:new JSONObject(old,FIELDS),after=new JSONObject(row,FIELDS);
        for(String scope:scopes(books,old)) change(scope,before,true);
        for(String scope:scopes(books,row)) change(scope,after,false);
    }
    /** 仅读取的目录不能生成新版本。即使最后一页已删除，也须移除空目录和空分片的入口。 */
    void flush() throws Exception {
        Set<String> prefixes = new HashSet<>();
        for(String scope:changed) {
            Group g = groups.get(scope);
            prefixes.add(g.id.substring(0, 2));
            for(var leaf:g.dirty.entrySet()) g.bounds.put(leaf.getKey(),save.write(leaf.getValue(),"rows/"+g.id));
            if(g.bounds.isEmpty()) g.part.remove(g.id);
            else g.part.put(g.id,save.write(new JSONObject(g.bounds),"group/"+g.id));
        }
        for(String prefix:prefixes) {
            JSONObject part = shards.get(prefix);
            if(part.length()==0) roots.remove(prefix);
            else roots.put(prefix,save.write(part,"lookup/"+prefix));
        }
        for (String scope : changed) groups.get(scope).dirty.clear();
        changed.clear();
    }
}
