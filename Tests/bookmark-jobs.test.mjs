// 用可控定时器模拟慢速同步、浏览器变更和存储失败，不访问实际浏览器或本机宿主。
import test from 'node:test';
import assert from 'node:assert/strict';
import {bookmarkJobs} from '../extensions/bookmarks-only/bookmark-jobs.mjs';

function fixture(connected = true) {
  const timers = [], badges = [], calls = [];
  const api = {
    storage:{local:{get:async () => ({bookmarkConnected:connected})}},
    action:{setBadgeText:async ({text}) => badges.push(text)}
  };
  const sync = {sync:async options => calls.push(options.firstConfirmed)};
  const jobs = bookmarkJobs(api, sync, task => timers.push(task));
  return {jobs, sync, timers, badges, calls};
}

test('慢速自动同步期间多次变动只补一轮，合并不能误报成功', async () => {
  const {jobs, sync, timers, badges, calls} = fixture();
  const release = Promise.withResolvers();
  sync.sync = async options => { calls.push(options.firstConfirmed); await release.promise; };
  jobs.schedule();
  jobs.schedule();
  const running = timers.shift()();
  jobs.schedule();
  jobs.schedule();
  await assert.rejects(jobs.manual('merge'), /稍后重试/);
  assert.deepEqual([timers.length, badges.length], [0, 0]);
  release.resolve();
  await running;
  assert.equal(timers.length, 1);
  await timers.shift()();
  assert.deepEqual(calls, [false, false]);
  assert.deepEqual(badges, ['', '']);
});

test('未连接时只响应手动确认，失败后仍处理延迟事件', async () => {
  const {jobs, sync, timers, calls} = fixture(false);
  jobs.schedule();
  sync.preview = async () => { await timers.shift()(); throw new Error('预览失败'); };
  await assert.rejects(jobs.manual('preview'), /预览失败/);
  await timers.shift()();
  assert.deepEqual(calls, []);
  await jobs.manual('merge');
  assert.deepEqual(calls, [true]);
});

test('删除凭据写入失败只提示错误，成功后才触发同步', async () => {
  const {jobs, sync, timers, badges} = fixture();
  sync.recordRemoval = async () => { throw new Error('存储已满'); };
  await jobs.removed('1', {});
  assert.deepEqual(badges, ['!']);
  assert.equal(timers.length, 0);
  sync.recordRemoval = async () => {};
  await jobs.removed('1', {});
  assert.equal(timers.length, 1);
});
