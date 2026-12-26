//============================================================================
// Name        : GamepadHook.h
// Description : Game controllers, for every SDL2 window manager.
//
//               The engine has had joypad events in InputManager from the
//               start and no window manager ever fed them, so a controller
//               plugged into a Pyros3D game did nothing at all. This is the
//               missing half, written once and called from each SDL2 context
//               (GL, Vulkan, Metal) rather than three times.
//
//               SDL's GameController layer rather than its raw joystick one:
//               it maps every recognised pad onto one layout, so "the bottom
//               face button" is button 0 on an Xbox pad, a DualSense and a
//               Switch Pro alike, and a game is written against one set of
//               names (GamepadButton / GamepadAxis in Lua).
//============================================================================

#ifndef PYROS_GAMEPADHOOK_H
#define PYROS_GAMEPADHOOK_H

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <Pyros3D/Core/InputManager/InputManager.h>
#include <SDL2/SDL.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#undef near
#undef far
#endif

namespace PyrosGamepad {

	// SDL identifies an open pad by an instance id that goes up for ever; a
	// game wants "player one's pad" as a small number that stays put. Eight
	// slots, a pad taking the lowest free one when it is plugged in and
	// giving it back when it is pulled.
	struct Slots {
		SDL_GameController* pad[8];
		SDL_JoystickID instance[8];
		bool started;
		// (the motors: what the game asks for, left here for the thread that sends it - PyrosJoystick::Send; `use` held while
		// a pad is sent to, and while one is closed)
		std::atomic<Uint32> asked[8];     // low | high << 16
		Uint32 sent[8], sentAt[8];
		std::mutex use;
	};
	inline Slots &State()
	{
		static Slots* const s = []() {
			Slots* n = new Slots();     // (never let go: the sending thread may outlive the statics)
			for (int i = 0; i < 8; i++) { n->pad[i] = NULL; n->instance[i] = -1; n->asked[i] = 0; n->sent[i] = n->sentAt[i] = 0; }
			n->started = false;
			return n;
		}();
		return *s;
	}

	// After SDL_Init. Its own subsystem, so a build that fails to bring it
	// up (no HID access, a headless box) still has a window and a keyboard.
	inline void Init()
	{
		Slots &s = State();
		if (s.started) return;
		s.started = true;
		// (a DualSense's or DualShock 4's motors over Bluetooth: only when asked for)
#ifdef SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE
		SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE, "1");
#endif
#ifdef SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE
		SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE, "1");
#endif
		if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) return;
		SDL_GameControllerEventState(SDL_ENABLE);
	}

	inline int SlotOf(const SDL_JoystickID id)
	{
		const Slots &s = State();
		for (int i = 0; i < 8; i++) if (s.pad[i] != NULL && s.instance[i] == id) return i;
		return -1;
	}

	// Every SDL event goes through here; anything that is not a controller's
	// is ignored. True when it was one.
	template <typename Pressed, typename Released, typename Moved>
	inline bool HandleEvent(const SDL_Event &e, Pressed pressed, Released released, Moved moved)
	{
		Slots &s = State();
#ifdef __EMSCRIPTEN__
		// (fed by PyrosJoystick::WebPump, from the same reading as the joysticks)
		if (e.type >= SDL_CONTROLLERAXISMOTION && e.type <= SDL_CONTROLLERDEVICEREMAPPED) return true;
#endif
		switch (e.type)
		{
		case SDL_CONTROLLERDEVICEADDED:
		{
			// `which` is a device INDEX here, an instance id everywhere else.
			SDL_GameController* c = SDL_GameControllerOpen(e.cdevice.which);
			if (c == NULL) return true;
			const SDL_JoystickID id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(c));
			if (SlotOf(id) >= 0) { return true; }   // reported twice at startup on some platforms
			for (int i = 0; i < 8; i++)
				if (s.pad[i] == NULL)
				{
					std::lock_guard<std::mutex> l(s.use);
					s.pad[i] = c;
					s.instance[i] = id;
					s.asked[i] = 0; s.sent[i] = 0;
					const char* name = SDL_GameControllerName(c);
					p3d::InputManager::SetJoypadConnected((p3d::uint32)i, true, name ? name : "Gamepad");
					return true;
				}
			SDL_GameControllerClose(c);     // a ninth pad: no slot for it
			return true;
		}
		case SDL_CONTROLLERDEVICEREMOVED:
		{
			const int i = SlotOf(e.cdevice.which);
			if (i < 0) return true;
			{
				std::lock_guard<std::mutex> l(s.use);
				SDL_GameControllerClose(s.pad[i]);
				s.pad[i] = NULL;
				s.instance[i] = -1;
			}
			// Everything it was holding is let go: a pad pulled with a
			// button down would otherwise hold that button for ever.
			p3d::InputManager::SetJoypadConnected((p3d::uint32)i, false, "");
			return true;
		}
		case SDL_CONTROLLERBUTTONDOWN:
		case SDL_CONTROLLERBUTTONUP:
		{
			const int i = SlotOf(e.cbutton.which);
			if (i < 0) return true;
			if (e.type == SDL_CONTROLLERBUTTONDOWN) pressed((p3d::uint32)i, (p3d::uint32)e.cbutton.button);
			else released((p3d::uint32)i, (p3d::uint32)e.cbutton.button);
			return true;
		}
		case SDL_CONTROLLERAXISMOTION:
		{
			const int i = SlotOf(e.caxis.which);
			if (i < 0) return true;
			// -32768..32767 to -1..1, and the sticks' vertical axes turned
			// over: SDL has DOWN as positive, and a 2D game's up is +y. A
			// stick pushed up reading +1 is one sign fewer to get wrong in
			// every controller script ever written.
			p3d::f32 v = e.caxis.value < 0 ? (p3d::f32)e.caxis.value / 32768.f : (p3d::f32)e.caxis.value / 32767.f;
			if (e.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY || e.caxis.axis == SDL_CONTROLLER_AXIS_RIGHTY) v = -v;
			moved((p3d::uint32)i, (p3d::uint32)e.caxis.axis, v);
			return true;
		}
		default:
			return false;
		}
	}

	// Once a frame: what each pad's motors were asked for. True where there is something to send
	inline bool AskRumble()
	{
		Slots &s = State();
		bool any = false;
		for (int i = 0; i < 8; i++)
		{
			if (s.pad[i] == NULL) continue;     // (opened and closed on this thread)
			const Uint32 low = (Uint32)(p3d::InputManager::GetJoypadRumble((p3d::uint32)i, false) * 65535.f), high = (Uint32)(p3d::InputManager::GetJoypadRumble((p3d::uint32)i, true) * 65535.f);
			s.asked[i] = low | (high << 16);
			if (s.asked[i] != 0 || s.sent[i] != 0) any = true;
		}
		return any;
	}
	// ... sent, on the thread the wheels' forces go out on: SDL's call waits for its own reading of the devices, tens of
	// milliseconds when it looks for new ones. A quarter of a second at a time, asked again before it runs out: a game that
	// stops or hangs does not leave a pad shaking. Not more than a hundred times a second, over Bluetooth it is a queue
	inline void SendRumble()
	{
		Slots &s = State();
		std::lock_guard<std::mutex> l(s.use);
		for (int i = 0; i < 8; i++)
		{
			if (s.pad[i] == NULL) continue;
			const Uint32 want = s.asked[i].load(), now = SDL_GetTicks();
			if (want == 0 && s.sent[i] == 0) continue;
			const Uint32 age = now - s.sentAt[i];
			if (want == s.sent[i] ? age < 120 : (age < 10 && want != 0)) continue;
			SDL_GameControllerRumble(s.pad[i], (Uint16)(want & 0xffff), (Uint16)(want >> 16), want ? 250 : 0);
			s.sent[i] = want; s.sentAt[i] = now;
		}
	}

}

//============================================================================
// Raw joysticks and force feedback: wheels, pedals, shifters, button boxes.
//
// A wheel base or a pedal set is not a GameController (SDL's layer knows
// gamepads), so above it was invisible. Here every joystick SDL sees is opened
// raw into one of eight slots, its axes/buttons/hats passed on as the device
// numbers them (InputManager::GetJoystick*), and where it has force feedback a
// constant-force effect is kept running whose level follows
// InputManager::GetJoystickForce - set by the game each frame, played in Pump().
//============================================================================
#ifdef __EMSCRIPTEN__
// A browser's own devices, read from its Gamepad API and not through SDL: SDL keeps a button's pressed or not and drops how
// far - a gamepad's triggers are such buttons, and no brake could be bound to one - and it knows no hats, which a browser
// gives as one axis with a value a direction. Laid out as the desktop has them: the axes, then a standard pad's two
// triggers as axes at rest at -1; a hat axis as a hat.
// (out: a device - there or not (2: a gamepad in the standard layout), axes, buttons, hats, 16 axes, 128 buttons, the hat's
// bits, whether it can be pushed: 150 floats. A wheel that the page talks to itself - player-wheel.js, pyrosHid: read from there)
EM_JS(int, PyrosWebPads, (float* out), {
	const list = navigator.getGamepads ? navigator.getGamepads() : [];
	const hatOf = (globalThis.pyrosHatAxis = globalThis.pyrosHatAxis || {});
	const hid = globalThis.pyrosHid;
	const slots = (globalThis.pyrosHidSlot = globalThis.pyrosHidSlot || [null, null, null, null, null, null, null, null]);
	const fromHid = function (at, w) {
		const axes = Math.min(16, w.axes.length);
		const buttons = Math.min(128, w.buttons.length);
		for (let a = 0; a < axes; a++) HEAPF32[at + 4 + a] = w.axes[a];
		for (let b = 0; b < buttons; b++) HEAPF32[at + 20 + b] = w.buttons[b];
		HEAPF32[at + 148] = w.hat; HEAPF32[at + 149] = w.driver ? 1 : 0;
		HEAPF32[at] = 1; HEAPF32[at + 1] = axes; HEAPF32[at + 2] = buttons; HEAPF32[at + 3] = w.hats;
	};
	slots.fill(null);
	let n = 0;
	for (let i = 0; i < 8; i++) {
		const at = (out >> 2) + i * 150;
		HEAPF32.fill(0, at, at + 150);
		slots[i] = null;
		const g = list[i];
		if (!g || !g.connected) continue;
		n++;
		const ids = /Vendor: *([0-9a-f]{4}).*Product: *([0-9a-f]{4})/i.exec(g.id) || /^([0-9a-f]{1,4})-([0-9a-f]{1,4})-/i.exec(g.id);
		const own = hid && ids && g.mapping !== 'standard' ? hid.read(parseInt(ids[1], 16), parseInt(ids[2], 16)) : null;
		if (own && !slots.includes(own)) { fromHid(at, own); slots[i] = own; continue; }
		const std = g.mapping === 'standard';
		const axes = Math.min(g.axes.length, std ? 14 : 16);
		// (the hat's axis: at rest it reads past 1 either way, which no other axis does - or, before it was ever touched and
		// on some wheels always, 0: then it is known by going from 0 to exactly one of a hat's directions, at once. Kept for
		// the next visit)
		const dirs = [-0.714286, -0.428571, -0.142857, 0.142857, 0.428571, 0.714286];
		if (!std && hatOf[g.id] === undefined) {
			const key = 'pyros.hat.' + g.id;
			try { const kept = localStorage.getItem(key); if (kept !== null && +kept < axes) hatOf[g.id] = +kept; } catch (e) {}
			const was = (globalThis.pyrosHatWas = globalThis.pyrosHatWas || {})[i] || [];
			// (up is -1, a pedal's end too: a hat's only where it went there from 0 at once, and at once back to exactly 0)
			const ups = (globalThis.pyrosHatUps = globalThis.pyrosHatUps || {})[i] = (globalThis.pyrosHatUps[i] || []);
			for (let a = 0; a < axes && hatOf[g.id] === undefined; a++) {
				const v = g.axes[a];
				const back = ups[a] && v === 0;
				ups[a] = v === -1 && (was[a] === 0 || !!ups[a]);
				if (back || Math.abs(v) > 1.05 || (was[a] === 0 && dirs.some((d) => Math.abs(v - d) < 0.0005))) {
					hatOf[g.id] = a;
					try { localStorage.setItem(key, a); } catch (e) {}
				}
			}
			globalThis.pyrosHatWas[i] = Array.from(g.axes);
		}
		const hat = std ? undefined : hatOf[g.id];
		for (let a = 0; a < axes; a++) HEAPF32[at + 4 + a] = a === hat ? 0 : Math.max(-1, Math.min(1, g.axes[a]));
		let count = axes;
		if (std) for (const b of [6, 7]) if (g.buttons[b]) HEAPF32[at + 4 + count++] = g.buttons[b].value * 2 - 1;
		const buttons = Math.min(g.buttons.length, 128);
		for (let b = 0; b < buttons; b++) HEAPF32[at + 20 + b] = g.buttons[b].pressed || g.buttons[b].value > 0.5 ? 1 : 0;
		if (hat !== undefined && Math.abs(g.axes[hat]) <= 1.05 && Math.abs((g.axes[hat] + 1) * 3.5 - Math.round((g.axes[hat] + 1) * 3.5)) < 0.1) {     // (0 is between two directions: none)
			const k = Math.round((g.axes[hat] + 1) * 3.5) % 8;      // (0 up, 1 up and right, 2 right ... 7 up and left)
			HEAPF32[at + 148] = [1, 3, 2, 6, 4, 12, 8, 9][k];
		}
		HEAPF32[at] = std ? 2 : 1; HEAPF32[at + 1] = count; HEAPF32[at + 2] = buttons; HEAPF32[at + 3] = hat !== undefined ? 1 : 0;
	}
	// (a wheel talked to that the Gamepad API does not show - it waits for a button's press: in the first place free)
	if (hid) for (const w of hid.ready()) {
		if (slots.includes(w)) continue;
		for (let i = 0; i < 8; i++) if (!slots[i] && !(list[i] && list[i].connected)) { slots[i] = w; fromHid((out >> 2) + i * 150, w); n++; break; }
	}
	return n;
});
EM_JS(void, PyrosWebForce, (int i, float level), {
	const w = globalThis.pyrosHidSlot && globalThis.pyrosHidSlot[i];
	if (w) globalThis.pyrosHid.force(w, level);
});
// (no backslash in here: the macro that carries this text away drops them)
// (its name without what the browser adds to it; and what it is, by its maker's and its own numbers)
EM_JS(char*, PyrosWebPadName, (int i, int id), {
	const own = globalThis.pyrosHidSlot && globalThis.pyrosHidSlot[i];
	const h = function (v) { return v.toString(16).padStart(4, '0'); };
	if (own) return stringToNewUTF8(id ? 'web-' + h(own.vendor) + '-' + h(own.product) : own.name);
	const g = navigator.getGamepads()[i];
	if (!g) return stringToNewUTF8('');
	const m = /Vendor: *([0-9a-f]{4}).*Product: *([0-9a-f]{4})/i.exec(g.id) || /^([0-9a-f]{1,4})-([0-9a-f]{1,4})-/i.exec(g.id);
	if (id) return stringToNewUTF8(m ? 'web-' + m[1] + '-' + m[2] : 'web-' + g.id);
	let name = g.id.replace(/ *[(](STANDARD GAMEPAD *)?(Vendor: .*)?[)]$/i, '').replace(/^[0-9a-f]{1,4}-[0-9a-f]{1,4}-/i, '').trim() || 'Gamepad';
	if (g.mapping === 'standard' && !/controller|gamepad|xbox|dualsense|dualshock/i.test(name)) name += ' gamepad';
	return stringToNewUTF8(name);
});
EM_JS(void, PyrosWebRumble, (float low, float high), {
	const now = performance.now();
	const s = (globalThis.pyrosRumble = globalThis.pyrosRumble || { on: false, at: 0 });
	const on = low > 0.01 || high > 0.01;
	if (!on && !s.on) return;
	if (on && now - s.at < 60) return;
	s.on = on; s.at = now;
	for (const g of navigator.getGamepads()) {
		const v = g && g.vibrationActuator;
		if (!v || !v.playEffect) continue;
		// (a tenth of a second and a little, asked for again before it is over: a page that stops leaves nothing shaking)
		const p = on ? v.playEffect('dual-rumble', { duration: 160, strongMagnitude: Math.min(1, low), weakMagnitude: Math.min(1, high) }) : (v.reset ? v.reset() : null);
		if (p && p.catch) p.catch(function () {});
	}
});
#endif

namespace PyrosJoystick {

	struct Device {
		SDL_Joystick* stick = NULL;
		SDL_JoystickID instance = -1;
		SDL_Haptic* haptic = NULL;
		int effect = -1;
		SDL_HapticEffect def;
		Sint16 sent = 0;
		Uint32 lastRun = 0;
		int settle = 30; Uint32 settleAt = 0;     // (its axes read again over the first three seconds: Pump)
	};
	// The forces go out on a thread of their own: a wheel's effect is changed over USB, and the call waits for it - most of
	// a millisecond of every frame on the game's thread. The game leaves the newest level here; the thread sends it.
	// (A device opened or closed: under `use`, so never while it is being sent to.) PYROS_FORCE_ON_FRAME: as it was
	struct State {
		Device dev[p3d::InputManager::MaxJoysticks];
		bool started = false;
		std::atomic<int> level[p3d::InputManager::MaxJoysticks];
		std::mutex use, wait; std::condition_variable wake;
		bool asked = false, stop = false;
		std::thread sender;
		State() { for (auto &l : level) l = 0; }
		~State() { { std::lock_guard<std::mutex> l(wait); stop = true; } wake.notify_one(); if (sender.joinable()) sender.join(); }
	};
	inline State &Get() { static State s; return s; }

	inline void Init()
	{
		State &s = Get();
		if (s.started) return;
		s.started = true;
		// (events while another window has the focus: a wheel is held while the
		// telemetry app or the menu bar is clicked)
		SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
		if (SDL_InitSubSystem(SDL_INIT_JOYSTICK) != 0) return;
		SDL_InitSubSystem(SDL_INIT_HAPTIC);   // without it: input, no force
		SDL_JoystickEventState(SDL_ENABLE);
	}

	// The sticks read on a thread of their own (Windows): SDL looks for devices again whenever Windows says that one may have
	// come or gone, inside the same call that reads them, and with a wheel plugged in that takes 45 to 60 ms - three times
	// in two seconds, each a frame of the game held. What it reads comes to the game as events, as before; a search then
	// holds up nothing but itself. Read a thousand times a second, so what a frame gets is never older than it was.
	// (The Mac's sticks must be read on the thread that opened them, and a page has one thread: there as before.)
	// PYROS_STICKS_ON_FRAME: as it was
	struct Reader {
		std::thread thread; std::atomic<bool> stop{ false };
		~Reader() { Stop(); }
		void Stop() { stop = true; if (thread.joinable()) thread.join(); stop = false; }
	};
	inline Reader &TheReader() { static Reader r; return r; }

	// Once a frame, before the events are taken: true where they were read here and now
	inline bool Read()
	{
#if defined(_WIN32) || defined(PYROS_STICKS_THREAD)
		static const bool here = SDL_getenv("PYROS_STICKS_ON_FRAME") != NULL;
		Reader &r = TheReader();
		if (!here && SDL_WasInit(SDL_INIT_JOYSTICK))
		{
			if (!r.thread.joinable() && !r.stop) r.thread = std::thread([&r]() {
#ifdef _WIN32
				const HRESULT com = CoInitializeEx(NULL, COINIT_MULTITHREADED);     // (what looks for the devices asks COM)
#endif
				while (!r.stop) { SDL_JoystickUpdate(); SDL_Delay(1); }
#ifdef _WIN32
				if (SUCCEEDED(com)) CoUninitialize();
#endif
			});
			return false;
		}
#endif
		SDL_JoystickUpdate();
		return true;
	}

	inline int SlotOf(const SDL_JoystickID id)
	{
		State &s = Get();
		for (int i = 0; i < (int)p3d::InputManager::MaxJoysticks; i++) if (s.dev[i].stick != NULL && s.dev[i].instance == id) return i;
		return -1;
	}

	inline void OpenForce(Device &d)
	{
		const char* jname = SDL_JoystickName(d.stick);
		const std::string who = std::string("[input] '") + (jname ? jname : "?") + "'";
		if (!SDL_JoystickIsHaptic(d.stick)) { echo(who + ": no force feedback (SDL: not a haptic device)"); return; }
		d.haptic = SDL_HapticOpenFromJoystick(d.stick);
		if (d.haptic == NULL) { echo(who + ": force feedback did not open: " + SDL_GetError()); return; }
		const unsigned int caps = SDL_HapticQuery(d.haptic);
		echo(who + ": force feedback opened, " + std::to_string(SDL_HapticNumAxes(d.haptic)) + " axes, effects 0x" + [](unsigned int c) { char b[16]; snprintf(b, sizeof(b), "%x", c); return std::string(b); }(caps)
			+ ((caps & SDL_HAPTIC_CONSTANT) ? " (constant force: yes)" : " (constant force: NO)"));
		if (!(caps & SDL_HAPTIC_CONSTANT)) { SDL_HapticClose(d.haptic); d.haptic = NULL; return; }
		// The game makes all of the force: no spring of the device's own pulling to centre.
		if (caps & SDL_HAPTIC_AUTOCENTER) SDL_HapticSetAutocenter(d.haptic, 0);
		if (caps & SDL_HAPTIC_GAIN) SDL_HapticSetGain(d.haptic, 100);
		SDL_memset(&d.def, 0, sizeof(d.def));
		d.def.type = SDL_HAPTIC_CONSTANT;
#ifdef SDL_HAPTIC_STEERING_AXIS
		d.def.constant.direction.type = SDL_HAPTIC_STEERING_AXIS;
#else
		d.def.constant.direction.type = SDL_HAPTIC_CARTESIAN;
#endif
		d.def.constant.direction.dir[0] = 1;
		d.def.constant.length = SDL_HAPTIC_INFINITY;
		d.def.constant.level = 0;
		d.effect = SDL_HapticNewEffect(d.haptic, &d.def);
#ifdef SDL_HAPTIC_STEERING_AXIS
		if (d.effect < 0)
		{
			// (older drivers: the plain first axis)
			d.def.constant.direction.type = SDL_HAPTIC_CARTESIAN;
			d.effect = SDL_HapticNewEffect(d.haptic, &d.def);
		}
#endif
		if (d.effect < 0) { echo(who + ": the constant force effect could not be made: " + SDL_GetError()); SDL_HapticClose(d.haptic); d.haptic = NULL; return; }
		if (SDL_HapticRunEffect(d.haptic, d.effect, 1) != 0) echo(who + ": the force effect did not start: " + SDL_GetError());
		else echo(who + ": force feedback running (constant force, " + (d.def.constant.direction.type == SDL_HAPTIC_CARTESIAN ? "cartesian x" : "steering axis") + ")");
		d.sent = 0;
		d.lastRun = SDL_GetTicks();
	}

	inline void Close(Device &d)
	{
		std::lock_guard<std::mutex> l(Get().use);
		if (d.haptic) { if (d.effect >= 0) SDL_HapticStopEffect(d.haptic, d.effect); SDL_HapticClose(d.haptic); }
		if (d.stick) SDL_JoystickClose(d.stick);
		d = Device();
	}

	// True when the event was a joystick's (and is used up).
	inline bool HandleEvent(const SDL_Event &e)
	{
		State &s = Get();
#ifdef __EMSCRIPTEN__
		// (read by WebPump, not from SDL)
		if (e.type >= SDL_JOYAXISMOTION && e.type <= SDL_JOYDEVICEREMOVED) return true;
#endif
		switch (e.type)
		{
		case SDL_JOYDEVICEADDED:
		{
			// `which` is a device INDEX here
			SDL_Joystick* j = SDL_JoystickOpen(e.jdevice.which);
			if (j == NULL) return true;
			const SDL_JoystickID id = SDL_JoystickInstanceID(j);
			if (SlotOf(id) >= 0) { SDL_JoystickClose(j); return true; }  // already open (SDL opens refcounted)
			for (int i = 0; i < (int)p3d::InputManager::MaxJoysticks; i++)
				if (s.dev[i].stick == NULL)
				{
					Device &d = s.dev[i];
					d.stick = j;
					d.instance = id;
					OpenForce(d);
					char guid[64];
					SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(j), guid, sizeof(guid));
					const char* name = SDL_JoystickName(j);
					echo(std::string("[input] joystick ") + std::to_string(i) + ": '" + (name ? name : "?") + "' " + std::to_string(SDL_JoystickNumAxes(j)) + " axes, "
						+ std::to_string(SDL_JoystickNumButtons(j)) + " buttons, " + std::to_string(SDL_JoystickNumHats(j)) + " hats, guid " + guid + (d.haptic ? ", force feedback" : ""));
					p3d::InputManager::SetJoystickConnected((p3d::uint32)i, true, name ? name : "Joystick", guid,
						(p3d::uint32)SDL_JoystickNumAxes(j), (p3d::uint32)SDL_JoystickNumButtons(j), (p3d::uint32)SDL_JoystickNumHats(j),
						d.haptic != NULL);
					// what the axes rest at now (a pedal at rest is not 0)
					for (int a = 0; a < SDL_JoystickNumAxes(j) && a < (int)p3d::InputManager::MaxJoystickAxes; a++)
					{
						const Sint16 v = SDL_JoystickGetAxis(j, a);
						p3d::InputManager::SetJoystickAxis((p3d::uint32)i, (p3d::uint32)a, v < 0 ? (p3d::f32)v / 32768.f : (p3d::f32)v / 32767.f);
					}
					return true;
				}
			SDL_JoystickClose(j);   // a ninth: no slot
			return true;
		}
		case SDL_JOYDEVICEREMOVED:
		{
			const int i = SlotOf(e.jdevice.which);
			if (i < 0) return true;
			Close(s.dev[i]);
			p3d::InputManager::SetJoystickConnected((p3d::uint32)i, false, "", "", 0, 0, 0, false);
			return true;
		}
		case SDL_JOYAXISMOTION:
		{
			const int i = SlotOf(e.jaxis.which);
			if (i >= 0) p3d::InputManager::SetJoystickAxis((p3d::uint32)i, e.jaxis.axis,
				e.jaxis.value < 0 ? (p3d::f32)e.jaxis.value / 32768.f : (p3d::f32)e.jaxis.value / 32767.f);
			return true;
		}
		case SDL_JOYBUTTONDOWN:
		case SDL_JOYBUTTONUP:
		{
			const int i = SlotOf(e.jbutton.which);
			if (i >= 0) p3d::InputManager::SetJoystickButton((p3d::uint32)i, e.jbutton.button, e.type == SDL_JOYBUTTONDOWN);
			return true;
		}
		case SDL_JOYHATMOTION:
		{
			const int i = SlotOf(e.jhat.which);
			if (i >= 0) p3d::InputManager::SetJoystickHat((p3d::uint32)i, e.jhat.hat, e.jhat.value);
			return true;
		}
		case SDL_JOYBALLMOTION:
			return true;
		default:
			return false;
		}
	}

	// each device's force sent, where it changed
	inline void Send()
	{
		State &s = Get();
		std::lock_guard<std::mutex> l(s.use);
		for (int i = 0; i < (int)p3d::InputManager::MaxJoysticks; i++)
		{
			Device &d = s.dev[i];
			if (d.haptic == NULL || d.effect < 0) continue;
			const Sint16 level = (Sint16)s.level[i].load();
			// (some DirectInput drivers drop a running effect - focus lost, the wheel's own software: start it again now and then)
			const Uint32 now = SDL_GetTicks();
			if (now - d.lastRun > 2000) { SDL_HapticRunEffect(d.haptic, d.effect, 1); d.lastRun = now; d.sent = (Sint16)(level + 1); }
			if (level == d.sent) continue;
			d.def.constant.level = level;
			if (SDL_HapticUpdateEffect(d.haptic, d.effect, &d.def) == 0) d.sent = level;
		}
	}

#ifdef __EMSCRIPTEN__
	// (what a window manager alone may tell the input)
	struct PadFeed : public p3d::InputManager { using p3d::InputManager::JoypadButtonPressed; using p3d::InputManager::JoypadButtonReleased; using p3d::InputManager::JoypadMove; };
	inline void WebPump()
	{
		static float now[8 * 150];
		static bool there[8] = {}, held[8][17] = {};
		static int told[8] = {};
		static float moved[8][6] = {};
		PyrosWebPads(now);
		float low = 0.f, high = 0.f;
		for (int i = 0; i < 8; i++)
		{
			const float* d = now + i * 150;
			const bool on = d[0] > 0.f;
			// (more known of it since it came - its hat, all its buttons, its force: the device told of again)
			const int now1 = on ? (int)d[1] + (int)d[2] * 32 + (int)d[3] * 8192 + (int)d[149] * 65536 : 0;
			if (on != there[i] || now1 != told[i])
			{
				there[i] = on; told[i] = now1;
				char* name = PyrosWebPadName(i, 0); char* id = PyrosWebPadName(i, 1);
				p3d::InputManager::SetJoystickConnected((p3d::uint32)i, on, on ? name : "", on ? id : "", (p3d::uint32)d[1], (p3d::uint32)d[2], (p3d::uint32)d[3], d[149] > 0.f);
				p3d::InputManager::SetJoypadConnected((p3d::uint32)i, d[0] > 1.5f, d[0] > 1.5f ? name : "");
				for (int k = 0; k < 17; k++) held[i][k] = false;
				for (int k = 0; k < 6; k++) moved[i][k] = 0.f;
				if (on) echo(std::string("[input] joystick ") + std::to_string(i) + ": '" + name + "' " + std::to_string((int)d[1]) + " axes, " + std::to_string((int)d[2]) + " buttons, " + std::to_string((int)d[3]) + " hats, " + id);
				free(name); free(id);
			}
			if (!on) continue;
			for (int a = 0; a < (int)d[1]; a++) p3d::InputManager::SetJoystickAxis((p3d::uint32)i, (p3d::uint32)a, d[4 + a]);
			for (int b = 0; b < (int)d[2]; b++) p3d::InputManager::SetJoystickButton((p3d::uint32)i, (p3d::uint32)b, d[20 + b] > 0.5f);
			// (and as a pad of the one layout - GamepadButton, GamepadAxis - a browser's standard one put into SDL's order)
			if (d[0] > 1.5f)
			{
				static const int button[17] = { 0, 1, 2, 3, 9, 10, -1, -1, 4, 6, 7, 8, 11, 12, 13, 14, 5 };
				for (int b = 0; b < 17 && b < (int)d[2]; b++)
				{
					const bool down = d[20 + b] > 0.5f;
					if (button[b] < 0 || down == held[i][b]) continue;
					held[i][b] = down;
					if (down) PadFeed::JoypadButtonPressed((p3d::uint32)i, (p3d::uint32)button[b]); else PadFeed::JoypadButtonReleased((p3d::uint32)i, (p3d::uint32)button[b]);
				}
				const int n = (int)d[1];
				const float axis[6] = { d[4], -d[5], d[6], -d[7], n >= 2 ? (d[4 + n - 2] + 1.f) * 0.5f : 0.f, n >= 1 ? (d[4 + n - 1] + 1.f) * 0.5f : 0.f };
				for (int a = 0; a < 6; a++) if (axis[a] != moved[i][a]) { moved[i][a] = axis[a]; PadFeed::JoypadMove((p3d::uint32)i, (p3d::uint32)a, axis[a]); }
			}
			if (d[3] > 0.f) p3d::InputManager::SetJoystickHat((p3d::uint32)i, 0, (p3d::uint32)d[148]);
			if (d[149] > 0.f) PyrosWebForce(i, p3d::InputManager::GetJoystickForce((p3d::uint32)i));
		}
		for (int i = 0; i < 8; i++) { low = std::max(low, p3d::InputManager::GetJoypadRumble((p3d::uint32)i, false)); high = std::max(high, p3d::InputManager::GetJoypadRumble((p3d::uint32)i, true)); }
		PyrosWebRumble(low, high);
	}
#endif

	// Once a frame, after the events: the force each device was asked for.
	inline void Pump()
	{
#ifdef __EMSCRIPTEN__
		WebPump();
		return;
#endif
		State &s = Get();
		// (where a new device's axes rest: SDL has it with the first report, a moment after the device is opened, and sends no
		// event for it - a trigger at rest read 0, half way down, until it was moved. Asked for again over its first seconds)
		for (int i = 0; i < (int)p3d::InputManager::MaxJoysticks; i++)
		{
			Device &d = s.dev[i];
			if (d.stick == NULL || d.settle == 0) continue;
			const Uint32 now = SDL_GetTicks();
			if (now - d.settleAt < 100) continue;
			d.settleAt = now; d.settle--;
			for (int a = 0; a < SDL_JoystickNumAxes(d.stick) && a < (int)p3d::InputManager::MaxJoystickAxes; a++)
			{
				const Sint16 v = SDL_JoystickGetAxis(d.stick, a);
				p3d::InputManager::SetJoystickAxis((p3d::uint32)i, (p3d::uint32)a, v < 0 ? (p3d::f32)v / 32768.f : (p3d::f32)v / 32767.f);
			}
		}
		bool any = false;
		for (int i = 0; i < (int)p3d::InputManager::MaxJoysticks; i++)
		{
			if (s.dev[i].haptic == NULL || s.dev[i].effect < 0) continue;     // (opened and closed on this thread)
			s.level[i] = (int)(p3d::InputManager::GetJoystickForce((p3d::uint32)i) * 32767.f); any = true;
		}
		any = PyrosGamepad::AskRumble() || any;
		if (!any) return;
		static const bool here = SDL_getenv("PYROS_FORCE_ON_FRAME") != NULL;
		if (here) { Send(); PyrosGamepad::SendRumble(); return; }
		if (!s.sender.joinable()) s.sender = std::thread([&s]() {
			std::unique_lock<std::mutex> l(s.wait);
			while (!s.stop)
			{
				s.wake.wait(l, [&s]() { return s.asked || s.stop; });
				if (s.stop) break;
				s.asked = false;
				l.unlock(); Send(); PyrosGamepad::SendRumble(); l.lock();
			}
		});
		{ std::lock_guard<std::mutex> l(s.wait); s.asked = true; }
		s.wake.notify_one();
	}

}

#endif /* PYROS_GAMEPADHOOK_H */
