// The page side of a game built for the web.
//
// Loaded BEFORE PyrosPlayer.js. It does three things the module cannot do
// for itself:
//   1. puts the game's files into the module's file system before main()
//      runs - game.data (every file, end to end) and game.files.json (where
//      each one is in it), both written by Build Game;
//   2. keeps the canvas the size of the window, in device pixels;
//   3. makes a phone behave: no scrolling or zooming under the game, the
//      full-screen button where the browser has one, and on an iPhone -
//      which has none - the one way there is (the home screen).
(function () {
  const canvas = document.getElementById('canvas');
  const overlay = document.getElementById('overlay');
  const msg = document.getElementById('msg');
  const bar = document.querySelector('#bar > i');
  const rotate = document.getElementById('rotate');
  const fsBtn = document.getElementById('fs');
  const tip = document.getElementById('tip');
  const isTouch = matchMedia('(pointer: coarse)').matches || 'ontouchstart' in window;

  // A phone's screen has three device pixels to a point. Drawing all of
  // them costs nine times the fill of one and shows nothing a game's art
  // has - two is the limit.
  const MAX_DPR = 2;
  let wantLandscape = false;

  let good = null;
  function resize() {
    // (a window minimised, or drawn down to nothing: a canvas 9 by 0, and every frame an error. The picture stays as large
    // as it was, and is there at once as the window comes back)
    if (good && (canvas.clientWidth < 32 || canvas.clientHeight < 32)) {
      if (canvas.width !== good[0] || canvas.height !== good[1]) { canvas.width = good[0]; canvas.height = good[1]; }
      return;
    }
    const dpr = Math.min(window.devicePixelRatio || 1, MAX_DPR);
    const w = Math.max(160, Math.round(canvas.clientWidth * dpr));
    const h = Math.max(120, Math.round(canvas.clientHeight * dpr));
    if (isTouch && wantLandscape) rotate.classList.toggle('gone', window.innerWidth >= window.innerHeight);
    good = [w, h];
    if (canvas.width === w && canvas.height === h) return;
    // The game reads the canvas's size each frame and follows it. SDL's own
    // handler of the window's resize event runs before this (it sets the
    // canvas to the element's size in CSS pixels); this is debounced, so it
    // has the last word.
    canvas.width = w;
    canvas.height = h;
  }
  let pending = 0;
  function scheduleResize() {
    clearTimeout(pending);
    pending = setTimeout(resize, 60);
  }
  window.addEventListener('resize', scheduleResize);
  window.addEventListener('orientationchange', function () { setTimeout(resize, 250); });
  if (window.visualViewport) window.visualViewport.addEventListener('resize', scheduleResize);

  // A touch on the game is the game's. Left alone, the browser also scrolls
  // the page, zooms on a double tap, and selects the canvas on a long press.
  ['touchstart', 'touchmove', 'touchend', 'touchcancel'].forEach(function (type) {
    canvas.addEventListener(type, function (e) { e.preventDefault(); }, { passive: false });
  });
  ['gesturestart', 'gesturechange', 'gestureend', 'contextmenu', 'selectstart'].forEach(function (type) {
    document.addEventListener(type, function (e) { e.preventDefault(); });
  });

  // Sound. A browser keeps a page silent until it is touched, and the audio
  // library wakes its output on the first touch only - once, whether or not
  // that worked, and whether or not there was an output yet (a finger on the
  // loading screen used the one chance up). So every touch wakes whatever
  // is still asleep. And on an iPhone a page's sound follows the ring/silent
  // switch unless the page says it is playing something: a game is.
  try { if (navigator.audioSession) navigator.audioSession.type = 'playback'; } catch (e) {}
  function wakeAudio() {
    const m = window.miniaudio;
    if (!m || !m.devices) return;
    for (const d of m.devices) {
      if (d && d.webaudio && d.webaudio.state !== 'running') {
        const p = d.webaudio.resume();
        if (p && p.catch) p.catch(function () {});
      }
    }
  }
  ['touchstart', 'touchend', 'pointerdown', 'pointerup', 'click', 'keydown'].forEach(function (type) {
    document.addEventListener(type, wakeAudio, true);
  });
  document.addEventListener('visibilitychange', function () { if (!document.hidden) wakeAudio(); });

  // Full screen. A desktop browser, Android and an iPad can give the page
  // the screen; an iPhone cannot - there, a page is full screen only when
  // opened from the home screen, so that is said once, and not when it
  // already is.
  const fsTarget = document.documentElement;
  const canFullscreen = !!(fsTarget.requestFullscreen || fsTarget.webkitRequestFullscreen);
  const standalone = navigator.standalone === true || matchMedia('(display-mode: fullscreen), (display-mode: standalone)').matches;
  const isFull = () => !!(document.fullscreenElement || document.webkitFullscreenElement);
  const recall = () => { try { return localStorage.getItem('pyros.screen'); } catch (e) { return null; } };
  const remember = (v) => { try { localStorage.setItem('pyros.screen', v); } catch (e) {} };
  // Asked by the game (its own Full screen setting), or by a gamepad: a browser gives the screen only to a click or a key
  // of a moment ago - asked without one, it is taken at the next
  let owed = false, seen = false;     // (seen: the game is on - what it kept from last time, asked as it starts, is not asked of the player's screen)
  globalThis.pyrosFullscreen = function (on) {
    if (!canFullscreen) return false;
    if (!seen) return true;
    remember(on ? 'full' : 'window');
    if (on === isFull()) return true;
    owed = on && !(navigator.userActivation && navigator.userActivation.isActive);
    if (!owed) toggleFullscreen();
    return true;
  };
  ['pointerdown', 'keydown'].forEach(function (type) {
    document.addEventListener(type, function (e) {
      if (e.type === 'keydown' && e.altKey && e.key === 'Enter' && canFullscreen) {
        e.preventDefault(); e.stopImmediatePropagation();
        if (!e.repeat) { remember(isFull() ? 'window' : 'full'); toggleFullscreen(); }
      } else if (owed) { owed = false; if (!isFull()) toggleFullscreen(); }
    }, true);
  });
  // Escape is a game's pause: in full screen the browser is asked to leave it to the page (held down, it still leaves)
  document.addEventListener('fullscreenchange', function () {
    const k = navigator.keyboard;
    if (!k || !k.lock) return;
    if (isFull()) k.lock(['Escape']).catch(function () {}); else k.unlock();
  });

  // Before the game is seen, on a computer: the whole screen or the window - a click that the browser wants for the one
  // (and for sound) anyway. What was chosen is kept: the window is not asked again, full screen is one click or key
  function askScreen(then) {
    const go = function () { seen = true; then(); };
    const last = recall();
    if (!canFullscreen || standalone || isTouch || isFull() || last === 'window') { go(); return; }
    const row = document.createElement('div');
    row.style.cssText = 'display:flex;gap:14px;flex-wrap:wrap;justify-content:center;margin-top:8px';
    let over = false;
    const done = function (full, pad) {
      if (over) return;
      over = true;
      clearInterval(watch);
      document.removeEventListener('keydown', key, true);
      row.remove();
      bar.parentElement.style.display = '';
      go();
      if (full && pad) { owed = true; remember('full'); } else pyrosFullscreen(full);
    };
    const make = function (text, full, big) {
      const b = document.createElement('button');
      b.textContent = text;
      b.style.cssText = 'cursor:pointer;border-radius:8px;border:1px solid #fff6;color:#fff;font:' + (big ? '600 20px' : '16px') + ' system-ui;padding:' + (big ? '14px 30px' : '14px 20px') + ';background:' + (big ? '#c8281e' : '#222');
      b.addEventListener('click', function () { done(full); });
      row.appendChild(b);
    };
    make('Play full screen', true, true);
    make('In the window', false, false);
    const key = function (e) { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); e.stopImmediatePropagation(); done(true); } };
    document.addEventListener('keydown', key, true);
    // (a gamepad's button starts it too; the screen follows at the first key or click)
    const down = () => Array.from(navigator.getGamepads ? navigator.getGamepads() : []).some((g) => g && g.buttons.some((b, i) => b.pressed && i !== 6 && i !== 7));
    let held = down();
    const watch = setInterval(function () { const d = down(); if (d && !held) done(true, true); held = d; }, 60);
    status('Ready');
    bar.parentElement.style.display = 'none';
    overlay.appendChild(row);
  }

  function toggleFullscreen() {
    const on = document.fullscreenElement || document.webkitFullscreenElement;
    if (on) (document.exitFullscreen || document.webkitExitFullscreen).call(document);
    else {
      const p = (fsTarget.requestFullscreen || fsTarget.webkitRequestFullscreen).call(fsTarget);
      if (p && p.catch) p.catch(function () {});
      // Where it can be asked for, the game is held the way it was made.
      if (wantLandscape && screen.orientation && screen.orientation.lock) screen.orientation.lock('landscape').catch(function () {});
    }
  }
  if (canFullscreen && !standalone) {
    fsBtn.classList.remove('gone');
    fsBtn.addEventListener('click', function () { remember('full'); toggleFullscreen(); });
    ['fullscreenchange', 'webkitfullscreenchange'].forEach(function (type) {
      document.addEventListener(type, function () {
        fsBtn.classList.toggle('gone', !!(document.fullscreenElement || document.webkitFullscreenElement));
        scheduleResize();
      });
    });
  } else if (isTouch && !standalone) {
    let told = false;
    try { told = localStorage.getItem('pyros.homeScreenTip') === '1'; } catch (e) {}
    if (!told) {
      tip.classList.remove('gone');
      const hide = function () {
        tip.classList.add('gone');
        try { localStorage.setItem('pyros.homeScreenTip', '1'); } catch (e) {}
      };
      tip.addEventListener('click', hide);
      setTimeout(hide, 9000);
    }
  }

  function status(text, fraction) {
    msg.textContent = text;
    if (fraction !== undefined) bar.style.width = Math.round(100 * fraction) + '%';
  }
  // What went wrong, on the page: the reason first, then what the browser and the game said last - whoever plays has no
  // console open, and a black page says nothing. The first reason stays: what follows it is usually its consequence.
  const said = [];
  let gpuInfo = 'not asked yet';
  let failed = false;
  function note(text) {
    said.push(String(text).slice(0, 400));
    if (said.length > 40) said.shift();
  }
  // Errors that did not stop the game (the picture may be black or wrong): a button that shows them, over the game
  let offered = false;
  function offerDetails() {
    if (offered || failed) return;
    offered = true;
    const b = document.createElement('button');
    b.textContent = 'Problem details';
    b.style.cssText = 'position:fixed;z-index:7;left:10px;top:10px;background:#000a;color:#fff;border:1px solid #fff5;border-radius:8px;padding:8px 12px;font:13px system-ui';
    b.addEventListener('click', function () { b.remove(); fail('The graphics card reported errors.'); });
    document.body.appendChild(b);
  }
  function fail(text) {
    // (a player built with WebAssembly's own exceptions waits for the browser by JSPI: one without it stops as it loads)
    if (!('Suspending' in WebAssembly) && /JSPI|Suspending|promising/.test(text)) text = 'This browser is too old for the game. A current Chrome or Edge (137 or later) runs it.';
    console.error(text);
    if (failed) return;
    failed = true;
    status(text);
    bar.parentElement.style.display = 'none';
    overlay.classList.remove('gone');
    const box = document.createElement('textarea');
    box.readOnly = true;
    box.style.cssText = 'width:min(900px,90vw);height:40vh;background:#111;color:#bbb;border:1px solid #444;font:12px monospace;-webkit-user-select:text;user-select:text;touch-action:auto';
    const fill = function () {
      box.value = text + '\n\nBrowser: ' + navigator.userAgent + '\nGraphics: ' + gpuInfo +
        '\nIsolated (threads): ' + (window.crossOriginIsolated === true) + ', processors: ' + navigator.hardwareConcurrency +
        '\n\n' + said.join('\n');
    };
    fill();
    setInterval(fill, 1000);
    overlay.appendChild(box);
  }
  window.addEventListener('error', function (e) {
    if (!e.message) return;
    note(e.message + (e.filename ? ' (' + e.filename.split('/').pop() + ':' + e.lineno + ')' : ''));
    if (!/ResizeObserver/.test(e.message)) fail('The game stopped: ' + e.message);
  });
  window.addEventListener('unhandledrejection', function (e) {
    const why = e.reason && e.reason.message ? e.reason.message : String(e.reason);
    note('rejected: ' + why);
    // (the pointer or the full screen refused by the browser: the game goes on without)
    if (e.reason && e.reason.name === 'RuntimeError') fail('The game stopped: ' + why);
  });

  // Asked before the game is downloaded: can this browser draw it at all? The player draws with WebGPU only. Returns
  // the reason it cannot, or null.
  async function whyNot() {
    if (typeof SharedArrayBuffer === 'undefined' && window.crossOriginIsolated === false && !window.isSecureContext)
      return 'This page has to be opened over https.';
    if (!navigator.gpu) return 'This browser has no WebGPU, which the game draws with. A current Chrome or Edge has it.';
    let adapter = null;
    try { adapter = await navigator.gpu.requestAdapter({ powerPreference: 'high-performance' }); } catch (e) { note('requestAdapter: ' + e.message); }
    if (!adapter) {
      gpuInfo = 'no adapter';
      return 'This browser gives the game no graphics card (WebGPU is there, with no adapter). In Chrome or Edge, check that graphics acceleration is on in the settings, under System.';
    }
    const i = adapter.info || {};
    gpuInfo = [i.vendor, i.architecture, i.device, i.description].filter(Boolean).join(' ') + (i.isFallbackAdapter ? ' (software)' : '') +
      '; features: ' + Array.from(adapter.features).join(' ') + '; sampled textures ' + adapter.limits.maxSampledTexturesPerShaderStage +
      ', samplers ' + adapter.limits.maxSamplersPerShaderStage + ', texture ' + adapter.limits.maxTextureDimension2D;
    console.log('Graphics: ' + gpuInfo);
    return null;
  }
  // The game's own device: told when the browser takes it away (a driver reset, out of memory)
  if (window.GPUAdapter) {
    const request = GPUAdapter.prototype.requestDevice;
    GPUAdapter.prototype.requestDevice = async function (d) {
      let device;
      try { device = await request.call(this, d); } catch (e) {
        fail('The graphics card refused the game: ' + e.message);
        throw e;
      }
      device.lost.then(function (l) {
        note('device lost: ' + l.reason + ' ' + l.message);
        if (l.reason !== 'destroyed') fail('The graphics card stopped answering: ' + (l.message || l.reason));
      });
      return device;
    };
  }

  // One request for the list, one for the bytes, with the bar following the
  // second: on a phone's connection a game's worth of small files is a game's
  // worth of round trips.
  let coverBox = null;
  function cover(FS, title, image) {
    uncover();
    coverBox = document.createElement('div');
    coverBox.style.cssText = 'position:fixed;inset:0;z-index:4;background:#000 center/cover no-repeat;color:#fff;font:600 34px system-ui,sans-serif';
    if (image) try {
      coverBox.url = URL.createObjectURL(new Blob([FS.readFile(image)]));
      coverBox.style.backgroundImage = 'linear-gradient(#0004,#0004),url(' + coverBox.url + ')';
    } catch (e) {}
    const t = document.createElement('div');
    t.style.cssText = 'position:absolute;left:5vw;bottom:9vh;text-shadow:0 1px 6px #000';
    t.textContent = title || 'Loading…';
    const u = document.createElement('div');
    u.style.cssText = 'position:absolute;left:5vw;bottom:6vh;font:16px system-ui,sans-serif;text-shadow:0 1px 4px #000';
    u.textContent = title ? 'Loading…' : '';
    coverBox.append(t, u);
    document.body.appendChild(coverBox);
  }
  function uncover() {
    if (!coverBox) return;
    if (coverBox.url) URL.revokeObjectURL(coverBox.url);
    coverBox.remove(); coverBox = null;
  }
  async function loadGame(Module) {
    // (a game that keeps itself up to date: player-updates.js)
    if (globalThis.PyrosUpdates) {
      const up = await PyrosUpdates.open(Module.FS, status);
      if (up) {
        if (up.title) document.title = up.title;
        wantLandscape = (up.width || 0) > (up.height || 0);
        resize();
        for (const k in (up.env || {})) if (!(k in Module.ENV)) Module.ENV[k] = up.env[k];
        await PyrosUpdates.start();
        note('the game, version ' + PyrosUpdates.version());
        PyrosUpdates.tidy().catch(function (e) { note('tidy: ' + e.message); });
        const filesReady = function (scene) {
          return PyrosUpdates.sceneReady(scene, function () { overlay.classList.remove('gone'); }, function () { status('Starting…', 1); setTimeout(function () { if (!failed) overlay.classList.add('gone'); canvas.focus(); }, 400); }, fail);
        };
        // (then the page's own loading screen, on the display before the load begins: the page is still while it runs, and
        // what was there stayed - a menu that took no key. The game's picture and name for it, if it has them)
        let covered = null, shown = false;
        globalThis.pyrosSceneReady = function (scene, title, image) {
          if (covered !== scene) {
            covered = scene; shown = false;
            cover(Module.FS, title, image);
            requestAnimationFrame(function () { requestAnimationFrame(function () { shown = true; }); });
          }
          // (its files still coming: their own bar over it)
          if (!filesReady(scene)) return false;
          if (!shown) return false;
          covered = null;
          // (this frame is the load; two more and the new scene is on the canvas)
          requestAnimationFrame(function () { requestAnimationFrame(function () { requestAnimationFrame(uncover); }); });
          return true;
        };
        status('Starting…', 1);
        return;
      }
    }
    const list = await (await fetch('game.files.json', { cache: 'no-cache' })).json();
    if (list.title) document.title = list.title;
    wantLandscape = (list.width || 0) > (list.height || 0);
    resize();
    const bytes = await fetchPart(list.data || 'game.data', list.size, true);
    writeFiles(Module.FS, list, bytes, 0);
    // A game in two parts (game.more.data: what its first scene does not read): the rest comes after it has started,
    // and until it is written /.pyros-files-coming says so - the player starts no other scene meanwhile
    if (list.more) {
      Module.FS.writeFile('/.pyros-files-coming', '');
      moreToCome = list;
    }
    status('Starting…', 1);
  }

  let moreToCome = null;
  async function loadRest(Module) {
    const list = moreToCome;
    moreToCome = null;
    try {
      const bytes = await fetchPart(list.more, list.moreSize, false);
      writeFiles(Module.FS, list, bytes, 1);
      Module.FS.unlink('/.pyros-files-coming');
    } catch (e) {
      console.error('The rest of the game could not be loaded (' + (e && e.message ? e.message : e) + ')');
    }
  }

  // One part's bytes, the bar following them when it is shown
  async function fetchPart(url, size, showing) {
    const response = await fetch(url, { cache: 'no-cache' });
    if (!response.ok) throw new Error(url + ': ' + response.status);
    const total = size || Number(response.headers.get('Content-Length')) || 0;
    let bytes;
    if (response.body && total) {
      bytes = new Uint8Array(total);
      const reader = response.body.getReader();
      let got = 0;
      for (;;) {
        const part = await reader.read();
        if (part.done) break;
        if (got + part.value.length > bytes.length) {       // a server that lied about the length
          const bigger = new Uint8Array((got + part.value.length) * 2);
          bigger.set(bytes.subarray(0, got));
          bytes = bigger;
        }
        bytes.set(part.value, got);
        got += part.value.length;
        if (showing) status('Loading…', Math.min(1, got / total));
      }
      bytes = bytes.subarray(0, got);
    } else {
      bytes = new Uint8Array(await response.arrayBuffer());
    }
    return bytes;
  }

  // The files of one part (an entry's "part": 0, or none, the first) into the module's file system
  function writeFiles(FS, list, bytes, part) {
    for (const f of list.files) {
      if ((f.part || 0) !== part) continue;
      const at = f.path.lastIndexOf('/');
      if (at > 0) FS.mkdirTree('/' + f.path.slice(0, at));
      FS.writeFile('/' + f.path, bytes.subarray(f.offset, f.offset + f.size));
    }
  }

  const Module = {
    canvas: canvas,
    // The page sizes the canvas; the game is told, and does not get to.
    setCanvasSize: null,
    preRun: [function () {
      // The page's PYROS_* parameters as the game's environment (?PYROS_LOG_LEVEL=3&PYROS_RENDERER_DEBUG=albedo): the switches
      // a desktop run is given, for a build in a browser that nothing else reaches
      new URLSearchParams(location.search).forEach(function (value, name) {
        if (name.indexOf('PYROS_') === 0) Module.ENV[name] = value;
      });
      Module.addRunDependency('game-files');
      whyNot().then(function (reason) {
        if (reason) { fail(reason); return false; }
        return loadGame(Module).then(function () { return true; });
      }).then(function (loaded) {
        if (loaded) Module.removeRunDependency('game-files');
      }).catch(function (e) {
        fail('This game could not be loaded (' + (e && e.message ? e.message : e) + ').');
      });
    }],
    setStatus: function () {},
    onRuntimeInitialized: function () { resize(); },
    // main() has returned: the game is set up and its first frame is next.
    postRun: [function () {
      // (after SDL's own handler, which main() has added: what that made of the canvas is put right before a frame sees it)
      window.addEventListener('resize', function () { if (canvas.width < 32 || canvas.height < 32) resize(); });
      if (moreToCome) loadRest(Module);
      setTimeout(function () { if (failed) return; askScreen(function () { overlay.classList.add('gone'); canvas.focus(); resize(); }); }, 200);
    }],
    print: function (text) { console.log(text); },
    printErr: function (text) { note(text); console.error(text); if (/^WebGPU( error|:)/.test(text)) offerDetails(); },
    onExit: function (code) { if (code) fail('The game stopped (' + code + ').'); },
    onAbort: function (what) { fail('The game stopped: ' + what); }
  };
  globalThis.Module = Module;
  resize();
})();
