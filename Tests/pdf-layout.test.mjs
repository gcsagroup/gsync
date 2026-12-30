// 将 Android 的实际排版脚本放到合成 DOM 中，核对分页和裁剪。无需打开网页或启动 WebView。
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import test from 'node:test';
import vm from 'node:vm';

const source = readFileSync(new URL('../apps/Portable/android/src/main/res/raw/pdf_text_layout.js',
                                  import.meta.url), 'utf8');

function element(tagName, style = {}, children = []) {
  const node = {
    nodeType: 1, tagName, firstChild: children[0], reads: 0,
    style: {visibility: 'visible', opacity: '1', clip: 'auto', ...style},
    getBoundingClientRect() {
      this.reads++;
      return {left: 0, right: 60, top: 90, bottom: 110, width: 60, height: 20};
    }
  };
  children.forEach((child, i) => { child.nextSibling = children[i + 1]; });
  return node;
}

function layout(body, last = false) {
  const context = {window: {innerWidth: 100}, getComputedStyle: node => node.style,
                   document: {body, createRange: () => ({})}};
  return vm.runInNewContext(source, context)(100, 0, 100, last);
}

test('隐藏图片不截短当前页，普通容器不逐页测量布局', () => {
  const hidden = element('IMG', {visibility: 'hidden'});
  const containers = Array.from({length: 100}, () => element('DIV'));
  const body = element('BODY', {}, [...containers, hidden]);
  assert.equal(layout(body)[1], 100);
  assert.equal([body, hidden, ...containers].reduce((n, node) => n + node.reads, 0), 0);
});

test('可见子项可覆盖祖先的隐藏状态，裁剪区和末页仍按实际边界处理', () => {
  const image = element('IMG');
  const wrapper = element('DIV', {visibility: 'hidden'}, [image]);
  assert.equal(layout(wrapper)[1], 90);
  assert.equal(layout(wrapper, true)[1], 100);
  const clipped = element('DIV', {overflowY: 'hidden'}, [image]);
  clipped.getBoundingClientRect = () => ({top: 0, bottom: 50});
  assert.equal(layout(clipped)[1], 100);
});
