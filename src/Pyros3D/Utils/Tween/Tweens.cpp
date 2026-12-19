//============================================================================
// Name        : Tweens.cpp
// Description : The engine's two tween engines and their helpers.
//============================================================================

#include <Pyros3D/Utils/Tween/Tweens.h>
#include <Pyros3D/GameObjects/GameObject.h>
#include <Pyros3D/Rendering/Components/UI/UIRect.h>
#include <Pyros3D/Rendering/Components/UI/UIImage.h>
#include <Pyros3D/Rendering/Components/UI/UIText.h>
#include <algorithm>
#include <cctype>
#include <map>

namespace p3d {

	namespace {

		f64 s_lastTime = -1.0;

		std::string Lower(const std::string &s)
		{
			std::string out(s);
			for (size_t i = 0; i < out.size(); i++) out[i] = (char)std::tolower((unsigned char)out[i]);
			return out;
		}

		struct EaseTable {
			std::vector<std::string> names;              // pTween's, in order
			std::map<std::string, ptween::Ease> byName;  // lower case, aliases included
			EaseTable()
			{
				using namespace ptween::ease;
				const std::pair<const char*, float(*)(float)> all[] = {
					{"linear", linear},
					{"inQuad", inQuad}, {"outQuad", outQuad}, {"inOutQuad", inOutQuad},
					{"inCubic", inCubic}, {"outCubic", outCubic}, {"inOutCubic", inOutCubic},
					{"inQuart", inQuart}, {"outQuart", outQuart}, {"inOutQuart", inOutQuart},
					{"inQuint", inQuint}, {"outQuint", outQuint}, {"inOutQuint", inOutQuint},
					{"inSine", inSine}, {"outSine", outSine}, {"inOutSine", inOutSine},
					{"inExpo", inExpo}, {"outExpo", outExpo}, {"inOutExpo", inOutExpo},
					{"inCirc", inCirc}, {"outCirc", outCirc}, {"inOutCirc", inOutCirc},
					{"inBack", inBack}, {"outBack", outBack}, {"inOutBack", inOutBack},
					{"inElastic", inElastic}, {"outElastic", outElastic}, {"inOutElastic", inOutElastic},
					{"inBounce", inBounce}, {"outBounce", outBounce}, {"inOutBounce", inOutBounce},
				};
				for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
					names.push_back(all[i].first);
					byName[Lower(all[i].first)] = all[i].second;
				}
				// The names scripts used before pTween: the same curves they
				// always gave.
				byName["in"] = inCubic;
				byName["out"] = outCubic;
				byName["inout"] = inOutCubic;
				byName["back"] = outBack;
				byName["bounce"] = outBounce;
				byName["elastic"] = outElastic;
			}
		};

		const EaseTable &Eases()
		{
			static const EaseTable table;
			return table;
		}

		template <class T>
		ptween::TweenBuilder<T> Bound(ptween::Engine &engine, GameObject *go,
			std::function<T()> get, std::function<void(const T&)> set)
		{
			return engine.tween<T>(std::move(get), std::move(set)).owner(Tweens::LifetimeOf(go));
		}

		// An inert builder for a null object: owner() with an empty weak_ptr
		// stops it the moment it starts.
		template <class T>
		ptween::TweenBuilder<T> Nothing(ptween::Engine &engine)
		{
			return engine.tween<T>([](const T&) {}).owner(std::weak_ptr<const void>());
		}
	}

	ptween::Engine &Tweens::Game()
	{
		static ptween::Engine engine;
		return engine;
	}

	ptween::Engine &Tweens::UI()
	{
		static ptween::Engine engine;
		return engine;
	}

	void Tweens::Update(const f64 now, const bool gamePaused)
	{
		f64 dt = 0.0;
		if (s_lastTime >= 0.0) dt = std::min(std::max(now - s_lastTime, 0.0), 0.1);
		s_lastTime = now;
		// UI first: a menu that a game tween's callback opens still starts
		// this frame, and the reverse is equally true either way round.
		UI().update((float)dt);
		Game().update(gamePaused ? 0.f : (float)dt);
	}

	void Tweens::Clear()
	{
		Game().clear();
		UI().clear();
		s_lastTime = -1.0;
	}

	void Tweens::SetTimeScale(const f32 scale) { Game().setTimeScale(scale); }
	f32 Tweens::GetTimeScale() { return Game().timeScale(); }

	ptween::Ease Tweens::EaseByName(const std::string &name, bool *found)
	{
		const EaseTable &t = Eases();
		std::map<std::string, ptween::Ease>::const_iterator i = t.byName.find(Lower(name));
		if (found) *found = (i != t.byName.end());
		if (i == t.byName.end()) return ptween::ease::outCubic;
		return i->second;
	}

	const std::vector<std::string> &Tweens::EaseNames() { return Eases().names; }

	std::weak_ptr<const void> Tweens::LifetimeOf(GameObject *go)
	{
		if (go == NULL) return std::weak_ptr<const void>();
		return go->GetLifetime();
	}

	ptween::TweenBuilder<Vec3> Tweens::Position(GameObject *go, ptween::Engine &engine)
	{
		if (go == NULL) return Nothing<Vec3>(engine);
		return Bound<Vec3>(engine, go, [go]() { return go->GetPosition(); }, [go](const Vec3 &v) { go->SetPosition(v); });
	}

	ptween::TweenBuilder<Vec3> Tweens::Scale(GameObject *go, ptween::Engine &engine)
	{
		if (go == NULL) return Nothing<Vec3>(engine);
		return Bound<Vec3>(engine, go, [go]() { return go->GetScale(); }, [go](const Vec3 &v) { go->SetScale(v); });
	}

	ptween::TweenBuilder<Vec3> Tweens::Rotation(GameObject *go, ptween::Engine &engine)
	{
		if (go == NULL) return Nothing<Vec3>(engine);
		return Bound<Vec3>(engine, go, [go]() { return go->GetRotation(); }, [go](const Vec3 &v) { go->SetRotation(v); });
	}

	ptween::TweenBuilder<Quaternion> Tweens::Orientation(GameObject *go, ptween::Engine &engine)
	{
		if (go == NULL) return Nothing<Quaternion>(engine);
		return Bound<Quaternion>(engine, go,
			[go]() { Quaternion q; q.SetRotationFromEuler(go->GetRotation()); return q; },
			[go](const Quaternion &q) { Quaternion c = q; go->SetRotation(c.GetEulerFromQuaternion()); });
	}

	ptween::TweenBuilder<Vec2> Tweens::Offset(UIRect *rect, ptween::Engine &engine)
	{
		if (rect == NULL) return Nothing<Vec2>(engine);
		return Bound<Vec2>(engine, rect->GetOwner(), [rect]() { return rect->GetOffsetMin(); },
			[rect](const Vec2 &v) { rect->SetOffsets(v, rect->GetOffsetMax()); });
	}

	ptween::TweenBuilder<Vec2> Tweens::Size(UIRect *rect, ptween::Engine &engine)
	{
		if (rect == NULL) return Nothing<Vec2>(engine);
		return Bound<Vec2>(engine, rect->GetOwner(), [rect]() { return rect->GetOffsetMax(); },
			[rect](const Vec2 &v) { rect->SetOffsets(rect->GetOffsetMin(), v); });
	}

	ptween::TweenBuilder<Vec4> Tweens::Tint(UIImage *image, ptween::Engine &engine)
	{
		if (image == NULL) return Nothing<Vec4>(engine);
		return Bound<Vec4>(engine, image->GetOwner(), [image]() { return image->GetTint(); },
			[image](const Vec4 &v) { image->SetTint(v); });
	}

	ptween::TweenBuilder<Vec4> Tweens::Color(UIText *text, ptween::Engine &engine)
	{
		if (text == NULL) return Nothing<Vec4>(engine);
		return Bound<Vec4>(engine, text->GetOwner(), [text]() { return text->GetColor(); },
			[text](const Vec4 &v) { text->SetColor(v); });
	}

}
