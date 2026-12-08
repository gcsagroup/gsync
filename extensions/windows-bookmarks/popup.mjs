// 扩展弹窗仅显示本浏览器的连接状态和重试操作，配对材料不进入界面或剪贴板。
const api = globalThis.browser ?? chrome;
const status = document.getElementById('status');
const button = document.getElementById('sync');
document.getElementById('title').textContent = api.runtime.getManifest().name;
async function refresh() {
  const state = await api.storage.local.get(['lastSync', 'bookmarkLastError']);
  status.textContent = state.bookmarkLastError || (state.lastSync
    ? '最近同步 ' + new Date(state.lastSync).toLocaleString() : '等待 PBsync 完成连接');
}
async function synchronize(action) {
  button.disabled = true;
  try {
    const result = await api.runtime.sendMessage({action});
    if (!result.ok) throw new Error(result.error);
    await refresh();
  } catch (error) { status.textContent = error.message; }
  finally { button.disabled = false; }
}
button.onclick = () => synchronize('sync');
api.storage.onChanged.addListener(refresh);
// 桌面向导打开本扩展专用页面时直接连接；后台仍要求有效邀请，地址中不含授权材料。
if (location.hash === '#connect') synchronize('connect');
else refresh();
