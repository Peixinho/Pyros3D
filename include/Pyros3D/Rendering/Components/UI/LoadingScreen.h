//============================================================================
// Name        : LoadingScreen.h
// Author      : Duarte Peixinho
// Description : What a game shows while a scene loads: a UI scene - the
//               engine's own, or one the game made - with a bar and a
//               percentage the load moves.
//============================================================================

#ifndef LOADINGSCREEN_H
#define LOADINGSCREEN_H

#include <Pyros3D/Other/Export.h>
#include <Pyros3D/Core/Math/Math.h>
#include <Pyros3D/Utils/Serialization/SceneSerializer.h>
#include <chrono>
#include <functional>
#include <memory>
#include <string>

namespace p3d {

	class SceneGraph;
	class GameObject;

	// A scene load runs on the main thread from its first object to its solved light, and nothing
	// was drawn while it did: a window that stayed black for as long as it took (a minute and more
	// for a big lit scene) and looked hung. This draws a screen between the load's steps - whenever
	// LoadProgress hears from the loaders, at most ~30 times a second - and keeps the window alive.
	//
	// The screen is a UI scene. The engine's own (DefaultSceneJson) is a title over a bar with the
	// percentage under it, in the built-in font; a game changes its look (Look: title, picture,
	// colours) or brings its own scene, made in the editor like any UI. Either way the elements
	// below are found by name and kept up to date - a scene of the game's has whichever it wants:
	//
	//   Loading_Bar      a UIRect whose right anchor is moved to the fraction done (a fill)
	//   Loading_Percent  a UIText set to "42%"
	//   Loading_Stage    a UIText set to what is being done ("Loading", "Lighting", ...)
	//   Loading_Title    a UIText given Look::title, when there is one
	//   Loading_Image    a UIImage given Look::image, when there is one
	class PYROS3D_API LoadingScreen
	{
	public:
		struct Look {
			std::string title;           // (empty: the default scene's own, "Loading")
			std::string image;           // a picture behind it all, a path as a scene names one
			Vec4 background = Vec4(0.055f, 0.06f, 0.07f, 1.f);
			Vec4 accent = Vec4(0.92f, 0.70f, 0.28f, 1.f);       // the bar
			Vec4 text = Vec4(0.92f, 0.92f, 0.90f, 1.f);
			bool showPercent = true;
		};

		// The engine's own screen, with a look in it.
		static std::string DefaultSceneJson(const Look &look);
		// The look of the next load's screen, set by the game before it loads a scene (Lua setLoadingScreen(title, image)):
		// a racing game's circuit, its name and its picture, in place of the game's one look. Kept until set again or
		// cleared; empty fields keep the game's own.
		static void SetNextLook(const std::string &title, const std::string &image) { NextTitle() = title; NextImage() = image; NextSet() = true; }
		static void ClearNextLook() { NextSet() = false; NextTitle().clear(); NextImage().clear(); }
		static bool HasNextLook() { return NextSet(); }
		static std::string &NextTitle() { static std::string s; return s; }
		static std::string &NextImage() { static std::string s; return s; }
		static bool &NextSet() { static bool b = false; return b; }
		// Held: the game asked for the screen to stay up past the load (holdLoadingScreen) - over the scene's first
		// frames, while it sets itself up - until it lets it go (releaseLoadingScreen). Its bar's stage while it is
		static bool &Held() { static bool b = false; return b; }
		static f32 &HeldFraction() { static f32 f = 1.f; return f; }
		static std::string &HeldStage() { static std::string s; return s; }

		LoadingScreen();
		~LoadingScreen();

		// sceneJson: a UI scene (DefaultSceneJson, or a game's file's text); scenePath: where it
		// is, for its assets' paths. pump: called between frames to keep the window alive (the
		// platform's events, the hang watchdog's heartbeat) - nothing that touches the game.
		bool Open(const std::string &sceneJson, const std::string &scenePath, const Look &look, const uint32 width, const uint32 height,
			const std::function<void()> &pump);
		// Listens to LoadProgress from here until Close().
		void Listen();
		void SetProgress(const f32 fraction, const std::string &stage);
		// Draws now (Open and SetProgress draw by themselves, when it is time).
		void Draw();
		// its UI brought up to date and handed back, not drawn: the host draws it over a frame of its own (a hold)
		SceneGraph* Prepare();
		void SetProgressQuiet(const f32 f, const std::string &s) { fraction = f; stage = s; }
		void Resize(const uint32 width, const uint32 height);
		// What draws a frame of it: the host's renderer, the screen's UI scene over its background colour (sRGB, as a
		// game.json gives it) at this size - a whole frame, begun, drawn and shown
		typedef std::function<void(SceneGraph* ui, const Vec4 &background, const uint32 width, const uint32 height)> Drawer;
		void SetDrawer(const Drawer &drawer) { this->drawer = drawer; }
		void Close();
		bool IsOpen() const { return scene != NULL; }

	private:
		void Apply(const Look &look);
		GameObject* Find(const std::string &name);

		SceneGraph* scene;
		LoadedSceneAssets assets;
		uint32 width, height;
		std::function<void()> pump;
		Drawer drawer;
		Vec4 background;
		f32 fraction;
		std::string stage;
		bool showPercent;
		std::chrono::steady_clock::time_point lastDraw;
	};

}

#endif /* LOADINGSCREEN_H */
