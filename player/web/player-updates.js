// A game that keeps itself up to date in the browser, as its launcher does on a desktop.
//
// Beside the page: game.updates.json -
//   { "title", "width", "height",
//     "manifest": "manifest.txt",        lines "<sha256> <size> <path>" ("#version <text>"; other # lines passed over)
//     "objects": "o/",                   each file at objects + its sha256: never changes, kept for good
//     "packed": "packed.txt",            (if any) lines "<sha256> <size>": files also at packedObjects + their sha256 with
//     "packedObjects": "z/",             gzip, that many bytes - fetched and kept so, unpacked as they are read
//     "skip": ["^film/", ...],           paths a page has no use for (regular expressions)
//     "scenes": { "scenes/Forest.json": ["^assets/models/forest/"], ... },   what only that scene reads: fetched as it is
//                                        first started, and out of memory again when another is
//     "env": { "PYROS_...": "..." } }
// What is fetched is checked against its name and kept in the browser's Cache Storage; the next visit fetches the list and
// what changed. Used by player-shell.js, which has the page's own ways where there is no such file.
globalThis.PyrosUpdates = (function () {
  const AT_ONCE = 8;
  const packed = new Map();
  let config = null, cache = null, files = [], groups = new Map(), here = null, coming = null, FS = null, say = null;
  let version = '';
  const hex = (b) => Array.from(new Uint8Array(b), (x) => x.toString(16).padStart(2, '0')).join('');
  const mb = (n) => (n / 1e6 < 10 ? (n / 1e6).toFixed(1) : Math.round(n / 1e6)) + ' MB';

  async function open(fs, status) {
    let r;
    try { r = await fetch('game.updates.json', { cache: 'no-cache' }); } catch (e) { return null; }
    if (!r.ok) return null;
    config = await r.json();
    FS = fs; say = status;
    cache = await caches.open('pyros-game');
    // (a browser short of room throws such things away, unless asked not to)
    try { if (navigator.storage && navigator.storage.persist) navigator.storage.persist().catch(function () {}); } catch (e) {}
    // the list: the server's, or - no connection - the last one
    let text;
    try {
      const m = await fetch(config.manifest, { cache: 'no-cache' });
      if (!m.ok) throw new Error(config.manifest + ': ' + m.status);
      text = await m.text();
      await cache.put('last-manifest', new Response(text));
    } catch (e) {
      const last = await cache.match('last-manifest');
      if (!last) throw e;
      text = await last.text();
    }
    if (config.packed) {
      try {
        const p = await fetch(config.packed, { cache: 'no-cache' });
        const t = p.ok ? await p.text() : '';
        if (t) await cache.put('last-packed', new Response(t));
        for (const line of t.split('\n')) { const m = /^([0-9a-f]{64}) (\d+)$/.exec(line); if (m) packed.set(m[1], Number(m[2])); }
      } catch (e) {
        const last = await cache.match('last-packed');
        if (last) for (const line of (await last.text()).split('\n')) { const m = /^([0-9a-f]{64}) (\d+)$/.exec(line); if (m) packed.set(m[1], Number(m[2])); }
      }
    }
    const skip = (config.skip || []).map((s) => new RegExp(s));
    const only = Object.entries(config.scenes || {}).map(([scene, list]) => [scene, list.map((s) => new RegExp(s))]);
    for (const line of text.split('\n')) {
      if (line.startsWith('#version ')) version = line.slice(9).trim();
      const m = /^([0-9a-f]{64}) (\d+) (.+)$/.exec(line);
      if (!m || skip.some((s) => s.test(m[3]))) continue;
      const f = { sha: m[1], size: Number(m[2]), path: m[3] };
      const of = only.find(([, list]) => list.some((s) => s.test(f.path)));
      if (of) { if (!groups.has(of[0])) groups.set(of[0], []); groups.get(of[0]).push(f); }
      else files.push(f);
    }
    if (!files.length) throw new Error('the list of the game\'s files is empty');
    return config;
  }

  // where a file is to be had, how many bytes come over the line, and its own bytes from those
  const isPacked = (f) => packed.has(f.sha);
  const urlOf = (f) => (isPacked(f) ? config.packedObjects : config.objects) + f.sha;
  const onLine = (f) => (isPacked(f) ? packed.get(f.sha) : f.size);
  async function unpack(f, b) {
    if (!isPacked(f)) return b;
    return new Uint8Array(await new Response(new Blob([b]).stream().pipeThrough(new DecompressionStream('gzip'))).arrayBuffer());
  }

  async function one(f, count) {
    const key = urlOf(f), size = onLine(f);
    const kept = await cache.match(key);
    if (kept) {
      const b = new Uint8Array(await kept.arrayBuffer());
      if (b.length === size) {
        try { const whole = await unpack(f, b); if (whole.length === f.size) { count(size, false); return whole; } } catch (e) {}
      }
      await cache.delete(key);
    }
    let bad;
    for (let tries = 0; tries < 4; tries++) {
      if (tries) await new Promise((r) => setTimeout(r, 800 * tries));
      let got = 0;
      try {
        const r = await fetch(key);
        // (its packed copy not there: the plain one)
        if (r.status === 404 && isPacked(f)) { packed.delete(f.sha); return one(f, count); }
        if (!r.ok) throw new Error(f.path + ': ' + r.status);
        const b = new Uint8Array(size);
        const reader = r.body.getReader();
        for (;;) {
          const part = await reader.read();
          if (part.done) break;
          if (got + part.value.length > size) throw new Error(f.path + ': longer than it should be');
          b.set(part.value, got);
          got += part.value.length;
          count(part.value.length, true);
        }
        const whole = got === size ? await unpack(f, b) : null;
        if (!whole || whole.length !== f.size || hex(await crypto.subtle.digest('SHA-256', whole)) !== f.sha) throw new Error(f.path + ': did not arrive whole');
        // (no room to keep it: it is played all the same, and fetched again next time)
        try { await cache.put(key, new Response(b)); } catch (e) { console.warn('not kept: ' + f.path + ' - ' + e.message); }
        return whole;
      } catch (e) { bad = e; count(-got, true); }
    }
    throw bad;
  }

  // these files into the game's file system, the bar following
  async function bring(list, what) {
    const todo = list.slice().sort((a, b) => onLine(b) - onLine(a));
    const total = todo.reduce((n, f) => n + onLine(f), 0);
    let done = 0, fetched = 0, shown = 0;
    const count = function (n, fresh) {
      done += n;
      if (fresh) fetched += n;
      const now = performance.now();
      if (now - shown < 100) return;
      shown = now;
      say((fetched > 0 ? 'Downloading ' : 'Loading ') + what + '… ' + mb(Math.max(0, done)) + ' of ' + mb(total), Math.min(1, done / Math.max(1, total)));
    };
    const worker = async function () {
      for (;;) {
        const f = todo.shift();
        if (!f) return;
        const b = await one(f, count);
        const at = f.path.lastIndexOf('/');
        if (at > 0) FS.mkdirTree('/' + f.path.slice(0, at));
        FS.writeFile('/' + f.path, b, { canOwn: true });
      }
    };
    await Promise.all(Array.from({ length: AT_ONCE }, worker));
  }

  // what an older version of the game left behind, let go
  async function tidy() {
    const want = new Set();
    for (const f of files) want.add(urlOf(f));
    for (const g of groups.values()) for (const f of g) want.add(urlOf(f));
    for (const r of await cache.keys()) {
      const m = /([^/]+\/[0-9a-f]{64})$/.exec(r.url);
      if (m && !want.has(m[1])) await cache.delete(r);
    }
  }

  // Asked by the player before it starts a scene, each frame until it is so: is what the scene reads there?
  function sceneReady(scene, show, hide, lost) {
    if (!config || here === scene || !groups.has(scene)) return true;
    if (coming) return false;
    coming = scene;
    show();
    // (the one before out of memory first: two circuits at once are a gigabyte)
    if (here) for (const f of groups.get(here)) { try { FS.unlink('/' + f.path); } catch (e) {} }
    here = null;
    bring(groups.get(scene), scene.replace(/^.*\//, '').replace(/\.[^.]*$/, '').replace(/^[A-Z][a-z]+_/, '').replace(/_/g, ' ')).then(function () {
      here = scene; coming = null; hide();
    }, function (e) { lost('This part of the game could not be downloaded (' + e.message + '). Check the connection and load the page again: what has arrived is kept.'); });
    return false;
  }

  return { open: open, start: () => bring(files, 'the game'), tidy: tidy, sceneReady: sceneReady, version: () => version };
})();
