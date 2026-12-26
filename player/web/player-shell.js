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

  function resize() {
    const dpr = Math.min(window.devicePixelRatio || 1, MAX_DPR);
    const w = Math.max(160, Math.round(canvas.clientWidth * dpr));
    const h = Math.max(120, Math.round(canvas.clientHeight * dpr));
    if (isTouch && wantLandscape) rotate.classList.toggle('gone', window.innerWidth >= window.innerHeight);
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
    fsBtn.addEventListener('click', toggleFullscreen);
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
        globalThis.pyrosSceneReady = function (scene) {
          return PyrosUpdates.sceneReady(scene, function () { overlay.classList.remove('gone'); }, function () { status('Starting…', 1); setTimeout(function () { if (!failed) overlay.classList.add('gone'); canvas.focus(); }, 400); }, fail);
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
      if (moreToCome) loadRest(Module);
      setTimeout(function () { if (failed) return; overlay.classList.add('gone'); canvas.focus(); resize(); }, 200);
    }],
    print: function (text) { console.log(text); },
    printErr: function (text) { note(text); console.error(text); if (/^WebGPU( error|:)/.test(text)) offerDetails(); },
    onExit: function (code) { if (code) fail('The game stopped (' + code + ').'); },
    onAbort: function (what) { fail('The game stopped: ' + what); }
  };
  globalThis.Module = Module;
  resize();
})();
