// 对应 docs/format/vault-value.proto。超出 JS 安全范围的整数保留为 BigInt，避免修改清单时舍入历史时钟。
const encoder = new TextEncoder();
const decoder = new TextDecoder('utf-8', {fatal: true});
const limit = 2 * 1024 * 1024;
const invalid = () => { throw new Error('保险库二进制字段无效或超过限制'); };

function concat(parts) {
  const size = parts.reduce((sum, part) => sum + part.length, 0);
  if (size > limit) invalid();
  const output = new Uint8Array(size);
  let offset = 0;
  for (const part of parts) { output.set(part, offset); offset += part.length; }
  return output;
}
function integer(n) {
  if (n < 0n || n > 0xffffffffffffffffn) invalid();
  const bytes = [];
  do {
    const last = Number(n & 127n);
    n >>= 7n;
    bytes.push(n ? last | 128 : last);
  } while (n);
  return Uint8Array.from(bytes);
}
function field(tag, bytes) { return concat([[tag], integer(BigInt(bytes.length)), bytes]); }

// 编码支持的标量、字典与数组。映射按字段名排序，同一编码器重复打包结果一致。
export function encodeValue(value, depth = 0) {
  if (depth > 32) invalid();
  if (value === null) return Uint8Array.of(64,1);
  if (typeof value === 'string') return field(10,encoder.encode(value));
  if (typeof value === 'boolean') return Uint8Array.of(32,Number(value));
  if (typeof value === 'number' || typeof value === 'bigint') {
    if (typeof value === 'number' && !Number.isSafeInteger(value)) invalid();
    const n = BigInt(value);
    return n < 0n ? concat([[24],integer(-2n*n-1n)]) : concat([[16],integer(n)]);
  }
  if (value instanceof Uint8Array) return field(42,value);
  if (Array.isArray(value)) return field(50,concat(value.map(v => field(10,encodeValue(v,depth+1)))));
  if (!value || typeof value !== 'object') invalid();
  return field(58,concat(Object.keys(value).sort().map(key => field(10,concat([
    field(10,encoder.encode(key)),field(18,encodeValue(value[key],depth+1))
  ])))));
}
class Reader {
  constructor(bytes) { this.bytes=bytes; this.pos=0; }
  get done() { return this.pos===this.bytes.length; }
  number() {
    let value=0n;
    for (let i=0; i<10; i++) {
      if (this.done) invalid();
      const b=this.bytes[this.pos++];
      if (i===9 && b>1) invalid();
      value |= BigInt(b&127)<<BigInt(7*i);
      if (b<128) return value;
    }
    invalid();
  }
  block() {
    const n=Number(this.number());
    if (!Number.isSafeInteger(n) || n>this.bytes.length-this.pos) invalid();
    const result=this.bytes.subarray(this.pos,this.pos+n);
    this.pos+=n;
    return result;
  }
}
// 解析每一层时强制消费所有输入，使用无原型字典承载来自网络的键。
export function decodeValue(bytes) {
  if (!(bytes instanceof Uint8Array) || bytes.length>limit) invalid();
  let budget=100000;
  function read(data,depth) {
    if (--budget<0 || depth>32) invalid();
    const r=new Reader(data), tag=Number(r.number());
    let value;
    switch(tag) {
      case 10: value=decoder.decode(r.block()); break;
      case 16: case 24: {
        let n=r.number();
        if(tag===24) n=(n>>1n)^(-(n&1n));
        value=Number.isSafeInteger(Number(n))?Number(n):n;
        break;
      }
      case 32: { const n=r.number(); if(n>1n) invalid(); value=n===1n; break; }
      case 42: value=r.block().slice(); break;
      case 64: if(r.number()!==1n) invalid(); value=null; break;
      case 50: case 58: {
        const nested=new Reader(r.block());
        value=tag===50?[]:Object.create(null);
        while(!nested.done) {
          if(nested.number()!==10n) invalid();
          const entry=nested.block();
          if(tag===50) value.push(read(entry,depth+1));
          else {
            const f=new Reader(entry);
            if(f.number()!==10n) invalid();
            const key=decoder.decode(f.block());
            if(Object.hasOwn(value,key) || f.number()!==18n) invalid();
            value[key]=read(f.block(),depth+1);
            if(!f.done) invalid();
          }
        }
        break;
      }
      default: invalid();
    }
    if(!r.done) invalid();
    return value;
  }
  return read(bytes,0);
}
