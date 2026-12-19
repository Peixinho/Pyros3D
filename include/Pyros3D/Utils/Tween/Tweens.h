//============================================================================
// Name        : Tweens.h
// Description : The engine's tweens: values eased from one end to another
//               over a time, a frame at a time (pTween underneath).
//============================================================================

#ifndef TWEENS_H
#define	TWEENS_H

#include <Pyros3D/Ext/ptween/ptween.hpp>
#include <Pyros3D/Core/Math/Math.h>
#include <Pyros3D/Other/Export.h>
#include <memory>
#include <string>
#include <vector>

// Rotations slerp: a component-wise blend of two quaternions is not a
// rotation half way between them.
template <> struct ptween::Interpolate<p3d::Math::Quaternion> {
	static p3d::Math::Quaternion lerp(const p3d::Math::Quaternion &a, const p3d::Math::Quaternion &b, float e)
	{
		return a.Slerp(b, e);
	}
};

namespace p3d {

	class GameObject;
	class UIRect;
	class UIImage;
	class UIText;

	// Two engines, run by the host once a frame (Update):
	//
	//   Game() - game time. Stops while the game is paused and follows
	//            SetTimeScale (slow motion). For things in the world.
	//   UI()   - real time, always. For menus, fades and anything that must
	//            still move on the pause screen.
	//
	//     Tweens::Position(enemy).to(Vec3(0, 2, 0)).duration(0.5f)
	//         .ease(ptween::ease::outBack).start();
	//     Tweens::UI().tween(panelAlpha).to(1.f).duration(0.2f).start();
	//
	// The helpers below bind each tween to its object: when the object is
	// destroyed the tween stops and never touches it again. Tweens of your
	// own variables take owner() (a ptween::Lifetime, or a shared_ptr) for
	// the same safety.
	class PYROS3D_API Tweens {
	public:

		static ptween::Engine &Game();
		static ptween::Engine &UI();

		// Once a frame, by the host (player, editor play mode, demo launcher):
		// the frame's time in seconds. The step is taken from the last call,
		// at most 0.1 s, so a stall (a load, a breakpoint) does not jump
		// every tween to its end. Game() does not advance while gamePaused.
		static void Update(const f64 now, const bool gamePaused = false);

		// Stops every tween of both engines without callbacks, and forgets
		// the clock (the next Update starts from a step of 0). A host calls
		// it when a scene goes, and when the editor leaves play mode.
		static void Clear();

		// Game time speed: 1 normal, 0.25 slow motion, 0 frozen.
		static void SetTimeScale(const f32 scale);
		static f32 GetTimeScale();

		// Easings by name: pTween's ("linear", "outCubic", "inOutBack",
		// "outElastic"...) and the short names scripts have always used
		// ("in", "out", "inout" are cubic; "back", "bounce", "elastic" are
		// their "out" forms). Case is ignored. Unknown names give "outCubic"
		// and found = false.
		static ptween::Ease EaseByName(const std::string &name, bool *found = NULL);
		// pTween's names, in a stable order (for pickers).
		static const std::vector<std::string> &EaseNames();

		// A GameObject's transform. Each reads the value when the tween
		// starts (from() is optional), writes through the setter, and stops
		// when the object is destroyed. Game() unless an engine is given.
		static ptween::TweenBuilder<Vec3> Position(GameObject *go, ptween::Engine &engine = Game());
		static ptween::TweenBuilder<Vec3> Scale(GameObject *go, ptween::Engine &engine = Game());
		// Euler angles in radians, as GameObject::SetRotation takes them.
		static ptween::TweenBuilder<Vec3> Rotation(GameObject *go, ptween::Engine &engine = Game());
		// The same rotation as a quaternion, slerped: the shortest way round.
		static ptween::TweenBuilder<Quaternion> Orientation(GameObject *go, ptween::Engine &engine = Game());

		// UI widgets. UI() unless an engine is given.
		//   Offsets: UIRect's offsetMin (position when its anchors are
		//   pinned). Size: offsetMax - the size when pinned. Tint: an
		//   image's tint (alpha is .w). Color: a text's colour - each change
		//   rebuilds its mesh, so keep text fades short.
		static ptween::TweenBuilder<Vec2> Offset(UIRect *rect, ptween::Engine &engine = UI());
		static ptween::TweenBuilder<Vec2> Size(UIRect *rect, ptween::Engine &engine = UI());
		static ptween::TweenBuilder<Vec4> Tint(UIImage *image, ptween::Engine &engine = UI());
		static ptween::TweenBuilder<Vec4> Color(UIText *text, ptween::Engine &engine = UI());

		// Alive while `go` is: hand it to owner() to stop a tween with it.
		static std::weak_ptr<const void> LifetimeOf(GameObject *go);
	};

}

#endif	/* TWEENS_H */
