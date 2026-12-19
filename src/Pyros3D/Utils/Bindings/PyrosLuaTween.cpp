//============================================================================
// Name        : PyrosLuaTween.cpp
// Description : tween - the scripts' side of Tweens.h (pTween underneath).
//============================================================================

#ifdef LUA_BINDINGS

#include <Pyros3D/Utils/Bindings/PyrosLuaBindings.h>
#include <Pyros3D/Utils/Tween/Tweens.h>
#include <Pyros3D/Utils/Tween/TweenComponent.h>
#include <Pyros3D/GameObjects/GameObject.h>
#include <Pyros3D/Rendering/Components/UI/UIImage.h>
#include <cmath>

namespace p3d {

	namespace {

		// The tweens one Lua state started: what tween.clear() stops and
		// tween.count() counts. Kept in the state itself, so that when the
		// state closes it stops them first - each holds the script's
		// functions, which must not outlive the state they belong to.
		struct LuaTweenSet {
			std::vector<ptween::Handle> handles;
			~LuaTweenSet() { StopAll(); }
			void StopAll()
			{
				std::vector<ptween::Handle> all;
				all.swap(handles);
				for (size_t i = 0; i < all.size(); i++) all[i].stop();
			}
			void Prune()
			{
				size_t n = 0;
				for (size_t i = 0; i < handles.size(); i++)
					if (handles[i].isActive()) handles[n++] = handles[i];
				handles.resize(n);
			}
			void Add(const ptween::Handle &h)
			{
				// (pruned now and then, not on every add)
				if (handles.size() >= 64 && (handles.size() & (handles.size() - 1)) == 0) Prune();
				handles.push_back(h);
			}
		};

		std::shared_ptr<LuaTweenSet> SetOf(sol::state_view lua)
		{
			sol::object o = lua["__p3d_tweens"];
			if (o.is<std::shared_ptr<LuaTweenSet> >()) return o.as<std::shared_ptr<LuaTweenSet> >();
			std::shared_ptr<LuaTweenSet> set = std::make_shared<LuaTweenSet>();
			lua["__p3d_tweens"] = set;
			return set;
		}

		void Report(const sol::protected_function_result &r)
		{
			if (r.valid()) return;
			sol::error err = r;
			echo(std::string("ERROR: tween - ") + err.what());
		}

		// What the last argument of every tween.* call can be: an ease's name,
		// or a table -
		//   { ease = "outBack" | function(t) | {x1, y1, x2, y2},
		//     delay = s, ["repeat"] = n (-1 forever), yoyo = true,
		//     game = true (game time: stops with pauseGame, follows
		//                  tween.setTimeScale; otherwise real time),
		//     done = function() ... end }
		struct Options {
			ptween::Ease ease;
			f32 delay;
			int repeat;
			bool yoyo;
			bool game;
			sol::protected_function done;
			bool hasDone;
			sol::table raw;
			Options() : ease(ptween::ease::outCubic), delay(0.f), repeat(0), yoyo(false), game(false), hasDone(false) {}
		};

		ptween::Ease EaseOf(const sol::object &e)
		{
			if (e.get_type() == sol::type::string) return Tweens::EaseByName(e.as<std::string>());
			if (e.get_type() == sol::type::function) {
				sol::protected_function fn = e.as<sol::protected_function>();
				return [fn](float t) -> float {
					sol::protected_function_result r = fn(t);
					if (!r.valid()) { Report(r); return t; }
					sol::optional<float> v = r.get<sol::optional<float> >();
					return v ? *v : t;
				};
			}
			if (e.get_type() == sol::type::table) {
				// a CSS-style cubic-bezier(x1, y1, x2, y2)
				sol::table t = e.as<sol::table>();
				return ptween::ease::CubicBezier(t.get_or(1, 0.25f), t.get_or(2, 0.1f), t.get_or(3, 0.25f), t.get_or(4, 1.f));
			}
			return ptween::ease::outCubic;
		}

		Options OptionsOf(const sol::object &o)
		{
			Options opts;
			if (o.get_type() == sol::type::string || o.get_type() == sol::type::function) {
				opts.ease = EaseOf(o);
			} else if (o.get_type() == sol::type::table) {
				sol::table t = o.as<sol::table>();
				opts.raw = t;
				sol::object e = t["ease"];
				if (e.valid() && e != sol::lua_nil) opts.ease = EaseOf(e);
				opts.delay = t.get_or("delay", 0.f);
				opts.repeat = t.get_or("repeat", 0);
				opts.yoyo = t.get_or("yoyo", false);
				opts.game = t.get_or("game", false);
				sol::object d = t["done"];
				if (d.get_type() == sol::type::function) { opts.done = d.as<sol::protected_function>(); opts.hasDone = true; }
			}
			return opts;
		}

		ptween::Engine &EngineOf(const Options &o) { return o.game ? Tweens::Game() : Tweens::UI(); }

		// Delay, repeats, ease and the done callback onto a builder, then
		// start it and keep the handle for tween.clear().
		template <class T>
		ptween::Handle Start(sol::state_view lua, ptween::TweenBuilder<T> b, const f32 seconds, const Options &o,
			std::shared_ptr<ptween::Handle> self)
		{
			b.duration(std::max(seconds, 0.f)).delay(o.delay).ease(o.ease);
			if (o.repeat != 0) b.repeat(o.repeat);
			if (o.yoyo) b.yoyo();
			if (o.hasDone) {
				sol::protected_function done = o.done;
				b.onComplete([done]() { Report(done()); });
			}
			ptween::Handle h = b.start();
			if (self) *self = h;
			SetOf(lua)->Add(h);
			return h;
		}

		// A step that fails stops its tween rather than fail every frame.
		std::function<void()> Failing(std::shared_ptr<ptween::Handle> self)
		{
			return [self]() { if (self) self->stop(); };
		}

		UIImage* ImageOf(GameObject* go)
		{
			if (!go) return NULL;
			const std::vector<std::shared_ptr<IComponent> > &cs = go->GetComponents();
			for (size_t i = 0; i < cs.size(); i++)
				if (cs[i] && cs[i]->GetComponentType() == ComponentType::UIImage) return static_cast<UIImage*>(cs[i].get());
			return NULL;
		}

		Vec3 Vec3Of(const sol::object &o)
		{
			if (o.is<Vec3>()) return o.as<Vec3>();
			if (o.get_type() == sol::type::table) {
				sol::table t = o.as<sol::table>();
				return Vec3(t.get_or("x", t.get_or(1, 0.f)), t.get_or("y", t.get_or(2, 0.f)), t.get_or("z", t.get_or(3, 0.f)));
			}
			return Vec3();
		}
	}

	void RegisterLuaTween(sol::state* lua)
	{
		lua->new_usertype<ptween::Handle>("Tween",
			sol::no_constructor,
			"stop", [](ptween::Handle &h) { h.stop(); },
			"cancel", [](ptween::Handle &h) { h.stop(); },
			"pause", [](ptween::Handle &h) { h.pause(); },
			"resume", [](ptween::Handle &h) { h.resume(); },
			"finish", [](ptween::Handle &h) { h.finish(); },
			"seek", [](ptween::Handle &h, f32 seconds) { h.seek(seconds); },
			"isActive", [](ptween::Handle &h) { return h.isActive(); },
			"isPaused", [](ptween::Handle &h) { return h.isPaused(); },
			"setTimeScale", [](ptween::Handle &h, f32 s) { h.setTimeScale(s); });

		// A Tween component authored in the editor (obj:getComponent("Tween")
		// gives the first): play it again, stop it, hear when it ends.
		//   local door = obj:getComponent("Tween")
		//   door.onComplete = function() sound:play() end
		//   door:play()
		lua->new_usertype<TweenComponent>("TweenComponent", sol::no_constructor,
			sol::base_classes, sol::bases<IComponent>(),
			"play", &TweenComponent::Play,
			"stop", &TweenComponent::Stop,
			"isPlaying", &TweenComponent::IsPlaying,
			"setTo", [](TweenComponent &c, f32 x, sol::optional<f32> y, sol::optional<f32> z, sol::optional<f32> w) {
				c.SetTo(Vec4(x, y.value_or(0.f), z.value_or(0.f), w.value_or(0.f))); },
			"setDuration", &TweenComponent::SetDuration,
			"setDelay", &TweenComponent::SetDelay,
			"setEase", &TweenComponent::SetEase,
			"setRepeat", &TweenComponent::SetRepeat,
			"setYoyo", &TweenComponent::SetYoyo,
			"setRelative", &TweenComponent::SetRelative,
			"onComplete", sol::property([](TweenComponent &c, sol::object fn) {
				if (fn.get_type() != sol::type::function) { c.SetOnComplete(std::function<void()>()); return; }
				sol::protected_function f = fn.as<sol::protected_function>();
				c.SetOnComplete([f]() { Report(f()); });
			}));

		sol::table t = lua->create_named_table("tween");

		// tween._value(seconds, step(k), opts): k goes 0 -> 1, eased. Everything
		// that is only numbers in Lua (tween.value, tween.to, tween.alpha) is
		// this, written in Lua below.
		t.set_function("_value", [](sol::this_state s, f32 seconds, sol::protected_function step, sol::object o) {
			sol::state_view lua(s);
			Options opts = OptionsOf(o);
			std::shared_ptr<ptween::Handle> self = std::make_shared<ptween::Handle>();
			std::function<void()> fail = Failing(self);
			ptween::TweenBuilder<f32> b = EngineOf(opts).tween<f32>([step, fail](const f32 &k) {
				sol::protected_function_result r = step(k);
				if (!r.valid()) { Report(r); fail(); }
			}).from(0.f).to(1.f);
			return Start(lua, b, seconds, opts, self);
		});

		// An object's position in x and y (its z as it is at the time), its
		// scale in x and y, its rotation about z; read when the tween starts.
		t.set_function("_move", [](sol::this_state s, GameObject* go, f32 x, f32 y, f32 seconds, sol::object o) {
			Options opts = OptionsOf(o);
			std::weak_ptr<const void> life = Tweens::LifetimeOf(go);
			ptween::TweenBuilder<Vec2> b = EngineOf(opts).tween<Vec2>(
				[go]() { return Vec2(go->GetPosition().x, go->GetPosition().y); },
				[go](const Vec2 &v) { go->SetPosition(Vec3(v.x, v.y, go->GetPosition().z)); })
				.to(Vec2(x, y)).owner(life);
			return Start(sol::state_view(s), b, seconds, opts, NULL);
		});
		t.set_function("_scale", [](sol::this_state s, GameObject* go, f32 to, f32 seconds, sol::object o) {
			Options opts = OptionsOf(o);
			ptween::TweenBuilder<Vec2> b = EngineOf(opts).tween<Vec2>(
				[go]() { return Vec2(go->GetScale().x, go->GetScale().y); },
				[go](const Vec2 &v) { go->SetScale(Vec3(v.x, v.y, go->GetScale().z)); })
				.to(Vec2(to, to)).owner(Tweens::LifetimeOf(go));
			return Start(sol::state_view(s), b, seconds, opts, NULL);
		});
		t.set_function("_rotate", [](sol::this_state s, GameObject* go, f32 to, f32 seconds, sol::object o) {
			Options opts = OptionsOf(o);
			ptween::TweenBuilder<f32> b = EngineOf(opts).tween<f32>(
				[go]() { return go->GetRotation().z; },
				[go](const f32 &z) { const Vec3 r = go->GetRotation(); go->SetRotation(Vec3(r.x, r.y, z)); })
				.to(to).owner(Tweens::LifetimeOf(go));
			return Start(sol::state_view(s), b, seconds, opts, NULL);
		});
		// A UI element's tint (ui.getTint / ui.setTint), all four channels.
		t.set_function("_tint", [](sol::this_state s, GameObject* go, f32 r, f32 g, f32 bl, f32 a, f32 seconds, sol::object o) {
			Options opts = OptionsOf(o);
			ptween::TweenBuilder<Vec4> b = Tweens::Tint(ImageOf(go), EngineOf(opts)).to(Vec4(r, g, bl, a));
			return Start(sol::state_view(s), b, seconds, opts, NULL);
		});

		// tween.move3(go, Vec3, seconds, opts) / tween.scale3: all three axes.
		t.set_function("move3", [](sol::this_state s, GameObject* go, sol::object to, f32 seconds, sol::object o) {
			Options opts = OptionsOf(o);
			return Start(sol::state_view(s), Tweens::Position(go, EngineOf(opts)).to(Vec3Of(to)), seconds, opts, NULL);
		});
		t.set_function("scale3", [](sol::this_state s, GameObject* go, sol::object to, f32 seconds, sol::object o) {
			Options opts = OptionsOf(o);
			return Start(sol::state_view(s), Tweens::Scale(go, EngineOf(opts)).to(Vec3Of(to)), seconds, opts, NULL);
		});
		// tween.by(go, Vec3, seconds, opts): moves it that far from wherever it
		// is when the tween starts.
		t.set_function("by", [](sol::this_state s, GameObject* go, sol::object delta, f32 seconds, sol::object o) {
			Options opts = OptionsOf(o);
			return Start(sol::state_view(s), Tweens::Position(go, EngineOf(opts)).by(Vec3Of(delta)), seconds, opts, NULL);
		});

		// tween.path(go, { p1, p2, ... }, seconds, opts): through every point
		// on a smooth curve, from where the object is now. Points are Vec3 or
		// {x, y, z}. opts.curve = false: straight lines instead. opts.orient =
		// true: turns it (about z) to face the way it goes - a 2D sprite.
		t.set_function("path", [](sol::this_state s, GameObject* go, sol::table points, f32 seconds, sol::object o) {
			Options opts = OptionsOf(o);
			std::vector<Vec3> pts;
			if (go) pts.push_back(go->GetPosition());
			for (size_t i = 1; i <= points.size(); i++) pts.push_back(Vec3Of(points[i]));
			const bool curve = opts.raw.valid() ? opts.raw.get_or("curve", true) : true;
			const bool orient = opts.raw.valid() ? opts.raw.get_or("orient", false) : false;
			ptween::Path<Vec3> path;
			if (curve && pts.size() > 2) path = ptween::Path<Vec3>::through(pts);
			else if (!pts.empty()) {
				path.moveTo(pts[0]);
				for (size_t i = 1; i < pts.size(); i++) path.lineTo(pts[i]);
			}
			ptween::TweenBuilder<Vec3> b = Tweens::Position(go, EngineOf(opts)).along(path);
			if (orient && go) {
				std::shared_ptr<f32> heading = std::make_shared<f32>(go->GetRotation().z);
				b.orient(*heading).onUpdate([go, heading]() {
					const Vec3 r = go->GetRotation();
					go->SetRotation(Vec3(r.x, r.y, *heading));
				});
			}
			return Start(sol::state_view(s), b, seconds, opts, NULL);
		});

		// tween.track(go, target, seconds, opts): homes in on another object,
		// arriving on it at the end however it moves meanwhile. Both are
		// taken as local positions (put them under the same parent). When
		// the target is destroyed first, opts.lost() is called once and the
		// tween flies on to where it last was (call :stop() in it to stop).
		t.set_function("track", [](sol::this_state s, GameObject* go, GameObject* target, f32 seconds, sol::object o) {
			Options opts = OptionsOf(o);
			ptween::TweenBuilder<Vec3> b = Tweens::Position(go, EngineOf(opts));
			if (target) b.track(target->GetPosition(), Tweens::LifetimeOf(target));
			if (opts.raw.valid()) {
				sol::object lost = opts.raw["lost"];
				if (lost.get_type() == sol::type::function) {
					sol::protected_function fn = lost.as<sol::protected_function>();
					b.onTargetLost([fn]() { Report(fn()); });
				}
			}
			return Start(sol::state_view(s), b, seconds, opts, NULL);
		});

		t.set_function("cancel", [](sol::object h) {
			if (h.is<ptween::Handle>()) h.as<ptween::Handle&>().stop();
		});
		t.set_function("clear", [](sol::this_state s) { SetOf(sol::state_view(s))->StopAll(); });
		t.set_function("count", [](sol::this_state s) {
			std::shared_ptr<LuaTweenSet> set = SetOf(sol::state_view(s));
			set->Prune();
			return (int)set->handles.size();
		});
		// Game time (tweens made with game = true): 1 normal, 0.25 slow motion.
		t.set_function("setTimeScale", [](f32 scale) { Tweens::SetTimeScale(scale); });
		t.set_function("getTimeScale", []() { return Tweens::GetTimeScale(); });
		t.set_function("easeNames", []() {
			return sol::as_table(Tweens::EaseNames());
		});

		// tween.ease.<name>(t): every curve, by its pTween name and by the
		// short names scripts have always used.
		{
			sol::table e = lua->create_table();
			const std::vector<std::string> &names = Tweens::EaseNames();
			std::vector<std::string> all(names);
			const char* shortNames[] = {"in", "out", "inout", "back", "bounce", "elastic"};
			for (size_t i = 0; i < sizeof(shortNames) / sizeof(shortNames[0]); i++) all.push_back(shortNames[i]);
			for (size_t i = 0; i < all.size(); i++) {
				ptween::Ease fn = Tweens::EaseByName(all[i]);
				e.set_function(all[i], [fn](f32 x) { return fn(x); });
			}
			t["ease"] = e;
		}

		// The calls scripts have always made, as they were. The last
		// argument may now be an options table (above) in place of the ease.
		lua->script(R"LUA(
-- (the function that ends a call may be given in place of the ease's name)
local function opts(name, done)
	if type(name) == "function" and done == nil then name, done = nil, name end
	local o
	if type(name) == "table" then
		o = {}
		for k, v in pairs(name) do o[k] = v end
	else
		o = { ease = name }
	end
	if done ~= nil then o.done = done end
	if o.ease == nil then o.ease = "out" end
	return o
end
function tween.value(from, to, seconds, name, fn, done)
	if type(name) == "function" then name, fn, done = nil, name, fn end
	return tween._value(seconds or 0, function(k) fn(from + (to - from) * k) end, opts(name, done))
end
function tween.to(target, seconds, goal, name, done)
	local from = nil
	return tween._value(seconds or 0, function(k)
		if from == nil then
			from = {}
			for key in pairs(goal) do from[key] = target[key] or 0 end
		end
		for key, v in pairs(goal) do target[key] = from[key] + (v - from[key]) * k end
	end, opts(name, done))
end
function tween.move(go, x, y, seconds, name, done) return tween._move(go, x, y, seconds or 0, opts(name, done)) end
function tween.scale(go, to, seconds, name, done) return tween._scale(go, to, seconds or 0, opts(name, done)) end
function tween.rotate(go, to, seconds, name, done) return tween._rotate(go, to, seconds or 0, opts(name, done)) end
function tween.alpha(thing, to, seconds, name, done)
	local from = nil
	return tween._value(seconds or 0, function(k)
		if from == nil then from = thing.getColor and thing:getColor().w or 1 end
		thing:setAlpha(from + (to - from) * k)
	end, opts(name, done))
end
function tween.tint(element, r, g, b, a, seconds, name, done)
	return tween._tint(element, r, g, b, a, seconds or 0, opts(name, done))
end
function tween.after(seconds, fn)
	return tween._value(seconds or 0, function() end, { ease = "linear", done = fn })
end
)LUA");
	}

}

#endif
