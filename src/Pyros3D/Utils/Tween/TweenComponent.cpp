//============================================================================
// Name        : TweenComponent.cpp
// Description : A tween authored in the editor.
//============================================================================

#include <Pyros3D/Utils/Tween/TweenComponent.h>
#include <Pyros3D/GameObjects/GameObject.h>
#include <Pyros3D/Rendering/Components/UI/UIRect.h>
#include <Pyros3D/Rendering/Components/UI/UIImage.h>
#include <Pyros3D/Rendering/Components/UI/UIText.h>

namespace p3d {

	namespace {
		const char* kNames[TweenComponent::PropertyCount] = {
			"position", "rotation", "scale", "uiOffset", "uiSize", "uiTint", "textColor"
		};

		template <class T>
		T* Find(GameObject* go, const uint32 type)
		{
			if (!go) return NULL;
			const std::vector<std::shared_ptr<IComponent> > &cs = go->GetComponents();
			for (size_t i = 0; i < cs.size(); i++)
				if (cs[i] && cs[i]->GetComponentType() == type) return static_cast<T*>(cs[i].get());
			return NULL;
		}
	}

	const char* TweenComponent::PropertyName(const uint32 p) { return p < PropertyCount ? kNames[p] : kNames[0]; }

	uint32 TweenComponent::PropertyFromName(const std::string &name)
	{
		for (uint32 i = 0; i < PropertyCount; i++) if (name == kNames[i]) return i;
		return Position;
	}

	uint32 TweenComponent::PropertyComponents(const uint32 p)
	{
		switch (p) {
			case UIOffset: case UISize: return 2;
			case UITint: case TextColor: return 4;
			default: return 3;
		}
	}

	TweenComponent::TweenComponent()
		: property(Position), to(0.f, 1.f, 0.f, 0.f), relative(true), yoyo(false), playOnStart(true),
		  realTime(false), running(false), started(false), duration(1.f), delay(0.f), repeat(0), ease("inOutSine")
	{
	}

	TweenComponent::~TweenComponent()
	{
		Stop();
	}

	void TweenComponent::SetRunning(const bool r)
	{
		running = r;
		started = false;
		if (!r) Stop();
		else WakeOwner();
	}

	void TweenComponent::Update(const f64)
	{
		if (running && playOnStart && !started) {
			started = true;
			Play();
		}
	}

	namespace {
		// The common part: timing, ease, repeats, the done callback, and that
		// it stops with the component as well as with its object.
		template <class T>
		ptween::Handle Finish(ptween::TweenBuilder<T> b, const T &to, const bool relative, const f32 duration, const f32 delay,
			const std::string &ease, const int32 repeat, const bool yoyo, const ptween::Lifetime &life, std::function<void()> done)
		{
			if (relative) b.by(to); else b.to(to);
			b.duration(duration).delay(delay).ease(Tweens::EaseByName(ease)).owner(life);
			if (repeat != 0) b.repeat(repeat);
			if (yoyo) b.yoyo();
			if (done) b.onComplete(done);
			return b.start();
		}
	}

	void TweenComponent::Play()
	{
		Stop();
		GameObject* go = GetOwner();
		if (!go) return;
		ptween::Engine &engine = realTime ? Tweens::UI() : Tweens::Game();
		// Looked up when it ends, so a script can set it after the tween has
		// started (a playOnStart tween starts before any script runs). Safe:
		// the tween is bound to this component's lifetime. (Copied before the
		// call: the callback may replace itself.)
		std::function<void()> done = [this]() {
			if (!onComplete) return;
			std::function<void()> fn = onComplete;
			fn();
		};
		const Vec3 v3(to.x, to.y, to.z);
		const Vec2 v2(to.x, to.y);
		switch (property) {
			case Position: handle = Finish(Tweens::Position(go, engine), v3, relative, duration, delay, ease, repeat, yoyo, lifetime, done); break;
			case Rotation: handle = Finish(Tweens::Rotation(go, engine), v3, relative, duration, delay, ease, repeat, yoyo, lifetime, done); break;
			case Scale: handle = Finish(Tweens::Scale(go, engine), v3, relative, duration, delay, ease, repeat, yoyo, lifetime, done); break;
			case UIOffset: handle = Finish(Tweens::Offset(Find<UIRect>(go, ComponentType::UIRect), engine), v2, relative, duration, delay, ease, repeat, yoyo, lifetime, done); break;
			case UISize: handle = Finish(Tweens::Size(Find<UIRect>(go, ComponentType::UIRect), engine), v2, relative, duration, delay, ease, repeat, yoyo, lifetime, done); break;
			case UITint: handle = Finish(Tweens::Tint(Find<UIImage>(go, ComponentType::UIImage), engine), to, relative, duration, delay, ease, repeat, yoyo, lifetime, done); break;
			case TextColor: handle = Finish(Tweens::Color(Find<UIText>(go, ComponentType::UIText), engine), to, relative, duration, delay, ease, repeat, yoyo, lifetime, done); break;
			default: break;
		}
	}

	void TweenComponent::Stop()
	{
		handle.stop();
		lifetime.reset();
	}

}
