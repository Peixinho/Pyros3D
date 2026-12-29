//============================================================================
// Name        : SceneSerializer.cpp
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : Scene save/load to JSON
//============================================================================

#include <Pyros3D/Assets/Renderable/Trees/Tree.h>
#include <Pyros3D/Assets/Renderable/Plants/GrassTuft.h>
#include <Pyros3D/Utils/Streaming/LoadStats.h>
#include <Pyros3D/Utils/Streaming/AssetBundle.h>
#include <Pyros3D/Utils/Jobs/JobSystem.h>
#include <Pyros3D/Assets/Renderable/Terrains/Heightfield.h>
#include <Pyros3D/Rendering/Components/Terrain/TerrainComponent.h>
#include <Pyros3D/Rendering/Components/Foliage/Foliage.h>
#include <Pyros3D/Network/NetworkIdentity.h>
#include <Pyros3D/Rendering/Components/Rendering/RenderingInstancedComponent.h>
#include <Pyros3D/Physics/Components/HeightField/PhysicsHeightField.h>
#include <functional>
#include <set>
#include <algorithm>
#include <chrono>
#include <Pyros3D/Utils/Serialization/SceneSerializer.h>
#include <Pyros3D/Utils/Json/json.hpp>
#include <Pyros3D/Utils/LoadProgress/LoadProgress.h>
#include <Pyros3D/Core/Logs/Log.h>

#include <Pyros3D/Rendering/Components/Rendering/RenderingComponent.h>
#include <Pyros3D/Rendering/Components/Particles/ParticleSystem.h>
#include <Pyros3D/Audio/AudioManager.h>
#include <Pyros3D/Audio/AudioSource.h>
#include <Pyros3D/Audio/AudioBus.h>
#include <Pyros3D/AnimationManager/SkeletonAnimation.h>
#include <Pyros3D/AnimationManager/Components/IKComponent.h>
#include <Pyros3D/AnimationManager/Components/AnimatorComponent.h>
#include <Pyros3D/Physics/Cloth/ClothComponent.h>
#include <Pyros3D/Utils/Navigation/NavAgentComponent.h>
#include <Pyros3D/Utils/Tween/TweenComponent.h>
#include <Pyros3D/Physics/CharacterController.h>
#include <Pyros3D/Rendering/GI/ReflectionProbes.h>
#include <Pyros3D/AnimationManager/TextureAnimation.h>
#include <Pyros3D/Rendering/Components/Lights/DirectionalLight/DirectionalLight.h>
#include <Pyros3D/Rendering/Components/Lights/PointLight/PointLight.h>
#include <Pyros3D/Rendering/Components/Lights/SpotLight/SpotLight.h>
#include <Pyros3D/Rendering/Components/UI/UICanvas.h>
#include <Pyros3D/Rendering/Components/Layer2D/Layer2D.h>
#include <Pyros3D/Assets/Character2D/Character2DAsset.h>
#include <Pyros3D/Assets/Character2D/Character2DInstance.h>
#include <Pyros3D/Physics/Physics2D/Physics2D.h>
#include <Pyros3D/Rendering/Components/Occluder2D/Occluder2D.h>
#include <Pyros3D/Rendering/Components/TileMap2D/TileMap2D.h>
#include <Pyros3D/Rendering/Components/Sprite2D/Sprite2D.h>
#include <Pyros3D/Rendering/Components/Sprite2D/SpriteBatch2D.h>
#include <Pyros3D/Rendering/Components/Sprite2D/SpriteMask2D.h>
#include <Pyros3D/Rendering/Components/Sprite2D/Line2D.h>
#include <Pyros3D/Rendering/Components/Sprite2D/Text2D.h>
#include <Pyros3D/Rendering/Components/Extrusion2D/Extrusion2D.h>
#include <Pyros3D/Physics/Physics2D/Joint2D.h>
#include <Pyros3D/Rendering/Components/UI/UIRect.h>
#include <Pyros3D/Rendering/Components/UI/UIImage.h>
#include <Pyros3D/Rendering/Components/UI/UIText.h>
#include <Pyros3D/Rendering/Components/UI/UIButton.h>
#include <Pyros3D/Rendering/Components/UI/UIToggle.h>
#include <Pyros3D/Rendering/Components/UI/UISlider.h>
#include <Pyros3D/Rendering/Components/UI/UIInput.h>
#include <Pyros3D/Rendering/Components/UI/UIList.h>
#include <Pyros3D/Rendering/Components/UI/UIDropdown.h>
#include <Pyros3D/Rendering/Components/UI/UIMenu.h>
#include <Pyros3D/Rendering/Components/UI/UIPopup.h>

#include <Pyros3D/Materials/GenericShaderMaterials/GenericShaderMaterial.h>
#include <Pyros3D/Materials/CustomShaderMaterials/CustomShaderMaterial.h>
#include <Pyros3D/Assets/Texture/Texture.h>

#include <Pyros3D/Assets/Renderable/Primitives/Primitive.h>
#include <Pyros3D/Assets/Renderable/Primitives/Shapes/Cube.h>
#include <Pyros3D/Assets/Renderable/Primitives/Shapes/Sphere.h>
#include <Pyros3D/Assets/Renderable/Primitives/Shapes/Cone.h>
#include <Pyros3D/Assets/Renderable/Primitives/Shapes/Cylinder.h>
#include <Pyros3D/Assets/Renderable/Primitives/Shapes/Plane.h>
#include <Pyros3D/Assets/Renderable/Primitives/Shapes/Card.h>
#include <Pyros3D/Assets/Renderable/Primitives/Shapes/ImpostorQuad.h>
#include <Pyros3D/Assets/Renderable/Primitives/Shapes/Capsule.h>
#include <Pyros3D/Assets/Renderable/Primitives/Shapes/Torus.h>
#include <Pyros3D/Assets/Renderable/Primitives/Shapes/TorusKnot.h>
#include <Pyros3D/Assets/Renderable/Models/Model.h>
#include <Pyros3D/Assets/Renderable/Decals/Decals.h>
#include <Pyros3D/Assets/Renderable/Text/Text.h>
#include <Pyros3D/Assets/Font/Font.h>

#include <Pyros3D/Physics/Components/IPhysicsComponent.h>
#include <Pyros3D/Physics/Components/Box/PhysicsBox.h>
#include <Pyros3D/Physics/Components/Sphere/PhysicsSphere.h>
#include <Pyros3D/Physics/Components/Capsule/PhysicsCapsule.h>
#include <Pyros3D/Physics/Components/Cone/PhysicsCone.h>
#include <Pyros3D/Physics/Components/Cylinder/PhysicsCylinder.h>
#include <Pyros3D/Physics/Components/StaticPlane/PhysicsStaticPlane.h>
#include <Pyros3D/Physics/Components/ConvexHull/PhysicsConvexHull.h>
#include <Pyros3D/Physics/Components/ConvexTriangleMesh/PhysicsConvexTriangleMesh.h>
#include <Pyros3D/Physics/Components/TriangleMesh/PhysicsTriangleMesh.h>
#include <Pyros3D/Physics/Components/MultipleSphere/PhysicsMultipleSphere.h>
#include <Pyros3D/Physics/Components/Vehicle/PhysicsVehicle.h>

#ifdef LUA_BINDINGS
#include <Pyros3D/Utils/Bindings/PyrosBindings.h>
#endif

#include <fstream>
#include <cmath>
#include <sstream>
#include <map>
#include <mutex>
#include <unordered_set>
#include <filesystem>

namespace p3d {

	using json = nlohmann::json;
	namespace fs = std::filesystem;

	// Demo JSON files were often saved with absolute host paths
	// (/Users/.../examples/assets/...). Remap those (and plain relative
	// paths) against ASSETS_PATH when the recorded file is missing.
	// Editor projects use the folder that contains scenes/ as the root.
	static std::string g_sceneAssetRoot;
	// The key a Terrain component keeps its tile template under.
	static const char* const kTerrainTemplateKey = "tileTemplate";

	// Key interpolation, shared by both 2D clip key kinds so rotations and
	// positions cannot drift apart about how it is spelled. Omitted entirely
	// for a plain linear key with default tangents, which is the overwhelming
	// majority - a clip full of "mode": 0 is noise in the diff of a scene file
	// people read.
	static void WriteKeyInterp(json& j, const uchar mode, const f32 inTan, const f32 outTan)
	{
		if (mode == INTERP_LINEAR && inTan == 1.f && outTan == 1.f) return;
		j["interp"] = (int)mode;
		if (mode == INTERP_BEZIER)
		{
			j["in"] = (double)inTan;
			j["out"] = (double)outTan;
		}
	}

	static void ReadKeyInterp(const json& j, uchar& mode, f32& inTan, f32& outTan)
	{
		const int m = j.value("interp", (int)INTERP_LINEAR);
		mode = (uchar)((m >= 0 && m < (int)kInterpolationModeCount) ? m : INTERP_LINEAR);
		inTan = (f32)j.value("in", 1.0);
		outTan = (f32)j.value("out", 1.0);
	}

	static std::string NormalizeSlashes(std::string p)
	{
		for (size_t i = 0; i < p.size(); ++i)
			if (p[i] == '\\') p[i] = '/';
		return p;
	}

	static std::string EnsureTrailingSlash(std::string p)
	{
		p = NormalizeSlashes(p);
		if (!p.empty() && p.back() != '/') p.push_back('/');
		return p;
	}

	static std::string InferAssetRootFromScenePath(const std::string &filePath)
	{
		fs::path sp(filePath);
		std::error_code ec;
		sp = fs::weakly_canonical(sp, ec);
		if (ec) sp = fs::path(filePath);
		// <project>/scenes/<file>.json → <project>/
		if (sp.parent_path().filename() == "scenes")
			return EnsureTrailingSlash(sp.parent_path().parent_path().string());
		// Anywhere else inside a project - a prefab being edited stands in
		// <project>/.pyros/prefabs/ - the project is the nearest folder above
		// that has a project.json. Without this the root came out empty, nothing
		// was made relative, and a prefab saved from its own tab had the model
		// and every texture written with the whole path of the machine it was
		// saved on.
		fs::path up = sp.parent_path();
		for (int depth = 0; depth < 6 && !up.empty() && up != up.parent_path(); ++depth, up = up.parent_path())
		{
			if (fs::exists(up / "project.json", ec))
				return EnsureTrailingSlash(up.string());
		}
		return std::string();
	}

	static bool SceneAssetFileExists(const std::string &path)
	{
		if (path.empty()) return false;
		// (found once, it is there: an asset's file is not opened again to ask - by every tile
		// and every cell that names it, on the frame's own thread. Not found is asked again.)
		static std::mutex lock;
		static std::unordered_set<std::string> found;
		{
			std::lock_guard<std::mutex> g(lock);
			if (found.count(path)) return true;
		}
		std::ifstream in(path.c_str());
		if (!in.good()) return false;
		std::lock_guard<std::mutex> g(lock);
		found.insert(path);
		return true;
	}

	// Animation clip guids are 16 RAW bytes, which are not valid UTF-8 and
	// cannot go into a JSON string as-is - nlohmann throws on serializing
	// them. Hex is the boundary encoding; the engine only ever compares
	// guids, so the representation just has to survive the round trip.
	// IK constraints name other GameObjects as targets, and those objects may
	// not exist yet when the component is deserialized (they can appear later
	// in the file, or be a sibling in a subtree still being built). The
	// bindings are parked here and resolved once the whole scene is in.
	//
	// Nothing else in this serializer needed a second pass before, which is
	// why there is no general mechanism to reuse.
	struct PendingIKTarget {
		IKComponent* component;
		uint32 constraintIndex;
		std::string targetName;
		std::string poleName;
	};
	static std::vector<PendingIKTarget> g_pendingIKTargets;

	// Resolves everything parked above against the finished scene. Anything
	// still unresolved is reported rather than silently left disabled - an IK
	// setup that quietly does nothing is very hard to diagnose from the
	// symptom (a foot that just plays its animation).
	static void ResolvePendingIKTargets(SceneGraph* scene)
	{
		if (g_pendingIKTargets.empty()) return;

		std::map<std::string, GameObject*> byName;
		std::vector<std::shared_ptr<GameObject>> &all = scene->GetAllGameObjectList();
		for (size_t i = 0; i < all.size(); i++)
			if (all[i]) byName[all[i]->GetName()] = all[i].get();

		for (size_t i = 0; i < g_pendingIKTargets.size(); i++)
		{
			PendingIKTarget &p = g_pendingIKTargets[i];
			if (!p.component || p.constraintIndex >= p.component->GetNumberConstraints()) continue;
			IKConstraint &con = p.component->GetConstraint(p.constraintIndex);

			if (!p.targetName.empty())
			{
				std::map<std::string, GameObject*>::iterator it = byName.find(p.targetName);
				if (it != byName.end()) con.Target = it->second;
				else echo("WARNING: SceneSerializer - IK constraint '" + con.ChainName
					+ "' targets a GameObject named '" + p.targetName + "' that is not in this scene");
			}
			if (!p.poleName.empty())
			{
				std::map<std::string, GameObject*>::iterator it = byName.find(p.poleName);
				if (it != byName.end()) con.Pole = it->second;
				else echo("WARNING: SceneSerializer - IK constraint '" + con.ChainName
					+ "' names a pole object '" + p.poleName + "' that is not in this scene");
			}
		}
		g_pendingIKTargets.clear();
	}

	static std::string BytesToHex(const std::string &bytes)
	{
		static const char *digits = "0123456789abcdef";
		std::string hex;
		hex.reserve(bytes.size() * 2);
		for (size_t i = 0; i < bytes.size(); i++)
		{
			const unsigned char b = (unsigned char)bytes[i];
			hex.push_back(digits[b >> 4]);
			hex.push_back(digits[b & 0x0F]);
		}
		return hex;
	}

	static std::string HexToBytes(const std::string &hex)
	{
		// Anything malformed becomes the empty string, which
		// ResolveAnimationID() reads as "no identity recorded" and falls
		// through to the name/index lookups.
		if (hex.size() % 2 != 0) return std::string();
		std::string bytes;
		bytes.reserve(hex.size() / 2);
		for (size_t i = 0; i + 1 < hex.size(); i += 2)
		{
			int hi = -1, lo = -1;
			for (int k = 0; k < 16; k++)
			{
				if ("0123456789abcdef"[k] == hex[i]) hi = k;
				if ("0123456789abcdef"[k] == hex[i + 1]) lo = k;
			}
			if (hi < 0 || lo < 0) return std::string();
			bytes.push_back((char)((hi << 4) | lo));
		}
		return bytes;
	}

	static std::string RelativizeSceneAssetPath(const std::string &path)
	{
		if (path.empty() || g_sceneAssetRoot.empty()) return path;
		const std::string root = EnsureTrailingSlash(g_sceneAssetRoot);
		const std::string norm = NormalizeSlashes(path);
		const std::string rootNorm = NormalizeSlashes(root);
		if (norm.size() >= rootNorm.size()
			&& norm.compare(0, rootNorm.size(), rootNorm) == 0)
			return norm.substr(rootNorm.size());

		// Not under this project's root, but still a project-shaped path -
		// an asset recorded by another checkout, or by this one before the
		// project folder moved. A literal prefix compare is the only thing
		// this used to do, so such a path was copied straight back out with
		// somebody's home directory baked into it, and the scene stayed
		// pinned to one machine forever. Store it from the marker onward
		// instead - but only once the marker-relative form actually resolves
		// under the current root, because rewriting a path we cannot find
		// would turn a working absolute reference into a broken relative one.
		static const char* kMarkers[] = {
			"assets/models/", "assets/textures/", "assets/sounds/",
			"assets/shaders/", "assets/lua/", "assets/materials/",
			"assets/", "scenes/"
		};
		for (size_t mi = 0; mi < sizeof(kMarkers) / sizeof(kMarkers[0]); ++mi)
		{
			const size_t pos = norm.find(kMarkers[mi]);
			if (pos == std::string::npos) continue;
			const std::string relative = norm.substr(pos);
			if (SceneAssetFileExists(rootNorm + relative))
				return relative;
			break;
		}
		return path;
	}

	// Whether this component's owner also carries a tilemap. A tilemap's
	// RenderingComponent holds generated chunk geometry, which
	// SerializeRenderable cannot describe and DeserializeRenderable cannot
	// rebuild - exactly the position a 2D character is in, and handled the
	// same way: the scene records the marker, and the component is given a
	// placeholder to construct with until TileMap2D::Rebuild() replaces it.
	static bool OwnerHasTileMap2D(IComponent* c)
	{
		if (!c || !c->GetOwner()) return false;
		const std::vector<std::shared_ptr<IComponent> > &comps = c->GetOwner()->GetComponents();
		for (size_t i = 0; i < comps.size(); i++)
			if (comps[i] && comps[i]->GetComponentType() == ComponentType::TileMap2D)
				return true;
		return false;
	}

	// Whether this component's owner draws through a Sprite2D or a
	// SpriteBatch2D. Their RenderingComponent is one they make for
	// themselves and fill every time something changes, so it is not written
	// at all: a scene that recorded it would be recording a by-product, and
	// loading it back would hand the sprite a second-hand mesh to replace.
	static bool OwnerDrawsSprites(IComponent* c)
	{
		if (!c || !c->GetOwner()) return false;
		const std::vector<std::shared_ptr<IComponent> > &comps = c->GetOwner()->GetComponents();
		for (size_t i = 0; i < comps.size(); i++)
			if (comps[i] && (comps[i]->GetComponentType() == ComponentType::Sprite2D
				|| comps[i]->GetComponentType() == ComponentType::SpriteBatch2D
				|| comps[i]->GetComponentType() == ComponentType::Line2D))
				return true;
		return false;
	}

	// One chunk's cells, row-major, as [value, runLength] pairs with -1 for
	// empty. Run-length because a 200x60 map is 12000 cells and a flat array
	// of them is 60 KB of JSON that no one can read or diff; runs collapse the
	// empty space a sparse chunk is mostly made of.
	static json EncodeTileChunk(const TileMap2D* m, const int32 cx, const int32 cy)
	{
		json runs = json::array();
		int32 runValue = 0;
		int32 runLength = 0;
		bool have = false;
		for (int32 ly = 0; ly < TileMap2D::CHUNK; ly++)
		{
			for (int32 lx = 0; lx < TileMap2D::CHUNK; lx++)
			{
				const int32 v = m->GetTile(cx * TileMap2D::CHUNK + lx,
					cy * TileMap2D::CHUNK + ly);
				if (have && v == runValue) { runLength++; continue; }
				if (have) runs.push_back(json::array({ runValue, runLength }));
				runValue = v;
				runLength = 1;
				have = true;
			}
		}
		if (have) runs.push_back(json::array({ runValue, runLength }));
		return runs;
	}

	// The inverse. Tolerates a short or over-long run list rather than
	// trusting the file: a truncated chunk fills what it can and stops, which
	// loses tiles visibly instead of writing past the grid.
	static void DecodeTileChunk(TileMap2D* m, const int32 cx, const int32 cy,
		const json &runs)
	{
		if (!runs.is_array()) return;
		const int32 cells = TileMap2D::CHUNK * TileMap2D::CHUNK;
		int32 at = 0;
		for (size_t i = 0; i < runs.size() && at < cells; i++)
		{
			if (!runs[i].is_array() || runs[i].size() != 2) continue;
			const int32 v = runs[i][0].get<int32>();
			int32 n = runs[i][1].get<int32>();
			if (n < 0) continue;
			if (at + n > cells) n = cells - at;
			for (int32 k = 0; k < n; k++, at++)
			{
				if (v < 0) continue;   // empty runs are the default
				m->SetTile(cx * TileMap2D::CHUNK + (at % TileMap2D::CHUNK),
					cy * TileMap2D::CHUNK + (at / TileMap2D::CHUNK), v);
			}
		}
	}

	// Explicit root, so a loader thread can resolve a cell's paths while
	// the main thread is mid-load with assetRoot set to its own.
	static std::string ResolveSceneAssetPathIn(const std::string &assetRoot, const std::string &path)
	{
		if (path.empty()) return path;
		if (SceneAssetFileExists(path)) return path;

		std::string relative = NormalizeSlashes(path);

		// Legacy demos: strip host prefix through examples/assets/ so
		// ASSETS_PATH (the assets folder itself) + remainder still works.
		{
			const std::string marker = "examples/assets/";
			const size_t pos = relative.find(marker);
			if (pos != std::string::npos)
			{
				relative = relative.substr(pos + marker.size());
				if (!assetRoot.empty())
				{
					const std::string candidate = EnsureTrailingSlash(assetRoot) + relative;
					if (SceneAssetFileExists(candidate) || relative != NormalizeSlashes(path))
						return candidate;
				}
			}
		}

		// Editor projects: keep paths relative to the project root
		// (assets/models/..., scenes/...).
		const std::string projectMarkers[] = {
			"assets/models/", "assets/textures/", "assets/sounds/",
			"assets/shaders/", "assets/lua/", "assets/materials/",
			"assets/", "scenes/"
		};
		for (size_t mi = 0; mi < sizeof(projectMarkers) / sizeof(projectMarkers[0]); ++mi)
		{
			const size_t pos = relative.find(projectMarkers[mi]);
			if (pos != std::string::npos)
			{
				relative = relative.substr(pos);
				break;
			}
		}

		if (!assetRoot.empty())
		{
			const std::string root = EnsureTrailingSlash(assetRoot);
			const std::string joined = root + relative;
			if (SceneAssetFileExists(joined))
				return joined;

			// ASSETS_PATH may be .../assets/ while the path already starts with
			// assets/ (editor project layout). Try the project root once.
			std::string rootNorm = NormalizeSlashes(root);
			while (!rootNorm.empty() && rootNorm.back() == '/') rootNorm.pop_back();
			const bool rootIsAssetsFolder =
				rootNorm.size() >= 6
				&& (rootNorm.compare(rootNorm.size() - 6, 6, "assets") == 0);
			if (rootIsAssetsFolder && relative.find("assets/") == 0)
			{
				const std::string viaProject = EnsureTrailingSlash(fs::path(rootNorm).parent_path().string()) + relative;
				if (SceneAssetFileExists(viaProject))
					return viaProject;
			}

			if (!fs::path(path).is_absolute())
				return joined;
			if (relative != NormalizeSlashes(path)
				&& (relative.find("assets/") == 0 || relative.find("scenes/") == 0))
				return joined;
		}
		return path;
	}

	static std::string ResolveSceneAssetPath(const std::string &path)
	{
		return ResolveSceneAssetPathIn(g_sceneAssetRoot, path);
	}

	// ******************************* helpers *******************************

#ifdef LUA_BINDINGS
	// sol2 has no built-in bridge to nlohmann::json - these convert
	// between a Lua table (as returned by a LuaComponent's serialize()
	// method, or passed to its deserialize()) and plain JSON, handling
	// only primitive values (string/number/bool) and nested
	// tables/arrays, matching the documented serialize()/deserialize()
	// contract (examples using this are expected to return only
	// primitive-valued data, not engine objects).
	static json LuaTableToJson(const sol::table &t);

	static json LuaValueToJson(const sol::object &obj)
	{
		switch (obj.get_type())
		{
		case sol::type::string: return obj.as<std::string>();
		// Lua 5.3+ has a real integer subtype and sol2's typed bindings
		// enforce it: a script field that comes back as 1.0 rather than 1
		// is rejected outright by any binding taking an integer ("number
		// has significant decimals"). Writing every number as a double
		// turned every integer a script serialized into a float on reload,
		// which is what stopped skeleton_anim.lua being able to pass its
		// own animation indices back into the engine.
		case sol::type::number:
			return obj.is<int64_t>() ? json(obj.as<int64_t>()) : json(obj.as<double>());
		case sol::type::boolean: return obj.as<bool>();
		case sol::type::table: return LuaTableToJson(obj.as<sol::table>());
		default: return json();
		}
	}

	static json LuaTableToJson(const sol::table &t)
	{
		// Array iff every key is a positive integer 1..N with no gaps.
		size_t count = 0;
		bool isArray = true;
		for (auto &kv : t)
		{
			count++;
			sol::object key = kv.first;
			if (key.get_type() != sol::type::number) { isArray = false; continue; }
			double d = key.as<double>();
			if (d != (double)(int64_t)d || (int64_t)d < 1) isArray = false;
		}
		if (isArray && count > 0)
		{
			json arr = json::array();
			bool contiguous = true;
			for (size_t i = 1; i <= count; i++)
				if (!t[i].valid()) { contiguous = false; break; }
			if (contiguous)
			{
				for (size_t i = 1; i <= count; i++)
					arr.push_back(LuaValueToJson(t[i]));
				return arr;
			}
		}
		json obj = json::object();
		for (auto &kv : t)
		{
			sol::object key = kv.first;
			std::string keyStr;
			if (key.get_type() == sol::type::string) keyStr = key.as<std::string>();
			else if (key.get_type() == sol::type::number) keyStr = std::to_string(key.as<double>());
			else continue;
			obj[keyStr] = LuaValueToJson(kv.second);
		}
		return obj;
	}

	static sol::object JsonToLuaValue(sol::state &lua, const json &j)
	{
		if (j.is_string()) return sol::make_object(lua, j.get<std::string>());
		if (j.is_boolean()) return sol::make_object(lua, j.get<bool>());
		// Integers stay integers - see LuaValueToJson. A JSON float with no
		// fractional part is treated as one too: JSON has a single number
		// type, scenes written before that distinction was kept store these
		// as 0.0/1.0, and Lua arithmetic on an integer promotes to float
		// whenever a script actually wants one.
		if (j.is_number_integer()) return sol::make_object(lua, j.get<int64_t>());
		if (j.is_number())
		{
			const double d = j.get<double>();
			if (d == (double)(int64_t)d)
				return sol::make_object(lua, (int64_t)d);
			return sol::make_object(lua, d);
		}
		if (j.is_array())
		{
			sol::table t = lua.create_table();
			int idx = 1;
			for (auto &e : j) t[idx++] = JsonToLuaValue(lua, e);
			return t;
		}
		if (j.is_object())
		{
			sol::table t = lua.create_table();
			for (json::const_iterator it = j.begin(); it != j.end(); ++it) t[it.key()] = JsonToLuaValue(lua, it.value());
			return t;
		}
		return sol::make_object(lua, sol::lua_nil);
	}
	static sol::table JsonToLuaTable(sol::state &lua, const json &j)
	{
		sol::object o = JsonToLuaValue(lua, j);
		if (o.get_type() == sol::type::table) return o.as<sol::table>();
		return lua.create_table();
	}
#endif

	static json ToJson(const Vec2 &v) { return json::array({ v.x, v.y }); }
	static json ToJson(const Vec3 &v) { return json::array({ v.x, v.y, v.z }); }
	static json ToJson(const Vec4 &v) { return json::array({ v.x, v.y, v.z, v.w }); }
	static Vec2 Vec2FromJson(const json &j) { return Vec2(j[0].get<f32>(), j[1].get<f32>()); }
	static Vec3 Vec3FromJson(const json &j) { return Vec3(j[0].get<f32>(), j[1].get<f32>(), j[2].get<f32>()); }
	static Vec4 Vec4FromJson(const json &j) { return Vec4(j[0].get<f32>(), j[1].get<f32>(), j[2].get<f32>(), j[3].get<f32>()); }

	// ---- foliage layers -------------------------------------------------
	static json FoliageSpecToJson(const FoliageLayerSpec &s)
	{
		json j;
		j["name"] = s.name;
		j["density"] = s.density; j["blockSize"] = s.blockSize;
		j["minScale"] = s.minScale; j["maxScale"] = s.maxScale;
		j["tintLow"] = ToJson(s.tintLow); j["tintHigh"] = ToJson(s.tintHigh);
		j["maxSlope"] = s.maxSlopeDegrees; j["minHeight"] = s.minHeight; j["maxHeight"] = s.maxHeight;
		j["alignToGround"] = s.alignToGround; j["sink"] = s.sink; j["seed"] = s.seed;
		j["fullDistance"] = s.fullDistance; j["fadeDistance"] = s.fadeDistance; j["shadowDistance"] = s.shadowDistance;
		j["lodDistance"] = s.lodDistance; j["castShadows"] = s.castShadows;
		if (s.shadowFromFar) j["shadowFromFar"] = true;
		if (s.thinDensity < 1.f) { j["thinFrom"] = s.thinFrom; j["thinTo"] = s.thinTo; j["thinDensity"] = s.thinDensity; }
		if (!s.densityMap.empty()) j["densityMap"] = RelativizeSceneAssetPath(s.densityMap);
		if (!s.patchMap.empty())
		{
			j["patchMap"] = RelativizeSceneAssetPath(s.patchMap); j["patchSize"] = s.patchSize;
			j["patchFrom"] = s.patchFrom; j["patchTo"] = s.patchTo; j["patchKeep"] = s.patchKeep; j["patchTint"] = s.patchTint;
		}
		return j;
	}

	static FoliageLayerSpec FoliageSpecFromJson(const json &j)
	{
		FoliageLayerSpec s;
		s.name = j.value("name", s.name);
		s.density = std::max(0.f, j.value("density", s.density));
		s.blockSize = std::max(1.f, j.value("blockSize", s.blockSize));
		s.minScale = j.value("minScale", s.minScale); s.maxScale = j.value("maxScale", s.maxScale);
		if (j.contains("tintLow") && j["tintLow"].is_array() && j["tintLow"].size() >= 4) s.tintLow = Vec4FromJson(j["tintLow"]);
		if (j.contains("tintHigh") && j["tintHigh"].is_array() && j["tintHigh"].size() >= 4) s.tintHigh = Vec4FromJson(j["tintHigh"]);
		s.maxSlopeDegrees = j.value("maxSlope", s.maxSlopeDegrees);
		s.minHeight = j.value("minHeight", s.minHeight); s.maxHeight = j.value("maxHeight", s.maxHeight);
		s.alignToGround = std::min(1.f, std::max(0.f, j.value("alignToGround", s.alignToGround)));
		s.sink = j.value("sink", s.sink); s.seed = j.value("seed", s.seed);
		s.fullDistance = j.value("fullDistance", s.fullDistance);
		s.fadeDistance = std::max(s.fullDistance, j.value("fadeDistance", s.fadeDistance));
		s.shadowDistance = j.value("shadowDistance", s.shadowDistance);
		s.lodDistance = std::max(0.f, j.value("lodDistance", s.lodDistance));
		s.thinFrom = std::max(0.f, j.value("thinFrom", s.thinFrom));
		s.thinTo = std::max(s.thinFrom, j.value("thinTo", s.thinTo));
		s.thinDensity = std::min(1.f, std::max(0.05f, j.value("thinDensity", s.thinDensity)));
		s.castShadows = j.value("castShadows", s.castShadows);
		s.shadowFromFar = j.value("shadowFromFar", s.shadowFromFar);
		s.densityMap = j.value("densityMap", std::string());
		s.patchMap = j.value("patchMap", std::string());
		s.patchSize = std::max(0.f, j.value("patchSize", s.patchSize));
		s.patchFrom = j.value("patchFrom", s.patchFrom);
		s.patchTo = std::max(s.patchFrom, j.value("patchTo", s.patchTo));
		s.patchKeep = std::min(1.f, std::max(0.f, j.value("patchKeep", s.patchKeep)));
		s.patchTint = std::min(1.f, std::max(0.f, j.value("patchTint", s.patchTint)));
		if (j.contains("patchOrigin") && j["patchOrigin"].is_array() && j["patchOrigin"].size() >= 2)
		{ s.patchOriginX = j["patchOrigin"][0].get<f32>(); s.patchOriginZ = j["patchOrigin"][1].get<f32>(); }
		return s;
	}

	// Identifies one layer's instances over one tile: the heights they
	// stand on and every setting that shapes them.
	static std::string FoliageKey(const std::string &heightmapResolved, const json &layer)
	{
		json shape = layer;
		shape.erase("mesh"); shape.erase("lodMesh"); shape.erase("material"); shape.erase("lodMaterial");
		return "foliage|" + heightmapResolved + "|" + shape.dump();
	}


	// UI enums travel as names, not numbers: a scene file is edited by
	// hand often enough that "MatchWidth" beats 1, and appending to an
	// enum can never silently change what an existing scene means.
	static const char* UIScaleModeName(const uint32 m)
	{
		switch (m)
		{
		case UIScaleMode::ConstantPixel: return "ConstantPixel";
		case UIScaleMode::MatchHeight:   return "MatchHeight";
		case UIScaleMode::Stretch:       return "Stretch";
		case UIScaleMode::Fit:           return "Fit";
		default:                         return "MatchWidth";
		}
	}
	static uint32 UIScaleModeFromName(const std::string &n)
	{
		if (n == "ConstantPixel") return UIScaleMode::ConstantPixel;
		if (n == "MatchHeight")   return UIScaleMode::MatchHeight;
		if (n == "Stretch")       return UIScaleMode::Stretch;
		if (n == "Fit")           return UIScaleMode::Fit;
		return UIScaleMode::MatchWidth;
	}
	static const char* UIStateName(const uint32 st)
	{
		switch (st)
		{
		case UIState::Hover:    return "Hover";
		case UIState::Pressed:  return "Pressed";
		case UIState::Disabled: return "Disabled";
		case UIState::Focused:  return "Focused";
		default:                return "Normal";
		}
	}
	static uint32 UIStateFromName(const std::string &n)
	{
		if (n == "Hover")    return UIState::Hover;
		if (n == "Pressed")  return UIState::Pressed;
		if (n == "Disabled") return UIState::Disabled;
		if (n == "Focused")  return UIState::Focused;
		return UIState::Normal;
	}

	// The five-state style table both a button and a checkbox carry. Only
	// states that actually override something are written, so an element
	// using the defaults stays a four-line entry rather than a table of
	// five values all equal to Normal.
	static json UIStatesToJson(UIButton* b)
	{
		json st = json::object();
		for (uint32 i = 0; i < UIState::Count; i++)
		{
			const UIStateStyle &ss = b->GetState(i);
			const bool hasOffset = (ss.offset.x != 0.f || ss.offset.y != 0.f);
			if (!ss.hasTint && !ss.hasTextColor && !hasOffset) continue;
			json e;
			if (ss.hasTint) e["tint"] = ToJson(ss.tint);
			if (ss.hasTextColor) e["textColor"] = ToJson(ss.textColor);
			if (hasOffset) e["offset"] = ToJson(ss.offset);
			st[UIStateName(i)] = e;
		}
		return st;
	}

	static void UIStatesFromJson(UIButton* b, const json &j)
	{
		if (j.find("states") == j.end() || !j["states"].is_object()) return;
		// A state present in the file but empty still clears the defaults
		// for that state, which is how "no press nudge" is expressed.
		for (uint32 i = 0; i < UIState::Count; i++) b->State(i) = UIStateStyle();
		for (json::const_iterator it = j["states"].begin(); it != j["states"].end(); ++it)
		{
			UIStateStyle &ss = b->State(UIStateFromName(it.key()));
			const json &e = it.value();
			if (e.find("tint") != e.end()) { ss.hasTint = true; ss.tint = Vec4FromJson(e["tint"]); }
			if (e.find("textColor") != e.end()) { ss.hasTextColor = true; ss.textColor = Vec4FromJson(e["textColor"]); }
			if (e.find("offset") != e.end()) ss.offset = Vec2FromJson(e["offset"]);
		}
	}

	static const char* UIAlignName(const uint32 a)
	{
		switch (a)
		{
		case UIAlign::Center: return "Center";
		case UIAlign::Right:  return "Right";
		default:              return "Left";
		}
	}
	static uint32 UIAlignFromName(const std::string &n)
	{
		if (n == "Center") return UIAlign::Center;
		if (n == "Right")  return UIAlign::Right;
		return UIAlign::Left;
	}
	static const char* UIVerticalAlignName(const uint32 a)
	{
		switch (a)
		{
		case UIVerticalAlign::Middle: return "Middle";
		case UIVerticalAlign::Bottom: return "Bottom";
		default:                      return "Top";
		}
	}
	static uint32 UIVerticalAlignFromName(const std::string &n)
	{
		if (n == "Middle") return UIVerticalAlign::Middle;
		if (n == "Bottom") return UIVerticalAlign::Bottom;
		return UIVerticalAlign::Top;
	}

	// Self-contained base64 - the vendored nlohmann::json 2.1.1 predates
	// that library's binary/base64 support (added in 3.8+), used to embed
	// raw bytes (Shader source text is already plain text and doesn't
	// need this; Texture::RawData does) for materials/textures with no
	// recoverable file path.
	static const char* kBase64Chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	static std::string Base64Encode(const std::vector<uchar> &data)
	{
		std::string out;
		out.reserve(((data.size() + 2) / 3) * 4);
		size_t i = 0;
		while (i + 2 < data.size())
		{
			uint32 n = (data[i] << 16) | (data[i + 1] << 8) | data[i + 2];
			out += kBase64Chars[(n >> 18) & 0x3F]; out += kBase64Chars[(n >> 12) & 0x3F];
			out += kBase64Chars[(n >> 6) & 0x3F]; out += kBase64Chars[n & 0x3F];
			i += 3;
		}
		size_t remaining = data.size() - i;
		if (remaining == 1)
		{
			uint32 n = data[i] << 16;
			out += kBase64Chars[(n >> 18) & 0x3F]; out += kBase64Chars[(n >> 12) & 0x3F]; out += "==";
		}
		else if (remaining == 2)
		{
			uint32 n = (data[i] << 16) | (data[i + 1] << 8);
			out += kBase64Chars[(n >> 18) & 0x3F]; out += kBase64Chars[(n >> 12) & 0x3F]; out += kBase64Chars[(n >> 6) & 0x3F]; out += "=";
		}
		return out;
	}
	static std::vector<uchar> Base64Decode(const std::string &in)
	{
		static int8_t table[256];
		static bool tableInit = false;
		if (!tableInit)
		{
			for (int i = 0; i < 256; i++) table[i] = -1;
			for (int i = 0; i < 64; i++) table[(unsigned char)kBase64Chars[i]] = (int8_t)i;
			tableInit = true;
		}
		std::vector<uchar> out;
		out.reserve((in.size() / 4) * 3);
		int32 val = 0, bits = -8;
		for (unsigned char c : in)
		{
			if (table[c] == -1) break; // padding '=' or terminator
			val = (val << 6) + table[c];
			bits += 6;
			if (bits >= 0)
			{
				out.push_back((uchar)((val >> bits) & 0xFF));
				bits -= 8;
			}
		}
		return out;
	}

	// Writes `key` (a path string) when the texture has one, else falls
	// back to `key+"Data"` (base64-embedded RawData) when that's the only
	// recoverable source, else writes nothing (same as before this phase
	// - a texture built from something else entirely, e.g. an FBO render
	// target repurposed as a material input, still can't be saved).
	static void SerializeTextureRef(json &parent, const std::string &key, Texture* t)
	{
		if (!t) return;
		if (!t->GetFilename().empty()) { parent[key] = RelativizeSceneAssetPath(t->GetFilename()); return; }
		if (!t->GetRawData().empty()) { parent[key + "Data"] = Base64Encode(t->GetRawData()); return; }
	}
	// Mirrors SerializeTextureRef - resolves either key, dedupes
	// path-based loads via textureCache (embedded-data loads always
	// create a fresh Texture, no natural dedup key). `outAssets`, if
	// non-NULL, records every Texture actually constructed (not cache
	// hits) - see LoadedSceneAssets.
	static std::shared_ptr<Texture> DeserializeTextureRef(const json &parent, const std::string &key, std::map<std::string, std::shared_ptr<Texture>> &textureCache, LoadedSceneAssets* outAssets, const bool shared = false);

	// ******************************* save *******************************

	static uint32 GetOrAddMaterial(IMaterial* mat, json &materialsArray, std::map<IMaterial*, uint32> &materialIdMap)
	{
		std::map<IMaterial*, uint32>::iterator found = materialIdMap.find(mat);
		if (found != materialIdMap.end()) return found->second;

		uint32 id = (uint32)materialsArray.size();
		json m;
		m["id"] = id;

		if (GenericShaderMaterial* gm = dynamic_cast<GenericShaderMaterial*>(mat))
		{
			m["kind"] = "generic";
			m["options"] = gm->GetOptions();
			m["color"] = ToJson(gm->GetColor());
			m["specular"] = ToJson(gm->GetSpecular());
			m["displacementHeight"] = gm->GetDisplacementHeight();
			m["reflectivity"] = gm->GetReflectivity();
			m["shininess"] = gm->GetShininess();
			m["metallic"] = gm->GetMetallic();
			m["roughness"] = gm->GetRoughness();
			m["ssrEnabled"] = gm->IsSSREnabled();
			if (gm->IsSSREnabled() && gm->GetSSRStrength() < 0.999f) m["ssrStrength"] = gm->GetSSRStrength();
			// (only where it is on: a scene saved before there was such a thing reads the same)
			if (gm->GetWetness() > 0.f || gm->GetPuddles() > 0.f)
			{
				m["wetness"] = gm->GetWetness(); m["puddles"] = gm->GetPuddles(); m["puddleSize"] = gm->GetPuddleSize();
			}
			if (gm->GetEmissionStrength() > 0.f)
			{
				const Vec3 e = gm->GetEmissionColor();
				m["emission"] = { e.x, e.y, e.z }; m["emissionStrength"] = gm->GetEmissionStrength();
				if (gm->GetEmissionUsesColorMap()) m["emissionUsesColorMap"] = true;
			}
			if (gm->GetAlbedoFloor() > 0.f) m["albedoFloor"] = gm->GetAlbedoFloor();
			if (gm->GetSubsurfaceStrength() > 0.f)
			{
				const Vec3 sc = gm->GetSubsurfaceColor();
				m["subsurface"] = gm->GetSubsurfaceStrength();
				m["subsurfaceColor"] = { sc.x, sc.y, sc.z };
			}

			// "uvScale": [x, y], "uvOffset": [x, y] - GenericShaderMaterial::SetUVTransform
			if (gm->GetUVScale() != Vec2(1.f, 1.f)) m["uvScale"] = { gm->GetUVScale().x, gm->GetUVScale().y };
			if (gm->GetUVOffset() != Vec2(0.f, 0.f)) m["uvOffset"] = { gm->GetUVOffset().x, gm->GetUVOffset().y };
			if (gm->GetColorMap() && gm->GetColorMap()->IsClampedToEdge()) m["clampMaps"] = true;
			SerializeTextureRef(m, "colorMap", gm->GetColorMap());
			SerializeTextureRef(m, "specularMap", gm->GetSpecularMap());
			SerializeTextureRef(m, "normalMap", gm->GetNormalMap());
			SerializeTextureRef(m, "displacementMap", gm->GetDisplacementMap());
			SerializeTextureRef(m, "envMap", gm->GetEnvMap());
			SerializeTextureRef(m, "refractMap", gm->GetRefractMap());
			m["alphaCutoff"] = gm->GetAlphaCutoff();
			if (gm->GetLightThrough() > 0.f) m["lightThrough"] = gm->GetLightThrough();
			if (gm->GetShadowLift() > 0.f) m["shadowLift"] = gm->GetShadowLift();
			// (an octahedral impostor's grid, radius and centre: SetImpostor)
			// (and its layout, w: the full sphere's, the depth atlas's - GenericShaderMaterial::SetImpostorDepth)
			if (gm->GetImpostor().w > 0.f) m["impostor"] = { gm->GetImpostor().x, gm->GetImpostor().y, gm->GetImpostor().z, gm->GetImpostor().w };
			// Sway for VertexWind materials (grass): strength, rate, frequency.
			if (gm->GetWind().x > 0.f)
				m["wind"] = gm->GetWind().w != 0.f
					? json::array({ gm->GetWind().x, gm->GetWind().y, gm->GetWind().z, gm->GetWind().w })
					: json::array({ gm->GetWind().x, gm->GetWind().y, gm->GetWind().z });
			SerializeTextureRef(m, "skyboxMap", gm->GetSkyboxMap());
			SerializeTextureRef(m, "metallicRoughnessMap", gm->GetMetallicRoughnessMap());
			SerializeTextureRef(m, "emissionMap", gm->GetEmissionMap());
		}
		else if (CustomShaderMaterial* cm = dynamic_cast<CustomShaderMaterial*>(mat))
		{
			if (cm->GetShaderFile().empty() && cm->GetSurfaceSource().empty())
			{
				m["kind"] = "unsupported";
				echo("WARNING: SceneSerializer - skipping a CustomShaderMaterial with neither a file nor a surface, saved as an unsupported placeholder");
			}
			else
			{
				m["kind"] = "custom";
				if (!cm->GetShaderFile().empty()) m["shaderFile"] = RelativizeSceneAssetPath(cm->GetShaderFile());
				if (!cm->GetSurfaceSource().empty()) m["surface"] = cm->GetSurfaceSource();

				// The shader alone is not the whole material: every texture
				// bound through AddSampler() used to be dropped here, so a
				// Material Editor material that samples e.g. uAlbedoTex came
				// back from a saved scene with that sampler unbound. In
				// Forward the per-fragment lighting still varied, which
				// disguised it; in Deferred the object shader only writes
				// albedo/normal to the G-buffer, so a constant albedo made
				// the whole mesh render as one flat colour.
				const std::vector<std::string> &names = cm->GetSamplerNames();
				if (!names.empty())
				{
					json samplers = json::array();
					for (size_t s = 0; s < names.size() && s < cm->textures.size(); s++)
					{
						json entry;
						entry["name"] = names[s];
						SerializeTextureRef(entry, "texture", cm->textures[s].get());
						// A map covering one surface exactly (a terrain
						// tile's splat map) must not wrap at its edges.
						if (cm->textures[s] && cm->textures[s]->IsClampedToEdge()) entry["clampMaps"] = true;
						if (cm->textures[s] && cm->textures[s]->IsDataMap()) entry["data"] = true;
						// Skip a sampler whose texture has neither a file nor
						// raw data - nothing to restore, and an entry with
						// only a name would rebind unit indices on load.
						if (entry.find("texture") == entry.end() && entry.find("textureData") == entry.end()) continue;
						samplers.push_back(entry);
					}
					if (!samplers.empty()) m["samplers"] = samplers;
				}

				const std::vector<std::string> params = cm->GetParameterNames();
				if (!params.empty())
				{
					json pj = json::object();
					for (const std::string &name : params)
					{
						const Vec4 v = cm->GetParameter(name);
						pj[name] = { { "vector", cm->IsVectorParameter(name) }, { "value", { v.x, v.y, v.z, v.w } } };
					}
					m["parameters"] = pj;
				}
			}
		}
		else
		{
			m["kind"] = "unsupported";
			echo("WARNING: SceneSerializer - skipping an unrecognized material type on save");
		}

		// Shared IMaterial fields - written regardless of kind.
		// The asset it came from, kept beside the inline data (which stays
		// complete - a game loads that and never reads the .mat). An editor
		// re-links objects to the live asset from this on load.
		if (!mat->GetAssetPath().empty()) m["asset"] = RelativizeSceneAssetPath(mat->GetAssetPath());
		m["opacity"] = mat->GetOpacity();
		m["transparent"] = mat->IsTransparent();
		m["cullFace"] = mat->GetCullFace();
		m["wireframe"] = mat->IsWireFrame();
		m["castingShadows"] = mat->IsCastingShadows();
		m["depthTest"] = mat->IsDepthTesting();
		m["depthWrite"] = mat->IsDepthWritting();
		m["blending"] = mat->IsBlendingEnabled();
		m["blendSFactor"] = mat->GetBlendingSFactor();
		m["blendDFactor"] = mat->GetBlendingDFactor();
		m["blendEquation"] = mat->GetBlendingEquation();
		m["depthBias"] = mat->IsDepthBiasEnabled();
		m["depthBiasFactor"] = mat->GetDepthBiasFactor();
		m["depthBiasUnits"] = mat->GetDepthBiasUnits();

		materialsArray.push_back(m);
		materialIdMap[mat] = id;
		return id;
	}

	// Only Primitive/Model renderables are supported - anything else
	// (Text, Decal) returns an empty/null json, caller skips.
	static json SerializeRenderable(Renderable* r)
	{
		json j;
		// A terrain tile: its settings, never its vertices - the heightmap
		// is the source, and the levels are rebuilt from it on load.
		if (Heightfield* hf = dynamic_cast<Heightfield*>(r))
		{
			const Heightfield::Source &src = hf->source;
			j["kind"] = "heightfield";
			j["heightmap"] = RelativizeSceneAssetPath(src.heightmap);
			if (!src.holes.empty()) j["holes"] = RelativizeSceneAssetPath(src.holes);
			j["size"] = hf->GetData() ? hf->GetData()->size : 0.f;
			j["heightScale"] = src.heightScale;
			j["heightOffset"] = src.heightOffset;
			j["skirt"] = src.skirt;
			json lods = json::array();
			for (size_t i = 0; i < src.levels.size(); i++)
				lods.push_back(json{ { "step", src.levels[i].step }, { "distance", src.levels[i].distance } });
			j["lods"] = lods;
			return j;
		}
		// Decal IS-A Model (Decal : public Model) - must be checked
		// first, or it'd fall into the generic Model branch below and be
		// rejected there (a Decal never has a real GetPath(), it's built
		// straight from an in-memory vertex list, not a file). DecalGeometry
		// (the projector that builds a Decal) has zero getters and
		// consumes a specific target RenderingMesh* with no stable
		// reference to re-find at load time - instead of that fragile
		// path, serialize the already-baked Decal's own vertex data
		// directly (same "inline the final vertices" pattern already
		// used for TriangleMesh/ConvexTriangleMesh physics shapes).
		// haveBones is inferred from whether tBonesID/tBonesWeight were
		// actually populated (Decal::Decal only fills them when its own
		// haveBones ctor arg was true) - no stored flag needed.
		if (Decal* decal = dynamic_cast<Decal*>(r))
		{
			if (decal->Geometries.empty()) { echo("WARNING: SceneSerializer - skipping an empty Decal"); return json(); }
			ModelGeometry* geom = dynamic_cast<ModelGeometry*>(decal->Geometries[0]);
			if (!geom) { echo("WARNING: SceneSerializer - skipping a Decal with an unexpected geometry type"); return json(); }
			bool haveBones = geom->tBonesID.size() == geom->tVertex.size() && !geom->tVertex.empty();
			j["kind"] = "decal";
			json verts = json::array();
			for (size_t i = 0; i < geom->tVertex.size(); i++)
			{
				json vj;
				vj["vertex"] = ToJson(geom->tVertex[i]);
				vj["normal"] = ToJson(geom->tNormal[i]);
				vj["uv"] = json::array({ geom->tTexcoord[i].x, geom->tTexcoord[i].y });
				if (haveBones)
				{
					vj["bonesID"] = ToJson(geom->tBonesID[i]);
					vj["bonesWeight"] = ToJson(geom->tBonesWeight[i]);
				}
				verts.push_back(vj);
			}
			j["vertices"] = verts;
			j["haveBones"] = haveBones;
			return j;
		}
		if (Text* text = dynamic_cast<Text*>(r))
		{
			if (!text->GetFont() || text->GetFont()->GetPath().empty())
			{
				echo("WARNING: SceneSerializer - skipping a Text with no recoverable font path");
				return json();
			}
			j["kind"] = "text";
			j["font"] = text->GetFont()->GetPath();
			j["fontSize"] = text->GetFont()->GetFontSize();
			j["text"] = text->GetText();
			j["charWidth"] = text->GetCharWidth();
			j["charHeight"] = text->GetCharHeight();
			if (!text->GetCharColors().empty())
			{
				json colors = json::array();
				for (size_t i = 0; i < text->GetCharColors().size(); i++) colors.push_back(ToJson(text->GetCharColors()[i]));
				j["charColors"] = colors;
			}
			else
			{
				j["color"] = ToJson(text->GetColor());
			}
			return j;
		}
		if (Model* model = dynamic_cast<Model*>(r))
		{
			if (model->GetPath().empty())
			{
				echo("WARNING: SceneSerializer - skipping a Model with no recoverable source path");
				return json();
			}
			j["kind"] = "model";
			j["path"] = RelativizeSceneAssetPath(model->GetPath());
			j["mergeMeshes"] = model->GetMergeMeshes();
			return j;
		}
		if (SimplifiedModel* simple = dynamic_cast<SimplifiedModel*>(r))
		{
			if (simple->GetPath().empty()) return json();
			j["kind"] = "simplified";
			j["path"] = RelativizeSceneAssetPath(simple->GetPath());
			j["ratio"] = simple->GetRatio();
			return j;
		}
		if (Primitive* prim = dynamic_cast<Primitive*>(r))
		{
			j["kind"] = "primitive";
			j["smooth"] = prim->IsSmooth();
			j["flip"] = prim->IsFlipped();
			j["tangentBitangent"] = prim->HasTangentBitangent();
			if (prim->GetTileMetres() > 0.f) j["uvMetres"] = prim->GetTileMetres();
			if (prim->Geometries.empty()) { json none; none["kind"] = "none"; return none; }
			if (ImpostorQuad* iq = dynamic_cast<ImpostorQuad*>(prim))
			{
				j["shape"] = "ImpostorQuad";
				j["radius"] = iq->GetRadius(); j["centre"] = iq->GetCentre();
				return j;
			}
			if (Card* card = dynamic_cast<Card*>(prim))
			{
				j["shape"] = "Card";
				j["left"] = card->GetLeft(); j["right"] = card->GetRight();
				j["bottom"] = card->GetBottom(); j["top"] = card->GetTop();
				j["crossed"] = card->IsCrossed();
				return j;
			}
			switch (prim->GetPrimitiveType())
			{
			case PrimitiveType::Cube:
			{
				Cube* s = static_cast<Cube*>(prim);
				j["shape"] = "Cube";
				j["width"] = s->GetWidth(); j["height"] = s->GetHeight(); j["depth"] = s->GetDepth();
				return j;
			}
			case PrimitiveType::Sphere:
			{
				Sphere* s = static_cast<Sphere*>(prim);
				j["shape"] = "Sphere";
				j["radius"] = s->GetRadius(); j["segmentsW"] = s->GetSegmentsW(); j["segmentsH"] = s->GetSegmentsH();
				j["halfSphere"] = s->IsHalfSphere();
				return j;
			}
			case PrimitiveType::Cone:
			{
				Cone* s = static_cast<Cone*>(prim);
				j["shape"] = "Cone";
				j["radius"] = s->GetRadius(); j["height"] = s->GetHeight();
				j["segmentsW"] = s->GetSegmentsW(); j["segmentsH"] = s->GetSegmentsH();
				j["openEnded"] = s->IsOpenEnded();
				return j;
			}
			case PrimitiveType::Cylinder:
			{
				Cylinder* s = static_cast<Cylinder*>(prim);
				j["shape"] = "Cylinder";
				j["radius"] = s->GetRadius(); j["height"] = s->GetHeight();
				j["segmentsW"] = s->GetSegmentsW(); j["segmentsH"] = s->GetSegmentsH();
				j["openEnded"] = s->IsOpenEnded();
				return j;
			}
			case PrimitiveType::Plane:
			{
				Plane* s = static_cast<Plane*>(prim);
				j["shape"] = "Plane";
				j["width"] = s->GetWidth(); j["height"] = s->GetHeight();
				if (s->GetSegments() > 1) j["segments"] = s->GetSegments();
				return j;
			}
			case PrimitiveType::Capsule:
			{
				Capsule* s = static_cast<Capsule*>(prim);
				j["shape"] = "Capsule";
				j["radius"] = s->GetRadius(); j["height"] = s->GetHeight();
				j["numRings"] = s->GetNumRings(); j["segmentsW"] = s->GetSegmentsW(); j["segmentsH"] = s->GetSegmentsH();
				return j;
			}
			case PrimitiveType::Torus:
			{
				Torus* s = static_cast<Torus*>(prim);
				j["shape"] = "Torus";
				j["radius"] = s->GetRadius(); j["tube"] = s->GetTube();
				j["segmentsW"] = s->GetSegmentsW(); j["segmentsH"] = s->GetSegmentsH();
				return j;
			}
			case PrimitiveType::TorusKnot:
			{
				TorusKnot* s = static_cast<TorusKnot*>(prim);
				j["shape"] = "TorusKnot";
				j["radius"] = s->GetRadius(); j["tube"] = s->GetTube();
				j["segmentsW"] = s->GetSegmentsW(); j["segmentsH"] = s->GetSegmentsH();
				j["p"] = s->GetP(); j["q"] = s->GetQ(); j["heightScale"] = s->GetHeightScale();
				return j;
			}
			case PrimitiveType::Tree:
			{
				// (a grown tree is its species, seed, part and detail: the mesh is made again on load)
				TreeMesh* s = static_cast<TreeMesh*>(prim);
				j["shape"] = "Tree";
				j["species"] = TreeMesh::SpeciesName(s->GetSpecies()); j["seed"] = s->GetSeed();
				j["part"] = s->GetPart() == TreePart::Leaves ? "leaves" : "wood"; j["detail"] = s->GetDetail();
				if (s->GetSprays() > 1) j["sprays"] = s->GetSprays();
				return j;
			}
			case PrimitiveType::GrassTuft:
			{
				GrassTuft* s = static_cast<GrassTuft*>(prim);
				j["shape"] = "GrassTuft";
				j["blades"] = s->GetBlades(); j["height"] = s->GetHeight(); j["spread"] = s->GetSpread(); j["seed"] = s->GetSeed(); j["bladeWidth"] = s->GetWidth();
				j["base"] = { s->GetBaseColour().x, s->GetBaseColour().y, s->GetBaseColour().z };
				j["tip"] = { s->GetTipColour().x, s->GetTipColour().y, s->GetTipColour().z };
				j["flowers"] = s->GetFlowers();
				j["flower"] = { s->GetFlowerColour().x, s->GetFlowerColour().y, s->GetFlowerColour().z };
				return j;
			}
			default:
				echo("WARNING: SceneSerializer - skipping an unrecognized Primitive subtype on save");
				return json();
			}
		}
		echo("WARNING: SceneSerializer - skipping an unrecognized Renderable type (only Primitive/Model shapes are supported)");
		return json();
	}

	// Extracted so PhysicsVehicle's chassis (an orphan IPhysicsComponent*,
	// never itself added to a GameObject - see the Vehicle case below) can
	// reuse the exact same shape-dispatch logic a tree-attached Physics
	// component uses, nested under "chassis" instead of written as its
	// own top-level component.
	static json SerializePhysicsShape(IPhysicsComponent* pc)
	{
		json j;
		if (!pc) return json();
		j["mass"] = pc->GetMass();
		j["ghost"] = pc->IsGhost();
		switch (pc->GetShape())
		{
		case CollisionShapes::Box:
		{
			PhysicsBox* s = static_cast<PhysicsBox*>(pc);
			j["type"] = "Physics"; j["shape"] = "Box";
			j["width"] = s->GetWidth(); j["height"] = s->GetHeight(); j["depth"] = s->GetDepth();
			return j;
		}
		case CollisionShapes::Sphere:
		{
			PhysicsSphere* s = static_cast<PhysicsSphere*>(pc);
			j["type"] = "Physics"; j["shape"] = "Sphere";
			j["radius"] = s->GetRadius();
			return j;
		}
		case CollisionShapes::Capsule:
		{
			PhysicsCapsule* s = static_cast<PhysicsCapsule*>(pc);
			j["type"] = "Physics"; j["shape"] = "Capsule";
			j["radius"] = s->GetRadius(); j["height"] = s->GetHeight();
			return j;
		}
		case CollisionShapes::Cone:
		{
			PhysicsCone* s = static_cast<PhysicsCone*>(pc);
			j["type"] = "Physics"; j["shape"] = "Cone";
			j["radius"] = s->GetRadius(); j["height"] = s->GetHeight();
			return j;
		}
		case CollisionShapes::Cylinder:
		{
			PhysicsCylinder* s = static_cast<PhysicsCylinder*>(pc);
			j["type"] = "Physics"; j["shape"] = "Cylinder";
			j["radius"] = s->GetRadius(); j["height"] = s->GetHeight();
			return j;
		}
		case CollisionShapes::StaticPlane:
		{
			PhysicsStaticPlane* s = static_cast<PhysicsStaticPlane*>(pc);
			j["type"] = "Physics"; j["shape"] = "StaticPlane";
			j["normal"] = ToJson(s->GetNormal()); j["constant"] = s->GetConstant();
			return j;
		}
		case CollisionShapes::ConvexHull:
		{
			PhysicsConvexHull* s = static_cast<PhysicsConvexHull*>(pc);
			j["type"] = "Physics"; j["shape"] = "ConvexHull";
			json pts = json::array();
			for (size_t i = 0; i < s->GetPoints().size(); i++) pts.push_back(ToJson(s->GetPoints()[i]));
			j["points"] = pts;
			return j;
		}
		case CollisionShapes::ConvexTriangleMesh:
		case CollisionShapes::TriangleMesh:
		{
			const std::vector<unsigned>* index; const std::vector<Vec3>* vertex;
			if (pc->GetShape() == CollisionShapes::ConvexTriangleMesh)
			{
				PhysicsConvexTriangleMesh* s = static_cast<PhysicsConvexTriangleMesh*>(pc);
				index = &s->GetIndexData(); vertex = &s->GetVertexData();
				j["shape"] = "ConvexTriangleMesh";
			}
			else
			{
				PhysicsTriangleMesh* s = static_cast<PhysicsTriangleMesh*>(pc);
				index = &s->GetIndexData(); vertex = &s->GetVertexData();
				j["shape"] = "TriangleMesh";
				// A collider made from the object's own model is rebuilt
				// from it on load, like a terrain tile's height field.
				if (s->IsFromRenderable())
				{
					j["type"] = "Physics";
					j["source"] = "renderable";
					return j;
				}
			}
			j["type"] = "Physics";
			json idx = json::array();
			for (size_t i = 0; i < index->size(); i++) idx.push_back((*index)[i]);
			json vtx = json::array();
			for (size_t i = 0; i < vertex->size(); i++) vtx.push_back(ToJson((*vertex)[i]));
			j["indices"] = idx; j["vertices"] = vtx;
			return j;
		}
		case CollisionShapes::HeightFieldTerrain:
		{
			// Rebuilt on load from the terrain tile on the same object.
			j["type"] = "Physics"; j["shape"] = "HeightField";
			return j;
		}
		case CollisionShapes::MultipleSphere:
		{
			PhysicsMultipleSphere* s = static_cast<PhysicsMultipleSphere*>(pc);
			j["type"] = "Physics"; j["shape"] = "MultipleSphere";
			json pos = json::array();
			for (size_t i = 0; i < s->GetPositions().size(); i++) pos.push_back(ToJson(s->GetPositions()[i]));
			json rad = json::array();
			for (size_t i = 0; i < s->GetRadius().size(); i++) rad.push_back(s->GetRadius()[i]);
			j["positions"] = pos; j["radii"] = rad;
			return j;
		}
		default:
			// HeightFieldTerrain/Ghost-as-shape - not emitted, see
			// VULKAN_ROADMAP.md's non-goals list (no working
			// HeightFieldTerrain implementation exists anywhere in the
			// engine to serialize in the first place).
			echo("WARNING: SceneSerializer - skipping a physics component with an unsupported shape type");
			return json();
		}
	}

// Volumetric scattering round-trips for point and spot lights - see
// ILightComponent::SetVolumetricScattering(). Written unconditionally so a
// saved scene always states it; read only when present, so every existing
// scene keeps the 0 default and behaves exactly as before.
static void WriteVolumetric(json &j, ILightComponent *l)
{
	j["volumetricScattering"] = l->GetVolumetricScattering();
	j["volumetricAnisotropy"] = l->GetVolumetricAnisotropy();
	j["volumetricSteps"] = l->GetVolumetricSteps();
}

static void ReadVolumetric(const json &j, ILightComponent *l)
{
	if (j.find("volumetricScattering") != j.end())
		l->SetVolumetricScattering(j.value("volumetricScattering", 0.0f));
	if (j.find("volumetricAnisotropy") != j.end())
		l->SetVolumetricAnisotropy(j.value("volumetricAnisotropy", 0.6f));
	if (j.find("volumetricSteps") != j.end())
		l->SetVolumetricSteps(j.value("volumetricSteps", 32u));
}

#ifdef LUA_BINDINGS
	// What is set of what a script offers (ScriptProperty), by name - as a scene keeps it.
	static json ScriptPropertiesJson(const LuaComponent &lc)
	{
		json set = json::object();
		for (size_t p = 0; p < lc.properties.size(); p++)
		{
			const ScriptProperty &sp = lc.properties[p];
			// (only what was set: what is still the script's own value is the script's to change)
			if (sp.IsDefault()) continue;
			switch (sp.kind)
			{
			case ScriptProperty::Number: set[sp.name] = sp.v[0]; break;
			case ScriptProperty::Integer: set[sp.name] = (int64_t)std::llround((double)sp.v[0]); break;
			case ScriptProperty::Boolean: set[sp.name] = sp.v[0] != 0.f; break;
			case ScriptProperty::Vector2: set[sp.name] = { sp.v[0], sp.v[1] }; break;
			case ScriptProperty::Vector3: case ScriptProperty::Color3: set[sp.name] = { sp.v[0], sp.v[1], sp.v[2] }; break;
			case ScriptProperty::Vector4: case ScriptProperty::Color4: set[sp.name] = { sp.v[0], sp.v[1], sp.v[2], sp.v[3] }; break;
			default: set[sp.name] = sp.s; break;
			}
		}
		return set;
	}
	// ... and taken up again: each value given to the property of that name, where it is of its kind.
	static void TakeScriptPropertiesJson(LuaComponent &lc, const json &set)
	{
		if (!set.is_object()) return;
		for (size_t p = 0; p < lc.properties.size(); p++)
		{
			ScriptProperty &sp = lc.properties[p];
			json::const_iterator at = set.find(sp.name);
			if (at == set.end()) continue;
			const json &val = *at;
			switch (sp.kind)
			{
			case ScriptProperty::Number: case ScriptProperty::Integer: if (val.is_number()) sp.v[0] = val.get<f32>(); break;
			case ScriptProperty::Boolean: if (val.is_boolean()) sp.v[0] = val.get<bool>() ? 1.f : 0.f; break;
			case ScriptProperty::String: case ScriptProperty::Asset: case ScriptProperty::Object: if (val.is_string()) sp.s = val.get<std::string>(); break;
			case ScriptProperty::Options: if (val.is_string() && std::find(sp.options.begin(), sp.options.end(), val.get<std::string>()) != sp.options.end()) sp.s = val.get<std::string>(); break;
			default:
				if (val.is_array())
					for (size_t c = 0; c < val.size() && c < 4; c++) if (val[c].is_number()) sp.v[c] = val[c].get<f32>();
				break;
			}
		}
	}
	std::string SceneSerializer::ScriptPropertiesText(const LuaComponent &script)
	{
		const json set = ScriptPropertiesJson(script);
		return set.empty() ? std::string() : set.dump();
	}
	void SceneSerializer::TakeScriptPropertiesText(LuaComponent &script, const std::string &text)
	{
		if (text.empty()) return;
		json set = json::parse(text, NULL, false);
		if (set.is_discarded()) return;
		TakeScriptPropertiesJson(script, set);
		script.ApplyProperties();
	}
#endif

	static json SerializeComponent(IComponent* c, json &materialsArray, std::map<IMaterial*, uint32> &materialIdMap, sol::state* lua)
	{
		json j;
		// Replication settings only - ids, owners and variables are runtime.
		if (NetworkIdentity* ni = dynamic_cast<NetworkIdentity*>(c))
		{
			j["type"] = "NetworkIdentity";
			if (!ni->prefab.empty()) j["prefab"] = ni->prefab;
			if (ni->relevance > 0.f) j["relevance"] = ni->relevance;
			if (ni->priority != 1.f) j["priority"] = ni->priority;
			if (!ni->syncTransform) j["syncTransform"] = false;
			if (ni->predicted) j["predicted"] = true;
			j["hitRadius"] = ni->hitRadius;
			j["hitHeight"] = ni->hitHeight;
			return j;
		}
		// The terrain's settings and its tile template. Its tiles are
		// transient children it makes again on load.
		if (TerrainComponent* tc = dynamic_cast<TerrainComponent*>(c))
		{
			const TerrainComponent::Settings &s = tc->GetSettings();
			j["type"] = "Terrain";
			j["directory"] = s.directory;
			j["tilesX"] = s.tilesX;
			j["tilesZ"] = s.tilesZ;
			j["tileSize"] = s.tileSize;
			j["loadRadius"] = s.loadRadius;
			j["unloadRadius"] = s.unloadRadius;
			j["viewDistance"] = s.viewDistance;
			j["overviewSamples"] = s.overviewSamples;
			j["caveVoxel"] = s.caveVoxel;
			if (!s.caveMaterial.empty())
			{
				try { j["caveMaterial"] = json::parse(s.caveMaterial); }
				catch (const std::exception&) {}
			}
			if (!s.distantMaterial.empty())
			{
				try { j["distantMaterial"] = json::parse(s.distantMaterial); }
				catch (const std::exception&) {}
			}
			try { j[kTerrainTemplateKey] = json::parse(s.tileTemplate); }
			catch (const std::exception&) { j[kTerrainTemplateKey] = json::object(); }
			return j;
		}
		// The layers' settings, never their instances: those regrow from
		// the tile on load (and their blocks are transient, not saved).
		if (FoliageComponent* fc = dynamic_cast<FoliageComponent*>(c))
		{
			j["type"] = "Foliage";
			json layers = json::array();
			for (size_t l = 0; l < fc->GetLayers().size(); l++)
			{
				const FoliageComponent::Layer &layer = fc->GetLayers()[l];
				json lj = FoliageSpecToJson(layer.spec);
				if (layer.mesh) lj["mesh"] = SerializeRenderable(layer.mesh.get());
				if (layer.material) lj["material"] = GetOrAddMaterial(layer.material.get(), materialsArray, materialIdMap);
				if (layer.lodMesh) lj["lodMesh"] = SerializeRenderable(layer.lodMesh.get());
				if (layer.lodMaterial) lj["lodMaterial"] = GetOrAddMaterial(layer.lodMaterial.get(), materialsArray, materialIdMap);
				layers.push_back(lj);
			}
			j["layers"] = layers;
			return j;
		}
		switch (c->GetComponentType())
		{
		case ComponentType::RenderingComponent:
		{
			RenderingComponent* rc = dynamic_cast<RenderingComponent*>(c);
			// Only LOD 0's renderable is recoverable (AddLOD() never
			// updates the single shared `renderable` field - see
			// VULKAN_ROADMAP.md's Scene serialization section) - a
			// documented v1 simplification, not a bug.
			// A 2D character rebuilds its own geometry from its .p3d2d, so
			// there is no renderable or single material worth recording -
			// and the checks below, which exist for components whose geometry
			// cannot be reconstructed, would otherwise throw the whole
			// character away on save.
			const bool isCharacter2D = rc->IsCharacter2D();
			// A tilemap is in the same position for the same reason - its
			// geometry is generated, not described. See OwnerHasTileMap2D.
			const bool isTileMap2D = OwnerHasTileMap2D(c);
			const bool isGenerated = isCharacter2D || isTileMap2D;
			// A sprite's or a sprite batch's: not written - see
			// OwnerDrawsSprites.
			if (!isGenerated && OwnerDrawsSprites(c)) return json();

			json renderableJson;
			IMaterial* mat = NULL;
			if (!isGenerated)
			{
				// Only LOD 0's renderable is recoverable (AddLOD() never
				// updates the single shared `renderable` field - see
				// VULKAN_ROADMAP.md's Scene serialization section) - a
				// documented v1 simplification, not a bug.
				renderableJson = SerializeRenderable(rc->GetRenderable());
				if (renderableJson.is_null()) return json();
				if (rc->GetMeshes(0).empty()) return json();
				mat = rc->GetMeshes(0)[0]->Material.get();
				if (!mat) return json();
			}

			j["type"] = "RenderingComponent";
			j["cullTest"] = rc->IsCullTesting();
			j["castingShadows"] = rc->IsCastingShadows();
			if (rc->GetShadowDistance() > 0.f) j["shadowDistance"] = rc->GetShadowDistance();
			// (a model drawn with its package's materials says "reflections" if they were all given them)
			if (dynamic_cast<Model*>(rc->GetRenderable()) != NULL && !rc->GetMeshes(0).empty())
			{
				bool all = true;
				f32 strength = 1.f;
				const std::vector<RenderingMesh*> &ms = rc->GetMeshes(0);
				for (size_t m = 0; m < ms.size() && all; m++)
				{
					GenericShaderMaterial* g = ms[m] ? dynamic_cast<GenericShaderMaterial*>(ms[m]->Material.get()) : NULL;
					all = g && g->IsSSREnabled();
					if (all) strength = g->GetSSRStrength();
				}
				if (all) j["reflections"] = strength < 0.999f ? json(strength) : json(true);
				GenericShaderMaterial* g0 = dynamic_cast<GenericShaderMaterial*>(ms[0] ? ms[0]->Material.get() : NULL);
				if (g0 && (g0->GetWetness() > 0.f || g0->GetPuddles() > 0.f))
				{
					j["wetness"] = g0->GetWetness(); j["puddles"] = g0->GetPuddles(); j["puddleSize"] = g0->GetPuddleSize();
				}
				// (each of its surfaces that gives off light, by the model's own name for it - once each)
				json emission = json::array();
				std::set<std::string> named;
				for (size_t m = 0; m < ms.size(); m++)
				{
					GenericShaderMaterial* g = ms[m] ? dynamic_cast<GenericShaderMaterial*>(ms[m]->Material.get()) : NULL;
					if (!g || g->GetEmissionStrength() <= 0.f || !ms[m]->Geometry) continue;
					const std::string &name = ms[m]->Geometry->materialProperties.Name;
					if (!named.insert(name).second) continue;
					const Vec3 c = g->GetEmissionColor();
					json e = { { "material", name }, { "color", { c.x, c.y, c.z } }, { "strength", g->GetEmissionStrength() } };
					if (g->GetEmissionUsesColorMap()) e["usesColorMap"] = true;
					emission.push_back(e);
				}
				if (!emission.empty()) j["emission"] = emission;
			}
			if (!isGenerated)
			{
				j["material"] = GetOrAddMaterial(mat, materialsArray, materialIdMap);
				j["renderable"] = renderableJson;
				if (rc->GetShadowDetail() > 0.f) j["shadowDetail"] = rc->GetShadowDetail();
				// (a shape of its own to cast the shadow from - a far tree for a near one)
				else if (rc->GetShadowRenderable() && dynamic_cast<Primitive*>(rc->GetShadowRenderable().get()) != NULL)
				{
					const json sr = SerializeRenderable(rc->GetShadowRenderable().get());
					if (!sr.is_null()) j["shadowRenderable"] = sr;
				}
				// (the further levels of detail: see the loader)
				if (rc->HasLOD() && renderableJson.value("kind", std::string()) != "heightfield")
				{
					const std::vector<std::shared_ptr<Renderable> > levels = rc->GetLODRenderables();
					const std::vector<f32> &reach = rc->GetLODDistances();
					json lods = json::array();
					for (size_t l = 1; l < levels.size() && l - 1 < reach.size(); l++)
					{
						if (!levels[l] || rc->GetMeshes((uint32)l).empty() || !rc->GetMeshes((uint32)l)[0]->Material) continue;
						if (rc->IsAutomaticImpostorLevel((uint32)l)) continue;     // (made by the engine at run time, from a temporary cache: saved, the scene pointed at files that go away - black triangles in every tree)
						const json lr = SerializeRenderable(levels[l].get());
						if (lr.is_null()) continue;
						json e;
						e["distance"] = reach[l - 1];
						e["renderable"] = lr;
						if (rc->LODUsesOwnMaterials((uint32)l)) e["ownMaterials"] = true;
						else e["material"] = GetOrAddMaterial(rc->GetMeshes((uint32)l)[0]->Material.get(), materialsArray, materialIdMap);
						lods.push_back(e);
					}
					if (!lods.empty()) j["lods"] = lods;
				}
			}
			if (isTileMap2D) j["tileMap2D"] = true;

			// A 2D character. The scene stores the ASSET it came from and
			// which clip it starts on - nothing else. Bones, artwork and
			// clips belong to the .p3d2d (see Character2DAsset.h); a scene
			// that carried its own copy of them would silently diverge from
			// the file every other scene loads.
			if (rc->IsCharacter2D())
			{
				j["character2D"] = rc->GetCharacter2DPath();
				if (!rc->GetAutoPlayClip().empty())
				{
					j["autoPlay2D"] = rc->GetAutoPlayClip();
					j["autoPlay2DLoop"] = rc->IsAutoPlayLooping();
				}
			}

			// Pivot, normalized over the geometry's bounds. Stored normalized
			// rather than as the matrix so it survives the geometry changing
			// size - a sprite re-pointed at a taller texture keeps its
			// "bottom edge" pivot instead of drifting into the middle.
			// Not for a character: mesh 0's Pivot there is a BONE transform
			// written every frame, not an authored pivot, so storing it would
			// bake one frame of the animation into the scene file.
			if (!isCharacter2D)
			{
				std::vector<RenderingMesh*> &pmeshes = rc->GetMeshes();
				Renderable* prnd = rc->GetRenderable();
				if (!pmeshes.empty() && pmeshes[0] && prnd)
				{
					const Vec3 pmn = prnd->GetBoundingMinValue();
					const Vec3 pmx = prnd->GetBoundingMaxValue();
					const f32 pw = pmx.x - pmn.x, ph = pmx.y - pmn.y;
					const Vec3 poff = pmeshes[0]->Pivot.GetTranslation();
					if (pw > 0.0001f && ph > 0.0001f
						&& (fabsf(poff.x) > 0.0001f || fabsf(poff.y) > 0.0001f))
					{
						j["pivot"] = { (double)(((-poff.x) - pmn.x) / pw),
						               (double)(((-poff.y) - pmn.y) / ph) };
					}
				}
			}

			// Optional skeleton animation, only present if
			// SetActiveSkeletonAnimation() was ever called for this
			// component (automatic, from SkeletonAnimationInstance's own
			// constructor - see RenderingComponent.h's comment). Zero
			// effect on components that don't use skeleton animation.
			// Skipped for a 2D character: its skeleton and its clips come from
			// its .p3d2d, so this block would write an empty record that says
			// nothing and, on load, would build a second SkeletonAnimation
			// beside the one the character already has.
			SkeletonAnimationInstance* inst = isCharacter2D ? NULL
				: static_cast<SkeletonAnimationInstance*>(rc->GetActiveSkeletonAnimation());
			if (inst)
			{
				json sa;
				// Both: "path" stays for older scene files / single-file
				// animations, "paths" is the real one - a SkeletonAnimation
				// concatenates every LoadAnimation() file into one clip list
				// and a saved Play(id) indexes into that concatenation, so
				// dropping all but the last path made those ids meaningless.
				sa["path"] = RelativizeSceneAssetPath(inst->GetOwner()->GetPath());
				json pathsArr = json::array();
				const std::vector<std::string> &paths = inst->GetOwner()->GetPaths();
				for (size_t pi = 0; pi < paths.size(); ++pi)
					pathsArr.push_back(RelativizeSceneAssetPath(paths[pi]));
				sa["paths"] = pathsArr;
				json playing = json::array();
				for (uint32 order = 0; order < inst->GetNumberPlayingAnimations(); order++)
				{
					json pj;
					const uint32 clipID = inst->GetAnimationID(order);
					pj["id"] = clipID;
					// Save the clip's stable identity alongside the index.
					// The index alone is positional - deleting a clip from
					// the .p3da renumbers every later one, and this scene
					// would then quietly play the wrong animation. "id" stays
					// for scenes read by older builds and as the last-resort
					// fallback on load.
					const std::string &clipGuid = inst->GetOwner()->GetAnimationGuid(clipID);
					if (!clipGuid.empty()) pj["guid"] = BytesToHex(clipGuid);
					const std::string &clipName = inst->GetOwner()->GetAnimationName(clipID);
					if (!clipName.empty()) pj["name"] = clipName;
					pj["startTimeProgress"] = inst->GetAnimationStartTimeProgress(order);
					pj["currentTime"] = inst->GetAnimationCurrentTime(order);
					pj["speed"] = inst->GetAnimationSpeed(order);
					pj["scale"] = inst->GetAnimationScale(order);
					pj["paused"] = inst->IsPaused(order);
					std::string layer = inst->GetAnimationLayerName(order);
					if (!layer.empty()) pj["layer"] = layer;
					playing.push_back(pj);
				}
				sa["playing"] = playing;
				json layers = json::array();
				for (uint32 li = 0; li < inst->GetNumberLayers(); li++)
				{
					json lj;
					lj["name"] = inst->GetLayerName(li);
					json bones = json::array();
					const std::map<StringID, Bone> &skel = rc->GetSkeleton();
					for (int32 boneID : inst->GetLayerAffectedBoneIDs(li))
					{
						for (std::map<StringID, Bone>::const_iterator bi = skel.begin(); bi != skel.end(); ++bi)
							if (bi->second.self == boneID) { bones.push_back(bi->second.name); break; }
					}
					lj["bones"] = bones;
					layers.push_back(lj);
				}
				sa["layers"] = layers;
				j["skeletonAnimation"] = sa;
			}

			// Optional texture animation - opt-in only (see
			// RenderingComponent.h's SetActiveTextureAnimation comment -
			// unlike skeleton animation there's no automatic engine-level
			// link, a caller must have called this explicitly).
			if (TextureAnimationInstance* tinst = static_cast<TextureAnimationInstance*>(rc->GetActiveTextureAnimation()))
			{
				json ta;
				TextureAnimation* owner = tinst->GetOwner();
				json frames = json::array();
				bool allFramesRecoverable = true;
				for (uint32 i = 0; i < owner->GetNumberFrames(); i++)
				{
					Texture* f = owner->GetFrame(i);
					json fj;
					SerializeTextureRef(fj, "tex", f);
					if (fj.find("tex") == fj.end() && fj.find("texData") == fj.end()) { allFramesRecoverable = false; break; }
					frames.push_back(fj);
				}
				if (allFramesRecoverable && !frames.empty())
				{
					ta["frames"] = frames;
					ta["fps"] = tinst->GetFrameSpeed();
					ta["paused"] = tinst->IsPaused();
					ta["looping"] = tinst->IsLooping();
					ta["yoyo"] = tinst->IsYoyo();
					ta["repeat"] = tinst->GetRepeat();
					ta["reverse"] = tinst->IsReverse();
					ta["currentFrame"] = tinst->GetFrame();
					j["textureAnimation"] = ta;
				}
				else echo("WARNING: SceneSerializer - skipping a RenderingComponent's texture animation, one or more frame textures has no recoverable source");
			}
			return j;
		}
		case ComponentType::ParticleSystem:
		{
			ParticleSystem* ps = dynamic_cast<ParticleSystem*>(c);
			const ParticleSystemDesc &d = ps->GetDesc();
			j["type"] = "ParticleSystem";
			j["maxParticles"] = d.maxParticles;
			SerializeTextureRef(j, "texture", d.texture.get());
			j["looping"] = d.looping;
			j["emissionRate"] = d.emissionRate;
			j["burstCount"] = d.burstCount;
			j["minLifetime"] = d.minLifetime;
			j["maxLifetime"] = d.maxLifetime;
			j["direction"] = ToJson(d.direction);
			j["spreadAngle"] = d.spreadAngle;
			j["minSpeed"] = d.minSpeed;
			j["maxSpeed"] = d.maxSpeed;
			j["gravity"] = ToJson(d.gravity);
			j["damping"] = d.damping;
			if (d.collide2D)
			{
				j["collide2D"] = true;
				j["bounce"] = d.bounce;
				if (d.collisionMask != 0xFFFFFFFFu) j["collisionMask"] = d.collisionMask;
			}
			j["startSize"] = d.startSize;
			j["endSize"] = d.endSize;
			j["sizeRandomJitter"] = d.sizeRandomJitter;
			j["startColor"] = ToJson(d.startColor);
			j["endColor"] = ToJson(d.endColor);
			j["fadeInFraction"] = d.fadeInFraction;
			j["softness"] = d.softness;
			if (d.gpuSimulation) j["gpuSimulation"] = true;
			if (d.turbulence > 0.f) { j["turbulence"] = d.turbulence; j["turbulenceScale"] = d.turbulenceScale; }
			if (d.collideFloor) { j["collideFloor"] = true; j["floorHeight"] = d.floorHeight; j["bounce"] = d.bounce; }
			if (d.stretch > 0.f) j["stretch"] = d.stretch;
			if (ps->IsLit()) { j["lit"] = true; j["forwardScatter"] = ps->GetForwardScatter(); }
			j["fadeOutFraction"] = d.fadeOutFraction;
			j["minRotationSpeed"] = d.minRotationSpeed;
			j["maxRotationSpeed"] = d.maxRotationSpeed;
			j["blendMode"] = d.blendMode;
			// Omitted by anything written before easing existed; the reader
			// defaults them to linear, which is what those scenes played.
			j["sizeEase"] = (int)d.sizeEase;
			j["colorEase"] = (int)d.colorEase;
			j["boundingSphereRadius"] = d.boundingSphereRadius;
			return j;
		}
		case ComponentType::Animator:
		{
			AnimatorComponent* an = dynamic_cast<AnimatorComponent*>(c);
			j["type"] = "Animator";
			if (!an->GetControllerPath().empty()) j["controller"] = RelativizeSceneAssetPath(an->GetControllerPath());
			return j;
		}
		case ComponentType::CharacterController:
		{
			CharacterController* cc = dynamic_cast<CharacterController*>(c);
			j["type"] = "CharacterController";
			j["radius"] = cc->GetRadius(); j["height"] = cc->GetHeight(); j["stepHeight"] = cc->GetStepHeight();
			j["maxSlope"] = cc->GetMaxSlope(); j["gravity"] = cc->GetGravity();
			return j;
		}
		case ComponentType::ReflectionProbe:
		{
			ReflectionProbe* rp = dynamic_cast<ReflectionProbe*>(c);
			j["type"] = "ReflectionProbe";
			const Vec3 e = rp->GetExtents();
			j["extents"] = { e.x, e.y, e.z };
			j["blend"] = rp->GetBlend();
			return j;
		}
		case ComponentType::Tween:
		{
			TweenComponent* tw = dynamic_cast<TweenComponent*>(c);
			j["type"] = "Tween";
			j["property"] = TweenComponent::PropertyName(tw->GetProperty());
			const Vec4 &to = tw->GetTo();
			nlohmann::json tj = nlohmann::json::array();
			const f32 all[4] = { to.x, to.y, to.z, to.w };
			for (uint32 i = 0; i < TweenComponent::PropertyComponents(tw->GetProperty()); i++) tj.push_back(all[i]);
			j["to"] = tj;
			j["relative"] = tw->GetRelative();
			j["duration"] = tw->GetDuration(); j["delay"] = tw->GetDelay();
			j["ease"] = tw->GetEase();
			j["repeat"] = tw->GetRepeat(); j["yoyo"] = tw->GetYoyo();
			j["playOnStart"] = tw->GetPlayOnStart(); j["realTime"] = tw->GetRealTime();
			return j;
		}
		case ComponentType::NavAgent:
		{
			NavAgentComponent* na = dynamic_cast<NavAgentComponent*>(c);
			j["type"] = "NavAgent";
			j["speed"] = na->GetMaxSpeed(); j["radius"] = na->GetRadius(); j["acceleration"] = na->GetAcceleration();
			j["stoppingDistance"] = na->GetStoppingDistance(); j["faceMovement"] = na->GetFaceMovement();
			j["yawOffset"] = na->GetYawOffset(); j["turnSpeed"] = na->GetTurnSpeed();
			return j;
		}
		case ComponentType::Cloth:
		{
			ClothComponent* cl = dynamic_cast<ClothComponent*>(c);
			j["type"] = "Cloth";
			nlohmann::json pins = nlohmann::json::array();
			for (const std::pair<std::string, f32> &ps : cl->GetPinSides()) pins.push_back({ {"side", ps.first}, {"band", ps.second} });
			j["pins"] = pins;
			j["stretch"] = cl->GetStretch(); j["bend"] = cl->GetBend(); j["damping"] = cl->GetDamping(); j["density"] = cl->GetDensity();
			j["thickness"] = cl->GetThickness(); j["friction"] = cl->GetFriction(); j["drag"] = cl->GetDrag();
			j["substeps"] = cl->GetSubsteps(); j["turbulence"] = cl->GetTurbulence();
			j["gravity"] = { cl->GetGravity().x, cl->GetGravity().y, cl->GetGravity().z };
			j["wind"] = { cl->GetWind().x, cl->GetWind().y, cl->GetWind().z };
			j["ground"] = cl->HasGround(); j["groundY"] = cl->GetGroundY();
			nlohmann::json cols = nlohmann::json::array();
			static const char* kSpaces[] = { "world", "object", "parent" };
			for (const ClothComponent::Collider &co : cl->GetColliders())
			{
				nlohmann::json cj = { {"radius", co.radius}, {"space", kSpaces[co.space < 3 ? co.space : 0]} };
				cj["a"] = { co.a.x, co.a.y, co.a.z };
				if (co.capsule) cj["b"] = { co.b.x, co.b.y, co.b.z };
				cols.push_back(cj);
			}
			j["colliders"] = cols;
			return j;
		}
		case ComponentType::IK:
		{
			IKComponent* ik = dynamic_cast<IKComponent*>(c);
			j["type"] = "IK";
			j["iterations"] = ik->GetIterations();
			// The rig itself is NOT inlined - only the model whose sidecar
			// holds it, so chain definitions and joint limits stay in one
			// place and editing them does not require re-saving every scene
			// that uses the rig.
			if (!ik->GetRigModelPath().empty())
				j["rig"] = RelativizeSceneAssetPath(ik->GetRigModelPath());
			// Unlike blend layers, an IK setup genuinely IS per-object scene
			// state: which prop this hand holds is a property of this object
			// in this scene, not of the skeleton. The chain definitions and
			// joint limits it refers to still live in the rig sidecar.
			json cons = json::array();
			for (uint32 i = 0; i < ik->GetNumberConstraints(); i++)
			{
				const IKConstraint &con = ik->GetConstraint(i);
				json cj;
				cj["chain"] = con.ChainName;
				cj["weight"] = con.Weight;
				cj["enabled"] = con.Enabled;
				if (con.MatchTargetRotation) cj["matchRotation"] = true;
				// Targets are other GameObjects, so they are stored by name
				// and resolved after every object exists - see
				// g_pendingIKTargets.
				if (con.Target) cj["target"] = con.Target->GetName();
				else if (!con.TargetName.empty()) cj["target"] = con.TargetName;
				if (con.Pole) cj["pole"] = con.Pole->GetName();
				else if (!con.PoleName.empty()) cj["pole"] = con.PoleName;
				cons.push_back(cj);
			}
			j["constraints"] = cons;
			return j;
		}
		case ComponentType::AudioSource:
		{
			AudioSource* a = dynamic_cast<AudioSource*>(c);
			j["type"] = "AudioSource";
			// Same project-relative form every other asset reference is
			// stored in (models, textures, particle sprites). This one field
			// used to be written out as whatever absolute path the file was
			// imported from, which pinned the scene to one machine's home
			// directory and broke as soon as the project moved.
			j["file"] = RelativizeSceneAssetPath(a->GetFile());
			j["stream"] = a->IsStreamed();
			j["playing"] = a->IsPlaying();
			j["looping"] = a->IsLooping();
			j["volume"] = a->GetVolume();
			j["pitch"] = a->GetPitch();
			j["spatialized"] = a->IsSpatialized();
			j["attenuationModel"] = a->GetAttenuationModel();
			j["minDistance"] = a->GetMinDistance();
			j["maxDistance"] = a->GetMaxDistance();
			j["directionalAttenuation"] = a->GetDirectionalAttenuation();
			j["dopplerFactor"] = a->GetDopplerFactor();
			if (a->GetOcclusion()) j["occlusion"] = true;
			j["pan"] = a->GetPan();
			// (through the scene's world bus - its reverb - or straight out: music, a UI sound)
			j["worldBus"] = a->GetBus() && AudioManager::IsActiveSet() && a->GetBus() == AudioManager::GetActive()->GetWorldBus();
			// Only written when actually set, so a plain omnidirectional
			// source doesn't carry meaningless cone angles around.
			if (a->HasCone())
			{
				j["coneInnerAngle"] = a->GetConeInnerAngle();
				j["coneOuterAngle"] = a->GetConeOuterAngle();
				j["coneOuterGain"] = a->GetConeOuterGain();
			}
			// Same "only if actually set" reasoning for the filter/EQ/delay -
			// most sources have none, and their other fields are meaningless
			// without a type (or, for delay, without being active at all) to
			// go with them.
			if (a->GetFilterType() != AudioFilterType::None)
			{
				j["filterType"] = a->GetFilterType();
				j["filterCutoff"] = a->GetFilterCutoff();
				j["filterOrder"] = a->GetFilterOrder();
			}
			if (a->GetEQType() != AudioEQType::None)
			{
				j["eqType"] = a->GetEQType();
				j["eqFrequency"] = a->GetEQFrequency();
				j["eqGain"] = a->GetEQGain();
				j["eqQ"] = a->GetEQQ();
			}
			if (a->HasDelay())
			{
				j["delaySeconds"] = a->GetDelaySeconds();
				j["delayDecay"] = a->GetDelayDecay();
				j["delayWet"] = a->GetDelayWet();
				j["delayDry"] = a->GetDelayDry();
			}
			// Bus routing (AudioBus) is deliberately NOT serialized - a bus is
			// an app-level submix construct (built once at startup, e.g. a
			// "Music"/"SFX" split), not scene data; a saved source has no
			// portable way to name which bus instance to rejoin.
			return j;
		}
				case ComponentType::DirectionalLight:
		{
			DirectionalLight* l = dynamic_cast<DirectionalLight*>(c);
			j["type"] = "DirectionalLight";
			j["color"] = ToJson(l->GetLightColor());
			j["intensity"] = l->GetLightIntensity();
			j["direction"] = ToJson(l->GetLightDirection());
			j["castingShadows"] = l->IsCastingShadows();
			if (l->IsCastingShadows())
			{
				j["shadowWidth"] = l->GetShadowWidth();
				j["shadowHeight"] = l->GetShadowHeight();
				j["shadowNear"] = l->GetShadowNear();
				j["shadowFar"] = l->GetShadowFar();
				j["cascades"] = l->GetNumberCascades();
				if (l->IsSun()) { j["sun"] = true; j["sunAzimuth"] = l->GetSunAzimuth(); j["sunTilt"] = l->GetSunTilt(); }
				if (l->GetVolumetric().x > 0.f) { j["volumetric"] = ToJson(l->GetVolumetric()); j["volumetricTint"] = ToJson(l->GetVolumetricTint()); }
				if (l->GetRayTracedReflections()) j["rayTracedReflections"] = l->GetRayTracedReflectionDistance();
				if (l->GetContactShadows() > 0.f) j["contactShadows"] = l->GetContactShadows();
				if (l->GetRayTracedShadows()) { j["rayTracedShadows"] = l->GetRayTracedShadowDistance(); if (l->GetRayTracedShadowSoftness() != 0.0093f) j["rayShadowSoftness"] = l->GetRayTracedShadowSoftness(); }
				Cascade c0 = l->GetCascade(0);
				j["fov"] = c0.Fov - CASCADE_FACTOR;
				j["aspect"] = c0.Ratio;
				j["shadowBiasFactor"] = l->GetShadowBiasFactor();
				j["shadowBiasUnits"] = l->GetShadowBiasUnits();
				j["shadowSoftness"] = l->GetShadowSoftness();
				j["shadowNormalBias"] = l->GetShadowNormalBias();
				if (l->GetShadowPenumbra() > 0.f) j["shadowPenumbra"] = l->GetShadowPenumbra();
			}
			return j;
		}
		case ComponentType::PointLight:
		{
			PointLight* l = dynamic_cast<PointLight*>(c);
			j["type"] = "PointLight";
			j["color"] = ToJson(l->GetLightColor());
			j["intensity"] = l->GetLightIntensity();
			j["radius"] = l->GetLightRadius();
			j["castingShadows"] = l->IsCastingShadows();
			if (l->IsCastingShadows())
			{
				j["shadowWidth"] = l->GetShadowWidth();
				j["shadowHeight"] = l->GetShadowHeight();
				j["shadowNear"] = l->GetShadowNear();
				// Same two keys DirectionalLight above already round-trips.
				// Point/spot were writing everything about their shadow
				// except its depth bias, so a scene could not carry one at
				// all - it silently reset to ILightComponent's 0/0 on load,
				// and the only shadow acne that made visible belonged to
				// spot lights, since deferred point shadows didn't render.
				j["shadowBiasFactor"] = l->GetShadowBiasFactor();
				j["shadowBiasUnits"] = l->GetShadowBiasUnits();
				j["shadowSoftness"] = l->GetShadowSoftness();
				j["shadowNormalBias"] = l->GetShadowNormalBias();
				// The one a point light actually reacts to - the two above
				// configure polygon offset, which never reaches an R32F
				// colour cube map. See PointLight::SetShadowBiasScale().
				j["shadowBiasScale"] = l->GetShadowBiasScale();
			}
			// Outside the castingShadows block - volumetric scattering
			// works with or without a shadow map (unshadowed just means the
			// medium glows uniformly inside the light's reach).
			WriteVolumetric(j, l);
			return j;
		}
		case ComponentType::SpotLight:
		{
			SpotLight* l = dynamic_cast<SpotLight*>(c);
			j["type"] = "SpotLight";
			j["color"] = ToJson(l->GetLightColor());
			j["intensity"] = l->GetLightIntensity();
			j["radius"] = l->GetLightRadius();
			j["direction"] = ToJson(l->GetLightDirection());
			j["innerCone"] = l->GetLightInnerCone();
			j["outterCone"] = l->GetLightOutterCone();
			if (l->GetGroundEven() > 0.f) j["groundEven"] = l->GetGroundEven();     // (SpotLight::SetGroundEven)
			j["castingShadows"] = l->IsCastingShadows();
			if (l->IsCastingShadows())
			{
				j["shadowWidth"] = l->GetShadowWidth();
				j["shadowHeight"] = l->GetShadowHeight();
				j["shadowNear"] = l->GetShadowNear();
				// See the identical pair on PointLight above.
				j["shadowBiasFactor"] = l->GetShadowBiasFactor();
				j["shadowBiasUnits"] = l->GetShadowBiasUnits();
				j["shadowSoftness"] = l->GetShadowSoftness();
				j["shadowNormalBias"] = l->GetShadowNormalBias();
			}
			WriteVolumetric(j, l);
			return j;
		}
		case ComponentType::Physics:
			return SerializePhysicsShape(dynamic_cast<IPhysicsComponent*>(c));
		case ComponentType::Vehicle:
		{
			PhysicsVehicle* v = dynamic_cast<PhysicsVehicle*>(c);
			json chassisJson = SerializePhysicsShape(v->GetChassis());
			if (chassisJson.is_null())
			{
				echo("WARNING: SceneSerializer - skipping a Vehicle, its chassis shape couldn't be serialized");
				return json();
			}
			j["type"] = "Vehicle";
			j["ghost"] = v->IsGhost();
			j["chassis"] = chassisJson;
			j["rightIndex"] = v->GetRightIndex(); j["upIndex"] = v->GetUpIndex(); j["forwardIndex"] = v->GetForwardIndex();
			j["maxProxies"] = v->GetMaxProxies(); j["maxOverlap"] = v->GetMaxOverlap();
			j["engineForce"] = v->GetEngineForce(); j["breakingForce"] = v->GetBreakingForce();
			j["maxEngineForce"] = v->GetMaxEngineForce(); j["maxBreakingForce"] = v->GetMaxBreakingForce();
			j["vehicleSteering"] = v->GetVehicleSteering(); j["steeringIncrement"] = v->GetSteeringIncrement(); j["steeringClamp"] = v->GetSteeringClamp();
			j["suspensionStiffness"] = v->GetSuspensionStiffness(); j["suspensionDamping"] = v->GetSuspensionDamping();
			j["suspensionCompression"] = v->GetSuspensionCompression(); j["suspensionRestLength"] = v->GetSuspensionRestLength();
			j["driveWheels"] = v->GetDriveWheels();
			j["suspensionLower"] = v->GetSuspensionLowerLimit(); j["suspensionUpper"] = v->GetSuspensionUpperLimit();
			if (v->HasCenterOfMass()) j["centerOfMass"] = ToJson(v->GetCenterOfMass());
			json wheels = json::array();
			for (size_t i = 0; i < v->GetWheels().size(); i++)
			{
				const VehicleWheel &w = v->GetWheels()[i];
				json wj;
				wj["direction"] = ToJson(w.Direction); wj["axle"] = ToJson(w.Axle);
				wj["radius"] = w.Radius; wj["width"] = w.Width; wj["friction"] = w.Friction; wj["rollInfluence"] = w.RollInfluence;
				wj["position"] = ToJson(w.Position); wj["isFrontWheel"] = w.IsFrontWheel;
				wheels.push_back(wj);
			}
			j["wheels"] = wheels;
			return j;
		}
		case ComponentType::UICanvas:
		{
			UICanvas* c2 = dynamic_cast<UICanvas*>(c);
			j["type"] = "UICanvas";
			j["referenceWidth"] = c2->GetReferenceResolution().x;
			j["referenceHeight"] = c2->GetReferenceResolution().y;
			j["scaleMode"] = UIScaleModeName(c2->GetScaleMode());
			j["sortOrder"] = c2->GetSortOrder();
			return j;
		}
		case ComponentType::Occluder2D:
		{
			Occluder2D* o = dynamic_cast<Occluder2D*>(c);
			j["type"] = "Occluder2D";
			j["shape"] = (int)o->GetShapeType();
			j["size"] = ToJson(o->GetSize());
			j["enabled"] = o->IsEnabled();
			return j;
		}
		case ComponentType::TileMap2D:
		{
			TileMap2D* m = dynamic_cast<TileMap2D*>(c);
			j["type"] = "TileMap2D";

			// Settings and grid are separate objects deliberately. A generic
			// component property edit in the editor snapshots this object
			// before and after (ReplaceGameObjectCommand); with the grid in
			// the same object, nudging the cell size would copy the whole map
			// twice into one undo entry. See TILEMAP_PLAN.md.
			json st;
			st["tileset"] = m->GetTileSetPath();
			st["tileSize"] = ToJson(m->GetTileSize());
			st["lit"] = m->IsLit();
			j["settings"] = st;

			const std::vector<std::pair<int32, int32> > used = m->NonEmptyChunks();
			json chunks = json::array();
			for (size_t i = 0; i < used.size(); i++)
			{
				json ch;
				ch["cx"] = used[i].first;
				ch["cy"] = used[i].second;
				ch["rle"] = EncodeTileChunk(m, used[i].first, used[i].second);
				chunks.push_back(ch);
			}
			j["chunks"] = chunks;
			// Per-cell collision overrides, flat [x, y, mode] triples. Written
			// only when there are any, so a map that never uses one serializes
			// exactly as it did before they existed.
			const std::vector<Vec3> ov = m->SolidOverrides();
			if (!ov.empty())
			{
				json j2 = json::array();
				for (size_t i = 0; i < ov.size(); i++)
				{
					j2.push_back((int)ov[i].x);
					j2.push_back((int)ov[i].y);
					j2.push_back((int)ov[i].z);
				}
				j["solidOverrides"] = j2;
			}
			return j;
		}
		case ComponentType::Physics2D:
		{
			Physics2D* ph = dynamic_cast<Physics2D*>(c);
			j["type"] = "Physics2D";
			j["bodyType"] = (int)ph->GetBodyType();
			j["shape"] = (int)ph->GetShapeType();
			j["size"] = ToJson(ph->GetSize());
			j["density"] = ph->GetDensity();
			j["friction"] = ph->GetFriction();
			j["restitution"] = ph->GetRestitution();
			j["fixedRotation"] = ph->IsFixedRotation();
			j["castsShadow"] = ph->CastsShadow();
			// What follows is written only when it is not the default, so a
			// scene saved before these existed reads back exactly as it was
			// and one that does not use them is no longer for having them.
			if (ph->GetOffset().x != 0.f || ph->GetOffset().y != 0.f) j["offset"] = ToJson(ph->GetOffset());
			if (ph->GetShapeType() == Shape2DType::Polygon || ph->GetShapeType() == Shape2DType::Chain)
			{
				json pts = json::array();
				for (size_t k = 0; k < ph->GetPolygon().size(); k++)
				{ pts.push_back(ph->GetPolygon()[k].x); pts.push_back(ph->GetPolygon()[k].y); }
				// One list for either: the shape says which it is.
				j["polygon"] = pts;
				if (ph->GetShapeType() == Shape2DType::Chain && ph->IsChainLoop()) j["chainLoop"] = true;
			}
			if (ph->IsSensor()) j["sensor"] = true;
			if (ph->IsOneWay()) j["oneWay"] = true;
			if (ph->GetLayer() != 0) j["layer"] = ph->GetLayer();
			if (ph->GetMask() != 0xFFFFFFFFu) j["mask"] = ph->GetMask();
			if (ph->GetGravityScale() != 1.f) j["gravityScale"] = ph->GetGravityScale();
			if (ph->GetLinearDamping() != 0.f) j["linearDamping"] = ph->GetLinearDamping();
			if (ph->GetAngularDamping() != 0.f) j["angularDamping"] = ph->GetAngularDamping();
			if (ph->IsBullet()) j["bullet"] = true;
			return j;
		}
		case ComponentType::Joint2D:
		{
			Joint2D* jt = dynamic_cast<Joint2D*>(c);
			static const char* const names[] = { "hinge", "distance", "weld", "slider", "wheel", "target", "ignore", "pulley", "gear" };
			j["type"] = "Joint2D";
			j["joint"] = names[jt->GetJointType() <= Joint2DType::Gear ? jt->GetJointType() : 0];
			if (jt->GetJointType() == Joint2DType::Target && jt->HaveTarget()) j["target"] = ToJson(jt->GetTarget());
			if (jt->GetJointType() == Joint2DType::Pulley)
			{
				j["groundAnchor"] = ToJson(jt->GetGroundAnchor());
				j["connectedGroundAnchor"] = ToJson(jt->GetConnectedGroundAnchor());
			}
			if ((jt->GetJointType() == Joint2DType::Pulley || jt->GetJointType() == Joint2DType::Gear) && jt->GetRatio() != 1.f)
				j["ratio"] = jt->GetRatio();
			if (!jt->GetConnected().empty()) j["connected"] = jt->GetConnected();
			if (jt->GetAnchor().x != 0.f || jt->GetAnchor().y != 0.f) j["anchor"] = ToJson(jt->GetAnchor());
			if (jt->HasConnectedAnchor()) j["connectedAnchor"] = ToJson(jt->GetConnectedAnchor());
			if (jt->GetJointType() == Joint2DType::Slider || jt->GetJointType() == Joint2DType::Wheel)
				j["axis"] = ToJson(jt->GetAxis());
			if (jt->GetCollideConnected()) j["collideConnected"] = true;
			if (jt->IsLimitEnabled() || jt->GetLowerLimit() != 0.f || jt->GetUpperLimit() != 0.f)
			{
				j["limit"] = jt->IsLimitEnabled();
				j["lower"] = jt->GetLowerLimit();
				j["upper"] = jt->GetUpperLimit();
			}
			if (jt->GetBreakForce() > 0.f) j["breakForce"] = jt->GetBreakForce();
			if (jt->IsMotorEnabled() || jt->GetMotorSpeed() != 0.f)
			{
				j["motor"] = jt->IsMotorEnabled();
				j["motorSpeed"] = jt->GetMotorSpeed();
				j["maxMotorForce"] = jt->GetMaxMotorForce();
			}
			if (jt->IsSpringEnabled())
			{
				j["spring"] = true;
				j["hertz"] = jt->GetSpringHertz();
				j["damping"] = jt->GetSpringDamping();
			}
			if (jt->GetLength() > 0.f) j["length"] = jt->GetLength();
			return j;
		}
		case ComponentType::Sprite2D:
		{
			Sprite2D* sp = dynamic_cast<Sprite2D*>(c);
			j["type"] = "Sprite2D";
			j["source"] = sp->GetSourcePath();
			// By name as well as by index: re-cutting a sheet renumbers its
			// frames, and a sprite that said "the frame called door_open"
			// should still mean that one afterwards.
			j["frame"] = sp->GetFrame();
			if (!sp->GetFrameName().empty()) j["frameName"] = sp->GetFrameName();
			// Only what differs from a fresh sprite is written, so a scene
			// of four hundred plain ones is four hundred short lines.
			if (sp->GetFlipX()) j["flipX"] = true;
			if (sp->GetFlipY()) j["flipY"] = true;
			const Vec4 &col = sp->GetColor();
			if (col.x != 1.f || col.y != 1.f || col.z != 1.f || col.w != 1.f) j["color"] = ToJson(col);
			if (sp->GetDrawMode() != SpriteDraw2D::Simple)
			{
				j["drawMode"] = sp->GetDrawMode() == SpriteDraw2D::Sliced ? "sliced" : "tiled";
				j["size"] = ToJson(sp->GetSize());
			}
			if (sp->GetPixelsPerUnit() > 0.f) j["pixelsPerUnit"] = sp->GetPixelsPerUnit();
			if (sp->HasPivot()) j["pivot"] = ToJson(sp->GetPivot());
			if (sp->GetLighting() == SpriteLighting2D::Lit2D) j["lit"] = true;
			else if (sp->GetLighting() == SpriteLighting2D::Lit3D) j["lighting"] = "3d";
			if (!sp->GetMaterialPath().empty()) j["material"] = sp->GetMaterialPath();
			if (sp->GetBlend() != SpriteBlend2D::Alpha)
				j["blend"] = sp->GetBlend() == SpriteBlend2D::Additive ? "additive" : "premultiplied";
			if (sp->GetSortOrder() != 0) j["sortOrder"] = sp->GetSortOrder();
			if (!sp->IsVisible()) j["visible"] = false;
			if (sp->GetMaskInteraction() != Sprite2D::MaskNone)
			{
				j["maskInteraction"] = sp->GetMaskInteraction() == Sprite2D::MaskOutside ? "outside" : "inside";
				if (!sp->GetMaskName().empty()) j["mask"] = sp->GetMaskName();
			}
			if (!sp->GetAutoPlay().empty()) j["autoPlay"] = sp->GetAutoPlay();
			if (sp->GetSpeed() != 1.f) j["speed"] = sp->GetSpeed();
			return j;
		}
		case ComponentType::SpriteMask2D:
		{
			SpriteMask2D* mk = dynamic_cast<SpriteMask2D*>(c);
			j["type"] = "SpriteMask2D";
			j["shape"] = mk->GetShape() == SpriteMaskShape2D::Circle ? "circle" : (mk->GetShape() == SpriteMaskShape2D::Polygon ? "polygon"
				: (mk->GetShape() == SpriteMaskShape2D::Image ? "image" : "rect"));
			if (!mk->GetImagePath().empty())
			{
				j["image"] = mk->GetImagePath();
				if (mk->GetAlphaThreshold() != 127) j["alphaThreshold"] = mk->GetAlphaThreshold();
			}
			j["size"] = ToJson(mk->GetSize());
			if (mk->GetOffset().x != 0.f || mk->GetOffset().y != 0.f) j["offset"] = ToJson(mk->GetOffset());
			if (mk->GetFeather() > 0.f) j["feather"] = mk->GetFeather();
			if (!mk->GetPolygon().empty())
			{
				json pts = json::array();
				for (size_t k = 0; k < mk->GetPolygon().size(); k++) { pts.push_back(mk->GetPolygon()[k].x); pts.push_back(mk->GetPolygon()[k].y); }
				j["polygon"] = pts;
			}
			if (!mk->IsEnabled()) j["enabled"] = false;
			return j;
		}
		case ComponentType::Line2D:
		{
			Line2D* ln = dynamic_cast<Line2D*>(c);
			j["type"] = "Line2D";
			json pts = json::array();
			for (size_t k = 0; k < ln->GetPoints().size(); k++) { pts.push_back(ln->GetPoints()[k].x); pts.push_back(ln->GetPoints()[k].y); }
			j["points"] = pts;
			if (ln->IsClosed()) j["closed"] = true;
			j["width"] = { ln->GetStartWidth(), ln->GetEndWidth() };
			j["colorStart"] = ToJson(ln->GetStartColor());
			j["colorEnd"] = ToJson(ln->GetEndColor());
			if (ln->IsAdditive()) j["additive"] = true;
			if (ln->GetSortOrder() != 0) j["sortOrder"] = ln->GetSortOrder();
			if (!ln->GetTexturePath().empty())
			{
				j["texture"] = ln->GetTexturePath();
				if (ln->GetTextureRepeat() > 0.f) j["textureRepeat"] = ln->GetTextureRepeat();
				if (ln->IsTextureNearest()) j["textureNearest"] = true;
			}
			if (ln->IsTrail())
			{
				j["trail"] = true;
				j["lifetime"] = ln->GetTrailLifetime();
				j["minDistance"] = ln->GetTrailMinDistance();
			}
			return j;
		}
		case ComponentType::SpriteBatch2D:
		{
			SpriteBatch2D* b = dynamic_cast<SpriteBatch2D*>(c);
			j["type"] = "SpriteBatch2D";
			if (!b->IsEnabled()) j["enabled"] = false;
			if (!b->BatchesLit()) j["lit"] = false;
			if (b->GetLightCellSize() != 8.f) j["lightCell"] = b->GetLightCellSize();
			return j;
		}
		case ComponentType::Layer2D:
		{
			Layer2D* l = dynamic_cast<Layer2D*>(c);
			j["type"] = "Layer2D";
			j["parallax"] = ToJson(l->GetParallax());
			j["visible"] = l->IsVisible();
			if (l->IsAutomatic()) j["automatic"] = true;
			return j;
		}
		case ComponentType::UIRect:
		{
			UIRect* r = dynamic_cast<UIRect*>(c);
			j["type"] = "UIRect";
			j["anchorMin"] = ToJson(r->GetAnchorMin());
			j["anchorMax"] = ToJson(r->GetAnchorMax());
			j["offsetMin"] = ToJson(r->GetOffsetMin());
			j["offsetMax"] = ToJson(r->GetOffsetMax());
			j["pivot"] = ToJson(r->GetPivot());
			// Only when hidden: visible is what almost every element is.
			if (!r->IsVisible()) j["visible"] = false;
			if (r->IsClipChildren()) j["clip"] = true;
			// Opaque here by design - see UIRect::SetStyleRef.
			if (!r->GetStyleRef().empty()) j["styleRef"] = r->GetStyleRef();
			if (!r->GetStyleOverrides().empty())
			{
				json ov = json::array();
				for (size_t k = 0; k < r->GetStyleOverrides().size(); k++) ov.push_back(r->GetStyleOverrides()[k]);
				j["styleOverrides"] = ov;
			}
			// The solved rect is deliberately NOT saved: it is derived from
			// these five values and the viewport, and storing it would let a
			// scene file disagree with its own layout.
			return j;
		}
		case ComponentType::UIImage:
		{
			UIImage* img = dynamic_cast<UIImage*>(c);
			j["type"] = "UIImage";
			j["tint"] = ToJson(img->GetTint());
			j["border"] = ToJson(img->GetBorder());
			if (img->GetCover()) j["cover"] = true;
			if (img->HasRadialFill())
				j["radialFill"] = { { "amount", img->GetFillAmount() }, { "origin", img->GetFillOrigin() }, { "sweep", img->GetFillSweep() }, { "clockwise", img->GetFillClockwise() } };
			// Skips a texture with no recoverable source, exactly like a
			// material's maps do - which is the right answer for the shared
			// default white, and also for anything generated at runtime
			// (CreateEmptyTexture + UpdateData leaves no path and no
			// RawData). Such an image reloads as a flat tinted quad.
			SerializeTextureRef(j, "texture", img->GetTexture().get());
			return j;
		}
		case ComponentType::Extrusion2D:
		{
			Extrusion2D* ex = dynamic_cast<Extrusion2D*>(c);
			j["type"] = "Extrusion2D";
			json pts = json::array();
			for (size_t k = 0; k < ex->GetPoints().size(); k++) { pts.push_back(ex->GetPoints()[k].x); pts.push_back(ex->GetPoints()[k].y); }
			j["points"] = pts;
			if (ex->IsClosed()) j["closed"] = true;
			j["smooth"] = ex->GetSmooth();
			j["depth"] = ex->GetDepth();
			j["floor"] = ex->GetFloor();
			j["tile"] = ex->GetTile();
			if (!ex->GetSkinTexturePath().empty()) j["skin"] = ex->GetSkinTexturePath();
			if (!ex->GetFaceTexturePath().empty()) j["face"] = ex->GetFaceTexturePath();
			j["skinColor"] = ToJson(ex->GetSkinColor());
			j["faceColor"] = ToJson(ex->GetFaceColor());
			if (!ex->HasCollider()) j["collider"] = false;
			if (ex->IsSkinAcross()) j["skinAcross"] = true;
			return j;
		}
		case ComponentType::Text2D:
		{
			Text2D* t = dynamic_cast<Text2D*>(c);
			if (!t->GetFont() || t->GetFont()->GetPath().empty()) return json();
			j["type"] = "Text2D";
			j["font"] = t->GetFontPath().empty() ? RelativizeSceneAssetPath(t->GetFont()->GetPath()) : t->GetFontPath();
			j["fontSize"] = t->GetFont()->GetFontSize();
			if (t->GetFont()->IsSDF()) j["fontSDF"] = true;
			j["size"] = t->GetSize();
			j["text"] = t->GetText();
			j["color"] = ToJson(t->GetColor());
			j["anchor"] = { t->GetAnchor().x, t->GetAnchor().y };
			return j;
		}
		case ComponentType::UIText:
		{
			UIText* t = dynamic_cast<UIText*>(c);
			if (!t->GetFont() || t->GetFont()->GetPath().empty())
			{
				echo("WARNING: SceneSerializer - skipping a UIText with no recoverable font path");
				return json();
			}
			j["type"] = "UIText";
			j["font"] = RelativizeSceneAssetPath(t->GetFont()->GetPath());
			// Two different sizes, and both are needed: fontSize is the
			// resolution the glyph atlas was baked at, size is how big the
			// text is drawn in canvas units. They are usually close, and
			// they are not the same thing.
			j["fontSize"] = t->GetFont()->GetFontSize();
			if (t->GetFont()->IsSDF()) j["fontSDF"] = true;
			j["size"] = t->GetSize();
			j["text"] = t->GetText();
			j["color"] = ToJson(t->GetColor());
			j["align"] = UIAlignName(t->GetHorizontalAlignment());
			j["verticalAlign"] = UIVerticalAlignName(t->GetVerticalAlignment());
			if (t->IsWordWrap()) j["wrap"] = true;
			return j;
		}
#ifdef LUA_BINDINGS
		case ComponentType::UIButton:
		{
			UIButton* b = dynamic_cast<UIButton*>(c);
			j["type"] = "UIButton";
			j["interactable"] = b->IsInteractable();
			j["transition"] = b->GetTransition();
			if (!b->GetOnClick().empty()) j["onClick"] = b->GetOnClick();
			const json st = UIStatesToJson(b);
			if (!st.empty()) j["states"] = st;
			return j;
		}
		case ComponentType::UIToggle:
		{
			UIToggle* t = dynamic_cast<UIToggle*>(c);
			j["type"] = "UIToggle";
			j["interactable"] = t->IsInteractable();
			j["transition"] = t->GetTransition();
			j["value"] = t->GetValue();
			if (!t->GetOnClick().empty()) j["onClick"] = t->GetOnClick();
			if (!t->GetOnChange().empty()) j["onChange"] = t->GetOnChange();
			if (t->GetCheckElement() != "Check") j["check"] = t->GetCheckElement();
			if (!t->GetGroup().empty()) j["group"] = t->GetGroup();
			const json st = UIStatesToJson(t);
			if (!st.empty()) j["states"] = st;
			return j;
		}
		case ComponentType::UISlider:
		{
			UISlider* s = dynamic_cast<UISlider*>(c);
			j["type"] = "UISlider";
			j["interactable"] = s->IsInteractable();
			j["value"] = s->GetValue();
			j["min"] = s->GetMin();
			j["max"] = s->GetMax();
			if (s->GetStep() != 0.f) j["step"] = s->GetStep();
			if (s->IsVertical()) j["vertical"] = true;
			if (!s->GetOnChange().empty()) j["onChange"] = s->GetOnChange();
			if (s->GetFillElement() != "Fill") j["fill"] = s->GetFillElement();
			if (s->GetHandleElement() != "Handle") j["handle"] = s->GetHandleElement();
			return j;
		}
		case ComponentType::UIInput:
		{
			UIInput* in = dynamic_cast<UIInput*>(c);
			j["type"] = "UIInput";
			j["interactable"] = in->IsInteractable();
			j["text"] = in->GetText();
			if (!in->GetPlaceholder().empty()) j["placeholder"] = in->GetPlaceholder();
			if (in->GetMaxLength() != 0) j["maxLength"] = in->GetMaxLength();
			if (in->IsPassword()) j["password"] = true;
			if (in->GetMaskChar() != '*') j["maskChar"] = std::string(1, in->GetMaskChar());
			if (in->IsReadOnly()) j["readOnly"] = true;
			if (!in->GetFilter().empty()) j["filter"] = in->GetFilter();
			if (in->GetBlinkRate() != 0.5f) j["blinkRate"] = in->GetBlinkRate();
			if (!in->GetOnChange().empty()) j["onChange"] = in->GetOnChange();
			if (!in->GetOnSubmit().empty()) j["onSubmit"] = in->GetOnSubmit();
			if (in->GetTextElement() != "Text") j["textElement"] = in->GetTextElement();
			if (in->GetPlaceholderElement() != "Placeholder") j["placeholderElement"] = in->GetPlaceholderElement();
			if (in->GetCaretElement() != "Caret") j["caretElement"] = in->GetCaretElement();
			return j;
		}
		case ComponentType::UIList:
		{
			UIList* l = dynamic_cast<UIList*>(c);
			j["type"] = "UIList";
			j["interactable"] = l->IsInteractable();
			j["itemHeight"] = l->GetItemHeight();
			j["selected"] = l->GetSelected();
			json arr = json::array();
			for (size_t k = 0; k < l->GetItems().size(); k++) arr.push_back(l->GetItems()[k]);
			j["items"] = arr;
			// The scroll is deliberately not saved: it is where the user
			// happened to be looking, not what the scene is.
			if (l->GetRowPrefix() != "Row") j["rowPrefix"] = l->GetRowPrefix();
			if (l->GetLabelElement() != "Label") j["labelElement"] = l->GetLabelElement();
			if (l->GetHighlightElement() != "Highlight") j["highlightElement"] = l->GetHighlightElement();
			if (!l->GetOnChange().empty()) j["onChange"] = l->GetOnChange();
			if (!l->GetOnSubmit().empty()) j["onSubmit"] = l->GetOnSubmit();
			return j;
		}
		case ComponentType::UIDropdown:
		{
			UIDropdown* d = dynamic_cast<UIDropdown*>(c);
			j["type"] = "UIDropdown";
			j["interactable"] = d->IsInteractable();
			j["selected"] = d->GetSelected();
			json arr = json::array();
			for (size_t k = 0; k < d->GetOptions().size(); k++) arr.push_back(d->GetOptions()[k]);
			j["options"] = arr;
			// Expanded is not saved either: a scene that loaded with its
			// dropdown hanging open would be a scene nobody authored.
			if (!d->GetPlaceholder().empty()) j["placeholder"] = d->GetPlaceholder();
			if (d->GetPopupElement() != "Popup") j["popupElement"] = d->GetPopupElement();
			if (d->GetLabelElement() != "Label") j["labelElement"] = d->GetLabelElement();
			if (!d->GetOnChange().empty()) j["onChange"] = d->GetOnChange();
			return j;
		}
		case ComponentType::UIMenu:
		{
			j["type"] = "UIMenu";
			// Nothing else: what is open is where the pointer has been, not
			// what the scene is, and a menu that loaded with File hanging
			// open would be a menu nobody authored.
			return j;
		}
		case ComponentType::UIMenuItem:
		{
			UIMenuItem* m = dynamic_cast<UIMenuItem*>(c);
			j["type"] = "UIMenuItem";
			j["interactable"] = m->IsInteractable();
			j["transition"] = m->GetTransition();
			if (!m->GetOnClick().empty()) j["onClick"] = m->GetOnClick();
			if (!m->GetSubmenu().empty()) j["submenu"] = m->GetSubmenu();
			const json st = UIStatesToJson(m);
			if (!st.empty()) j["states"] = st;
			return j;
		}
		case ComponentType::UIPopup:
		{
			UIPopup* p = dynamic_cast<UIPopup*>(c);
			j["type"] = "UIPopup";
			// Open is saved: a dialog that is part of the scene as authored
			// (a title screen's menu) is a legitimate thing to ship open.
			j["open"] = p->IsOpen();
			j["modal"] = p->IsModalPopup();
			j["closeOnEscape"] = p->ClosesOnEscape();
			j["closeOnOutside"] = p->ClosesOnOutside();
			if (p->GetDialogElement() != "Dialog") j["dialogElement"] = p->GetDialogElement();
			if (!p->GetOnClose().empty()) j["onClose"] = p->GetOnClose();
			return j;
		}
		case ComponentType::LuaComponent:
		{
			LuaComponent* lc = dynamic_cast<LuaComponent*>(c);
			j["type"] = "LuaComponent";
			// Always persist scriptFile when set so the editor can round-trip
			// attachments even if serialize() is missing. data defaults to {}.
			if (!lc->scriptFile.empty())
			{
				j["scriptFile"] = RelativizeSceneAssetPath(lc->scriptFile);
				// What was set of what its script offers (ScriptProperty), by name.
				if (!lc->properties.empty())
				{
					const json set = ScriptPropertiesJson(*lc);
					if (!set.empty()) j["properties"] = set;
				}
				j["data"] = json::object();
				if (lc->data.valid())
				{
					sol::function serializeFn = lc->data["serialize"];
					if (serializeFn.valid())
					{
						sol::protected_function_result result = serializeFn(lc->data);
						if (result.valid() && result.get_type() == sol::type::table)
							j["data"] = LuaTableToJson(result.get<sol::table>());
						else
							echo("WARNING: SceneSerializer - LuaComponent serialize() did not return a table; saving empty data");
					}
				}
			}
			return j;
		}
#endif
		default:
			return json();
		}
	}

	static json SerializeGameObject(GameObject* go, json &materialsArray, std::map<IMaterial*, uint32> &materialIdMap, sol::state* lua)
	{
		json j;
		j["name"] = go->GetName();
		j["static"] = go->IsStatic();
		j["position"] = ToJson(go->GetPosition());
		j["rotation"] = ToJson(go->GetRotation());
		j["scale"] = ToJson(go->GetScale());

		json tags = json::array();
		const std::map<uint32, std::string> &tagsMap = go->GetTags();
		for (std::map<uint32, std::string>::const_iterator it = tagsMap.begin(); it != tagsMap.end(); ++it)
			tags.push_back(it->second);
		j["tags"] = tags;

		json components = json::array();
		const std::vector<std::shared_ptr<IComponent>> &comps = go->GetComponents();
		for (size_t i = 0; i < comps.size(); i++)
		{
			json cj = SerializeComponent(comps[i].get(), materialsArray, materialIdMap, lua);
			if (!cj.is_null()) components.push_back(cj);
		}
		j["components"] = components;

		json children = json::array();
		const std::vector<std::shared_ptr<GameObject>> &kids = go->GetChildren();
		for (size_t i = 0; i < kids.size(); i++)
			if (!kids[i]->IsTransient())
				children.push_back(SerializeGameObject(kids[i].get(), materialsArray, materialIdMap, lua));
		j["children"] = children;

		return j;
	}

	// ---- SceneMeta::View2D ---------------------------------------------
	// The camera is far enough back that a parallax layer pushed away for
	// draw order is still in front of the near plane, and the far plane is
	// generous for the same reason. An orthographic depth range is linear, so
	// neither costs precision the way it would in a perspective projection.
	const f32 SceneMeta::View2D::kCameraZ = 1000.f;
	const f32 SceneMeta::View2D::kNear = 0.1f;
	const f32 SceneMeta::View2D::kFar = 5000.f;

	void SceneMeta::View2D::Track(const Vec3 &targetWorld, const f32 dt)
	{
		// An axis that is not followed keeps whatever the view was authored
		// (or scripted) to, rather than being dragged along.
		const Vec2 want(followX ? targetWorld.x + followOffset.x : center.x,
		                followY ? targetWorld.y + followOffset.y : center.y);
		if (followLag <= 0.f || dt <= 0.f)
		{
			center = want;
			return;
		}
		// Framerate-independent smoothing: the fraction of the remaining
		// distance covered per second is what stays constant, not the fraction
		// per frame - otherwise the camera lags further behind at 30fps than
		// at 120 and the game feels different on different machines.
		f32 t = 1.f - std::pow(0.001f, dt / followLag);
		if (t < 0.f) t = 0.f;
		if (t > 1.f) t = 1.f;
		center = Vec2(center.x + (want.x - center.x) * t,
		              center.y + (want.y - center.y) * t);
	}

	void SceneMeta::View2D::Shake(const f32 amplitude, const f32 duration, const f32 frequency)
	{
		// A stronger shake replaces a weaker one in progress; a weaker one
		// does not cut a strong one short.
		const f32 remaining = (shakeDuration > 0.f && shakeElapsed < shakeDuration)
			? shakeAmplitude * (1.f - shakeElapsed / shakeDuration) : 0.f;
		if (amplitude < remaining) return;
		shakeAmplitude = amplitude > 0.f ? amplitude : 0.f;
		shakeDuration = duration > 0.f ? duration : 0.f;
		shakeElapsed = 0.f;
		shakeFrequency = frequency > 0.f ? frequency : 28.f;
	}

	void SceneMeta::View2D::ZoomTo(const f32 halfHeightTarget, const f32 seconds)
	{
		if (!(halfHeightTarget > 0.0001f)) return;
		if (seconds <= 0.f) { halfHeight = halfHeightTarget; zoomTarget = 0.f; return; }
		zoomTarget = halfHeightTarget;
		zoomLag = seconds;
	}

	void SceneMeta::View2D::Update(const f32 dt, const f32 aspect, const Vec3* target)
	{
		if (target != NULL)
		{
			// The lead: built from how the followed object has actually been
			// moving, so it needs no facing to be told and swings round on
			// its own when the object turns.
			Vec3 aim = *target;
			if (lookAhead.x != 0.f || lookAhead.y != 0.f)
			{
				Vec2 want(0.f, 0.f);
				if (haveLastTarget && dt > 0.f)
				{
					const f32 vx = (target->x - lastTarget.x) / dt, vy = (target->y - lastTarget.y) / dt;
					// A dead band on speed, so standing still (or a body
					// jittering on a slope) holds the lead it has rather
					// than dropping it.
					if (fabsf(vx) > 0.25f) want.x = vx > 0.f ? lookAhead.x : -lookAhead.x; else want.x = lead.x;
					if (fabsf(vy) > 0.25f) want.y = vy > 0.f ? lookAhead.y : -lookAhead.y; else want.y = lead.y;
				}
				f32 t = (lookAheadLag > 0.f && dt > 0.f) ? 1.f - std::pow(0.001f, dt / lookAheadLag) : 1.f;
				if (t < 0.f) t = 0.f;
				if (t > 1.f) t = 1.f;
				lead = Vec2(lead.x + (want.x - lead.x) * t, lead.y + (want.y - lead.y) * t);
				aim.x += lead.x;
				aim.y += lead.y;
			}
			lastTarget = Vec2(target->x, target->y);
			haveLastTarget = true;

			// The dead zone: inside the box the view holds; outside, it is
			// asked to move only far enough to bring the object back to the
			// box's edge.
			if (deadZone.x > 0.f || deadZone.y > 0.f)
			{
				const f32 cx = center.x - followOffset.x, cy = center.y - followOffset.y;
				if (deadZone.x > 0.f)
				{
					if (aim.x > cx + deadZone.x) aim.x -= deadZone.x;
					else if (aim.x < cx - deadZone.x) aim.x += deadZone.x;
					else aim.x = cx;
				}
				if (deadZone.y > 0.f)
				{
					if (aim.y > cy + deadZone.y) aim.y -= deadZone.y;
					else if (aim.y < cy - deadZone.y) aim.y += deadZone.y;
					else aim.y = cy;
				}
			}
			Track(aim, dt);
		}
		else haveLastTarget = false;

		if (zoomTarget > 0.f)
		{
			f32 t = (zoomLag > 0.f && dt > 0.f) ? 1.f - std::pow(0.001f, dt / zoomLag) : 1.f;
			if (t < 0.f) t = 0.f;
			if (t > 1.f) t = 1.f;
			halfHeight += (zoomTarget - halfHeight) * t;
			if (fabsf(zoomTarget - halfHeight) < 0.0005f) { halfHeight = zoomTarget; zoomTarget = 0.f; }
		}

		ClampCenter(aspect);

		if (shakeDuration > 0.f)
		{
			shakeElapsed += dt > 0.f ? dt : 0.f;
			if (shakeElapsed >= shakeDuration) { shakeDuration = 0.f; shakeAmplitude = 0.f; }
		}
	}

	Vec2 SceneMeta::View2D::RenderCenter() const
	{
		Vec2 c = center;
		if (shakeDuration > 0.f && shakeAmplitude > 0.f)
		{
			// Dies away linearly; two sines a little out of step on each
			// axis so it reads as a rattle rather than a wobble on a circle.
			const f32 k = shakeAmplitude * (1.f - shakeElapsed / shakeDuration);
			const f32 a = shakeElapsed * shakeFrequency * 6.2831853f;
			c.x += k * (sinf(a) * 0.7f + sinf(a * 1.93f + 1.3f) * 0.3f);
			c.y += k * (sinf(a * 1.37f + 0.7f) * 0.7f + sinf(a * 2.41f + 2.1f) * 0.3f);
		}
		if (pixelSnap > 0.f)
		{
			c.x = floorf(c.x * pixelSnap + 0.5f) / pixelSnap;
			c.y = floorf(c.y * pixelSnap + 0.5f) / pixelSnap;
		}
		return c;
	}

	Vec4 SceneMeta::View2D::VisibleRect(const f32 aspect) const
	{
		const Vec2 c = RenderCenter();
		const f32 halfW = halfHeight * (aspect > 0.f ? aspect : 1.f);
		return Vec4(c.x - halfW, c.y - halfHeight, c.x + halfW, c.y + halfHeight);
	}

	Vec2 SceneMeta::View2D::ScreenToWorld(const Vec2 &pixel, const Vec2 &viewportSize) const
	{
		if (!(viewportSize.x > 0.f) || !(viewportSize.y > 0.f)) return center;
		const Vec4 r = VisibleRect(viewportSize.x / viewportSize.y);
		// Pixels run down from the top; the world runs up.
		return Vec2(r.x + (pixel.x / viewportSize.x) * (r.z - r.x),
			r.w - (pixel.y / viewportSize.y) * (r.w - r.y));
	}

	Vec2 SceneMeta::View2D::WorldToScreen(const Vec2 &world, const Vec2 &viewportSize) const
	{
		if (!(viewportSize.x > 0.f) || !(viewportSize.y > 0.f)) return Vec2(0.f, 0.f);
		const Vec4 r = VisibleRect(viewportSize.x / viewportSize.y);
		return Vec2((world.x - r.x) / (r.z - r.x) * viewportSize.x,
			(r.w - world.y) / (r.w - r.y) * viewportSize.y);
	}

	void SceneMeta::View2D::ClampCenter(const f32 aspect)
	{
		if (!clamp) return;
		const f32 halfW = halfHeight * (aspect > 0.f ? aspect : 1.f);

		// The EDGE of the view is what the bounds hold, not its centre - a
		// clamp on the centre still lets half a screen of nothing past the end
		// of the level. When the level is smaller than the view in an axis
		// there is no valid range, so centre on it instead of picking a side.
		if (clampMax.x - clampMin.x <= halfW * 2.f)
			center.x = (clampMin.x + clampMax.x) * 0.5f;
		else
		{
			if (center.x - halfW < clampMin.x) center.x = clampMin.x + halfW;
			if (center.x + halfW > clampMax.x) center.x = clampMax.x - halfW;
		}

		if (clampMax.y - clampMin.y <= halfHeight * 2.f)
			center.y = (clampMin.y + clampMax.y) * 0.5f;
		else
		{
			if (center.y - halfHeight < clampMin.y) center.y = clampMin.y + halfHeight;
			if (center.y + halfHeight > clampMax.y) center.y = clampMax.y - halfHeight;
		}
	}

	Projection SceneMeta::View2D::MakeProjection(const f32 aspect) const
	{
		// Height is what the author sets; width follows from the window. That
		// way the same scene fills a 16:9 and a 4:3 window without anyone
		// choosing a resolution - a wider window shows more of the world to
		// either side rather than squashing it.
		const f32 halfH = (halfHeight > 0.0001f) ? halfHeight : 0.0001f;
		const f32 halfW = halfH * (aspect > 0.f ? aspect : 1.f);
		Projection p;
		p.Ortho(-halfW, halfW, -halfH, halfH, kNear, kFar);
		return p;
	}

	Matrix SceneMeta::View2D::CameraMatrix() const
	{
		// Straight down -Z with no rotation. A 2D scene lies in the XY plane
		// and any tilt at all shows it edge-on.
		const Vec2 c = RenderCenter();
		Matrix m;
		m.Translate(Vec3(c.x, c.y, kCameraZ));
		return m;
	}

	bool SceneSerializer::SaveScene(SceneGraph* scene, const std::string &filePath, sol::state* lua, const SceneMeta* meta)
	{
		return SaveScene(scene, filePath, lua, meta, std::set<const GameObject*>());
	}

	bool SceneSerializer::SaveScene(SceneGraph* scene, const std::string &filePath, sol::state* lua, const SceneMeta* meta,
		const std::set<const GameObject*> &skipRoots)
	{
		g_sceneAssetRoot = InferAssetRootFromScenePath(filePath);

		json root;
		root["version"] = 1;
		if (meta && !meta->mainScript.empty())
			root["mainScript"] = RelativizeSceneAssetPath(meta->mainScript);
		// (what is set of what the main script offers: ScriptProperty)
		if (meta && !meta->mainScript.empty() && !meta->mainScriptProperties.empty())
		{
			json set = json::parse(meta->mainScriptProperties, NULL, false);
			if (set.is_object() && !set.empty()) root["mainScriptProperties"] = set;
		}
		// One block, braced. The `twoD` test used to sit outside the `if (meta)`
		// with only its indentation suggesting otherwise, so it dereferenced a
		// null meta - and meta defaults to NULL, which is exactly how the Lua
		// binding calls this (scene:save(path)). Saving a scene from a script
		// segfaulted.
		if (meta)
		{
			root["ambientLight"] = json::array({ meta->ambientLight.x, meta->ambientLight.y, meta->ambientLight.z });
			root["ambientIntensity"] = meta->ambientIntensity;
			if (meta->terrainShadowsBaked)
				root["terrainShadows"] = { { "baked", true }, { "resolution", meta->terrainShadowsResolution }, { "reach", meta->terrainShadowsReach } };
			if (meta->navigation)
			{
				const NavMeshSettings &ns = meta->navSettings;
				json nj = { { "agentRadius", ns.agentRadius }, { "agentHeight", ns.agentHeight }, { "agentMaxClimb", ns.agentMaxClimb },
					{ "agentMaxSlope", ns.agentMaxSlope }, { "cellSize", ns.cellSize }, { "cellHeight", ns.cellHeight }, { "tileSize", ns.tileSize },
					{ "regionMinSize", ns.regionMinSize } };
				if (!meta->navBaked.empty()) nj["baked"] = meta->navBaked;
				if (!meta->navLinks.empty())
				{
					json lj = json::array();
					for (const NavLink &l : meta->navLinks)
						lj.push_back({ { "a", json::array({ l.a.x, l.a.y, l.a.z }) }, { "b", json::array({ l.b.x, l.b.y, l.b.z }) },
							{ "radius", l.radius }, { "bidirectional", l.bidirectional } });
					nj["links"] = lj;
				}
				root["navigation"] = nj;
			}
			if (meta->reverb)
				root["audio"] = { { "reverb", { { "room", meta->reverbRoom }, { "damping", meta->reverbDamping }, { "wet", meta->reverbWet },
					{ "preDelay", meta->reverbPreDelay }, { "early", meta->reverbEarly } } } };
			root["background"] = json::array({ meta->background.x, meta->background.y, meta->background.z });
			root["ambientMode"] = meta->ambientMode;
			root["ambientSky"] = json::array({ meta->ambientSky.x, meta->ambientSky.y, meta->ambientSky.z });
			// Only when there is something to write: a scene that never
			// baked an environment should not carry 27 zeroes, and their
			// absence is what tells the loader to leave the defaults.
			{
				bool anySH = false;
				for (uint32 i = 0; i < 9 && !anySH; i++)
					anySH = (meta->ambientSH[i].x != 0.f || meta->ambientSH[i].y != 0.f || meta->ambientSH[i].z != 0.f);
				if (anySH)
				{
					json sh = json::array();
					for (uint32 i = 0; i < 9; i++)
						sh.push_back(json::array({ meta->ambientSH[i].x, meta->ambientSH[i].y, meta->ambientSH[i].z }));
					root["ambientSH"] = sh;
				}
			}
			if (!meta->environment.empty())
				root["environment"] = { { "path", meta->environment }, { "yaw", meta->environmentYaw } };
			if (meta->ambientProbes.IsValid())
			{
				const IrradianceProbeGrid &g = meta->ambientProbes;
				json pg;
				pg["origin"] = json::array({ g.origin.x, g.origin.y, g.origin.z });
				pg["spacing"] = json::array({ g.spacing.x, g.spacing.y, g.spacing.z });
				pg["counts"] = json::array({ g.counts[0], g.counts[1], g.counts[2] });
				// Flat, in Index() order, 27 floats per probe. Not nested
				// per probe: a 16x8x16 grid is 2048 entries and the
				// bracket noise would dwarf the numbers.
				json coeffs = json::array();
				for (size_t p = 0; p < g.probes.size(); p++)
					for (uint32 c = 0; c < SphericalHarmonicsL2::kCoefficientCount; c++)
					{
						const Vec3 &v = g.probes[p].coefficients[c];
						coeffs.push_back(v.x); coeffs.push_back(v.y); coeffs.push_back(v.z);
					}
				pg["coefficients"] = coeffs;
				root["ambientProbes"] = pg;
			}
			// DDGI settings, written only in DDGI mode: a scene that
			// has never used it serializes exactly as it did before
			// these fields existed. The volume itself is never stored -
			// see SceneMeta::ddgiCounts.
			if (meta->ambientMode == 3)
			{
				json gi;
				gi["counts"] = json::array({ meta->ddgiCounts[0], meta->ddgiCounts[1], meta->ddgiCounts[2] });
				gi["rays"] = meta->ddgiRaysPerProbe;
				gi["passes"] = meta->ddgiPasses;
				gi["sky"] = json::array({ meta->ddgiSky.x, meta->ddgiSky.y, meta->ddgiSky.z });
				gi["multiBounce"] = meta->ddgiMultiBounce;
				gi["dynamic"] = meta->ddgiDynamic;
				gi["probeBudget"] = meta->ddgiProbeBudget;
				if (meta->ddgiHasBounds)
				{
					gi["min"] = json::array({ meta->ddgiMin.x, meta->ddgiMin.y, meta->ddgiMin.z });
					gi["max"] = json::array({ meta->ddgiMax.x, meta->ddgiMax.y, meta->ddgiMax.z });
				}
				gi["hysteresis"] = meta->ddgiHysteresis;
				root["ddgi"] = gi;
			}
			root["ambientEquator"] = json::array({ meta->ambientEquator.x, meta->ambientEquator.y, meta->ambientEquator.z });
			root["ambientGround"] = json::array({ meta->ambientGround.x, meta->ambientGround.y, meta->ambientGround.z });
			// Same rule as twoD: only written when there is something to
			// write, so a scene with no post effects serializes exactly as it
			// did before this field existed.
			if (!meta->postEffects.empty())
			{
				json fx = json::array();
				for (size_t i = 0; i < meta->postEffects.size(); i++)
				{
					const SceneMeta::PostEffectEntry &e = meta->postEffects[i];
					json j;
					if (!e.effect.empty()) j["effect"] = e.effect;
					if (!e.asset.empty())  j["asset"] = e.asset;
					if (!e.enabled)        j["enabled"] = false;
					if (!e.params.empty())
					{
						json p = json::object();
						for (std::map<std::string, std::vector<f32> >::const_iterator k = e.params.begin(); k != e.params.end(); k++)
							p[k->first] = k->second;
						j["params"] = p;
					}
					fx.push_back(j);
				}
				root["postEffects"] = fx;
			}

			// Only written when true - keeps 3D scenes byte-identical to what
			// they serialized to before this field existed.
			if (meta->twoD)
				root["twoD"] = true;

			// How this scene is framed. In the SCENE file, not the
			// .editor.json sidecar: what the player renders from is scene
			// data, and putting it in a sidecar is what made a scene
			// unrenderable without one.
			if (meta->view2D.enabled)
			{
				const SceneMeta::View2D &v = meta->view2D;
				json vj;
				vj["center"] = json::array({ (double)v.center.x, (double)v.center.y });
				vj["halfHeight"] = (double)v.halfHeight;
				if (!v.follow.empty())
				{
					vj["follow"] = v.follow;
					if (v.followLag != 0.f) vj["followLag"] = (double)v.followLag;
					// Only written when an axis is switched OFF, which is the
					// unusual case - both on is what "follow" plainly means.
					if (!v.followX) vj["followX"] = false;
					if (!v.followY) vj["followY"] = false;
					if (v.followOffset.x != 0.f || v.followOffset.y != 0.f)
						vj["followOffset"] = json::array({ (double)v.followOffset.x, (double)v.followOffset.y });
				}
				if (v.clamp)
				{
					vj["clampMin"] = json::array({ (double)v.clampMin.x, (double)v.clampMin.y });
					vj["clampMax"] = json::array({ (double)v.clampMax.x, (double)v.clampMax.y });
				}
				if (v.deadZone.x != 0.f || v.deadZone.y != 0.f)
					vj["deadZone"] = json::array({ (double)v.deadZone.x, (double)v.deadZone.y });
				if (v.lookAhead.x != 0.f || v.lookAhead.y != 0.f)
				{
					vj["lookAhead"] = json::array({ (double)v.lookAhead.x, (double)v.lookAhead.y });
					vj["lookAheadLag"] = (double)v.lookAheadLag;
				}
				if (v.pixelSnap > 0.f) vj["pixelSnap"] = (double)v.pixelSnap;
				if (v.autoParallax) vj["autoParallax"] = true;
				root["view2D"] = vj;
			}
			// Only when it is not the default, so a 3D scene's file does not
			// grow a line about a world it does not have.
			if (meta->gravity2D.x != 0.f || meta->gravity2D.y != -10.f)
				root["gravity2D"] = json::array({ (double)meta->gravity2D.x, (double)meta->gravity2D.y });
			if (meta->world.enabled)
			{
				const SceneMeta::World &w = meta->world;
				json wj;
				wj["cellSize"] = (double)w.cellSize;
				wj["loadRadius"] = (double)w.loadRadius;
				wj["unloadRadius"] = (double)w.unloadRadius;
				wj["cellsDir"] = w.cellsDir;
				json cells = json::array();
				for (size_t i = 0; i < w.cells.size(); i++)
					cells.push_back(json::array({ w.cells[i].first, w.cells[i].second }));
				wj["cells"] = cells;
				if (w.farRadius > 0.f || !w.farCells.empty())
				{
					wj["farRadius"] = (double)w.farRadius;
					json farCells = json::array();
					for (size_t i = 0; i < w.farCells.size(); i++)
						farCells.push_back(json::array({ w.farCells[i].first, w.farCells[i].second }));
					wj["farCells"] = farCells;
				}
				root["world"] = wj;
			}
		}

		json materialsArray = json::array();
		std::map<IMaterial*, uint32> materialIdMap;

		json roots = json::array();
		std::vector<std::shared_ptr<GameObject>> &all = scene->GetAllGameObjectList();
		for (size_t i = 0; i < all.size(); i++)
		{
			if (all[i]->IsTransient() || skipRoots.count(all[i].get())) continue;
			roots.push_back(SerializeGameObject(all[i].get(), materialsArray, materialIdMap, lua));
		}

		root["materials"] = materialsArray;
		root["roots"] = roots;

		std::ofstream out(filePath.c_str());
		if (!out.is_open())
		{
			g_sceneAssetRoot.clear();
			echo("ERROR: SceneSerializer::SaveScene - couldn't open file for writing: " + filePath);
			return false;
		}
		out << root.dump(4);
		out.close();
		g_sceneAssetRoot.clear();
		return true;
	}

	std::string SceneSerializer::SerializeSubtree(GameObject* root, const std::string &scenePathForAssetRoot, sol::state* lua)
	{
		if (!root) return std::string();

		g_sceneAssetRoot = InferAssetRootFromScenePath(scenePathForAssetRoot);

		json materialsArray = json::array();
		std::map<IMaterial*, uint32> materialIdMap;

		json out;
		out["version"] = 1;
		out["materials"] = json::array();
		out["root"] = SerializeGameObject(root, materialsArray, materialIdMap, lua);
		out["materials"] = materialsArray;

		g_sceneAssetRoot.clear();
		return out.dump();
	}

	uint64 SceneSerializer::SubtreeFingerprint(GameObject* root, const std::string &scenePathForAssetRoot, sol::state* lua)
	{
		if (!root) return 0;
		g_sceneAssetRoot = InferAssetRootFromScenePath(scenePathForAssetRoot);
		json materialsArray = json::array();
		std::map<IMaterial*, uint32> materialIdMap;
		json out;
		out["version"] = 1;
		out["root"] = SerializeGameObject(root, materialsArray, materialIdMap, lua);
		out["materials"] = materialsArray;
		g_sceneAssetRoot.clear();
		return (uint64)std::hash<json>{}(out);
	}

	// ******************************* load *******************************

	// A "heightfield" renderable's settings. Levels default to one at full
	// detail; the first level's distance must be positive for switching to
	// happen, and the last one covers everything beyond, whatever it says.
	struct HeightfieldSpec
	{
		std::string path;		// resolved
		std::string authored;	// as written, for saving back
		std::string holes, holesAuthored;	// the hole mask, if any
		f32 size = 256.f, heightScale = 100.f, heightOffset = 0.f, skirt = 2.f;
		std::vector<HeightfieldLevel> levels;
		std::string Key() const { return PreparedHeightfield::Key(path, size, heightScale, heightOffset, skirt, levels); }
	};

	static HeightfieldSpec ReadHeightfieldSpec(const json &r, const std::string &assetRoot)
	{
		HeightfieldSpec spec;
		spec.authored = r.value("heightmap", std::string());
		spec.path = ResolveSceneAssetPathIn(assetRoot, spec.authored);
		spec.holesAuthored = r.value("holes", std::string());
		if (!spec.holesAuthored.empty()) spec.holes = ResolveSceneAssetPathIn(assetRoot, spec.holesAuthored);
		spec.size = std::max(1.f, r.value("size", spec.size));
		spec.heightScale = r.value("heightScale", spec.heightScale);
		spec.heightOffset = r.value("heightOffset", spec.heightOffset);
		spec.skirt = std::max(0.f, r.value("skirt", spec.skirt));
		if (r.contains("lods") && r["lods"].is_array())
			for (const auto &l : r["lods"])
			{
				HeightfieldLevel level;
				level.step = std::max(1u, l.value("step", 1u));
				level.distance = std::max(0.f, l.value("distance", 0.f));
				spec.levels.push_back(level);
			}
		if (spec.levels.empty()) spec.levels.push_back(HeightfieldLevel());
		return spec;
	}


	// shared: through Texture::LoadShared, so every scene and streamed cell
	// naming this file gets the one Texture - only for material maps,
	// which nothing mutates after load. A sprite or UI image may have its
	// filter or wrap changed per instance, so those keep their own copy.
	static std::shared_ptr<Texture> GetOrLoadTexture(const std::string &path, std::map<std::string, std::shared_ptr<Texture>> &cache, LoadedSceneAssets* outAssets, const bool shared = false, const bool clamp = false)
	{
		const std::string resolved = ResolveSceneAssetPath(path);
		if (resolved.empty()) return nullptr;
		const std::string key = (shared ? (clamp ? "shared|c|" : "shared|") : "") + resolved;
		std::map<std::string, std::shared_ptr<Texture>>::iterator it = cache.find(key);
		if (it != cache.end()) return it->second;
		std::shared_ptr<Texture> tex;
		if (shared) { Texture::CompressedLoads compressMaps; tex = Texture::LoadShared(resolved, TextureType::Texture, true, clamp); }
		if (!tex)
		{
			tex = std::make_shared<Texture>();
			tex->LoadTexture(resolved, TextureType::Texture);
		}
		cache[key] = tex;
		if (outAssets) outAssets->textures.push_back(tex);
		return tex;
	}

	// Cubemap as a JSON object with the six face paths (posx/negx/...).
	// Cached under a composite key so repeated skyboxMap refs share one
	// Texture. Face order matches SkyboxTest/RacingGame LoadTexture calls.
	static std::shared_ptr<Texture> GetOrLoadCubemap(const json &faces, std::map<std::string, std::shared_ptr<Texture>> &cache, LoadedSceneAssets* outAssets)
	{
		std::string posx = ResolveSceneAssetPath(faces.value("posx", std::string()));
		std::string negx = ResolveSceneAssetPath(faces.value("negx", std::string()));
		std::string posy = ResolveSceneAssetPath(faces.value("posy", std::string()));
		std::string negy = ResolveSceneAssetPath(faces.value("negy", std::string()));
		std::string posz = ResolveSceneAssetPath(faces.value("posz", std::string()));
		std::string negz = ResolveSceneAssetPath(faces.value("negz", std::string()));
		if (posx.empty() || negx.empty() || posy.empty() || negy.empty() || posz.empty() || negz.empty())
		{
			echo("WARNING: SceneSerializer - cubemap missing one or more faces (need posx/negx/posy/negy/posz/negz)");
			return nullptr;
		}
		std::string cacheKey = "cubemap|" + posx + "|" + negx + "|" + posy + "|" + negy + "|" + posz + "|" + negz;
		std::map<std::string, std::shared_ptr<Texture>>::iterator it = cache.find(cacheKey);
		if (it != cache.end()) return it->second;
		std::shared_ptr<Texture> tex = std::make_shared<Texture>();
		tex->LoadTexture(negx, TextureType::CubemapNegative_X);
		tex->LoadTexture(negy, TextureType::CubemapNegative_Y);
		tex->LoadTexture(negz, TextureType::CubemapNegative_Z);
		tex->LoadTexture(posx, TextureType::CubemapPositive_X);
		tex->LoadTexture(posy, TextureType::CubemapPositive_Y);
		tex->LoadTexture(posz, TextureType::CubemapPositive_Z);
		tex->SetRepeat(TextureRepeat::ClampToEdge, TextureRepeat::ClampToEdge, TextureRepeat::ClampToEdge);
		cache[cacheKey] = tex;
		if (outAssets) outAssets->textures.push_back(tex);
		return tex;
	}

	static std::shared_ptr<Texture> DeserializeTextureRef(const json &parent, const std::string &key, std::map<std::string, std::shared_ptr<Texture>> &textureCache, LoadedSceneAssets* outAssets, const bool shared)
	{
		if (parent.find(key) != parent.end())
		{
			if (parent[key].is_object())
				return GetOrLoadCubemap(parent[key], textureCache, outAssets);
			// "clampMaps" on a material: its maps cover one surface exactly
			// (a terrain tile's colour map) and must not wrap at the edges.
			return GetOrLoadTexture(parent[key].get<std::string>(), textureCache, outAssets, shared, shared && parent.value("clampMaps", false));
		}
		std::string dataKey = key + "Data";
		if (parent.find(dataKey) != parent.end())
		{
			// No natural dedup key for embedded data (unlike paths) -
			// always creates a fresh Texture.
			std::vector<uchar> bytes = Base64Decode(parent[dataKey].get<std::string>());
			std::shared_ptr<Texture> tex = std::make_shared<Texture>();
			tex->LoadTextureFromMemory(bytes, (uint32)bytes.size(), TextureType::Texture);
			if (outAssets) outAssets->textures.push_back(tex);
			return tex;
		}
		return nullptr;
	}

	static void ApplyCommonMaterialFields(IMaterial* mat, const json &j)
	{
		mat->SetOpacity(j.value("opacity", 1.0f));
		mat->SetTransparencyFlag(j.value("transparent", false));
		mat->SetCullFace(j.value("cullFace", (uint32)CullFace::BackFace));
		if (j.value("wireframe", false)) mat->StartRenderWireFrame(); else mat->StopRenderWireFrame();
		if (j.value("castingShadows", true)) mat->EnableCastingShadows(); else mat->DisableCastingShadows();
		if (j.value("depthTest", true)) mat->EnableDepthTest(); else mat->DisableDepthTest();
		if (j.value("depthWrite", true)) mat->EnableDepthWrite(); else mat->DisableDepthWrite();
		if (j.value("blending", false))
		{
			mat->EnableBlending();
			mat->BlendingFunction(j.value("blendSFactor", 0u), j.value("blendDFactor", 0u));
			mat->BlendingEquation(j.value("blendEquation", 0u));
		}
		else mat->DisableBlending();
		if (j.value("depthBias", false)) mat->EnableDethBias(j.value("depthBiasFactor", 0.0f), j.value("depthBiasUnits", 0.0f));
		else mat->DisableDethBias();
	}


	static std::shared_ptr<IMaterial> BuildMaterialBody(const json &j, std::map<std::string, std::shared_ptr<Texture>> &textureCache, LoadedSceneAssets* outAssets);

	// See the "asset" key in GetOrAddMaterial.
	// While a scene lit by a DDGI volume (ambient mode 3) is being read: every lit material it
	// builds - its own, and the ones a model brings from its file - is built to read the volume.
	// Only materials compiled with ShaderUsage::GlobalIllumination sample the probes, and nothing
	// gave that to a model's materials or to a material written by a tool: they took the plain
	// sky light, and a solved volume lit nothing.
	static bool g_loadingGI = false;

	static std::shared_ptr<IMaterial> BuildMaterial(const json &j, std::map<std::string, std::shared_ptr<Texture>> &textureCache, LoadedSceneAssets* outAssets)
	{
		std::shared_ptr<IMaterial> mat = BuildMaterialBody(j, textureCache, outAssets);
		if (mat && j.contains("asset") && j["asset"].is_string())
			mat->SetAssetPath(ResolveSceneAssetPath(j["asset"].get<std::string>()));
		return mat;
	}

	static std::shared_ptr<IMaterial> BuildMaterialBody(const json &j, std::map<std::string, std::shared_ptr<Texture>> &textureCache, LoadedSceneAssets* outAssets)
	{
		std::string kind = j.value("kind", "unsupported");
		if (kind == "generic")
		{
			ShaderOptions options = j.value("options", (ShaderOptions)0);
			// (CastShadows is the shadow pass's own material - it writes depth as its colour - not "this
			// casts shadows", which is "castingShadows"; left in a scene's material it drew every object
			// red with its depth)
			options &= ~(ShaderOptions)ShaderUsage::CastShadows;
			if (g_loadingGI && (options & (ShaderUsage::Diffuse | ShaderUsage::PBR))) options |= ShaderUsage::GlobalIllumination;
			// A lit surface is in the sun's shadow where the sun is shadowed - as the deferred light pass has
			// every pixel - unless it says otherwise ("receiveShadows": false). Asked of each material, the
			// forward view left out whatever forgot: the trees' leaves were never in any shadow there, their
			// crowns 27-68% brighter than in deferred.
			if ((options & (ShaderUsage::Diffuse | ShaderUsage::PBR)) && j.value("receiveShadows", true)) options |= ShaderUsage::DirectionalShadow;
			std::shared_ptr<GenericShaderMaterial> gm = std::make_shared<GenericShaderMaterial>(options);
			if ((j.find("color") != j.end())) gm->SetColor(Vec4FromJson(j["color"]));
			if ((j.find("specular") != j.end())) gm->SetSpecular(Vec4FromJson(j["specular"]));
			if ((j.find("displacementHeight") != j.end())) gm->SetDisplacementHeight(j["displacementHeight"].get<f32>());
			if ((j.find("reflectivity") != j.end())) gm->SetReflectivity(j["reflectivity"].get<f32>());
			if ((j.find("shininess") != j.end())) gm->SetShininess(j["shininess"].get<f32>());
			if ((j.find("metallic") != j.end())) gm->SetMetallic(j["metallic"].get<f32>());
			if ((j.find("roughness") != j.end())) gm->SetRoughness(j["roughness"].get<f32>());
			if (j.value("ssrEnabled", false)) gm->SetSSRStrength(j.value("ssrStrength", 1.f));
			if (j.value("wetness", 0.f) > 0.f || j.value("puddles", 0.f) > 0.f)
				gm->SetWetness(j.value("wetness", 0.f), j.value("puddles", 0.f), j.value("puddleSize", 3.f));
			// "emission": [r, g, b], "emissionStrength", "emissionUsesColorMap" - GenericShaderMaterial::SetEmission
			if (j.find("emission") != j.end() && j["emission"].is_array() && j["emission"].size() >= 3 && j.value("emissionStrength", 0.f) > 0.f)
				gm->SetEmission(Vec3(j["emission"][0].get<f32>(), j["emission"][1].get<f32>(), j["emission"][2].get<f32>()),
					j.value("emissionStrength", 0.f), j.value("emissionUsesColorMap", false));
			if (j.contains("albedoFloor") && j["albedoFloor"].is_number()) gm->SetAlbedoFloor(j["albedoFloor"].get<f32>());
			if (j.find("subsurface") != j.end() && j["subsurface"].is_number())
			{
				Vec3 c = gm->GetSubsurfaceColor();
				if (j.find("subsurfaceColor") != j.end() && j["subsurfaceColor"].is_array() && j["subsurfaceColor"].size() >= 3)
					c = Vec3(j["subsurfaceColor"][0].get<f32>(), j["subsurfaceColor"][1].get<f32>(), j["subsurfaceColor"][2].get<f32>());
				gm->SetSubsurface(c, j["subsurface"].get<f32>());
			}
			if ((j.contains("uvScale") && j["uvScale"].is_array() && j["uvScale"].size() >= 2) || (j.contains("uvOffset") && j["uvOffset"].is_array() && j["uvOffset"].size() >= 2))
			{
				Vec2 sc(1.f, 1.f), of(0.f, 0.f);
				if (j.contains("uvScale") && j["uvScale"].is_array() && j["uvScale"].size() >= 2) sc = Vec2(j["uvScale"][0].get<f32>(), j["uvScale"][1].get<f32>());
				if (j.contains("uvOffset") && j["uvOffset"].is_array() && j["uvOffset"].size() >= 2) of = Vec2(j["uvOffset"][0].get<f32>(), j["uvOffset"][1].get<f32>());
				gm->SetUVTransform(sc, of);
			}
			if (std::shared_ptr<Texture> t = DeserializeTextureRef(j, "colorMap", textureCache, outAssets, true)) gm->SetColorMap(t);
			if (std::shared_ptr<Texture> t = DeserializeTextureRef(j, "specularMap", textureCache, outAssets, true)) gm->SetSpecularMap(t);
			if (std::shared_ptr<Texture> t = DeserializeTextureRef(j, "normalMap", textureCache, outAssets, true)) gm->SetNormalMap(t);
			if (std::shared_ptr<Texture> t = DeserializeTextureRef(j, "displacementMap", textureCache, outAssets, true)) gm->SetDisplacementMap(t);
			if (std::shared_ptr<Texture> t = DeserializeTextureRef(j, "envMap", textureCache, outAssets, true)) gm->SetEnvMap(t);
			if (std::shared_ptr<Texture> t = DeserializeTextureRef(j, "refractMap", textureCache, outAssets, true)) gm->SetRefractMap(t);
			if (j.find("alphaCutoff") != j.end()) gm->SetAlphaCutoff(j.value("alphaCutoff", 0.5f));
			if (j.contains("lightThrough")) gm->SetLightThrough(j.value("lightThrough", 0.f));
			if (j.contains("shadowLift")) gm->SetShadowLift(j.value("shadowLift", 0.f));
			if (j.contains("impostor") && j["impostor"].is_array() && j["impostor"].size() >= 3)
			{
				if (j["impostor"].size() >= 4)
				{
					const f32 w = j["impostor"][3].get<f32>();
					gm->SetImpostorFullSphere(w - (w > 3.5f ? 4.f : 0.f) > 1.5f);
					gm->SetImpostorDepth(w > 3.5f);
				}
				gm->SetImpostor(j["impostor"][0].get<f32>(), j["impostor"][1].get<f32>(), j["impostor"][2].get<f32>());
			}
			if (j.contains("wind") && j["wind"].is_array() && j["wind"].size() >= 3)
				gm->SetWind(j["wind"][0].get<f32>(), j["wind"][1].get<f32>(), j["wind"][2].get<f32>(), j["wind"].size() >= 4 ? j["wind"][3].get<f32>() : 0.f);
			if (std::shared_ptr<Texture> t = DeserializeTextureRef(j, "skyboxMap", textureCache, outAssets)) gm->SetSkyboxMap(t);
			if (std::shared_ptr<Texture> t = DeserializeTextureRef(j, "metallicRoughnessMap", textureCache, outAssets, true)) gm->SetMetallicRoughnessMap(t);
			if (std::shared_ptr<Texture> t = DeserializeTextureRef(j, "emissionMap", textureCache, outAssets, true)) gm->SetEmissionMap(t);
			ApplyCommonMaterialFields(gm.get(), j);
			return gm;
		}
		else if (kind == "custom")
		{
			std::shared_ptr<CustomShaderMaterial> cm;
			if (j.find("shaderFile") != j.end())
				cm = std::make_shared<CustomShaderMaterial>(ResolveSceneAssetPath(j.value("shaderFile", std::string())));
			else if (j.find("surface") != j.end())
				cm = std::make_shared<CustomShaderMaterial>();
			else
			{
				// (a scene saved with the old renderer's shader text alone: nothing the renderer draws)
				echo("WARNING: SceneSerializer - skipping a CustomShaderMaterial entry with neither shaderFile nor surface");
				return nullptr;
			}
			if (j.find("surface") != j.end()) cm->SetSurfaceSource(j["surface"].get<std::string>());

			// Parameter values (Float/Color Parameter nodes). Declared
			// before ApplyCommonMaterialFields, and after the samplers
			// below would be fine too - neither clears them any more.
			if (j.find("parameters") != j.end() && j["parameters"].is_object())
			{
				for (auto it = j["parameters"].begin(); it != j["parameters"].end(); ++it)
				{
					const json &pj = it.value();
					Vec4 v;
					if (pj.contains("value") && pj["value"].is_array() && pj["value"].size() >= 4)
						v = Vec4(pj["value"][0].get<f32>(), pj["value"][1].get<f32>(), pj["value"][2].get<f32>(), pj["value"][3].get<f32>());
					cm->DeclareParameter(it.key(), pj.value("vector", true), v);
				}
			}

			// Rebind the samplers saved alongside the shader. Order matters:
			// AddSampler hands out unit indices sequentially, so these have
			// to go back in the order they were written.
			if (j.find("samplers") != j.end() && j["samplers"].is_array())
			{
				for (auto &sj : j["samplers"])
				{
					const std::string name = sj.value("name", std::string());
					if (name.empty()) continue;
					// Shared, like a generic material's maps: a terrain's
					// layer textures are named by every tile.
					// ("data": a map of numbers, not colours - its own texture, never block-compressed)
					const bool dataMap = sj.value("data", false);
					if (std::shared_ptr<Texture> t = DeserializeTextureRef(sj, "texture", textureCache, outAssets, !dataMap))
					{
						if (dataMap) t->SetDataMap(true);
						cm->AddSampler(name, t);
					}
				}
			}

			ApplyCommonMaterialFields(cm.get(), j);
			return cm;
		}
		echo("WARNING: SceneSerializer - skipping an unsupported material entry on load");
		return nullptr;
	}


	// Scene load shares identical renderables (same JSON description) between
	// components: a thousand identical cubes or lamps were a thousand
	// geometries, and the renderer's automatic instancing only merges meshes
	// that share geometry, so none of them batched. Weak, so a renderable
	// nothing uses any more is still freed. Safe because nothing edits a
	// component's renderable in place - changing one in the editor rebuilds
	// it from JSON.
	//
	// Construct with the renderable's JSON and the output slot: on a cache
	// hit the slot is filled at once; otherwise whatever the caller builds
	// into it is cached when this goes out of scope, unless Forget()ed.
	class SharedRenderableSlot
	{
	public:
		SharedRenderableSlot(const json &j, std::shared_ptr<Renderable> &out) : out(out), key(j.dump()), remember(true)
		{
			std::map<std::string, std::weak_ptr<Renderable> >::iterator it = Cache().find(key);
			if (it == Cache().end()) return;
			out = it->second.lock();
			if (out) remember = false;
			else Cache().erase(it);
		}
		~SharedRenderableSlot() { if (remember && out) Cache()[key] = out; }
		void Forget() { remember = false; }
	private:
		static std::map<std::string, std::weak_ptr<Renderable> > &Cache()
		{
			static std::map<std::string, std::weak_ptr<Renderable> > cache;
			return cache;
		}
		std::shared_ptr<Renderable> &out;
		std::string key;
		bool remember;
	};

	static bool RenderableHasBones(const std::shared_ptr<Renderable> &r)
	{
		for (size_t i = 0; i < r->Geometries.size(); i++)
			if (r->Geometries[i] && r->Geometries[i]->materialProperties.haveBones) return true;
		return false;
	}

	static std::shared_ptr<Renderable> DeserializeRenderable(const json &j, LoadedSceneAssets* outAssets)
	{
		if (j.is_null()) return nullptr;
		std::string kind = j.value("kind", "");
		std::shared_ptr<Renderable> r;
		// Nothing: a level of detail past which a part of an object is not drawn at all (a tree's wood
		// where its leaves' level becomes an impostor of the whole tree). A primitive never built has
		// no geometry, so the level lists no meshes.
		if (kind == "none") return std::make_shared<Primitive>();
		if (kind == "model")
		{
			// Shared like primitives (see SharedRenderableSlot), which also
			// stops every copy of a prop re-parsing its file - unless the
			// model is skinned: its skeleton is posed per object, so skinned
			// models keep one copy each.
			SharedRenderableSlot shared(j, r);
			if (r && !RenderableHasBones(r)) { if (outAssets) outAssets->renderables.push_back(r); return r; }
			r = std::make_shared<Model>(ResolveSceneAssetPath(j.value("path", std::string())), j.value("mergeMeshes", true));
			if (RenderableHasBones(r)) shared.Forget();
		}
		else if (kind == "simplified")
		{
			// (the model with a share of its triangles: SimplifiedModel, one for
			// a file and a ratio)
			r = SimplifiedModel::LoadShared(ResolveSceneAssetPath(j.value("path", std::string())), j.value("ratio", 0.25f));
		}
		else if (kind == "text")
		{
			// No font pooling/dedup - each loaded Text gets its own Font
			// instance, matching what direct C++ construction would do
			// anyway; out of scope to optimize here. The Font isn't
			// tracked in LoadedSceneAssets - Text doesn't expose a way
			// to retrieve/free it separately, and it's a small,
			// self-contained allocation, not part of the material/
			// texture/renderable pools this manifest targets.
			Font* font = new Font(ResolveSceneAssetPath(j.value("font", std::string())), j.value("fontSize", 16.0f));
			std::string text = j.value("text", std::string());
			f32 charWidth = j.value("charWidth", 1.0f);
			f32 charHeight = j.value("charHeight", 1.0f);
			if (j.find("charColors") != j.end())
			{
				std::vector<Vec4> colors;
				for (auto &cj : j["charColors"]) colors.push_back(Vec4FromJson(cj));
				r = std::make_shared<Text>(font, text, charWidth, charHeight, colors);
			}
			else
			{
				Vec4 color = (j.find("color") != j.end()) ? Vec4FromJson(j["color"]) : Vec4(1, 1, 1, 1);
				r = std::make_shared<Text>(font, text, charWidth, charHeight, color);
			}
		}
		else if (kind == "decal")
		{
			bool haveBones = j.value("haveBones", false);
			std::vector<DecalVertex> verts;
			if (j.find("vertices") != j.end())
			{
				for (auto &vj : j["vertices"])
				{
					DecalVertex dv;
					dv.vertex = vj.find("vertex") != vj.end() ? Vec3FromJson(vj["vertex"]) : Vec3();
					dv.normal = vj.find("normal") != vj.end() ? Vec3FromJson(vj["normal"]) : Vec3();
					if (vj.find("uv") != vj.end()) dv.uv = Vec2(vj["uv"][0].get<f32>(), vj["uv"][1].get<f32>());
					if (haveBones)
					{
						if (vj.find("bonesID") != vj.end()) dv.bonesID = Vec4FromJson(vj["bonesID"]);
						if (vj.find("bonesWeight") != vj.end()) dv.bonesWeight = Vec4FromJson(vj["bonesWeight"]);
					}
					verts.push_back(dv);
				}
			}
			r = std::make_shared<Decal>(verts, haveBones);
		}
		else if (kind == "primitive")
		{
			SharedRenderableSlot shared(j, r);
			if (r) { if (outAssets) outAssets->renderables.push_back(r); return r; }

			bool smooth = j.value("smooth", false);
			bool flip = j.value("flip", false);
			// Always, whatever the file says: every scene saved before the
			// editor started requesting tangents carries false, and a
			// normal-mapped Generic material on such a primitive does not
			// draw at all on Vulkan/Metal (its pipeline reads aTangent). No
			// UI ever set this deliberately, so there is no intent to honour.
			const bool tb = true;
			std::string shape = j.value("shape", "");

			if (shape == "Cube") r = std::make_shared<Cube>(j.value("width", 1.0f), j.value("height", 1.0f), j.value("depth", 1.0f), smooth, flip, tb);
			else if (shape == "Sphere") r = std::make_shared<Sphere>(j.value("radius", 1.0f), j.value("segmentsW", 16u), j.value("segmentsH", 16u), smooth, j.value("halfSphere", false), flip, tb);
			else if (shape == "Cone") r = std::make_shared<Cone>(j.value("radius", 1.0f), j.value("height", 1.0f), j.value("segmentsW", 16u), j.value("segmentsH", 16u), j.value("openEnded", false), smooth, flip, tb);
			else if (shape == "Cylinder") r = std::make_shared<Cylinder>(j.value("radius", 1.0f), j.value("height", 1.0f), j.value("segmentsW", 16u), j.value("segmentsH", 16u), j.value("openEnded", false), smooth, flip, tb);
			else if (shape == "Plane") r = std::make_shared<Plane>(j.value("width", 1.0f), j.value("height", 1.0f), smooth, flip, tb, j.value("segments", 1u));
			// Explicit bounds, not half extents: see Card.h.
			else if (shape == "ImpostorQuad") r = std::make_shared<ImpostorQuad>(j.value("radius", 1.f), j.value("centre", 0.f));
			else if (shape == "Card") r = std::make_shared<Card>(j.value("left", -0.5f), j.value("right", 0.5f), j.value("bottom", 0.f), j.value("top", 1.f), j.value("crossed", true));
			else if (shape == "Capsule") r = std::make_shared<Capsule>(j.value("radius", 1.0f), j.value("height", 1.0f), j.value("numRings", 8u), j.value("segmentsW", 16u), j.value("segmentsH", 16u), smooth, flip, tb);
			else if (shape == "Torus") r = std::make_shared<Torus>(j.value("radius", 1.0f), j.value("tube", 0.3f), j.value("segmentsW", 60u), j.value("segmentsH", 6u), smooth, flip, tb);
			else if (shape == "TorusKnot") r = std::make_shared<TorusKnot>(j.value("radius", 1.0f), j.value("tube", 0.3f), j.value("segmentsW", 60u), j.value("segmentsH", 6u), j.value("p", 2.0f), j.value("q", 3.0f), j.value("heightScale", 1u), smooth, flip, tb);
			else if (shape == "Tree")
			{
				const std::string name = j.value("species", "Oak");
				uint32 species = TreeSpecies::Oak;
				for (uint32 k = 0; k < TreeSpecies::Count; k++) if (name == TreeMesh::SpeciesName(k)) species = k;
				// One mesh for every object that is the same individual: a wood of a few
				// individuals is then a few meshes drawn many times each, and is grown once.
				static std::map<std::string, std::weak_ptr<Renderable> > grown;
				const std::string key = name + "/" + std::to_string(j.value("seed", 1u)) + "/" + j.value("part", "wood") + "/" + std::to_string(j.value("detail", 0u)) + "/" + std::to_string(j.value("sprays", 1u)) + (j.value("forShadow", false) ? "/shadow" : "");   // (a shadow's own: see SetShadowRenderable)
				r = grown[key].lock();
				if (!r)
				{
					r = std::make_shared<TreeMesh>(species, j.value("seed", 1u), j.value("part", "wood") == "leaves" ? (uint32)TreePart::Leaves : (uint32)TreePart::Wood, j.value("detail", 0u), j.value("sprays", 1u));
					grown[key] = r;
				}
			}
			else if (shape == "GrassTuft")
			{
				auto colour = [&j](const char* key, const Vec3 &or_) {
					if (!j.contains(key) || !j[key].is_array() || j[key].size() < 3) return or_;
					return Vec3(j[key][0].get<f32>(), j[key][1].get<f32>(), j[key][2].get<f32>());
				};
				r = std::make_shared<GrassTuft>(j.value("blades", 9u), j.value("height", 0.4f), j.value("spread", 0.3f), j.value("seed", 1u),
					colour("base", Vec3(0.20f, 0.27f, 0.08f)), colour("tip", Vec3(0.60f, 0.66f, 0.24f)), j.value("flowers", 0u), colour("flower", Vec3(1.f, 1.f, 1.f)),
					j.value("bladeWidth", 0.018f));
			}
			else echo("WARNING: SceneSerializer - unrecognized primitive shape on load: " + shape);
		}
		// (uvMetres: the picture repeated every so many metres - see Primitive::TileTexcoords)
		if (Primitive* pr = dynamic_cast<Primitive*>(r.get())) { const f32 um = j.value("uvMetres", 0.f); if (um > 0.f) pr->TileTexcoords(um); }
		if (r && outAssets) outAssets->renderables.push_back(r);
		return r;
	}

	// Mirrors SerializePhysicsShape - reused by both the flat "Physics"
	// component case and Vehicle's nested "chassis" (an orphan
	// IPhysicsComponent* the vehicle owns directly, not a tree-attached
	// component).
	static std::shared_ptr<IPhysicsComponent> DeserializePhysicsShape(const json &j, IPhysics* physics)
	{
		if (!physics) { echo("WARNING: SceneSerializer - can't rebuild a physics shape, LoadScene() was called with physics == NULL"); return nullptr; }
		std::string shape = j.value("shape", "");
		f32 mass = j.value("mass", 0.0f);
		bool ghost = j.value("ghost", false);
		if (shape == "Box") return physics->CreateBox(j.value("width", 1.0f), j.value("height", 1.0f), j.value("depth", 1.0f), mass, ghost);
		if (shape == "Sphere") return physics->CreateSphere(j.value("radius", 1.0f), mass, ghost);
		if (shape == "Capsule") return physics->CreateCapsule(j.value("radius", 1.0f), j.value("height", 1.0f), mass, ghost);
		if (shape == "Cone") return physics->CreateCone(j.value("radius", 1.0f), j.value("height", 1.0f), mass, ghost);
		if (shape == "Cylinder") return physics->CreateCylinder(j.value("radius", 1.0f), j.value("height", 1.0f), mass, ghost);
		if (shape == "StaticPlane") return physics->CreateStaticPlane((j.find("normal") != j.end()) ? Vec3FromJson(j["normal"]) : Vec3(0, 1, 0), j.value("constant", 0.0f), mass, ghost);
		if (shape == "ConvexHull")
		{
			std::vector<Vec3> pts;
			if (j.find("points") != j.end()) for (auto &p : j["points"]) pts.push_back(Vec3FromJson(p));
			return physics->CreateConvexHull(pts, mass, ghost);
		}
		if (shape == "ConvexTriangleMesh" || shape == "TriangleMesh")
		{
			std::vector<uint32> idx;
			std::vector<Vec3> vtx;
			if (j.find("indices") != j.end()) for (auto &i : j["indices"]) idx.push_back(i.get<uint32>());
			if (j.find("vertices") != j.end()) for (auto &v : j["vertices"]) vtx.push_back(Vec3FromJson(v));
			return (shape == "ConvexTriangleMesh") ? physics->CreateConvexTriangleMesh(idx, vtx, mass, ghost) : physics->CreateTriangleMesh(idx, vtx, mass, ghost);
		}
		if (shape == "MultipleSphere")
		{
			std::vector<Vec3> pos;
			std::vector<f32> rad;
			if (j.find("positions") != j.end()) for (auto &p : j["positions"]) pos.push_back(Vec3FromJson(p));
			if (j.find("radii") != j.end()) for (auto &r : j["radii"]) rad.push_back(r.get<f32>());
			return physics->CreateMultipleSphere(pos, rad, mass, ghost);
		}
		echo("WARNING: SceneSerializer - skipping a physics component with an unsupported shape on load: " + shape);
		return nullptr;
	}

	static void DeserializeComponent(GameObject* go, const json &j, const std::vector<std::shared_ptr<IMaterial>> &materialsById, std::map<std::string, std::shared_ptr<Texture>> &textureCache, std::map<std::string, std::shared_ptr<Font>> &fontCache, IPhysics* physics, sol::state* lua, LoadedSceneAssets* outAssets)
	{
		std::string type = j.value("type", "");

		if (type == "RenderingComponent")
		{
			// A 2D character has no `renderable` or single `material`: its
			// .p3d2d says what geometry to build and each sprite brings its
			// own. Give it a placeholder to construct with - ApplyCharacter2D
			// below replaces the geometry wholesale.
			const bool isCharacter2D = (j.find("character2D") != j.end() && j["character2D"].is_string()
				&& !j["character2D"].get<std::string>().empty());
			// Same story: TileMap2D::Rebuild() replaces the geometry on the
			// first Update() after load, so all this has to do is construct.
			const bool isTileMap2D = j.value("tileMap2D", false);
			const bool isGenerated = isCharacter2D || isTileMap2D;

			// A terrain tile brings every detail level at once: level 0 is
			// the component's renderable, the rest go through AddLOD below.
			const json rj = j.value("renderable", json());
			const bool isHeightfield = rj.is_object() && rj.value("kind", std::string()) == "heightfield";
			f32 lod0Distance = 0.f;
			std::vector<std::pair<std::shared_ptr<Renderable>, f32> > extraLods;
			std::shared_ptr<Renderable> renderable;
			if (isGenerated)
				renderable = std::make_shared<Plane>(1.f, 1.f);
			else if (isHeightfield)
			{
				const HeightfieldSpec spec = ReadHeightfieldSpec(rj, g_sceneAssetRoot);
				std::shared_ptr<PreparedHeightfield> prepared = AssetBundle::TakeHeightfield(spec.Key());
				if (!prepared)
				{
					prepared = std::make_shared<PreparedHeightfield>();
					if (!PreparedHeightfield::Prepare(spec.path, spec.size, spec.heightScale, spec.heightOffset, spec.skirt, spec.levels, *prepared, spec.holes))
						prepared.reset();
				}
				if (prepared)
				{
					const std::shared_ptr<const HeightfieldData> data = prepared->data;
					for (size_t i = 0; i < prepared->meshes.size(); i++)
					{
						std::shared_ptr<Heightfield> hf = std::make_shared<Heightfield>(std::move(prepared->meshes[i]), data, spec.levels[i].step);
						hf->source.heightmap = spec.authored;
						hf->source.holes = spec.holesAuthored;
						hf->source.heightScale = spec.heightScale;
						hf->source.heightOffset = spec.heightOffset;
						hf->source.skirt = spec.skirt;
						hf->source.levels = spec.levels;
						if (outAssets) outAssets->renderables.push_back(hf);
						// The last level covers everything beyond.
						const bool last = (i + 1 == prepared->meshes.size());
						const f32 reach = last ? 1e9f : spec.levels[i].distance;
						if (i == 0) { renderable = hf; lod0Distance = (prepared->meshes.size() > 1) ? std::max(reach, 0.001f) : 0.f; }
						else extraLods.push_back(std::make_pair(std::static_pointer_cast<Renderable>(hf), reach));
					}
				}
			}
			else
				renderable = DeserializeRenderable(rj, outAssets);
			if (!renderable) { echo("WARNING: SceneSerializer - skipping RenderingComponent, couldn't rebuild its renderable"); return; }
			uint32 matId = j.value("material", (uint32)0xFFFFFFFF);
			std::shared_ptr<IMaterial> mat = (matId < materialsById.size()) ? materialsById[matId] : nullptr;

			// Models: rebuild per-submesh materials from the .p3dm (texture
			// paths resolve next to the package). Applying one serialized
			// material to every mesh dropped package textures on reload.
			// (a Decal is a Model by inheritance, but has no package of its own: it is drawn with the
			// material the scene gave it. Rebuilt "from its package" it came out black.)
			const bool isModel = (dynamic_cast<Model*>(renderable.get()) != NULL) && (dynamic_cast<Decal*>(renderable.get()) == NULL);
			if (!isGenerated && !isModel && !mat)
			{ echo("WARNING: SceneSerializer - skipping RenderingComponent, its material couldn't be rebuilt"); return; }
			if (isGenerated && !mat) mat = std::make_shared<GenericShaderMaterial>(ShaderUsage::Color);

			std::shared_ptr<RenderingComponent> rc;
			// ...unless the scene gave the model a shader of its own. A package's
			// materials are textures and numbers; a custom shader is somebody's
			// decision about how this thing is drawn here (a boulder read from the
			// world on three sides, with no texture coordinates to its name), and
			// rebuilding the package's over it threw that away without a word.
			const bool wearsScenes = isModel && dynamic_cast<CustomShaderMaterial*>(mat.get()) != NULL;
			if (isModel && !wearsScenes)
			{
				// Same flags CreateRenderingModel uses: Diffuse + Skinning +
				// the three receive-side shadow samplers. Dropping the shadow
				// flags here (an earlier "maps may not exist yet on load"
				// precaution) left every model reloaded from a scene file
				// unable to sample shadow maps - BindShadowMaps() gates on
				// material->IsCastingShadows(), which those flags set - so a
				// house that cast into the map still looked fully lit with
				// no self-shadowing after save/reload. Empty map lists just
				// bind nothing; HaveShadowMap on each light stays false.
				//
				// Skinning unconditionally, NOT only when the component
				// carries a serialized "skeletonAnimation". A rig can also
				// be driven entirely from a script - load a clip,
				// createInstance(rc), playClip() - and nothing about that
				// appears in the scene file. Those models got the unskinned
				// variant, so the clip played, the bone matrices were
				// computed and uploaded every frame, and the vertex shader
				// ignored them: the mesh stood in bind pose for ever.
				// BuildMaterials() masks Skinning straight back off for any
				// submesh whose geometry has no bone data.
				ShaderOptions opts = ShaderUsage::Diffuse | ShaderUsage::Skinning
					| ShaderUsage::DirectionalShadow | ShaderUsage::PointShadow | ShaderUsage::SpotShadow;
				if (g_loadingGI) opts |= ShaderUsage::GlobalIllumination;
				// Cutout is the scene's to say as well: a package does not
				// record that its leaves, fences or hair are cards with holes
				// in them. A model whose saved material has Alpha Cutout on is
				// built with it on every submesh - one whose texture has no
				// holes loses nothing to the test - and keeps its cutoff.
				GenericShaderMaterial* savedCut = dynamic_cast<GenericShaderMaterial*>(mat.get());
				const bool cutout = savedCut && (savedCut->GetOptions() & ShaderUsage::AlphaTest);
				if (cutout) opts |= ShaderUsage::AlphaTest;
#ifdef LUA_BINDINGS
				rc = lua
					? std::static_pointer_cast<RenderingComponent>(std::make_shared<LUA_RenderingComponent>(renderable, opts))
					: std::make_shared<RenderingComponent>(renderable, opts);
#else
				rc = std::make_shared<RenderingComponent>(renderable, opts);
#endif
				for (size_t m = 0; cutout && m < rc->GetMeshes().size(); m++)
				{
					GenericShaderMaterial* g = dynamic_cast<GenericShaderMaterial*>(rc->GetMeshes()[m]->Material.get());
					if (g) g->SetAlphaCutoff(savedCut->GetAlphaCutoff());
					// A surface whose holes are cut by the test is solid where it
					// is not cut - unless the scene's material says it is seen
					// through as well. A package often gives its leaves an opacity
					// a little under one (an exporter's way of saying "this
					// texture has alpha"), and BuildMaterials() draws anything
					// under one blended: after everything solid, and writing depth
					// across the whole of each card. The leaves came out pale, and
					// whatever see-through thing lay behind them - water, glass -
					// had a card-shaped hole in it.
					if (g && g->IsTransparent() && !mat->IsTransparent())
					{
						g->SetOpacity(1.f);
						g->SetTransparencyFlag(false);
						g->DisableBlending();
					}
				}
				// The materials are the package's again, but which faces are
				// drawn is the scene's to say: a model made double-sided in
				// the editor (a building whose walls have one side) stays
				// that way. The saved material is submesh 0's, so only the
				// submeshes that agree with submesh 0 follow it.
				if (mat && !rc->GetMeshes().empty() && rc->GetMeshes()[0]->Material
					&& rc->GetMeshes()[0]->Material->GetCullFace() != mat->GetCullFace())
				{
					const uint32 built = rc->GetMeshes()[0]->Material->GetCullFace();
					for (size_t m = 0; m < rc->GetMeshes().size(); m++)
						if (rc->GetMeshes()[m]->Material && rc->GetMeshes()[m]->Material->GetCullFace() == built)
							rc->GetMeshes()[m]->Material->SetCullFace(mat->GetCullFace());
				}
				// Likewise how shiny it is: an import that came in with a
				// full white highlight and was toned down in the editor
				// keeps the scene's value. Roughness rides along: the PBR
				// lobe is what a deferred scene actually shows, and a
				// package's 0 is a mirror.
				GenericShaderMaterial* saved = dynamic_cast<GenericShaderMaterial*>(mat.get());
				GenericShaderMaterial* first = rc->GetMeshes().empty() ? NULL : dynamic_cast<GenericShaderMaterial*>(rc->GetMeshes()[0]->Material.get());
				if (saved && first)
				{
					const Vec4 builtKs = first->GetSpecular();
					const f32 builtShine = first->GetShininess();
					const f32 builtRough = first->GetRoughness();
					const Vec4 &ks = saved->GetSpecular();
					const bool differs = ks.x != builtKs.x || ks.y != builtKs.y || ks.z != builtKs.z || saved->GetShininess() != builtShine
						|| saved->GetRoughness() != builtRough;
					for (size_t m = 0; differs && m < rc->GetMeshes().size(); m++)
					{
						GenericShaderMaterial* g = dynamic_cast<GenericShaderMaterial*>(rc->GetMeshes()[m]->Material.get());
						if (!g) continue;
						const Vec4 &k = g->GetSpecular();
						if (k.x != builtKs.x || k.y != builtKs.y || k.z != builtKs.z || g->GetShininess() != builtShine
							|| g->GetRoughness() != builtRough) continue;
						g->SetSpecular(ks);
						g->SetShininess(saved->GetShininess());
						g->SetRoughness(saved->GetRoughness());
					}
				}
			}
			else
			{
#ifdef LUA_BINDINGS
				rc = lua
					? std::static_pointer_cast<RenderingComponent>(std::make_shared<LUA_RenderingComponent>(renderable, mat, lod0Distance))
					: std::make_shared<RenderingComponent>(renderable, mat, lod0Distance);
#else
				rc = std::make_shared<RenderingComponent>(renderable, mat, lod0Distance);
#endif
				for (size_t l = 0; l < extraLods.size(); l++)
					rc->AddLOD(extraLods[l].first, extraLods[l].second, mat);
			}
			// Further levels of detail, for anything but a terrain tile (which
			// brings its own): "lods": [ { "distance": where this level takes
			// over, "renderable": ..., "material": id }, ... ], nearest first.
			// A tree that is a few thousand triangles close to is a card with
			// its picture on it at a hundred metres, and a forest of them was
			// most of what a frame drew.
			if (!isGenerated && !isHeightfield && j.contains("lods") && j["lods"].is_array())
			{
				std::vector<std::shared_ptr<Renderable> > levelRenderable;
				std::vector<std::shared_ptr<IMaterial> > levelMaterial;
				std::vector<f32> levelFrom;
				for (const auto &l : j["lods"])
				{
					if (!l.is_object()) continue;
					const f32 from = l.value("distance", 0.f);
					const uint32 lm = l.value("material", (uint32)0xFFFFFFFF);
					std::shared_ptr<IMaterial> lmat = (lm < materialsById.size()) ? materialsById[lm] : nullptr;
					// One renderable for every object that asks for the same one:
					// five hundred trees with the same card are then five hundred
					// copies of one mesh, which is what lets them be drawn together.
					// (Weak: it lives as long as something uses it.)
					static std::map<std::string, std::weak_ptr<Renderable> > sharedLevels;
					const bool own = l.value("ownMaterials", false);
					std::shared_ptr<Renderable> lr;
					if (from > 0.f && (lmat || own))
					{
						const std::string key = l.value("renderable", json()).dump();
						std::map<std::string, std::weak_ptr<Renderable> >::iterator hit = sharedLevels.find(key);
						if (hit != sharedLevels.end()) lr = hit->second.lock();
						if (!lr)
						{
							lr = DeserializeRenderable(l.value("renderable", json()), outAssets);
							if (lr) sharedLevels[key] = lr;
						}
					}
					if (!lr) { echo("WARNING: SceneSerializer - a level of detail could not be rebuilt and is left out"); continue; }
					levelRenderable.push_back(lr); levelMaterial.push_back(own ? std::shared_ptr<IMaterial>() : lmat); levelFrom.push_back(from);
				}
				if (!levelRenderable.empty())
				{
					rc->SetFirstLODDistance(levelFrom[0]);
					// (a simplified level by itself before the ones given, where there is room)
					{
						const Vec3 sc = go->GetScale();
						rc->AddAutomaticLODs(renderable->GetBoundingSphereRadius() * std::max(std::fabs(sc.x), std::max(std::fabs(sc.y), std::fabs(sc.z))), levelFrom[0]);
					}
					for (size_t l = 0; l < levelRenderable.size(); l++)
					{
						const f32 reach = (l + 1 < levelRenderable.size()) ? levelFrom[l + 1] : 1e9f;
						if (levelMaterial[l]) rc->AddLOD(levelRenderable[l], reach, levelMaterial[l]);
						else rc->AddLODOwnMaterials(levelRenderable[l], reach);
					}
				}
			}
			if (j.value("cullTest", true)) rc->EnableCullTest(); else rc->DisableCullTest();
			if (j.value("castingShadows", true)) rc->EnableCastShadows(); else rc->DisableCastShadows();
			// ("shadowDetail": the share of the model's triangles its shadow is drawn with)
			if (j.contains("shadowDistance")) rc->SetShadowDistance(j.value("shadowDistance", 0.f));
			if (j.contains("shadowDetail")) rc->SetShadowDetail(j.value("shadowDetail", 0.f));
			else if (j.contains("shadowRenderable") && j["shadowRenderable"].is_object())
			{
				std::shared_ptr<Renderable> sr = DeserializeRenderable(j["shadowRenderable"], outAssets);
				if (sr) rc->SetShadowRenderable(sr);
			}
			// Levels of detail for a model that was given none ("autoLod": false to
			// leave this one as it is).
			if (!isGenerated && !isHeightfield && j.value("autoLod", true) && !j.contains("skeletonAnimation")
				&& !(j.contains("lods") && j["lods"].is_array() && !j["lods"].empty()))
			{
				const Vec3 sc = go->GetScale();
				rc->AddAutomaticLODs(renderable->GetBoundingSphereRadius() * std::max(std::fabs(sc.x), std::max(std::fabs(sc.y), std::fabs(sc.z))));
			}
			// "reflections": true - screen-space reflections on every material the thing is drawn with,
			// at every level of detail. A model's materials are its package's, and a package does not say
			// a surface is one that reflects: a car's paint and glass were as dull as its tyres. How much
			// each surface reflects stays its own (the SSR pass weighs by Fresnel and roughness: glossy
			// paint and glass do, rubber and rough plastic hardly).
			// (a number is how strongly: SetSSRStrength)
			const f32 reflections = j.contains("reflections") ? (j["reflections"].is_number() ? j["reflections"].get<f32>()
				: (j["reflections"].is_boolean() && j["reflections"].get<bool>() ? 1.f : 0.f)) : 0.f;
			if (reflections > 0.f)
				for (uint32 l = 0; l < rc->GetLODSize(); l++)
				{
					std::vector<RenderingMesh*> &ms = rc->GetMeshes(l);
					for (size_t m = 0; m < ms.size(); m++)
						if (GenericShaderMaterial* g = ms[m] ? dynamic_cast<GenericShaderMaterial*>(ms[m]->Material.get()) : NULL)
							g->SetSSRStrength(reflections);
				}
			// "wetness" / "puddles" / "puddleSize": the same, for a wet surface (GenericShaderMaterial::
			// SetWetness) - a model's road is drawn with its package's materials, never the scene's
			if (j.value("wetness", 0.f) > 0.f || j.value("puddles", 0.f) > 0.f)
				for (uint32 l = 0; l < rc->GetLODSize(); l++)
				{
					std::vector<RenderingMesh*> &ms = rc->GetMeshes(l);
					for (size_t m = 0; m < ms.size(); m++)
						if (GenericShaderMaterial* g = ms[m] ? dynamic_cast<GenericShaderMaterial*>(ms[m]->Material.get()) : NULL)
							g->SetWetness(j.value("wetness", 0.f), j.value("puddles", 0.f), j.value("puddleSize", 3.f));
				}
			// "emission": [{ "material": <the model's own material name>, "color": [r, g, b], "strength",
			// "usesColorMap" }] - which of a model's surfaces give off light (a lamp's glass and bulb, not
			// its post): its package says nothing of it. The name is the one the model was made with
			// (RenderingMesh's Geometry materialProperties.Name); "*" is all of them.
			if (j.find("emission") != j.end() && j["emission"].is_array())
				for (const json &e : j["emission"])
				{
					if (!e.is_object()) continue;
					const std::string name = e.value("material", std::string("*"));
					Vec3 c(1.f, 1.f, 1.f);
					if (e.find("color") != e.end() && e["color"].is_array() && e["color"].size() >= 3)
						c = Vec3(e["color"][0].get<f32>(), e["color"][1].get<f32>(), e["color"][2].get<f32>());
					const f32 strength = e.value("strength", 1.f);
					const bool usesMap = e.value("usesColorMap", false);
					for (uint32 l = 0; l < rc->GetLODSize(); l++)
					{
						std::vector<RenderingMesh*> &ms = rc->GetMeshes(l);
						for (size_t m = 0; m < ms.size(); m++)
						{
							if (!ms[m] || !ms[m]->Geometry || (name != "*" && ms[m]->Geometry->materialProperties.Name != name)) continue;
							if (GenericShaderMaterial* g = dynamic_cast<GenericShaderMaterial*>(ms[m]->Material.get()))
								g->SetEmission(c, strength, usesMap);
						}
					}
				}
			go->AddComponent(rc);

			if (j.find("skeletonAnimation") != j.end())
			{
				const json &sa = j["skeletonAnimation"];
				std::string path = ResolveSceneAssetPath(sa.value("path", std::string()));
				if (!path.empty())
				{
					std::shared_ptr<SkeletonAnimation> anim = std::make_shared<SkeletonAnimation>();
					// Every clip file, in the order that assigned the ids the
					// "playing" entries below refer to (see the save side's
					// comment); "path" alone is the pre-"paths" fallback.
					if (sa.find("paths") != sa.end() && !sa["paths"].empty())
						for (auto &pp : sa["paths"]) anim->LoadAnimation(ResolveSceneAssetPath(pp.get<std::string>()));
					else
						anim->LoadAnimation(path);
					if (outAssets) outAssets->skeletonAnimations.push_back(anim);
					SkeletonAnimationInstance* inst = anim->CreateInstance(rc.get());
					if (sa.find("layers") != sa.end())
					{
						for (auto &lj : sa["layers"])
						{
							std::string layerName = lj.value("name", std::string());
							if (layerName.empty()) continue;
							uint32 layerID = inst->CreateLayer(layerName);
							if (lj.find("bones") != lj.end())
								for (auto &bj : lj["bones"]) inst->AddBone(layerID, bj.get<std::string>());
						}
					}
					if (sa.find("playing") != sa.end())
					{
						for (auto &pj : sa["playing"])
						{
							// Most stable key first: guid, then name, then
							// the saved index. A scene written before guids
							// existed has neither of the first two and lands
							// on the index, exactly as it did before.
							const int32 id = anim->ResolveAnimationID(
								HexToBytes(pj.value("guid", std::string())),
								pj.value("name", std::string()),
								(int32)pj.value("id", 0u));
							if (id < 0)
							{
								echo("WARNING: SceneSerializer - scene references an animation clip that is no longer in "
									+ path + " (guid " + pj.value("guid", std::string())
									+ ", name '" + pj.value("name", std::string()) + "'); not playing it");
								continue;
							}
							std::string layer = pj.value("layer", std::string());
							// Play() has no way to seek to an exact mid-playback
							// _currentTime (no setter exists) - restores the
							// same start progress/speed/scale/pause state,
							// not the precise frame it was saved at. Known,
							// minor limitation.
							// -1 (loop forever) as the default, not 1: every
							// looping animation restored as a single pass
							// played once and then froze.
							int32 order = inst->Play((uint32)id, pj.value("startTimeProgress", 0.0f), pj.value("repeat", -1.0f), pj.value("speed", 1.0f), pj.value("scale", 1.0f), layer);
							if (order >= 0)
							{
								if (pj.value("paused", false)) inst->PauseAnimation((uint32)order);
							}
						}
					}
				}
				else echo("WARNING: SceneSerializer - skipping a RenderingComponent's skeleton animation, no recoverable asset path");
			}

			if (j.find("textureAnimation") != j.end())
			{
				const json &ta = j["textureAnimation"];
				if (ta.find("frames") != ta.end() && !ta["frames"].empty())
				{
					std::shared_ptr<TextureAnimation> anim = std::make_shared<TextureAnimation>();
					if (outAssets) outAssets->textureAnimations.push_back(anim);
					for (auto &fj : ta["frames"]) anim->AddFrame(DeserializeTextureRef(fj, "tex", textureCache, outAssets));
					TextureAnimationInstance* tinst = anim->CreateInstance(ta.value("fps", 30.0f));
					if (ta.value("reverse", false)) tinst->Reverse(true);
					if (ta.value("yoyo", false)) tinst->YoYo(true);
					// No seek/SetFrame API exists - restored playback
					// starts from frame 0, not the exact saved
					// currentFrame. Same class of limitation as skeleton
					// animation's currentTime.
					tinst->Play(ta.value("repeat", 1));
					if (ta.value("paused", false)) tinst->Pause();
					rc->SetActiveTextureAnimation(tinst);
				}
			}

			// A 2D character: load the .p3d2d and build it. Everything the
			// character is comes from that file, so a scene that references
			// one it cannot find gets an empty component and a warning rather
			// than a half-built rig posed from whatever was left over.
			if (j.find("character2D") != j.end() && j["character2D"].is_string())
			{
				const std::string rel = j["character2D"].get<std::string>();
				rc->SetCharacter2DPath(rel);
				const std::string abs = ResolveSceneAssetPath(rel);
				Character2DAsset asset;
				std::string err;
				if (abs.empty() || !LoadCharacter2D(abs, asset, &err))
				{
					echo("WARNING: 2D character asset could not be loaded: " + rel + " (" + err + ")");
				}
				else
				{
					// Built through the same call the editor's viewport uses,
					// so what a scene shows and what the character editor
					// shows cannot disagree (see Character2DInstance.h).
					Character2DInstance built;
					// The resolver is kept by the component (a clip's picture
					// swap loads its texture at run time), so it carries this
					// load's root with it: the global one is cleared when the
					// load ends, and a swap then found nothing - the missing-
					// texture checker where a mouth should be.
					const std::string root = g_sceneAssetRoot;
					ApplyCharacter2D(rc.get(), asset,
						[root](const std::string &p) { return ResolveSceneAssetPathIn(root, p); }, built);
					if (outAssets && built.animation)
						outAssets->skeletonAnimations.push_back(built.animation);
					if (built.instance) built.instance->ResetToBindPose();

					// The scene may override which clip the character starts
					// on; otherwise it uses the asset's own default.
					if (j.find("autoPlay2D") != j.end())
					{
						rc->SetAutoPlayClip(j.value("autoPlay2D", std::string()));
						rc->SetAutoPlayLooping(j.value("autoPlay2DLoop", true));
					}
					else if (!asset.defaultClip.empty())
					{
						rc->SetAutoPlayClip(asset.defaultClip);
						rc->SetAutoPlayLooping(asset.defaultClipLoops);
					}
				}
			}

			// Pivot, rebuilt from the normalized value against this
			// geometry's bounds (see the save side for why it is stored
			// normalized rather than as the matrix).
			if (j.find("pivot") != j.end() && j["pivot"].is_array() && j["pivot"].size() == 2)
			// Not for a character: mesh 0's Pivot there is a BONE transform
			// written every frame, not an authored pivot, so storing it would
			// bake one frame of the animation into the scene file.
			if (!isCharacter2D)
			{
				std::vector<RenderingMesh*> &pmeshes = rc->GetMeshes();
				Renderable* prnd = rc->GetRenderable();
				if (!pmeshes.empty() && pmeshes[0] && prnd)
				{
					const Vec3 pmn = prnd->GetBoundingMinValue();
					const Vec3 pmx = prnd->GetBoundingMaxValue();
					const f32 nx = (f32)j["pivot"][0].get<double>();
					const f32 ny = (f32)j["pivot"][1].get<double>();
					Matrix pv;
					pv.Translate(Vec3(-(pmn.x + nx * (pmx.x - pmn.x)),
					                  -(pmn.y + ny * (pmx.y - pmn.y)), 0.f));
					for (size_t pi = 0; pi < pmeshes.size(); pi++)
						if (pmeshes[pi]) pmeshes[pi]->Pivot = pv;
				}
			}
		}
		else if (type == "ParticleSystem")
		{
			ParticleSystemDesc d;
			d.maxParticles = j.value("maxParticles", d.maxParticles);
			if (std::shared_ptr<Texture> t = DeserializeTextureRef(j, "texture", textureCache, outAssets)) d.texture = t;
			d.looping = j.value("looping", d.looping);
			d.emissionRate = j.value("emissionRate", d.emissionRate);
			d.burstCount = j.value("burstCount", d.burstCount);
			// Defaults to false, so a scene saved before this existed
			// keeps the CPU path it was authored against.
			d.minLifetime = j.value("minLifetime", d.minLifetime);
			d.maxLifetime = j.value("maxLifetime", d.maxLifetime);
			if ((j.find("direction") != j.end())) d.direction = Vec3FromJson(j["direction"]);
			d.spreadAngle = j.value("spreadAngle", d.spreadAngle);
			d.minSpeed = j.value("minSpeed", d.minSpeed);
			d.maxSpeed = j.value("maxSpeed", d.maxSpeed);
			if ((j.find("gravity") != j.end())) d.gravity = Vec3FromJson(j["gravity"]);
			d.damping = j.value("damping", d.damping);
			d.collide2D = j.value("collide2D", false);
			d.bounce = j.value("bounce", d.bounce);
			d.collisionMask = j.value("collisionMask", 0xFFFFFFFFu);
			d.startSize = j.value("startSize", d.startSize);
			d.endSize = j.value("endSize", d.endSize);
			d.sizeRandomJitter = j.value("sizeRandomJitter", d.sizeRandomJitter);
			if ((j.find("startColor") != j.end())) d.startColor = Vec4FromJson(j["startColor"]);
			if ((j.find("endColor") != j.end())) d.endColor = Vec4FromJson(j["endColor"]);
			d.fadeInFraction = j.value("fadeInFraction", d.fadeInFraction);
			d.softness = j.value("softness", d.softness);
			d.gpuSimulation = j.value("gpuSimulation", false);
			d.turbulence = j.value("turbulence", d.turbulence);
			d.turbulenceScale = j.value("turbulenceScale", d.turbulenceScale);
			d.collideFloor = j.value("collideFloor", false);
			d.floorHeight = j.value("floorHeight", d.floorHeight);
			d.stretch = j.value("stretch", d.stretch);
			d.fadeOutFraction = j.value("fadeOutFraction", d.fadeOutFraction);
			d.minRotationSpeed = j.value("minRotationSpeed", d.minRotationSpeed);
			d.maxRotationSpeed = j.value("maxRotationSpeed", d.maxRotationSpeed);
			d.blendMode = j.value("blendMode", d.blendMode);
			d.sizeEase = (uchar)j.value("sizeEase", (int)d.sizeEase);
			d.colorEase = (uchar)j.value("colorEase", (int)d.colorEase);
			d.boundingSphereRadius = j.value("boundingSphereRadius", d.boundingSphereRadius);
			std::shared_ptr<ParticleSystem> ps = std::make_shared<ParticleSystem>(d);
			if (j.value("lit", false)) ps->SetLit(true, j.value("forwardScatter", 0.6f));
			go->AddComponent(ps);
		}
		else if (type == "NetworkIdentity")
		{
			std::shared_ptr<NetworkIdentity> ni = std::make_shared<NetworkIdentity>();
			ni->prefab = j.value("prefab", std::string());
			ni->relevance = std::max(0.f, j.value("relevance", 0.f));
			ni->priority = std::max(0.f, j.value("priority", 1.f));
			ni->syncTransform = j.value("syncTransform", true);
			ni->predicted = j.value("predicted", false);
			ni->hitRadius = std::max(0.f, j.value("hitRadius", ni->hitRadius));
			ni->hitHeight = std::max(0.f, j.value("hitHeight", ni->hitHeight));
			go->AddComponent(ni);
		}
		else if (type == "Terrain")
		{
			TerrainComponent::Settings s;
			s.directory = j.value("directory", std::string());
			s.tilesX = j.value("tilesX", s.tilesX);
			s.tilesZ = j.value("tilesZ", s.tilesZ);
			s.tileSize = j.value("tileSize", s.tileSize);
			s.loadRadius = j.value("loadRadius", s.loadRadius);
			s.unloadRadius = j.value("unloadRadius", s.unloadRadius);
			s.viewDistance = j.value("viewDistance", s.viewDistance);
			s.overviewSamples = j.value("overviewSamples", s.overviewSamples);
			s.caveVoxel = j.value("caveVoxel", s.caveVoxel);
			if (j.contains("caveMaterial") && j["caveMaterial"].is_object()) s.caveMaterial = j["caveMaterial"].dump();
			if (j.contains("distantMaterial") && j["distantMaterial"].is_object()) s.distantMaterial = j["distantMaterial"].dump();
			s.tileTemplate = j.contains(kTerrainTemplateKey) ? j[kTerrainTemplateKey].dump() : std::string("{}");
			go->AddComponent(std::make_shared<TerrainComponent>(s, g_sceneAssetRoot, physics, lua));
		}
		else if (type == "Foliage")
		{
			// Grows from the terrain tile on this object, which is written
			// before this component and so already built.
			const Heightfield* tile = NULL;
			const std::vector<std::shared_ptr<IComponent> > &comps = go->GetComponents();
			for (size_t c = 0; c < comps.size() && !tile; c++)
				if (RenderingComponent* rcomp = dynamic_cast<RenderingComponent*>(comps[c].get()))
					tile = dynamic_cast<const Heightfield*>(rcomp->GetRenderable());
			if (!tile || !tile->GetData()) { echo("WARNING: SceneSerializer - a Foliage component needs a terrain tile on the same object"); return; }
			const std::string tilePath = ResolveSceneAssetPath(tile->source.heightmap);

			std::shared_ptr<FoliageComponent> fc = std::make_shared<FoliageComponent>();
			if (j.contains("layers") && j["layers"].is_array())
				for (const auto &lj : j["layers"])
				{
					FoliageComponent::Layer layer;
					layer.spec = FoliageSpecFromJson(lj);
					layer.mesh = DeserializeRenderable(lj.value("mesh", json()), outAssets);
					const uint32 matId = lj.value("material", (uint32)0xFFFFFFFF);
					layer.material = matId < materialsById.size() ? materialsById[matId] : nullptr;
					// A model may leave the material out: its submeshes then keep
					// their own .p3dm materials, as a model object's do.
					const bool modelMesh = dynamic_cast<Model*>(layer.mesh.get()) != NULL;
					if (!layer.mesh || (!layer.material && !modelMesh))
					{
						echo("WARNING: SceneSerializer - skipping foliage layer '" + layer.spec.name + "': "
							+ (!layer.mesh ? std::string("its mesh could not be built") : std::string("it has no material")));
						continue;
					}
					if (layer.spec.lodDistance > 0.f && lj.contains("lodMesh"))
					{
						layer.lodMesh = DeserializeRenderable(lj["lodMesh"], outAssets);
						const uint32 lodId = lj.value("lodMaterial", matId);
						layer.lodMaterial = lodId < materialsById.size() ? materialsById[lodId] : layer.material;
					}

					if (!layer.spec.densityMap.empty()) layer.densityMapPath = ResolveSceneAssetPath(layer.spec.densityMap);
					if (!layer.spec.patchMap.empty()) layer.spec.patchMapPath = ResolveSceneAssetPath(layer.spec.patchMap);
					std::shared_ptr<PreparedFoliageLayer> prepared = AssetBundle::TakeFoliage(FoliageKey(tilePath, lj));
					if (!prepared)
					{
						prepared = std::make_shared<PreparedFoliageLayer>();
						PreparedFoliageLayer::Generate(*tile->GetData(), layer.spec,
							layer.spec.densityMap.empty() ? std::string() : ResolveSceneAssetPath(layer.spec.densityMap), *prepared);
					}

					std::vector<std::shared_ptr<GameObject> > created;
					FoliageComponent::BuildBlocks(go, layer, *prepared, &created);
					if (outAssets) outAssets->gameObjects.insert(outAssets->gameObjects.end(), created.begin(), created.end());
					fc->AddLayer(layer);
				}
			go->AddComponent(fc);
		}
		else if (type == "Animator")
		{
			std::shared_ptr<AnimatorComponent> an = std::make_shared<AnimatorComponent>();
			const std::string path = j.value("controller", std::string());
			if (!path.empty()) an->LoadController(ResolveSceneAssetPath(path));
			go->AddComponent(an);
		}
		else if (type == "CharacterController")
		{
			std::shared_ptr<CharacterController> cc = std::make_shared<CharacterController>(physics);
			cc->SetShape(j.value("radius", cc->GetRadius()), j.value("height", cc->GetHeight()));
			cc->SetStepHeight(j.value("stepHeight", cc->GetStepHeight()));
			cc->SetMaxSlope(j.value("maxSlope", cc->GetMaxSlope()));
			cc->SetGravity(j.value("gravity", cc->GetGravity()));
			go->AddComponent(cc);
		}
		else if (type == "ReflectionProbe")
		{
			std::shared_ptr<ReflectionProbe> rp = std::make_shared<ReflectionProbe>();
			if (j.contains("extents") && j["extents"].is_array() && j["extents"].size() == 3)
				rp->SetExtents(Vec3(j["extents"][0].get<f32>(), j["extents"][1].get<f32>(), j["extents"][2].get<f32>()));
			rp->SetBlend(j.value("blend", rp->GetBlend()));
			go->AddComponent(rp);
		}
		else if (type == "Tween")
		{
			std::shared_ptr<TweenComponent> tw = std::make_shared<TweenComponent>();
			tw->SetProperty(TweenComponent::PropertyFromName(j.value("property", std::string("position"))));
			if (j.contains("to") && j["to"].is_array())
			{
				f32 v[4] = { 0.f, 0.f, 0.f, 0.f };
				for (size_t i = 0; i < 4 && i < j["to"].size(); i++) if (j["to"][i].is_number()) v[i] = j["to"][i].get<f32>();
				tw->SetTo(Vec4(v[0], v[1], v[2], v[3]));
			}
			tw->SetRelative(j.value("relative", tw->GetRelative()));
			tw->SetDuration(j.value("duration", tw->GetDuration())); tw->SetDelay(j.value("delay", tw->GetDelay()));
			tw->SetEase(j.value("ease", tw->GetEase()));
			tw->SetRepeat(j.value("repeat", tw->GetRepeat())); tw->SetYoyo(j.value("yoyo", tw->GetYoyo()));
			tw->SetPlayOnStart(j.value("playOnStart", tw->GetPlayOnStart())); tw->SetRealTime(j.value("realTime", tw->GetRealTime()));
			go->AddComponent(tw);
		}
		else if (type == "NavAgent")
		{
			std::shared_ptr<NavAgentComponent> na = std::make_shared<NavAgentComponent>();
			na->SetMaxSpeed(j.value("speed", na->GetMaxSpeed())); na->SetRadius(j.value("radius", na->GetRadius()));
			na->SetAcceleration(j.value("acceleration", na->GetAcceleration())); na->SetStoppingDistance(j.value("stoppingDistance", na->GetStoppingDistance()));
			na->SetFaceMovement(j.value("faceMovement", na->GetFaceMovement()), j.value("yawOffset", na->GetYawOffset()));
			na->SetTurnSpeed(j.value("turnSpeed", na->GetTurnSpeed()));
			go->AddComponent(na);
		}
		else if (type == "Cloth")
		{
			std::shared_ptr<ClothComponent> cl = std::make_shared<ClothComponent>();
			auto v3 = [](const nlohmann::json &a, const Vec3 &d) { return a.is_array() && a.size() >= 3 ? Vec3(a[0].get<f32>(), a[1].get<f32>(), a[2].get<f32>()) : d; };
			if (j.contains("pins") && j["pins"].is_array())
				for (const auto &pj : j["pins"]) cl->PinSide(pj.value("side", std::string("+y")), pj.value("band", 0.01f));
			cl->SetStretch(j.value("stretch", cl->GetStretch())); cl->SetBend(j.value("bend", cl->GetBend())); cl->SetDensity(j.value("density", cl->GetDensity()));
			cl->SetDamping(j.value("damping", cl->GetDamping())); cl->SetThickness(j.value("thickness", cl->GetThickness()));
			cl->SetFriction(j.value("friction", cl->GetFriction())); cl->SetDrag(j.value("drag", cl->GetDrag()));
			cl->SetSubsteps(j.value("substeps", cl->GetSubsteps())); cl->SetTurbulence(j.value("turbulence", cl->GetTurbulence()));
			if (j.contains("gravity")) cl->SetGravity(v3(j["gravity"], cl->GetGravity()));
			if (j.contains("wind")) cl->SetWind(v3(j["wind"], cl->GetWind()));
			cl->SetGround(j.value("ground", cl->HasGround()), j.value("groundY", cl->GetGroundY()));
			if (j.contains("colliders") && j["colliders"].is_array())
				for (const auto &cj : j["colliders"])
				{
					const std::string sp = cj.value("space", std::string("world"));
					const uint32 space = sp == "object" ? ClothComponent::Owner : (sp == "parent" ? ClothComponent::Parent : ClothComponent::World);
					const Vec3 a = cj.contains("a") ? v3(cj["a"], Vec3()) : Vec3();
					if (cj.contains("b")) cl->AddCapsule(a, v3(cj["b"], a), cj.value("radius", 0.1f), space);
					else cl->AddSphere(a, cj.value("radius", 0.1f), space);
				}
			go->AddComponent(cl);
		}
		else if (type == "IK")
		{
			std::shared_ptr<IKComponent> ik = std::make_shared<IKComponent>();
			ik->SetIterations(j.value("iterations", 10u));

			// The rig comes from the model this object renders, which is
			// resolved by the RenderingComponent - so it is loaded here from
			// the same model path rather than stored again in the scene.
			const std::string modelPath = j.value("rig", std::string());
			if (!modelPath.empty()) ik->LoadRigForModel(ResolveSceneAssetPath(modelPath));

			if (j.contains("constraints") && j["constraints"].is_array())
			{
				for (const auto &cj : j["constraints"])
				{
					IKConstraint con;
					con.ChainName = cj.value("chain", std::string());
					if (con.ChainName.empty()) continue;
					con.Weight = cj.value("weight", 1.f);
					con.Enabled = cj.value("enabled", true);
					con.MatchTargetRotation = cj.value("matchRotation", false);
					con.TargetName = cj.value("target", std::string());
					con.PoleName = cj.value("pole", std::string());
					ik->AddConstraint(con);

					PendingIKTarget pending;
					pending.component = ik.get();
					pending.constraintIndex = ik->GetNumberConstraints() - 1;
					pending.targetName = cj.value("target", std::string());
					pending.poleName = cj.value("pole", std::string());
					if (!pending.targetName.empty() || !pending.poleName.empty())
						g_pendingIKTargets.push_back(pending);
				}
			}
			go->AddComponent(ik);
		}
		else if (type == "AudioSource")
		{
			// The file path is the one field with no sensible default - without
			// it there is nothing to construct, so skip rather than build a
			// permanently-unloaded source.
			const std::string file = ResolveSceneAssetPath(j.value("file", std::string()));
			if (!file.empty())
			{
				// A placed sound goes through the scene's world bus (where its reverb is) unless the
				// scene says not; an unplaced one (music, UI) straight out.
				std::shared_ptr<AudioBus> bus;
				if (j.value("worldBus", j.value("spatialized", true)) && AudioManager::IsActiveSet())
					bus = AudioManager::GetActive()->GetWorldBus();
				auto a = std::make_shared<AudioSource>(file, j.value("stream", false), bus);
				a->SetSpatialization(j.value("spatialized", true));
				a->SetLooping(j.value("looping", false));
				a->SetVolume(j.value("volume", 1.0f));
				a->SetPitch(j.value("pitch", 1.0f));
				a->SetAttenuation(j.value("attenuationModel", (uint32)AttenuationModel::Linear),
					j.value("minDistance", 1.0f), j.value("maxDistance", 100.0f));
				a->SetDirectionalAttenuation(j.value("directionalAttenuation", 1.0f));
				a->SetDopplerFactor(j.value("dopplerFactor", 1.0f));
				a->SetOcclusion(j.value("occlusion", false));
				a->SetPan(j.value("pan", 0.0f));
				if (j.find("coneInnerAngle") != j.end())
					a->SetCone(j.value("coneInnerAngle", 6.283185f), j.value("coneOuterAngle", 6.283185f), j.value("coneOuterGain", 1.0f));
				if (j.find("filterType") != j.end())
					a->SetFilter(j.value("filterType", (uint32)AudioFilterType::None), j.value("filterCutoff", 1000.0f), j.value("filterOrder", 2u));
				if (j.find("eqType") != j.end())
					a->SetEQ(j.value("eqType", (uint32)AudioEQType::None), j.value("eqFrequency", 1000.0f), j.value("eqGain", 0.0f), j.value("eqQ", 1.0f));
				if (j.find("delaySeconds") != j.end())
					a->SetDelay(j.value("delaySeconds", 0.2f), j.value("delayDecay", 0.5f), j.value("delayWet", 1.0f), j.value("delayDry", 1.0f));
				a->EnsureLoaded();
				// Resume playback last, so it starts with its final settings
				// rather than briefly sounding with the constructor defaults.
				if (j.value("playing", false)) a->Play();
				go->AddComponent(a);
			}
		}
				else if (type == "DirectionalLight")
		{
			Vec4 color = (j.find("color") != j.end()) ? Vec4FromJson(j["color"]) : Vec4(1, 1, 1, 1);
			Vec3 direction = (j.find("direction") != j.end()) ? Vec3FromJson(j["direction"]) : Vec3(0, -1, 0);
			auto l = std::make_shared<DirectionalLight>(color, direction);
			l->SetLightIntensity(j.value("intensity", 1.0f));
			if (j.value("sun", false)) { l->SetSun(true); l->SetSunPath(j.value("sunAzimuth", 0.f), j.value("sunTilt", 30.f)); }
			// (sun shafts - DirectionalLight::SetVolumetric: [density, anisotropy, falloff, distance])
			if (j.find("volumetric") != j.end()) l->SetVolumetric(Vec4FromJson(j["volumetric"]), (j.find("volumetricTint") != j.end()) ? Vec4FromJson(j["volumetricTint"]) : Vec4(1, 1, 1, 20));
			// (ray-traced shadows where the device traces rays: true, or how far they reach in metres)
			if (j.find("rayTracedReflections") != j.end())
			{
				const json &r = j["rayTracedReflections"];
				l->SetRayTracedReflections(r.is_boolean() ? r.get<bool>() : (r.is_number() && r.get<f32>() > 0.f), r.is_number() ? r.get<f32>() : 80.f);
			}
			l->SetContactShadows(j.value("contactShadows", 0.f));
			if (j.find("rayTracedShadows") != j.end())
			{
				const json &r = j["rayTracedShadows"];
				const bool on = r.is_boolean() ? r.get<bool>() : (r.is_number() && r.get<f32>() > 0.f);
				l->SetRayTracedShadows(on, r.is_number() ? r.get<f32>() : 150.f, j.value("rayShadowSoftness", 0.0093f));
			}
			if (j.value("castingShadows", false))
			{
				// The fallbacks only reach a scene written by hand or by a tool
				// that sets castingShadows alone - this serializer always
				// writes every key. They match the editor's own defaults: a
				// single 1024 cascade stretched over 100 m is 14 cm texels,
				// which is not a usable shadow.
				Projection proj;
				proj.Perspective(j.value("fov", 70.0f), j.value("aspect", 1.777f), j.value("shadowNear", 0.1f), j.value("shadowFar", 50.0f));
				l->EnableCastShadows(j.value("shadowWidth", 2048u), j.value("shadowHeight", 2048u), proj, j.value("shadowNear", 0.1f), j.value("shadowFar", 50.0f), j.value("cascades", 4u));
				if ((j.find("shadowBiasFactor") != j.end()) || (j.find("shadowBiasUnits") != j.end()))
					l->SetShadowBias(j.value("shadowBiasFactor", 1.0f), j.value("shadowBiasUnits", 1.0f));
				// Absent in scenes saved before these existed - the light keeps
				// its constructor defaults (see ILightComponent).
				if (j.find("shadowSoftness") != j.end()) l->SetShadowSoftness(j.value("shadowSoftness", 1.0f));
				if (j.find("shadowNormalBias") != j.end()) l->SetShadowNormalBias(j.value("shadowNormalBias", 1.5f));
				l->SetShadowPenumbra(j.value("shadowPenumbra", 0.0f));
			}
			go->AddComponent(l);
		}
		else if (type == "PointLight")
		{
			Vec4 color = (j.find("color") != j.end()) ? Vec4FromJson(j["color"]) : Vec4(1, 1, 1, 1);
			auto l = std::make_shared<PointLight>(color, j.value("radius", 1.0f));
			l->SetLightIntensity(j.value("intensity", 1.0f));
			if (j.value("castingShadows", false))
			{
				l->EnableCastShadows(j.value("shadowWidth", 1024u), j.value("shadowHeight", 1024u), j.value("shadowNear", 0.1f));
				// Matches DirectionalLight's identical block above - see the
				// serialize side's comment on why point/spot were missing it.
				if ((j.find("shadowBiasFactor") != j.end()) || (j.find("shadowBiasUnits") != j.end()))
					l->SetShadowBias(j.value("shadowBiasFactor", 1.0f), j.value("shadowBiasUnits", 1.0f));
				// Absent in scenes saved before these existed - the light keeps
				// its constructor defaults (see ILightComponent).
				if (j.find("shadowSoftness") != j.end()) l->SetShadowSoftness(j.value("shadowSoftness", 1.0f));
				if (j.find("shadowNormalBias") != j.end()) l->SetShadowNormalBias(j.value("shadowNormalBias", 1.5f));
				// Point lights only, and the one that actually does anything
				// for them - see PointLight::SetShadowBiasScale(), and note
				// SetShadowBias()'s polygon offset is a no-op here because
				// the cube map is a colour attachment.
				if (j.find("shadowBiasScale") != j.end())
					l->SetShadowBiasScale(j.value("shadowBiasScale", 0.02f));
			}
			ReadVolumetric(j, l.get());
			go->AddComponent(l);
		}
		else if (type == "SpotLight")
		{
			Vec4 color = (j.find("color") != j.end()) ? Vec4FromJson(j["color"]) : Vec4(1, 1, 1, 1);
			Vec3 direction = (j.find("direction") != j.end()) ? Vec3FromJson(j["direction"]) : Vec3(0, -1, 0);
			auto l = std::make_shared<SpotLight>(color, j.value("radius", 1.0f), direction, j.value("outterCone", 45.0f), j.value("innerCone", 30.0f));
			l->SetLightIntensity(j.value("intensity", 1.0f));
			l->SetGroundEven(j.value("groundEven", 0.0f));
			if (j.value("castingShadows", false))
			{
				l->EnableCastShadows(j.value("shadowWidth", 1024u), j.value("shadowHeight", 1024u), j.value("shadowNear", 0.1f));
				// See the identical block on PointLight above.
				if ((j.find("shadowBiasFactor") != j.end()) || (j.find("shadowBiasUnits") != j.end()))
					l->SetShadowBias(j.value("shadowBiasFactor", 1.0f), j.value("shadowBiasUnits", 1.0f));
				// Absent in scenes saved before these existed - the light keeps
				// its constructor defaults (see ILightComponent).
				if (j.find("shadowSoftness") != j.end()) l->SetShadowSoftness(j.value("shadowSoftness", 1.0f));
				if (j.find("shadowNormalBias") != j.end()) l->SetShadowNormalBias(j.value("shadowNormalBias", 1.5f));
			}
			ReadVolumetric(j, l.get());
			go->AddComponent(l);
		}
		else if (type == "Physics")
		{
			std::shared_ptr<IPhysicsComponent> pc;
			if (j.value("shape", std::string()) == "HeightField")
			{
				// The heights are the terrain tile's, already on this object -
				// it is written before the Physics component, so it loads first.
				const Heightfield* hf = NULL;
				const std::vector<std::shared_ptr<IComponent> > &comps = go->GetComponents();
				for (size_t c = 0; c < comps.size() && !hf; c++)
					if (RenderingComponent* rcomp = dynamic_cast<RenderingComponent*>(comps[c].get()))
						hf = dynamic_cast<const Heightfield*>(rcomp->GetRenderable());
				if (!physics) echo("WARNING: SceneSerializer - can't rebuild a height field, LoadScene() was called with physics == NULL");
				else if (!hf || !hf->GetData()) echo("WARNING: SceneSerializer - a HeightField physics component needs a terrain tile on the same object");
				else pc = physics->CreateHeightField(hf->GetData());
			}
			else if (j.value("shape", std::string()) == "TriangleMesh" && j.value("source", std::string()) == "renderable")
			{
				// The triangles are the model's, already on this object.
				RenderingComponent* source = NULL;
				const std::vector<std::shared_ptr<IComponent> > &comps = go->GetComponents();
				for (size_t c = 0; c < comps.size() && !source; c++)
					source = dynamic_cast<RenderingComponent*>(comps[c].get());
				if (!physics) echo("WARNING: SceneSerializer - can't rebuild a mesh collider, LoadScene() was called with physics == NULL");
				else if (!source) echo("WARNING: SceneSerializer - a mesh collider needs a model on the same object");
				else pc = physics->CreateTriangleMesh(source, j.value("mass", 0.0f), j.value("ghost", false));
			}
			else pc = DeserializePhysicsShape(j, physics);
			if (pc) go->AddComponent(pc);
		}
		else if (type == "Vehicle")
		{
			if (!physics) { echo("WARNING: SceneSerializer - skipping a Vehicle, LoadScene() was called with physics == NULL"); return; }
			std::shared_ptr<IPhysicsComponent> chassis = (j.find("chassis") != j.end()) ? DeserializePhysicsShape(j["chassis"], physics) : nullptr;
			if (!chassis) { echo("WARNING: SceneSerializer - skipping a Vehicle, its chassis couldn't be rebuilt"); return; }
			std::shared_ptr<IPhysicsComponent> vc = physics->CreateVehicle(chassis, j.value("ghost", false));
			PhysicsVehicle* v = dynamic_cast<PhysicsVehicle*>(vc.get());
			if (!v) { echo("WARNING: SceneSerializer - CreateVehicle() didn't return a PhysicsVehicle"); return; }
			v->SetMaxProxies(j.value("maxProxies", 1u)); v->SetMaxOverlap(j.value("maxOverlap", 1u));
			v->SetEngineForce(j.value("engineForce", 0.0f)); v->SetBreakingForce(j.value("breakingForce", 0.0f));
			v->SetMaxEngineForce(j.value("maxEngineForce", 1000.0f)); v->SetMaxBreakingForce(j.value("maxBreakingForce", 100.0f));
			v->SetVehicleSteering(j.value("vehicleSteering", 0.0f)); v->SetSteeringIncrement(j.value("steeringIncrement", 0.04f)); v->SetSteeringClamp(j.value("steeringClamp", 0.3f));
			v->SetSuspensionStiffness(j.value("suspensionStiffness", 20.0f)); v->SetSuspensionDamping(j.value("suspensionDamping", 2.3f));
			v->SetSuspensionCompression(j.value("suspensionCompression", 4.4f)); v->SetSuspensionRestLength(j.value("suspensionRestLength", 0.6f));
			v->SetDriveWheels(j.value("driveWheels", (uint32)VehicleDrive::Rear));
			v->SetSuspensionLimits(j.value("suspensionLower", -0.2f), j.value("suspensionUpper", 0.15f));
			if (j.find("centerOfMass") != j.end()) v->SetCenterOfMass(Vec3FromJson(j["centerOfMass"]));
			if ((j.find("wheels") != j.end()))
			{
				for (auto &wj : j["wheels"])
				{
					v->AddWheel(
						(wj.find("direction") != wj.end()) ? Vec3FromJson(wj["direction"]) : Vec3(0, -1, 0),
						(wj.find("axle") != wj.end()) ? Vec3FromJson(wj["axle"]) : Vec3(-1, 0, 0),
						wj.value("radius", 0.5f), wj.value("width", 0.4f), wj.value("friction", 1.0f), wj.value("rollInfluence", 0.1f),
						(wj.find("position") != wj.end()) ? Vec3FromJson(wj["position"]) : Vec3(0, 0, 0),
						wj.value("isFrontWheel", false));
				}
			}
			go->AddComponent(vc);
		}
#ifdef LUA_BINDINGS
		else if (type == "Occluder2D")
		{
			std::shared_ptr<Occluder2D> o = std::make_shared<Occluder2D>(
				(uint32)j.value("shape", (int)Occluder2DShape::Box),
				j.contains("size") ? Vec2FromJson(j["size"]) : Vec2(0.5f, 0.5f));
			o->SetEnabled(j.value("enabled", true));
			go->Add(o);
			return;
		}
				else if (type == "Physics2D")
		{
			std::shared_ptr<Physics2D> ph = std::make_shared<Physics2D>(
				(uint32)j.value("bodyType", (int)Body2DType::Dynamic),
				(uint32)j.value("shape", (int)Shape2DType::Box),
				j.contains("size") ? Vec2FromJson(j["size"]) : Vec2(0.5f, 0.5f));
			ph->SetDensity(j.value("density", 1.f));
			ph->SetFriction(j.value("friction", 0.3f));
			ph->SetRestitution(j.value("restitution", 0.f));
			ph->SetFixedRotation(j.value("fixedRotation", false));
			ph->SetCastsShadow(j.value("castsShadow", true));
			if (j.contains("offset") && j["offset"].is_array() && j["offset"].size() >= 2)
				ph->SetOffset(Vec2FromJson(j["offset"]));
			if (j.contains("polygon") && j["polygon"].is_array())
			{
				std::vector<Vec2> pts;
				for (size_t k = 0; k + 1 < j["polygon"].size(); k += 2)
					pts.push_back(Vec2(j["polygon"][k].get<f32>(), j["polygon"][k + 1].get<f32>()));
				if (ph->GetShapeType() == Shape2DType::Chain)
				{
					if (!ph->SetChain(pts, j.value("chainLoop", false)))
						echo("WARNING: a Physics2D chain in the scene needs 2 or more distinct points; ignored");
				}
				else if (!ph->SetPolygon(pts))
					echo("WARNING: a Physics2D polygon in the scene is not an outline of 3 or more points that does not cross itself; ignored");
			}
			ph->SetSensor(j.value("sensor", false));
			ph->SetOneWay(j.value("oneWay", false));
			ph->SetLayer(j.value("layer", 0u));
			ph->SetMask(j.value("mask", 0xFFFFFFFFu));
			ph->SetGravityScale(j.value("gravityScale", 1.f));
			ph->SetLinearDamping(j.value("linearDamping", 0.f));
			ph->SetAngularDamping(j.value("angularDamping", 0.f));
			ph->SetBullet(j.value("bullet", false));
			go->Add(ph);
			return;
		}
				else if (type == "Joint2D")
		{
			const std::string kind = j.value("joint", std::string("hinge"));
			const uint32 jt = kind == "distance" ? Joint2DType::Distance : (kind == "weld" ? Joint2DType::Weld
				: (kind == "slider" ? Joint2DType::Slider : (kind == "wheel" ? Joint2DType::Wheel
				: (kind == "target" ? Joint2DType::Target : (kind == "ignore" ? Joint2DType::Ignore
				: (kind == "pulley" ? Joint2DType::Pulley : (kind == "gear" ? Joint2DType::Gear : Joint2DType::Hinge)))))));
			std::shared_ptr<Joint2D> jn = std::make_shared<Joint2D>(jt);
			if (j.contains("target") && j["target"].is_array() && j["target"].size() >= 2) jn->SetTarget(Vec2FromJson(j["target"]));
			if (j.contains("groundAnchor") && j["groundAnchor"].is_array() && j["groundAnchor"].size() >= 2
				&& j.contains("connectedGroundAnchor") && j["connectedGroundAnchor"].is_array() && j["connectedGroundAnchor"].size() >= 2)
				jn->SetGroundAnchors(Vec2FromJson(j["groundAnchor"]), Vec2FromJson(j["connectedGroundAnchor"]));
			jn->SetRatio(j.value("ratio", 1.f));
			jn->SetConnected(j.value("connected", std::string()));
			if (j.contains("anchor") && j["anchor"].is_array() && j["anchor"].size() >= 2) jn->SetAnchor(Vec2FromJson(j["anchor"]));
			if (j.contains("connectedAnchor") && j["connectedAnchor"].is_array() && j["connectedAnchor"].size() >= 2)
				jn->SetConnectedAnchor(Vec2FromJson(j["connectedAnchor"]));
			if (j.contains("axis") && j["axis"].is_array() && j["axis"].size() >= 2) jn->SetAxis(Vec2FromJson(j["axis"]));
			jn->SetCollideConnected(j.value("collideConnected", false));
			jn->SetLimits(j.value("limit", false), j.value("lower", 0.f), j.value("upper", 0.f));
			jn->SetMotor(j.value("motor", false), j.value("motorSpeed", 0.f), j.value("maxMotorForce", 100.f));
			jn->SetSpring(j.value("spring", false), j.value("hertz", 4.f), j.value("damping", 0.7f));
			jn->SetLength(j.value("length", 0.f));
			jn->SetBreakForce(j.value("breakForce", 0.f));
			go->Add(jn);
			return;
		}
				else if (type == "TileMap2D")
		{
			const json st = j.value("settings", json::object());
			std::shared_ptr<TileMap2D> m = std::make_shared<TileMap2D>(
				st.contains("tileSize") ? Vec2FromJson(st["tileSize"]) : Vec2(1.f, 1.f));
			m->SetLit(st.value("lit", false));

			// The tileset, and the atlas's pixel size it needs to cut cells
			// with. A map that cannot find either gets an empty tileset and a
			// warning: every cell's UVs then collapse to a point, which is
			// visible, rather than being cut against a guessed sheet size,
			// which is not.
			const std::string tsRel = st.value("tileset", std::string());
			m->SetTileSetPath(tsRel);
			if (!tsRel.empty())
			{
				TileSet2D set;
				std::string err;
				const std::string tsAbs = ResolveSceneAssetPath(tsRel);
				if (tsAbs.empty() || !LoadTileSet2D(tsAbs, set, &err))
					echo("WARNING: tileset could not be loaded: " + tsRel + " (" + err + ")");
				else
				{
					int32 iw = 0, ih = 0;
					const std::string imgAbs = ResolveSceneAssetPath(set.image);
					if (imgAbs.empty() || !TileSet2DReadImageSize(imgAbs, iw, ih))
						echo("WARNING: tileset atlas could not be measured: " + set.image);
					else
						set.SetImageSize(iw, ih);
					m->SetTileSet(set);
					// Resolve the atlas NOW, while g_sceneAssetRoot is still
					// set. The map rebuilds on its first Update(), by which
					// time this load has cleared that root and
					// ResolveSceneAssetPath hands back the raw relative path -
					// which loads as the default white texture, so every cell
					// draws as a blank quad. Must follow SetTileSet, which
					// clears it.
					m->SetResolvedAtlasPath(imgAbs);
				}
			}

			if (j.contains("chunks") && j["chunks"].is_array())
				for (size_t i = 0; i < j["chunks"].size(); i++)
				{
					const json &ch = j["chunks"][i];
					if (!ch.is_object()) continue;
					DecodeTileChunk(m.get(), ch.value("cx", 0), ch.value("cy", 0),
						ch.value("rle", json::array()));
				}

			// Cleared FIRST, unconditionally. Deserialization is also how undo
			// restores a subtree, and that restore can land on the component
			// that already exists - so only ever ADDING overrides means
			// undoing "make these cells passable" left every one of them in
			// place. The absence of the key has to mean "none", not "leave
			// whatever is there".
			m->ClearSolidOverrides();
			if (j.contains("solidOverrides") && j["solidOverrides"].is_array())
			{
				const json &ov = j["solidOverrides"];
				for (size_t i = 0; i + 2 < ov.size(); i += 3)
					m->SetSolidOverride((int32)ov[i].get<int>(),
						(int32)ov[i + 1].get<int>(), (uint8)ov[i + 2].get<int>());
			}

			go->Add(m);
			return;
		}
				else if (type == "Sprite2D")
		{
			std::shared_ptr<Sprite2D> sp = std::make_shared<Sprite2D>();
			const std::string src = j.value("source", std::string());
			sp->SetSourcePath(src);
			if (!src.empty())
			{
				// Resolved NOW, while the scene's asset root is still set -
				// see the tilemap above for what a resolver captured here
				// does a frame later.
				std::string err;
				const std::string abs = ResolveSceneAssetPath(src);
				if (abs.empty() || !sp->LoadSource(abs,
					[](const std::string &p) { return ResolveSceneAssetPath(p); }, &err))
					echo("WARNING: sprite source could not be loaded: " + src + " (" + err + ")");
				sp->SetSourcePath(src);
			}
			// The name wins when the sheet still has it; the index is the
			// fallback for a sheet whose frames were never named apart.
			const std::string fname = j.value("frameName", std::string());
			if (fname.empty() || !sp->SetFrameByName(fname)) sp->SetFrame(j.value("frame", 0));
			sp->SetFlipX(j.value("flipX", false));
			sp->SetFlipY(j.value("flipY", false));
			if (j.contains("color") && j["color"].is_array() && j["color"].size() >= 4)
				sp->SetColor(Vec4FromJson(j["color"]));
			const std::string mode = j.value("drawMode", std::string("simple"));
			sp->SetDrawMode(mode == "sliced" ? SpriteDraw2D::Sliced
				: (mode == "tiled" ? SpriteDraw2D::Tiled : SpriteDraw2D::Simple));
			if (j.contains("size") && j["size"].is_array() && j["size"].size() >= 2)
				sp->SetSize(Vec2FromJson(j["size"]));
			sp->SetPixelsPerUnit(j.value("pixelsPerUnit", 0.f));
			if (j.contains("pivot") && j["pivot"].is_array() && j["pivot"].size() >= 2)
				sp->SetPivot(Vec2FromJson(j["pivot"]));
			sp->SetLighting(j.value("lighting", std::string()) == "3d" ? SpriteLighting2D::Lit3D
				: (j.value("lit", false) ? SpriteLighting2D::Lit2D : SpriteLighting2D::Unlit));
			const std::string blend = j.value("blend", std::string("alpha"));
			sp->SetBlend(blend == "additive" ? SpriteBlend2D::Additive
				: (blend == "premultiplied" ? SpriteBlend2D::Premultiplied : SpriteBlend2D::Alpha));
			{
				// A material of its own, in place of the one made for it.
				const std::string matPath = j.value("material", std::string());
				if (!matPath.empty())
				{
					const std::string abs = ResolveSceneAssetPath(matPath);
					std::shared_ptr<IMaterial> m = abs.empty() ? std::shared_ptr<IMaterial>() : SceneSerializer::LoadMaterialFile(abs, matPath);
					if (m) sp->SetCustomMaterial(m, matPath);
					else echo("WARNING: sprite material could not be loaded: " + matPath);
				}
			}
			sp->SetSortOrder(j.value("sortOrder", 0));
			sp->SetVisible(j.value("visible", true));
			{
				const std::string mi = j.value("maskInteraction", std::string());
				sp->SetMaskName(j.value("mask", std::string()));
				sp->SetMaskInteraction(mi == "inside" ? Sprite2D::MaskInside : (mi == "outside" ? Sprite2D::MaskOutside : Sprite2D::MaskNone));
			}
			sp->SetSpeed(j.value("speed", 1.f));
			sp->SetAutoPlay(j.value("autoPlay", std::string()));
			go->Add(sp);
			return;
		}
				else if (type == "SpriteMask2D")
		{
			std::shared_ptr<SpriteMask2D> mk = std::make_shared<SpriteMask2D>();
			const std::string sh = j.value("shape", std::string("rect"));
			if (j.contains("size") && j["size"].is_array() && j["size"].size() >= 2) mk->SetSize(Vec2FromJson(j["size"]));
			if (j.contains("offset") && j["offset"].is_array() && j["offset"].size() >= 2) mk->SetOffset(Vec2FromJson(j["offset"]));
			mk->SetFeather(j.value("feather", 0.f));
			if (j.contains("polygon") && j["polygon"].is_array())
			{
				std::vector<Vec2> pts;
				for (size_t k = 0; k + 1 < j["polygon"].size(); k += 2)
					pts.push_back(Vec2(j["polygon"][k].get<f32>(), j["polygon"][k + 1].get<f32>()));
				if (!mk->SetPolygon(pts)) echo("WARNING: a sprite mask's polygon is not a convex outline of 3 to 16 points; ignored");
			}
			{
				const std::string img = j.value("image", std::string());
				if (!img.empty())
				{
					const std::string abs = ResolveSceneAssetPath(img);
					if (abs.empty() || !mk->SetImage(abs, img, j.value("alphaThreshold", 127)))
						echo("WARNING: sprite mask image could not be loaded: " + img);
				}
			}
			mk->SetShape(sh == "circle" ? SpriteMaskShape2D::Circle : (sh == "polygon" ? SpriteMaskShape2D::Polygon
				: (sh == "image" ? SpriteMaskShape2D::Image : SpriteMaskShape2D::Rect)));
			mk->SetEnabled(j.value("enabled", true));
			go->Add(mk);
			return;
		}
				else if (type == "Line2D")
		{
			std::shared_ptr<Line2D> ln = std::make_shared<Line2D>();
			if (j.contains("points") && j["points"].is_array())
			{
				std::vector<Vec2> pts;
				for (size_t k = 0; k + 1 < j["points"].size(); k += 2)
					pts.push_back(Vec2(j["points"][k].get<f32>(), j["points"][k + 1].get<f32>()));
				ln->SetPoints(pts);
			}
			ln->SetClosed(j.value("closed", false));
			if (j.contains("width") && j["width"].is_array() && j["width"].size() >= 2)
				ln->SetWidth(j["width"][0].get<f32>(), j["width"][1].get<f32>());
			ln->SetColors(j.contains("colorStart") && j["colorStart"].is_array() && j["colorStart"].size() >= 4 ? Vec4FromJson(j["colorStart"]) : Vec4(1.f, 1.f, 1.f, 1.f),
				j.contains("colorEnd") && j["colorEnd"].is_array() && j["colorEnd"].size() >= 4 ? Vec4FromJson(j["colorEnd"]) : Vec4(1.f, 1.f, 1.f, 1.f));
			ln->SetAdditive(j.value("additive", false));
			ln->SetSortOrder(j.value("sortOrder", 0));
			{
				const std::string tex = j.value("texture", std::string());
				if (!tex.empty())
				{
					const std::string abs = ResolveSceneAssetPath(tex);
					if (abs.empty()) echo("WARNING: line texture could not be found: " + tex);
					else ln->SetTexture(abs, tex);
				}
				ln->SetTextureRepeat(j.value("textureRepeat", 0.f));
				ln->SetTextureNearest(j.value("textureNearest", false));
			}
			ln->SetTrailLifetime(j.value("lifetime", 0.5f));
			ln->SetTrailMinDistance(j.value("minDistance", 0.1f));
			ln->SetTrail(j.value("trail", false));
			go->Add(ln);
			return;
		}
				else if (type == "SpriteBatch2D")
		{
			std::shared_ptr<SpriteBatch2D> b = std::make_shared<SpriteBatch2D>();
			b->SetEnabled(j.value("enabled", true));
			b->SetBatchLit(j.value("lit", true));
			b->SetLightCellSize(j.value("lightCell", 8.f));
			go->Add(b);
			return;
		}
				else if (type == "Layer2D")
		{
			std::shared_ptr<Layer2D> l = std::make_shared<Layer2D>(
				j.contains("parallax") ? Vec2FromJson(j["parallax"]) : Vec2(1.f, 1.f));
			l->SetVisible(j.value("visible", true));
			// Absent means false: a scene saved before this drives its
			// layers from its own script, and must not get a second hand on
			// the same transform.
			l->SetAutomatic(j.value("automatic", false));
			go->Add(l);
			return;
		}
				else if (type == "UICanvas")
		{
			std::shared_ptr<UICanvas> c = std::make_shared<UICanvas>(
				j.value("referenceWidth", 1920.0f), j.value("referenceHeight", 1080.0f));
			c->SetScaleMode(UIScaleModeFromName(j.value("scaleMode", std::string("MatchWidth"))));
			c->SetSortOrder(j.value("sortOrder", 0));
			go->Add(std::static_pointer_cast<IComponent>(c));
		}
		else if (type == "UIRect")
		{
			std::shared_ptr<UIRect> r = std::make_shared<UIRect>();
			if (j.find("anchorMin") != j.end() && j.find("anchorMax") != j.end())
				r->SetAnchors(Vec2FromJson(j["anchorMin"]), Vec2FromJson(j["anchorMax"]));
			if (j.find("offsetMin") != j.end() && j.find("offsetMax") != j.end())
				r->SetOffsets(Vec2FromJson(j["offsetMin"]), Vec2FromJson(j["offsetMax"]));
			if (j.find("pivot") != j.end()) r->SetPivot(Vec2FromJson(j["pivot"]));
			r->SetVisible(j.value("visible", true));
			r->SetClipChildren(j.value("clip", false));
			r->SetStyleRef(j.value("styleRef", std::string()));
			if (j.find("styleOverrides") != j.end() && j["styleOverrides"].is_array())
			{
				std::vector<std::string> ov;
				for (auto &k : j["styleOverrides"]) if (k.is_string()) ov.push_back(k.get<std::string>());
				r->SetStyleOverrides(ov);
			}
			go->Add(std::static_pointer_cast<IComponent>(r));
		}
		else if (type == "UIImage")
		{
			Vec4 tint = (j.find("tint") != j.end()) ? Vec4FromJson(j["tint"]) : Vec4(1, 1, 1, 1);
			std::shared_ptr<UIImage> img = std::make_shared<UIImage>(tint);
			if (std::shared_ptr<Texture> t = DeserializeTextureRef(j, "texture", textureCache, outAssets))
				img->SetTexture(t);
			if (j.find("border") != j.end()) img->SetBorder(Vec4FromJson(j["border"]));
			img->SetCover(j.value("cover", false));
			if (j.find("radialFill") != j.end() && j["radialFill"].is_object())
			{
				const json &f = j["radialFill"];
				img->SetRadialFill(f.value("amount", 1.f), f.value("origin", 90.f), f.value("sweep", 360.f), f.value("clockwise", true));
			}
			go->Add(std::static_pointer_cast<IComponent>(img));
		}
		else if (type == "Extrusion2D")
		{
			std::shared_ptr<Extrusion2D> ex = std::make_shared<Extrusion2D>();
			std::vector<Vec2> pts;
			if (j.contains("points") && j["points"].is_array())
				for (size_t k = 0; k + 1 < j["points"].size(); k += 2)
					pts.push_back(Vec2(j["points"][k].get<f32>(), j["points"][k + 1].get<f32>()));
			ex->SetPoints(pts);
			ex->SetClosed(j.value("closed", false));
			ex->SetSmooth(j.value("smooth", 6u));
			ex->SetDepth(j.value("depth", 4.f));
			ex->SetFloor(j.value("floor", -3.f));
			ex->SetTile(j.value("tile", 3.f));
			const std::string skin = j.value("skin", std::string()), face = j.value("face", std::string());
			if (!skin.empty()) ex->SetSkinTexture(ResolveSceneAssetPath(skin), skin);
			if (!face.empty()) ex->SetFaceTexture(ResolveSceneAssetPath(face), face);
			ex->SetColors(j.contains("skinColor") ? Vec4FromJson(j["skinColor"]) : ex->GetSkinColor(),
				j.contains("faceColor") ? Vec4FromJson(j["faceColor"]) : ex->GetFaceColor());
			ex->SetCollider(j.value("collider", true));
			ex->SetSkinAcross(j.value("skinAcross", false));
			go->Add(std::static_pointer_cast<IComponent>(ex));
			// (its body, if it has one, was loaded with the points it had when saved: this makes
			// the two agree again, whichever was listed first)
			ex->Apply();
		}
		else if (type == "Text2D")
		{
			const std::string authored = j.value("font", std::string());
			const std::string fontPath = ResolveSceneAssetPath(authored);
			if (fontPath.empty()) { echo("WARNING: SceneSerializer - skipping a Text2D with no font path"); return; }
			const f32 fontSize = j.value("fontSize", 64.0f);
			const bool wantSDF = j.value("fontSDF", true);
			char key[64];
			snprintf(key, sizeof(key), "|%g|%d", fontSize, wantSDF ? 1 : 0);
			std::shared_ptr<Font> font;
			std::map<std::string, std::shared_ptr<Font>>::iterator it = fontCache.find(fontPath + key);
			if (it != fontCache.end()) font = it->second;
			else { font = std::make_shared<Font>(fontPath, fontSize, wantSDF); fontCache[fontPath + key] = font; }
			Vec4 color = (j.find("color") != j.end()) ? Vec4FromJson(j["color"]) : Vec4(1, 1, 1, 1);
			std::shared_ptr<Text2D> t = std::make_shared<Text2D>(font, j.value("text", std::string()), j.value("size", 1.0f), color);
			t->SetFontPath(authored);
			if (j.contains("anchor") && j["anchor"].is_array() && j["anchor"].size() >= 2) t->SetAnchor(Vec2FromJson(j["anchor"]));
			go->Add(std::static_pointer_cast<IComponent>(t));
		}
		else if (type == "UIText")
		{
			const std::string fontPath = ResolveSceneAssetPath(j.value("font", std::string()));
			const f32 fontSize = j.value("fontSize", 32.0f);
			if (fontPath.empty())
			{
				echo("WARNING: SceneSerializer - skipping a UIText with no font path");
				return;
			}
			// Pooled by (path, size) - see fontCache's comment at the load
			// entry points.
			// The bake mode is part of the identity: two labels asking for
			// the same file at the same size, one crisp and one not, need
			// two atlases.
			const bool wantSDF = j.value("fontSDF", false);
			char key[64];
			snprintf(key, sizeof(key), "|%g|%d", fontSize, wantSDF ? 1 : 0);
			const std::string cacheKey = fontPath + key;
			std::shared_ptr<Font> font;
			std::map<std::string, std::shared_ptr<Font>>::iterator it = fontCache.find(cacheKey);
			if (it != fontCache.end()) font = it->second;
			else
			{
				font = std::make_shared<Font>(fontPath, fontSize, wantSDF);
				fontCache[cacheKey] = font;
			}

			// Text's constructor bakes the string's glyphs into the atlas
			// itself, so nothing extra is needed here.
			const std::string text = j.value("text", std::string());
			Vec4 color = (j.find("color") != j.end()) ? Vec4FromJson(j["color"]) : Vec4(1, 1, 1, 1);
			std::shared_ptr<UIText> t = std::make_shared<UIText>(font, text, j.value("size", 32.0f), color);
			t->SetAlignment(UIAlignFromName(j.value("align", std::string("Left"))),
				UIVerticalAlignFromName(j.value("verticalAlign", std::string("Top"))));
			t->SetWordWrap(j.value("wrap", false));
			go->Add(std::static_pointer_cast<IComponent>(t));
		}
		else if (type == "UIButton")
		{
			std::shared_ptr<UIButton> b = std::make_shared<UIButton>();
			b->SetInteractable(j.value("interactable", true));
			b->SetTransition(j.value("transition", 0.12f));
			b->SetOnClick(j.value("onClick", std::string()));
			UIStatesFromJson(b.get(), j);
			go->Add(std::static_pointer_cast<IComponent>(b));
		}
		else if (type == "UIToggle")
		{
			std::shared_ptr<UIToggle> t = std::make_shared<UIToggle>();
			t->SetInteractable(j.value("interactable", true));
			t->SetTransition(j.value("transition", 0.12f));
			t->SetOnClick(j.value("onClick", std::string()));
			t->SetOnChange(j.value("onChange", std::string()));
			t->SetCheckElement(j.value("check", std::string("Check")));
			t->SetGroup(j.value("group", std::string()));
			UIStatesFromJson(t.get(), j);
			// After the group, or a group of toggles saved with one on
			// would clear itself as each of the others loaded.
			t->SetValue(j.value("value", false));
			go->Add(std::static_pointer_cast<IComponent>(t));
		}
		else if (type == "UISlider")
		{
			std::shared_ptr<UISlider> s = std::make_shared<UISlider>();
			s->SetInteractable(j.value("interactable", true));
			s->SetRange(j.value("min", 0.f), j.value("max", 1.f));
			s->SetStep(j.value("step", 0.f));
			s->SetVertical(j.value("vertical", false));
			s->SetOnChange(j.value("onChange", std::string()));
			s->SetFillElement(j.value("fill", std::string("Fill")));
			s->SetHandleElement(j.value("handle", std::string("Handle")));
			// Last: the range and the step both clamp it.
			s->SetValue(j.value("value", 0.f));
			go->Add(std::static_pointer_cast<IComponent>(s));
		}
		else if (type == "UIInput")
		{
			std::shared_ptr<UIInput> in = std::make_shared<UIInput>();
			in->SetInteractable(j.value("interactable", true));
			in->SetPlaceholder(j.value("placeholder", std::string()));
			in->SetMaxLength(j.value("maxLength", (uint32)0));
			in->SetPassword(j.value("password", false));
			const std::string mask = j.value("maskChar", std::string("*"));
			in->SetMaskChar(mask.empty() ? '*' : mask[0]);
			in->SetReadOnly(j.value("readOnly", false));
			in->SetFilter(j.value("filter", std::string()));
			in->SetBlinkRate(j.value("blinkRate", 0.5f));
			in->SetOnChange(j.value("onChange", std::string()));
			in->SetOnSubmit(j.value("onSubmit", std::string()));
			in->SetTextElement(j.value("textElement", std::string("Text")));
			in->SetPlaceholderElement(j.value("placeholderElement", std::string("Placeholder")));
			in->SetCaretElement(j.value("caretElement", std::string("Caret")));
			// Last: the maximum length and the filter both apply to it.
			in->SetText(j.value("text", std::string()));
			go->Add(std::static_pointer_cast<IComponent>(in));
		}
		else if (type == "UIList")
		{
			std::shared_ptr<UIList> l = std::make_shared<UIList>();
			l->SetInteractable(j.value("interactable", true));
			l->SetItemHeight(j.value("itemHeight", 24.f));
			l->SetRowPrefix(j.value("rowPrefix", std::string("Row")));
			l->SetLabelElement(j.value("labelElement", std::string("Label")));
			l->SetHighlightElement(j.value("highlightElement", std::string("Highlight")));
			l->SetOnChange(j.value("onChange", std::string()));
			l->SetOnSubmit(j.value("onSubmit", std::string()));
			if (j.find("items") != j.end() && j["items"].is_array())
			{
				std::vector<std::string> items;
				for (auto &k : j["items"]) if (k.is_string()) items.push_back(k.get<std::string>());
				l->SetItems(items);
			}
			// After the items: a selection is an index into them.
			l->SetSelected(j.value("selected", -1));
			go->Add(std::static_pointer_cast<IComponent>(l));
		}
		else if (type == "UIDropdown")
		{
			std::shared_ptr<UIDropdown> d = std::make_shared<UIDropdown>();
			d->SetInteractable(j.value("interactable", true));
			d->SetPlaceholder(j.value("placeholder", std::string()));
			d->SetPopupElement(j.value("popupElement", std::string("Popup")));
			d->SetLabelElement(j.value("labelElement", std::string("Label")));
			d->SetOnChange(j.value("onChange", std::string()));
			if (j.find("options") != j.end() && j["options"].is_array())
			{
				std::vector<std::string> options;
				for (auto &k : j["options"]) if (k.is_string()) options.push_back(k.get<std::string>());
				d->SetOptions(options);
			}
			d->SetSelected(j.value("selected", -1));
			go->Add(std::static_pointer_cast<IComponent>(d));
		}
		else if (type == "UIMenu")
		{
			go->Add(std::static_pointer_cast<IComponent>(std::make_shared<UIMenu>()));
		}
		else if (type == "UIMenuItem")
		{
			std::shared_ptr<UIMenuItem> m = std::make_shared<UIMenuItem>();
			m->SetInteractable(j.value("interactable", true));
			m->SetTransition(j.value("transition", 0.12f));
			m->SetOnClick(j.value("onClick", std::string()));
			m->SetSubmenu(j.value("submenu", std::string()));
			UIStatesFromJson(m.get(), j);
			go->Add(std::static_pointer_cast<IComponent>(m));
		}
		else if (type == "UIPopup")
		{
			std::shared_ptr<UIPopup> p = std::make_shared<UIPopup>();
			p->SetModal(j.value("modal", true));
			p->SetCloseOnEscape(j.value("closeOnEscape", true));
			p->SetCloseOnOutside(j.value("closeOnOutside", true));
			p->SetDialogElement(j.value("dialogElement", std::string("Dialog")));
			p->SetOnClose(j.value("onClose", std::string()));
			p->SetOpen(j.value("open", false));
			go->Add(std::static_pointer_cast<IComponent>(p));
		}
		else if (type == "LuaComponent")
		{
			std::string scriptFile = ResolveSceneAssetPath(j.value("scriptFile", std::string()));
			if (!scriptFile.empty() && lua)
			{
				// Always load a fresh chunk (do not use require_file).
				// DemoLauncher does not open sol::lib::package, so touching
				// package.loaded would convert nil→sol::table and abort.
				// load_file also picks up script edits without a process restart.
				sol::object result = sol::lua_nil;
				{
					sol::load_result chunk = lua->load_file(scriptFile);
					if (chunk.valid())
					{
						sol::protected_function_result loaded = chunk();
						if (loaded.valid())
							result = loaded;
						else
						{
							sol::error err = loaded;
							echo(std::string("WARNING: SceneSerializer - Lua load error in ") + scriptFile + ": " + err.what());
						}
					}
					else
					{
						sol::error err = chunk;
						echo(std::string("WARNING: SceneSerializer - couldn't read ") + scriptFile + ": " + err.what());
					}
				}
				if (result.valid() && result.get_type() == sol::type::table)
				{
					sol::table cls = result;
					sol::table instance;
					bool ok = false;
					sol::function deserializeFn = cls["deserialize"];
					if (deserializeFn.valid())
					{
						sol::table dataTable = (j.find("data") != j.end())
							? JsonToLuaTable(*lua, j["data"])
							: lua->create_table();
						sol::protected_function_result instResult = deserializeFn(dataTable);
						if (instResult.valid() && instResult.get_type() == sol::type::table)
						{
							instance = instResult.get<sol::table>();
							ok = true;
						}
						else
							echo("WARNING: SceneSerializer - LuaComponent deserialize() did not return a table");
					}
					if (!ok)
					{
						sol::function newFn = cls["new"];
						if (newFn.valid())
						{
							sol::protected_function_result instResult = newFn(cls);
							if (instResult.valid() && instResult.get_type() == sol::type::table)
							{
								instance = instResult.get<sol::table>();
								ok = true;
							}
						}
					}
					if (ok)
					{
						auto comp = std::make_shared<LuaComponent>();
						comp->scriptFile = scriptFile;
						comp->data = instance;
						// What the script offers to be set, and what the scene set of it.
						{
							std::vector<ScriptProperty> declared;
							ReadScriptProperties(cls, declared, scriptFile);
							comp->DeclareProperties(declared);
							if (j.contains("properties")) TakeScriptPropertiesJson(*comp, j["properties"]);
							comp->ApplyProperties();
						}
						WireLuaComponentLifecycle(comp.get());
						go->AddComponent(comp);
					}
					else
					{
						echo("WARNING: SceneSerializer - couldn't instantiate LuaComponent from " + scriptFile);
						go->AddComponent(std::make_shared<LuaComponent>());
					}
				}
				else
				{
					echo("WARNING: SceneSerializer - couldn't load LuaComponent's scriptFile: " + scriptFile + ", adding as existence-only");
					go->AddComponent(std::make_shared<LuaComponent>());
				}
			}
			else
			{
				// Existence only, no behavior - either an ad-hoc
				// component (no scriptFile was ever saved) or LoadScene()
				// was called with lua == NULL.
				go->AddComponent(std::make_shared<LuaComponent>());
			}
		}
#endif
	}

	static std::shared_ptr<GameObject> DeserializeGameObject(const json &j, const std::vector<std::shared_ptr<IMaterial>> &materialsById, std::map<std::string, std::shared_ptr<Texture>> &textureCache, std::map<std::string, std::shared_ptr<Font>> &fontCache, IPhysics* physics, sol::state* lua, LoadedSceneAssets* outAssets)
	{
		// LUA_GameObject when lua != NULL, not plain GameObject - IComponent::
		// GetOwner() (used by WireLuaComponentLifecycle to pass a script its
		// own owner) returns a GameObject*, and GameObject is polymorphic, so
		// sol2's RTTI-based automatic type resolution needs the *actual*
		// object to be an instance of a registered usertype
		// (LUA_GameObject, see PyrosBindings.h/.cpp - plain GameObject
		// itself is never registered) - a real GameObject instance passed
		// into Lua this way fails every method call on it ("attempt to
		// index a sol.p3d::GameObject * value"), found via a real crash,
		// not assumed. LUA_GameObject's default constructor is otherwise
		// fully behavior-compatible (same fields; its Init/Update/Destroy
		// overrides only add no-op-when-unset on_init/on_update/on_destroy
		// hooks on top of the base class's own).
#ifdef LUA_BINDINGS
		std::shared_ptr<GameObject> go = lua
			? std::static_pointer_cast<GameObject>(std::make_shared<LUA_GameObject>(j.value("static", false)))
			: std::make_shared<GameObject>(j.value("static", false));
#else
		std::shared_ptr<GameObject> go = std::make_shared<GameObject>(j.value("static", false));
#endif
		if (outAssets) outAssets->gameObjects.push_back(go);
		go->SetName(j.value("name", std::string()));
		if ((j.find("position") != j.end())) go->SetPosition(Vec3FromJson(j["position"]));
		if ((j.find("rotation") != j.end())) go->SetRotation(Vec3FromJson(j["rotation"]));
		if ((j.find("scale") != j.end())) go->SetScale(Vec3FromJson(j["scale"]));
		if ((j.find("tags") != j.end())) for (auto &t : j["tags"]) go->AddTag(t.get<std::string>());

		if ((j.find("components") != j.end())) for (auto &cj : j["components"]) DeserializeComponent(go.get(), cj, materialsById, textureCache, fontCache, physics, lua, outAssets);

		if ((j.find("children") != j.end()))
			for (auto &cj : j["children"])
			{
				std::shared_ptr<GameObject> child = DeserializeGameObject(cj, materialsById, textureCache, fontCache, physics, lua, outAssets);
				go->Add(child);
			}

		return go;
	}


	// ***************************** prefetch *****************************

	static bool LooksLikeImagePath(const std::string &v)
	{
		const size_t dot = v.find_last_of('.');
		if (dot == std::string::npos || v.size() - dot > 5) return false;
		std::string ext = v.substr(dot + 1);
		for (size_t i = 0; i < ext.size(); i++) ext[i] = (char)tolower((unsigned char)ext[i]);
		return ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "tga" || ext == "bmp"
			|| ext == "psd" || ext == "gif" || ext == "hdr" || ext == "pic";
	}

	static void CollectPrefetchPaths(const json &j, std::set<std::string> &models, std::set<std::string> &images)
	{
		if (j.is_object())
		{
			if (j.value("kind", std::string()) == "model" && j.contains("path") && j["path"].is_string())
				models.insert(j["path"].get<std::string>());
			for (json::const_iterator it = j.begin(); it != j.end(); ++it)
			{
				if (it.value().is_string())
				{
					// Heightmaps and density maps are data, not textures - read
					// by PrepareHeightfields; decoding them as RGBA8 is waste.
					if (it.key() == "heightmap" || it.key() == "densityMap") continue;
					const std::string &v = it.value().get_ref<const std::string&>();
					if (LooksLikeImagePath(v)) images.insert(v);
				}
				// A terrain's tile template names files per tile ("{tile}"):
				// nothing to fetch until a tile is made from it.
				else if (it.key() == kTerrainTemplateKey) continue;
				else CollectPrefetchPaths(it.value(), models, images);
			}
		}
		else if (j.is_array())
			for (json::const_iterator it = j.begin(); it != j.end(); ++it)
				CollectPrefetchPaths(*it, models, images);
	}

	// Parses every model and decodes every image the scene names into
	// bundle, spread over the job system. The load itself stays single-
	// threaded and unchanged: inside the bundle's Use it just finds its
	// bytes already decoded. Uploads remain on this thread, where the
	// device lives.
	//
	// Paths are resolved against assetRoot up front, never through
	// g_sceneAssetRoot, so a loader thread can do this for a streamed cell
	// while the main thread loads something else. Anything that does not
	// exist on disk is skipped (by Fill) so a missing file is reported once,
	// by the load that needs it.
	// Objects carrying both a terrain tile and a Foliage component: the
	// foliage grows from that tile's heights.
	static void CollectFoliage(const json &j, std::vector<std::pair<const json*, const json*> > &out)
	{
		if (j.is_object())
		{
			if (j.contains("components") && j["components"].is_array())
			{
				const json* tile = NULL;
				const json* foliage = NULL;
				for (const auto &c : j["components"])
				{
					if (!c.is_object()) continue;
					if (c.value("type", std::string()) == "Foliage") foliage = &c;
					else if (c.contains("renderable") && c["renderable"].is_object()
						&& c["renderable"].value("kind", std::string()) == "heightfield") tile = &c["renderable"];
				}
				if (tile && foliage) out.push_back(std::make_pair(tile, foliage));
			}
			for (json::const_iterator it = j.begin(); it != j.end(); ++it)
				if (it.key() != kTerrainTemplateKey) CollectFoliage(it.value(), out);
		}
		else if (j.is_array())
			for (json::const_iterator it = j.begin(); it != j.end(); ++it) CollectFoliage(*it, out);
	}

	static void CollectHeightfields(const json &j, std::vector<const json*> &out)
	{
		if (j.is_object())
		{
			if (j.value("kind", std::string()) == "heightfield") { out.push_back(&j); return; }
			for (json::const_iterator it = j.begin(); it != j.end(); ++it)
				if (it.key() != kTerrainTemplateKey) CollectHeightfields(it.value(), out);
		}
		else if (j.is_array())
			for (json::const_iterator it = j.begin(); it != j.end(); ++it) CollectHeightfields(*it, out);
	}

	// Decodes every terrain tile the JSON names and builds all its levels,
	// on the job system when parallel - a 257x257 tile is a few
	// milliseconds of vertex work per level, none of which needs the device.
	static void PrepareHeightfields(const json &root, const std::string &assetRoot, AssetBundle &bundle, const bool parallel)
	{
		std::vector<const json*> found;
		CollectHeightfields(root, found);
		if (found.empty()) return;
		std::vector<HeightfieldSpec> specs;
		for (size_t i = 0; i < found.size(); i++) specs.push_back(ReadHeightfieldSpec(*found[i], assetRoot));
		std::vector<std::shared_ptr<PreparedHeightfield> > prepared(specs.size());
		const std::function<void(uint32, uint32)> build = [&](uint32 begin, uint32 end) {
			for (uint32 i = begin; i < end; i++)
			{
				std::shared_ptr<PreparedHeightfield> p = std::make_shared<PreparedHeightfield>();
				if (PreparedHeightfield::Prepare(specs[i].path, specs[i].size, specs[i].heightScale, specs[i].heightOffset,
						specs[i].skirt, specs[i].levels, *p, specs[i].holes))
					prepared[i] = p;
			}
		};
		if (parallel) JobSystem::Instance().ParallelFor((uint32)specs.size(), 1, build);
		else build(0, (uint32)specs.size());
		for (size_t i = 0; i < specs.size(); i++)
			if (prepared[i]) bundle.AddHeightfield(specs[i].Key(), prepared[i]);

		// Foliage grows from the heights just decoded - found by tile path.
		std::vector<std::pair<const json*, const json*> > foliage;
		CollectFoliage(root, foliage);
		for (size_t f = 0; f < foliage.size(); f++)
		{
			const HeightfieldSpec tileSpec = ReadHeightfieldSpec(*foliage[f].first, assetRoot);
			std::shared_ptr<const HeightfieldData> ground;
			for (size_t i = 0; i < specs.size() && !ground; i++)
				if (prepared[i] && specs[i].Key() == tileSpec.Key()) ground = prepared[i]->data;
			if (!ground || !foliage[f].second->contains("layers") || !(*foliage[f].second)["layers"].is_array()) continue;
			for (const auto &lj : (*foliage[f].second)["layers"])
			{
				FoliageLayerSpec ls = FoliageSpecFromJson(lj);
				if (!ls.patchMap.empty()) ls.patchMapPath = ResolveSceneAssetPathIn(assetRoot, ls.patchMap);
				std::shared_ptr<PreparedFoliageLayer> layer = std::make_shared<PreparedFoliageLayer>();
				PreparedFoliageLayer::Generate(*ground, ls,
					ls.densityMap.empty() ? std::string() : ResolveSceneAssetPathIn(assetRoot, ls.densityMap), *layer);
				bundle.AddFoliage(FoliageKey(tileSpec.path, lj), layer);
			}
		}
	}

	// The material keys GetOrLoadTexture loads shared - see BuildMaterialBody.
	static const char* const kSharedMaterialMaps[] = { "colorMap", "specularMap", "normalMap",
		"displacementMap", "envMap", "refractMap", "metallicRoughnessMap", "emissionMap" };

	// sharedTexturesOut, when given, receives every path that will load
	// through Texture::LoadShared: material maps and model textures.
	static void PrefetchSceneAssets(const json &root, const std::string &assetRoot, AssetBundle &bundle, const bool parallel,
		std::vector<std::string>* sharedTexturesOut = NULL)
	{
		std::set<std::string> modelRefs, imageRefs;
		CollectPrefetchPaths(root, modelRefs, imageRefs);
		std::vector<std::string> models, images;
		for (std::set<std::string>::const_iterator it = modelRefs.begin(); it != modelRefs.end(); ++it)
			models.push_back(ResolveSceneAssetPathIn(assetRoot, *it));
		for (std::set<std::string>::const_iterator it = imageRefs.begin(); it != imageRefs.end(); ++it)
			images.push_back(ResolveSceneAssetPathIn(assetRoot, *it));
		bundle.Fill(models, images, parallel, sharedTexturesOut);
		PrepareHeightfields(root, assetRoot, bundle, parallel);
		// A clamped material's maps are queued as "clamp|<path>" - a
		// different LoadShared entry from the wrapping one.
		if (sharedTexturesOut && root.contains("materials") && root["materials"].is_array())
			for (const auto &m : root["materials"])
				for (size_t k = 0; k < sizeof(kSharedMaterialMaps) / sizeof(kSharedMaterialMaps[0]); k++)
					if (m.is_object() && m.contains(kSharedMaterialMaps[k]) && m[kSharedMaterialMaps[k]].is_string())
						sharedTexturesOut->push_back((m.value("clampMaps", false) ? "clamp|" : "")
							+ ResolveSceneAssetPathIn(assetRoot, m[kSharedMaterialMaps[k]].get<std::string>()));
		// A custom material's samplers load shared too (a terrain tile's
		// splat map and layers): uploaded a step at a time like the rest,
		// or every cell's splat map went up inside its material build.
		if (sharedTexturesOut && root.contains("materials") && root["materials"].is_array())
			for (const auto &m : root["materials"])
				if (m.is_object() && m.contains("samplers") && m["samplers"].is_array())
					for (const auto &smp : m["samplers"])
						if (smp.is_object() && smp.contains("texture") && smp["texture"].is_string())
							sharedTexturesOut->push_back((smp.value("clampMaps", false) ? "clamp|" : "")
								+ ResolveSceneAssetPathIn(assetRoot, smp["texture"].get<std::string>()));
	}

	bool SceneSerializer::LoadScene(SceneGraph* scene, const std::string &filePath, IPhysics* physics, sol::state* lua, LoadedSceneAssets* outAssets, SceneMeta* outMeta)
	{
		std::ifstream in(filePath.c_str());
		if (!in.is_open())
		{
			echo("ERROR: SceneSerializer::LoadScene - couldn't open file: " + filePath);
			return false;
		}
		std::stringstream buffer;
		buffer << in.rdbuf();
		in.close();
		return LoadSceneFromText(scene, buffer.str(), filePath, physics, lua, outAssets, outMeta);
	}

	bool SceneSerializer::LoadSceneFromText(SceneGraph* scene, const std::string &jsonText, const std::string &scenePathForAssetRoot,
		IPhysics* physics, sol::state* lua, LoadedSceneAssets* outAssets, SceneMeta* outMeta)
	{
		const std::string &filePath = scenePathForAssetRoot;
		LoadStats::Reset();
		const std::chrono::steady_clock::time_point loadStart = std::chrono::steady_clock::now();
		json root;
		try
		{
			root = json::parse(jsonText);
		}
		catch (const std::exception&)
		{
			echo("ERROR: SceneSerializer::LoadScene - invalid JSON in file: " + filePath);
			return false;
		}

		// Parsed as JSON, but that does not make it a scene. Every lookup
		// below assumes an object - root.value("version", ...) on a JSON
		// array throws type_error.306 straight out of this function, which
		// contradicts the bool return and terminated the caller. Any .json
		// reaches this: a file browser filtered to *.json will happily
		// offer compile_commands.json, which is a top-level array.
		if (!root.is_object())
		{
			echo("ERROR: SceneSerializer::LoadScene - not a scene file (expected a JSON object): " + filePath);
			return false;
		}

		// Remap asset paths. Editor scenes live under <project>/scenes/ and
		// store project-relative paths (assets/models/...). Prefer the project
		// root inferred from the scene file. DemoLauncher sets ASSETS_PATH to
		// the assets/ folder itself and paths are relative to that — only use
		// it when we cannot infer a project root (otherwise we join
		// .../assets/ + assets/models/... → assets/assets/... and the model
		// fails to open, leaving a corrupt empty Model that crashes on select).
		g_sceneAssetRoot.clear();
		g_sceneAssetRoot = InferAssetRootFromScenePath(filePath);
#ifdef LUA_BINDINGS
		if (g_sceneAssetRoot.empty() && lua)
		{
			sol::object assets = (*lua)["ASSETS_PATH"];
			if (assets.valid() && assets.get_type() == sol::type::string)
				g_sceneAssetRoot = assets.as<std::string>();
		}
#endif
		if (g_sceneAssetRoot.empty())
		{
			const std::string marker = "examples/assets/";
			const size_t pos = filePath.find(marker);
			if (pos != std::string::npos)
				g_sceneAssetRoot = filePath.substr(0, pos + marker.size());
		}

		int sceneVersion = 0;
		if (root.contains("version") && root["version"].is_number())
			sceneVersion = (int)root["version"].get<double>();
		if (sceneVersion != 1)
			echo("WARNING: SceneSerializer::LoadScene - unexpected scene file version, attempting to load anyway");

		if (outMeta)
		{
			outMeta->mainScript.clear();
			outMeta->mainScriptProperties.clear();
			if (root.contains("mainScriptProperties") && root["mainScriptProperties"].is_object()) outMeta->mainScriptProperties = root["mainScriptProperties"].dump();
			if (root.contains("mainScript") && root["mainScript"].is_string())
			{
				const std::string raw = root["mainScript"].get<std::string>();
				if (!raw.empty())
					outMeta->mainScript = ResolveSceneAssetPath(raw);
			}
			// Left at SceneMeta's own default (matching IRenderer's
			// constructor default) when the file predates this field.
			outMeta->twoD = (root.contains("twoD") && root["twoD"].is_boolean())
				? root["twoD"].get<bool>() : false;

			outMeta->world = SceneMeta::World();
			if (root.contains("world") && root["world"].is_object())
			{
				const json &wj = root["world"];
				SceneMeta::World &w = outMeta->world;
				w.enabled = true;
				// A cell must have some size, and the unload ring must sit
				// outside the load ring or cells would flicker in and out.
				w.cellSize = std::max(1.f, (f32)wj.value("cellSize", (double)w.cellSize));
				w.loadRadius = std::max(0.f, (f32)wj.value("loadRadius", (double)w.loadRadius));
				w.unloadRadius = std::max(w.loadRadius, (f32)wj.value("unloadRadius", (double)w.unloadRadius));
				w.cellsDir = wj.value("cellsDir", std::string());
				if (wj.contains("cells") && wj["cells"].is_array())
					for (const auto &c : wj["cells"])
						if (c.is_array() && c.size() >= 2 && c[0].is_number_integer() && c[1].is_number_integer())
							w.cells.push_back(std::make_pair(c[0].get<int32>(), c[1].get<int32>()));
				w.farRadius = std::max(0.f, (f32)wj.value("farRadius", 0.0));
				if (wj.contains("farCells") && wj["farCells"].is_array())
					for (const auto &c : wj["farCells"])
						if (c.is_array() && c.size() >= 2 && c[0].is_number_integer() && c[1].is_number_integer())
							w.farCells.push_back(std::make_pair(c[0].get<int32>(), c[1].get<int32>()));
			}

			// Present means enabled. A scene written before this has no
			// "view2D" and keeps being framed by whatever camera object its
			// sidecar names, exactly as it was.
			outMeta->view2D = SceneMeta::View2D();
			if (root.contains("view2D") && root["view2D"].is_object())
			{
				const json &vj = root["view2D"];
				SceneMeta::View2D v;
				v.enabled = true;
				if (vj.contains("center") && vj["center"].is_array() && vj["center"].size() >= 2)
					v.center = Vec2(vj["center"][0].get<f32>(), vj["center"][1].get<f32>());
				v.halfHeight = (f32)vj.value("halfHeight", 5.0);
				v.follow = vj.value("follow", std::string());
				v.followLag = (f32)vj.value("followLag", 0.0);
				v.followX = vj.value("followX", true);
				v.followY = vj.value("followY", true);
				if (vj.contains("followOffset") && vj["followOffset"].is_array() && vj["followOffset"].size() >= 2)
					v.followOffset = Vec2(vj["followOffset"][0].get<f32>(), vj["followOffset"][1].get<f32>());
				if (vj.contains("clampMin") && vj.contains("clampMax")
					&& vj["clampMin"].is_array() && vj["clampMin"].size() >= 2
					&& vj["clampMax"].is_array() && vj["clampMax"].size() >= 2)
				{
					v.clamp = true;
					v.clampMin = Vec2(vj["clampMin"][0].get<f32>(), vj["clampMin"][1].get<f32>());
					v.clampMax = Vec2(vj["clampMax"][0].get<f32>(), vj["clampMax"][1].get<f32>());
				}
				if (vj.contains("deadZone") && vj["deadZone"].is_array() && vj["deadZone"].size() >= 2)
					v.deadZone = Vec2(vj["deadZone"][0].get<f32>(), vj["deadZone"][1].get<f32>());
				if (vj.contains("lookAhead") && vj["lookAhead"].is_array() && vj["lookAhead"].size() >= 2)
					v.lookAhead = Vec2(vj["lookAhead"][0].get<f32>(), vj["lookAhead"][1].get<f32>());
				v.lookAheadLag = (f32)vj.value("lookAheadLag", 0.35);
				v.pixelSnap = (f32)vj.value("pixelSnap", 0.0);
				v.autoParallax = vj.value("autoParallax", false);
				outMeta->view2D = v;
			}
			outMeta->gravity2D = Vec2(0.f, -10.f);
			if (root.contains("gravity2D") && root["gravity2D"].is_array() && root["gravity2D"].size() >= 2)
				outMeta->gravity2D = Vec2(root["gravity2D"][0].get<f32>(), root["gravity2D"][1].get<f32>());
						if (root.contains("ambientLight") && root["ambientLight"].is_array() && root["ambientLight"].size() >= 3)
			{
				const auto &al = root["ambientLight"];
				outMeta->ambientLight = Vec4(al[0].get<f32>(), al[1].get<f32>(), al[2].get<f32>(), al[0].get<f32>());
			if (root.contains("ambientIntensity") && root["ambientIntensity"].is_number())
				outMeta->ambientIntensity = root["ambientIntensity"].get<f32>();
			if (root.contains("navigation") && root["navigation"].is_object())
			{
				const json &nj = root["navigation"];
				NavMeshSettings &ns = outMeta->navSettings;
				outMeta->navigation = true;
				ns.agentRadius = nj.value("agentRadius", ns.agentRadius); ns.agentHeight = nj.value("agentHeight", ns.agentHeight);
				ns.agentMaxClimb = nj.value("agentMaxClimb", ns.agentMaxClimb); ns.agentMaxSlope = nj.value("agentMaxSlope", ns.agentMaxSlope);
				ns.cellSize = nj.value("cellSize", ns.cellSize); ns.cellHeight = nj.value("cellHeight", ns.cellHeight);
				ns.tileSize = nj.value("tileSize", ns.tileSize); ns.regionMinSize = nj.value("regionMinSize", ns.regionMinSize);
				outMeta->navBaked = nj.value("baked", std::string());
				outMeta->navLinks.clear();
				if (nj.contains("links") && nj["links"].is_array())
					for (const auto &lj : nj["links"])
					{
						NavLink l;
						if (lj.contains("a") && lj["a"].is_array() && lj["a"].size() >= 3) l.a = Vec3(lj["a"][0].get<f32>(), lj["a"][1].get<f32>(), lj["a"][2].get<f32>());
						if (lj.contains("b") && lj["b"].is_array() && lj["b"].size() >= 3) l.b = Vec3(lj["b"][0].get<f32>(), lj["b"][1].get<f32>(), lj["b"][2].get<f32>());
						l.radius = lj.value("radius", 0.5f); l.bidirectional = lj.value("bidirectional", false);
						outMeta->navLinks.push_back(l);
					}
			}
			if (root.contains("audio") && root["audio"].is_object() && root["audio"].contains("reverb") && root["audio"]["reverb"].is_object())
			{
				const json &rv = root["audio"]["reverb"];
				outMeta->reverb = true;
				outMeta->reverbRoom = rv.value("room", 0.45f); outMeta->reverbDamping = rv.value("damping", 0.35f);
				outMeta->reverbWet = rv.value("wet", 0.22f); outMeta->reverbPreDelay = rv.value("preDelay", 9.f); outMeta->reverbEarly = rv.value("early", 0.8f);
			}
			if (root.contains("terrainShadows") && root["terrainShadows"].is_object())
			{
				const json &ts = root["terrainShadows"];
				outMeta->terrainShadowsBaked = ts.value("baked", false);
				outMeta->terrainShadowsResolution = ts.value("resolution", 512u);
				outMeta->terrainShadowsReach = ts.value("reach", 800.f);
			}
			if (root.contains("background") && root["background"].is_array() && root["background"].size() >= 3)
			{
				const auto &bg = root["background"];
				outMeta->background = Vec4(bg[0].get<f32>(), bg[1].get<f32>(), bg[2].get<f32>(), 1.f);
			}
			if (root.contains("ambientMode") && root["ambientMode"].is_number())
				outMeta->ambientMode = root["ambientMode"].get<uint32>();
			if (root.contains("postEffects") && root["postEffects"].is_array())
			{
				outMeta->postEffects.clear();
				for (const auto &j : root["postEffects"])
				{
					if (!j.is_object()) continue;
					SceneMeta::PostEffectEntry e;
					if (j.contains("effect") && j["effect"].is_string()) e.effect = j["effect"].get<std::string>();
					if (j.contains("asset") && j["asset"].is_string())   e.asset = j["asset"].get<std::string>();
					if (j.contains("enabled") && j["enabled"].is_boolean()) e.enabled = j["enabled"].get<bool>();
					// An entry naming neither is not an effect - drop it here
					// rather than making every consumer check.
					if (e.effect.empty() && e.asset.empty()) continue;
					if (j.contains("params") && j["params"].is_object())
					{
						for (auto it = j["params"].begin(); it != j["params"].end(); ++it)
						{
							std::vector<f32> v;
							if (it.value().is_array())
								for (const auto &n : it.value()) { if (n.is_number()) v.push_back(n.get<f32>()); }
							else if (it.value().is_number())
								v.push_back(it.value().get<f32>());
							if (!v.empty()) e.params[it.key()] = v;
						}
					}
					outMeta->postEffects.push_back(e);
				}
			}
			auto readBand = [&root](const char* key, Vec4 &out) {
				if (root.contains(key) && root[key].is_array() && root[key].size() >= 3)
					out = Vec4(root[key][0].get<f32>(), root[key][1].get<f32>(), root[key][2].get<f32>(), 1.f);
			};
			readBand("ambientSky", outMeta->ambientSky);
			if (root.contains("ambientProbes") && root["ambientProbes"].is_object())
			{
				const auto &pg = root["ambientProbes"];
				if (pg.contains("origin") && pg.contains("spacing") && pg.contains("counts")
					&& pg.contains("coefficients") && pg["counts"].is_array() && pg["counts"].size() == 3)
				{
					const Vec3 o(pg["origin"][0].get<f32>(), pg["origin"][1].get<f32>(), pg["origin"][2].get<f32>());
					const Vec3 sp(pg["spacing"][0].get<f32>(), pg["spacing"][1].get<f32>(), pg["spacing"][2].get<f32>());
					const uint32 nx = pg["counts"][0].get<uint32>();
					const uint32 ny = pg["counts"][1].get<uint32>();
					const uint32 nz = pg["counts"][2].get<uint32>();
					// Allocate() validates the dimensions, and the size
					// check below validates the payload against them -
					// between them a truncated or hand-edited grid is
					// rejected rather than read past its end.
					if (outMeta->ambientProbes.Allocate(o, sp, nx, ny, nz))
					{
						const auto &co = pg["coefficients"];
						const size_t expected = (size_t)nx * ny * nz * SphericalHarmonicsL2::kCoefficientCount * 3;
						if (co.is_array() && co.size() == expected)
						{
							size_t k = 0;
							for (size_t p = 0; p < outMeta->ambientProbes.probes.size(); p++)
								for (uint32 c = 0; c < SphericalHarmonicsL2::kCoefficientCount; c++)
								{
									outMeta->ambientProbes.probes[p].coefficients[c] =
										Vec3(co[k].get<f32>(), co[k+1].get<f32>(), co[k+2].get<f32>());
									k += 3;
								}
						}
						else
						{
							echo("SceneSerializer: ambientProbes coefficient count does not match its grid - discarding the probe grid.");
							outMeta->ambientProbes.Clear();
						}
					}
				}
			}
			if (root.contains("ddgi") && root["ddgi"].is_object())
			{
				const auto &gi = root["ddgi"];
				if (gi.contains("counts") && gi["counts"].is_array() && gi["counts"].size() == 3)
					for (uint32 i = 0; i < 3; i++)
						// Two is the minimum a trilinear gather can
						// interpolate between; DDGIVolume::Allocate
						// refuses less, and a scene file is not a
						// trusted source.
						outMeta->ddgiCounts[i] = std::max(2u, gi["counts"][i].get<uint32>());
				outMeta->ddgiRaysPerProbe = std::max(1u, gi.value("rays", outMeta->ddgiRaysPerProbe));
				outMeta->ddgiPasses = std::max(1u, gi.value("passes", outMeta->ddgiPasses));
				if (gi.contains("sky") && gi["sky"].is_array() && gi["sky"].size() >= 3)
					outMeta->ddgiSky = Vec4(gi["sky"][0].get<f32>(), gi["sky"][1].get<f32>(),
											gi["sky"][2].get<f32>(), 1.f);
				// Clamped rather than trusted: above 1 the multi-bounce
				// series diverges and the scene brightens without
				// bound - see DDGIVolume::SetMultiBounce.
				outMeta->ddgiMultiBounce = std::min(1.f, std::max(0.f,
					gi.value("multiBounce", outMeta->ddgiMultiBounce)));
				outMeta->ddgiDynamic = gi.value("dynamic", outMeta->ddgiDynamic);
				outMeta->ddgiProbeBudget = gi.value("probeBudget", outMeta->ddgiProbeBudget);
				outMeta->ddgiHysteresis = std::min(0.999f, std::max(0.f,
					gi.value("hysteresis", outMeta->ddgiHysteresis)));
				if (gi.contains("min") && gi.contains("max") && gi["min"].is_array() && gi["max"].is_array() && gi["min"].size() == 3 && gi["max"].size() == 3)
				{
					outMeta->ddgiHasBounds = true;
					outMeta->ddgiMin = Vec3(gi["min"][0].get<f32>(), gi["min"][1].get<f32>(), gi["min"][2].get<f32>());
					outMeta->ddgiMax = Vec3(gi["max"][0].get<f32>(), gi["max"][1].get<f32>(), gi["max"][2].get<f32>());
				}
			}
			if (root.contains("ambientSH") && root["ambientSH"].is_array() && root["ambientSH"].size() == 9)
			{
				for (uint32 i = 0; i < 9; i++)
				{
					const auto &c = root["ambientSH"][i];
					if (c.is_array() && c.size() == 3)
						outMeta->ambientSH[i] = Vec4(c[0].get<f32>(), c[1].get<f32>(), c[2].get<f32>(), 0.f);
				}
			}
			readBand("ambientEquator", outMeta->ambientEquator);
			readBand("ambientGround", outMeta->ambientGround);
			if (root.contains("environment") && root["environment"].is_object())
			{
				outMeta->environment = root["environment"].value("path", std::string());
				outMeta->environmentYaw = root["environment"].value("yaw", 0.f);
			}
			}
		}

		// Everything the scene names, decoded up front on every core. The
		// bundle frees whatever the load below does not claim (a path only a
		// script uses, a skinned model's second copy).
		AssetBundle bundle;
		PrefetchSceneAssets(root, g_sceneAssetRoot, bundle, true);
		AssetBundle::Use useBundle(bundle);

		std::map<std::string, std::shared_ptr<Texture>> textureCache;
		// Fonts are pooled by (path, size) for the length of one load. A
		// glyph atlas is a megabyte of texture (Font.h's MAP_SIZE), so a
		// menu with twenty labels sharing one font must not build twenty
		// of them - which is exactly what the older Text path does, one
		// raw `new Font` per Text.
		std::map<std::string, std::shared_ptr<Font>> fontCache;
		std::vector<std::shared_ptr<IMaterial>> materialsById;
		// (g_loadingGI: for this load, and reset at its end - see its comment)
		struct GILoad { GILoad(bool on) { g_loadingGI = on; } ~GILoad() { g_loadingGI = false; } } giLoad(
			root.contains("ambientMode") && root["ambientMode"].is_number() && root["ambientMode"].get<uint32>() == 3);
		if ((root.find("materials") != root.end()))
			for (auto &mj : root["materials"])
			{
				std::shared_ptr<IMaterial> mat = BuildMaterial(mj, textureCache, outAssets);
				materialsById.push_back(mat);
				if (mat && outAssets) outAssets->materials.push_back(mat);
			}


		const size_t rootCount = root.contains("roots") && root["roots"].is_array() ? root["roots"].size() : 0;
		size_t rootsRead = 0;
		if ((root.find("roots") != root.end()))
			for (auto &rj : root["roots"])
			{
				// (how far through: for a loading screen - nothing when nobody shows one)
				LoadProgress::Report((float)(rootsRead++) / (float)(rootCount ? rootCount : 1));
				// A root may carry "instances": [[x,y,z], ...], in which case it
				// is a *template* and one GameObject is built per entry, with
				// that entry as its position and everything else (components,
				// material, rotation, scale, children) shared. Purely a file-size
				// measure for scenes made of many identical objects: SimplePhysics
				// is 1000 identical 5x5x5 physics cubes at random positions, and
				// writing each one out in full made that scene 48,140 lines of
				// JSON. Each instance still goes through the ordinary
				// DeserializeGameObject() path, so it lands in LoadedSceneAssets
				// and UnloadScene() frees it exactly like any other object -
				// nothing here is a special case after load.
				//
				// Load-side only: SaveScene() has no idea which objects came from
				// a template, so re-saving such a scene writes every instance out
				// in full. That is fine for authored content (which is loaded, not
				// round-tripped) but worth knowing before saving over one.
				if (rj.find("instances") != rj.end() && rj["instances"].is_array())
				{
					json tmpl = rj;
					tmpl.erase("instances");
					for (auto &inst : rj["instances"])
					{
						if (inst.is_array() && inst.size() >= 3) tmpl["position"] = inst;
						scene->Add(DeserializeGameObject(tmpl, materialsById, textureCache, fontCache, physics, lua, outAssets));
					}
					continue;
				}
				scene->Add(DeserializeGameObject(rj, materialsById, textureCache, fontCache, physics, lua, outAssets));
			}

		// Every object exists now, so IK targets can finally be bound.
		ResolvePendingIKTargets(scene);

		// The navigation mesh the editor baked, onto the scene (scripts: getNavMesh(scene)).
		if (root.contains("navigation") && root["navigation"].is_object())
		{
			const std::string baked = root["navigation"].value("baked", std::string());
			if (!baked.empty())
			{
				std::shared_ptr<NavMesh> nm = std::make_shared<NavMesh>();
				if (nm->Load(ResolveSceneAssetPath(baked))) scene->SetNavMesh(nm);
				else echo("WARNING: the navigation mesh " + baked + " did not load - bake it again (Scene > Navigation)");
			}
		}

		g_sceneAssetRoot.clear();
		if (LoadStats::TraceEnabled())
			LoadStats::Print(filePath.c_str(), std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - loadStart).count());
		return true;
	}

	// Shared by DeserializeSubtree and InstantiatePrepared: one subtree
	// object ({"root": ..., "materials": [...]}) into GameObjects. The
	// caller sets g_sceneAssetRoot.
	static std::shared_ptr<GameObject> DeserializeSubtreeJson(const json &subtree, IPhysics* physics, sol::state* lua, LoadedSceneAssets* outAssets)
	{
		std::map<std::string, std::shared_ptr<Texture>> textureCache;
		// Fonts are pooled by (path, size) for the length of one load. A
		// glyph atlas is a megabyte of texture (Font.h's MAP_SIZE), so a
		// menu with twenty labels sharing one font must not build twenty
		// of them - which is exactly what the older Text path does, one
		// raw `new Font` per Text.
		std::map<std::string, std::shared_ptr<Font>> fontCache;
		std::vector<std::shared_ptr<IMaterial>> materialsById;
		if (subtree.find("materials") != subtree.end())
		{
			LoadStats::Scope t(LoadStats::MaterialBuild);
			for (auto &mj : subtree["materials"])
			{
				std::shared_ptr<IMaterial> mat = BuildMaterial(mj, textureCache, outAssets);
				materialsById.push_back(mat);
				if (mat && outAssets) outAssets->materials.push_back(mat);
			}
		}

		LoadStats::Scope t(LoadStats::ObjectBuild);
		return DeserializeGameObject(subtree["root"], materialsById, textureCache, fontCache, physics, lua, outAssets);
	}

	std::shared_ptr<GameObject> SceneSerializer::DeserializeSubtree(const std::string &subtreeJson, const std::string &scenePathForAssetRoot,
		IPhysics* physics, sol::state* lua, LoadedSceneAssets* outAssets)
	{
		json subtree;
		try
		{
			subtree = json::parse(subtreeJson);
		}
		catch (const std::exception&)
		{
			echo("ERROR: SceneSerializer::DeserializeSubtree - invalid JSON");
			return nullptr;
		}
		if (!subtree.is_object() || subtree.find("root") == subtree.end())
		{
			echo("ERROR: SceneSerializer::DeserializeSubtree - missing 'root'");
			return nullptr;
		}

		g_sceneAssetRoot = InferAssetRootFromScenePath(scenePathForAssetRoot);
		const size_t pendingBefore = g_pendingIKTargets.size();
		std::shared_ptr<GameObject> result = DeserializeSubtreeJson(subtree, physics, lua, outAssets);
		g_sceneAssetRoot.clear();
		// A subtree is not in any scene yet, so its IK targets cannot be
		// resolved here - the components find them by name once registered
		// (IKConstraint::TargetName). Left in the list, these entries would
		// point at components the next full load could find already freed.
		g_pendingIKTargets.resize(pendingBefore);
		return result;
	}

	struct SceneSerializer::PreparedSubtree
	{
		json subtree;
		std::string assetRoot;
		std::string path;
		AssetBundle bundle;
		// Textures the subtree loads through Texture::LoadShared, uploaded
		// one per UploadNextPrepared() call; `uploaded` keeps each alive in
		// that weak cache until the instantiate that wants it.
		std::vector<std::string> uploadQueue;
		std::vector<std::shared_ptr<Texture> > uploaded;
	};

	static SceneSerializer::SubtreeFileFilter &SubtreeFilter()
	{
		static SceneSerializer::SubtreeFileFilter filter;
		return filter;
	}

	void SceneSerializer::SetSubtreeFileFilter(const SubtreeFileFilter &filter)
	{
		SubtreeFilter() = filter;
	}

	std::shared_ptr<SceneSerializer::PreparedSubtree> SceneSerializer::PrepareSubtreeFile(const std::string &subtreePath, const std::string &scenePathForAssetRoot)
	{
		std::string text;
		{
			LoadStats::Scope t(LoadStats::FileRead);
			std::ifstream in(subtreePath.c_str(), std::ios::binary);
			if (!in.is_open())
			{
				echo("ERROR: SceneSerializer::PrepareSubtreeFile - couldn't open " + subtreePath);
				return nullptr;
			}
			std::stringstream buffer;
			buffer << in.rdbuf();
			text = buffer.str();
		}
		if (SubtreeFilter()) SubtreeFilter()(text, scenePathForAssetRoot);
		std::shared_ptr<PreparedSubtree> p = std::make_shared<PreparedSubtree>();
		try
		{
			p->subtree = json::parse(text);
		}
		catch (const std::exception&)
		{
			echo("ERROR: SceneSerializer::PrepareSubtreeFile - invalid JSON in " + subtreePath);
			return nullptr;
		}
		if (!p->subtree.is_object() || p->subtree.find("root") == p->subtree.end())
		{
			echo("ERROR: SceneSerializer::PrepareSubtreeFile - missing 'root' in " + subtreePath);
			return nullptr;
		}
		p->path = subtreePath;
		p->assetRoot = InferAssetRootFromScenePath(scenePathForAssetRoot);
		PrefetchSceneAssets(p->subtree, p->assetRoot, p->bundle, false, &p->uploadQueue);
		std::sort(p->uploadQueue.begin(), p->uploadQueue.end());
		p->uploadQueue.erase(std::unique(p->uploadQueue.begin(), p->uploadQueue.end()), p->uploadQueue.end());
		return p;
	}

	std::shared_ptr<SceneSerializer::PreparedSubtree> SceneSerializer::PrepareSubtreeText(const std::string &subtreeJson,
		const std::string &assetRoot, const std::string &label)
	{
		std::shared_ptr<PreparedSubtree> p = std::make_shared<PreparedSubtree>();
		try
		{
			p->subtree = json::parse(subtreeJson);
		}
		catch (const std::exception&)
		{
			echo("ERROR: SceneSerializer::PrepareSubtreeText - invalid JSON for " + label);
			return nullptr;
		}
		if (!p->subtree.is_object() || p->subtree.find("root") == p->subtree.end())
		{
			echo("ERROR: SceneSerializer::PrepareSubtreeText - missing 'root' in " + label);
			return nullptr;
		}
		p->path = label;
		p->assetRoot = assetRoot;
		PrefetchSceneAssets(p->subtree, p->assetRoot, p->bundle, false, &p->uploadQueue);
		std::sort(p->uploadQueue.begin(), p->uploadQueue.end());
		p->uploadQueue.erase(std::unique(p->uploadQueue.begin(), p->uploadQueue.end()), p->uploadQueue.end());
		return p;
	}

	std::shared_ptr<IMaterial> SceneSerializer::BuildMaterialFromText(const std::string &materialJson, const std::string &assetRoot)
	{
		json j;
		try { j = json::parse(materialJson); }
		catch (const std::exception&) { echo("ERROR: SceneSerializer::BuildMaterialFromText - invalid JSON"); return nullptr; }
		const std::string previousRoot = g_sceneAssetRoot;
		g_sceneAssetRoot = assetRoot;
		std::map<std::string, std::shared_ptr<Texture>> textureCache;
		std::shared_ptr<IMaterial> mat = BuildMaterial(j, textureCache, NULL);
		g_sceneAssetRoot = previousRoot;
		return mat;
	}

	std::shared_ptr<IMaterial> SceneSerializer::LoadMaterialFile(const std::string &resolvedPath, const std::string &authoredPath)
	{
		static std::map<std::string, std::weak_ptr<IMaterial> > cache;
		std::map<std::string, std::weak_ptr<IMaterial> >::iterator it = cache.find(resolvedPath);
		if (it != cache.end())
		{
			if (std::shared_ptr<IMaterial> hit = it->second.lock()) return hit;
			cache.erase(it);
		}
		std::ifstream in(resolvedPath.c_str(), std::ios::in | std::ios::binary);
		if (!in) { echo("ERROR: could not open material " + resolvedPath); return nullptr; }
		std::stringstream ss;
		ss << in.rdbuf();

		// The root its textures are found under: the part of the resolved
		// path the authored one does not account for, or - for a path given
		// some other way - whatever is in front of its "assets" folder.
		std::string root;
		if (!authoredPath.empty() && resolvedPath.size() > authoredPath.size()
			&& resolvedPath.compare(resolvedPath.size() - authoredPath.size(), authoredPath.size(), authoredPath) == 0)
			root = resolvedPath.substr(0, resolvedPath.size() - authoredPath.size());
		else
		{
			const size_t at = resolvedPath.rfind("/assets/");
			root = at != std::string::npos ? resolvedPath.substr(0, at + 1) : g_sceneAssetRoot;
		}
		while (root.size() > 1 && (root[root.size() - 1] == '/' || root[root.size() - 1] == '\\')) root.erase(root.size() - 1);

		std::shared_ptr<IMaterial> mat = BuildMaterialFromText(ss.str(), root);
		if (!mat) { echo("ERROR: could not build material " + resolvedPath); return nullptr; }
		mat->SetAssetPath(resolvedPath);
		cache[resolvedPath] = mat;
		return mat;
	}

	bool SceneSerializer::UploadNextPrepared(PreparedSubtree &prepared)
	{
		AssetBundle::Use use(prepared.bundle);
		while (!prepared.uploadQueue.empty())
		{
			std::string path = prepared.uploadQueue.back();
			prepared.uploadQueue.pop_back();
			const bool clamp = path.compare(0, 6, "clamp|") == 0;
			if (clamp) path = path.substr(6);
			// Already up (another cell, the scene): nothing to spend.
			if (path.empty() || path[0] == '*' || Texture::IsSharedLoaded(path, clamp)) continue;
			Texture::CompressedLoads compressMaps;       // (a cell's material maps)
			if (std::shared_ptr<Texture> t = Texture::LoadShared(path, TextureType::Texture, true, clamp))
				prepared.uploaded.push_back(t);
			return true;
		}
		return false;
	}

	std::shared_ptr<GameObject> SceneSerializer::InstantiatePrepared(PreparedSubtree &prepared, IPhysics* physics, sol::state* lua, LoadedSceneAssets* outAssets)
	{
		AssetBundle::Use use(prepared.bundle);
		const std::string previousRoot = g_sceneAssetRoot;
		g_sceneAssetRoot = prepared.assetRoot;
		const size_t pendingBefore = g_pendingIKTargets.size();
		std::shared_ptr<GameObject> result = DeserializeSubtreeJson(prepared.subtree, physics, lua, outAssets);
		g_sceneAssetRoot = previousRoot;
		// (see DeserializeSubtree: the components resolve these by name)
		g_pendingIKTargets.resize(pendingBefore);
		return result;
	}

	size_t SceneSerializer::PreparedByteSize(const PreparedSubtree &prepared)
	{
		return prepared.bundle.ByteSize();
	}

	void SceneSerializer::UnloadScene(SceneGraph* scene, LoadedSceneAssets &assets)
	{
		for (const std::shared_ptr<GameObject> &go : assets.gameObjects)
		{
			// Remove() is a safe no-op (logs, doesn't crash) for a
			// GameObject that was never actually registered with
			// `scene` - true of every recursively-created child here
			// (only top-level roots are ever Scene->Add()'d, see
			// LoadedSceneAssets' comment), so it's simplest and correct
			// to call it unconditionally rather than track root-vs-child
			// separately.
			scene->Remove(go);
		}
		// Drop GameObject/IComponent shared_ptrs first so components release
		// their shared refs to materials/textures/renderables/animations;
		// then clear those vectors (no delete - shared_ptr owns them).
		assets.gameObjects.clear();
		assets.skeletonAnimations.clear();
		assets.textureAnimations.clear();
		assets.materials.clear();
		assets.textures.clear();
		assets.renderables.clear();
	}

}
