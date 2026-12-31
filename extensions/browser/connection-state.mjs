// 完整扩展的连接状态。后台只持有一个已发布的解锁实例，持久化设置不包含解锁材料。

// open 只负责打开远端库，调用者在地址保存成功且本次选择仍有效后才能取得它。
export function connectionState(storage, open) {
  let current, epoch = 0, writes = Promise.resolve();

  // 串行化本机设置的读改写。网络解锁不占用队列，锁定不必等待服务器返回。
  function update(generation, operation) {
    function check() {
      if (generation !== epoch) throw new Error('连接已切换');
    }
    const task = writes.then(async () => {
      check();
      const result = await operation();
      check();
      return result;
    });
    writes = task.catch(() => {});
    return task;
  }

  async function change(action, access) {
    const generation = ++epoch;
    current?.close();
    current = undefined;
    const profile = await update(generation, async () => {
      await storage.session.clear();
      const settings = {connectionMode:action === 'useLocal' ? 'local' : 'webdav', remoteEnabled:false};
      if (action === 'unlockRemote') {
        const saved = await storage.local.get('remoteProfile');
        settings.remoteProfile = saved.remoteProfile || crypto.randomUUID();
      }
      await storage.local.set(settings);
      return settings.remoteProfile;
    });
    if (action !== 'unlockRemote') return;
    const opened = await open(access, profile);
    try {
      await update(generation, () => storage.local.set({remoteAddress:opened.vault.url.href}));
      // await 恢复前仍可能收到新的切换请求，最后一次检查与发布之间不能再让出执行权。
      if (generation !== epoch) throw new Error('连接已切换');
      current = opened;
    } catch (error) {
      opened.close();
      throw error;
    }
  }

  // 首次同步确认只适用于执行合并的那次解锁。旧回执不能替新会话开启自动同步。
  function enable(session) {
    if (!session || current !== session) throw new Error('连接已切换');
    return update(epoch, () => storage.local.set({remoteEnabled:true}));
  }

  return {change, enable, get current() { return current; }, get generation() { return epoch; }};
}
