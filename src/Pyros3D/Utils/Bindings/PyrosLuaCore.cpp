//============================================================================
// Name        : PyrosLuaCore.cpp
// Description : Scene, GameObject, Projection, and what a game sets of the renderer's globals.
//============================================================================

#ifdef LUA_BINDINGS

#include <limits>
#include <Pyros3D/Utils/Bindings/PyrosLuaBindings.h>
#include <Pyros3D/Rendering/ShaderGlobals.h>
#include <functional>
#include <Pyros3D/Rendering/GI/SceneGI.h>
#include <Pyros3D/Utils/Bindings/PyrosLuaHelpers.h>
#include <Pyros3D/Utils/Profiler/FrameProfiler.h>

namespace p3d {

	// Bakes GI from a Lua table, so a scene script can ask for indirect
	// light without the binding layer growing a SceneGISettings usertype
	// nobody would construct by hand. Every field optional:
	//   renderer:bakeGI(scene, { counts = {6,4,6}, rays = 128,
	// One frame of GI refresh, budgeted. Called every frame by a scene
	// that wants indirect light to follow a moving light rather than be
	// frozen at load.
	template <typename R>
	bool Renderer_UpdateGI(R &r, SceneGraph &scene, sol::optional<uint32> probes,
		sol::optional<f32> hysteresis)
	{
		return r.UpdateGlobalIllumination(&scene, probes.value_or(16u), hysteresis.value_or(0.92f));
	}

	//                            passes = 6, sky = {0.1,0.12,0.16} })
	template <typename R>
	bool Renderer_BakeGI(R &r, SceneGraph &scene, sol::optional<sol::table> opts)
	{
		SceneGISettings s;
		s.enabled = true;
		if (opts)
		{
			sol::table t = *opts;
			sol::optional<sol::table> c = t["counts"];
			if (c)
			{
				for (uint32 i = 0; i < 3; i++)
				{
					sol::optional<uint32> v = (*c)[i + 1];
					if (v) s.counts[i] = *v;
				}
			}
			s.raysPerProbe = t.get_or("rays", s.raysPerProbe);
			s.passes = t.get_or("passes", s.passes);
			s.padding = t.get_or("padding", s.padding);
			sol::optional<sol::table> sky = t["sky"];
			if (sky)
			{
				s.skyColor = Vec3((*sky)[1].get_or(0.f), (*sky)[2].get_or(0.f), (*sky)[3].get_or(0.f));
			}
		}
		return r.BakeGlobalIllumination(&scene, s);
	}
	// Descending the hierarchy from a script. getParent() has always existed;
	// its counterpart did not, which meant a script could walk up out of a
	// subtree and never back down into one. That is fine while every object
	// is a root, and stops being fine the moment layers exist - a Layer2D
	// root *is* a subtree, so without this a script can find a layer and
	// still not reach a single thing inside it.
	//
	// Returns a plain 1-based table rather than the vector so it is ipairs-able
	// on the Lua side like scene:getAllGameObjects() already is.
	static sol::table GameObject_GetChildren(GameObject* go, sol::this_state ts)
	{
		sol::state_view lua(ts);
		sol::table out = lua.create_table();
		if (go == NULL) return out;
		const std::vector<std::shared_ptr<GameObject> > &kids = go->GetChildren();
		for (uint32 i = 0; i < kids.size(); i++)
			out[i + 1] = kids[i];
		return out;
	}

	// Depth-first by name, this object's subtree, excluding itself. The lookup
	// a script actually wants: the editor uniquifies names scene-wide, so an
	// exact match is safe here even though it is not for widgets.
	static sol::object GameObject_FindChild(GameObject* go, const std::string &name, sol::this_state ts)
	{
		sol::state_view lua(ts);
		if (go == NULL) return sol::make_object(lua, sol::nil);
		const std::vector<std::shared_ptr<GameObject> > &kids = go->GetChildren();
		for (uint32 i = 0; i < kids.size(); i++)
		{
			if (kids[i] == NULL) continue;
			if (kids[i]->GetName() == name) return sol::make_object(lua, kids[i]);
			sol::object deep = GameObject_FindChild(kids[i].get(), name, ts);
			if (deep.valid() && deep != sol::nil) return deep;
		}
		return sol::make_object(lua, sol::nil);
	}


	void RegisterLuaCore(sol::state* lua)
	{
		// Process-wide ambient multiplier (RenderGlobals::AmbientScale): a day-night cycle's
		lua->set_function("setAmbientScale", [](const f32 scale) { RenderGlobals::AmbientScale() = scale; });
		lua->set_function("getAmbientScale", []() { return RenderGlobals::AmbientScale(); });
		// setGpuExactTimings(true): the profiler's GPU times exact, each pass run alone (slow: for measuring)
		lua->set_function("setGpuExactTimings", [](const bool on) { FrameProfiler::Instance().SetGpuExact(on); });
		// setShaderGlobal(index, x, y, z, w): one of the sixteen vec4 every shader may read as
		// uGlobals[index] (index 0..15; ShaderGlobals).
		lua->set_function("setShaderGlobal", [](const uint32 index, sol::variadic_args va) {
			f32 v[4] = { 0.f, 0.f, 0.f, 0.f };
			uint32 n = 0;
			for (auto a : va) { if (n >= 4) break; v[n++] = a.get<f32>(); }
			ShaderGlobals::Set(index, Vec4(v[0], v[1], v[2], v[3]));
		});
		// Post effects as games set them (an effect asset's parameters, switched on and off) and a sea-level mirror:
		// kept so the games that set them still run (false: nothing was set). The parameters a game still sets, where the renderer has them: the Sky's weather - its
		// clouds' cover (0..1), its haze (per metre: 0.0012 the clear air's) and its rain (0..1: the world wet and
		// puddled in proportion). The rest - there is no effect chain - say false.
		lua->set_function("setPostEffectParam", [](const std::string &effect, const std::string &param, sol::variadic_args va) {
			if (effect != "Sky" || va.size() < 1 || !va[0].is<f32>()) return false;
			const f32 v = va[0].get<f32>();
			if (param == "uSunDir" && va.size() >= 3 && va[1].is<f32>() && va[2].is<f32>())
			{
				const Vec3 d(v, va[1].get<f32>(), va[2].get<f32>());
				const f32 l = d.magnitude();
				if (l > 1e-6f) RenderGlobals::SkySun() = Vec4(d.x / l, d.y / l, d.z / l, 1.f);
				return true;
			}
			if (param == "uSunLight" && va.size() >= 3 && va[1].is<f32>() && va[2].is<f32>())
			{
				RenderGlobals::SkySunLight() = Vec4(std::max(v, 0.f), std::max(va[1].get<f32>(), 0.f), std::max(va[2].get<f32>(), 0.f), 1.f);
				return true;
			}
			if (param == "uCloudCover") { RenderGlobals::CloudCover() = std::min(std::max(v, 0.f), 1.f); return true; }
			if (param == "uHaze") { RenderGlobals::Haze() = std::max(v, 0.f) / 0.0012f; return true; }
			// (the haze layer: thickness per km at its base, then - each optional - where it begins (m), the height it thins
			// to a third over (m), its base (world y). 0 thickness: none)
			if (param == "uHazeLayer")
			{
				Vec4 &h = RenderGlobals::HazeLayer();
				h.x = std::max(v, 0.f) * 0.001f;
				if (va.size() >= 2 && va[1].is<f32>()) h.y = std::max(va[1].get<f32>(), 0.f);
				if (va.size() >= 3 && va[2].is<f32>()) h.z = std::max(va[2].get<f32>(), 1.f);
				if (va.size() >= 4 && va[3].is<f32>()) h.w = va[3].get<f32>();
				return true;
			}
			if (param == "uRain") { RenderGlobals::Rain() = std::min(std::max(v, 0.f), 1.f); return true; }
			return false;
		});
		lua->set_function("setPostEffectEnabled", [](const std::string &, const bool) { return false; });
		// (a still water's mirror at this height, for every view - RenderGlobals::MirrorLevel: a sea's planar reflection)
		// A lens over the picture on the screen (RenderGlobals::ScreenLens): sharp within the circle at (x, y) - 0..1, y
		// down - of radius r, soft over `soft` (shares of the picture's height); outside it blurred by `blur` (a share of
		// the height) and darkened by `dark` (0..1). A scope looked through with the view itself zoomed: one render.
		// (sharp: what is nearer than that many metres is left as it is outside the circle too - the gun held up to the scope)
		// (outside: the blurred picture round it drawn that much smaller - a zoomed-in scope's surroundings kept as they were)
		lua->set_function("setScreenLens", [](const f32 x, const f32 y, const f32 r, const f32 soft, const f32 blur, const f32 dark, sol::optional<f32> sharp, sol::optional<f32> outside) {
			RenderGlobals::ScreenLens() = Vec4(x, y, std::max(r, 0.f), std::max(soft, 0.f)); RenderGlobals::ScreenLensLook() = Vec4(blur, dark, sharp.value_or(0.f), outside.value_or(1.f)); });
		// Hot air the picture wavers through (RenderGlobals::HeatPlumes): setHeatPlumes({ fromX, fromY, fromZ, toX, toY, toZ,
		// radius, strength, ... }) - eight numbers a plume, all of them each time; {} for none
		lua->set_function("setHeatPlumes", [](sol::table t) {
			std::vector<RenderGlobals::HeatPlume> &v = RenderGlobals::HeatPlumes(); v.clear();
			for (size_t i = 0; i + 8 <= t.size(); i += 8)
			{
				f32 n[8]; for (size_t k = 0; k < 8; k++) n[k] = (f32)t.get<sol::optional<double> >((int)(i + k + 1)).value_or(0.0);
				RenderGlobals::HeatPlume p; p.from = Vec3(n[0], n[1], n[2]); p.to = Vec3(n[3], n[4], n[5]); p.radius = n[6]; p.strength = n[7]; v.push_back(p);
			}
		});
		lua->set_function("clearScreenLens", []() { RenderGlobals::ScreenLens().z = 0.f; });
		lua->set_function("setSkyMirrorLevel", [](const f32 level) { RenderGlobals::MirrorLevel() = level; });
		lua->set_function("clearSkyMirrorLevel", []() { RenderGlobals::MirrorLevel() = std::numeric_limits<f32>::quiet_NaN(); });
		// A background colour set while the game runs, which every view clears to (RenderGlobals::BackgroundOverride).
		// clearBackgroundColor() gives each scene its own background back - call it when the script that set it is
		// destroyed.
		lua->set_function("setBackgroundColor", [](const f32 r, const f32 g, const f32 b) { RenderGlobals::BackgroundOverride() = Vec4(r, g, b, 1.f); });
		lua->set_function("clearBackgroundColor", []() { RenderGlobals::BackgroundOverride() = Vec4(0.f, 0.f, 0.f, 0.f); });
		{
			// SceneGraph
			lua->new_usertype<SceneGraph>("Scene",
				sol::constructors<sol::types<>>(),
				"update", &SceneGraph::Update,
				"add", &SceneGraph_AddObj,
				"remove", &SceneGraph_RemoveObj,
				"removeAll", &SceneGraph::RemoveAll,
				"addGameObject", &SceneGraph_AddGameObjectObj,
				"removeGameobject", &SceneGraph_RemoveGameObjectObj,
				"getTime", &SceneGraph::GetTime,
				"getAllGameObjects", &SceneGraph::GetAllGameObjectList,
				// scene:find("Hero"): the object of that name, wherever in the
				// tree it is - getAllGameObjects() lists the roots only, and
				// in a layered scene nothing a game cares about is a root.
				// nil when there is none. For a whole family of objects by
				// name use watch() below, which does not walk the scene.
				"find", [](SceneGraph &s, const std::string &name) -> std::shared_ptr<GameObject> {
					std::function<std::shared_ptr<GameObject>(const std::shared_ptr<GameObject>&)> in =
						[&](const std::shared_ptr<GameObject> &go) -> std::shared_ptr<GameObject> {
						if (!go) return nullptr;
						if (go->GetName() == name) return go;
						const std::vector<std::shared_ptr<GameObject> > &kids = go->GetChildren();
						for (size_t i = 0; i < kids.size(); i++)
							if (std::shared_ptr<GameObject> hit = in(kids[i])) return hit;
						return nullptr;
					};
					const std::vector<std::shared_ptr<GameObject> > roots = s.GetAllGameObjectList();
					for (size_t i = 0; i < roots.size(); i++)
						if (std::shared_ptr<GameObject> hit = in(roots[i])) return hit;
					return nullptr;
				},
				// scene:watch("Lamp_"): every object whose name starts with that,
				// kept up to date as cells stream in and out - no walk of the
				// scene. scene:watchedVersion("Lamp_") goes up when the list
				// changes: deal with the list again only then.
				// (a table of its own - each object in it held by it: as the list was given, a copy of it
				// that Lua could let go of while a script still held what it had taken out of it, an
				// object of a cell gone since read freed memory, and the game went down in getName)
				"watch", [](SceneGraph &s, const std::string &prefix) { return sol::as_table(std::vector<std::shared_ptr<GameObject> >(s.Watch(prefix))); },
				"watchedVersion", [](SceneGraph &s, const std::string &prefix) { return s.WatchedVersion(prefix); },
				"save", [lua](SceneGraph &scene, const std::string &path) {
					return SceneSerializer::SaveScene(&scene, path, lua);
				},
				"load", sol::overload(
					[lua](SceneGraph &scene, const std::string &path) {
						return SceneSerializer::LoadScene(&scene, path, NULL, lua);
					},
					[lua](SceneGraph &scene, const std::string &path, IPhysics* physics) {
						return SceneSerializer::LoadScene(&scene, path, physics, lua);
					}
				)
				);
		};

		{
			// GameObject - shared_ptr via sol::factories (same pattern as AudioBus)
			lua->new_usertype<LUA_GameObject>("GameObject",
				sol::factories(
					[]() { return std::make_shared<LUA_GameObject>(); },
					[](bool isStatic) { return std::make_shared<LUA_GameObject>(isStatic); }
				),
				"init", &LUA_GameObject::Init,
				"update", &LUA_GameObject::Update,
				"destroy", &LUA_GameObject::Destroy,
				"getLocalTransformation", &LUA_GameObject::GetLocalTransformation,
				"getPosition", &LUA_GameObject::GetPosition,
				"getRotation", &LUA_GameObject::GetRotation,
				"getScale", &LUA_GameObject::GetScale,
				"getDirection", &LUA_GameObject::GetDirection,
				"getWorldTransformation", &LUA_GameObject::GetWorldTransformation,
				"getWorldPosition", &LUA_GameObject::GetWorldPosition,
				"getWorldRotation", &LUA_GameObject::GetWorldRotation,
				"setPosition", &LUA_GameObject::SetPosition,
				"setRotation", &LUA_GameObject::SetRotation,
				"setScale", &LUA_GameObject::SetScale,
				// The same in numbers, for what a script sets every frame: no
				// vector is made for the asking, none read out of the answer.
				"setPositionXYZ", [](GameObject &g, const f32 x, const f32 y, const f32 z) { g.SetPosition(Vec3(x, y, z)); },
				"setRotationXYZ", [](GameObject &g, const f32 x, const f32 y, const f32 z) { g.SetRotation(Vec3(x, y, z)); },
				"setScaleXYZ", [](GameObject &g, const f32 x, const f32 y, const f32 z) { g.SetScale(Vec3(x, y, z)); },
				"getPositionXYZ", [](GameObject &g) { const Vec3 v = g.GetPosition(); return std::make_tuple(v.x, v.y, v.z); },
				"getWorldPositionXYZ", [](GameObject &g) { const Vec3 v = g.GetWorldPosition(); return std::make_tuple(v.x, v.y, v.z); },
				"getName", &LUA_GameObject::GetName,
				"setName", &LUA_GameObject::SetName,
				"setTransformationMatrix", &LUA_GameObject::SetTransformationMatrix,
				// SetPosition()/etc only flip a dirty flag - GetWorldPosition()
				// stays stale until something calls this (normally
				// SceneGraph::Update()'s own InternalUpdate() pass, which for a
				// dynamic object runs AFTER that same pass's component Update()
				// calls - see GameObject.h's comment). A script that
				// repositions an object and needs a component reading its
				// world position THIS SAME FRAME (e.g. an AudioSource
				// finite-differencing velocity, right after teleporting a
				// pooled object) must call this in between, or that read sees
				// last frame's position instead.
				"refreshTransformation", &LUA_GameObject::RefreshTransformation,
				"lookAtGameObject", &LUA_GameObject::LookAtGameObject,
				"lookAtVec", &LUA_GameObject::LookAtVec,
				"addComponent", &GameObject_AddComponentObj,
				"removeComponent", &GameObject_RemoveComponentObj,
				"addGameObject", &GameObject_AddGameObjectObj,
				"removeGameObject", &GameObject_RemoveGameObjectObj,
				"getParent", &LUA_GameObject::GetParent,
				"getChildren", &GameObject_GetChildren,
				"findChild", &GameObject_FindChild,
				"haveParent", &LUA_GameObject::HaveParent,
				"addTag", &LUA_GameObject::AddTag,
				"removeTag", &LUA_GameObject::RemoveTag,
				"haveTag", sol::overload(&GameObject_HaveTagSTR, &GameObject_HaveTagUINT),
				"isStatic", &LUA_GameObject::IsStatic,
				"onUpdate", &LUA_GameObject::on_update,
				"onInit", &LUA_GameObject::on_init,
				"onDestroy", &LUA_GameObject::on_destroy,
				// Convenience: load scriptFile (a .lua file returning a
				// middleclass class - see LuaComponent_FromFile's
				// comment), instantiate it, wrap it in a LuaComponent,
				// and attach it to this GameObject in one call - the
				// "drag a behavior script onto an object" pattern. Returns
				// the LuaComponent (nil if scriptFile didn't return a
				// usable class) so the caller can still reach `.data` if
				// needed.
				"attachScript", [lua](LUA_GameObject &go, const std::string &scriptFile) -> std::shared_ptr<LuaComponent> {
					auto comp = LuaComponent_FromFile(*lua, scriptFile);
					if (comp) go.AddComponent(comp);
					return comp;
				},
				"getComponent", &GameObject_GetComponent,
				sol::base_classes, sol::bases<GameObject>()
				);
		}

		{
			// GameObject (base) - registered separately from LUA_GameObject
			// above. sol2 selects push/index behavior from a pushed
			// value's STATIC C++ type, not its runtime type, so a plain
			// GameObject* (e.g. IComponent::GetOwner()'s declared return
			// type - the case for every attachScript()'d script's
			// self.owner) always resolved via this type even when the
			// actual object is a LUA_GameObject. With only LUA_GameObject
			// registered, GameObject* had no known metatable and sol2
			// fell back to an empty, method-less userdata wrapper -
			// "attempt to index a sol.p3d::GameObject * value" on every
			// self.owner:method() call. Mirrors the base-only subset of
			// LUA_GameObject's bindings (excludes the Lua-scripting-only
			// hooks onUpdate/onInit/onDestroy/attachScript, which have no
			// base-class equivalent - getComponent is included since it
			// only needs GameObject::GetComponents(), shared via
			// GameObject_GetComponent above).
			lua->new_usertype<GameObject>("GameObjectBase",
				"getLocalTransformation", &GameObject::GetLocalTransformation,
				"getPosition", &GameObject::GetPosition,
				"getRotation", &GameObject::GetRotation,
				"getScale", &GameObject::GetScale,
				"getDirection", &GameObject::GetDirection,
				"getWorldTransformation", &GameObject::GetWorldTransformation,
				"getWorldPosition", &GameObject::GetWorldPosition,
				"getWorldRotation", &GameObject::GetWorldRotation,
				"setPosition", &GameObject::SetPosition,
				"setRotation", &GameObject::SetRotation,
				"setScale", &GameObject::SetScale,
				// The same in numbers, for what a script sets every frame: no
				// vector is made for the asking, none read out of the answer.
				"setPositionXYZ", [](GameObject &g, const f32 x, const f32 y, const f32 z) { g.SetPosition(Vec3(x, y, z)); },
				"setRotationXYZ", [](GameObject &g, const f32 x, const f32 y, const f32 z) { g.SetRotation(Vec3(x, y, z)); },
				"setScaleXYZ", [](GameObject &g, const f32 x, const f32 y, const f32 z) { g.SetScale(Vec3(x, y, z)); },
				"getPositionXYZ", [](GameObject &g) { const Vec3 v = g.GetPosition(); return std::make_tuple(v.x, v.y, v.z); },
				"getWorldPositionXYZ", [](GameObject &g) { const Vec3 v = g.GetWorldPosition(); return std::make_tuple(v.x, v.y, v.z); },
				"getName", &GameObject::GetName,
				"setName", &GameObject::SetName,
				"setTransformationMatrix", &GameObject::SetTransformationMatrix,
				// See LUA_GameObject's identical binding above for why this
				// exists.
				"refreshTransformation", &GameObject::RefreshTransformation,
				"lookAtGameObject", &GameObject::LookAtGameObject,
				"lookAtVec", &GameObject::LookAtVec,
				"addComponent", &GameObject_AddComponentObj,
				"removeComponent", &GameObject_RemoveComponentObj,
				"addGameObject", &GameObject_AddGameObjectObj,
				"removeGameObject", &GameObject_RemoveGameObjectObj,
				"getParent", &GameObject::GetParent,
				"getChildren", &GameObject_GetChildren,
				"findChild", &GameObject_FindChild,
				"haveParent", &GameObject::HaveParent,
				"addTag", &GameObject::AddTag,
				"removeTag", &GameObject::RemoveTag,
				"haveTag", sol::overload(&GameObject_HaveTagSTR, &GameObject_HaveTagUINT),
				"isStatic", &GameObject::IsStatic,
				"getComponent", &GameObject_GetComponent
				);
			lua->set_function("asGameObject", &AsGameObject);
		}

		{
			// Projection
			lua->new_usertype<Projection>("Projection",
				"perspective", &Projection::Perspective,
				"ortho", &Projection::Ortho,
				"getProjectionMatrix", &Projection::GetProjectionMatrix
				);
		};



	}

} // namespace p3d

#endif
