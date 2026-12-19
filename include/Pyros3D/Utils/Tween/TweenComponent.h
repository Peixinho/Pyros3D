//============================================================================
// Name        : TweenComponent.h
// Description : A tween authored in the editor: one property of its object
//               eased to a value when the game starts (or when told to).
//============================================================================

#ifndef TWEENCOMPONENT_H
#define	TWEENCOMPONENT_H

#include <Pyros3D/Components/IComponent.h>
#include <Pyros3D/Utils/Tween/Tweens.h>
#include <functional>
#include <string>

namespace p3d {

	// A door that swings open, a pickup that bobs, a title that fades in: set
	// what it eases, to what, how long and how, and it plays with the game.
	// An object may have several (one bobs it while another spins it).
	//
	// `to` holds as many numbers as the property has: x, y, z for the
	// transform (rotation in radians, as GameObject::SetRotation takes it),
	// x, y for a UI rect's offset or size, r, g, b, a for a tint or a text's
	// colour. Relative: `to` is added to the value it has when it starts.
	//
	// Runs on game time (stops with the game's pause) unless realTime is
	// set, for menus that must move on the pause screen. Runs once the game
	// does - in the editor's Play, not while the scene is being authored.
	class PYROS3D_API TweenComponent : public IComponent {
	public:

		enum Property {
			Position = 0,
			Rotation,
			Scale,
			UIOffset,    // UIRect offsetMin: the position when its anchors are pinned
			UISize,      // UIRect offsetMax: the size when pinned
			UITint,      // UIImage tint
			TextColor,   // UIText colour
			PropertyCount
		};
		// "position", "rotation", "scale", "uiOffset", "uiSize", "uiTint", "textColor"
		static const char* PropertyName(const uint32 p);
		static uint32 PropertyFromName(const std::string &name);
		// How many of `to`'s numbers the property uses (3, 2 or 4).
		static uint32 PropertyComponents(const uint32 p);

		TweenComponent();
		virtual ~TweenComponent();

		virtual void Register(SceneGraph*) {}
		virtual void Init() {}
		virtual void Update(const f64 time = 0);
		virtual void Destroy() { Stop(); }
		virtual void Unregister(SceneGraph*) { Stop(); }
		virtual uint32 GetComponentType() const { return ComponentType::Tween; }
		virtual bool NeedsUpdate() const { return running && playOnStart && !started; }

		// From where the property is now. Plays again from the start when
		// called while playing.
		void Play();
		void Stop();
		bool IsPlaying() const { return handle.isActive(); }
		// Called when it ends (not when stopped, nor while it repeats forever).
		void SetOnComplete(std::function<void()> fn) { onComplete = fn; }

		// The game started (true) or stopped (false): playOnStart tweens play
		// on the next update.
		void SetRunning(const bool r);
		bool IsRunning() const { return running; }

		// --- What it does ---
		void SetProperty(const uint32 p) { property = p < PropertyCount ? p : (uint32)Position; }
		uint32 GetProperty() const { return property; }
		void SetTo(const Vec4 &v) { to = v; }
		const Vec4 &GetTo() const { return to; }
		void SetRelative(const bool r) { relative = r; }
		bool GetRelative() const { return relative; }
		void SetDuration(const f32 s) { duration = s > 0.f ? s : 0.f; }
		f32 GetDuration() const { return duration; }
		void SetDelay(const f32 s) { delay = s > 0.f ? s : 0.f; }
		f32 GetDelay() const { return delay; }
		// A name from Tweens::EaseNames() (or the short ones scripts use).
		void SetEase(const std::string &name) { ease = name; }
		const std::string &GetEase() const { return ease; }
		// Times it plays again after the first: 0 once, -1 forever.
		void SetRepeat(const int32 n) { repeat = n < -1 ? -1 : n; }
		int32 GetRepeat() const { return repeat; }
		// Every other repeat backwards: there and back.
		void SetYoyo(const bool y) { yoyo = y; }
		bool GetYoyo() const { return yoyo; }
		void SetPlayOnStart(const bool p) { playOnStart = p; }
		bool GetPlayOnStart() const { return playOnStart; }
		void SetRealTime(const bool r) { realTime = r; }
		bool GetRealTime() const { return realTime; }

	private:
		uint32 property;
		Vec4 to;
		bool relative, yoyo, playOnStart, realTime, running, started;
		f32 duration, delay;
		int32 repeat;
		std::string ease;
		ptween::Handle handle;
		ptween::Lifetime lifetime;     // (its tweens stop with the component, not only with the object)
		std::function<void()> onComplete;
	};

}

#endif	/* TWEENCOMPONENT_H */
