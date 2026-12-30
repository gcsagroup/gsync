// 扩展保留事件监听和逐项回读；宿主只向自己所属的浏览器进程发送书签数据指令。
export class NativeWrites {
  constructor(api) { this.api = api; }
  // 同一实例共享探测结果，避免并行调用在首次授权记录写入前重复请求系统授权。
  supports() {
    return this.probe ??= this.#probe();
  }
  async #probe() {
    try {
      const response = await this.api.runtime.sendNativeMessage('com.gcsa.pbsync',{nativeBookmarkRoute:'available'});
      if (response?.outcome !== 'available') return false;
      const {nativeAccessRequested} = await this.api.storage.local.get('nativeAccessRequested');
      if (!nativeAccessRequested) {
        await this.api.storage.local.set({nativeAccessRequested:true});
        // 首次系统授权独立于同步；等待确认期间走扩展。
        this.api.runtime.sendNativeMessage('com.gcsa.pbsync',{nativeBookmarkRoute:'authorize'}).catch(()=>{});
      }
      return true;
    } catch { return false; }
  }
  // 所有可在本地判定的回退都先于持久化。未发出请求时留下待恢复记录会阻塞后续同步。
  async #prepare(operation, parent, index, item, siblings) {
    if (!Number.isInteger(index) || index < 0 || index >= siblings.length || siblings.length > 3000 ||
        siblings.some(n => !n.url || n.unmodifiable) || !(await this.supports())) return null;
    // 浏览器更新下载到磁盘时，正在运行的引擎可能仍是旧版。缺少实际版本证据时保守回退。
    const hints = await globalThis.navigator?.userAgentData?.getHighEntropyValues(['fullVersionList']).catch(()=>null);
    const runtimeVersions = (hints?.fullVersionList ?? []).map(entry=>entry.version);
    const request = {operation,parent,index,title:item.title,url:item.urls?.[0],runtimeVersions,
      children:siblings.map(n => ({id:n.id,title:n.title,url:n.url}))};
    return new TextEncoder().encode(JSON.stringify(request)).length > 900000 ? null : request;
  }
  // 发出后只有宿主明确返回 fallback 才能改由浏览器执行，异常和未知回执必须回读。
  async #send(request) {
    const result = await this.api.runtime.sendNativeMessage('com.gcsa.pbsync',{nativeBookmarkRoute:'write',request});
    return result?.outcome ?? 'uncertain';
  }
  // 仅接管唯一匹配的新增节点。若映射已落盘但清理标记失败，下次只需清理标记。
  async recoverCreate() {
    const {pendingNativeCreate:pending} = await this.api.storage.local.get('pendingNativeCreate');
    if (!pending) return null;
    const seen = new Set(pending.before);
    const current = await this.api.bookmarks.getChildren(pending.parent);
    const added = current.filter(n => !seen.has(n.id) && n.title === pending.title && n.url === pending.url);
    if (added.length !== 1) throw new Error('原生新增的结果待核对，已暂停重复写入');
    const {bookmarkMapping={}} = await this.api.storage.local.get('bookmarkMapping');
    const id = added[0].id;
    if (Object.hasOwn(bookmarkMapping,id)) {
      if (bookmarkMapping[id] !== pending.uuid) throw new Error('原生新增的书签身份已变化，请核对后再同步');
    } else {
      bookmarkMapping[id] = pending.uuid;
      await this.api.storage.local.set({bookmarkMapping});
    }
    await this.api.storage.local.remove('pendingNativeCreate');
    return added[0];
  }
  // 在发送前记录原有身份，调用方只有收到 null 才可通过浏览器再次创建。
  async create(parent,index,item,siblings) {
    if (item.kind !== 'bookmark') return null;
    const request = await this.#prepare('create',parent,index,item,siblings);
    if (!request) return null;
    await this.api.storage.local.set({pendingNativeCreate:{uuid:item.id,parent,title:item.title,url:item.urls[0],before:siblings.map(n=>n.id)}});
    const outcome = await this.#send(request);
    if (outcome !== 'fallback') return this.recoverCreate();
    await this.api.storage.local.remove('pendingNativeCreate');
    return null;
  }
  // 原生路由仅处理同网址改名。发送前后均从同一父目录检查节点身份。
  async existing(operation, node, item) {
    // 删除由拥有当前节点身份的浏览器 API 完成，避免宿主读取配置或系统自动化
    // 等待拖住整轮同步。目录是否为空、并发内容保护仍由书签引擎逐项核对。
    if (operation !== 'rename' || !node.url || node.unmodifiable || node.url !== item.urls[0] || !(await this.supports())) return false;
    const siblings = await this.api.bookmarks.getChildren(node.parentId);
    const index = siblings.findIndex(n => n.id === node.id);
    if (index < 0 || siblings[index].title !== node.title || siblings[index].url !== node.url) throw new Error('待写书签已变化');
    const request = await this.#prepare(operation,node.parentId,index,item,siblings);
    if (!request || await this.#send(request) === 'fallback') return false;
    const latest = (await this.api.bookmarks.getChildren(node.parentId)).find(n=>n.id===node.id);
    if (latest?.title === item.title && latest?.url === node.url) return true;
    throw new Error('原生操作结果待核对，已暂停本轮写回');
  }
}
