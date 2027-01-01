// Dedicated Web Worker hosting the real C++26 coreutils.wasm module on Emscripten MEMFS.
// Supports interactive mini-shell (pipes |, redirections > >> <, && || ;, globs * ?, builtins)
// and live virtual filesystem inspection + snapshot/restore for instant Ctrl+C recovery.

/* global importScripts, createCoreutilsModule */

const SANDBOX_ROOT = '/home/demo';
const IO_DIR = '/.cu_io';
const STDIN_PATH = '/.cu_io/stdin';
const STDOUT_DEV = '/dev/cu_stdout';
const STDERR_DEV = '/dev/cu_stderr';

const UTILITIES = new Set([
  'b2sum', 'base32', 'base64', 'basename', 'cat', 'chmod', 'cksum', 'comm', 'cp', 'csplit',
  'cut', 'date', 'df', 'dirname', 'du', 'echo', 'expand', 'expr', 'factor', 'false',
  'fmt', 'fold', 'head', 'join', 'link', 'ln', 'ls', 'md5sum', 'mkdir', 'mktemp',
  'mv', 'nl', 'nproc', 'numfmt', 'od', 'paste', 'pathchk', 'pr', 'printf', 'pwd',
  'readlink', 'realpath', 'rm', 'rmdir', 'seq', 'sha256sum', 'shuf', 'sleep', 'sort', 'split',
  'stat', 'sum', 'tac', 'tail', 'tee', 'test', 'touch', 'tr', 'true', 'truncate',
  'tsort', 'unexpand', 'uniq', 'unlink', 'wc', 'yes',
]);

const INITIAL_FILES = {
  'README.txt':
    'Welcome to the coreutils-cpp C++26 WebAssembly Playground!\n' +
    'Every command here runs the real, unmodified ISO C++26 source compiled to Wasm.\n' +
    'Try:\n' +
    '  ls -lh\n' +
    '  cat scores.csv | cut -d, -f2 | sort | uniq -c\n' +
    '  sha256sum README.txt\n' +
    '  factor 2305843009213693951\n' +
    '  tsort deps.txt\n',
  'scores.csv':
    'alice,cpp,98\n' +
    'bob,rust,84\n' +
    'carol,cpp,95\n' +
    'dave,go,79\n' +
    'eve,cpp,91\n' +
    'frank,rust,88\n' +
    'grace,c,93\n',
  'teams.csv':
    'alice,core\n' +
    'bob,infra\n' +
    'carol,core\n' +
    'dave,tools\n' +
    'eve,core\n',
  'notes.txt':
    'Modern C++26\n' +
    'zero #ifdef\n' +
    'zero #ifdef\n' +
    'zero OS headers\n' +
    '\tindented\twith\ttabs\n' +
    'zero reinterpret_cast\n',
  'paragraph.txt':
    'Every utility in coreutils-cpp is a completely self-contained single-file textbook example ' +
    'written exclusively in ISO Standard C++26 with zero platform conditionals, zero OS headers, ' +
    'and zero external dependencies, compiling identically on Linux, macOS, Windows, Haiku, and WebAssembly.\n',
  'deps.txt':
    'lexer parser\n' +
    'parser ast\n' +
    'ast ir\n' +
    'ir codegen\n' +
    'lexer tokens\n' +
    'tokens parser\n',
  'logs/app.log':
    '[INFO] boot coreutils-cpp wasm\n' +
    '[WARN] cache cold\n' +
    '[INFO] loaded 66 utilities\n' +
    '[ERROR] simulated timeout\n' +
    '[INFO] recovered cleanly\n' +
    '[INFO] ready\n',
  'docs/a.txt': 'apple\nbanana\ncherry\n',
  'docs/b.txt': 'banana\ncherry\ndate\n',
  'data/hello.bin': new Uint8Array([0x43, 0x2b, 0x2b, 0x32, 0x36, 0x00, 0xde, 0xad, 0xbe, 0xef, 0x0a]),
};

const encoder = new TextEncoder();
const decoder = new TextDecoder('utf-8', { fatal: false });

let mod = null;
let stdoutChunks = [];
let stderrChunks = [];
let stdoutBytes = 0;
let stderrBytes = 0;
let stdoutCap = 2 * 1024 * 1024;
let stdoutTruncated = false;

function concatBytes(chunks) {
  let total = 0;
  for (const c of chunks) total += c.length;
  const out = new Uint8Array(total);
  let pos = 0;
  for (const c of chunks) {
    out.set(c, pos);
    pos += c.length;
  }
  return out;
}

function ensureDir(FS, path) {
  const parts = path.split('/').filter(Boolean);
  let cur = '';
  for (const p of parts) {
    cur += '/' + p;
    try {
      FS.stat(cur);
    } catch {
      FS.mkdir(cur);
    }
  }
}

function rmrf(FS, path) {
  let st;
  try {
    st = FS.lstat(path);
  } catch {
    return;
  }
  if (FS.isDir(st.mode)) {
    for (const entry of FS.readdir(path)) {
      if (entry === '.' || entry === '..') continue;
      rmrf(FS, path === '/' ? '/' + entry : path + '/' + entry);
    }
    FS.rmdir(path);
  } else {
    FS.unlink(path);
  }
}

function seedSandbox(FS) {
  rmrf(FS, SANDBOX_ROOT);
  ensureDir(FS, SANDBOX_ROOT);
  for (const [rel, content] of Object.entries(INITIAL_FILES)) {
    const full = `${SANDBOX_ROOT}/${rel}`;
    const parent = full.slice(0, full.lastIndexOf('/'));
    ensureDir(FS, parent);
    const bytes = content instanceof Uint8Array ? content : encoder.encode(content);
    FS.writeFile(full, bytes);
  }
  FS.chdir(SANDBOX_ROOT);
}

function registerDevices(FS) {
  ensureDir(FS, IO_DIR);
  ensureDir(FS, '/dev');

  const outDev = FS.makedev(64, 1);
  FS.registerDevice(outDev, {
    open(stream) { stream.seekable = false; },
    read() { return 0; },
    write(stream, buffer, offset, length) {
      if (length <= 0) return 0;
      const rem = stdoutCap - stdoutBytes;
      if (rem <= 0) {
        stdoutTruncated = true;
        if (FS.ErrnoError) throw new FS.ErrnoError(32); // EPIPE
        return 0;
      }
      const take = Math.min(length, rem);
      stdoutChunks.push(buffer.slice(offset, offset + take));
      stdoutBytes += take;
      if (take < length) {
        stdoutTruncated = true;
        if (FS.ErrnoError) throw new FS.ErrnoError(32);
      }
      return take;
    },
  });

  const errDev = FS.makedev(64, 2);
  FS.registerDevice(errDev, {
    open(stream) { stream.seekable = false; },
    read() { return 0; },
    write(stream, buffer, offset, length) {
      if (length <= 0) return 0;
      const rem = 512 * 1024 - stderrBytes;
      if (rem <= 0) return length;
      const take = Math.min(length, rem);
      stderrChunks.push(buffer.slice(offset, offset + take));
      stderrBytes += take;
      return length;
    },
  });

  try { FS.unlink(STDOUT_DEV); } catch {}
  try { FS.unlink(STDERR_DEV); } catch {}
  FS.mkdev(STDOUT_DEV, outDev);
  FS.mkdev(STDERR_DEV, errDev);
}

async function initModule(snapshot) {
  if (!mod) {
    importScripts('coreutils.js');
    mod = await createCoreutilsModule({
      locateFile: (p) => p,
      print: () => {},
      printErr: () => {},
    });
    registerDevices(mod.FS);
    if (snapshot) {
      restoreSnapshot(mod.FS, snapshot);
    } else {
      seedSandbox(mod.FS);
    }
  }
}

function buildTree(FS, dirPath = SANDBOX_ROOT) {
  const nodes = [];
  let entries;
  try {
    entries = FS.readdir(dirPath).filter((e) => e !== '.' && e !== '..').sort();
  } catch {
    return nodes;
  }
  for (const name of entries) {
    const full = dirPath === '/' ? '/' + name : dirPath + '/' + name;
    let st;
    try {
      st = FS.lstat(full);
    } catch {
      continue;
    }
    const rel = full.startsWith(SANDBOX_ROOT + '/') ? full.slice(SANDBOX_ROOT.length + 1) : full;
    if (FS.isDir(st.mode)) {
      nodes.push({ name, path: full, rel, type: 'dir', children: buildTree(FS, full) });
    } else if (FS.isLink(st.mode)) {
      let target = '';
      try { target = FS.readlink(full); } catch {}
      nodes.push({ name, path: full, rel, type: 'link', target, size: st.size });
    } else {
      nodes.push({ name, path: full, rel, type: 'file', size: st.size, mode: (st.mode & 0o777).toString(8).padStart(3, '0') });
    }
  }
  return nodes;
}

function exportSnapshot(FS) {
  const files = [];
  const dirs = [];
  const links = [];
  function walk(dir) {
    let entries;
    try { entries = FS.readdir(dir); } catch { return; }
    for (const e of entries) {
      if (e === '.' || e === '..') continue;
      const full = dir === '/' ? '/' + e : dir + '/' + e;
      let st;
      try { st = FS.lstat(full); } catch { continue; }
      if (FS.isDir(st.mode)) {
        dirs.push(full);
        walk(full);
      } else if (FS.isLink(st.mode)) {
        links.push([full, FS.readlink(full)]);
      } else {
        files.push([full, FS.readFile(full)]);
      }
    }
  }
  walk(SANDBOX_ROOT);
  return { cwd: FS.cwd(), dirs, files, links };
}

function restoreSnapshot(FS, snap) {
  rmrf(FS, SANDBOX_ROOT);
  ensureDir(FS, SANDBOX_ROOT);
  for (const d of snap.dirs || []) ensureDir(FS, d);
  for (const [f, bytes] of snap.files || []) {
    ensureDir(FS, f.slice(0, f.lastIndexOf('/')) || '/');
    FS.writeFile(f, new Uint8Array(bytes));
  }
  for (const [l, target] of snap.links || []) {
    try { FS.symlink(target, l); } catch {}
  }
  try { FS.chdir(snap.cwd || SANDBOX_ROOT); } catch { FS.chdir(SANDBOX_ROOT); }
}

function callCuRun(utilName, args, stdinBytes) {
  const FS = mod.FS;
  FS.writeFile(STDIN_PATH, stdinBytes);
  stdoutChunks = [];
  stderrChunks = [];
  stdoutBytes = 0;
  stderrBytes = 0;
  stdoutTruncated = false;
  stdoutCap = utilName === 'yes' ? 65536 : 2 * 1024 * 1024;

  const allocs = [];
  const allocStr = (s) => {
    const len = mod.lengthBytesUTF8(s) + 1;
    const ptr = mod._malloc(len);
    mod.stringToUTF8(s, ptr, len);
    allocs.push(ptr);
    return ptr;
  };

  const fullArgs = [utilName, ...args];
  const argvPtr = mod._malloc((fullArgs.length + 1) * 4);
  allocs.push(argvPtr);
  for (let i = 0; i < fullArgs.length; i++) {
    mod.HEAPU32[(argvPtr >> 2) + i] = allocStr(fullArgs[i]);
  }
  mod.HEAPU32[(argvPtr >> 2) + fullArgs.length] = 0;

  let rc = 1;
  try {
    rc = mod._cu_run(
      allocStr(utilName),
      fullArgs.length,
      argvPtr,
      allocStr(STDIN_PATH),
      allocStr(STDOUT_DEV),
      allocStr(STDERR_DEV)
    );
  } finally {
    for (const p of allocs) mod._free(p);
  }

  return {
    rc,
    stdout: concatBytes(stdoutChunks),
    stderr: concatBytes(stderrChunks),
    truncated: stdoutTruncated,
  };
}

// --- Mini POSIX-like Shell Parser & Executor ---

function tokenize(line) {
  const tokens = [];
  let i = 0;
  const n = line.length;
  while (i < n) {
    while (i < n && (line[i] === ' ' || line[i] === '\t')) i++;
    if (i >= n) break;
    if (line[i] === '#') break; // comment

    // Operators
    const two = line.slice(i, i + 2);
    if (two === '&&' || two === '||' || two === '>>') {
      tokens.push({ type: 'op', val: two });
      i += 2;
      continue;
    }
    if ('|;<>'.includes(line[i])) {
      tokens.push({ type: 'op', val: line[i] });
      i += 1;
      continue;
    }

    // Word (supports single quotes, double quotes, backslash escapes)
    let word = '';
    let quoted = false;
    while (i < n && !' \t|;<>&'.includes(line[i])) {
      const ch = line[i];
      if (ch === "'") {
        quoted = true;
        i++;
        while (i < n && line[i] !== "'") word += line[i++];
        if (i < n) i++;
      } else if (ch === '"') {
        quoted = true;
        i++;
        while (i < n && line[i] !== '"') {
          if (line[i] === '\\' && i + 1 < n && '"\\$'.includes(line[i + 1])) {
            word += line[i + 1];
            i += 2;
          } else {
            word += line[i++];
          }
        }
        if (i < n) i++;
      } else if (ch === '\\' && i + 1 < n) {
        quoted = true;
        word += line[i + 1];
        i += 2;
      } else {
        word += ch;
        i++;
      }
    }
    tokens.push({ type: 'word', val: word, quoted });
  }
  return tokens;
}

function expandGlob(FS, word) {
  if (!/[*?]/.test(word)) return [word];
  const slash = word.lastIndexOf('/');
  const dirPart = slash >= 0 ? word.slice(0, slash) || '/' : '.';
  const pat = slash >= 0 ? word.slice(slash + 1) : word;
  const prefix = slash >= 0 ? word.slice(0, slash + 1) : '';
  const regex = new RegExp(
    '^' + pat.replace(/[.+^${}()|[\]\\]/g, '\\$&').replace(/\*/g, '.*').replace(/\?/g, '.') + '$'
  );
  let entries;
  try {
    entries = FS.readdir(dirPart).filter((e) => e !== '.' && e !== '..').sort();
  } catch {
    return [word];
  }
  const matches = entries
    .filter((e) => (pat.startsWith('.') || !e.startsWith('.')) && regex.test(e))
    .map((e) => prefix + e);
  return matches.length ? matches : [word];
}

function resolvePath(FS, p) {
  if (p === '~') return SANDBOX_ROOT;
  if (p.startsWith('~/')) return SANDBOX_ROOT + p.slice(1);
  if (p.startsWith('/')) return p;
  const cwd = FS.cwd();
  return cwd === '/' ? '/' + p : cwd + '/' + p;
}

function parseChain(tokens) {
  // Split into sequences separated by ; && ||
  const chain = [];
  let cur = [];
  for (const t of tokens) {
    if (t.type === 'op' && (t.val === ';' || t.val === '&&' || t.val === '||')) {
      chain.push({ op: t.val, tokens: cur });
      cur = [];
    } else {
      cur.push(t);
    }
  }
  if (cur.length) chain.push({ op: null, tokens: cur });
  return chain;
}

function parsePipeline(tokens) {
  const stages = [];
  let cur = [];
  for (const t of tokens) {
    if (t.type === 'op' && t.val === '|') {
      stages.push(cur);
      cur = [];
    } else {
      cur.push(t);
    }
  }
  if (cur.length) stages.push(cur);
  return stages;
}

function runBuiltin(cmd, args, stdinBytes) {
  const FS = mod.FS;
  if (cmd === 'cd') {
    const target = resolvePath(FS, args[0] || SANDBOX_ROOT);
    try {
      const st = FS.stat(target);
      if (!FS.isDir(st.mode)) {
        return { rc: 1, stdout: new Uint8Array(), stderr: encoder.encode(`cd: not a directory: ${args[0]}\n`) };
      }
      FS.chdir(target);
      return { rc: 0, stdout: new Uint8Array(), stderr: new Uint8Array() };
    } catch {
      return { rc: 1, stdout: new Uint8Array(), stderr: encoder.encode(`cd: no such file or directory: ${args[0]}\n`) };
    }
  }
  if (cmd === 'clear') {
    return { rc: 0, stdout: new Uint8Array(), stderr: new Uint8Array(), clear: true };
  }
  if (cmd === 'reset') {
    seedSandbox(FS);
    return {
      rc: 0,
      stdout: encoder.encode('Sandbox filesystem reset to initial /home/demo files.\n'),
      stderr: new Uint8Array(),
    };
  }
  if (cmd === 'which') {
    const out = [];
    let rc = 0;
    for (const a of args) {
      if (UTILITIES.has(a)) out.push(`/bin/${a} (coreutils.wasm C++26)`);
      else if (['cd', 'clear', 'help', 'reset', 'tree', 'which'].includes(a)) out.push(`${a}: shell builtin`);
      else { out.push(`${a}: not found`); rc = 1; }
    }
    return { rc, stdout: encoder.encode(out.join('\n') + (out.length ? '\n' : '')), stderr: new Uint8Array() };
  }
  if (cmd === 'tree') {
    const root = resolvePath(FS, args[0] || '.');
    const lines = [root];
    function walk(dir, prefix) {
      let entries;
      try { entries = FS.readdir(dir).filter((e) => e !== '.' && e !== '..').sort(); } catch { return; }
      entries.forEach((name, idx) => {
        const last = idx === entries.length - 1;
        const full = dir === '/' ? '/' + name : dir + '/' + name;
        let st;
        try { st = FS.lstat(full); } catch { return; }
        let label = name;
        if (FS.isDir(st.mode)) label += '/';
        else if (FS.isLink(st.mode)) {
          try { label += ' -> ' + FS.readlink(full); } catch {}
        }
        lines.push(`${prefix}${last ? '└── ' : '├── '}${label}`);
        if (FS.isDir(st.mode)) walk(full, prefix + (last ? '    ' : '│   '));
      });
    }
    walk(root, '');
    return { rc: 0, stdout: encoder.encode(lines.join('\n') + '\n'), stderr: new Uint8Array() };
  }
  if (cmd === 'help') {
    const list = Array.from(UTILITIES).sort().join('  ');
    const txt =
      'coreutils-cpp WebAssembly Playground (66 real ISO C++26 binaries on MEMFS)\n\n' +
      'Shell features: pipes (|), redirects (> >> <), chains (&& || ;), globs (* ?), quotes\n' +
      'Shell builtins: cd, clear, reset, tree, which, help\n\n' +
      'Compiled C++26 utilities (66):\n' + list + '\n';
    return { rc: 0, stdout: encoder.encode(txt), stderr: new Uint8Array() };
  }
  return null;
}

function executeLine(line) {
  const FS = mod.FS;
  const tokens = tokenize(line);
  if (!tokens.length) {
    return { rc: 0, stdout: '', stderr: '', clear: false, truncated: false };
  }

  const chain = parseChain(tokens);
  const allStdout = [];
  const allStderr = [];
  let lastRc = 0;
  let shouldClear = false;
  let anyTruncated = false;
  let prevOp = null;

  for (const item of chain) {
    if (prevOp === '&&' && lastRc !== 0) { prevOp = item.op; continue; }
    if (prevOp === '||' && lastRc === 0) { prevOp = item.op; continue; }
    prevOp = item.op;

    const stages = parsePipeline(item.tokens);
    let pipeBytes = new Uint8Array();

    for (let sIdx = 0; sIdx < stages.length; sIdx++) {
      const st = stages[sIdx];
      const words = [];
      let inFile = null;
      let outFile = null;
      let outAppend = false;

      for (let i = 0; i < st.length; i++) {
        const tok = st[i];
        if (tok.type === 'op' && (tok.val === '<' || tok.val === '>' || tok.val === '>>')) {
          const next = st[++i];
          if (!next || next.type !== 'word') {
            allStderr.push(encoder.encode(`sh: syntax error near '${tok.val}'\n`));
            lastRc = 2;
            pipeBytes = new Uint8Array();
            break;
          }
          if (tok.val === '<') inFile = resolvePath(FS, next.val);
          else { outFile = resolvePath(FS, next.val); outAppend = tok.val === '>>'; }
        } else if (tok.type === 'word') {
          if (tok.quoted) words.push(tok.val);
          else words.push(...expandGlob(FS, tok.val));
        }
      }

      if (!words.length) continue;

      let stageIn = pipeBytes;
      if (inFile) {
        try {
          stageIn = FS.readFile(inFile);
        } catch {
          allStderr.push(encoder.encode(`sh: cannot open '${inFile}': No such file or directory\n`));
          lastRc = 1;
          pipeBytes = new Uint8Array();
          break;
        }
      }

      const [cmd, ...args] = words;
      let res = runBuiltin(cmd, args, stageIn);
      if (!res) {
        if (!UTILITIES.has(cmd)) {
          res = {
            rc: 127,
            stdout: new Uint8Array(),
            stderr: encoder.encode(`sh: command not found: ${cmd} (type 'help' to list all 66 C++26 utilities)\n`),
          };
        } else {
          res = callCuRun(cmd, args, stageIn);
        }
      }

      lastRc = res.rc;
      if (res.clear) shouldClear = true;
      if (res.truncated) anyTruncated = true;
      if (res.stderr && res.stderr.length) allStderr.push(res.stderr);

      if (outFile) {
        try {
          let payload = res.stdout;
          if (outAppend) {
            let existing = new Uint8Array();
            try { existing = FS.readFile(outFile); } catch {}
            payload = concatBytes([existing, res.stdout]);
          }
          FS.writeFile(outFile, payload);
          pipeBytes = new Uint8Array();
        } catch (err) {
          allStderr.push(encoder.encode(`sh: cannot write '${outFile}': ${err.message || err}\n`));
          lastRc = 1;
          pipeBytes = new Uint8Array();
        }
      } else {
        pipeBytes = res.stdout;
      }
    }

    if (pipeBytes.length) allStdout.push(pipeBytes);
  }

  return {
    rc: lastRc,
    stdout: decoder.decode(concatBytes(allStdout)),
    stderr: decoder.decode(concatBytes(allStderr)),
    clear: shouldClear,
    truncated: anyTruncated,
  };
}

self.onmessage = async (ev) => {
  const msg = ev.data || {};
  try {
    if (msg.type === 'init') {
      const t0 = performance.now();
      await initModule(msg.snapshot || null);
      self.postMessage({
        type: 'ready',
        loadMs: Math.round(performance.now() - t0),
        cwd: mod.FS.cwd(),
        tree: buildTree(mod.FS),
        snapshot: exportSnapshot(mod.FS),
      });
      return;
    }

    if (!mod) await initModule(null);

    if (msg.type === 'exec') {
      const t0 = performance.now();
      const res = executeLine(msg.command || '');
      const elapsedMs = +(performance.now() - t0).toFixed(1);
      self.postMessage({
        type: 'result',
        id: msg.id,
        ...res,
        elapsedMs,
        cwd: mod.FS.cwd(),
        tree: buildTree(mod.FS),
        snapshot: exportSnapshot(mod.FS),
      });
      return;
    }

    if (msg.type === 'readFile') {
      const path = msg.path;
      const bytes = mod.FS.readFile(path);
      const isBinary = bytes.slice(0, 512).some((b) => b === 0);
      const preview = isBinary
        ? Array.from(bytes.slice(0, 256)).map((b) => b.toString(16).padStart(2, '0')).join(' ') +
          (bytes.length > 256 ? ' ...' : '')
        : decoder.decode(bytes.slice(0, 16384)) + (bytes.length > 16384 ? '\n... (truncated)' : '');
      self.postMessage({
        type: 'fileContent',
        path,
        size: bytes.length,
        isBinary,
        preview,
      });
      return;
    }

    if (msg.type === 'reset') {
      seedSandbox(mod.FS);
      self.postMessage({
        type: 'resetDone',
        cwd: mod.FS.cwd(),
        tree: buildTree(mod.FS),
        snapshot: exportSnapshot(mod.FS),
      });
    }
  } catch (err) {
    self.postMessage({
      type: 'error',
      id: msg.id,
      message: String(err && err.stack ? err.stack : err),
    });
  }
};
