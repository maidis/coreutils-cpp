#!/usr/bin/env node
// Node.js CI smoke test for the compiled coreutils.wasm multicall bundle.
// Verifies real C++26 utilities execute cleanly on Emscripten MEMFS before deploying GitHub Pages.

import assert from 'node:assert/strict';
import { createRequire } from 'node:module';
import path from 'node:path';

const require = createRequire(import.meta.url);
const siteDir = process.argv[2] || '_site';
const jsPath = path.resolve(siteDir, 'coreutils.js');
const createCoreutilsModule = require(jsPath);

const mod = await createCoreutilsModule({
  locateFile: (p) => path.resolve(siteDir, p),
  print: () => {},
  printErr: () => {},
});

const FS = mod.FS;
FS.mkdir('/.io');
FS.mkdir('/work');
FS.chdir('/work');

const enc = new TextEncoder();
const dec = new TextDecoder();

// Capped stdout device (same mechanism as browser playground_worker.js)
let outChunks = [];
let errChunks = [];
let outBytes = 0;
let outCap = 2 * 1024 * 1024;
const outDev = FS.makedev(64, 1);
FS.registerDevice(outDev, {
  open(s) { s.seekable = false; },
  read() { return 0; },
  write(s, buf, off, len) {
    const rem = outCap - outBytes;
    if (rem <= 0) throw new FS.ErrnoError(32);
    const take = Math.min(len, rem);
    outChunks.push(buf.slice(off, off + take));
    outBytes += take;
    if (take < len) throw new FS.ErrnoError(32);
    return take;
  },
});
const errDev = FS.makedev(64, 2);
FS.registerDevice(errDev, {
  open(s) { s.seekable = false; },
  read() { return 0; },
  write(s, buf, off, len) {
    errChunks.push(buf.slice(off, off + len));
    return len;
  },
});
FS.mkdev('/dev/cu_out', outDev);
FS.mkdev('/dev/cu_err', errDev);

function run(util, args = [], stdinStr = '') {
  FS.writeFile('/.io/in', enc.encode(stdinStr));
  outChunks = [];
  errChunks = [];
  outBytes = 0;
  outCap = util === 'yes' ? 65536 : 2 * 1024 * 1024;

  const allocs = [];
  const str = (s) => {
    const len = mod.lengthBytesUTF8(s) + 1;
    const p = mod._malloc(len);
    mod.stringToUTF8(s, p, len);
    allocs.push(p);
    return p;
  };
  const argv = [util, ...args];
  const argvPtr = mod._malloc((argv.length + 1) * 4);
  allocs.push(argvPtr);
  for (let i = 0; i < argv.length; i++) mod.HEAPU32[(argvPtr >> 2) + i] = str(argv[i]);
  mod.HEAPU32[(argvPtr >> 2) + argv.length] = 0;

  const rc = mod._cu_run(str(util), argv.length, argvPtr, str('/.io/in'), str('/dev/cu_out'), str('/dev/cu_err'));
  for (const p of allocs) mod._free(p);

  const join = (arr) => {
    const out = new Uint8Array(arr.reduce((a, b) => a + b.length, 0));
    let pos = 0;
    for (const c of arr) { out.set(c, pos); pos += c.length; }
    return dec.decode(out);
  };
  return { rc, stdout: join(outChunks), stderr: join(errChunks) };
}

// 1. Crypto & math
let r = run('sha256sum', [], 'abc');
assert.equal(r.rc, 0);
assert.ok(r.stdout.startsWith('ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad'), r.stdout);

r = run('factor', ['2305843009213693951']);
assert.equal(r.rc, 0);
assert.equal(r.stdout, '2305843009213693951: 2305843009213693951\n');

// 2. Streams, sync_with_stdio(false), C fread (tr), base64 round-trip
r = run('cat', [], 'hello\nworld\n');
assert.equal(r.rc, 0);
assert.equal(r.stdout, 'hello\nworld\n');

r = run('tr', ['a-z', 'A-Z'], r.stdout);
assert.equal(r.rc, 0);
assert.equal(r.stdout, 'HELLO\nWORLD\n');

const b64 = run('base64', [], 'coreutils-cpp wasm!\n');
assert.equal(b64.rc, 0);
const decRes = run('base64', ['-d'], b64.stdout);
assert.equal(decRes.rc, 0);
assert.equal(decRes.stdout, 'coreutils-cpp wasm!\n');

// 3. Pipeline simulation: cut -> sort -> uniq -> wc
const cutRes = run('cut', ['-d,', '-f2'], 'a,cpp\nb,rust\nc,cpp\n');
assert.equal(cutRes.rc, 0);
const sortRes = run('sort', [], cutRes.stdout);
assert.equal(sortRes.stdout, 'cpp\ncpp\nrust\n');
const uniqRes = run('uniq', ['-c'], sortRes.stdout);
assert.match(uniqRes.stdout, /2 cpp/);

// 4. Virtual filesystem mutations (mkdir, cp, ls, stat, rm)
FS.writeFile('/work/demo.txt', enc.encode('line1\nline2\n'));
assert.equal(run('mkdir', ['-p', 'sub/dir']).rc, 0);
assert.equal(run('cp', ['demo.txt', 'sub/dir/copy.txt']).rc, 0);
r = run('wc', ['-l', 'sub/dir/copy.txt']);
assert.equal(r.rc, 0);
assert.match(r.stdout, /2/);
assert.equal(run('rm', ['-rf', 'sub']).rc, 0);

// 5. Infinite-output utility capped cleanly via /dev/cu_out
r = run('yes', ['cpp26']);
assert.equal(r.rc, 0);
assert.ok(r.stdout.startsWith('cpp26\ncpp26\n'));
assert.equal(r.stdout.length, 65536);

// 6. Date & printf
r = run('date', ['-d', '@0', '+%Y-%m-%d']);
assert.equal(r.rc, 0);
assert.equal(r.stdout, '1970-01-01\n');

r = run('printf', ['%04d-%s\\n', '26', 'wasm']);
assert.equal(r.rc, 0);
assert.equal(r.stdout, '0026-wasm\n');

console.log('Wasm smoke test PASSED (all 15 C++26 Wasm/MEMFS checks succeeded)!');
