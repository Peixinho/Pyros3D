// A steering wheel's force feedback in a browser: the page's Gamepad API reads a wheel and cannot push it; WebHID (Chrome, Edge)
// talks to the device itself, once the player has picked it. First of all: what does this wheel take? The USB standard for
// force feedback is a set of reports of their own page, 0x0F ("PID"). Asked here and shown; nothing is sent to the wheel.
//   ?wheel in the page's address shows the button
(function () {
  if (!/[?&]wheel\b/.test(location.search)) return;
  const PID = 0x0F;
  const NAMES = { 0x21: 'Set Effect', 0x5A: 'Set Envelope', 0x5F: 'Set Condition', 0x6E: 'Set Periodic', 0x73: 'Set Constant Force', 0x74: 'Set Ramp Force', 0x77: 'Effect Operation', 0x7D: 'Device Gain',
    0x7F: 'PID Pool', 0x89: 'Block Load', 0x90: 'Block Free', 0x92: 'PID State', 0x95: 'Device Control', 0x96: 'Device Control', 0xAB: 'Create New Effect' };
  const hex = (n, w) => '0x' + n.toString(16).padStart(w || 2, '0');
  const css = 'position:fixed;z-index:9;font:14px system-ui;color:#fff;background:#000c;border:1px solid #fff6;border-radius:8px;';
  const button = document.createElement('button');
  button.textContent = 'Connect wheel';
  button.style.cssText = css + 'right:60px;bottom:10px;padding:8px 14px;cursor:pointer';
  document.body.appendChild(button);

  function show(text, ok) {
    let box = document.getElementById('wheelbox');
    if (!box) {
      box = document.createElement('div');
      box.id = 'wheelbox';
      box.style.cssText = css + 'left:50%;top:50%;transform:translate(-50%,-50%);width:min(720px,92vw);padding:16px;background:#111';
      document.body.appendChild(box);
    }
    box.replaceChildren();
    const h = document.createElement('div'); h.style.cssText = 'font-size:17px;margin-bottom:10px;color:' + (ok ? '#7f7' : '#fd8'); h.textContent = text[0];
    const t = document.createElement('textarea'); t.readOnly = true; t.value = text[1]; t.style.cssText = 'width:100%;height:44vh;box-sizing:border-box;background:#000;color:#ccc;font:12px monospace;-webkit-user-select:text;user-select:text;touch-action:auto';
    const copy = document.createElement('button'); copy.textContent = 'Copy'; copy.style.cssText = 'margin:10px 8px 0 0;padding:6px 14px'; copy.onclick = function () { t.select(); (navigator.clipboard ? navigator.clipboard.writeText(t.value) : Promise.reject()).then(() => (copy.textContent = 'Copied'), () => document.execCommand('copy')); };
    const close = document.createElement('button'); close.textContent = 'Close'; close.style.cssText = 'margin-top:10px;padding:6px 14px'; close.onclick = function () { box.remove(); };
    box.append(h, t, copy, close);
    for (const type of ['keydown', 'keyup', 'keypress']) box.addEventListener(type, (e) => e.stopPropagation());
  }

  // every report of a device's, in lines; and which of the standard's force commands are among them
  function look(device) {
    const lines = [], force = new Set();
    const walk = function (c, deep) {
      const pad = '  '.repeat(deep);
      lines.push(pad + 'collection page ' + hex(c.usagePage, 4) + ' usage ' + hex(c.usage) + (c.usagePage === PID ? '  (force feedback: ' + (NAMES[c.usage] || '?') + ')' : ''));
      if (c.usagePage === PID && NAMES[c.usage]) force.add(NAMES[c.usage]);
      for (const kind of ['inputReports', 'outputReports', 'featureReports'])
        for (const r of c[kind] || []) {
          const bits = r.items.reduce((n, i) => n + (i.reportSize || 0) * (i.reportCount || 0), 0);
          lines.push(pad + '  ' + kind.replace('Reports', '') + ' ' + hex(r.reportId) + ', ' + Math.ceil(bits / 8) + ' bytes: ' + r.items.slice(0, 24).map(function (i) {
            const u = i.isRange ? hex(i.usageMinimum || 0, 8) + '-' + hex(i.usageMaximum || 0, 8) : (i.usages || []).slice(0, 6).map((x) => hex(x, 8)).join('/');
            return (u || 'fill') + ' ' + i.reportSize + 'x' + i.reportCount + ' [' + i.logicalMinimum + '..' + i.logicalMaximum + ']';
          }).join('; '));
        }
      for (const k of c.children || []) walk(k, deep + 1);
    };
    for (const c of device.collections) walk(c, 0);
    return { lines: lines, force: force };
  }

  button.addEventListener('click', async function () {
    button.blur();
    if (!navigator.hid) { show(['This browser has no WebHID: Chrome or Edge on a computer has it.', navigator.userAgent], false); return; }
    let picked;
    // (any device: a wheel base may not call itself a joystick)
    try { picked = await navigator.hid.requestDevice({ filters: [] }); } catch (e) { show(['The browser did not ask: ' + e.message, ''], false); return; }
    if (!picked.length) return;
    const out = [], force = new Set();
    for (const d of picked) {
      const l = look(d);
      l.force.forEach((x) => force.add(x));
      out.push(d.productName + '  vendor ' + hex(d.vendorId, 4) + ' product ' + hex(d.productId, 4), ...l.lines, '');
    }
    const ok = force.has('Set Constant Force') && force.has('Set Effect') && force.has('Effect Operation');
    show([ok ? 'This wheel takes the standard force commands: force feedback should be possible.' : force.size ? 'It takes some of the standard force commands, not all that are needed.' : 'It shows none of the standard force commands.',
      'Standard force commands: ' + (force.size ? Array.from(force).join(', ') : 'none') + '\n\n' + out.join('\n')], ok);
  });
})();
