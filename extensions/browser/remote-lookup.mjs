// 目录和站点共用排序索引。每个组有自己的加密叶页，翻页只请求游标之后需要显示的部分。
import {originOf} from './policy.mjs';
const encoder=new TextEncoder();
async function groupId(scope) {
  const hash=new Uint8Array(await crypto.subtle.digest('SHA-256',encoder.encode(scope)));
  return Array.from(hash,b=>b.toString(16).padStart(2,'0')).join('');
}
function key(order,id) {
  return (BigInt(order)+(1n<<63n)).toString(16).padStart(16,'0')+id;
}
function scopes(books,row) {
  if(!row || row.deleted) return [];
  if(books) return row.kind==='folder'?['d/'+row.parent,'folders']:['d/'+row.parent];
  const origin=originOf(row.url);
  return row.kind==='login' && origin?['s/'+origin]:[];
}
function project(row) {
  return Object.fromEntries(['id','kind','title','url','username','parent','order'].map(k=>[k,row[k]]));
}
function lower(bounds,k) { return Object.keys(bounds).sort().findLast(b=>b<=k)??''; }

export class RemoteLookup {
  // roots 是当前事务的清单分片表。只有调用 flush 后才可发布该清单。
  constructor(vault,roots) { this.vault=vault; this.roots=roots; this.shards=new Map(); this.groups=new Map(); }
  async group(scope) {
    const id=await groupId(scope), prefix=id.slice(0,2);
    if(!this.shards.has(prefix)) {
      this.shards.set(prefix,this.roots[prefix]?await this.vault.block(this.roots[prefix],'lookup/'+prefix):{});
    }
    const part=this.shards.get(prefix);
    if(!this.groups.has(id)) {
      this.groups.set(id,{id,part,bounds:part[id]?await this.vault.block(part[id],'group/'+id):{},dirty:new Map()});
    }
    return this.groups.get(id);
  }
  async query(scope,after,limit) {
    const g=await this.group(scope), k=after?key(after.order,after.id):'', bound=lower(g.bounds,k), rows=[];
    for(const start of Object.keys(g.bounds).sort()) {
      if(start<bound) continue;
      const leaf=await this.vault.block(g.bounds[start],'rows/'+g.id);
      for(const pos of Object.keys(leaf).sort()) {
        if(pos>k) rows.push(leaf[pos]);
        if(rows.length===limit) return rows;
      }
    }
    return rows;
  }
  async change(scope,row,remove) {
    const g=await this.group(scope), k=key(row.order,row.id), bound=lower(g.bounds,k);
    if(!Object.hasOwn(g.bounds,bound)) {
      if(remove) return;
      g.bounds[bound]=''; g.dirty.set(bound,{});
    }
    if(!g.dirty.has(bound)) g.dirty.set(bound,await this.vault.block(g.bounds[bound],'rows/'+g.id));
    const leaf=g.dirty.get(bound);
    if(remove) {
      delete leaf[k];
      if(!Object.keys(leaf).length) { delete g.bounds[bound]; g.dirty.delete(bound); }
    } else {
      leaf[k]=row;
      const keys=Object.keys(leaf).sort();
      if(keys.length>48) {
        const right={};
        for(const pos of keys.slice(24)) { right[pos]=leaf[pos]; delete leaf[pos]; }
        g.bounds[keys[24]]=''; g.dirty.set(keys[24],right);
      }
    }
  }
  async replace(books,old,row) {
    const before=old && project(old), after=project(row);
    if(old?.deleted===row.deleted && Object.keys(after).every(k=>before[k]===after[k])) return;
    for(const scope of scopes(books,old)) await this.change(scope,before,true);
    for(const scope of scopes(books,row)) await this.change(scope,after,false);
  }
  async flush() {
    for(const g of this.groups.values()) {
      for(const [bound,leaf] of g.dirty) g.bounds[bound]=await this.vault.put(leaf,'rows/'+g.id);
      if(Object.keys(g.bounds).length) g.part[g.id]=await this.vault.put(g.bounds,'group/'+g.id);
      else delete g.part[g.id];
    }
    for(const [prefix,part] of this.shards) {
      if(Object.keys(part).length) this.roots[prefix]=await this.vault.put(part,'lookup/'+prefix);
      else delete this.roots[prefix];
    }
  }
}
