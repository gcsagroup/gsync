// Windows 书签扩展的本机连接。邀请仅用于配对，日常请求始终使用当前浏览器的独立密钥。
import {encrypt, decrypt} from './crypto.mjs';

export class BrowserConnection {
  constructor(api, channel, readInvitation) {
    this.api = api;
    this.channel = channel;
    this.readInvitation = readInvitation;
  }

  // 原生通道还需验证加密响应，避免把其他请求或过期邀请当作成功授权。
  async exchange(payload, token, enroll = false) {
    const wire = await encrypt(payload, token);
    const response = await this.api.runtime.sendNativeMessage('com.gcsa.pbsync.' + this.channel,
      {...wire, channel: this.channel, enroll});
    if (!response?.sealed) throw new Error(response?.error || '请先在 PB Sync 中连接此浏览器。');
    const result = await decrypt(response, token, wire);
    if (!result.ok) throw new Error(result.error);
    return result.payload;
  }

  async request(payload) {
    const {pairingToken, installationId} = await this.api.storage.local.get(['pairingToken', 'installationId']);
    if (!pairingToken) throw new Error('请在 PB Sync 的「同步与连接」中选择此浏览器。');
    return this.exchange({...payload, installationId}, pairingToken);
  }

  // 先持久化本配置的领取标识。响应中断后仅同一配置可以重试，同一安装目录的其他配置无法接手。
  async pair(explicit = false, requireInvitation = false) {
    const saved = await this.api.storage.local.get(['pairingToken', 'installationId', 'installRetryUntil']);
    // Firefox 重启后重新临时安装会保留扩展数据，本次真实安装仍需领取新邀请；成功回执后后台立即结束重试窗口。
    const installing = saved.installRetryUntil > Date.now();
    if (saved.pairingToken && !explicit && !installing) return;
    // 只有刚安装或用户点开弹窗的配置可以领取。其他配置的定时器不能抢领新邀请。
    if (!saved.pairingToken && !explicit && !installing)
      throw new Error('请在 PB Sync 点击连接，再在当前浏览器的扩展中点击立即同步。');
    let invitation;
    try { ({invitation} = await this.readInvitation()); }
    catch (error) { if (saved.pairingToken && !requireInvitation) return; throw error; }
    const installationId = saved.installationId || crypto.randomUUID();
    if (!saved.installationId) await this.api.storage.local.set({installationId});
    const result = await this.exchange({command: 'browser.enroll', installationId}, invitation, true);
    if (typeof result.token !== 'string' || atob(result.token).length !== 32) throw new Error('浏览器授权响应无效。');
    // 更换保险库时旧映射、删除记录都不可复用。要求新安装以保留旧配置的恢复快照。
    if (saved.pairingToken && saved.pairingToken !== result.token)
      throw new Error('此配置已绑定另一收藏夹。请使用新的浏览器配置连接当前收藏夹。');
    await this.api.storage.local.set({pairingToken: result.token});
  }
}
