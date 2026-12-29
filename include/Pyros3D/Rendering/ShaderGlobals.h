//============================================================================
// Name        : ShaderGlobals.h
// Author      : Duarte Peixinho
// Description : Sixteen vec4 that belong to the application: whatever it puts in one, every renderer gives its
//               shaders (uGlobals[16] - a Material Editor shader that names it, the renderer's surfaces). Process-wide,
//               like the ambient: what a script knows about the world is the same in every view of it.
//============================================================================

#ifndef PYROS_SHADERGLOBALS_H
#define PYROS_SHADERGLOBALS_H

#include <Pyros3D/Other/Export.h>
#include <Pyros3D/Core/Math/Math.h>
#include <vector>

namespace p3d {

	namespace ShaderGlobals {
		static const uint32 kCount = 16;
		PYROS3D_API Vec4* Values();          // kCount of them
		inline void Set(const uint32 index, const Vec4 &value) { if (index < kCount) Values()[index] = value; }
		inline const Vec4 &Get(const uint32 index) { return Values()[index < kCount ? index : 0]; }
	}

	// What a game sets for every view the process draws, whatever renderer draws it (a script's day-night cycle,
	// a flash of lightning): the renderer applies them over each scene's own settings
	namespace RenderGlobals {
		// The ambient light, scaled (1: as each scene says)
		PYROS3D_API f32 &AmbientScale();
		// How much time this frame's moves are of, seconds: what the game moved things by (0: not said - the renderer's own
		// clock). The motion blur and the temporal resolve read a move on screen as a speed by it. The renderer's clock is
		// read past its wait for the GPU, the game's before it: the two differ from frame to frame, and the blur pulsed
		PYROS3D_API f32 &FrameSeconds();
		// A background colour every view clears to in place of its scene's (sRGB; w 0: none set)
		PYROS3D_API Vec4 &BackgroundOverride();
		// The weather a game sets (setPostEffectParam("Sky", ...) - its uCloudCover, uHaze, uRain): the clouds' cover
		// 0..1 and the haze (1 the real air's) over each scene's own, negative for the scene's; and the rain 0..1 -
		// what faces up wet and puddled in proportion, everywhere
		PYROS3D_API f32 &CloudCover();
		PYROS3D_API f32 &Haze();
		// The haze layer (setPostEffectParam("Sky", "uHazeLayer", thickness, start, height, base)): grey aerosol haze over
		// the land, apart from the air's own (Haze): x how much it takes per metre at its base (0: none - the default),
		// y where it begins (metres from the eye: nothing nearer is veiled), z the height over which it thins to a third
		// (m), w its base (world y). Common.glsl's HazeDepth; every surface, particle and smoke column is in it.
		PYROS3D_API Vec4 &HazeLayer();
		PYROS3D_API f32 &Rain();
		// A still water's mirror (setSkyMirrorLevel): the height of the plane the scene is reflected in - a sea, a lake -
		// drawn as a screen-space planar reflection on what lies at that height facing up; NaN: none
		PYROS3D_API f32 &MirrorLevel();
		// Where the sun really is, for the sky (setPostEffectParam("Sky", "uSunDir", x, y, z)): toward it, w 1 when set.
		// A game that turns its light to the moon at night says so here, and the sky - the air, the clouds, the light
		// the sky gives - goes on following the sun, below the horizon: night. (w 0: the sun is the light's direction.)
		PYROS3D_API Vec4 &SkySun();
		// The sun's own light, for the sky where a game said where the sun is (w 1 when it did): what lights the air
		// at dusk with the scene's light already the moon's, and not the moon's colour the game gave that light
		PYROS3D_API Vec4 &SkySunLight();
		// A lens over the picture on the screen (setScreenLens): sharp within a circle, blurred and darkened outside it -
		// a scope seen through with the view itself zoomed, a spyglass, a keyhole - in the one picture already drawn,
		// not a second render. xy its centre (0..1, y down), z its radius and w its soft edge, as shares of the picture's
		// height (z 0: none); ScreenLensLook x the blur outside it (0..1), y how dark it goes there (0..1), z: what is nearer than that (m) is left sharp, w: the blurred picture outside drawn that much smaller (1 as it is)
		PYROS3D_API Vec4 &ScreenLens();
		PYROS3D_API Vec4 &ScreenLensLook();
		// Hot air the picture is seen wavering through - an exhaust's, over a fire, a vent, a hot bonnet: where each plume
		// leaves (from, `radius` wide), where it has gone (to: three times as wide, cooled) and how hot (0..1). Set anew
		// whenever they move; the eight nearest each view's eye are drawn (tonemap.frag HeatBend)
		struct HeatPlume { Vec3 from, to; f32 radius, strength; };
		PYROS3D_API std::vector<HeatPlume> &HeatPlumes();
		// (all of it back to the engine's: a game ended)
		PYROS3D_API void Reset();
	}

}

#endif /* PYROS_SHADERGLOBALS_H */
