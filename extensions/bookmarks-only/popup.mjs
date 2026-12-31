// 仅书签弹窗。首次合并必须来自当前配对的成功预览，关闭弹窗后确认状态随之失效。
const api = globalThis.browser ?? chrome;
const element = id => document.getElementById(id);
const status = element('status'), token = element('token');
const preview = element('preview'), merge = element('merge');
let interacted = false, busy = false, confirmed;

api.storage.local.get(['bookmarkConnected', 'lastSync', 'bookmarkLastError']).then(saved => {
  // 首次读取可能晚于用户操作，不能覆盖预览计数或失败原因。
  if (interacted) return;
  status.textContent = saved.bookmarkLastError ? '同步未完成：' + saved.bookmarkLastError :
    saved.bookmarkConnected ? '自动同步已启用' + (saved.lastSync ? ' · 最近成功 ' + new Date(saved.lastSync).toLocaleString() : '') :
    '尚未连接，请先预览并确认合并。';
}).catch(() => {
  if (!interacted) status.textContent = '无法读取连接状态，请检查扩展权限。';
});

async function call(action) {
  const result = await api.runtime.sendMessage({action});
  if (!result?.payload) throw new Error(result?.error || '书签后台无响应');
  return result.payload;
}

// 预览和合并共用忙状态。每次尝试先消费旧确认，失败必须重新预览。
async function run(action) {
  if (busy) return;
  interacted = busy = true;
  preview.disabled = token.disabled = merge.disabled = true;
  const previous = confirmed;
  confirmed = undefined;
  try {
    const {pairingToken} = await api.storage.local.get('pairingToken');
    if (action === 'merge') {
      if (!previous || previous !== pairingToken) throw new Error('配对已改变，请重新预览');
      const result = await call('merge');
      status.textContent = result.message ?? '同步中';
      return;
    }
    const value = token.value.trim();
    if (value) {
      if (atob(value).length !== 32) throw new Error('配对密钥长度无效');
      if (pairingToken && value !== pairingToken) throw new Error('已有其他配对，请先检查');
      if (!pairingToken) await api.storage.local.set({pairingToken:value});
      token.value = '';
    }
    if (!value && !pairingToken) throw new Error('请先输入收藏夹配对密钥');
    const result = await call('preview');
    status.textContent = '本浏览器 ' + result.localCount + ' 条，共享收藏夹 ' + result.remoteCount + ' 条';
    confirmed = value || pairingToken;
  } catch (error) {
    status.textContent = error.message;
  } finally {
    busy = preview.disabled = token.disabled = false;
    merge.disabled = !confirmed;
  }
}

token.oninput = () => {
  interacted = true;
  confirmed = undefined;
  merge.disabled = true;
  status.textContent = '请重新预览并确认合并。';
};
preview.onclick = () => run('preview');
merge.onclick = () => run('merge');
