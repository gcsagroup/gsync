// 以字符数代替字体测量，验证 Windows 路径转换、目录边界与深层路径测量次数。
import {readFileSync} from 'node:fs';
import vm from 'node:vm';
import assert from 'node:assert/strict';
import test from 'node:test';

const script = new URL('../apps/Windows/qt/qml/PathDisplay.js', import.meta.url);
const paths = vm.createContext({});
vm.runInContext(readFileSync(script, 'utf8').replace('.pragma library', ''), paths);

test('手输盘符与共享路径按相同分隔符比较，服务网址不改写', () => {
  assert.equal(paths.nativePath('D:/资料/目录'), 'D:\\资料\\目录');
  assert.equal(paths.nativePath('//host/share/目录'), '\\\\host\\share\\目录');
  for (const address of ['https://host:80/dav/a', '/dav/a', '', 'relative/x'])
    assert.equal(paths.nativePath(address), address);
});

test('紧凑显示保留根、末级、文件和目录尾斜杠', () => {
  for (const root of ['D:\\', '\\\\host\\share\\', 'https://host:80/', '/']) {
    const sep = root.slice(-1);
    const path = root + 'long-directory' + sep + '工作' + sep + '资料.gsync';
    const expected = root + '…' + sep + '工作' + sep + '资料.gsync';
    assert.equal(paths.compactPath(path, expected.length, s => s.length), expected);
    assert.equal(paths.compactPath(path + sep, expected.length + 1, s => s.length), expected + sep);
    assert.equal(paths.compactPath(path, path.length, s => s.length), path);
  }
});

test('深层路径只需对数次字体测量，并尽量保留完整前缀', () => {
  let calls = 0;
  const path = '/' + 'a/'.repeat(1024) + 'f';
  const short = paths.compactPath(path, 100, value => { calls++; return value.length; });
  assert.equal(short, '/' + 'a/'.repeat(47) + '…/a/f');
  assert.ok(calls <= 13);
});
