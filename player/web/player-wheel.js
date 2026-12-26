// Steering wheels in a browser. The page's Gamepad API reads a wheel in part (32 buttons in Chrome, its hat as an odd axis) and
// cannot push it. WebHID (Chrome, Edge) talks to the device itself, once the player has picked it - asked once, kept by the
// browser. Any wheel: what it sends is read as its own description of itself says; its force goes out by the USB standard's
// commands (page 0x0F, "PID") where it has them, or by its maker's own where they are known (MAKERS below - one entry each).
//   GamepadHook.h asks globalThis.pyrosHid each frame: read(vendor, product), others(), force(device, level)
//   ?wheel in the page's address opens the panel at once
(function () {
  const hid = navigator.hid;
  const store = (k, v) => { try { if (v === undefined) return localStorage.getItem(k); localStorage.setItem(k, v); } catch (e) {} return null; };
  const hex = (n, w) => '0x' + n.toString(16).padStart(w || 2, '0');
  const wheels = [];      // { vendor, product, name, parts: [HIDDevice], ready, axes, buttons, hats, driver, ... }

  // ---- reading: each input report's fields, by the device's own description
  const usageAt = (item, i) => item.isRange ? Math.min(item.usageMinimum + i, item.usageMaximum) : (item.usages && item.usages.length ? item.usages[Math.min(i, item.usages.length - 1)] : 0);
  function layout(w, device) {
    device.pyrosFields = {};
    for (const c of device.collections) {
      if (c.usagePage !== 1 || (c.usage !== 4 && c.usage !== 5 && c.usage !== 8)) continue;
      for (const r of c.inputReports || []) {
        const fields = device.pyrosFields[r.reportId] = [];
        let at = 0;
        for (const item of r.items) {
          for (let i = 0; i < item.reportCount; i++, at += item.reportSize) {
            const u = usageAt(item, i), page = u >>> 16, id = u & 0xFFFF;
            if (item.isConstant || item.isArray || !u || item.reportSize > 32) continue;
            const f = { at: at, size: item.reportSize, min: item.logicalMinimum, max: item.logicalMaximum };
            if (page === 9 && id >= 1 && id <= 128) { f.button = id - 1; w.buttons[f.button] = 0; }
            else if (page === 1 && id === 0x39) { f.hat = true; w.hats = 1; w.axes[9] = 0; }
            else if (page === 1 && id >= 0x30 && id <= 0x38) { f.axis = id - 0x30; w.axes[f.axis] = 0; }
            else if (page === 2 && id >= 0xB0 && id <= 0xD0) { f.later = true; }
            else continue;
            fields.push(f);
          }
        }
      }
    }
    // (pedals and wheels of the simulation page: on the axes left free, as the browser numbers them)
    for (const k in device.pyrosFields) for (const f of device.pyrosFields[k]) if (f.later) { let a = 0; while (w.axes[a] !== undefined && a < 16) a++; if (a < 16) { f.axis = a; w.axes[a] = 0; } }
    for (let i = 0; i < w.axes.length; i++) if (w.axes[i] === undefined) w.axes[i] = 0;
    for (let i = 0; i < w.buttons.length; i++) if (w.buttons[i] === undefined) w.buttons[i] = 0;
  }
  function bits(view, at, size, signed) {
    let v = 0;
    for (let i = 0; i < size; i++) { const b = at + i; if ((b >> 3) >= view.byteLength) break; if (view.getUint8(b >> 3) & (1 << (b & 7))) v += Math.pow(2, i); }
    return signed && v >= Math.pow(2, size - 1) ? v - Math.pow(2, size) : v;
  }
  // a hat's bits: up 1, right 2, down 4, left 8. Its directions as many as it says (4 or 8) - and 8 where it says 4 and goes on past them
  function hatBits(w, f, raw) {
    const n = f.max - f.min + 1, v = raw - f.min, inside = v >= 0 && v < n;
    // (at rest a D-pad says a number that is no direction. One whose first word is 0, a direction's: that is its rest, and which
    // number is which direction is anyone's guess - each is a button of its own then, after the wheel's, to be bound as one)
    if (w.hatRest === undefined && (!inside || v === 0)) { w.hatRest = v; if (inside) { w.hatOwn = w.buttons.length; for (let i = 0; i < 12 && w.buttons.length < 128; i++) w.buttons.push(0); } }
    if (v !== w.hatLast) { w.hatLast = v; w.hatAt = performance.now(); }
    // (8: left, on one that says a bit for each way, or at rest on one of eight ways - at rest if it stays)
    if (w.hatOwn !== undefined && (v > 8 || v === 8 && performance.now() - w.hatAt > 3000)) { for (let i = w.hatOwn; i < w.buttons.length; i++) w.buttons[i] = 0; w.hatRest = v; w.hatOwn = undefined; }      // (it was held as the wheel came)
    if (w.hatOwn !== undefined) { for (let i = w.hatOwn; i < w.buttons.length; i++) w.buttons[i] = v !== w.hatRest && i - w.hatOwn === v ? 1 : 0; return 0; }
    if (v < 0 || v === w.hatRest || v > 7) return 0;
    if (n === 4 && v > 3) w.hatEight = true;
    return n === 4 && !w.hatEight ? [1, 2, 4, 8][v] : [1, 3, 2, 6, 4, 12, 8, 9][v];
  }
  // (what was pressed lately, for the report that a player can copy: "the arrows do not work" - what did the wheel send?)
  const pressed = [];
  const press = (text) => { pressed.push((performance.now() / 1000).toFixed(1) + ' s ' + text); if (pressed.length > 60) pressed.shift(); };
  let hidMs = 0;
  function report(w, device, e) {
    const fields = device.pyrosFields[e.reportId];
    if (!fields || !fields.length) return;
    const t0 = performance.now();
    // (up to a thousand of these a second: a button only where its byte is another than it was)
    const was = device.pyrosWas || (device.pyrosWas = {}), last = was[e.reportId], bytes = new Uint8Array(e.data.buffer, e.data.byteOffset, e.data.byteLength);
    for (const f of fields) {
      if (f.button !== undefined && f.size === 1) {
        const k = f.at >> 3, now = bytes[k];
        if (last && last[k] === now) continue;
        const down = now >> (f.at & 7) & 1;
        if (w.buttons[f.button] !== down) { w.buttons[f.button] = down; press('button ' + f.button + (down ? ' down' : ' up')); }
        continue;
      }
      const v = bits(e.data, f.at, f.size, f.min < 0);
      if (f.button !== undefined) w.buttons[f.button] = v !== 0 ? 1 : 0;
      else if (f.hat) { if (w.hatRaw !== v) { w.hatRaw = v; press('D-pad ' + v); } w.hat = hatBits(w, f, v); }
      else if (f.axis !== undefined && f.max > f.min) w.axes[f.axis] = Math.max(-1, Math.min(1, (v - f.min) / (f.max - f.min) * 2 - 1));
    }
    was[e.reportId] = bytes.slice();
    w.ready = true;
    hidMs += performance.now() - t0;
  }

  // ---- force. A driver: { name, start(), push(level -1..1), stop() }, each giving a promise. The force is told to last a second
  // and is asked for again before that is over: a page that dies leaves nothing pushing
  const LASTS = 1000;
  const outputs = (d) => d.collections.flatMap((c) => c.outputReports || []);
  const features = (d) => d.collections.flatMap((c) => c.featureReports || []);
  const sizeOf = (r) => Math.ceil(r.items.reduce((n, i) => n + i.reportSize * i.reportCount, 0) / 8);
  const has = (r, u) => r.items.some((i) => i.isRange ? u >= i.usageMinimum && u <= i.usageMaximum : (i.usages || []).includes(u));

  // the USB standard
  const P = (u) => 0x0F0000 + u;
  function standard(w) {
    for (const d of w.parts) {
      const out = outputs(d), feat = features(d);
      const effect = out.find((r) => has(r, P(0x50)) && has(r, P(0x22))), constant = out.find((r) => has(r, P(0x70)) && has(r, P(0x22)) && !has(r, P(0x50)) && !has(r, P(0x6F)) && !has(r, P(0x72)));
      const run = out.find((r) => has(r, P(0x79)));
      if (!effect || !constant || !run) continue;
      const create = feat.find((r) => has(r, P(0x26))), load = feat.find((r) => has(r, P(0x22)) && has(r, P(0x8C)));
      const gain = out.concat(feat).find((r) => has(r, P(0x7E))), control = out.find((r) => has(r, P(0x97)));
      // (a report's bytes from its fields' values: { usage: value }; of a list - an effect's type, a command - the one chosen: true)
      const pack = function (r, values) {
        const b = new Uint8Array(sizeOf(r));
        let at = 0;
        for (const item of r.items)
          for (let i = 0; i < item.reportCount; i++, at += item.reportSize) {
            let v = 0;
            if (item.isConstant) continue;
            if (item.isArray) {
              const n = item.isRange ? item.usageMaximum - item.usageMinimum + 1 : (item.usages || []).length;
              for (let k = 0; k < n && i === 0; k++) if (values[usageAt(item, k)] === true) v = item.logicalMinimum + k;
            } else { v = values[usageAt(item, i)]; v = v === true ? 1 : v === undefined ? 0 : typeof v === 'function' ? v(item) : v; v = Math.max(item.logicalMinimum, Math.min(item.logicalMaximum || v, Math.round(v))); }
            if (v < 0) v += Math.pow(2, item.reportSize);
            for (let k = 0; k < item.reportSize; k++) if (Math.floor(v / Math.pow(2, k)) % 2) b[(at + k) >> 3] |= 1 << ((at + k) & 7);
          }
        return b;
      };
      const send = (r, values) => d.sendReport(r.reportId, pack(r, values));
      let block = 1;
      const top = (item) => item.logicalMaximum;
      return {
        name: 'the USB standard',
        start: async function () {
          if (control) { await send(control, { [P(0x9A)]: true }); await send(control, { [P(0x97)]: true }); }      // (reset; actuators on)
          if (gain) { const g = pack(gain, { [P(0x7E)]: top }); await (out.includes(gain) ? d.sendReport(gain.reportId, g) : d.sendFeatureReport(gain.reportId, g)); }
          if (create) {
            await d.sendFeatureReport(create.reportId, pack(create, { [P(0x26)]: true }));
            if (load) {
              const got = await d.receiveFeatureReport(load.reportId);
              const v = new DataView(got.buffer, got.byteOffset + (got.byteLength > sizeOf(load) ? 1 : 0));
              let at = 0;
              for (const item of load.items) for (let i = 0; i < item.reportCount; i++, at += item.reportSize) if (usageAt(item, i) === P(0x22)) block = bits(v, at, item.reportSize, false) || 1;
            }
          }
          // (its direction: a quarter of the turn - along the steering axis)
          await send(effect, { [P(0x22)]: block, [P(0x26)]: true, [P(0x50)]: LASTS, [P(0x52)]: top, [P(0x53)]: top, [P(0x55)]: 1, [0x010030]: 1, [P(0x56)]: 1, [0x0A0001]: (item) => (item.logicalMaximum + 1) / 4 });
          await this.push(0); await this.again();
        },
        push: (level) => send(constant, { [P(0x22)]: block, [P(0x70)]: (item) => level * item.logicalMaximum }),
        again: () => send(run, { [P(0x22)]: block, [P(0x79)]: true, [P(0x7C)]: 1 }),
        stop: () => send(run, { [P(0x22)]: block, [P(0x7B)]: true, [P(0x7C)]: 0 })
      };
    }
    return null;
  }

  // the makers' own, by who made it: a function of the wheel, its driver or null
  const MAKERS = [
    // SIMAGIC (Alpha, Alpha EVO): output report 1, a command and its numbers. (What the commands are: from the notes of Linux's
    // drivers for them - github.com/JacKeTUs/simagic-ff; nothing of theirs is in here)
    function simagic(w) {
      if (!(w.vendor === 0x3670 && w.product >= 0x0500 && w.product <= 0x0502) && !(w.vendor === 0x0483 && w.product === 0x0522)) return null;
      for (const d of w.parts) {
        if (!d.collections.some((c) => c.usagePage === 1)) continue;
        const r = outputs(d).find((o) => o.reportId === 1);
        if (!r) continue;
        const send = function (bytes) { const b = new Uint8Array(sizeOf(r)); b.set(bytes); return d.sendReport(1, b); };
        const CONSTANT = 1;
        if (!store('pyros.ffb.simagic')) store('pyros.ffb.simagic', store('pyros.ffb.limit') ? 'as it was' : 'turned');
        const side = store('pyros.ffb.simagic') === 'as it was' ? 1 : -1;
        return {
          name: "SIMAGIC's own commands",
          start: async function () {
            await send([0x01, CONSTANT, 0x01, LASTS & 255, LASTS >> 8, 0, 0, 0, 0, 0xFF, 0xFF, 0x04, 0x3F]);
            await this.push(0); await this.again();
          },
          // (its + is the other way from Windows'. Who set the game's FFB direction before this was known keeps it as it was)
          push: function (level) { const m = Math.round(level * side * 10000) & 0xFFFF; return send([0x05, CONSTANT, m & 255, m >> 8]); },
          again: () => send([0x0A, CONSTANT, 0x01, 0x01, 0x00]),
          stop: () => send([0x0A, CONSTANT, 0x03, 0x00, 0x00])
        };
      }
      return null;
    }
  ];

  // How much of a wheel's strength a page may use: little until the player says more
  const limit = () => Math.max(0.05, Math.min(1, parseFloat(store('pyros.ffb.limit')) || 0.2));
  const trouble = (w, e) => { w.failed = (w.failed || 0) + 1; w.said = e && e.message || String(e); if (w.failed === 1) console.warn('[wheel] force: ' + w.said); if (w.failed > 20) { w.driver = null; console.warn('[wheel] force given up'); } };
  // One command at a time, the newest level: a wheel slower than the game's frames is not sent a queue
  function pump(w) {
    const d = w.driver;
    if (!d) return;
    if (w.busy) { w.missed = true; return; }      // (a level asked for meanwhile: sent as soon as this one is through)
    w.missed = false;
    const now = performance.now();
    let work = null;
    if (w.wanted !== null) {
      if (!w.on) { w.on = true; w.since = now; w.againAt = now; w.sent = 0; work = () => d.start(); }
      else {
        // (comes in over its first second, and never at a jump of the whole range)
        const target = w.wanted * limit() * Math.min(1, (now - w.since) / 1000), step = 0.35;
        const v = Math.max(w.sent - step, Math.min(w.sent + step, target));
        if (Math.abs(v - w.sent) > 0.0005) work = () => d.push(v).then(() => { w.sent = v; });
        // (asked again before it ends, with the level and not in its place)
        if (now - w.againAt > LASTS * 0.4) { w.againAt = now; const level = work; work = () => (level ? level() : Promise.resolve()).then(() => d.again()); }
      }
    } else if (w.on) { w.on = false; w.sent = 0; work = () => d.push(0).then(() => d.stop()); }
    if (!work) return;
    w.busy = true;
    work().then(() => { w.busy = false; w.failed = 0; if (w.missed || w.wanted === null && w.on) pump(w); }, (e) => { w.busy = false; w.on = false; trouble(w, e); });
  }
  function rest(w) { w.wanted = null; pump(w); }
  // (the game stopped asking - a frame that never comes, a tab out of sight: nothing pushes)
  setInterval(function () { const now = performance.now(); for (const w of wheels) if (w.wanted !== null && now - w.askedAt > 200) rest(w); }, 100);
  document.addEventListener('visibilitychange', function () { if (document.hidden) wheels.forEach(rest); });
  window.addEventListener('pagehide', function () { wheels.forEach(rest); });

  // ---- devices
  async function add(devices) {
    const fresh = [];
    for (const d of devices) {
      let w = wheels.find((x) => x.vendor === d.vendorId && x.product === d.productId);
      if (!w) { w = { vendor: d.vendorId, product: d.productId, name: d.productName || 'Wheel', parts: [], ready: false, axes: [], buttons: [], hats: 0, hat: 0, wanted: null, sent: 0, askedAt: 0 }; wheels.push(w); }
      if (!fresh.includes(w)) fresh.push(w);
      if (w.parts.includes(d)) continue;
      try { if (!d.opened) await d.open(); } catch (e) { w.said = 'could not be opened: ' + e.message; continue; }
      w.parts.push(d);
      layout(w, d);
      d.addEventListener('inputreport', (e) => report(w, d, e));
    }
    for (const w of fresh) { w.driver = standard(w); for (const m of MAKERS) if (!w.driver) w.driver = m(w); console.log('[wheel] ' + w.name + ': ' + w.buttons.length + ' buttons, force: ' + (w.driver ? w.driver.name : 'none known')); }
    look();
    return fresh;
  }
  function gone(d) {
    const i = wheels.findIndex((w) => w.parts.includes(d));
    if (i >= 0) wheels.splice(i, 1);
    look();
  }
  globalThis.pyrosHid = {
    read: (vendor, product) => wheels.find((w) => w.ready && w.vendor === vendor && w.product === product) || null,
    ready: () => wheels.filter((w) => w.ready && (w.axes.length || w.buttons.length)),
    force: function (w, level) { if (!w.driver || w.testing) return; w.askedAt = performance.now(); if (document.hidden || !(Math.abs(level) >= 0)) level = 0; w.wanted = Math.max(-1, Math.min(1, level)); pump(w); }
  };

  // ---- the page: a button by the full screen one where a wheel is there, and its panel
  const css = 'position:fixed;font:15px system-ui;color:#fff;border:1px solid #fff6;border-radius:8px;';
  const button = document.createElement('button');
  button.style.cssText = css + 'z-index:9;background:#000c;right:60px;bottom:10px;padding:8px 14px;cursor:pointer;display:none';
  document.body.appendChild(button);
  const asked = /[?&]wheel\b/.test(location.search);
  function look() {
    const pads = Array.from(navigator.getGamepads ? navigator.getGamepads() : []).some((g) => g && g.mapping !== 'standard');
    button.textContent = wheels.length ? 'Wheel' : 'Connect wheel';
    button.style.display = (asked || wheels.length || (hid && pads)) && !document.fullscreenElement ? '' : 'none';
  }
  window.addEventListener('gamepadconnected', look); window.addEventListener('gamepaddisconnected', look); document.addEventListener('fullscreenchange', look);

  // ---- frames that came late, for the same report: how long, how much of it was the game's own work, the wheel's reports, the
  // browser's (a long task that was not the frame), and what the memory did
  const late = [], usual = [];
  let frames = 0, before = 0, sum = 0, tasks = [];
  try { new PerformanceObserver((l) => { for (const e of l.getEntries()) { tasks.push([e.startTime, e.duration]); if (tasks.length > 40) tasks.shift(); } }).observe({ entryTypes: ['longtask'] }); } catch (e) {}
  const raf = window.requestAnimationFrame && window.requestAnimationFrame.bind(window);
  if (raf) window.requestAnimationFrame = (f) => raf(function (t) {
    const a = performance.now(), gap = before ? a - before : 0, read = hidMs;
    hidMs = 0;
    f(t);
    const work = performance.now() - a;
    if (gap > 0 && gap < 2000) {
      frames++; sum += gap; usual.push(gap); if (usual.length > 240) usual.shift();
      const mean = usual.reduce((x, y) => x + y, 0) / usual.length;
      if (frames > 300 && gap > mean * 1.7 && gap > mean + 6) {
        const long = tasks.filter((k) => k[0] + k[1] > before && k[0] < a).reduce((n, k) => Math.max(n, k[1]), 0);
        late.push((a / 1000).toFixed(1) + ' s: ' + gap.toFixed(0) + ' ms (usual ' + mean.toFixed(1) + '), the frame before worked ' + lastWork.toFixed(0) + ', wheel ' + read.toFixed(1) + ', longest task ' + long.toFixed(0) + (performance.memory ? ', script memory ' + (performance.memory.usedJSHeapSize / 1048576).toFixed(0) + ' MB' : ''));
        if (late.length > 80) late.shift();
      }
    }
    lastWork = work; before = a;
  });
  let lastWork = 0;

  let box = null;
  const el = (tag, style, text) => { const e = document.createElement(tag); e.style.cssText = style; if (text) e.textContent = text; return e; };
  const make = function (text, act, big) { const b = el('button', 'cursor:pointer;margin:10px 10px 0 0;border-radius:8px;border:1px solid #fff6;color:#fff;font:' + (big ? '600 19px' : '15px') + ' system-ui;padding:' + (big ? '13px 26px' : '8px 14px') + ';background:' + (big ? '#c8281e' : '#333'), text); b.addEventListener('click', () => act(b)); return b; };
  function open(note) {
    if (!box) {
      box = el('div', css + 'z-index:20;background:#161616;left:50%;top:50%;transform:translate(-50%,-50%);width:min(620px,92vw);max-height:90vh;overflow:auto;padding:20px;box-sizing:border-box;line-height:1.45');
      document.body.appendChild(box);
      for (const t of ['keydown', 'keyup', 'keypress', 'pointerdown']) box.addEventListener(t, (e) => e.stopPropagation());
    }
    box.replaceChildren();
    const w = wheels.find((x) => x.driver) || wheels[0];
    box.append(el('div', 'font-size:20px;font-weight:600;margin-bottom:8px', 'Steering wheel'));
    if (note) box.append(el('div', 'color:#fd8;margin-bottom:8px', note));
    if (!hid) { box.append(el('div', '', 'This browser cannot talk to a wheel: Chrome or Edge on a computer can.')); }
    else if (!w) {
      box.append(el('div', '', 'All of its buttons and its force feedback. The browser asks which device: choose the wheel base - if it is there twice, choose both (Ctrl and click).'));
      box.append(make('Connect wheel', connect, true));
    } else {
      box.append(el('div', '', w.name + ': ' + w.buttons.length + ' buttons' + (w.hats ? ', a D-pad' : '') + '. ' + (w.driver ? 'Force feedback by ' + w.driver.name + '.' : 'Its force commands are not known yet - copy the report and send it.') + (w.said ? ' (' + w.said + ')' : '')));
      if (w.driver) {
        const row = el('div', 'margin-top:14px'), value = el('b', '', '');
        const s = el('input', 'width:100%;margin-top:6px'); s.type = 'range'; s.min = 5; s.max = 100; s.step = 5; s.value = Math.round(limit() * 100);
        const told = () => { value.textContent = s.value + ' %'; store('pyros.ffb.limit', s.value / 100); };
        s.addEventListener('input', told); told();
        row.append('The most of the wheel\'s strength the game may use: ', value, s, el('div', 'color:#aaa;font-size:13px', 'Start low, hands on the wheel, and raise it a little at a time. The game\'s own FFB strength works within this.'));
        box.append(row, make('Try it: gently right, then left', (b) => tryIt(w, b)));
      }
      const live = el('div', 'margin-top:14px;color:#9cf;min-height:1.5em', '');
      const show = function () {
        if (!live.isConnected) return;
        const on = w.buttons.map((x, i) => x ? i : -1).filter((i) => i >= 0);
        live.textContent = 'Pressed now: ' + (on.length ? 'button ' + on.join(', ') : '-') + '   D-pad: ' + (w.hat ? ['up', 'right', 'down', 'left'].filter((x, i) => w.hat >> i & 1).join(' ') : '-') + ' (' + w.hatRaw + ')';
        setTimeout(show, 50);
      };
      box.append(live); show();
      box.append(make('Copy report', function (b) { const t = details(); navigator.clipboard.writeText(t).then(() => { b.textContent = 'Copied'; }, () => { const a = el('textarea', 'width:100%;height:30vh', ''); a.value = t; box.append(a); a.select(); }); }));
      box.append(make('Another device', connect));
    }
    box.append(make('Close', function () { box.remove(); box = null; const c = document.getElementById('canvas'); if (c) c.focus(); }));
  }
  async function connect() {
    let picked;
    try { picked = await hid.requestDevice({ filters: [] }); } catch (e) { open('The browser did not ask: ' + e.message); return; }
    if (!picked.length) { open('No device was chosen. If the wheel is not in the browser\'s list, check that it is on and plugged in, then try again.'); return; }
    await add(picked);
    open();
  }
  async function tryIt(w, b) {
    if (w.testing) return;
    w.testing = true; b.textContent = 'Pushing...';
    const wait = (ms) => new Promise((r) => setTimeout(r, ms));
    try {
      while (w.busy) await wait(5);
      w.wanted = null; w.on = false;
      await w.driver.start();
      const most = Math.min(0.12, limit());
      for (const side of [1, -1]) { for (let k = 0; k <= 12; k++) { await w.driver.push(side * most * Math.sin(Math.PI * k / 12)); await wait(50); } await w.driver.again(); }
      await w.driver.push(0); await w.driver.stop();
      b.textContent = 'Try it again'; w.said = null;
    } catch (e) { w.said = e.message; open('The wheel did not take it: ' + e.message); }
    w.testing = false;
  }

  function details() {
    const lines = [navigator.userAgent, ''];
    lines.push('Frames: ' + frames + ', ' + (frames ? (sum / frames).toFixed(1) : '-') + ' ms each; late: ' + late.length, ...late, '', 'Pressed lately:', ...pressed, '');
    for (const k in localStorage) if (/controls[.]json$/.test(k)) { try { const c = JSON.parse(store(k)); lines.push('Bound: ' + ['menuUp', 'menuDown', 'menuLeft', 'menuRight', 'menuSelect', 'menuBack'].map((n) => n + ' ' + (c[n] ? c[n].button + ' of ' + c[n].name + ' ' + c[n].guid : '-')).join('; '), 'Steering: ' + JSON.stringify(c.steer), ''); } catch (e) {} }
    const walk = function (c, deep) {
      const pad = '  '.repeat(deep);
      lines.push(pad + 'collection page ' + hex(c.usagePage, 4) + ' usage ' + hex(c.usage));
      for (const kind of ['inputReports', 'outputReports', 'featureReports'])
        for (const r of c[kind] || [])
          lines.push(pad + '  ' + kind.replace('Reports', '') + ' ' + hex(r.reportId) + ', ' + sizeOf(r) + ' bytes: ' + r.items.slice(0, 24).map(function (i) {
            const u = i.isRange ? hex(i.usageMinimum || 0, 8) + '-' + hex(i.usageMaximum || 0, 8) : (i.usages || []).slice(0, 6).map((x) => hex(x, 8)).join('/');
            return (u || 'fill') + ' ' + i.reportSize + 'x' + i.reportCount + ' [' + i.logicalMinimum + '..' + i.logicalMaximum + ']' + (i.isArray ? ' list' : '');
          }).join('; '));
      for (const k of c.children || []) walk(k, deep + 1);
    };
    for (const w of wheels) for (const d of w.parts) { lines.push(d.productName + '  vendor ' + hex(d.vendorId, 4) + ' product ' + hex(d.productId, 4) + '  force: ' + (w.driver ? w.driver.name : 'none known')); d.collections.forEach((c) => walk(c, 0)); lines.push(''); }
    return lines.join('\n');
  }

  button.addEventListener('click', function () { button.blur(); open(); });
  // (over the game's own picture once a wheel is there: seen only while the mouse moves)
  let mouseAt = performance.now();
  document.addEventListener('pointermove', function () { mouseAt = performance.now(); button.style.visibility = ''; });
  setInterval(function () { if (wheels.length && !asked && performance.now() - mouseAt > 4000) button.style.visibility = 'hidden'; }, 500);
  if (hid) {
    hid.addEventListener('disconnect', (e) => gone(e.device));
    hid.addEventListener('connect', (e) => hid.getDevices().then((all) => { if (all.includes(e.device)) add([e.device]); }));
    hid.getDevices().then((all) => all.length && add(all)).catch(function () {}).then(() => { if (asked) open(); });
  } else if (asked) open();
  look();
})();
