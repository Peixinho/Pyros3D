// The engine's tweens (Utils/Tween/Tweens.h): the two clocks, the helpers
// that bind a tween to its object, and the scripts' `tween` table on top.
//
//   c++ -std=c++17 -DLUA_BINDINGS -I include -I /usr/include/lua5.4 -I src/Pyros3D/Ext/box3d/include \
//       -I $(pkg-config --variable=includedir freetype2)/freetype2 \
//       tools/tests/tweens.cpp -o /tmp/tweens \
//       -L build -lPyrosEngine -llua5.4 -Wl,-rpath,$PWD/build
//   /tmp/tweens
#include <Pyros3D/Utils/Tween/Tweens.h>
#include <Pyros3D/Core/Math/Easing.h>
#include <Pyros3D/Utils/Tween/TweenComponent.h>
#include <Pyros3D/Utils/Serialization/SceneSerializer.h>
#include <Pyros3D/GameObjects/GameObject.h>
#include <Pyros3D/Rendering/Components/UI/UIRect.h>
#include <Pyros3D/Rendering/Components/UI/UIImage.h>
#ifdef LUA_BINDINGS
#include <Pyros3D/Utils/Bindings/PyrosLuaBindings.h>
#endif

#include <cstdio>
#include <cmath>
#include <memory>
#include <string>

using namespace p3d;

static int failures = 0;

static void check(bool cond, const char* what, const std::string &extra = std::string())
{
	printf("%s  %s %s\n", cond ? "PASS" : "FAIL", what, extra.c_str());
	if (!cond) failures++;
}

static bool near(const f32 a, const f32 b) { return std::fabs(a - b) < 1e-3f; }

static std::string str(const Vec3 &v)
{
	char b[96];
	snprintf(b, sizeof(b), "(%.3f %.3f %.3f)", v.x, v.y, v.z);
	return b;
}

// The host's clock: Update is given the frame's time, as the player gives it.
static f64 now = 0.0;
static void frame(const f64 dt, const bool paused = false)
{
	now += dt;
	Tweens::Update(now, paused);
}
static void startClock()
{
	Tweens::Clear();
	now = 100.0;
	Tweens::Update(now);     // (the first update only sets the clock)
}

int main()
{
	// --- the clocks ----------------------------------------------------
	{
		startClock();
		f32 game = 0.f, ui = 0.f;
		Tweens::Game().tween(game).to(1.f).duration(1.f).start();
		Tweens::UI().tween(ui).to(1.f).duration(1.f).start();
		frame(0.05);
		check(near(game, 0.05f) && near(ui, 0.05f), "both advance by the frame's step");
		frame(0.05, true);
		check(near(game, 0.05f) && near(ui, 0.1f), "a paused game stops game tweens, not UI ones");
		frame(5.0);
		check(near(game, 0.15f), "a stall advances by 0.1 s at most", std::to_string(game));
		Tweens::SetTimeScale(0.5f);
		frame(0.1);
		check(near(game, 0.2f) && near(ui, 0.3f), "time scale slows game time only");
		Tweens::SetTimeScale(1.f);
		Tweens::Clear();
		check(Tweens::Game().empty() && Tweens::UI().empty(), "Clear stops both");
	}

	// --- ease names ------------------------------------------------------
	{
		bool found = false;
		check(near(Tweens::EaseByName("out", &found)(0.5f), ptween::ease::outCubic(0.5f)) && found, "'out' is outCubic, as scripts had it");
		check(near(Tweens::EaseByName("INOUTBACK")(0.3f), ptween::ease::inOutBack(0.3f)), "names ignore case");
		Tweens::EaseByName("nope", &found);
		check(!found, "unknown names are reported");
		check(Tweens::EaseNames().size() == 31 && Tweens::EaseNames()[0] == "linear", "31 pTween names for pickers");
	}

	// --- the same curves for keyframes and particle ramps ---------------------
	{
		check(kInterpolationModeCount == 36 && INTERP_BEZIER == 5 && INTERP_QUAD_IN == 6, "tween modes appended after the original six");
		check(near(Ease(0.3f, INTERP_BACK_OUT), ptween::ease::outBack(0.3f)) && near(Ease(0.7f, INTERP_BOUNCE_IN_OUT), ptween::ease::inOutBounce(0.7f)),
			"Ease() runs pTween's curves");
		check(near(Ease(0.4f, INTERP_EASE_IN), 0.16f) && near(Ease(0.25f, INTERP_LINEAR), 0.25f) && Ease(0.5f, 200) == 0.5f,
			"the original modes unchanged, unknown ones linear");
		check(std::string(InterpolationModeName(INTERP_ELASTIC_IN_OUT)) == "Elastic In/Out" && std::string(InterpolationModeName(INTERP_QUAD_IN)) == "Quad In",
			"names");
		bool allDistinct = true;
		for (uint32 m = kInterpolationFirstTweenMode; m < kInterpolationModeCount; m++)
			if (!near(Ease(0.f, (uchar)m), 0.f) || !near(Ease(1.f, (uchar)m), 1.f)) allDistinct = false;
		check(allDistinct, "every tween mode starts at 0 and ends at 1");
	}

	// --- GameObject helpers ----------------------------------------------
	{
		startClock();
		std::shared_ptr<GameObject> go = std::make_shared<GameObject>();
		go->SetPosition(Vec3(1.f, 0.f, 0.f));
		Tweens::Position(go.get()).to(Vec3(3.f, 0.f, 0.f)).delay(0.1f).duration(0.2f).start();
		go->SetPosition(Vec3(2.f, 0.f, 0.f));     // moved before the tween begins
		frame(0.1); frame(0.1);
		check(near(go->GetPosition().x, 2.5f), "position is read when the tween starts", str(go->GetPosition()));
		frame(0.1);
		check(near(go->GetPosition().x, 3.f), "and ends on its target", str(go->GetPosition()));

		Tweens::Scale(go.get()).by(Vec3(1.f, 1.f, 1.f)).duration(0.1f).start();
		frame(0.1);
		check(near(go->GetScale().x, 2.f) && near(go->GetScale().z, 2.f), "scale by", str(go->GetScale()));

		Quaternion half; half.SetRotationFromEuler(Vec3(0.f, 0.f, 1.2f));
		Tweens::Orientation(go.get()).to(half).duration(0.2f).ease(ptween::ease::linear).start();
		frame(0.1);
		check(near(go->GetRotation().z, 0.6f) && near(go->GetRotation().x, 0.f), "orientation slerps", str(go->GetRotation()));
		frame(0.1);

		// destroyed mid-tween: the tween must stop rather than write to it
		std::weak_ptr<GameObject> weak = go;
		bool completed = false;
		Tweens::Position(go.get()).to(Vec3(9.f, 9.f, 9.f)).duration(1.f).onComplete([&]() { completed = true; }).start();
		frame(0.1);
		go.reset();
		check(weak.expired(), "the tween held no reference to the object");
		frame(0.1); frame(1.0); frame(1.0);
		check(!completed && Tweens::Game().empty(), "a destroyed object's tween stops, silently");

		// null objects give a tween that does nothing
		Tweens::Position(NULL).to(Vec3(1.f, 1.f, 1.f)).start();
		frame(0.1);
		check(Tweens::Game().empty(), "a null object's tween ends at once");
	}

	// --- UI helpers --------------------------------------------------------
	{
		startClock();
		std::shared_ptr<GameObject> go = std::make_shared<GameObject>();
		std::shared_ptr<UIRect> rect = std::make_shared<UIRect>();
		rect->SetOffsets(Vec2(0.f, 0.f), Vec2(100.f, 40.f));
		std::shared_ptr<UIImage> image = std::make_shared<UIImage>();
		go->Add(std::static_pointer_cast<IComponent>(rect));
		go->Add(std::static_pointer_cast<IComponent>(image));
		Tweens::Offset(rect.get()).to(Vec2(50.f, 10.f)).duration(0.1f).start();
		Tweens::Tint(image.get()).to(Vec4(1.f, 1.f, 1.f, 0.f)).duration(0.1f).start();
		frame(0.05, true);     // UI tweens run while the game is paused
		frame(0.05, true);
		check(near(rect->GetOffsetMin().x, 50.f) && near(rect->GetOffsetMax().x, 100.f), "offset moves offsetMin only");
		check(near(image->GetTint().w, 0.f), "tint fades out on UI time");
	}

	// --- the Tween component: saved, loaded, played with the game ----------
	{
		startClock();
		std::shared_ptr<GameObject> go = std::make_shared<GameObject>();
		go->SetName("Door");
		go->SetPosition(Vec3(0.f, 1.f, 0.f));
		std::shared_ptr<TweenComponent> tw = std::make_shared<TweenComponent>();
		tw->SetProperty(TweenComponent::Rotation);
		tw->SetTo(Vec4(0.f, 1.5f, 0.f, 0.f));
		tw->SetRelative(false);
		tw->SetDuration(0.2f);
		tw->SetDelay(0.1f);
		tw->SetEase("linear");
		tw->SetRepeat(2);
		tw->SetYoyo(true);
		tw->SetRealTime(true);
		go->Add(std::static_pointer_cast<IComponent>(tw));
		std::shared_ptr<TweenComponent> bob = std::make_shared<TweenComponent>();     // the defaults
		go->Add(std::static_pointer_cast<IComponent>(bob));

		const std::string text = SceneSerializer::SerializeSubtree(go.get(), "/tmp/scene.json");
		check(text.find("\"Tween\"") != std::string::npos && text.find("\"rotation\"") != std::string::npos, "saved");
		std::shared_ptr<GameObject> back = SceneSerializer::DeserializeSubtree(text, "/tmp/scene.json");
		std::vector<TweenComponent*> loaded;
		if (back)
			for (size_t i = 0; i < back->GetComponents().size(); i++)
				if (back->GetComponents()[i]->GetComponentType() == ComponentType::Tween)
					loaded.push_back(static_cast<TweenComponent*>(back->GetComponents()[i].get()));
		check(loaded.size() == 2, "both Tweens come back, in order");
		if (loaded.size() == 2)
		{
			const TweenComponent* l = loaded[0];
			check(l->GetProperty() == TweenComponent::Rotation && near(l->GetTo().y, 1.5f) && !l->GetRelative()
				&& near(l->GetDuration(), 0.2f) && near(l->GetDelay(), 0.1f) && l->GetEase() == "linear"
				&& l->GetRepeat() == 2 && l->GetYoyo() && l->GetPlayOnStart() && l->GetRealTime(), "every setting survives");
			check(loaded[1]->GetProperty() == TweenComponent::Position && loaded[1]->GetRelative(), "defaults survive");
		}

		// Not before the game runs; then on the first update, from where it is.
		tw->Update(0.0);
		frame(0.1);
		check(!tw->IsPlaying(), "waits for the game");
		tw->SetRunning(true);
		tw->Update(0.0);
		check(tw->IsPlaying(), "plays once running");
		frame(0.1); frame(0.1);
		check(near(go->GetRotation().y, 0.75f), "after its delay, half way", str(go->GetRotation()));
		frame(0.1);
		check(near(go->GetRotation().y, 1.5f), "to its value", str(go->GetRotation()));
		bool ended = false;
		tw->SetOnComplete([&]() { ended = true; });      // set after it started: still heard
		frame(0.1); frame(0.1); frame(0.1); frame(0.1);
		check(ended && !tw->IsPlaying() && near(go->GetRotation().y, 1.5f), "repeats there and back, then ends", str(go->GetRotation()));
		tw->Play();
		std::shared_ptr<IComponent> keep = tw;
		go->Remove(keep);                                   // removed mid-tween
		keep.reset(); tw.reset();
		frame(0.1); frame(0.1);
		check(Tweens::UI().empty(), "a removed component's tween stops");
	}

#ifdef LUA_BINDINGS
	// --- the scripts' tween table ------------------------------------------
	{
		startClock();
		sol::state lua;
		GenerateBindings(&lua);
		std::shared_ptr<GameObject> go = std::make_shared<GameObject>();
		std::shared_ptr<GameObject> enemy = std::make_shared<GameObject>();
		enemy->SetPosition(Vec3(10.f, 0.f, 0.f));
		lua["go"] = go;
		lua["enemy"] = enemy;
		lua.script(R"LUA(
log = {}
v = 0
tween.value(0, 10, 0.2, "linear", function(x) v = x end, function() log[#log + 1] = "value" end)
tween.move(go, 4, 2, 0.2, function() log[#log + 1] = "move" end)          -- the ease left out
tween.after(0.1, function() log[#log + 1] = "after" end)
t = { a = 1 }
tween.to(t, 0.2, { a = 3 }, { ease = "linear", delay = 0.1 })
gameOnly = 0
tween.value(0, 1, 0.2, { ease = "linear", game = true }, function(x) gameOnly = x end)
broken = tween.value(0, 1, 1, "linear", function(x) error("step blew up") end)
handle = tween.value(0, 1, 1, "out", function(x) end)
eased = tween.ease.out(0.5)
)LUA");
		frame(0.1, true);
		check(near(lua["v"].get<f32>(), 5.f), "tween.value, real time while paused", std::to_string(lua["v"].get<f32>()));
		check(near(lua["gameOnly"].get<f32>(), 0.f), "game = true waits for the game");
		frame(0.1);
		check(near(lua["v"].get<f32>(), 10.f), "tween.value ends on its target");
		check(near(go->GetPosition().x, 4.f) && near(go->GetPosition().y, 2.f), "tween.move", str(go->GetPosition()));
		check(near(lua["t"]["a"].get<f32>(), 2.f), "tween.to with a delay and an options table");
		sol::table log = lua["log"];
		check(log.size() == 3, "done callbacks", std::to_string(log.size()));
		check(!lua["broken"].get<ptween::Handle>().isActive(), "a step that errors stops its tween");
		check(near(lua["eased"].get<f32>(), ptween::ease::outCubic(0.5f)), "tween.ease.out is the old cubic");
		check(lua.script("return tween.count()").get<int>() == 3, "tween.count", std::to_string(lua.script("return tween.count()").get<int>()));
		lua.script("tween.cancel(handle)");
		check(lua.script("return tween.count()").get<int>() == 2, "tween.cancel");

		// paths and homing
		go->SetPosition(Vec3(0.f, 0.f, 0.f));
		lua.script(R"LUA(
tween.path(go, { Vec3.new(1, 1, 0), { x = 2, y = 0, z = 0 } }, 0.2, { ease = "linear", game = true })
)LUA");
		frame(0.1); frame(0.1);
		check(near(go->GetPosition().x, 2.f) && near(go->GetPosition().y, 0.f), "tween.path ends on its last point", str(go->GetPosition()));
		lua.script(R"LUA(
lost = 0
tween.track(go, enemy, 0.3, { ease = "linear", lost = function() lost = lost + 1 end })
)LUA");
		frame(0.1);
		enemy->SetPosition(Vec3(10.f, 6.f, 0.f));     // it moves
		frame(0.1); frame(0.1);
		check(near(go->GetPosition().x, 10.f) && near(go->GetPosition().y, 6.f), "tween.track arrives on a moving target", str(go->GetPosition()));
		lua.script("tween.track(go, enemy, 0.3, { ease = 'linear', lost = function() lost = lost + 1 end })");
		frame(0.1);
		enemy.reset();     // destroyed mid-flight (the script lets go of it too)
		lua["enemy"] = sol::lua_nil;
		lua.collect_garbage();
		frame(0.1); frame(0.1);
		check(lua["lost"].get<int>() == 1, "lost() once when the target is destroyed");

		lua.script("tween.clear()");
		check(lua.script("return tween.count()").get<int>() == 0, "tween.clear");
		// left running on purpose: closing the state must stop it before
		// its functions go (ASan would see the use after free otherwise)
		lua.script("tween.value(0, 1, 10, 'linear', function(x) seen = x end)");
		frame(0.1);
	}
	frame(0.1);
	check(Tweens::UI().empty(), "a closed Lua state stops its tweens");
#endif

	Tweens::Clear();
	printf("\n%s\n", failures ? "FAILED" : "all passed");
	return failures ? 1 : 0;
}
