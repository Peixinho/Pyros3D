//============================================================================
// Name        : PyrosPlayer.h
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : Standalone runtime for a built game - no editor, no demo
//               browser. Reads game.json next to itself, opens a window,
//               loads the startup scene and runs it.
//============================================================================

#ifndef PYROSPLAYER_H
#define PYROSPLAYER_H

#include <functional>

// The window, with the device the game is drawn on: Metal, Vulkan, or WebGPU in a browser
#include "SDL2/SDL2Context.h"
#define ClassName SDL2Context
#include <Pyros3D/Rendering/Renderer/SceneRenderer.h>
#include <Pyros3D/Rendering/Renderer/RendererLua.h>
#include <Pyros3D/Rendering/Renderer/SceneSettings.h>
#include <Pyros3D/Rendering/GI/SceneGI.h>
#include <Pyros3D/Rendering/GI/DDGIVolume.h>
#include <memory>

#include <set>
#include <string>
#include <Pyros3D/SceneGraph/SceneGraph.h>
#include <Pyros3D/Physics/Physics.h>
#include <Pyros3D/Core/Projection/Projection.h>
#include <Pyros3D/Rendering/Components/UI/LoadingScreen.h>
#include <Pyros3D/Rendering/Components/UI/DevConsole.h>
#include <Pyros3D/Rendering/Components/UI/UICanvas.h>
#include <Pyros3D/Rendering/Components/UI/UIButton.h>
#include <Pyros3D/Rendering/Components/UI/UIToggle.h>
#include <Pyros3D/Rendering/Components/UI/UISlider.h>
#include <Pyros3D/Rendering/Components/UI/UIInput.h>
#include <Pyros3D/Rendering/Components/UI/UIList.h>
#include <Pyros3D/Rendering/Components/UI/UIDropdown.h>
#include <Pyros3D/Utils/Serialization/SceneSerializer.h>
#include <Pyros3D/Utils/Streaming/WorldStreamer.h>
#include <Pyros3D/Network/NetworkSession.h>
#include <Pyros3D/Utils/Json/json.hpp>
#include <Pyros3D/Audio/AudioManager.h>

#ifdef LUA_BINDINGS
#include <Pyros3D/Ext/sol/sol.hpp>
#include <Pyros3D/Utils/Bindings/PyrosBindings.h>
#endif

#include <map>
#include <memory>
#include <string>
#include <vector>
#include <Pyros3D/Physics/Physics2D/Physics2DWorld.h>
#include <chrono>

using namespace p3d;

// game.json, written by the editor's Build Game. Every field has a usable
// default so a hand-written manifest can be three lines long, and a missing
// file is a clear error rather than a silent black window.
struct PlayerManifest
{
	// "language": a code with a table in assets/strings ("pt"), or "auto" (the default): the
	// system's preferred language that has one, else "fallbackLanguage" (en).
	std::string language = "auto", fallbackLanguage = "en";
	std::vector<std::string> preload;      // game.json "preload": read before the first scene
	// game.json "quality" (see ProjectSettings::quality): -1 where it says nothing
	nlohmann::json quality;   // (the engine's part applied by shared/QualitySettings.h - the editor's Play calls the same)
	float qFrameLimit = -2.f;      // ("frameRateLimit")
	std::string title = "Pyros3D";
	std::string saveFolder;                 // game.json "saveFolder": where its saves live (its title when empty)
	std::string startupScene;              // project-relative, e.g. "scenes/Level1.json"
	std::string touchControls;             // ("touchControls": the game's layout of on-screen controls, project-relative - TouchControls)
	std::string serverPublicKey;           // pinned when joining with --connect; empty = any server
	std::string launcher;                  // Windows: the game's own launcher beside it ("launcher"): started without it, that is run instead
	int width = 1280;
	int height = 720;
	bool fullscreen = false;
	// What the frame clears to. Black unless game.json overrides it - the
	// editor viewport's own grey is editor chrome, not scene content, so a
	// build deliberately does not inherit it.
	Vec4 background = Vec4(0.f, 0.f, 0.f, 1.f);
	// game.json "loadingScreen": what is shown while a scene loads (LoadingScreen). false for none;
	// an object to change it: "title", "image" (a picture behind it), "background" / "accent" / "text"
	// (colours), "percent" (false: no number), or "scene" - a UI scene of the game's own, which the
	// engine keeps up to date by its elements' names (see LoadingScreen.h). Left out: the default.
	bool loadingScreen = true;
	// "devConsole": the key left of 1 opens the developer console (the log, and Lua typed into the
	// game). Off unless asked for - a shipped game should not hand its players a script prompt;
	// PYROS_CONSOLE=1 turns it on in any build.
	bool devConsole = false;
	std::string loadingScene;
	LoadingScreen::Look loadingLook;
	// Directory game.json was found in - everything else resolves against
	// it, so the game folder can be moved or renamed freely.
	std::string root;
	bool valid = false;
};

// Loaded once, before the window exists, because the window's size and
// title come from it. Safe to call repeatedly.
const PlayerManifest& PlayerManifestInstance();

class PyrosPlayer : public ClassName {

public:

	PyrosPlayer();
	virtual ~PyrosPlayer();

	// Launch flags, before Init():
	//   --scene <scenes/x.json>   start there instead of game.json's scene
	//   --connect <host>[:port]   join a server once the scene has started
	//   --host [port]             host one (a listen server)
	//   --password <p>            the server's password, for either
	//   --rendezvous <host[:port]> --session <name>
	//                             meet through NAT (NetRendezvous.h): with --host,
	//                             announce the name; alone, join whoever holds it
	//   --server-key <hex>        the server's public key, to pin (else game.json's
	//                             "serverPublicKey", when it has one)
	// A script that hosts or joins itself decides; these apply only while
	// the session is still offline. The editor's Launch Client uses them.
	void SetLaunchArgs(int argc, char** argv);

	virtual void Init();
	virtual void Update();
	virtual void Shutdown();
	virtual void OnResize(const uint32 width, const uint32 height);

private:

	// Loads `sceneRel` (project-relative), replacing whatever is loaded.
	// Runs the same start-up sequence the editor's play mode does: physics
	// synced, audio sources and particle systems started, scripts allowed
	// to run, scene main script initialised.
	bool LoadGameScene(const std::string& sceneRel);

	// --- 2D scenes and overlays -------------------------------------------
	// A scene marked twoD (SceneMeta::twoD) is an ordinary scene seen through
	// an orthographic camera - sprites are quads with materials, and the
	// normal pass gives them transforms, culling, lights and sorting. It is
	// NOT canvas content: UI (UICanvas + UIRenderer) is the separate,
	// screen-space, batched thing that draws on top of whatever is beneath
	// it, and stays pinned. The two share only the shape of their projection.
	// Two shapes, same scene file either way:
	//
	//   * played on its own (a 2D game, or a menu built as UI): loadScene()
	//     it and `sceneIs2D` defaults the camera to orthographic;
	//   * shown *over* a running 3D scene on demand: showOverlay("Pause"),
	//     which loads it into its own SceneGraph and composites it on top
	//     without disturbing the scene underneath.
	//
	// The overlay is a second graph rather than objects merged into the main
	// one so that hiding it cannot perturb the scene it was drawn over, and
	// so one overlay scene can be authored once and shown above any level.
	bool LoadOverlayScene(const std::string& sceneRel);
	void ShowOverlayScene(const std::string& sceneRel);
	void HideOverlayScene();
	void ApplyPendingOverlayIfAny();
	// Repositions every Layer2D root for the current camera - see Layer2D.h.
	void ApplyLayerParallax();
	static void SetSubtreeRenderingEnabled(GameObject* go, const bool on);

	// Box2D, beside the Box3D world rather than instead of it. Created lazily
	// by its own Sync(), so a scene with no Physics2D never makes one.
	Physics2DWorld* physics2D;
	// The gravity last handed to it from a scene - see Update.
	Vec2 appliedGravity2D = Vec2(1e9f, 1e9f);
	// the scene's reverb as last given to the world bus: on, room, damping, wet, pre-delay, early
	f32 appliedReverb[6] = { -1.f, 0.f, 0.f, 0.f, 0.f, 0.f };
	SceneGraph* overlayScene;
	std::string overlaySceneRel;
	// Deferred to a frame boundary, exactly like pendingLoadSceneName: the
	// script asking for it is running inside the frame that is drawing.
	std::string pendingOverlayName;
	bool pendingOverlayHide;
	bool sceneIs2D;
	// The loaded scene's scene-level fields. A member rather than a local in
	// LoadGameScene because SceneMeta::View2D is read (and written - it
	// follows and clamps) on every frame, not only at load.
	SceneMeta meta;
	// A DDGI scene's light (ambient mode 3), solved at load - NULL when the scene has none or it could not be solved -
	// and a dynamic one's rays, for its refresh each frame
	std::unique_ptr<DDGIVolume> ddgi;
	std::unique_ptr<RayScene> giRays; uint32 giFrame = 0;
	SceneGISettings GISettings(const std::string &abs) const;
	// A scene's baked terrain shadow, waiting for the terrain's tiles to exist (see Update)
	bool terrainBakePending = false;
	size_t terrainBakeTiles = 0;
	uint32 terrainBakeStable = 0, terrainBakeWaited = 0;
	// The scene file with its prefab references resolved, ready for the
	// engine. Empty when there was nothing to resolve (or nothing to read),
	// in which case the ordinary file-path load is used.
	std::string ExpandSceneFile(const std::string& absPath);
	void UnloadGameScene();

	// Which GameObject the frame is rendered from. Read from the scene's
	// .editor.json sidecar (that is where the editor records the active
	// camera and its fov/near/far); falls back to any camera in the file,
	// then to a camera of the player's own at the origin so a scene with
	// none still shows something rather than nothing.
	void ResolveCamera(const std::string& sceneAbsPath);
	// Drives the camera GameObject from SceneMeta::View2D - follow, clamp,
	// place. No-op for a scene framed by a camera object.
	void UpdateView2DCamera(const f32 dt);
	void ApplyProjection();

	// Window resizes are recorded by OnResize() and applied here, at the top
	// of a frame. See OnResize() for why reallocating GPU images from inside
	// the event callback is not safe.
	void ApplyPendingResizeIfAny();
	// The frame's end: the frame rate's limit waited out, then a scene or overlay a script asked for
	void CloseFrame();
	uint32 pendingResizeWidth, pendingResizeHeight;
	bool resizePending;
	// (setFrameRateLimit: frames a second at most, and when the next one is due)
	f32 frameRateLimit = 0.f;
	std::chrono::steady_clock::time_point nextFrameAt;

	// Scene switches requested by a script (loadScene("Level2")) are queued,
	// not immediate: the caller is running inside a component owned by the
	// scene graph the switch tears down. Applied between frames, exactly as
	// the editor does it.
	void ApplyPendingSceneLoadIfAny();
	// --fill-shader-cache <folder>: every scene of the game loaded in turn and drawn for a while, so
	// every shader it makes is compiled and kept in that folder (shipped beside a built game as
	// spirvcache/, so its first start does not make them) - then the player closes.
	std::string fillShaderCacheDir;
	void StepFillShaderCache();

#ifdef LUA_BINDINGS
	// The globals a scene script expects to find. Deliberately the same set,
	// with the same names and meanings, as SceneEditor::PushLuaHostGlobals -
	// a script that runs in play mode has to run here unchanged, and every
	// name that exists in only one of the two is a way for that to stop
	// being true.
	void PushLuaHostGlobals();
	sol::state lua;
	// The Lua globals there were before the first scene ran: at shutdown
	// whatever the game added is dropped, so that what it holds is freed
	// while there is still a device to free it on.
	std::set<std::string> engineGlobals;
	std::shared_ptr<LuaComponent> sceneMainScript;
	std::string pendingLoadSceneName;
#endif

public:
	// Prefab.instantiate reaches these from inside a Lua callback.
	std::string ResolvePath(const std::string& relative) const;
	// The path asset references inside a spawned subtree resolve against -
	// the current scene, same as everything else the engine loads.
	std::string SceneAnchorPath() const { return ResolvePath(currentSceneRel); }
	Physics* physics;
private:

	SceneGraph* scene;
	void DispatchUIInput();
	void DispatchUIClick(GameObject* clicked);
	// Everything else a canvas reported this frame - a value changed, a
	// field submitted - to the handler named on the element.
	void DispatchUIEvents(UICanvas* canvas);
	// Typed characters arrive from the window layer, which knows nothing
	// about this instance - see TextInputHook.h.
	static void OnTextTyped(const char* utf8);
	static PyrosPlayer* activePlayer;
	// Wheel notches since the last frame. An event rather than a state the
	// way the mouse position is, so it has to be accumulated as it arrives
	// and spent once.
	void OnMouseWheel(Event::Input::Info e);
	f32 wheelDelta;
	f32 scriptWheel = 0.f;     // the wheel's turns since a script last asked (getMouseWheel) - the UI's scrolling has its own
	// Edge detection for menu navigation - see DispatchUIInput.
	// One per entry in DispatchUIInput's key table - keys are edge-
	// triggered, or a held one would repeat at the polling rate.
	bool navKeyWasDown[10] = { false };
	bool navActivateWasDown = false;

	// The renderer, on the window's device: the scene, its UI, the overlays over it
	std::unique_ptr<p3d::SceneRenderer> renderer;
	void ConfigureRenderer();
	void DrawFrame();
	// shown while LoadGameScene runs (game.json "loadingScreen")
	void OpenLoadingScreen();
	LoadingScreen loadingScreen;
	bool loadedOk = false;
	std::chrono::steady_clock::time_point heldSince;
	DevConsole console;
	void UpdateConsole();
	AudioManager* audio;
	Projection projection;

	// Owned by the player, used only when the scene has no camera of its own.
	std::shared_ptr<GameObject> fallbackCamera;
	GameObject* activeCamera;
	f32 cameraFov, cameraNear, cameraFar;
	f32 appliedFovScale = 1.f;      // the game's zoom the projection was last built with (ViewFovScale.h)
	// See ApplyProjection(). Half-height of the ortho view volume, matching
	// the editor's own EditorCameraSettings::orthoSize.
	bool cameraOrthographic;
	f32 cameraOrthoSize;

	// Everything the current scene allocated, so a scene switch frees
	// exactly that (see SceneSerializer::UnloadScene).
	LoadedSceneAssets sceneAssets;
	std::string currentSceneRel;
	bool sceneLoaded;

	// A streamed scene's cells (SceneMeta::World) - NULL for every other
	// scene. Created with the scene, before its first frame; destroyed
	// before the scene is unloaded, taking its cells with it.
	std::unique_ptr<WorldStreamer> worldStreamer;
	// The scene's network session, made when a script first hosts or joins
	// (see RegisterLuaNetwork); gone with the scene.
	std::unique_ptr<NetworkSession> network;
	std::string launchScene, launchConnect, launchPassword, launchServerKey, launchRendezvous, launchSession;
	int launchHostPort = 0;
	bool launchNetDone = false;
	// Sounds, emitters and autoplay clips start when their objects arrive:
	// with the scene, or with the streamed cell that carries them.
	void StartSceneMedia(const std::vector<GameObject*> &objects);
	// The game holds the pointer (setMouseCaptured): kept here, not asked of SDL - a phone has no
	// relative mouse mode to ask. It is also when the on-screen controls are live (TouchControls).
	bool mouseCaptured = false;
	// How the held pointer reads the mouse: SDL's raw input (false), or the pointer's own movement put back in the
	// middle each time (true - SDL_HINT_MOUSE_RELATIVE_MODE_WARP). The default on Windows is the second: there raw
	// input gave a racing game two movements in 20 s of a mouse moved (2026-12-19); setMouseWarpMode() from a script
	bool mouseWarpMode =
#if defined(_WIN32)
		true;
#else
		false;
#endif
	int mouseRelativeResult = 0;          // what SDL_SetRelativeMouseMode answered last (0: done)
	std::string mouseRelativeError;
	void SetPointerCaptured(const bool captured);
};

#endif /* PYROSPLAYER_H */
