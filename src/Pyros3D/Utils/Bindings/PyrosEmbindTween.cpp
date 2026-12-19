//============================================================================
// Name        : PyrosEmbindTween.cpp
// Description : Embind tweens - the JS side of Tweens.h, as PyrosLuaTween.cpp
//               is the Lua side. Same names, same options:
//
//   Module.tweenMove(go, new Module.Vec3(0, 2, 0), 0.5, { ease: "outBack" });
//   Module.tweenValue(0, 1, 0.3, { ease: "inOutSine", game: true }, v => ...);
//   const h = Module.tweenTrack(missile, enemy, 1.2, { lost: () => h.stop() });
//
// Options: ease (a name, a function t => t, or [x1, y1, x2, y2]), delay,
// repeat (-1 forever), yoyo, game (game time rather than real time), done,
// and lost (tweenTrack), curve and orient (tweenPath).
//
// A page that runs its own frame loop calls Module.tweenUpdate(seconds,
// paused) once a frame, after it updates the scene.
//============================================================================

#if defined(__EMSCRIPTEN__) || defined(EMSCRIPTEN)

#include <emscripten/bind.h>

#include <Pyros3D/Utils/Tween/Tweens.h>
#include <Pyros3D/GameObjects/GameObject.h>
#include <Pyros3D/Rendering/Components/UI/UIImage.h>

using namespace emscripten;
using namespace p3d;
using namespace p3d::Math;

namespace p3d {
	void PyrosEmbindTweenForceLink() {}
}

namespace {

	struct Options {
		ptween::Ease ease;
		f32 delay;
		int repeat;
		bool yoyo;
		bool game;
		val done;
		val raw;
		Options() : ease(ptween::ease::outCubic), delay(0.f), repeat(0), yoyo(false), game(false), done(val::undefined()), raw(val::undefined()) {}
	};

	bool Has(const val &o, const char* key)
	{
		if (o.isUndefined() || o.isNull()) return false;
		const val v = o[key];
		return !v.isUndefined() && !v.isNull();
	}

	ptween::Ease EaseOf(const val &e)
	{
		const std::string type = e.typeOf().as<std::string>();
		if (type == "string") return Tweens::EaseByName(e.as<std::string>());
		if (type == "function") return [e](float t) -> float { return e(t).as<float>(); };
		if (type == "object" && e.isArray() && e["length"].as<int>() == 4)
			return ptween::ease::CubicBezier(e[0].as<float>(), e[1].as<float>(), e[2].as<float>(), e[3].as<float>());
		return ptween::ease::outCubic;
	}

	Options OptionsOf(const val &o)
	{
		Options opts;
		if (o.isUndefined() || o.isNull()) return opts;
		if (o.typeOf().as<std::string>() == "string") { opts.ease = EaseOf(o); return opts; }
		opts.raw = o;
		if (Has(o, "ease")) opts.ease = EaseOf(o["ease"]);
		if (Has(o, "delay")) opts.delay = o["delay"].as<float>();
		if (Has(o, "repeat")) opts.repeat = o["repeat"].as<int>();
		if (Has(o, "yoyo")) opts.yoyo = o["yoyo"].as<bool>();
		if (Has(o, "game")) opts.game = o["game"].as<bool>();
		if (Has(o, "done")) opts.done = o["done"];
		return opts;
	}

	ptween::Engine &EngineOf(const Options &o) { return o.game ? Tweens::Game() : Tweens::UI(); }

	template <class T>
	ptween::Handle Start(ptween::TweenBuilder<T> b, const f32 seconds, const Options &o)
	{
		b.duration(seconds > 0.f ? seconds : 0.f).delay(o.delay).ease(o.ease);
		if (o.repeat != 0) b.repeat(o.repeat);
		if (o.yoyo) b.yoyo();
		if (!o.done.isUndefined()) {
			val done = o.done;
			b.onComplete([done]() { done(); });
		}
		return b.start();
	}

	ptween::Handle TweenValue(f32 from, f32 to, f32 seconds, val o, val fn)
	{
		Options opts = OptionsOf(o);
		return Start(EngineOf(opts).tween<f32>([fn](const f32 &v) { fn(v); }).from(from).to(to), seconds, opts);
	}
	ptween::Handle TweenMove(GameObject* go, Vec3 to, f32 seconds, val o)
	{
		Options opts = OptionsOf(o);
		return Start(Tweens::Position(go, EngineOf(opts)).to(to), seconds, opts);
	}
	ptween::Handle TweenBy(GameObject* go, Vec3 delta, f32 seconds, val o)
	{
		Options opts = OptionsOf(o);
		return Start(Tweens::Position(go, EngineOf(opts)).by(delta), seconds, opts);
	}
	ptween::Handle TweenScale(GameObject* go, Vec3 to, f32 seconds, val o)
	{
		Options opts = OptionsOf(o);
		return Start(Tweens::Scale(go, EngineOf(opts)).to(to), seconds, opts);
	}
	ptween::Handle TweenRotation(GameObject* go, Vec3 to, f32 seconds, val o)
	{
		Options opts = OptionsOf(o);
		return Start(Tweens::Rotation(go, EngineOf(opts)).to(to), seconds, opts);
	}
	ptween::Handle TweenTint(GameObject* go, Vec4 to, f32 seconds, val o)
	{
		Options opts = OptionsOf(o);
		UIImage* image = NULL;
		if (go) {
			const std::vector<std::shared_ptr<IComponent> > &cs = go->GetComponents();
			for (size_t i = 0; i < cs.size() && !image; i++)
				if (cs[i] && cs[i]->GetComponentType() == ComponentType::UIImage) image = static_cast<UIImage*>(cs[i].get());
		}
		return Start(Tweens::Tint(image, EngineOf(opts)).to(to), seconds, opts);
	}
	ptween::Handle TweenPath(GameObject* go, val points, f32 seconds, val o)
	{
		Options opts = OptionsOf(o);
		std::vector<Vec3> pts;
		if (go) pts.push_back(go->GetPosition());
		const int n = points["length"].as<int>();
		for (int i = 0; i < n; i++) pts.push_back(points[i].as<Vec3>());
		const bool curve = Has(opts.raw, "curve") ? opts.raw["curve"].as<bool>() : true;
		ptween::Path<Vec3> path;
		if (curve && pts.size() > 2) path = ptween::Path<Vec3>::through(pts);
		else if (!pts.empty()) {
			path.moveTo(pts[0]);
			for (size_t i = 1; i < pts.size(); i++) path.lineTo(pts[i]);
		}
		ptween::TweenBuilder<Vec3> b = Tweens::Position(go, EngineOf(opts)).along(path);
		if (go && Has(opts.raw, "orient") && opts.raw["orient"].as<bool>()) {
			std::shared_ptr<f32> heading = std::make_shared<f32>(go->GetRotation().z);
			b.orient(*heading).onUpdate([go, heading]() {
				const Vec3 r = go->GetRotation();
				go->SetRotation(Vec3(r.x, r.y, *heading));
			});
		}
		return Start(b, seconds, opts);
	}
	ptween::Handle TweenTrack(GameObject* go, GameObject* target, f32 seconds, val o)
	{
		Options opts = OptionsOf(o);
		ptween::TweenBuilder<Vec3> b = Tweens::Position(go, EngineOf(opts));
		if (target) b.track(target->GetPosition(), Tweens::LifetimeOf(target));
		if (Has(opts.raw, "lost")) {
			val lost = opts.raw["lost"];
			b.onTargetLost([lost]() { lost(); });
		}
		return Start(b, seconds, opts);
	}

	void TweenUpdate(f64 now, bool paused) { Tweens::Update(now, paused); }
	f32 TweenEase(const std::string &name, f32 t) { return Tweens::EaseByName(name)(t); }
	val TweenEaseNames()
	{
		val out = val::array();
		const std::vector<std::string> &names = Tweens::EaseNames();
		for (size_t i = 0; i < names.size(); i++) out.call<void>("push", names[i]);
		return out;
	}

	void Handle_Stop(ptween::Handle &h) { h.stop(); }
	void Handle_Pause(ptween::Handle &h) { h.pause(); }
	void Handle_Resume(ptween::Handle &h) { h.resume(); }
	void Handle_Finish(ptween::Handle &h) { h.finish(); }
	void Handle_Seek(ptween::Handle &h, f32 s) { h.seek(s); }
	bool Handle_IsActive(const ptween::Handle &h) { return h.isActive(); }
	bool Handle_IsPaused(const ptween::Handle &h) { return h.isPaused(); }
	void Handle_SetTimeScale(ptween::Handle &h, f32 s) { h.setTimeScale(s); }

} // namespace

EMSCRIPTEN_BINDINGS(pyros3d_tween)
{
	class_<ptween::Handle>("Tween")
		.function("stop", &Handle_Stop)
		.function("pause", &Handle_Pause)
		.function("resume", &Handle_Resume)
		.function("finish", &Handle_Finish)
		.function("seek", &Handle_Seek)
		.function("isActive", &Handle_IsActive)
		.function("isPaused", &Handle_IsPaused)
		.function("setTimeScale", &Handle_SetTimeScale);

	emscripten::function("tweenValue", &TweenValue);
	emscripten::function("tweenMove", &TweenMove, allow_raw_pointers());
	emscripten::function("tweenBy", &TweenBy, allow_raw_pointers());
	emscripten::function("tweenScale", &TweenScale, allow_raw_pointers());
	emscripten::function("tweenRotation", &TweenRotation, allow_raw_pointers());
	emscripten::function("tweenTint", &TweenTint, allow_raw_pointers());
	emscripten::function("tweenPath", &TweenPath, allow_raw_pointers());
	emscripten::function("tweenTrack", &TweenTrack, allow_raw_pointers());
	emscripten::function("tweenUpdate", &TweenUpdate);
	emscripten::function("tweenClear", &Tweens::Clear);
	emscripten::function("tweenSetTimeScale", &Tweens::SetTimeScale);
	emscripten::function("tweenGetTimeScale", &Tweens::GetTimeScale);
	emscripten::function("tweenEase", &TweenEase);
	emscripten::function("tweenEaseNames", &TweenEaseNames);
}

#endif
