package org.gcsa.pbsync;

// 恢复只发布一个清单。按条目流式串起不可变历史，恢复过程失败时不可见的密文不能被误认为有效库。
import org.json.*;
import java.io.IOException;
import java.util.*;

final class RemoteRestore {
    private final RemoteVault target;
    private final RevisionBackend source;
    private final Map<String,String> chunks=new HashMap<>(),versions=new HashMap<>();
    private final Set<String> parents=new HashSet<>();
    private final Map<String,JSONObject> pages=new HashMap<>();
    private String current="",tail="";
    RemoteRestore(RemoteVault target,RevisionBackend source) { this.target=target; this.source=source; }
    void publish(JSONObject root) throws Exception {
        RemoteLookup lookup=new RemoteLookup(target,root.getJSONObject("lookup"));
        visitSource((books,winner,row)->{
            JSONObject item=row.getJSONObject("item"); String id=item.getString("id"),revision=row.getString("id");
            if(!current.isEmpty() && !current.equals(id)) throw new IOException("备份缺少当前修订。");
            current=id;
            JSONArray parts=item.getJSONArray("attachments");
            for(int i=0;i<parts.length();i++) copyAttachment(parts.getJSONObject(i));
            JSONArray ancestry=row.getJSONArray("parents");
            for(int i=0;i<ancestry.length();i++) parents.add(ancestry.getString(i));
            JSONArray previous=new JSONArray(); if(!tail.isEmpty()) previous.put(tail);
            tail=target.put(new JSONObject().put("revision",row).put("previous",previous),"entry/"+id);
            versions.put(revision,tail);
            if(!winner) return;
            if(!versions.keySet().containsAll(parents)) throw new IOException("备份缺少父修订。");
            JSONArray branches=new JSONArray();
            for(var old:versions.entrySet()) if(!old.getKey().equals(revision) && !parents.contains(old.getKey())) branches.put(old.getValue());
            JSONObject summary=RemoteVault.indexRow(row,tail,branches);
            String slot=RemoteVault.slot(books,id);
            pages.computeIfAbsent(slot,ignored->new JSONObject()).put(id,summary);
            lookup.replace(books,null,summary);
            JSONArray max=root.getJSONArray("max"); int pos=books?0:1;
            max.put(pos,Math.max(max.getLong(pos),item.getLong("order")));
            current=""; tail=""; parents.clear(); versions.clear();
        });
        if(!current.isEmpty() || pages.isEmpty()) throw new VaultException("备份不完整。");
        for(var page:pages.entrySet()) root.getJSONObject("pages").put(page.getKey(),target.put(page.getValue(),"index/"+page.getKey()));
        lookup.flush(); root.put("generation",1).put("operation",UUID.randomUUID().toString());
        target.publishRestored(root);
    }
    /** 首次开启同步期间不跨网络请求持有 SQL 事务。逐条读取历史，源库变化时不发布清单。 */
    private void visitSource(RevisionBackend.Visitor visitor) throws Exception {
        if (!(source instanceof VaultExchange.Local local)) {
            source.visitHistory(visitor);
            return;
        }
        long version = local.generation();
        for (var entry : local.syncHeads().entrySet()) {
            var head = entry.getValue();
            JSONObject winner = null;
            for (JSONObject row : local.itemHistory(entry.getKey())) {
                if (!entry.getKey().equals(row.getJSONObject("item").getString("id")))
                    throw new VaultException("本机的记录不一致，请检查备份。");
                if (head.revision().equals(row.getString("id"))) winner = row;
                else visitor.row(head.books(), false, row);
            }
            if (winner == null) throw new VaultException("本机缺少最新版本，请检查备份。");
            visitor.row(head.books(), true, winner);
        }
        if (version != local.generation()) throw new VaultException("本地有新改动，请重新连接。");
    }

    private void copyAttachment(JSONObject part) throws Exception {
        byte[] bytes=AttachmentBlocks.read(source,part);
        try {
            int offset=0; JSONArray list=part.getJSONArray("chunks");
            for(int i=0;i<list.length();i++) {
                JSONObject block=list.getJSONObject(i); String digest=block.getString("digest"); int size=block.getInt("size");
                if (!chunks.containsKey(digest)) {
                    byte[] piece = Arrays.copyOfRange(bytes, offset, offset + size);
                    try { chunks.put(digest, target.putChunk(digest, piece)); }
                    finally { Arrays.fill(piece, (byte)0); }
                }
                block.put("ref",chunks.get(digest)); offset+=size;
            }
        } finally { Arrays.fill(bytes,(byte)0); }
    }
}
