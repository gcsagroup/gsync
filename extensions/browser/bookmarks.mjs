// 扩展书签合并。浏览器操作由注入的 API 执行，存储由本机配对或直连会话分别提供。
import {canonical,delta,validateRemote} from './policy.mjs';
import {ROOTS,browserNodes,browserSnapshot,browserWritePlan,isBrowserRoot} from './bookmark-tree.mjs';

// 同一实例串行合并，删除事件可在同步期间独立记录，不依赖临时快照。
export class BookmarkSync {
  constructor(api,native,writer=null) {
    this.api=api;
    this.native=native;
    this.writer=writer;
    this.running=false;
  }
  // 书签树与扩展存储分别落盘。浏览器异常退出后，两者缺一条记录不能作为删除凭据。
  async recordRemoval(browserID, info) {
    const {bookmarkConnected,bookmarkMapping={}} = await this.api.storage.local.get(['bookmarkConnected','bookmarkMapping']);
    if (!bookmarkConnected) return;
    const records = {};
    const pending = [{id:browserID,children:info?.node?.children}];
    while (pending.length) {
      const {id,children} = pending.pop();
      const uuid = bookmarkMapping[id];
      if (uuid) records['bookmarkRemoval:'+uuid] = true;
      for (const child of children ?? []) pending.push(child);
    }
    if (Object.keys(records).length) await this.api.storage.local.set(records);
  }
  // 只有已经收到删除事件的缺失项才能上报，防止浏览器回滚快照后误删远端。
  async #confirmedDelta(nodes, baseline) {
    const change = delta(nodes, baseline);
    // 缺少 Firefox 菜单等原生根时，本地仅承载其子项，不能把普通目录的位置写回系统根。
    change.items = change.items.filter(item => !isBrowserRoot(item.id) || !item.parentID);
    change.deleted = change.deleted.filter(id => !isBrowserRoot(id));
    if (change.deleted.length) {
      const records = await this.api.storage.local.get(change.deleted.map(id => 'bookmarkRemoval:'+id));
      const confirmed = change.deleted.filter(id => records['bookmarkRemoval:'+id] === true);
      if (confirmed.length < change.deleted.length) {
        // 缺少删除事件时，整棵树可能来自较早的磁盘快照。避免把旧标题与旧顺序写回。
        // 保留此次本地状态以供核对；新建条目与已确认的删除仍可上传。
        await this.api.storage.local.set({bookmarkIncompleteSnapshot:nodes});
        change.items = change.items.filter(item => !Object.hasOwn(baseline,item.id));
      }
      change.deleted = confirmed;
    }
    // 连同旧字段发送，App 只提交真正改变的字段，保留另一端更新的标题或备注。
    change.baselines = Object.fromEntries(change.items.flatMap(item => {
      const value = baseline[item.id.toLowerCase()];
      return typeof value === 'string' ? [[item.id.toLowerCase(), JSON.parse(value)]] : [];
    }));
    return change;
  }
  // 首次接入时，已通过文件交换对齐的书签可以共用身份。相同条目按出现次数逐个匹配。
  async #matchFirstSnapshot(snapshot) {
    const remote = await this.native({command:'bookmarks.pull'});
    validateRemote(remote.items, remote.deleted);
    const signature = (item, parent) => JSON.stringify([parent,item.kind,item.title,item.urls?.[0] ?? '']);
    const reserved = new Set(snapshot.nodes.map(item => item.id));
    const remoteIDs = new Set(remote.items.map(item => item.id));
    const candidates = new Map();
    for (const item of [...remote.items].sort((a,b) => b.order-a.order || b.id.localeCompare(a.id))) {
      // 内置根即使被旧版写回到普通父目录下，也不能认领用户的同名目录。
      if (reserved.has(item.id) || isBrowserRoot(item.id)) continue;
      const key = signature(item,item.parentID ?? ROOTS.toolbar);
      if (!candidates.has(key)) candidates.set(key,[]);
      candidates.get(key).push(item.id);
    }
    const parents = new Map();
    for (const item of snapshot.nodes) {
      if (!item.parentID) continue;
      const browserID = snapshot.local[item.id];
      item.parentID = parents.get(item.parentID) ?? item.parentID;
      if (remoteIDs.has(item.id)) continue;
      const match = candidates.get(signature(item,item.parentID))?.pop();
      if (!match) continue;
      parents.set(item.id,match);
      item.id = match;
      snapshot.mapping[browserID] = match;
    }
    if (parents.size) snapshot.mappingChanged=true;
  }
  // 预览可以和后台同步并发，只读取数量，不分配身份或回写映射。
  async preview() {
    const {bookmarkConnected}=await this.api.storage.local.get('bookmarkConnected');
    let localCount=0;
    for (const {node} of browserNodes(await this.api.bookmarks.getTree())) {
      if (node.url) localCount++;
    }
    const remote=await this.native({command:'bookmarks.pull'});
    validateRemote(remote.items,remote.deleted);
    return {localCount,remoteCount:remote.items.filter(n=>n.kind==='bookmark').length,connected:bookmarkConnected===true};
  }
  // 回读失败不能当成节点不存在。位置、内容发生并发变化时留给下一轮合并；
  // 同级索引可能被本轮插入或删除改变，不单凭索引判断并发编辑。
  async #unchangedNode(old,local) {
    const browserID=local[old.id];
    const [current]=await this.api.bookmarks.get(browserID);
    if(!current || current.id!==browserID) throw new Error('未找到待写书签，请重试同步');
    if(current.unmodifiable || current.parentId!==local[old.parentID] ||
        current.title!==old.title || (current.url??'')!==(old.urls[0]??'')) return null;
    return current;
  }

  // 快照按父到子排列，反向遍历即可先删叶子。只用单项删除，让浏览器保护并发新增的子项。
  async #removeDeleted(now,deleted,expected) {
    if(!deleted.length) return;
    const removed=new Set(deleted);
    for(let i=now.nodes.length-1;i>=0;i--) {
      const old=now.nodes[i], id=old.id;
      if(!removed.has(id) || isBrowserRoot(id)) continue;
      expected[id]=canonical(old);
      const current=await this.#unchangedNode(old,now.local);
      if(!current) continue;
      try {
        await this.api.bookmarks.remove(current.id);
      } catch(error) {
        // 非空目录保留到下一轮；权限和其他 API 故障必须反馈给用户。
        if(old.kind==='folder' && (await this.api.bookmarks.getChildren(current.id)).length) continue;
        throw error;
      }
      delete now.mapping[current.id];
      delete expected[id];
      now.mappingChanged=true;
    }
  }

  // 同步前和上传后各采集一份快照。第二份只补交下载期间到达的本机修改。
  async #exchange(firstConfirmed) {
    const storage=this.api.storage.local;
    const {bookmarkMapping:mapping={},bookmarkBaseline:baseline={},bookmarkConnected}=
      await storage.get(['bookmarkMapping','bookmarkBaseline','bookmarkConnected']);
    if(bookmarkConnected!==true && !firstConfirmed) throw new Error('首次合并需要在弹窗预览并确认');
    const before=browserSnapshot(await this.api.bookmarks.getTree(),mapping);
    if(bookmarkConnected!==true) {
      // 多次重试保留最早的合并前快照，不能拿部分写回后的结果覆盖它。
      const saved=await storage.get('bookmarkRecoverySnapshot');
      if(!saved.bookmarkRecoverySnapshot) await storage.set({bookmarkRecoverySnapshot:before.nodes});
      await this.#matchFirstSnapshot(before);
    }
    // 上传前持久化新身份，回执丢失后仍能复用同一编号。
    if(before.mappingChanged) await storage.set({bookmarkMapping:mapping});
    const change=await this.#confirmedDelta(before.nodes,baseline);
    let remote=await this.native({command:'bookmarks.apply',...change});
    validateRemote(remote.items,remote.deleted);

    const now=browserSnapshot(await this.api.bookmarks.getTree(),mapping);
    if(now.mappingChanged) {
      await storage.set({bookmarkMapping:mapping});
      now.mappingChanged=false;
    }
    const sent=Object.fromEntries(before.nodes.map(n=>[n.id,canonical(n)]));
    const arrived=await this.#confirmedDelta(now.nodes,sent);
    if(arrived.items.length || arrived.deleted.length) {
      remote=await this.native({command:'bookmarks.apply',...arrived});
      validateRemote(remote.items,remote.deleted);
    }
    const acknowledged=new Set([...change.deleted,...arrived.deleted,...remote.deleted]);
    return {now,remote,acknowledged,baseline};
  }

  // 浏览器以实际子项数限制插入位置。原生写入只有在明确回退时才交给扩展创建。
  async #createNode(now,item,parentId) {
    const siblings=await this.api.bookmarks.getChildren(parentId);
    const index=Math.min(Math.max(0,item.order),siblings.length);
    const nativeNode=await this.writer?.create(parentId,index,item,siblings);
    const node=nativeNode ?? await this.api.bookmarks.create({
      parentId,index,title:item.title,...(item.kind==='bookmark'?{url:item.urls[0]}:{})
    });
    now.mapping[node.id]=item.id;
    now.local[item.id]=node.id;
    now.mappingChanged=true;
  }

  async #updateNode(now,old,item,parentId,reordered) {
    if(old.kind!==item.kind) throw new Error('书签类型已变更');
    const actual=await this.#unchangedNode(old,now.local);
    // 未写入的远端改名不能成为本机基线，否则下轮会把本机旧标题当作改名再上传。
    if(!actual) return false;
    if(actual.title!==item.title || (actual.url??'')!==(item.urls[0]??'')) {
      if(!await this.writer?.existing('rename',actual,item)) {
        await this.api.bookmarks.update(actual.id,{
          title:item.title,...(item.kind==='bookmark'?{url:item.urls[0]}:{})
        });
      }
    }
    if(actual.parentId===parentId && actual.index===item.order) return true;
    // 同目录移动先扣除当前项，目标位置不能超过移出后的末尾。
    const siblings=await this.api.bookmarks.getChildren(parentId);
    const max=Math.max(0,siblings.length-(actual.parentId===parentId?1:0));
    const index=Math.min(Math.max(0,item.order),max);
    if(actual.parentId!==parentId || actual.index!==index) {
      await this.api.bookmarks.move(actual.id,{parentId,index});
      reordered.add(actual.parentId);
      reordered.add(parentId);
    }
    return true;
  }

  async #writeBack(now,remote) {
    const expected={}, byID=new Map(now.nodes.map(item=>[item.id,item]));
    const reordered=new Set();
    for(const id of Object.keys(now.rootMap)) expected[id]=canonical(byID.get(id));
    for(const item of browserWritePlan(remote.items,now)) {
      const parentId=now.local[item.parentID];
      if(!parentId) throw new Error('无法确定书签的目标目录');
      expected[item.id]=canonical(item);
      const old=byID.get(item.id);
      if(!old) {
        await this.#createNode(now,item,parentId);
        reordered.add(parentId);
        continue;
      }
      // 无需写入的节点不跨进程逐条回读。若本轮已改变同级位置，必须重新核对实际索引。
      if(!reordered.has(parentId) && old.parentID===item.parentID && old.order===item.order &&
          old.kind===item.kind && old.title===item.title && old.urls[0]===item.urls[0]) continue;
      if(!await this.#updateNode(now,old,item,parentId,reordered)) expected[item.id]=canonical(old);
    }
    await this.#removeDeleted(now,remote.deleted,expected);
    return expected;
  }

  async #finish({now,acknowledged,baseline},expected) {
    // 保留写回期间消失但尚未确认删除的编号，便于延迟到达的删除事件查找身份。
    const present=new Set();
    for(const {node} of browserNodes(await this.api.bookmarks.getTree())) present.add(node.id);
    for(const [browserID,id] of Object.entries(now.mapping)) {
      if(present.has(browserID) || (expected[id] && now.local[id]===browserID)) continue;
      delete now.mapping[browserID];
      now.mappingChanged=true;
    }
    const result={bookmarkConnected:true,lastSync:new Date().toISOString(),bookmarkLastError:''};
    const ids=Object.keys(expected);
    if(ids.length!==Object.keys(baseline).length || ids.some(id=>baseline[id]!==expected[id])) {
      result.bookmarkBaseline=expected;
    }
    if(now.mappingChanged) result.bookmarkMapping=now.mapping;
    await this.api.storage.local.set(result);
    now.mappingChanged=false;
    if(acknowledged.size) await this.api.storage.local.remove(Array.from(acknowledged,id=>'bookmarkRemoval:'+id));
    return {count:present.size,message:'已与本机 App 合并；跨设备状态请在 App 查看'};
  }

  // 首次合并必须由调用方明确确认。只在写回成功后推进字段基线，失败保留上次确认结果。
  async sync({firstConfirmed=false}={}) {
    if(this.running) return {busy:true};
    this.running=true;
    let now;
    try {
      await this.writer?.recoverCreate();
      const exchange=await this.#exchange(firstConfirmed);
      now=exchange.now;
      const expected=await this.#writeBack(now,exchange.remote);
      return await this.#finish(exchange,expected);
    } catch(error) {
      // 浏览器创建和删除无法整批回滚。中途失败只保存已落地的编号，不能确认未完成的字段基线。
      const recovery={bookmarkLastError:String(error?.message??'同步未完成').slice(0,2000)};
      if(now?.mappingChanged) recovery.bookmarkMapping=now.mapping;
      try {
        await this.api.storage.local.set(recovery);
      } catch(storageError) {
        if(now?.mappingChanged) throw new Error('同步中断且书签映射未保存，请核对已写入的收藏',{cause:storageError});
      }
      throw error;
    } finally {this.running=false;}
  }
}
