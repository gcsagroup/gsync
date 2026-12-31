// 单个扩展后台实例共享调度状态。持久化的身份、删除凭据和断点由 BookmarkSync 管理。

// 手动预览与合并共用一个执行槽。运行期间的变更合并为一次后续检查，避免把 busy 当成同步成功。
export function bookmarkJobs(api, sync, delay = setTimeout) {
  let active = false, scheduled = false, pending = false;

  async function badge(text) {
    // 浏览器工具栏被关闭时，徽标失败不能改变已经落盘的同步结果。
    try { await api.action.setBadgeText({text}); } catch { /* 徽标仅作提示 */ }
  }

  function schedule() {
    if (active) { pending = true; return; }
    if (scheduled) return;
    scheduled = true;
    delay(async () => {
      scheduled = false;
      if (active) { pending = true; return; }
      try { await run('auto'); } catch { await badge('!'); }
    }, 1000);
  }

  async function run(action) {
    if (active) throw new Error('正在处理收藏夹，请稍后重试。');
    active = true;
    try {
      if (action === 'preview') return await sync.preview();
      if (action === 'auto' && !(await api.storage.local.get('bookmarkConnected')).bookmarkConnected) return;
      const result = await sync.sync({firstConfirmed:action === 'merge'});
      await badge('');
      return result;
    } finally {
      active = false;
      if (pending) {
        pending = false;
        schedule();
      }
    }
  }

  // 浏览器删除事件必须先持久化。记录失败不能把缺失的本地书签解释为已经确认的远端删除。
  async function removed(id, info) {
    try {
      await sync.recordRemoval(id, info);
      schedule();
    } catch {
      await badge('!');
    }
  }

  async function manual(action) {
    if (action !== 'preview' && action !== 'merge') throw new Error('不支持的操作');
    return run(action);
  }
  return {schedule, removed, manual};
}
