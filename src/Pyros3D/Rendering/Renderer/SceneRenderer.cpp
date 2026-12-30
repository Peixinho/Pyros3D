#include <unordered_map>
//============================================================================
// Name        : SceneRenderer.cpp
// Author      : Duarte Peixinho
// Description : The renderer - see SceneRenderer.h
//============================================================================

#include <Pyros3D/Utils/Profiler/FrameProfiler.h>
#include <Pyros3D/Utils/TestSwitch/TestSwitch.h>
#include <Pyros3D/Rendering/Renderer/ImpostorBaker.h>
#include <Pyros3D/Rendering/Renderer/SceneRenderer.h>
#include <Pyros3D/SceneGraph/SceneGraph.h>
#include <Pyros3D/Rendering/Components/Rendering/RenderingComponent.h>
#include <Pyros3D/Assets/Renderable/Primitives/Primitive.h>
#include <Pyros3D/Rendering/Components/Rendering/RenderingInstancedComponent.h>
#include <Pyros3D/Rendering/Components/Particles/ParticleSystem.h>
#include <Pyros3D/Rendering/Components/Sprite2D/Sprite2D.h>
#include <Pyros3D/Rendering/Components/Sprite2D/Line2D.h>
#include <Pyros3D/Rendering/Components/Occluder2D/Occluder2D.h>
#include <Pyros3D/Rendering/GI/ReflectionProbes.h>
#include <Pyros3D/Rendering/GI/DDGIVolume.h>
#include <Pyros3D/Rendering/GI/SceneGI.h>
#include <Pyros3D/Rendering/GI/PhysicalSky.h>
#include <Pyros3D/Rendering/GI/RayScene.h>
#include <Pyros3D/Assets/Renderable/Terrains/TerrainEditor.h>
#include <Pyros3D/Rendering/Volumetrics/VolumetricSmoke.h>
#include <Pyros3D/Rendering/Renderer/FluidVolumes.h>
#include <Pyros3D/Rendering/Components/UI/UICanvas.h>
#include <Pyros3D/Core/Projection/Projection.h>
#include <Pyros3D/Rendering/Components/Lights/DirectionalLight/DirectionalLight.h>
#include <Pyros3D/Rendering/Components/Lights/PointLight/PointLight.h>
#include <Pyros3D/Rendering/Components/Lights/SpotLight/SpotLight.h>
#include <Pyros3D/Assets/Texture/Texture.h>
#include <Pyros3D/Materials/GenericShaderMaterials/GenericShaderMaterial.h>
#include <Pyros3D/Materials/GenericShaderMaterials/ShaderLib.h>
#include <Pyros3D/Materials/CustomShaderMaterials/CustomShaderMaterial.h>
#if defined(PYROS_RENDERER_GLSLANG)
#include <Pyros3D/Rendering/Renderer/GlslToSpirv.h>
#endif
#if defined(PYROS_GFX_SPIRV_TO_WGSL)
#include <Pyros3D/Rendering/Device/SpirvToWgsl.h>
#endif
#include <cstdio>
#include <sstream>
#include <algorithm>
#include <Pyros3D/Rendering/ColourSpace.h>
#include <Pyros3D/Rendering/ShaderGlobals.h>
#include <Pyros3D/Utils/Jobs/JobSystem.h>
#include <future>
#include <mutex>
#include <thread>
#include <atomic>
#include <chrono>
#include <set>
#include <unordered_set>
#include <cmath>
#include <cstring>

// (a browser build: each shader's WGSL beside its SPIR-V, made at build time - the page turns no SPIR-V into WGSL)
#if defined(PYROS_RENDERER_WGSL)
#define PYROS_WGSL(desc, name) desc.wgsl = name##Wgsl
#else
#define PYROS_WGSL(desc, name)
#endif

// (a hint to memory: fetch this, it will be read soon - never a fault, whatever the address)
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <xmmintrin.h>
#define PYROS_PREFETCH(p) _mm_prefetch((const char*)(p), _MM_HINT_T0)
#elif defined(__GNUC__) || defined(__clang__)
#define PYROS_PREFETCH(p) __builtin_prefetch((const void*)(p))
#else
#define PYROS_PREFETCH(p) ((void)0)
#endif

namespace p3d {

	namespace {
		// resources/shaders, compiled to SPIR-V when the engine is built (cmake/PyrosRenderer.cmake)
		const uint32_t kSurfaceVertColor[] = {
#include "shaders/surface.vert.VERTEX_COLOR.inc"
		};
		const uint32_t kSurfaceVertInstColor[] = {
#include "shaders/surface.vert.INSTANCED.VERTEX_COLOR.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSurfaceVertInstColorWgsl =
#include "shaders/surface.vert.INSTANCED.VERTEX_COLOR.wgsl.inc"
			;
#endif
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSurfaceVertColorWgsl =
#include "shaders/surface.vert.VERTEX_COLOR.wgsl.inc"
			;
#endif
		const uint32_t kSurfaceVert[] = {
#include "shaders/surface.vert.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSurfaceVertWgsl =
#include "shaders/surface.vert.wgsl.inc"
			;
#endif
		const uint32_t kSurfaceVertInstanced[] = {
#include "shaders/surface.vert.INSTANCED.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSurfaceVertInstancedWgsl =
#include "shaders/surface.vert.INSTANCED.wgsl.inc"
			;
#endif
		const uint32_t kDepthVertInstanced[] = {
#include "shaders/depth.vert.INSTANCED.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kDepthVertInstancedWgsl =
#include "shaders/depth.vert.INSTANCED.wgsl.inc"
			;
#endif
		const uint32_t kShadowVertInstanced[] = {
#include "shaders/shadow.vert.INSTANCED.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kShadowVertInstancedWgsl =
#include "shaders/shadow.vert.INSTANCED.wgsl.inc"
			;
#endif
		const uint32_t kShadowVertAlpha[] = {
#include "shaders/shadow.vert.ALPHA.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kShadowVertAlphaWgsl =
#include "shaders/shadow.vert.ALPHA.wgsl.inc"
			;
#endif
		const uint32_t kShadowVertInstancedAlpha[] = {
#include "shaders/shadow.vert.INSTANCED.ALPHA.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kShadowVertInstancedAlphaWgsl =
#include "shaders/shadow.vert.INSTANCED.ALPHA.wgsl.inc"
			;
#endif
		const uint32_t kDepthVertAlpha[] = {
#include "shaders/depth.vert.ALPHA.inc"
		};
		const uint32_t kDepthVertInstancedAlpha[] = {
#include "shaders/depth.vert.INSTANCED.ALPHA.inc"
		};
		const uint32_t kDepthAlphaFrag[] = {
#include "shaders/depthalpha.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kDepthVertAlphaWgsl =
#include "shaders/depth.vert.ALPHA.wgsl.inc"
			;
		const char* const kDepthVertInstancedAlphaWgsl =
#include "shaders/depth.vert.INSTANCED.ALPHA.wgsl.inc"
			;
		const char* const kDepthAlphaFragWgsl =
#include "shaders/depthalpha.frag.wgsl.inc"
			;
#endif
		const uint32_t kAlphaCutFrag[] = {
#include "shaders/alphacut.frag.inc"
		};
		const uint32_t kSurfaceFragNoCut[] = {
#include "shaders/surface.frag.NOCUT.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kAlphaCutFragWgsl =
#include "shaders/alphacut.frag.wgsl.inc"
			;
		const char* const kSurfaceFragNoCutWgsl =
#include "shaders/surface.frag.NOCUT.wgsl.inc"
			;
#endif
		const uint32_t kSurfaceFragGrass[] = {
#include "shaders/surface.frag.GRASS.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSurfaceFragGrassWgsl =
#include "shaders/surface.frag.GRASS.wgsl.inc"
			;
#endif
		const uint32_t kShadowAlphaFrag[] = {
#include "shaders/shadowalpha.frag.inc"
		};
		const uint32_t kSurfaceVertSkinned[] = {
#include "shaders/surface.vert.SKINNED.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSurfaceVertSkinnedWgsl =
#include "shaders/surface.vert.SKINNED.wgsl.inc"
			;
#endif
		const uint32_t kDepthVertSkinned[] = {
#include "shaders/depth.vert.SKINNED.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kDepthVertSkinnedWgsl =
#include "shaders/depth.vert.SKINNED.wgsl.inc"
			;
#endif
		const uint32_t kShadowVertSkinned[] = {
#include "shaders/shadow.vert.SKINNED.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kShadowVertSkinnedWgsl =
#include "shaders/shadow.vert.SKINNED.wgsl.inc"
			;
#endif
		const uint32_t kShadowVertSkinnedAlpha[] = {
#include "shaders/shadow.vert.SKINNED.ALPHA.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kShadowVertSkinnedAlphaWgsl =
#include "shaders/shadow.vert.SKINNED.ALPHA.wgsl.inc"
			;
#endif
#if defined(PYROS_RENDERER_WGSL)
		const char* const kShadowAlphaFragWgsl =
#include "shaders/shadowalpha.frag.wgsl.inc"
			;
#endif
		const uint32_t kParticleVert[] = {
#include "shaders/particle.vert.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kParticleVertWgsl =
#include "shaders/particle.vert.wgsl.inc"
			;
#endif
		const uint32_t kParticleFrag[] = {
#include "shaders/particle.frag.inc"
		};
		const uint32_t kParticleFragScreen[] = {
#include "shaders/particle.frag.SCREEN.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kParticleFragScreenWgsl =
#include "shaders/particle.frag.SCREEN.wgsl.inc"
			;
#endif
		const uint32_t kParticleFragHalf[] = {
#include "shaders/particle.frag.HALF.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kParticleFragHalfWgsl =
#include "shaders/particle.frag.HALF.wgsl.inc"
			;
#endif
		const uint32_t kOverlayVert[] = {
#include "shaders/overlay.vert.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kOverlayVertWgsl =
#include "shaders/overlay.vert.wgsl.inc"
			;
#endif
		const uint32_t kOverlayFrag[] = {
#include "shaders/overlay.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kOverlayFragWgsl =
#include "shaders/overlay.frag.wgsl.inc"
			;
#endif
		const uint32_t kSkyboxTableFrag[] = {
#include "shaders/skyboxtable.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSkyboxTableFragWgsl =
#include "shaders/skyboxtable.frag.wgsl.inc"
			;
#endif
		const uint32_t kSkyboxFrag[] = {
#include "shaders/skybox.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSkyboxFragWgsl =
#include "shaders/skybox.frag.wgsl.inc"
			;
#endif
		const uint32_t kParticleCompositeFrag[] = {
#include "shaders/particlecomposite.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kParticleCompositeFragWgsl =
#include "shaders/particlecomposite.frag.wgsl.inc"
			;
#endif
#if defined(PYROS_RENDERER_WGSL)
		const char* const kParticleFragWgsl =
#include "shaders/particle.frag.wgsl.inc"
			;
#endif
		const uint32_t kUIVert[] = {
#include "shaders/ui.vert.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kUIVertWgsl =
#include "shaders/ui.vert.wgsl.inc"
			;
#endif
		const uint32_t kUIFrag[] = {
#include "shaders/ui.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kUIFragWgsl =
#include "shaders/ui.frag.wgsl.inc"
			;
#endif
		struct UIDrawData { f32 transform[16]; f32 colour[4]; f32 flags[4]; };
		// the renderer's shader sources as text, for the surfaces compiled at run time (cmake/EmbedShaderSources.cmake)
		// (in parts: cmake/EmbedShaderSources.cmake says why)
		struct EmbeddedSource { const char* name; const char* parts[16]; };
		const EmbeddedSource kSources[] = {
#include "shaders/sources.inc"
		};
		// A source with its #include "x" lines replaced by the embedded files (once each)
		std::string Resolve(const std::string &name, std::set<std::string> &done)
		{
			if (!done.insert(name).second) return std::string();
			std::string text;
			for (const EmbeddedSource &e : kSources) if (name == e.name) for (const char* part : e.parts) if (part) text += part;
			std::istringstream in(text);
			std::string line, out;
			while (std::getline(in, line))
			{
				const size_t inc = line.find("#include \"");
				if (inc != std::string::npos && line.find_first_not_of(" \t") == inc)
				{
					const size_t a = inc + 10, b = line.find('"', a);
					out += Resolve(line.substr(a, b - a), done);
				}
				else out += line + "\n";
			}
			return out;
		}
		const uint32 kMaterialParamsSlot = 256u << 10;     // (a frame's custom materials' parameters)
		const uint64 kParticleRingStart = 2u << 20;     // (a frame's particles to begin with: 65,536 of 32 bytes - grown to fit)
		const uint32_t kSurfaceFrag[] = {
#include "shaders/surface.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSurfaceFragWgsl =
#include "shaders/surface.frag.wgsl.inc"
			;
#endif
		const uint32_t kFullscreenVert[] = {
#include "shaders/fullscreen.vert.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kFullscreenVertWgsl =
#include "shaders/fullscreen.vert.wgsl.inc"
			;
#endif
		const uint32_t kTonemapFrag[] = {
#include "shaders/tonemap.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kTonemapFragWgsl =
#include "shaders/tonemap.frag.wgsl.inc"
			;
#endif
		const uint32_t kShadowVert[] = {
#include "shaders/shadow.vert.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kShadowVertWgsl =
#include "shaders/shadow.vert.wgsl.inc"
			;
#endif
		const uint32_t kDepthOnlyFrag[] = {
#include "shaders/depthonly.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kDepthOnlyFragWgsl =
#include "shaders/depthonly.frag.wgsl.inc"
			;
#endif
		const uint32_t kTransmittanceFrag[] = {
#include "shaders/transmittance.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kTransmittanceFragWgsl =
#include "shaders/transmittance.frag.wgsl.inc"
			;
#endif
		const uint32_t kSkyViewFrag[] = {
#include "shaders/skyview.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSkyViewFragWgsl =
#include "shaders/skyview.frag.wgsl.inc"
			;
#endif
		const uint32_t kSkyFrag[] = {
#include "shaders/sky.frag.inc"
		};
		const uint32_t kCloudsFrag[] = {
#include "shaders/clouds.frag.inc"
		};
		const uint32_t kCloudsDomeFrag[] = {
#include "shaders/clouds.frag.DOME.inc"
		};
		const uint32_t kCloudShadowFrag[] = {
#include "shaders/cloudshadow.frag.inc"
		};
		const uint32_t kParticleSimComp[] = {
#include "shaders/particle_sim.comp.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kParticleSimCompWgsl =
#include "shaders/particle_sim.comp.wgsl.inc"
			;
#endif
		const uint32_t kRtShadowFrag[] = {
#include "shaders/rtshadow.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kRtShadowFragWgsl =
#include "shaders/rtshadow.frag.wgsl.inc"
			;
#endif
		const uint32_t kRtReflectFrag[] = {
#include "shaders/rtreflect.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kRtReflectFragWgsl =
#include "shaders/rtreflect.frag.wgsl.inc"
			;
#endif
#if !defined(__EMSCRIPTEN__)
		const uint32_t kRtShadowRQFrag[] = {
#include "shaders/rtshadow.frag.RAYQUERY.inc"
		};
		const uint32_t kRtReflectRQFrag[] = {
#include "shaders/rtreflect.frag.RAYQUERY.inc"
		};
#endif
		const uint32_t kFluidComp[] = {
#include "shaders/fluid.comp.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kFluidCompWgsl =
#include "shaders/fluid.comp.wgsl.inc"
			;
#endif
		const uint32_t kBeamsFrag[] = {
#include "shaders/beams.frag.inc"
		};
		const uint32_t kBeamsCompositeFrag[] = {
#include "shaders/beamscomposite.frag.inc"
		};
		const uint32_t kDepthCopyFrag[] = {
#include "shaders/depthcopy.frag.inc"
		};
		const uint32_t kSceneDepthFrag[] = {
#include "shaders/scenedepth.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSceneDepthFragWgsl =
#include "shaders/scenedepth.frag.wgsl.inc"
			;
#endif
#if defined(PYROS_RENDERER_WGSL)
		const char* const kBeamsFragWgsl =
#include "shaders/beams.frag.wgsl.inc"
			;
		const char* const kBeamsCompositeFragWgsl =
#include "shaders/beamscomposite.frag.wgsl.inc"
			;
		const char* const kDepthCopyFragWgsl =
#include "shaders/depthcopy.frag.wgsl.inc"
			;
#endif
		const uint32_t kSurfaceVertImpostor[] = {
#include "shaders/surface.vert.INSTANCED.IMPOSTOR.inc"
		};
		const uint32_t kSurfaceVertImpostorPlain[] = {
#include "shaders/surface.vert.IMPOSTOR.inc"
		};
		const uint32_t kSurfaceFragImpostor[] = {
#include "shaders/surface.frag.IMPOSTOR.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSurfaceVertImpostorWgsl =
#include "shaders/surface.vert.INSTANCED.IMPOSTOR.wgsl.inc"
			;
		const char* const kSurfaceVertImpostorPlainWgsl =
#include "shaders/surface.vert.IMPOSTOR.wgsl.inc"
			;
		const char* const kSurfaceFragImpostorWgsl =
#include "shaders/surface.frag.IMPOSTOR.wgsl.inc"
			;
#endif
		const uint32_t kSsprVert[] = {
#include "shaders/sspr.vert.inc"
		};
		const uint32_t kSsprFrag[] = {
#include "shaders/sspr.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSsprVertWgsl =
#include "shaders/sspr.vert.wgsl.inc"
			;
		const char* const kSsprFragWgsl =
#include "shaders/sspr.frag.wgsl.inc"
			;
#endif
		const uint32_t kInstanceCullComp[] = {
#include "shaders/instance_cull.comp.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kInstanceCullCompWgsl =
#include "shaders/instance_cull.comp.wgsl.inc"
			;
#endif
		const uint32_t kDepthTilesComp[] = {
#include "shaders/depth_tiles.comp.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kDepthTilesCompWgsl =
#include "shaders/depth_tiles.comp.wgsl.inc"
			;
#endif
		const uint32 kDepthTile = 16;     // (depth_tiles.comp's: a tile of the picture, in pixels)
		const uint32 kCullInstances = 256;     // (an instanced set this big or more culled on the GPU, instance by instance)
		const uint32_t kPresentFrag[] = {
#include "shaders/present.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kPresentFragWgsl =
#include "shaders/present.frag.wgsl.inc"
			;
#endif
		const uint32_t kFxaaFrag[] = {
#include "shaders/fxaa.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kFxaaFragWgsl =
#include "shaders/fxaa.frag.wgsl.inc"
			;
#endif
		const uint32_t kSmokeFrag[] = {
#include "shaders/smoke.frag.inc"
		};
		const uint32_t kSmokeCompositeFrag[] = {
#include "shaders/smokecomposite.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSmokeFragWgsl =
#include "shaders/smoke.frag.wgsl.inc"
			;
		const char* const kSmokeCompositeFragWgsl =
#include "shaders/smokecomposite.frag.wgsl.inc"
			;
#endif
		const uint32 kSmokeDataBytes = 992, kSmokeDataSlot = 1024;     // (smoke.frag's SmokeData; a slot a frame in flight, 256-aligned)
		const uint32_t kPostFrag[] = {
#include "shaders/post.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kPostFragWgsl =
#include "shaders/post.frag.wgsl.inc"
			;
#endif
		const uint32_t kTaaFrag[] = {
#include "shaders/taa.frag.inc"
		};
		const uint32_t kVelocityFrag[] = {
#include "shaders/velocity.frag.inc"
		};
		const uint32_t kNoVelocityFrag[] = {
#include "shaders/novelocity.frag.inc"
		};
		const uint32_t kImpostorDepthFrag[] = {
#include "shaders/impostordepth.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kNoVelocityFragWgsl =
#include "shaders/novelocity.frag.wgsl.inc"
			;
		const char* const kImpostorDepthFragWgsl =
#include "shaders/impostordepth.frag.wgsl.inc"
			;
#endif
#if defined(PYROS_RENDERER_WGSL)
		const char* const kVelocityFragWgsl =
#include "shaders/velocity.frag.wgsl.inc"
			;
#endif
#if defined(PYROS_RENDERER_WGSL)
		const char* const kTaaFragWgsl =
#include "shaders/taa.frag.wgsl.inc"
			;
#endif
#if defined(PYROS_RENDERER_WGSL)
		const char* const kCloudShadowFragWgsl =
#include "shaders/cloudshadow.frag.wgsl.inc"
			;
#endif
#if defined(PYROS_RENDERER_WGSL)
		const char* const kCloudsDomeFragWgsl =
#include "shaders/clouds.frag.DOME.wgsl.inc"
			;
#endif
#if defined(PYROS_RENDERER_WGSL)
		const char* const kCloudsFragWgsl =
#include "shaders/clouds.frag.wgsl.inc"
			;
#endif
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSkyFragWgsl =
#include "shaders/sky.frag.wgsl.inc"
			;
#endif
		const uint32_t kSkyShFrag[] = {
#include "shaders/skysh.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSkyShFragWgsl =
#include "shaders/skysh.frag.wgsl.inc"
			;
#endif
		const uint32_t kDepthVert[] = {
#include "shaders/depth.vert.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kDepthVertWgsl =
#include "shaders/depth.vert.wgsl.inc"
			;
#endif
		const uint32_t kGtaoFrag[] = {
#include "shaders/gtao.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kGtaoFragWgsl =
#include "shaders/gtao.frag.wgsl.inc"
			;
#endif
		const uint32_t kAoBlurFrag[] = {
#include "shaders/aoblur.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kAoBlurFragWgsl =
#include "shaders/aoblur.frag.wgsl.inc"
			;
#endif
		const uint32_t kSkyShSumFrag[] = {
#include "shaders/skyshsum.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kSkyShSumFragWgsl =
#include "shaders/skyshsum.frag.wgsl.inc"
			;
#endif
		const uint32_t kProbeFilterFrag[] = {
#include "shaders/probefilter.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kProbeFilterFragWgsl =
#include "shaders/probefilter.frag.wgsl.inc"
			;
#endif
		const uint32_t kViewMipFrag[] = {
#include "shaders/viewmip.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kViewMipFragWgsl =
#include "shaders/viewmip.frag.wgsl.inc"
			;
#endif
		const uint32_t kBloomDownFrag[] = {
#include "shaders/bloomdown.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kBloomDownFragWgsl =
#include "shaders/bloomdown.frag.wgsl.inc"
			;
#endif
		const uint32_t kBloomUpFrag[] = {
#include "shaders/bloomup.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kBloomUpFragWgsl =
#include "shaders/bloomup.frag.wgsl.inc"
			;
#endif
		const uint32_t kLuminanceFrag[] = {
#include "shaders/luminance.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kLuminanceFragWgsl =
#include "shaders/luminance.frag.wgsl.inc"
			;
#endif
		const uint32_t kReduce4Frag[] = {
#include "shaders/reduce4.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kReduce4FragWgsl =
#include "shaders/reduce4.frag.wgsl.inc"
			;
#endif
		const uint32_t kAdaptFrag[] = {
#include "shaders/adapt.frag.inc"
		};
#if defined(PYROS_RENDERER_WGSL)
		const char* const kAdaptFragWgsl =
#include "shaders/adapt.frag.wgsl.inc"
			;
#endif

		const uint32 kFramesInFlight = 3;
		const uint32 kCloudShadowSize = 1024;     // (the clouds' shadow map, texels a side)
		const uint32 kFrameDataSlot = 1280;       // (a uniform buffer's dynamic offset: 256-byte aligned everywhere)
		// (a slot for each Render, not each frame in flight: a renderer drawn many times inside one host frame - an impostor
		// bake's 192 views, the bank's 12 - wrote its camera into the same three slots, a memcpy into shared memory the GPU
		// read only at the frame's submit: every view of an oak's atlas the last one's. 1024 of them, a megabyte a renderer)
		const uint32 kFrameDataSlots = 1024;
		const gfx::Format kHdrFormat = gfx::Format::RGBA16F, kDepthFormat = gfx::Format::D32F;
		// (MSAA: geometric edges in the scene pass itself - none by default, the temporal AA has the edges; PYROS_MSAA=2|4
		// for it. Four samples under the TAA were 27 ms of the Scene pass's on an M3 against 17 without - at 4K most of
		// the frame - for edges the TAA was smoothing anyway)
		uint8 SceneSamplesWanted() { const char* e = getenv("PYROS_MSAA"); const int n = e ? atoi(e) : 1; return (uint8)(n >= 4 ? 4 : (n >= 2 ? 2 : 1)); }
		// (read when the renderer first needs it, not when the library loads: a game's player sets PYROS_MSAA from its
		// project's "msaa" before that)
		uint8 SceneSamples() { static const uint8 n = SceneSamplesWanted(); return n; }
#define kSceneSamples SceneSamples()

		// std140, as common.glsl's FrameData
		struct FrameData
		{
			f32 viewProjection[16];
			f32 cameraPosition[4];
			f32 sunDirection[4];
			f32 sunRadiance[4];
			f32 ambient[4];
			f32 frame[4];
			f32 sky[4];
			f32 projection[4];
			f32 viewport[4];
			f32 view[16];
			f32 globals[16][4];
			f32 ambientSky[4], ambientEquator[4], ambientGround[4];     // (w of the first: the mode - 1 gradient, 2 SH)
			f32 ambientSH[9][4];
			f32 weather[4];
			f32 previousViewProjection[16];     // (last frame's, without its jitter: where a point was in last frame's picture)
			f32 temporal[4];                    // (x: the frame's index 0..63 - common.glsl's LodDither)
			f32 skySun[4];                      // (toward the sun, for the sky: RenderGlobals::SkySun, else the light's)
			f32 skySunTop[4];                   // (the sky sun's illuminance above the air, w 1: RenderGlobals::SkySunLight; w 0 - the light's)
			f32 lens[4];                        // (the screen's lens on this view: centre xy 0..1, z radius - a share of the height, 0 none)
			f32 haze[4];                        // (the haze layer - RenderGlobals::HazeLayer, x per metre; 0 without a sky, whose colour it takes)
			f32 cloudLight[4];                  // (rgb: the sun on the clouds' tops, through the air alone; w: how much of a deck they are)
			f32 heat[16][4];                    // (hot air, the eight nearest plumes: RenderGlobals::HeatPlumes)
		};
		// std140, as surface_draw.glsl's DrawData
		struct DrawData
		{
			f32 model[16];
			f32 normalRows[12];
			f32 baseColor[4];
			f32 surface[4];
			f32 emission[4];
			f32 uvTransform[4];
			f32 skin[4];
			f32 wind[4];
			f32 wet[4];
			f32 subsurface[4];
			f32 shape[4];
		};
		// The light a fire gives its surroundings (VolumetricSmoke's clouds with an emission): a point light low in its
		// flames, where they are hottest, tinted by the fire and as strong as it is thick, flickering - two sines out
		// of step and a third for the gusts; a blast's brief and much brighter
		// Seconds since the first frame: a material's uTime, the smoke's boil, a fire's flicker
		f32 RendererSeconds()
		{
			static const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
			return (f32)std::chrono::duration<f64>(std::chrono::steady_clock::now() - started).count();
		}
		f32 HalfToFloat(const uint16 h)
		{
			const uint32 sign = (uint32)(h & 0x8000) << 16, exponent = (h >> 10) & 0x1F, mantissa = h & 0x3FF;
			if (exponent == 0) { const f32 f = std::ldexp((f32)mantissa, -24); return sign ? -f : f; }
			const uint32 bits = exponent == 31 ? sign | 0x7F800000u | (mantissa << 13) : sign | ((exponent + 112) << 23) | (mantissa << 13);
			f32 f; memcpy(&f, &bits, 4); return f;
		}
		struct FireLight { Vec3 position; Vec3 radiance; f32 radius; };
		void FireLights(const f32 seconds, std::vector<FireLight> &out)
		{
			out.clear();
			for (uint32 i = 0; i < VolumetricSmoke::MaxClouds; i++)
			{
				const VolumetricSmoke::Cloud &c = VolumetricSmoke::GetCloud(i);
				if (!c.active || c.emission <= 0.f || c.density <= 0.f) continue;
				const Vec3 size = c.boundsMax - c.boundsMin;
				FireLight f;
				f.position = Vec3((c.boundsMin.x + c.boundsMax.x) * 0.5f, c.boundsMin.y + size.y * (c.blast > 0.5f ? 0.5f : 0.25f), (c.boundsMin.z + c.boundsMax.z) * 0.5f);
				const f32 phase = (f32)i * 1.7f;
				const f32 flicker = 0.82f + 0.1f * sinf(seconds * 13.f + phase) + 0.06f * sinf(seconds * 23.7f + phase * 2.3f) + 0.05f * sinf(seconds * 3.1f + phase * 0.7f);
				const f32 peak = std::max(c.color.x, std::max(c.color.y, c.color.z));
				const Vec3 tint = peak > 0.f ? c.color / peak : Vec3(1.f, 1.f, 1.f);
				// (a flame's light is a ~1500 K blackbody's: orange; the cloud's colour tints it further)
				const Vec3 fire(1.f, 0.42f, 0.12f);
				// (a fire's as long as it burns; a blast's a flash dying in a second or so, whatever its smoke does after)
				const f32 strength = c.emission * c.density * c.growth * (c.blast > 0.5f ? 30.f * expf(-c.age * 2.2f) : 16.f) * flicker;
				f.radiance = Vec3(fire.x * tint.x, fire.y * tint.y, fire.z * tint.z) * strength;
				f.radius = std::max(size.x, std::max(size.y, size.z)) * 3.f + 3.f;
				out.push_back(f);
			}
		}

		// std430, as lighting.glsl's Light
		struct LightData
		{
			f32 positionRange[4];
			f32 radianceType[4];
			f32 directionCosOuter[4];
			f32 cosInner[4];
		};
		const uint32 kMaxLights = 1024;
		const uint32 kMaxBones = 40960;         // (a frame's skinned draws' bones, at most: a grid of cars bent in crashes - a
		                                        // palette of some 2000 each - with the people and the drivers' bodies; 2.6 MB a frame)
		const uint32 kKeptBones = 163840;       // (and those kept from one frame to the next - bent cars', some 5400 each: thirty of them; 10 MB)
		const uint32 kLightDataSlot = (16 + kMaxLights * sizeof(LightData) + 255) / 256 * 256;     // (rounded up to 256: a dynamic offset)
		static_assert(kLightDataSlot % 256 == 0, "a light slot must be 256-byte aligned");

		// The sun's shadow: four cascades, a 2048 quadrant each of a 4096 atlas
		// (the shadow atlas: the sun's cascades in its left half, a quadrant each; the point and spot lights' tiles in its right)
		const uint32 kCascades = 4, kShadowAtlasW = 8192, kShadowAtlasH = 4096, kCascadeSize = kShadowAtlasH / 2;
		const uint32 kSoftwareRayTriangles = 1500000;     // (the most the shaders' own BVH walk is given: past it, the shadow maps and SSR)
		const uint32 kLocalTile = 512, kLocalTiles = 64, kLocalTilesAcross = (kShadowAtlasW / 2) / kLocalTile;
		// (the focus shadow - DirectionalLight::SetShadowFocus: a 2048 square of the atlas's right half, its lower left; the
		// local tiles keep its upper half while it is on - 32 of them)
		const uint32 kFocusSize = 2048, kFocusLocalTiles = 32;
		const uint32 kShadowSlots = kCascades + kLocalTiles + 1;     // (each a 256-byte slot of the shadow pass's matrices; the last the focus's)
		const uint32 kFocusSlot = kCascades + kLocalTiles;
		const uint32 kShadowDataSlot = 6144;
		// (32-bit: a cascade's depth runs from the nearest caster in the scene to the farthest - kilometres on a circuit - and
		// 16 bits of that were centimetres: a car's floor and the road under it one depth, its shadow full of holes that moved)
		const gfx::Format kShadowFormat = gfx::Format::D32F;
		struct ShadowData        // std140, as shadows.glsl's
		{
			f32 cascades[4][16];
			f32 splits[4];
			f32 params[4];
			f32 texelWorld[4];
			f32 cameraForward[4];
			f32 atlas[4];
			f32 localRect[64][4];
			f32 local[64][16];
			f32 cloudGrid[4];
			f32 reflections[4];
			f32 rain[4];
			f32 focus[16];          // world -> the focus shadow's clip space
			f32 focusParams[4];     // x: on (1) or off, y: its texel in world units
		};
		static_assert(sizeof(ShadowData) <= kShadowDataSlot, "ShadowData must fit its slot");
		struct ShadowDrawData { f32 model[16]; f32 uvTransform[4]; f32 alpha[4]; f32 skin[4]; f32 wind[4]; f32 shape[4]; };     // (as shadow.vert's)
		// (a half float's bits, of a float in its range: an instanced set's fades, two to a word - instancing.glsl)
		static uint32_t HalfBits(const f32 f)
		{
			uint32_t x; memcpy(&x, &f, 4);
			const uint32_t sign = (x >> 16) & 0x8000u;
			const int32_t e = (int32_t)((x >> 23) & 0xFF) - 127 + 15;
			if (e <= 0) return sign;
			if (e >= 31) return sign | 0x7BFFu;
			return sign | ((uint32_t)e << 10) | ((x >> 13) & 0x3FFu);
		}
		static f32 PackHalves(const f32 a, const f32 b) { const uint32_t bits = HalfBits(a) | (HalfBits(b) << 16); f32 f; memcpy(&f, &bits, 4); return f; }
		// (a plant's sway, as the material says: the same in every pass - and only what sways alike is one instanced draw)
		// (by the sway each item took of its material as the frame was prepared)
		template <class Item> static bool SameWind(const Item &a, const Item &b)
		{
			return a.wind[0] == b.wind[0] && a.wind[1] == b.wind[1] && a.wind[2] == b.wind[2] && a.wind[3] == b.wind[3];
		}

		// A sphere in the world: a local one moved and scaled by a transform
		void WorldSphere(const Vec3 &localCenter, const f32 localRadius, const Matrix &model, Vec3 &center, f32 &radius)
		{
			center = model * localCenter;
			const f32 sx = Vec3(model.m[0], model.m[1], model.m[2]).magnitude(), sy = Vec3(model.m[4], model.m[5], model.m[6]).magnitude(), sz = Vec3(model.m[8], model.m[9], model.m[10]).magnitude();
			radius = localRadius * std::max(sx, std::max(sy, sz));
		}

		// sRGB <-> linear for 8-bit mips: averaged in light, not in the encoding
		f32 SrgbByteToLinear(const uchar c) { static f32 lut[256]; static bool made = false; if (!made) { for (int i = 0; i < 256; i++) lut[i] = SrgbToLinear(i / 255.f); made = true; } return lut[c]; }
		uchar LinearToSrgbByte(const f32 v) { const f32 c = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f; return (uchar)std::max(0.f, std::min(255.f, c * 255.f + 0.5f)); }

		// The next mip of an RGBA8 image: each texel the mean of the 2x2 under it (edges clamped)
		std::vector<uchar> HalveRGBA8(const std::vector<uchar> &src, const uint32 w, const uint32 h, const bool srgb, uint32 &nw, uint32 &nh)
		{
			nw = std::max(1u, w / 2); nh = std::max(1u, h / 2);
			std::vector<uchar> dst((size_t)nw * nh * 4);
			for (uint32 y = 0; y < nh; y++)
				for (uint32 x = 0; x < nw; x++)
				{
					const uint32 x0 = std::min(x * 2, w - 1), x1 = std::min(x * 2 + 1, w - 1), y0 = std::min(y * 2, h - 1), y1 = std::min(y * 2 + 1, h - 1);
					const uchar* p[4] = { &src[((size_t)y0 * w + x0) * 4], &src[((size_t)y0 * w + x1) * 4], &src[((size_t)y1 * w + x0) * 4], &src[((size_t)y1 * w + x1) * 4] };
					uchar* o = &dst[((size_t)y * nw + x) * 4];
					for (int c = 0; c < 4; c++)
					{
						if (srgb && c < 3) o[c] = LinearToSrgbByte((SrgbByteToLinear(p[0][c]) + SrgbByteToLinear(p[1][c]) + SrgbByteToLinear(p[2][c]) + SrgbByteToLinear(p[3][c])) * 0.25f);
						else o[c] = (uchar)((p[0][c] + p[1][c] + p[2][c] + p[3][c] + 2) / 4);
					}
				}
			return dst;
		}
		static_assert(sizeof(FrameData) <= kFrameDataSlot, "FrameData must fit its slot");
		static_assert(sizeof(DrawData) <= 256, "DrawData is at most 256 bytes");

		// Interleaved as the surface pipeline reads it: position, normal, texcoord
		struct Vertex { f32 p[3], n[3], uv[2]; };
		// An instance, as the instanced pipelines read their second stream: the matrix's columns, then the tint
		struct Instance { f32 model[16]; f32 tint[4]; };
		// (the per-instance stream's layout, shared by every instanced pipeline)
		void AddInstanceStream(gfx::GraphicsPipelineDesc &p)
		{
			p.bindings.push_back({ 1, (uint16_t)sizeof(Instance), true });
			for (uint8 c = 0; c < 4; c++) p.attributes.push_back({ (uint8)(3 + c), 1, gfx::Format::RGBA32F, (uint16_t)(c * 16) });
			p.attributes.push_back({ 7, 1, gfx::Format::RGBA32F, 64 });
		}

		// Reversed Z, infinite far: depth 1 at the near plane, toward 0 far away; clip z in 0..1
		Matrix ReversedInfinitePerspective(const f32 fovYDegrees, const f32 aspect, const f32 nearZ)
		{
			const f32 f = 1.f / std::tan(fovYDegrees * (f32)PI / 360.f);
			Matrix m;
			for (int i = 0; i < 16; i++) m.m[i] = 0.f;
			m.m[0] = f / aspect;
			m.m[5] = f;
			m.m[11] = -1.f;
			m.m[14] = nearZ;
			return m;
		}

		// (reversed Z: depth 1 at nearZ, 0 at farZ; x and y by the half extents)
		Matrix ReversedOrthographic(const f32 halfWidth, const f32 halfHeight, const f32 nearZ, const f32 farZ)
		{
			Matrix m;
			for (int i = 0; i < 16; i++) m.m[i] = 0.f;
			m.m[0] = 1.f / halfWidth;
			m.m[5] = 1.f / halfHeight;
			m.m[10] = 1.f / (farZ - nearZ);
			m.m[14] = farZ / (farZ - nearZ);
			m.m[15] = 1.f;
			return m;
		}
		Matrix ProjectionFor(const View &view)
		{
			const f32 aspect = view.height ? (f32)view.width / (f32)view.height : 1.f;
			if (view.orthographic) return ReversedOrthographic(view.orthoHeight * 0.5f * aspect, view.orthoHeight * 0.5f, view.nearZ, std::max(view.farZ, view.nearZ + 0.01f));
			return ReversedInfinitePerspective(view.fovY, aspect, view.nearZ);
		}

		const VertexAttribute* FindAttribute(IGeometry* g, const char* name)
		{
			for (AttributeArray* a : g->Attributes)
				if (a)
					for (VertexAttribute* v : a->Attributes)
						if (v && v->Name == name) return v;
			return nullptr;
		}
	}

	namespace
	{
		// Drawn blended: transparent, or blending on with factors that blend (the old renderer's rule - IRenderer's
		// material state: a sprite with an alpha-cut texture is blending, not transparent)
		bool Blended(const IMaterial* m)
		{
			return m->IsTransparent() || (m->IsBlendingEnabled() && !(m->GetBlendingSFactor() == BlendFunc::Zero && m->GetBlendingDFactor() == BlendFunc::Zero));
		}
	}
	namespace { std::vector<SceneRenderer*>& LiveRenderers() { static std::vector<SceneRenderer*> live; return live; } }
	const std::vector<SceneRenderer*>& SceneRenderer::Live() { return LiveRenderers(); }

	std::vector<SceneRenderer::DebugTarget> SceneRenderer::DebugTargets() const
	{
		std::vector<DebugTarget> t;
		const uint32 w = targetWidth, h = targetHeight, hw = std::max(1u, w / 2), hh = std::max(1u, h / 2);
		auto add = [&](const char* n, const gfx::Texture x, uint32 tw, uint32 th) { if (x) t.push_back({ n, x, tw, th }); };
		add("HDR picture", hdr, w, h); add("Last frame (reflections)", hdrPrevious, w, h);
		add("Ambient occlusion", aoA, hw, hh); add("Motion (velocity)", velocityTex, w, h);
		const uint32 ow = outputWidth, oh = outputHeight;     // (the resolved picture's: more than the scene's with a render scale)
		add("Resolved picture", picture == hdr ? gfx::Texture() : picture, ow, oh);
		add("Bloom", bloom[0], std::max(1u, ow / 2), std::max(1u, oh / 2)); add("Half-size particles", particleTex, hw, hh);
		add("Temporal history A", taaTex[0], ow, oh); add("Temporal history B", taaTex[1], ow, oh);
		add("Sky view", skyView, 192, 108); add("Sky view with clouds", skyViewClouded, 192, 108); add("Transmittance", transmittance, 256, 64);
		add("Reflection probes", probeAtlas, kProbeColumns * kProbeBlockWidth, kProbeRows * kProbeBlockHeight);
		add("Clouds A", cloudTex[0], hw, hh); add("Clouds B", cloudTex[1], hw, hh); add("Clouds' shadow", cloudShadowTex, kCloudShadowSize, kCloudShadowSize);
		return t;
	}

	uint32 SceneRenderer::NewDrawGeneration() { static uint32 serial = 0; return ++serial; }
	SceneRenderer::SceneRenderer(gfx::Device* d) : device(d)
	{
		LiveRenderers().push_back(this);
		meshDrawGeneration = NewDrawGeneration();
		CreateShaders();
		if (const char* rs = getenv("PYROS_RENDER_SCALE")) SetRenderScale((f32)atof(rs));     // (to try one without the settings)

		gfx::BufferDesc fd; fd.size = kFrameDataSlot * kFrameDataSlots; fd.usage = gfx::BufUniform; fd.memory = gfx::Memory::Upload; fd.debugName = "Renderer.FrameData";
		frameData = device->CreateBuffer(fd);

		gfx::BufferDesc ld; ld.size = (uint64)kLightDataSlot * kFramesInFlight; ld.usage = gfx::BufStorage; ld.memory = gfx::Memory::Upload; ld.debugName = "Renderer.Lights";
		lightData = device->CreateBuffer(ld);

		gfx::SamplerDesc sd; sd.u = sd.v = sd.w = gfx::Address::Clamp; sd.anisotropy = 1.f;
		linearClamp = device->CreateSampler(sd);
		gfx::SamplerDesc md; md.anisotropy = 8.f;
		materialSampler = device->CreateSampler(md);
		gfx::SamplerDesc cd; cd.u = cd.v = cd.w = gfx::Address::Clamp; cd.anisotropy = 1.f; cd.mip = gfx::Filter::Nearest; cd.compare = true;
		shadowCompare = device->CreateSampler(cd);
		CreateDefaults();

		gfx::BufferDesc cb; cb.size = 256 * kShadowSlots * kFramesInFlight; cb.usage = gfx::BufUniform; cb.memory = gfx::Memory::Upload; cb.debugName = "Renderer.Cascades";
		cascadeData = device->CreateBuffer(cb);
		{
			gfx::BufferDesc bp; bp.size = ((uint64)kMaxBones * kFramesInFlight + kKeptBones) * 64; bp.usage = gfx::BufStorage; bp.memory = gfx::Memory::Upload; bp.debugName = "Renderer.Bones";
			bonePalette = device->CreateBuffer(bp);
		}
		gfx::BufferDesc sb; sb.size = kShadowDataSlot * kFramesInFlight; sb.usage = gfx::BufUniform; sb.memory = gfx::Memory::Upload; sb.debugName = "Renderer.ShadowData";
		shadowData = device->CreateBuffer(sb);
		gfx::TextureDesc at; at.width = kShadowAtlasW; at.height = kShadowAtlasH; at.format = kShadowFormat; at.usage = gfx::TexDepthTarget | gfx::TexSampled; at.debugName = "Renderer.SunShadow";
		shadowAtlas = MakeTexture(at);

		gfx::GraphicsPipelineDesc sp;
		sp.vertex = shadowVS; sp.fragment = depthOnlyFS;
		const gfx::BindingDesc shadowBones = { 3, gfx::BindingKind::StorageRead, true, false };     // (the skinned's bones; every shadow group has it)
		sp.material = { { 0, gfx::BindingKind::Uniform, true, false, false, true }, shadowBones };
		sp.drawDataBytes = sizeof(ShadowDrawData);
		sp.bindings = { { 0, (uint16_t)sizeof(Vertex), false } };
		sp.attributes = { { 0, 0, gfx::Format::RGB32F, 0 } };
		sp.cull = gfx::Cull::None;            // (both faces: thin and open meshes cast too; the bias is in the pipeline)
		sp.depthTest = sp.depthWrite = true; sp.depthCompare = gfx::Compare::GreaterEqual;
		// (reversed Z: the light's side is the larger depth - a caster is pushed the other way, away from it,
		// so a lit surface's own depth stays at or above what the map holds)
		sp.depthBiasConstant = -2.f; sp.depthBiasSlope = -2.5f;
		sp.colorCount = 0; sp.depthFormat = kShadowFormat;
		sp.debugName = "Renderer.SunShadow";
		shadowPipeline = device->CreatePipeline(sp);
		{
			// (a cascade's or a tile's square of the atlas cleared before it is drawn again: one triangle at the far depth)
			gfx::GraphicsPipelineDesc cp;
			cp.vertex = fullscreenVS; cp.fragment = depthOnlyFS; cp.cull = gfx::Cull::None;
			cp.material = sp.material; cp.drawDataBytes = sp.drawDataBytes;     // (as the casters' pipeline: its group and a draw's data bound the same way)
			cp.depthTest = cp.depthWrite = true; cp.depthCompare = gfx::Compare::Always;
			cp.colorCount = 0; cp.depthFormat = kShadowFormat; cp.debugName = "Renderer.ShadowClear";
			shadowClearPipeline = device->CreatePipeline(cp);
			// (and another renderer's tiles copied in: SetShadowLender)
			gfx::GraphicsPipelineDesc cc;
			cc.vertex = fullscreenVS; cc.fragment = depthCopyFS; cc.cull = gfx::Cull::None;
			cc.material = { { 0, gfx::BindingKind::Uniform, true, false, false, true }, { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::Sampler, false, true } };
			cc.depthTest = cc.depthWrite = true; cc.depthCompare = gfx::Compare::Always;
			cc.colorCount = 0; cc.depthFormat = kShadowFormat; cc.debugName = "Renderer.ShadowCopy";
			shadowCopyPipeline = device->CreatePipeline(cc);
		}
		{
			// (skinned casters: their bones' stream too, at vertex binding 2)
			gfx::GraphicsPipelineDesc ss = sp;
			ss.vertex = shadowSkinVS; ss.bindings.push_back({ 2, 32, false });
			ss.attributes.push_back({ 8, 2, gfx::Format::RGBA32F, 0 }); ss.attributes.push_back({ 9, 2, gfx::Format::RGBA32F, 16 });
			ss.debugName = "Renderer.SunShadow (skinned)";
			shadowSkinPipeline = device->CreatePipeline(ss);
		}
		sp.vertex = shadowInstVS; AddInstanceStream(sp); sp.debugName = "Renderer.SunShadow (instanced)";
		shadowInstPipeline = device->CreatePipeline(sp);
		// (alpha-cut casters: the texcoord in too, and the base colour map and its sampler for the fragment stage)
		sp.vertex = shadowAlphaVS; sp.fragment = shadowAlphaFS;
		sp.material = { { 0, gfx::BindingKind::Uniform, true, false, false, true }, { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::Sampler, false, true }, shadowBones };
		sp.bindings = { { 0, (uint16_t)sizeof(Vertex), false } };
		sp.attributes = { { 0, 0, gfx::Format::RGB32F, 0 }, { 2, 0, gfx::Format::RG32F, 24 } };
		sp.debugName = "Renderer.SunShadow (alpha)";
		shadowAlphaPipeline = device->CreatePipeline(sp);
		{
			gfx::GraphicsPipelineDesc ss = sp;
			ss.vertex = shadowSkinAlphaVS; ss.bindings.push_back({ 2, 32, false });
			ss.attributes.push_back({ 8, 2, gfx::Format::RGBA32F, 0 }); ss.attributes.push_back({ 9, 2, gfx::Format::RGBA32F, 16 });
			ss.debugName = "Renderer.SunShadow (skinned, alpha)";
			shadowSkinAlphaPipeline = device->CreatePipeline(ss);
		}
		sp.vertex = shadowInstAlphaVS; AddInstanceStream(sp); sp.debugName = "Renderer.SunShadow (instanced, alpha)";
		shadowInstAlphaPipeline = device->CreatePipeline(sp);
		CreateSky();
		CreateClouds();
		CreateAO();
		CreatePost();
		CreateParticles();
		{
			gfx::GraphicsPipelineDesc u;
			u.vertex = uiVS; u.fragment = uiFS;
			u.material = { { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::Sampler, false, true } };
			u.drawDataBytes = sizeof(UIDrawData);
			u.bindings = { { 0, (uint16_t)sizeof(Vertex), false }, { 1, 16, false } };
			u.attributes = { { 0, 0, gfx::Format::RGB32F, 0 }, { 1, 0, gfx::Format::RGB32F, 12 }, { 2, 0, gfx::Format::RG32F, 24 }, { 3, 1, gfx::Format::RGBA32F, 0 } };
			u.cull = gfx::Cull::None; u.depthTest = u.depthWrite = false;
			u.colorCount = 1; u.colorFormats[0] = gfx::Format::Unknown; u.blend[0] = gfx::Blend::Alpha;     // (the backbuffer's own)
			u.debugName = "Renderer.UI";
			uiPipeline = device->CreatePipeline(u);
			u.colorFormats[0] = kHdrFormat; u.depthFormat = kDepthFormat; u.samples = kSceneSamples;
			u.depthTest = true; u.depthWrite = false; u.depthCompare = gfx::Compare::GreaterEqual;
			u.debugName = "Renderer.WorldText";
			worldTextPipeline = device->CreatePipeline(u);
		}
		gfx::BufferDesc mp; mp.size = (uint64)kMaterialParamsSlot * kFramesInFlight; mp.usage = gfx::BufUniform; mp.memory = gfx::Memory::Upload; mp.debugName = "Renderer.MaterialParams";
		materialParams = device->CreateBuffer(mp);

		gfx::GraphicsPipelineDesc tp;
		tp.vertex = fullscreenVS; tp.fragment = tonemapFS;
		tp.material = { { 0, gfx::BindingKind::Uniform, true, true, false, true }, { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::Sampler, false, true },
			{ 3, gfx::BindingKind::Texture2D, false, true }, { 4, gfx::BindingKind::Texture2D, false, true }, { 5, gfx::BindingKind::DepthTexture, false, true },
			{ 6, gfx::BindingKind::Texture2D, false, true } };
		tp.cull = gfx::Cull::None; tp.depthTest = tp.depthWrite = false;
		tp.drawDataBytes = 208;     // (the grade, the bloom's share and threshold - tonemap.frag's DrawData)
		tp.colorCount = 1; tp.colorFormats[0] = gfx::Format::Unknown;     // (the backbuffer's own)
		tp.debugName = "Renderer.Tonemap";
		tonemapPipeline = device->CreatePipeline(tp);
		// (the same into a texture - the picture in display terms, for the scene's asset effects - and that brought to the screen)
		tp.colorFormats[0] = kHdrFormat; tp.debugName = "Renderer.Tonemap (to display)";
		tonemapToDisplayPipeline = device->CreatePipeline(tp);
		{
			gfx::GraphicsPipelineDesc pr;
			pr.vertex = fullscreenVS; pr.fragment = presentFS; pr.cull = gfx::Cull::None; pr.depthTest = pr.depthWrite = false;
			pr.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::Sampler, false, true } };
			pr.colorCount = 1; pr.colorFormats[0] = gfx::Format::Unknown; pr.debugName = "Renderer.Present";
			presentPipeline = device->CreatePipeline(pr);
		}
	}

	SceneRenderer::~SceneRenderer()
	{
		SetRenderThread(false);     // (its last frame finished, its thread gone)
		// (the views that drew with this one's meshes and textures: on their own from here)
		for (SceneRenderer* r : std::vector<SceneRenderer*>(Live())) if (r != this && r->shareFrom == this) { r->ForgetScene(); r->shareFrom = nullptr; }
		{ std::vector<SceneRenderer*> &live = LiveRenderers(); live.erase(std::remove(live.begin(), live.end(), this), live.end()); }
		probeRenderer.reset();
		for (gfx::Texture t : { giIrradiance, giVisibility, giProbes, giRadiance }) if (t) device->Destroy(t);
		if (probeFilterGroup) device->Destroy(probeFilterGroup);
		for (gfx::Texture t : { probeAtlas, probeFaceLdr, probeFaces[0], probeFaces[1], probeFaces[2], probeFaces[3], probeFaces[4], probeFaces[5] }) if (t) device->Destroy(t);
		for (std::unordered_map<IGeometry*, MeshGpu>::iterator i = meshes.begin(); i != meshes.end(); ++i)
		{
			device->Destroy(i->second.vertices);
			device->Destroy(i->second.indices);
			if (i->second.colors) device->Destroy(i->second.colors);
			if (i->second.skin) device->Destroy(i->second.skin);
			if (i->second.sided) device->Destroy(i->second.sided);
			if (i->second.chunked) device->Destroy(i->second.chunked);
			if (i->second.sidedChunked) device->Destroy(i->second.sidedChunked);
		}
		for (std::map<std::array<uint32_t, 5>, gfx::BindGroup>::iterator i = surfaceGroups.begin(); i != surfaceGroups.end(); ++i) device->Destroy(i->second);
		for (std::map<std::pair<Texture*, bool>, TextureGpu>::iterator i = textures.begin(); i != textures.end(); ++i) { if (i->second.texture) device->Destroy(i->second.texture); if (i->second.placeholder) device->Destroy(i->second.placeholder); }
		device->Destroy(white); device->Destroy(flatNormal);
		DropInstances();
		device->Destroy(lightData);
		device->Destroy(cascadeData); device->Destroy(shadowData); device->Destroy(shadowAtlas);
		if (shadowGroup) device->Destroy(shadowGroup);
		for (std::map<uint32_t, gfx::BindGroup>::iterator i = shadowAlphaGroups.begin(); i != shadowAlphaGroups.end(); ++i) device->Destroy(i->second);
		for (std::map<uint32_t, gfx::BindGroup>::iterator i = depthAlphaGroups.begin(); i != depthAlphaGroups.end(); ++i) device->Destroy(i->second);
		for (std::pair<const std::pair<uint32_t, uint32_t>, gfx::BindGroup> &g : impostorDepthGroups) if (g.second) device->Destroy(g.second);
		for (std::map<uint32_t, gfx::BindGroup>::iterator i = particleGroups.begin(); i != particleGroups.end(); ++i) device->Destroy(i->second);
		for (std::map<uint32_t, gfx::BindGroup>::iterator i = uiGroups.begin(); i != uiGroups.end(); ++i) device->Destroy(i->second);
		if (batchRing) device->Destroy(batchRing);
		device->Destroy(particleRing);
		for (gfx::Texture t : { smokeTex, smokeReflectTex, beamsTex }) if (t) device->Destroy(t);
		for (gfx::BindGroup g : { beamsGroup, beamsCompositeGroup }) if (g) device->Destroy(g);
		if (fluidsShared && fluidsShared.use_count() == 1) fluidsShared->Destroy();
		fluidsShared.reset(); fluidsP = nullptr;
		if (smokeData) device->Destroy(smokeData);
		for (gfx::BindGroup g : { smokeGroup, smokeCompositeGroup }) if (g) device->Destroy(g);
		for (std::unordered_map<ParticleSystem*, GpuParticles>::iterator i = gpuParticles.begin(); i != gpuParticles.end(); ++i) ForgetGpuParticles(i->second);
		gpuParticles.clear();
		ForgetRayTracing();
		device->Destroy(materialParams);
		for (std::map<CustomShaderMaterial*, CustomGroup>::iterator i = customGroups.begin(); i != customGroups.end(); ++i) if (i->second.group) device->Destroy(i->second.group);
		for (gfx::BindGroup g : { transmittanceGroup, skyViewGroup, skyGroup, skyShGroup, skyShSumGroup }) if (g) device->Destroy(g);
		for (gfx::BindGroup g : { cloudsGroup[0], cloudsGroup[1], skyGroups[0], skyGroups[1] }) if (g) device->Destroy(g);
		for (gfx::Texture t : { cloudNoise, cloudTex[0], cloudTex[1] }) if (t) device->Destroy(t);
		if (cloudsDomeGroup) device->Destroy(cloudsDomeGroup);
		for (gfx::BindGroup g : taaGroups) if (g) device->Destroy(g);
		for (gfx::Texture t : taaTex) if (t) device->Destroy(t);
		if (skyboxGroup) device->Destroy(skyboxGroup);
		if (skyboxTableGroup) device->Destroy(skyboxTableGroup);
		if (overlayGroup) device->Destroy(overlayGroup);
		if (overlayRing) device->Destroy(overlayRing);
		if (skyboxTex) device->Destroy(skyboxTex);
		if (particleTex) device->Destroy(particleTex);
		if (particleCompositeGroup) device->Destroy(particleCompositeGroup);
		if (particleFullTex) device->Destroy(particleFullTex);
		if (particleFullCompositeGroup) device->Destroy(particleFullCompositeGroup);
		if (mirrorTex) device->Destroy(mirrorTex);
		if (mirrorDepth) device->Destroy(mirrorDepth);
		if (ssprGroup) device->Destroy(ssprGroup);
		if (taaData) device->Destroy(taaData);
		if (bonePalette) device->Destroy(bonePalette);
		if (velocityTex) device->Destroy(velocityTex);
		if (skyViewClouded) device->Destroy(skyViewClouded);
		device->Destroy(transmittance); device->Destroy(skyView); device->Destroy(skySH); device->Destroy(skySHPartial); device->Destroy(skyData);
		for (gfx::BindGroup g : { depthGroup, depthTilesGroup, gtaoGroup, aoBlurGroupH, aoBlurGroupV }) if (g) device->Destroy(g);
		for (gfx::Texture t : { prepassDepth, aoA, aoB }) if (t) device->Destroy(t);
		for (uint32 i = 0; i < kBloomLevels; i++) { if (bloom[i]) device->Destroy(bloom[i]); if (bloomDownGroup[i]) device->Destroy(bloomDownGroup[i]); if (bloomUpGroup[i]) device->Destroy(bloomUpGroup[i]); }
		for (gfx::Texture t : { lum64, lum16, lum4, lum1, exposureTex[0], exposureTex[1] }) if (t) device->Destroy(t);
		for (gfx::BindGroup g : { lumGroup, reduceGroup[0], reduceGroup[1], reduceGroup[2], adaptGroup[0], adaptGroup[1], tonemapGroups[0], tonemapGroups[1] }) if (g) device->Destroy(g);
		if (hdrPrevious) device->Destroy(hdrPrevious);
		if (hdr) device->Destroy(hdr);
		if (depth) device->Destroy(depth);
		if (msaaColor) device->Destroy(msaaColor);
		device->Destroy(frameData);
	}

	void SceneRenderer::CreateShaders()
	{
		gfx::ShaderDesc s;
		s.stage = gfx::Stage::Vertex; s.spirv = kSurfaceVert; s.spirvWords = sizeof(kSurfaceVert) / 4; PYROS_WGSL(s, kSurfaceVert); s.debugName = "surface.vert";
		surfaceVS = device->CreateShader(s);
		s.stage = gfx::Stage::Fragment; s.spirv = kSurfaceFrag; s.spirvWords = sizeof(kSurfaceFrag) / 4; PYROS_WGSL(s, kSurfaceFrag); s.debugName = "surface.frag";
		surfaceFS = device->CreateShader(s);
		s.stage = gfx::Stage::Vertex; s.spirv = kFullscreenVert; s.spirvWords = sizeof(kFullscreenVert) / 4; PYROS_WGSL(s, kFullscreenVert); s.debugName = "fullscreen.vert";
		fullscreenVS = device->CreateShader(s);
		s.stage = gfx::Stage::Fragment; s.spirv = kTonemapFrag; s.spirvWords = sizeof(kTonemapFrag) / 4; PYROS_WGSL(s, kTonemapFrag); s.debugName = "tonemap.frag";
		tonemapFS = device->CreateShader(s);
		s.stage = gfx::Stage::Vertex; s.spirv = kShadowVert; s.spirvWords = sizeof(kShadowVert) / 4; PYROS_WGSL(s, kShadowVert); s.debugName = "shadow.vert";
		shadowVS = device->CreateShader(s);
		s.spirv = kSurfaceVertInstanced; s.spirvWords = sizeof(kSurfaceVertInstanced) / 4; PYROS_WGSL(s, kSurfaceVertInstanced); s.debugName = "surface.vert (instanced)"; surfaceInstVS = device->CreateShader(s);
		s.spirv = kSurfaceVertImpostor; s.spirvWords = sizeof(kSurfaceVertImpostor) / 4; PYROS_WGSL(s, kSurfaceVertImpostor); s.debugName = "surface.vert (impostor)"; surfaceImpostorVS = device->CreateShader(s);
		s.spirv = kSurfaceVertImpostorPlain; s.spirvWords = sizeof(kSurfaceVertImpostorPlain) / 4; PYROS_WGSL(s, kSurfaceVertImpostorPlain); s.debugName = "surface.vert (impostor, one object)"; surfaceImpostorPlainVS = device->CreateShader(s);
		s.spirv = kSsprVert; s.spirvWords = sizeof(kSsprVert) / 4; PYROS_WGSL(s, kSsprVert); s.debugName = "sspr.vert"; ssprVS = device->CreateShader(s);
		s.spirv = kDepthVertInstanced; s.spirvWords = sizeof(kDepthVertInstanced) / 4; PYROS_WGSL(s, kDepthVertInstanced); s.debugName = "depth.vert (instanced)"; depthInstVS = device->CreateShader(s);
		s.spirv = kDepthVertAlpha; s.spirvWords = sizeof(kDepthVertAlpha) / 4; PYROS_WGSL(s, kDepthVertAlpha); s.debugName = "depth.vert (alpha)"; depthAlphaVS = device->CreateShader(s);
		s.spirv = kDepthVertInstancedAlpha; s.spirvWords = sizeof(kDepthVertInstancedAlpha) / 4; PYROS_WGSL(s, kDepthVertInstancedAlpha); s.debugName = "depth.vert (instanced, alpha)"; depthInstAlphaVS = device->CreateShader(s);
		{
			gfx::ShaderDesc f = s; f.stage = gfx::Stage::Fragment;
			f.spirv = kDepthAlphaFrag; f.spirvWords = sizeof(kDepthAlphaFrag) / 4; PYROS_WGSL(f, kDepthAlphaFrag); f.debugName = "depthalpha.frag"; depthAlphaFS = device->CreateShader(f);
			f.spirv = kAlphaCutFrag; f.spirvWords = sizeof(kAlphaCutFrag) / 4; PYROS_WGSL(f, kAlphaCutFrag); f.debugName = "alphacut.frag"; alphaCutFS = device->CreateShader(f);
			f.spirv = kSurfaceFragNoCut; f.spirvWords = sizeof(kSurfaceFragNoCut) / 4; PYROS_WGSL(f, kSurfaceFragNoCut); f.debugName = "surface.frag (no cut)"; surfaceNoCutFS = device->CreateShader(f);
			f.spirv = kSurfaceFragGrass; f.spirvWords = sizeof(kSurfaceFragGrass) / 4; PYROS_WGSL(f, kSurfaceFragGrass); f.debugName = "surface.frag (grass)"; surfaceGrassFS = device->CreateShader(f);
		}
		s.spirv = kShadowVertInstanced; s.spirvWords = sizeof(kShadowVertInstanced) / 4; PYROS_WGSL(s, kShadowVertInstanced); s.debugName = "shadow.vert (instanced)"; shadowInstVS = device->CreateShader(s);
		s.spirv = kShadowVertAlpha; s.spirvWords = sizeof(kShadowVertAlpha) / 4; PYROS_WGSL(s, kShadowVertAlpha); s.debugName = "shadow.vert (alpha)"; shadowAlphaVS = device->CreateShader(s);
		s.spirv = kShadowVertInstancedAlpha; s.spirvWords = sizeof(kShadowVertInstancedAlpha) / 4; PYROS_WGSL(s, kShadowVertInstancedAlpha); s.debugName = "shadow.vert (instanced, alpha)"; shadowInstAlphaVS = device->CreateShader(s);
		s.stage = gfx::Stage::Fragment; s.spirv = kShadowAlphaFrag; s.spirvWords = sizeof(kShadowAlphaFrag) / 4; PYROS_WGSL(s, kShadowAlphaFrag); s.debugName = "shadowalpha.frag"; shadowAlphaFS = device->CreateShader(s);
		s.spirv = kParticleFrag; s.spirvWords = sizeof(kParticleFrag) / 4; PYROS_WGSL(s, kParticleFrag); s.debugName = "particle.frag"; particleFS = device->CreateShader(s);
		s.stage = gfx::Stage::Vertex; s.spirv = kParticleVert; s.spirvWords = sizeof(kParticleVert) / 4; PYROS_WGSL(s, kParticleVert); s.debugName = "particle.vert"; particleVS = device->CreateShader(s);
		s.spirv = kUIVert; s.spirvWords = sizeof(kUIVert) / 4; PYROS_WGSL(s, kUIVert); s.debugName = "ui.vert"; uiVS = device->CreateShader(s);
		s.stage = gfx::Stage::Fragment; s.spirv = kUIFrag; s.spirvWords = sizeof(kUIFrag) / 4; PYROS_WGSL(s, kUIFrag); s.debugName = "ui.frag"; uiFS = device->CreateShader(s);
		s.stage = gfx::Stage::Fragment; s.spirv = kDepthOnlyFrag; s.spirvWords = sizeof(kDepthOnlyFrag) / 4; PYROS_WGSL(s, kDepthOnlyFrag); s.debugName = "depthonly.frag";
		depthOnlyFS = device->CreateShader(s);
		s.spirv = kTransmittanceFrag; s.spirvWords = sizeof(kTransmittanceFrag) / 4; PYROS_WGSL(s, kTransmittanceFrag); s.debugName = "transmittance.frag";
		transmittanceFS = device->CreateShader(s);
		s.spirv = kSkyViewFrag; s.spirvWords = sizeof(kSkyViewFrag) / 4; PYROS_WGSL(s, kSkyViewFrag); s.debugName = "skyview.frag";
		skyViewFS = device->CreateShader(s);
		s.spirv = kSkyFrag; s.spirvWords = sizeof(kSkyFrag) / 4; PYROS_WGSL(s, kSkyFrag); s.debugName = "sky.frag";
		skyFS = device->CreateShader(s);
		s.spirv = kCloudsFrag; s.spirvWords = sizeof(kCloudsFrag) / 4; PYROS_WGSL(s, kCloudsFrag); s.debugName = "clouds.frag"; cloudsFS = device->CreateShader(s);
		s.spirv = kCloudsDomeFrag; s.spirvWords = sizeof(kCloudsDomeFrag) / 4; PYROS_WGSL(s, kCloudsDomeFrag); s.debugName = "clouds.frag (dome)"; cloudsDomeFS = device->CreateShader(s);
		s.spirv = kCloudShadowFrag; s.spirvWords = sizeof(kCloudShadowFrag) / 4; PYROS_WGSL(s, kCloudShadowFrag); s.debugName = "cloudshadow.frag"; cloudShadowFS = device->CreateShader(s);
		s.spirv = kTaaFrag; s.spirvWords = sizeof(kTaaFrag) / 4; PYROS_WGSL(s, kTaaFrag); s.debugName = "taa.frag"; taaFS = device->CreateShader(s);
		s.spirv = kPostFrag; s.spirvWords = sizeof(kPostFrag) / 4; PYROS_WGSL(s, kPostFrag); s.debugName = "post.frag"; postFS = device->CreateShader(s);
		s.spirv = kSmokeFrag; s.spirvWords = sizeof(kSmokeFrag) / 4; PYROS_WGSL(s, kSmokeFrag); s.debugName = "smoke.frag"; smokeFS = device->CreateShader(s);
		s.spirv = kFxaaFrag; s.spirvWords = sizeof(kFxaaFrag) / 4; PYROS_WGSL(s, kFxaaFrag); s.debugName = "fxaa.frag"; fxaaFS = device->CreateShader(s);
		s.spirv = kPresentFrag; s.spirvWords = sizeof(kPresentFrag) / 4; PYROS_WGSL(s, kPresentFrag); s.debugName = "present.frag"; presentFS = device->CreateShader(s);
		s.spirv = kDepthCopyFrag; s.spirvWords = sizeof(kDepthCopyFrag) / 4; PYROS_WGSL(s, kDepthCopyFrag); s.debugName = "depthcopy.frag"; depthCopyFS = device->CreateShader(s);
		s.spirv = kSceneDepthFrag; s.spirvWords = sizeof(kSceneDepthFrag) / 4; PYROS_WGSL(s, kSceneDepthFrag); s.debugName = "scenedepth.frag"; sceneDepthFS = device->CreateShader(s);
		s.spirv = kSurfaceFragImpostor; s.spirvWords = sizeof(kSurfaceFragImpostor) / 4; PYROS_WGSL(s, kSurfaceFragImpostor); s.debugName = "surface.frag (impostor)"; surfaceImpostorFS = device->CreateShader(s);
		s.spirv = kBeamsFrag; s.spirvWords = sizeof(kBeamsFrag) / 4; PYROS_WGSL(s, kBeamsFrag); s.debugName = "beams.frag"; beamsFS = device->CreateShader(s);
		s.spirv = kBeamsCompositeFrag; s.spirvWords = sizeof(kBeamsCompositeFrag) / 4; PYROS_WGSL(s, kBeamsCompositeFrag); s.debugName = "beamscomposite.frag"; beamsCompositeFS = device->CreateShader(s);
		s.spirv = kSmokeCompositeFrag; s.spirvWords = sizeof(kSmokeCompositeFrag) / 4; PYROS_WGSL(s, kSmokeCompositeFrag); s.debugName = "smokecomposite.frag"; smokeCompositeFS = device->CreateShader(s);
		s.spirv = kRtShadowFrag; s.spirvWords = sizeof(kRtShadowFrag) / 4; PYROS_WGSL(s, kRtShadowFrag); s.debugName = "rtshadow.frag"; rtShadowFS = device->CreateShader(s);
		s.spirv = kRtReflectFrag; s.spirvWords = sizeof(kRtReflectFrag) / 4; PYROS_WGSL(s, kRtReflectFrag); s.debugName = "rtreflect.frag"; rtReflectFS = device->CreateShader(s);
#if !defined(__EMSCRIPTEN__)
		if (device->Caps().rayQuery)
		{
			gfx::ShaderDesc q = s; q.wgsl = nullptr;
			q.spirv = kRtShadowRQFrag; q.spirvWords = sizeof(kRtShadowRQFrag) / 4; q.debugName = "rtshadow.frag (ray queries)"; rtShadowRQFS = device->CreateShader(q);
			q.spirv = kRtReflectRQFrag; q.spirvWords = sizeof(kRtReflectRQFrag) / 4; q.debugName = "rtreflect.frag (ray queries)"; rtReflectRQFS = device->CreateShader(q);
		}
#endif
		{
			gfx::ShaderDesc c = s; c.stage = gfx::Stage::Compute; c.spirv = kParticleSimComp; c.spirvWords = sizeof(kParticleSimComp) / 4; PYROS_WGSL(c, kParticleSimComp);
			c.debugName = "particle_sim.comp"; particleSimCS = device->CreateShader(c);
			c.spirv = kFluidComp; c.spirvWords = sizeof(kFluidComp) / 4; PYROS_WGSL(c, kFluidComp);
			c.debugName = "fluid.comp"; fluidCS = device->CreateShader(c);
			c.spirv = kInstanceCullComp; c.spirvWords = sizeof(kInstanceCullComp) / 4; PYROS_WGSL(c, kInstanceCullComp);
			c.debugName = "instance_cull.comp"; instanceCullCS = device->CreateShader(c);
			c.spirv = kDepthTilesComp; c.spirvWords = sizeof(kDepthTilesComp) / 4; PYROS_WGSL(c, kDepthTilesComp);
			c.debugName = "depth_tiles.comp"; depthTilesCS = device->CreateShader(c);
		}
		s.spirv = kParticleFragHalf; s.spirvWords = sizeof(kParticleFragHalf) / 4; PYROS_WGSL(s, kParticleFragHalf); s.debugName = "particle.frag (half)"; particleHalfFS = device->CreateShader(s);
		s.spirv = kParticleFragScreen; s.spirvWords = sizeof(kParticleFragScreen) / 4; PYROS_WGSL(s, kParticleFragScreen); s.debugName = "particle.frag (screen)"; particleScreenFS = device->CreateShader(s);
		s.spirv = kSsprFrag; s.spirvWords = sizeof(kSsprFrag) / 4; PYROS_WGSL(s, kSsprFrag); s.debugName = "sspr.frag"; ssprFS = device->CreateShader(s);
		s.spirv = kParticleCompositeFrag; s.spirvWords = sizeof(kParticleCompositeFrag) / 4; PYROS_WGSL(s, kParticleCompositeFrag); s.debugName = "particlecomposite.frag"; particleCompositeFS = device->CreateShader(s);
		s.spirv = kSkyboxFrag; s.spirvWords = sizeof(kSkyboxFrag) / 4; PYROS_WGSL(s, kSkyboxFrag); s.debugName = "skybox.frag"; skyboxFS = device->CreateShader(s);
		s.spirv = kSkyboxTableFrag; s.spirvWords = sizeof(kSkyboxTableFrag) / 4; PYROS_WGSL(s, kSkyboxTableFrag); s.debugName = "skyboxtable.frag"; skyboxTableFS = device->CreateShader(s);
		s.stage = gfx::Stage::Vertex; s.spirv = kOverlayVert; s.spirvWords = sizeof(kOverlayVert) / 4; PYROS_WGSL(s, kOverlayVert); s.debugName = "overlay.vert"; overlayVS = device->CreateShader(s);
		s.stage = gfx::Stage::Fragment; s.spirv = kOverlayFrag; s.spirvWords = sizeof(kOverlayFrag) / 4; PYROS_WGSL(s, kOverlayFrag); s.debugName = "overlay.frag"; overlayFS = device->CreateShader(s);
		s.stage = gfx::Stage::Vertex;
		s.spirv = kSurfaceVertSkinned; s.spirvWords = sizeof(kSurfaceVertSkinned) / 4; PYROS_WGSL(s, kSurfaceVertSkinned); s.debugName = "surface.vert (skinned)"; surfaceSkinVS = device->CreateShader(s);
		s.spirv = kSurfaceVertColor; s.spirvWords = sizeof(kSurfaceVertColor) / 4; PYROS_WGSL(s, kSurfaceVertColor); s.debugName = "surface.vert (vertex colour)"; surfaceColorVS = device->CreateShader(s);
		s.spirv = kSurfaceVertInstColor; s.spirvWords = sizeof(kSurfaceVertInstColor) / 4; PYROS_WGSL(s, kSurfaceVertInstColor); s.debugName = "surface.vert (instanced, vertex colour)"; surfaceInstColorVS = device->CreateShader(s);
		s.spirv = kDepthVertSkinned; s.spirvWords = sizeof(kDepthVertSkinned) / 4; PYROS_WGSL(s, kDepthVertSkinned); s.debugName = "depth.vert (skinned)"; depthSkinVS = device->CreateShader(s);
		s.spirv = kShadowVertSkinned; s.spirvWords = sizeof(kShadowVertSkinned) / 4; PYROS_WGSL(s, kShadowVertSkinned); s.debugName = "shadow.vert (skinned)"; shadowSkinVS = device->CreateShader(s);
		s.spirv = kShadowVertSkinnedAlpha; s.spirvWords = sizeof(kShadowVertSkinnedAlpha) / 4; PYROS_WGSL(s, kShadowVertSkinnedAlpha); s.debugName = "shadow.vert (skinned, alpha)"; shadowSkinAlphaVS = device->CreateShader(s);
		s.stage = gfx::Stage::Fragment;
		s.spirv = kVelocityFrag; s.spirvWords = sizeof(kVelocityFrag) / 4; PYROS_WGSL(s, kVelocityFrag); s.debugName = "velocity.frag"; velocityFS = device->CreateShader(s);
		s.spirv = kNoVelocityFrag; s.spirvWords = sizeof(kNoVelocityFrag) / 4; PYROS_WGSL(s, kNoVelocityFrag); s.debugName = "novelocity.frag"; noVelocityFS = device->CreateShader(s);
		s.spirv = kImpostorDepthFrag; s.spirvWords = sizeof(kImpostorDepthFrag) / 4; PYROS_WGSL(s, kImpostorDepthFrag); s.debugName = "impostordepth.frag"; impostorDepthFS = device->CreateShader(s);
		{
			gfx::TextureDesc sd; sd.width = sd.height = 1; sd.format = kDepthFormat; sd.usage = gfx::TexDepthTarget | gfx::TexSampled; sd.debugName = "Renderer.StandInDepth";
			standInDepth = MakeTexture(sd);
		}
		s.spirv = kSkyShFrag; s.spirvWords = sizeof(kSkyShFrag) / 4; PYROS_WGSL(s, kSkyShFrag); s.debugName = "skysh.frag";
		skyShFS = device->CreateShader(s);
		s.spirv = kGtaoFrag; s.spirvWords = sizeof(kGtaoFrag) / 4; PYROS_WGSL(s, kGtaoFrag); s.debugName = "gtao.frag";
		gtaoFS = device->CreateShader(s);
		s.spirv = kAoBlurFrag; s.spirvWords = sizeof(kAoBlurFrag) / 4; PYROS_WGSL(s, kAoBlurFrag); s.debugName = "aoblur.frag";
		aoBlurFS = device->CreateShader(s);
		s.spirv = kSkyShSumFrag; s.spirvWords = sizeof(kSkyShSumFrag) / 4; PYROS_WGSL(s, kSkyShSumFrag); s.debugName = "skyshsum.frag";
		skyShSumFS = device->CreateShader(s);
		s.spirv = kBloomDownFrag; s.spirvWords = sizeof(kBloomDownFrag) / 4; PYROS_WGSL(s, kBloomDownFrag); s.debugName = "bloomdown.frag"; bloomDownFS = device->CreateShader(s);
		s.spirv = kViewMipFrag; s.spirvWords = sizeof(kViewMipFrag) / 4; PYROS_WGSL(s, kViewMipFrag); s.debugName = "viewmip.frag"; viewMipFS = device->CreateShader(s);
		s.spirv = kProbeFilterFrag; s.spirvWords = sizeof(kProbeFilterFrag) / 4; PYROS_WGSL(s, kProbeFilterFrag); s.debugName = "probefilter.frag"; probeFilterFS = device->CreateShader(s);
		s.spirv = kBloomUpFrag; s.spirvWords = sizeof(kBloomUpFrag) / 4; PYROS_WGSL(s, kBloomUpFrag); s.debugName = "bloomup.frag"; bloomUpFS = device->CreateShader(s);
		s.spirv = kLuminanceFrag; s.spirvWords = sizeof(kLuminanceFrag) / 4; PYROS_WGSL(s, kLuminanceFrag); s.debugName = "luminance.frag"; luminanceFS = device->CreateShader(s);
		s.spirv = kReduce4Frag; s.spirvWords = sizeof(kReduce4Frag) / 4; PYROS_WGSL(s, kReduce4Frag); s.debugName = "reduce4.frag"; reduceFS = device->CreateShader(s);
		s.spirv = kAdaptFrag; s.spirvWords = sizeof(kAdaptFrag) / 4; PYROS_WGSL(s, kAdaptFrag); s.debugName = "adapt.frag"; adaptFS = device->CreateShader(s);
		s.stage = gfx::Stage::Vertex; s.spirv = kDepthVert; s.spirvWords = sizeof(kDepthVert) / 4; PYROS_WGSL(s, kDepthVert); s.debugName = "depth.vert";
		depthVS = device->CreateShader(s);
	}

	void SceneRenderer::CreateDefaults()
	{
		const uchar w[4] = { 255, 255, 255, 255 }, n[4] = { 128, 128, 255, 255 };
		gfx::TextureDesc t; t.format = gfx::Format::RGBA8; t.usage = gfx::TexSampled;
		gfx::TextureData d; d.size = 4;
		d.bytes = w; t.debugName = "Renderer.White"; white = MakeTexture(t, &d, 1);
		d.bytes = n; t.debugName = "Renderer.FlatNormal"; flatNormal = MakeTexture(t, &d, 1);
	}

	namespace { std::unordered_map<const Texture*, gfx::Texture>& ViewTextures() { static std::unordered_map<const Texture*, gfx::Texture> all; return all; } }
	// (bumped whenever a SceneView's picture is another texture - remade at a new size, its mips shown: the groups made
	// with the old one made again. A mesh's group was made once, and a dash screen showed the first picture for good)
	namespace { std::atomic<uint32> g_viewTexGen(1); }

	void SceneRenderer::SetViewTexture(const Texture* texture, const gfx::Texture picture)
	{
		if (picture) ViewTextures()[texture] = picture; else ViewTextures().erase(texture);
		g_viewTexGen++;
	}

	void SceneRenderer::SetShareFrom(SceneRenderer* owner)
	{
		if (owner && owner->shareFrom) owner = owner->shareFrom;
		if (owner == this || (owner && owner->device != device)) owner = nullptr;
		static const bool off = getenv("PYROS_SHARE_OFF") != nullptr;
		if (off) owner = nullptr;
		if (owner == shareFrom) return;
		ForgetScene();     // (what it had made, or had of the other's: by their addresses, gone)
		shareFrom = owner;
	}

	void SceneRenderer::ForgetTexture(const gfx::Texture t)
	{
		// (the views that draw with this one's textures: their groups that hold it too)
		for (SceneRenderer* r : Live()) if (r != this && r->shareFrom == this) r->DropGroupsOf(t);
		DropGroupsOf(t);
		device->Destroy(t);
	}

	void SceneRenderer::DropGroupsOf(const gfx::Texture t)
	{
		for (std::map<uint32_t, gfx::BindGroup>* m : { &uiGroups, &particleGroups, &shadowAlphaGroups, &depthAlphaGroups })
		{
			std::map<uint32_t, gfx::BindGroup>::iterator i = m->find(t.id);
			if (i != m->end()) { if (i->second) device->Destroy(i->second); m->erase(i); }
		}
		for (std::map<std::array<uint32_t, 5>, gfx::BindGroup>::iterator i = surfaceGroups.begin(); i != surfaceGroups.end();)
			if (std::find(i->first.begin(), i->first.end(), t.id) != i->first.end()) { if (i->second) device->Destroy(i->second); i = surfaceGroups.erase(i); }
			else ++i;
		for (std::map<std::pair<uint32_t, uint32_t>, gfx::BindGroup>::iterator i = impostorDepthGroups.begin(); i != impostorDepthGroups.end();)
			if (i->first.first == t.id || i->first.second == t.id) { if (i->second) device->Destroy(i->second); i = impostorDepthGroups.erase(i); }
			else ++i;
		for (std::map<CustomShaderMaterial*, CustomGroup>* m : { &customGroups, &customPrepassGroups })
			for (std::map<CustomShaderMaterial*, CustomGroup>::iterator i = m->begin(); i != m->end(); ++i)
				if (std::find(i->second.textures.begin(), i->second.textures.end(), t.id) != i->second.textures.end()) i->second.textures.clear();     // (remade at its next use)
		textureEpoch++;
	}

	static std::atomic<uint32> g_textureMipSkip(0);
	void SceneRenderer::SetTextureMipSkip(const uint32 levels) { g_textureMipSkip.store(std::min(levels, 4u)); }
	uint32 SceneRenderer::GetTextureMipSkip() { return g_textureMipSkip.load(); }
	// (how many of a chain's first levels are left out: what is asked, while the map stays 256 on its long side and -
	// in blocks - whole blocks)
	static uint32 MipSkipFor(const uint32 w, const uint32 h, const size_t levels, const bool blocks)
	{
		uint32 skip = std::min(g_textureMipSkip.load(), levels > 0 ? (uint32)levels - 1 : 0u);
		while (skip > 0 && ((std::max(w, h) >> skip) < 256u || (blocks && (((w >> skip) % 4) != 0 || ((h >> skip) % 4) != 0)))) skip--;
		return skip;
	}

	gfx::Texture SceneRenderer::TextureFor(Texture* source, const bool srgb, const gfx::Texture fallback, const bool deferrable)
	{
		if (!source) return fallback;
		// (a SceneView's: its picture, as it was last drawn)
		if (!ViewTextures().empty())
		{
			std::unordered_map<const Texture*, gfx::Texture>::const_iterator v = ViewTextures().find(source);
			if (v != ViewTextures().end()) return v->second == drawingInto ? fallback : v->second;
		}
		// (the textures of the view it is drawn beside: SetShareFrom)
		if (shareFrom)
		{
			shareFrom->textureDeferred = false;
			const gfx::Texture shared = shareFrom->TextureFor(source, srgb, fallback.id == white.id ? shareFrom->white : fallback, deferrable);
			if (shareFrom->textureDeferred) textureDeferred = true;
			return shared;
		}
		// (by the asset's address and the revision of its pixels - until assets have handles of their own)
		TextureGpu &g = textures[std::make_pair(source, srgb)];
		// (another texture made where a freed one was: not its pixels)
		if (g.textureId != source->GetInstanceID()) { g.revision = 0xFFFFFFFFu; g.textureId = source->GetInstanceID(); }
		if (g.texture && g.revision == source->GetCpuRevision()) return g.texture;
		// A frame's budget for making textures: a material's map past it is made on a later frame, the fallback drawn
		// meanwhile. (Landing in a town, 156 maps were made in one frame: 2.4 s with the game stood still.)
		const f64 budgetMs = TextureBudget();
		// (what is drawn till it is made: its average colour - white flashed every surface of a town. A map read as stored -
		// a normal map, a custom surface's, which decodes its colours itself - its average as stored: a normal map about flat)
		auto standIn = [&]() -> gfx::Texture {
			textureDeferred = true;
			if (g.texture) return g.texture;
			Vec3 avg;
			if (fallback.id != white.id || !source->GetAverageColour(avg)) return fallback;
			if (!g.placeholder)
			{
				auto enc = [](f32 c) { c = std::max(0.f, std::min(1.f, c)); return (uchar)(std::pow(c, 1.f / 2.2f) * 255.f + 0.5f); };
				const uchar px[4] = { enc(avg.x), enc(avg.y), enc(avg.z), 255 };
				gfx::TextureDesc t; t.format = srgb ? gfx::Format::RGBA8_sRGB : gfx::Format::RGBA8; t.usage = gfx::TexSampled; t.debugName = "Renderer.Material (stand-in)";
				gfx::TextureData d; d.bytes = px; d.size = 4;
				g.placeholder = MakeTexture(t, &d, 1);
			}
			return g.placeholder ? g.placeholder : fallback;
		};
		if (deferrable && budgetMs > 0.0 && textureMsThisFrame >= budgetMs) return standIn();
		PYROS_PROFILE_SCOPE("R.TextureFor");     // (past the cache: asked for every mesh of the HUD, every frame, its timer was its cost)
		struct Spent { f64 &ms; Texture* src; std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now(); ~Spent() {
			const f64 d = std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - t0).count(); ms += d;
			static int said = 0; if (d > 8.0 && said < 40) { said++; fprintf(stderr, "[renderer] a texture made on the frame in %.1f ms: %s %ux%u blocks=%d\n", d, src->GetFilename().c_str(), src->GetWidth(0), src->GetHeight(0), (int)src->wantsBlocks); } } } spent{ textureMsThisFrame, source };
		// (one not kept unpacked - Texture::LazyPixels: read only if its blocks are not to be had, below)
		const std::vector<uchar>* pixels = source->PixelsAreLazy() ? NULL : source->GetCpuPixels(source->GetTextureType(), 0);
		const uint32 w = source->GetWidth(0), h = source->GetHeight(0);
		if ((!pixels && !source->PixelsAreLazy()) || w == 0 || h == 0) return g.texture ? g.texture : fallback;
		// Float data - an FFT sea's displacement and slopes, remade every frame: as half floats (filterable on every
		// backend; 32-bit floats are not on WebGPU), its whole mip chain, the texture kept and written again in place.
		// (Read as RGBA8, sixteen bytes a texel failed the size test above all: the sea sampled white - foam all over)
		{
			const uint32 dt = source->GetDataType();
			const uint32 floatChannels = dt == TextureDataType::RGBA32F ? 4 : dt == TextureDataType::RGB32F ? 3 : dt == TextureDataType::RG32F ? 2 : dt == TextureDataType::R32F ? 1 : 0;
			if (floatChannels && pixels && pixels->size() == (size_t)w * h * floatChannels * 4)
			{
				const f32* src = (const f32*)pixels->data();
				std::vector<std::vector<uint16_t> > mips(1, std::vector<uint16_t>((size_t)w * h * 4));
				std::vector<std::vector<f32> > level(1, std::vector<f32>((size_t)w * h * 4, 0.f));
				for (size_t t = 0; t < (size_t)w * h; t++)
					for (uint32 c = 0; c < 4; c++) level[0][t * 4 + c] = c < floatChannels ? src[t * floatChannels + c] : (c == 3 ? 1.f : 0.f);
				std::vector<std::pair<uint32, uint32> > sizes(1, std::make_pair(w, h));
				while (sizes.back().first > 1 || sizes.back().second > 1)
				{
					const uint32 pw = sizes.back().first, ph = sizes.back().second, nw = std::max(1u, pw / 2), nh = std::max(1u, ph / 2);
					std::vector<f32> next((size_t)nw * nh * 4, 0.f);
					const std::vector<f32> &prev = level.back();
					for (uint32 y = 0; y < nh; y++)
						for (uint32 x = 0; x < nw; x++)
							for (uint32 c = 0; c < 4; c++)
							{
								f32 sum = 0.f;
								for (uint32 k = 0; k < 4; k++) { const uint32 sx = std::min(pw - 1, x * 2 + (k & 1)), sy = std::min(ph - 1, y * 2 + (k >> 1)); sum += prev[((size_t)sy * pw + sx) * 4 + c]; }
								next[((size_t)y * nw + x) * 4 + c] = sum * 0.25f;
							}
					level.push_back(std::move(next)); sizes.push_back(std::make_pair(nw, nh));
				}
				mips.resize(level.size());
				std::vector<gfx::TextureData> data(level.size());
				for (size_t i = 0; i < level.size(); i++)
				{
					mips[i].resize(level[i].size());
					for (size_t k = 0; k < level[i].size(); k++) mips[i][k] = (uint16_t)HalfBits(level[i][k]);
					data[i].mip = (uint32_t)i; data[i].bytes = mips[i].data(); data[i].size = mips[i].size() * 2;
				}
				if (g.texture && g.floatW == w && g.floatH == h) device->Upload(g.texture, data.data(), (uint32_t)data.size());
				else
				{
					gfx::TextureDesc t; t.width = w; t.height = h; t.mips = (uint32_t)data.size();
					t.format = gfx::Format::RGBA16F; t.usage = gfx::TexSampled | gfx::TexCopyDst; t.debugName = "Renderer.Material (float)";     // (written again each frame: Vulkan and WebGPU need it a copy's target)
					if (g.texture) ForgetTexture(g.texture);
					g.texture = MakeTexture(t, data.data(), (uint32_t)data.size());
					g.floatW = w; g.floatH = h;
				}
				g.revision = source->GetCpuRevision();
				return g.texture ? g.texture : fallback;
			}
		}
		// A material's map in blocks, where the device samples them (Texture::CompressedChain - its cache, or made there
		// once): an eighth (BC1) or a quarter (BC3, with alpha) of the memory and bandwidth, its mips made already.
		// (Not a normal map's BC5 - two channels: a surface reading the map's xyz, a custom one, would find no z. Not
		// one whose size is not whole blocks: WebGPU takes no other.)
		if (device->Caps().bc && w % 4 == 0 && h % 4 == 0 && !getenv("PYROS_NO_BLOCKS"))
		{
			// (its blocks found on a thread - the cache checked, made there if missing (a picture new since the game was last
			// run, or the warm-up not come to it), then read - the fallback drawn till then. On this thread, reading one big
			// map's cached blocks held a frame 26 ms, and making them 100)
			uint32 blockFormat = 0; std::vector<std::vector<uchar> > blocks;
			bool readThere = false, readOk = false;
			if (deferrable && source->wantsBlocks && !source->IsDataMap() && !source->GetFilename().empty() && Texture::GetCompression())
			{
				struct ChainRead { uint32 format = 0; std::vector<std::vector<uchar> > levels; bool ok = false; };
				static std::mutex readMutex;
				static std::map<std::string, std::shared_future<std::shared_ptr<ChainRead> > > reading;
				static std::atomic<int> active(0);
				static const int most = (int)std::max(2u, std::thread::hardware_concurrency() / 2);     // (a few at once - a town's 156 maps were 156 threads)
				const std::string name = source->GetFilename();
				std::shared_ptr<ChainRead> got;
				{
					std::lock_guard<std::mutex> l(readMutex);
					std::map<std::string, std::shared_future<std::shared_ptr<ChainRead> > >::iterator e = reading.find(name);
					if (e == reading.end())
					{
						if (active.load() < most)
						{
							active++;
							reading[name] = std::async(std::launch::async, [name]() {
								std::shared_ptr<ChainRead> r = std::make_shared<ChainRead>();
								if (Texture::HasCompressedCache(name) || Texture::MakeCompressedCache(name)) r->ok = Texture::ReadCompressedCache(name, r->format, r->levels);
								active--;
								return r;
							}).share();
						}
						return standIn();
					}
					if (e->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return standIn();
					got = e->second.get();
					reading.erase(e);
				}
				readThere = true; readOk = got && got->ok;
				if (readOk) { blockFormat = got->format; blocks = std::move(got->levels); }
			}
			// (and only a chain that is this picture's: its first level the size of this one, no more levels than it has - a
			// cached chain of an earlier picture of the name, another size, asked Metal for 12 levels of a 1664 square and
			// stopped the editor dead)
			uint32 maxMips = 1; for (uint32 d = std::max(w, h); d > 1; d >>= 1) maxMips++;
			// (BC5 - a normal map's two channels - where the surface is the renderer's own, asked with the flat normal for its
			// fallback: surface.frag makes z again. Refused, every normal map was read in blocks and then made again as RGBA8)
			const bool twoChannelsOk = !srgb && fallback.id == flatNormal.id;
			const bool chainOk = (readThere ? readOk : source->CompressedChain(blockFormat, blocks)) && (blockFormat == 1 || blockFormat == 2 || (blockFormat == 3 && twoChannelsOk)) && !blocks.empty()
				&& blocks.size() <= maxMips && blocks[0].size() == (size_t)((w + 3) / 4) * ((h + 3) / 4) * (blockFormat == 1 ? 8u : 16u);
			if (chainOk)     // (BlockCompress: 1 BC1, 2 BC3)
			{
				const uint32 skip = MipSkipFor(w, h, blocks.size(), true);     // (texture quality: SetTextureMipSkip)
				std::vector<gfx::TextureData> data(blocks.size() - skip);
				for (size_t i = 0; i < data.size(); i++) { data[i].mip = (uint32_t)i; data[i].bytes = blocks[i + skip].data(); data[i].size = blocks[i + skip].size(); }
				gfx::TextureDesc t; t.width = std::max(1u, w >> skip); t.height = std::max(1u, h >> skip); t.mips = (uint32_t)data.size();
				t.format = blockFormat == 1 ? (srgb ? gfx::Format::BC1_sRGB : gfx::Format::BC1) : blockFormat == 3 ? gfx::Format::BC5 : (srgb ? gfx::Format::BC3_sRGB : gfx::Format::BC3);
				t.usage = gfx::TexSampled; t.debugName = "Renderer.Material (blocks)";
				if (g.texture) ForgetTexture(g.texture);
				g.texture = MakeTexture(t, data.data(), (uint32_t)data.size());
				g.revision = source->GetCpuRevision();
				{ static uint32 said = 0; if (g.texture && said++ < 1) fprintf(stderr, "[renderer] material maps in blocks (BC1/BC3) where the device samples them - e.g. %s\n", source->GetFilename().c_str()); }
				if (g.texture) return g.texture;
			}
		}
		// As RGBA8: a one-channel picture (a font's coverage) into every channel, two as grey and alpha, three with alpha 1,
		// with its whole chain down to 1x1
		struct LetGo { Texture* t; ~LetGo() { t->DropPixels(); } } letGo{ source };     // (however this ends)
		if (!pixels) pixels = source->GetCpuPixels(source->GetTextureType(), 0);
		if (!pixels) return g.texture ? g.texture : fallback;
		const size_t texels = (size_t)w * h, channels = pixels->size() / texels;
		if (channels < 1 || channels > 4 || pixels->size() != texels * channels) return g.texture ? g.texture : fallback;
		// (a picture without mips rewritten as it plays - a film's frames: level 0 alone, into the texture it has while its
		// size holds. Each frame its whole chain halved on the CPU and a new texture made: 26 ms a frame for a 2560 film)
		if (channels == 4 && !source->IsMipmapped() && source->GetFilename().empty())
		{
			gfx::TextureData d; d.mip = 0; d.bytes = pixels->data(); d.size = pixels->size();
			if (g.texture && g.floatW == w && g.floatH == h && g.flat) device->Upload(g.texture, &d, 1);
			else
			{
				gfx::TextureDesc t; t.width = w; t.height = h; t.mips = 1;
				t.format = srgb ? gfx::Format::RGBA8_sRGB : gfx::Format::RGBA8; t.usage = gfx::TexSampled; t.debugName = "Renderer.Material (no mips)";
				if (g.texture) ForgetTexture(g.texture);
				g.texture = MakeTexture(t, &d, 1);
				g.floatW = w; g.floatH = h; g.flat = true;
			}
			g.revision = source->GetCpuRevision();
			return g.texture ? g.texture : fallback;
		}
		auto makeChain = [](const std::vector<uchar> &px, const size_t channels, const uint32 w, const uint32 h, const bool srgb) {
			const size_t texels = (size_t)w * h;
			std::vector<uchar> rgba;
			if (channels == 4) rgba = px;
			else
			{
				rgba.resize(texels * 4);
				const uchar* p = px.data();
				for (size_t t = 0; t < texels; t++)
				{
					uchar* o = &rgba[t * 4];
					if (channels == 1) o[0] = o[1] = o[2] = o[3] = p[t];
					else if (channels == 2) { o[0] = o[1] = o[2] = p[t * 2]; o[3] = p[t * 2 + 1]; }
					else { o[0] = p[t * 3]; o[1] = p[t * 3 + 1]; o[2] = p[t * 3 + 2]; o[3] = 255; }
				}
			}
			std::vector<std::vector<uchar> > mips(1, std::move(rgba));
			uint32 cw = w, ch = h;
			while (cw > 1 || ch > 1) { uint32 nw, nh; mips.push_back(HalveRGBA8(mips.back(), cw, ch, srgb, nw, nh)); cw = nw; ch = nh; }
			return mips;
		};
		std::vector<std::vector<uchar> > mips;
		// (a material's map, big: its chain made on a thread, the stand-in drawn till then - an impostor's 1536 square atlas
		// held a frame 15 ms on the Mac, 26 on a 5090's PC, one a frame for seconds after landing: dozens of them, white cards)
		// (a picture from a file only: one a game writes every frame - a map, a fog of war - remade on a thread would always be
		// a revision behind, and never shown)
		if (deferrable && texels >= 256u * 256u && !source->GetFilename().empty() && !getenv("PYROS_TEXTURES_ON_FRAME"))
		{
			struct ChainMade { std::vector<std::vector<uchar> > mips; };
			struct Making { uint32 id = 0, revision = 0; std::shared_future<std::shared_ptr<ChainMade> > job; };
			static std::map<std::pair<const Texture*, bool>, Making> making;     // (this thread's alone: TextureFor is the frame's)
			static std::atomic<int> busy(0);
			static const int most = (int)std::max(2u, std::thread::hardware_concurrency() / 2);
			const std::pair<const Texture*, bool> key(source, srgb);
			std::map<std::pair<const Texture*, bool>, Making>::iterator e = making.find(key);
			if (e == making.end())
			{
				if (busy.load() >= most) return standIn();
				busy++;
				Making m; m.id = source->GetInstanceID(); m.revision = source->GetCpuRevision();
				std::shared_ptr<std::vector<uchar> > copy = std::make_shared<std::vector<uchar> >(*pixels);     // (its own copy: the texture may go meanwhile)
				m.job = std::async(std::launch::async, [copy, channels, w, h, srgb, makeChain]() {
					std::shared_ptr<ChainMade> r = std::make_shared<ChainMade>();
					r->mips = makeChain(*copy, channels, w, h, srgb);
					busy--;
					return r;
				}).share();
				making[key] = m;
				return standIn();
			}
			if (e->second.job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return standIn();
			std::shared_ptr<ChainMade> got = e->second.job.get();
			const bool same = e->second.id == source->GetInstanceID() && e->second.revision == source->GetCpuRevision();
			making.erase(e);
			if (!same || !got || got->mips.empty() || got->mips[0].size() != texels * 4) return standIn();     // (another picture since: made again next time)
			mips = std::move(got->mips);
		}
		else mips = makeChain(*pixels, channels, w, h, srgb);
		// (texture quality: a material's map only - a screen's picture, a font, a map the game draws stay whole)
		const uint32 skip = source->wantsBlocks ? MipSkipFor(w, h, mips.size(), false) : 0u;
		std::vector<gfx::TextureData> data(mips.size() - skip);
		for (size_t i = 0; i < data.size(); i++) { data[i].mip = (uint32_t)i; data[i].bytes = mips[i + skip].data(); data[i].size = mips[i + skip].size(); }
		gfx::TextureDesc t; t.width = std::max(1u, w >> skip); t.height = std::max(1u, h >> skip); t.mips = (uint32_t)data.size();
		t.format = srgb ? gfx::Format::RGBA8_sRGB : gfx::Format::RGBA8; t.usage = gfx::TexSampled; t.debugName = "Renderer.Material";
		if (g.texture) ForgetTexture(g.texture);
		g.texture = MakeTexture(t, data.data(), (uint32_t)data.size());
		g.revision = source->GetCpuRevision();
		return g.texture ? g.texture : fallback;
	}

	// A texture of the renderer's own: a render target made with nothing in it is cleared on its first frame (ClearNew,
	// Render) - Vulkan and Metal hand out memory as it was, and a pass reading one before its writer had run (its pipeline
	// still compiling, the machine busy) showed that: a green sky, a black frame, once in a while
	gfx::Texture SceneRenderer::MakeTexture(const gfx::TextureDesc &d, const gfx::TextureData* data, const uint32_t count)
	{
		const gfx::Texture t = device->CreateTexture(d, data, count);
		const bool depth = d.format == gfx::Format::D32F || d.format == gfx::Format::D24S8 || d.format == gfx::Format::D32FS8 || d.format == gfx::Format::D16;
		if (t && !data && !d.transient && (d.usage & gfx::TexColorTarget) && !depth && d.kind == gfx::TextureKind::Tex2D && d.depthOrLayers <= 1 && d.samples <= 1)
			pendingClears.push_back(std::make_pair(t, std::make_pair(d.width, d.height)));
		return t;
	}

	gfx::Texture SceneRenderer::SkyboxFor(Texture* source)
	{
		if (!source) return gfx::Texture();
		if (skyboxTex && source == skyboxMadeFrom && skyboxRevision == source->GetCpuRevision()) return skyboxTex;
		// Its six faces (+x -x +y -y +z -z, as a cube's layers are), RGBA8 sRGB - each kept on the CPU as it loaded
		const uint32 w = source->GetWidth(0), h = source->GetHeight(0);
		std::vector<std::vector<uchar> > faces(6);
		for (uint32 f = 0; f < 6; f++)
		{
			const std::vector<uchar>* px = source->GetCpuPixels(TextureType::CubemapPositive_X + f, 0);
			if (!px || w == 0 || h == 0) return skyboxTex;
			const size_t texels = (size_t)w * h, channels = px->size() / texels;
			if (channels == 4 && px->size() == texels * 4) faces[f] = *px;
			else if (channels == 3 && px->size() == texels * 3)
			{
				faces[f].resize(texels * 4);
				for (size_t t = 0; t < texels; t++) { faces[f][t * 4] = (*px)[t * 3]; faces[f][t * 4 + 1] = (*px)[t * 3 + 1]; faces[f][t * 4 + 2] = (*px)[t * 3 + 2]; faces[f][t * 4 + 3] = 255; }
			}
			else return skyboxTex;
		}
		gfx::TextureData data[6];
		for (uint32 f = 0; f < 6; f++) { data[f].layer = f; data[f].bytes = faces[f].data(); data[f].size = faces[f].size(); }
		gfx::TextureDesc t; t.kind = gfx::TextureKind::Cube; t.width = w; t.height = h; t.depthOrLayers = 6;
		t.format = gfx::Format::RGBA8_sRGB; t.usage = gfx::TexSampled; t.debugName = "Renderer.Skybox";
		if (skyboxTex) device->Destroy(skyboxTex);
		if (skyboxGroup) { device->Destroy(skyboxGroup); skyboxGroup = gfx::BindGroup(); }
		if (skyboxTableGroup) { device->Destroy(skyboxTableGroup); skyboxTableGroup = gfx::BindGroup(); }
		skyboxTex = MakeTexture(t, data, 6);
		skyboxMadeFrom = source; skyboxRevision = source->GetCpuRevision();
		return skyboxTex;
	}

	gfx::BindGroup SceneRenderer::SurfaceGroupFor(const gfx::Pipeline layoutOf, const std::array<gfx::Texture, 5> &maps)
	{
		const std::array<uint32_t, 5> key = { maps[0].id, maps[1].id, maps[2].id, maps[3].id, maps[4].id };
		std::map<std::array<uint32_t, 5>, gfx::BindGroup>::iterator i = surfaceGroups.find(key);
		if (i != surfaceGroups.end()) return i->second;
		PYROS_PROFILE_SCOPE("R.SurfaceGroupFor");     // (where it makes one: a scope over every lookup was a cost of its own)
		gfx::Device::BindGroupEntry e[25];
		e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
		e[1].binding = 1; e[1].buffer = lightData; e[1].size = kLightDataSlot;
		for (int m = 0; m < 4; m++) { e[2 + m].binding = 2 + m; e[2 + m].texture = maps[m]; }
		e[6].binding = 6; e[6].sampler = materialSampler;
		e[7].binding = 7; e[7].buffer = shadowData; e[7].size = sizeof(ShadowData);
		e[8].binding = 8; e[8].texture = shadowAtlas;
		e[9].binding = 9; e[9].sampler = shadowCompare;
		e[10].binding = 10; e[10].texture = Sky().skySH;
		e[11].binding = 11; e[11].texture = AOForSurfaces();
		e[12].binding = 12; e[12].texture = Sky().skyViewClouded;     // (the sky with its clouds: what the surface mirrors)
		e[13].binding = 13; e[13].texture = prepassDepth;
		e[14].binding = 14; e[14].sampler = linearClamp;
		e[15].binding = 15; e[15].texture = Sky().cloudShadowTex;     // (the clouds' shadow on the sun)
		e[16].binding = 16; e[16].texture = PreviousForSurfaces();      // (last frame's picture: what the reflections find)
		e[17].binding = 17; e[17].buffer = bonePalette;
		e[18].binding = 18; e[18].texture = maps[4];     // (the height map: parallax)
		e[19].binding = 19; e[19].texture = probeAtlas ? probeAtlas : white;
		e[20].binding = 21; e[20].texture = giIrradiance ? giIrradiance : white;
		e[21].binding = 22; e[21].texture = giVisibility ? giVisibility : white;
		e[22].binding = 23; e[22].texture = giProbes ? giProbes : white;
		e[23].binding = 24; e[23].texture = giRadiance ? giRadiance : white;
		e[24].binding = 25; e[24].texture = mirrorTex ? mirrorTex : white;
		const gfx::BindGroup g = device->CreateBindGroup(layoutOf, e, 25);
		surfaceGroups[key] = g;
		return g;
	}

	uint32 SceneRenderer::WriteLights(SceneGraph* scene, const View &view, const uint32 slot)
	{
		PYROS_PROFILE_SCOPE("R.WriteLights");
		// The lights that cast shadows, nearest the camera first, given tiles while there are tiles: a spot one, a point
		// light six
		localTiles.clear(); localTilesUsed = 0;
		rainTile = -1;
		// (a sun with a focus shadow takes the lower half of the local tiles' square)
		localCap = kLocalTiles;
		if (scene)
			for (IComponent* c : scene->GetLights())
				if (c && c->GetComponentType() == ComponentType::DirectionalLight)
				{
					DirectionalLight* sunL = static_cast<DirectionalLight*>(c);
					if (sunL->IsCastingShadows() && sunL->GetShadowFocusRadius() > 0.f) localCap = kFocusLocalTiles;
					break;
				}
		std::map<IComponent*, int> firstTile;
		// (another renderer's tiles, where it has drawn them for this scene: SetShadowLender. Not where a second
		// directional light casts - its tile goes by the eye's own look)
		borrowing = false;
		{
			static const bool lendOff = getenv("PYROS_SHADOW_LEND_OFF") != nullptr;
			SceneRenderer* from = shadowLender;
			if (!lendOff && scene && from && from != this && from->device == device && !from->borrowing && from->shadowAtlasDrawn && from->shadowAtlas && from->lastLightsScene == scene && from->localCap == localCap)
			{
				uint32 directional = 0;
				for (IComponent* c : scene->GetLights()) if (c && c->GetComponentType() == ComponentType::DirectionalLight && (directional++ > 0) && static_cast<DirectionalLight*>(c)->IsCastingShadows()) { from = nullptr; break; }
				if (from)
				{
					borrowing = true;
					localTiles = from->localTiles; firstTile = from->lastFirstTile; rainTile = from->rainTile;
					for (const LocalTile &t : localTiles) if (t.used) localTilesUsed++;
				}
			}
		}
		if (scene && !borrowing)
		{
			const Vec3 eye = view.cameraWorld.GetTranslation();
			std::vector<std::pair<f32, IComponent*> > wanted;
			for (IComponent* c : scene->GetLights())
			{
				if (!c || !c->GetOwner()) continue;
				const uint32 type = c->GetComponentType();
				if (type != ComponentType::PointLight && type != ComponentType::SpotLight) continue;
				ILightComponent* light = static_cast<ILightComponent*>(c);
				if (!light->IsCastingShadows()) continue;
				const f32 radius = type == ComponentType::PointLight ? static_cast<PointLight*>(c)->GetLightRadius() : static_cast<SpotLight*>(c)->GetLightRadius();
				wanted.push_back(std::make_pair(std::max(0.f, (c->GetOwner()->GetDrawWorld().GetTranslation() - eye).magnitude() - radius), c));
			}
			std::sort(wanted.begin(), wanted.end(), [](const std::pair<f32, IComponent*> &a, const std::pair<f32, IComponent*> &b) { return a.first < b.first; });
			// (while it rains, the last tile kept for the rain's map - what has a roof over it, below: with every car's lamps
			// at night the lights took the whole atlas, the map was left out, and everything counted as out in the rain -
			// a cockpit's dash soaked and glossy, speckled with the lamps' glints. "This still happens on dash and some
			// parts of some cars")
			const uint32 lightCap = (RenderGlobals::Rain() > 0.f && localCap > 0) ? localCap - 1 : localCap;
			// The lights given tiles this frame - the nearest, while there are tiles - and each one's place in the atlas: the
			// place it had last frame, so its map can stay as it was drawn (RecordSunShadow)
			std::vector<IComponent*> given;
			{
				uint32 count = 0;
				for (const std::pair<f32, IComponent*> &w : wanted)
				{
					const uint32 faces = w.second->GetComponentType() == ComponentType::PointLight ? 6 : 1;
					if (count + faces > lightCap) continue;
					if (w.first > localShadowReach || count + faces > localShadowMost) continue;     // (SetLocalShadowLimit)
					count += faces; given.push_back(w.second);
				}
			}
			std::map<IComponent*, int> placeOf;
			for (int attempt = 0; attempt < 2; attempt++)
			{
				placeOf.clear();
				for (uint32 k = 0; k < kLocalTiles; k++)
					if (localOwner[k] && (attempt == 1 || k >= localCap || std::find(given.begin(), given.end(), localOwner[k]) == given.end())) localOwner[k] = nullptr;
				// (a light whose tiles reach past the cap - the focus shadow came on - gives all of them up)
				for (uint32 k = 0; k < kLocalTiles; k++)
					if (localOwner[k] && !placeOf.count(localOwner[k]))
					{
						const uint32 faces = localOwner[k]->GetComponentType() == ComponentType::PointLight ? 6 : 1;
						bool whole = k + faces <= localCap;
						for (uint32 f = 0; whole && f < faces; f++) whole = localOwner[k + f] == localOwner[k];
						if (whole) placeOf[localOwner[k]] = (int)k;
						else { IComponent* gone = localOwner[k]; for (uint32 j = 0; j < kLocalTiles; j++) if (localOwner[j] == gone) localOwner[j] = nullptr; }
					}
				bool fits = true;
				for (IComponent* c : given)
				{
					if (placeOf.count(c)) continue;
					const uint32 faces = c->GetComponentType() == ComponentType::PointLight ? 6 : 1;
					int at = -1;
					for (uint32 k = 0; k + faces <= localCap && at < 0; k++)
					{
						bool free = true;
						for (uint32 f = 0; free && f < faces; f++) free = localOwner[k + f] == nullptr;
						if (free) at = (int)k;
					}
					if (at < 0) { fits = false; break; }      // (the free tiles are there but not side by side: every light placed afresh)
					for (uint32 f = 0; f < faces; f++) localOwner[at + f] = c;
					placeOf[c] = at;
				}
				if (fits) break;
			}
			localTiles.resize(kLocalTiles);
			for (IComponent* c : given)
			{
				const std::map<IComponent*, int>::const_iterator place = placeOf.find(c);
				if (place == placeOf.end()) continue;
				const bool point = c->GetComponentType() == ComponentType::PointLight;
				const uint32 faces = point ? 6 : 1;
				const Matrix &world = c->GetOwner()->GetDrawWorld();
				const Vec3 p = world.GetTranslation();
				const f32 radius = point ? static_cast<PointLight*>(c)->GetLightRadius() : static_cast<SpotLight*>(c)->GetLightRadius();
				const f32 nearZ = std::max(0.05f, radius * 0.002f);
				firstTile[c] = place->second;
				for (uint32 f = 0; f < faces; f++)
				{
					LocalTile t;
					t.softness = static_cast<ILightComponent*>(c)->GetShadowSoftness();
					Vec3 forward, up;
					if (point)
					{
						static const Vec3 axes[6] = { Vec3(1, 0, 0), Vec3(-1, 0, 0), Vec3(0, 1, 0), Vec3(0, -1, 0), Vec3(0, 0, 1), Vec3(0, 0, -1) };
						forward = axes[f]; up = f == 2 || f == 3 ? Vec3(0, 0, 1) : Vec3(0, 1, 0);
						t.tanHalf = 1.f + 4.f / kLocalTile;                      // (90 degrees and a few texels: the faces meet without a seam)
					}
					else
					{
						SpotLight* s = static_cast<SpotLight*>(c);
						forward = (world * Vec4(s->GetLightDirection(), 0.f)).xyz().normalize();
						up = std::fabs(forward.y) > 0.99f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
						const f32 half = std::acos(std::min(std::max(s->GetLightCosOutterCone(), -1.f), 1.f));
						t.tanHalf = std::tan(std::min(half + 0.035f, 1.48f));
					}
					const Vec3 right = forward.cross(up).normalize(), u = right.cross(forward).normalize();
					Matrix v;
					v.m[0] = right.x; v.m[4] = right.y; v.m[8] = right.z;  v.m[12] = -right.dotProduct(p);
					v.m[1] = u.x;     v.m[5] = u.y;     v.m[9] = u.z;      v.m[13] = -u.dotProduct(p);
					v.m[2] = -forward.x; v.m[6] = -forward.y; v.m[10] = -forward.z; v.m[14] = forward.dotProduct(p);
					v.m[3] = 0.f; v.m[7] = 0.f; v.m[11] = 0.f; v.m[15] = 1.f;
					// Reversed Z perspective, near to the light's reach: depth 1 at the near plane, 0 at the radius
					Matrix pr;
					for (int k = 0; k < 16; k++) pr.m[k] = 0.f;
					const f32 n = nearZ, fz = std::max(radius, nearZ * 2.f);
					pr.m[0] = 1.f / t.tanHalf; pr.m[5] = 1.f / t.tanHalf;
					pr.m[10] = n / (fz - n); pr.m[14] = n * fz / (fz - n);
					pr.m[11] = -1.f;
					t.view = v; t.viewProjection = pr * v; t.position = p; t.nearZ = n; t.farZ = fz; t.used = true;
					localTiles[place->second + f] = t;
				}
			}
			// (a tile no light holds, for the maps made afresh each frame below: -1 none)
			const auto freeTile = [&]() -> int { for (uint32 k = 0; k < localCap; k++) if (!localOwner[k] && !localTiles[k].used) return (int)k; return -1; };
			// Every directional light after the first (the sun, with its cascades): a light of its own in the list, and where it
			// casts shadows a tile of its own - orthographic along it, round the eye (a second sun's shadows, a rim light's)
			{
				bool first = true;
				for (IComponent* c : scene->GetLights())
				{
					if (!c || c->GetComponentType() != ComponentType::DirectionalLight) continue;
					if (first) { first = false; continue; }
					DirectionalLight* dl = static_cast<DirectionalLight*>(c);
					const int freeAt = dl->IsCastingShadows() ? freeTile() : -1;
					if (freeAt < 0) continue;
					Vec3 toLight;
					dl->GetLightRadianceNow(&toLight);
					const Vec3 forward = (toLight * -1.f).normalize();
					// (the square over what is in view: ahead of the eye by its half size, as wide as half the shadow distance - at
					// least 40 m - so it holds what the camera looks at, not only the ground under it)
					const f32 half = std::min(std::max(dl->GetShadowFar() * 0.5f, 40.f), 250.f), back = 2.f * half + 100.f, depth = 2.f * back;
					const Vec3 look = (view.cameraWorld * Vec4(0.f, 0.f, -1.f, 0.f)).xyz().normalize();
					const Vec3 p = eye + look * half - forward * back;
					const Vec3 up = std::fabs(forward.y) > 0.99f ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
					const Vec3 right = forward.cross(up).normalize(), u = right.cross(forward).normalize();
					LocalTile t;
					t.ortho = true; t.halfSize = half;
					t.softness = dl->GetShadowSoftness();
					Matrix v;
					v.m[0] = right.x; v.m[4] = right.y; v.m[8] = right.z;  v.m[12] = -right.dotProduct(p);
					v.m[1] = u.x;     v.m[5] = u.y;     v.m[9] = u.z;      v.m[13] = -u.dotProduct(p);
					v.m[2] = -forward.x; v.m[6] = -forward.y; v.m[10] = -forward.z; v.m[14] = forward.dotProduct(p);
					v.m[3] = 0.f; v.m[7] = 0.f; v.m[11] = 0.f; v.m[15] = 1.f;
					// (texel-snapped across it, so its shadows do not crawl as the eye moves)
					const f32 texel = 2.f * half / kLocalTile;
					v.m[12] = std::floor(v.m[12] / texel) * texel; v.m[13] = std::floor(v.m[13] / texel) * texel;
					// Reversed Z orthographic: depth 1 at the light's end, 0 `depth` metres along it
					Matrix pr;
					for (int k = 0; k < 16; k++) pr.m[k] = 0.f;
					pr.m[0] = 1.f / half; pr.m[5] = 1.f / half; pr.m[10] = 1.f / depth; pr.m[14] = 1.f; pr.m[15] = 1.f;
					t.view = v; t.viewProjection = pr * v; t.position = p; t.nearZ = 0.f; t.farZ = depth; t.used = true;
					firstTile[c] = freeAt;
					localTiles[freeAt] = t;
				}
			}
			// While it rains: one more tile, looking straight down round the eye (orthographic, 120 m a side, its centre
			// snapped to its texels so it does not crawl) - what has a roof over it stays dry (RainExposure, shadows.glsl)
			if (RenderGlobals::Rain() > 0.f && freeTile() >= 0)
			{
				const f32 half = 60.f, texel = 2.f * half / kLocalTile, top = 150.f, depth = 400.f;
				const Vec3 p(std::floor(eye.x / texel) * texel, eye.y + top, std::floor(eye.z / texel) * texel);
				LocalTile t;
				t.ortho = true; t.halfSize = half;
				Matrix v;      // (looking down -y; x right, -z up on the map)
				v.m[0] = 1.f; v.m[4] = 0.f; v.m[8] = 0.f;  v.m[12] = -p.x;
				v.m[1] = 0.f; v.m[5] = 0.f; v.m[9] = -1.f; v.m[13] = p.z;
				v.m[2] = 0.f; v.m[6] = 1.f; v.m[10] = 0.f; v.m[14] = -p.y;
				v.m[3] = 0.f; v.m[7] = 0.f; v.m[11] = 0.f; v.m[15] = 1.f;
				// Reversed Z orthographic: depth 1 at the top, 0 `depth` metres down
				Matrix pr;
				for (int k = 0; k < 16; k++) pr.m[k] = 0.f;
				pr.m[0] = 1.f / half; pr.m[5] = 1.f / half; pr.m[10] = 1.f / depth; pr.m[14] = 1.f; pr.m[15] = 1.f;
				t.view = v; t.viewProjection = pr * v; t.position = p; t.nearZ = 0.f; t.farZ = depth; t.used = true;
				rainTile = freeTile();
				localTiles[rainTile] = t;
			}
			localTilesUsed = 0;
			for (const LocalTile &t : localTiles) if (t.used) localTilesUsed++;
			lastFirstTile = firstTile; lastLightsScene = scene;
			// (PYROS_TILE_LOG: once a second, how the atlas's local tiles went - the lights asked, given, the rain's map)
			static const bool tileLog = getenv("PYROS_TILE_LOG") != nullptr;
			if (tileLog)
			{
				static double lastLog = 0.0;
				const double nowS = (double)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() / 1000.0;
				if (nowS - lastLog > 1.0)
				{
					lastLog = nowS;
					uint32 askedFaces = 0;
					for (const std::pair<f32, IComponent*> &w : wanted) askedFaces += w.second->GetComponentType() == ComponentType::PointLight ? 6 : 1;
					echo("INFO: Renderer - local tiles: lights asked " + std::to_string(askedFaces) + ", tiles " + std::to_string(localTilesUsed) + " of " + std::to_string(localCap) + ", rain map " + std::to_string(rainTile));
				}
			}
		}

		// (built here, then uploaded - the count and the lights in use, not the whole slot: every backend's way, WebGPU's
		// writeBuffer as Metal's copy)
		lightScratch.assign(16 + sizeof(LightData) * kMaxLights, 0);
		beamLamps.clear(); beamSteps = 0;
		uint8* base = lightScratch.data();
		LightData* out = (LightData*)(base + 16);
		uint32 count = 0;
		// Only the lights that can reach what this view sees: every pixel goes through every light it is given, and a map's
		// 214 lamps - nearly all behind the camera, kilometres off, or out by day - cost the Scene pass more than all else at 4K
		Vec4 lightPlanes[5];
		{
			const Matrix lvp = ProjectionFor(view) * view.cameraWorld.Inverse();
			auto row = [&](int r) { return Vec4(lvp.m[r], lvp.m[4 + r], lvp.m[8 + r], lvp.m[12 + r]); };
			const Vec4 r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
			lightPlanes[0] = r3 + r0; lightPlanes[1] = r3 - r0; lightPlanes[2] = r3 + r1; lightPlanes[3] = r3 - r1; lightPlanes[4] = r3 - r2;
			for (Vec4 &q : lightPlanes) { const f32 len = Vec3(q.x, q.y, q.z).magnitude(); if (len > 0.f) q = q / len; }
		}
		static const bool allLights = getenv("PYROS_ALL_LIGHTS") != nullptr;
		std::vector<std::pair<f32, uint32>> beamNear;
		if (scene)
			for (IComponent* c : scene->GetLights())
			{
				if (!c || count >= kMaxLights) continue;
				const uint32 type = c->GetComponentType();
				if (type != ComponentType::PointLight && type != ComponentType::SpotLight) continue;
				ILightComponent* light = static_cast<ILightComponent*>(c);
				GameObject* owner = c->GetOwner();
				if (!owner) continue;
				const Matrix &world = owner->GetDrawWorld();
				const Vec3 p = world.GetTranslation();
				const Vec4 radiance = light->GetLightRadiance();
				if (!allLights)
				{
					if (radiance.x <= 0.f && radiance.y <= 0.f && radiance.z <= 0.f) continue;     // (off)
					const f32 reach = type == ComponentType::PointLight ? static_cast<PointLight*>(c)->GetLightRadius() : static_cast<SpotLight*>(c)->GetLightRadius();
					bool outside = false;
					for (int k = 0; k < 5 && !outside; k++) outside = lightPlanes[k].x * p.x + lightPlanes[k].y * p.y + lightPlanes[k].z * p.z + lightPlanes[k].w < -reach;
					if (outside) continue;
				}
				LightData &L = out[count];
				memset(&L, 0, sizeof(L));
				const f32 k = (f32)PI;     // (intensity as a white surface lit head-on at 1 unit gives it back - as the sun's)
				L.positionRange[0] = p.x; L.positionRange[1] = p.y; L.positionRange[2] = p.z;
				L.radianceType[0] = radiance.x * k; L.radianceType[1] = radiance.y * k; L.radianceType[2] = radiance.z * k;
				if (type == ComponentType::PointLight)
					L.positionRange[3] = static_cast<PointLight*>(c)->GetLightRadius();
				else
				{
					SpotLight* s = static_cast<SpotLight*>(c);
					L.positionRange[3] = s->GetLightRadius();
					L.radianceType[3] = 1.f + s->GetGroundEven();     // (1: a spot; past it, SpotLight::SetGroundEven's sine - under 0.5)
					const Vec3 d = (world * Vec4(s->GetLightDirection(), 0.f)).xyz().normalize();
					L.directionCosOuter[0] = d.x; L.directionCosOuter[1] = d.y; L.directionCosOuter[2] = d.z; L.directionCosOuter[3] = s->GetLightCosOutterCone();
					L.cosInner[0] = s->GetLightCosInnerCone();
				}
				const std::map<IComponent*, int>::const_iterator tile = firstTile.find(c);
				L.cosInner[1] = tile != firstTile.end() ? (f32)tile->second : -1.f;
				// (its beam through the air, where it has one: the air's density and the scattering's lobe - beams.frag)
				L.cosInner[2] = std::max(light->GetVolumetricScattering(), 0.f);
				L.cosInner[3] = light->GetVolumetricAnisotropy();
				if (L.cosInner[2] > 0.f) { beamNear.push_back(std::make_pair((p - view.cameraWorld.GetTranslation()).magnitude(), count)); beamSteps = std::max(beamSteps, light->GetVolumetricSteps()); }
				count++;
			}
		// (the beams pass takes 16 lamps: the nearest to the eye - the first 16 the scene held left a field of cars in the
		// rain, two headlamps each, with the far cars' beams drawn and the ones beside the camera not)
		std::sort(beamNear.begin(), beamNear.end());
		for (size_t k = 0; k < beamNear.size() && k < 16; k++) beamLamps.push_back(beamNear[k].second);
		// (the directional lights after the sun: type 2, from everywhere along its direction - the sun is the frame's own)
		if (scene)
		{
			bool first = true;
			for (IComponent* c : scene->GetLights())
			{
				if (!c || c->GetComponentType() != ComponentType::DirectionalLight) continue;
				if (first) { first = false; continue; }
				if (count >= kMaxLights) break;
				Vec3 toLight;
				const Vec4 radiance = static_cast<DirectionalLight*>(c)->GetLightRadianceNow(&toLight);
				LightData &L = out[count];
				memset(&L, 0, sizeof(L));
				const f32 k = (f32)PI;
				L.positionRange[3] = 1e30f;
				L.radianceType[0] = radiance.x * k; L.radianceType[1] = radiance.y * k; L.radianceType[2] = radiance.z * k; L.radianceType[3] = 2.f;
				const Vec3 l = toLight.normalize();
				L.directionCosOuter[0] = l.x; L.directionCosOuter[1] = l.y; L.directionCosOuter[2] = l.z;
				const std::map<IComponent*, int>::const_iterator tile = firstTile.find(c);
				L.cosInner[1] = tile != firstTile.end() ? (f32)tile->second : -1.f;
				L.cosInner[2] = tile != firstTile.end() ? localTiles[tile->second].halfSize : 40.f;
				count++;
			}
		}
		// The fires' own light (VolumetricSmoke), as point lights without shadows
		{
			std::vector<FireLight> fires;
			FireLights(RendererSeconds(), fires);
			for (const FireLight &f : fires)
			{
				if (count >= kMaxLights) break;
				LightData &L = out[count];
				memset(&L, 0, sizeof(L));
				L.positionRange[0] = f.position.x; L.positionRange[1] = f.position.y; L.positionRange[2] = f.position.z; L.positionRange[3] = f.radius;
				L.radianceType[0] = f.radiance.x; L.radianceType[1] = f.radiance.y; L.radianceType[2] = f.radiance.z;
				L.cosInner[1] = -1.f;
				count++;
			}
		}
		// After them, the scene's 2D shadow casters (Occluder2D::PublishedSegments): a segment an entry, (x0, y0, x1, y1)
		// in its first four floats - their count the header's second word (the 2D-lit sprites test their lights against them)
		uint32 occluders = 0;
		for (const Vec4 &seg : Occluder2D::PublishedSegments())
		{
			if (count + occluders >= kMaxLights) break;
			LightData &L = out[count + occluders];
			memset(&L, 0, sizeof(L));
			L.positionRange[0] = seg.x; L.positionRange[1] = seg.y; L.positionRange[2] = seg.z; L.positionRange[3] = seg.w;
			occluders++;
		}
		// Then the reflection probes seen, the smallest box first (a point takes the first that holds it): box min (w its
		// blend), box max (w its block in the atlas), where it was seen from - their count the header's third word
		uint32 probes = 0;
		if (scene && probesOn && probeAtlas)
		{
			std::vector<std::pair<f32, ReflectionProbe*> > seen;
			for (ReflectionProbe* p : ReflectionProbes::All())
			{
				if (!p || p->GetScene() != scene || !p->GetOwner()) continue;
				const std::map<ReflectionProbe*, ProbeState>::const_iterator st = probeStates.find(p);
				if (st == probeStates.end() || !st->second.seen || st->second.slot < 0) continue;
				const Vec3 &e = p->GetExtents();
				seen.push_back(std::make_pair(e.x * e.y * e.z, p));
			}
			std::stable_sort(seen.begin(), seen.end(), [](const std::pair<f32, ReflectionProbe*> &a, const std::pair<f32, ReflectionProbe*> &b) { return a.first < b.first; });
			for (const std::pair<f32, ReflectionProbe*> &sp : seen)
			{
				if (count + occluders + probes >= kMaxLights) break;
				ReflectionProbe* p = sp.second;
				const ProbeState &st = probeStates[p];
				const Vec3 c = p->GetOwner()->GetWorldPosition() + p->GetBoxOffset(), &e = p->GetExtents();
				LightData &L = out[count + occluders + probes];
				memset(&L, 0, sizeof(L));
				L.positionRange[0] = c.x - e.x; L.positionRange[1] = c.y - e.y; L.positionRange[2] = c.z - e.z; L.positionRange[3] = p->GetBlend();
				L.radianceType[0] = c.x + e.x; L.radianceType[1] = c.y + e.y; L.radianceType[2] = c.z + e.z; L.radianceType[3] = (f32)st.slot;
				L.directionCosOuter[0] = st.seenFrom.x; L.directionCosOuter[1] = st.seenFrom.y; L.directionCosOuter[2] = st.seenFrom.z; L.directionCosOuter[3] = p->GetMirrorsOnly() ? 1.f : 0.f;
				probes++;
			}
		}
		// Then the DDGI's grid, in two entries: origin (w: probes a row of its atlases), spacing (w: a 1 when the probes
		// have their offsets), counts (w: the probes' count), resolutions (x irradiance, y visibility); the header's
		// fourth word 1
		uint32 giEntries = 0;
		if (gi && giIrradiance && count + occluders + probes + 2 <= kMaxLights)
		{
			LightData* G = &out[count + occluders + probes];
			memset(G, 0, 2 * sizeof(LightData));
			const ProbeAtlas &irr = gi->GetIrradianceAtlas(), &vis = gi->GetVisibilityAtlas();
			G[0].positionRange[0] = gi->origin.x; G[0].positionRange[1] = gi->origin.y; G[0].positionRange[2] = gi->origin.z; G[0].positionRange[3] = (f32)irr.GetProbesPerRow();
			G[0].radianceType[0] = gi->spacing.x; G[0].radianceType[1] = gi->spacing.y; G[0].radianceType[2] = gi->spacing.z; G[0].radianceType[3] = gi->GetProbeData().empty() ? 0.f : 1.f;
			G[0].directionCosOuter[0] = (f32)gi->counts[0]; G[0].directionCosOuter[1] = (f32)gi->counts[1]; G[0].directionCosOuter[2] = (f32)gi->counts[2]; G[0].directionCosOuter[3] = (f32)gi->ProbeCount();
			G[0].cosInner[0] = (f32)irr.GetResolution(); G[0].cosInner[1] = (f32)vis.GetResolution();
			// (its reflections: resolution, tiles a row, levels - 0 none - and the roughness the first is filtered for)
			const ProbeAtlas &rad = gi->GetRadianceAtlas();
			const bool reflects = giRadiance && rad.GetResolution() > 0;
			G[1].positionRange[0] = (f32)rad.GetResolution(); G[1].positionRange[1] = (f32)rad.GetProbesPerRow();
			G[1].positionRange[2] = reflects ? (f32)gi->GetRadianceLevels() : 0.f; G[1].positionRange[3] = DDGIVolume::MinRoughness();
			giEntries = 2;
		}
		((uint32*)base)[0] = count;
		((uint32*)base)[1] = occluders;
		((uint32*)base)[2] = probes;
		((uint32*)base)[3] = giEntries ? 1u : 0u;
		device->Upload(lightData, (uint64)slot * kLightDataSlot, base, 16 + sizeof(LightData) * std::max(count + occluders + probes + giEntries, 1u));
		return count;
	}

	void SceneRenderer::CreateSky()
	{
		const gfx::Format f = gfx::Format::RGBA16F;
		gfx::TextureDesc t; t.format = f; t.usage = gfx::TexColorTarget | gfx::TexSampled;
		t.width = 256; t.height = 64; t.debugName = "Renderer.Transmittance"; transmittance = MakeTexture(t);
		t.width = 192; t.height = 108; t.debugName = "Renderer.SkyView"; skyView = MakeTexture(t);
		t.debugName = "Renderer.SkyViewClouded"; skyViewClouded = MakeTexture(t);
		t.width = 9; t.height = 1; t.debugName = "Renderer.SkySH"; skySH = MakeTexture(t);
		t.format = gfx::Format::RGBA32F; t.width = 9; t.height = 16; t.debugName = "Renderer.SkySHPartial"; skySHPartial = MakeTexture(t);
		gfx::BufferDesc b; b.size = 256 * kFramesInFlight; b.usage = gfx::BufUniform; b.memory = gfx::Memory::Upload; b.debugName = "Renderer.SkyData";
		skyData = device->CreateBuffer(b);

		const gfx::BindingDesc frame = { 0, gfx::BindingKind::Uniform, true, true, false, true };
		const gfx::BindingDesc trans = { 1, gfx::BindingKind::Texture2D, false, true }, view = { 2, gfx::BindingKind::Texture2D, false, true }, samp = { 3, gfx::BindingKind::Sampler, false, true };
		gfx::GraphicsPipelineDesc p;
		p.vertex = fullscreenVS; p.cull = gfx::Cull::None; p.depthTest = p.depthWrite = false;
		p.colorCount = 1; p.colorFormats[0] = f;
		p.fragment = transmittanceFS; p.material = { frame }; p.debugName = "Renderer.Transmittance";
		transmittancePipeline = device->CreatePipeline(p);
		p.fragment = skyViewFS; p.material = { frame, trans, samp }; p.debugName = "Renderer.SkyView";
		skyViewPipeline = device->CreatePipeline(p);
		p.fragment = skyShFS; p.material = { frame, trans, view, samp }; p.debugName = "Renderer.SkySH";
		p.colorFormats[0] = gfx::Format::RGBA32F;
		skyShPipeline = device->CreatePipeline(p);
		p.fragment = skyShSumFS; p.material = { { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::Sampler, false, true } }; p.debugName = "Renderer.SkySHSum";
		p.colorFormats[0] = f;
		skyShSumPipeline = device->CreatePipeline(p);
		// (behind everything: only where the depth is still the clear's far - reversed Z, 0)
		p.fragment = skyFS; p.material = { frame, trans, view, samp, { 4, gfx::BindingKind::Uniform, false, true, false, true }, { 5, gfx::BindingKind::Texture2D, false, true } };
		p.colorFormats[0] = kHdrFormat; p.depthFormat = kDepthFormat; p.depthTest = true; p.depthWrite = false; p.depthCompare = gfx::Compare::GreaterEqual;
		p.samples = kSceneSamples;
		p.debugName = "Renderer.Sky";
		skyPipeline = device->CreatePipeline(p);
	}

	void SceneRenderer::RecordSkyboxTables(gfx::CommandList* cl, const uint32 frameOffset)
	{
		if (!skyboxTex || !device->PipelineReady(skyboxTablePipeline) || !device->PipelineReady(skyShPipeline) || !device->PipelineReady(skyShSumPipeline)) return;
		gfx::Device::BindGroupEntry e[4];
		e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
		e[1].binding = 1; e[1].texture = transmittance;
		e[2].binding = 2; e[2].texture = skyViewClouded;
		e[3].binding = 3; e[3].sampler = linearClamp;
		if (!skyShGroup) skyShGroup = device->CreateBindGroup(skyShPipeline, e, 4);
		if (!skyShSumGroup)
		{
			gfx::Device::BindGroupEntry s2[2]; s2[0].binding = 1; s2[0].texture = skySHPartial; s2[1].binding = 2; s2[1].sampler = linearClamp;
			skyShSumGroup = device->CreateBindGroup(skyShSumPipeline, s2, 2);
		}
		if (!skyboxTableGroup)
		{
			gfx::Device::BindGroupEntry k[3];
			k[0].binding = 0; k[0].buffer = frameData; k[0].size = sizeof(FrameData);
			k[1].binding = 1; k[1].texture = skyboxTex;
			k[2].binding = 2; k[2].sampler = linearClamp;
			skyboxTableGroup = device->CreateBindGroup(skyboxTablePipeline, k, 3);
		}
		auto pass = [&](gfx::Texture target, uint32 w, uint32 h, gfx::Pipeline pipe, gfx::BindGroup group, const bool frame, const char* name)
		{
			graph.Use(cl, { { target, gfx::Access::ColorTarget } });
			gfx::PassDesc pd; pd.colorCount = 1; pd.colors[0].texture = target; pd.colors[0].load = gfx::Load::DontCare;
			pd.width = w; pd.height = h; pd.debugName = name;
			cl->BeginPass(pd);
			cl->SetViewport(0.f, 0.f, (f32)w, (f32)h);
			cl->SetPipeline(pipe);
			cl->SetBindGroup(group, frame ? &frameOffset : nullptr, frame ? 1 : 0);
			cl->Draw(3, 1, 0, 0);
			cl->EndPass();
			graph.Use(cl, { { target, gfx::Access::ShaderRead } });
		};
		pass(skyViewClouded, 192, 108, skyboxTablePipeline, skyboxTableGroup, true, "SkyboxTable");
		pass(skySHPartial, 9, 16, skyShPipeline, skyShGroup, true, "SkySH");
		pass(skySH, 9, 1, skyShSumPipeline, skyShSumGroup, false, "SkySHSum");
	}

	void SceneRenderer::RecordSkyTables(gfx::CommandList* cl, const uint32 frameOffset, const uint32 slot)
	{
		if (!device->PipelineReady(transmittancePipeline) || !device->PipelineReady(skyViewPipeline) || !device->PipelineReady(skyShPipeline) || !device->PipelineReady(skyShSumPipeline)
			|| !device->PipelineReady(cloudsDomePipeline)) return;
		gfx::Device::BindGroupEntry e[4];
		e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
		e[1].binding = 1; e[1].texture = transmittance;
		e[2].binding = 2; e[2].texture = skyViewClouded;     // (the sky's light summed with its clouds: overcast is dimmer, and whiter)
		e[3].binding = 3; e[3].sampler = linearClamp;
		if (!transmittanceGroup) transmittanceGroup = device->CreateBindGroup(transmittancePipeline, e, 1);
		if (!skyViewGroup) { gfx::Device::BindGroupEntry v[3] = { e[0], e[1], e[3] }; skyViewGroup = device->CreateBindGroup(skyViewPipeline, v, 3); }
		if (!skyShGroup) skyShGroup = device->CreateBindGroup(skyShPipeline, e, 4);
		if (!skyShSumGroup)
		{
			gfx::Device::BindGroupEntry s2[2]; s2[0].binding = 1; s2[0].texture = skySHPartial; s2[1].binding = 2; s2[1].sampler = linearClamp;
			skyShSumGroup = device->CreateBindGroup(skyShSumPipeline, s2, 2);
		}
		auto pass = [&](gfx::Texture target, uint32 w, uint32 h, gfx::Pipeline pipe, gfx::BindGroup group, const char* name)
		{
			graph.Use(cl, { { target, gfx::Access::ColorTarget } });
			gfx::PassDesc pd; pd.colorCount = 1; pd.colors[0].texture = target; pd.colors[0].load = gfx::Load::DontCare;
			pd.width = w; pd.height = h; pd.debugName = name;
			cl->BeginPass(pd);
			cl->SetViewport(0.f, 0.f, (f32)w, (f32)h);
			cl->SetPipeline(pipe);
			cl->SetBindGroup(group, group == skyShSumGroup ? nullptr : &frameOffset, group == skyShSumGroup ? 0 : 1);
			cl->Draw(3, 1, 0, 0);
			cl->EndPass();
			graph.Use(cl, { { target, gfx::Access::ShaderRead } });
		};
		// (the transmittance depends on the air alone: made once)
		if (!transmittanceMade) { pass(transmittance, 256, 64, transmittancePipeline, transmittanceGroup, "Transmittance"); transmittanceMade = true; }
		pass(skyView, 192, 108, skyViewPipeline, skyViewGroup, "SkyView");
		// The same directions with the clouds in them (with no cloud, the sky as it is)
		{
			if (!cloudsDomeGroup)
			{
				gfx::Device::BindGroupEntry c[7];
				c[0].binding = 0; c[0].buffer = frameData; c[0].size = sizeof(FrameData);
				c[1].binding = 1; c[1].texture = cloudNoise;
				c[2].binding = 2; c[2].sampler = repeatLinear;
				c[3].binding = 3; c[3].texture = skyView;
				c[4].binding = 4; c[4].sampler = linearClamp;
				c[5].binding = 5; c[5].buffer = skyData; c[5].size = 192;
				c[6].binding = 6; c[6].texture = transmittance;      // (its history is not read)
				cloudsDomeGroup = device->CreateBindGroup(cloudsDomePipeline, c, 7);
			}
			graph.Use(cl, { { skyViewClouded, gfx::Access::ColorTarget } });
			gfx::PassDesc pd; pd.colorCount = 1; pd.colors[0].texture = skyViewClouded; pd.colors[0].load = gfx::Load::DontCare;
			pd.width = 192; pd.height = 108; pd.debugName = "CloudsDome";
			cl->BeginPass(pd);
			cl->SetViewport(0.f, 0.f, 192.f, 108.f);
			cl->SetPipeline(cloudsDomePipeline);
			const uint32 offsets[2] = { frameOffset, slot * 256 };
			cl->SetBindGroup(cloudsDomeGroup, offsets, 2);
			cl->Draw(3, 1, 0, 0);
			cl->EndPass();
			graph.Use(cl, { { skyViewClouded, gfx::Access::ShaderRead } });
		}
		pass(skySHPartial, 9, 16, skyShPipeline, skyShGroup, "SkySH");
		pass(skySH, 9, 1, skyShSumPipeline, skyShSumGroup, "SkySHSum");
	}

	void SceneRenderer::CreateAO()
	{
		gfx::SamplerDesc pd; pd.min = pd.mag = pd.mip = gfx::Filter::Nearest; pd.u = pd.v = pd.w = gfx::Address::Clamp; pd.anisotropy = 1.f;
		pointClamp = device->CreateSampler(pd);
		const gfx::BindingDesc frame = { 0, gfx::BindingKind::Uniform, true, true, false, true };
		gfx::GraphicsPipelineDesc d;
		d.vertex = depthVS; d.fragment = velocityFS; d.material = { frame, { 1, gfx::BindingKind::Uniform, true, false, false, true }, { 2, gfx::BindingKind::StorageRead, true, false } };
		d.drawDataBytes = 208;
		d.bindings = { { 0, (uint16_t)sizeof(Vertex), false } };
		d.attributes = { { 0, 0, gfx::Format::RGB32F, 0 } };
		d.cull = gfx::Cull::None; d.depthTest = d.depthWrite = true; d.depthCompare = gfx::Compare::GreaterEqual;
		d.colorCount = 1; d.colorFormats[0] = gfx::Format::RG16F; d.depthFormat = kDepthFormat; d.debugName = "Renderer.DepthPrepass";     // (and each surface's move on screen)
		depthPipeline = device->CreatePipeline(d);
		const auto culled = [this](const gfx::GraphicsPipelineDesc &whole, const int kind)
		{
			for (int front = 0; front < 2; front++)
			{
				gfx::GraphicsPipelineDesc c = whole; c.cull = front ? gfx::Cull::Front : gfx::Cull::Back; c.frontCounterClockwise = true;
				depthCulled[front][kind] = device->CreatePipeline(c);
			}
		};
		culled(d, 0);
		{
			gfx::GraphicsPipelineDesc ds = d;
			ds.vertex = depthSkinVS; ds.bindings.push_back({ 2, 32, false });
			ds.attributes.push_back({ 8, 2, gfx::Format::RGBA32F, 0 }); ds.attributes.push_back({ 9, 2, gfx::Format::RGBA32F, 16 });
			ds.debugName = "Renderer.DepthPrepass (skinned)";
			depthSkinPipeline = device->CreatePipeline(ds); culled(ds, 2);
		}
		{
			// (alpha-cut: the texcoord in, and the base colour map and its sampler for the cut)
			gfx::GraphicsPipelineDesc da = d;
			da.vertex = depthAlphaVS; da.fragment = depthAlphaFS;
			da.material.push_back({ 3, gfx::BindingKind::Texture2D, false, true }); da.material.push_back({ 4, gfx::BindingKind::Sampler, false, true });
			da.attributes.push_back({ 2, 0, gfx::Format::RG32F, 24 });
			da.debugName = "Renderer.DepthPrepass (alpha)";
			depthAlphaPipeline = device->CreatePipeline(da); culled(da, 3);
			da.vertex = depthInstAlphaVS; AddInstanceStream(da); da.debugName = "Renderer.DepthPrepass (instanced, alpha)";
			depthInstAlphaPipeline = device->CreatePipeline(da); culled(da, 4);
		}
		{
			// (impostors: their light's own vertex stage, cut by their three views - impostordepth.frag)
			gfx::GraphicsPipelineDesc di = d;
			di.vertex = surfaceImpostorPlainVS; di.fragment = impostorDepthFS; di.drawDataBytes = sizeof(DrawData);
			di.material = { frame, { 1, gfx::BindingKind::Uniform, false, true, false, true }, { 2, gfx::BindingKind::Texture2D, false, true },
				{ 3, gfx::BindingKind::Texture2D, false, true }, { 4, gfx::BindingKind::Sampler, false, true } };
			di.attributes = { { 0, 0, gfx::Format::RGB32F, 0 }, { 1, 0, gfx::Format::RGB32F, 12 }, { 2, 0, gfx::Format::RG32F, 24 } };
			di.debugName = "Renderer.DepthPrepass (impostor)";
			impostorDepthPipeline[0] = device->CreatePipeline(di);
			di.vertex = surfaceImpostorVS; AddInstanceStream(di); di.debugName = "Renderer.DepthPrepass (impostor, instanced)";
			impostorDepthPipeline[1] = device->CreatePipeline(di);
		}
		d.vertex = depthInstVS; AddInstanceStream(d); d.debugName = "Renderer.DepthPrepass (instanced)";
		depthInstPipeline = device->CreatePipeline(d); culled(d, 1);
		{
			gfx::GraphicsPipelineDesc sd;
			sd.vertex = fullscreenVS; sd.fragment = sceneDepthFS; sd.cull = gfx::Cull::None;
			sd.material = { { 0, gfx::BindingKind::Uniform, true, true, false, true }, { 1, gfx::BindingKind::DepthTexture, false, true }, { 2, gfx::BindingKind::Sampler, false, true } };
			sd.depthTest = sd.depthWrite = true; sd.depthCompare = gfx::Compare::Always; sd.colorWrite = false;
			sd.colorCount = 1; sd.colorFormats[0] = kHdrFormat; sd.depthFormat = kDepthFormat; sd.debugName = "Renderer.SceneDepth";
			sceneDepthPipeline = device->CreatePipeline(sd);
		}
		gfx::GraphicsPipelineDesc g;
		g.vertex = fullscreenVS; g.cull = gfx::Cull::None; g.depthTest = g.depthWrite = false;
		g.colorCount = 1; g.colorFormats[0] = gfx::Format::R8;
		g.fragment = gtaoFS; g.material = { frame, { 1, gfx::BindingKind::DepthTexture, false, true }, { 2, gfx::BindingKind::Sampler, false, true } };
		g.drawDataBytes = 16;     // (its radius and strength - gtao.frag; the blur's direction)
		g.debugName = "Renderer.GTAO";
		gtaoPipeline = device->CreatePipeline(g);
		g.fragment = aoBlurFS; g.material.push_back({ 3, gfx::BindingKind::Texture2D, false, true });
		g.drawDataBytes = 16; g.debugName = "Renderer.AOBlur";
		aoBlurPipeline = device->CreatePipeline(g);
	}

	// Whether this frame's scene pass can start from the prepass's depth (scenedepth.frag): a perspective view, one sample,
	// its pipelines ready. PYROS_DEPTH_AGAIN: never - what is round the eye and the plants draw their depth again, to compare
	bool SceneRenderer::SceneDepthReady(const bool perspective) const
	{
		static const TestSwitch again("PYROS_DEPTH_AGAIN");
		if (again.On() || kSceneSamples > 1 || !perspective || !device->PipelineReady(sceneDepthPipeline)) return false;
		for (const gfx::Pipeline (&row)[5] : depthCulled) for (const gfx::Pipeline &p : row) if (!device->PipelineReady(p)) return false;
		return true;
	}

	// Whether this frame's big instanced sets are tested against its solid things' depth: there are some, and the picture is
	// one worth it (PYROS_PLANT_OCCLUSION=0: never, to compare)
	bool SceneRenderer::CullsByDepth() const
	{
		static const TestSwitch unwanted("PYROS_PLANT_OCCLUSION", "0");
		if (unwanted.On() || !cullPerspective || !depthTiles || !device->PipelineReady(depthTilesPipeline) || !device->PipelineReady(instanceCullPipeline)
			|| !device->PipelineReady(depthPipeline)) return false;
		for (const DrawItem &it : items) if (it.cullArgs) return true;
		return false;
	}

	void SceneRenderer::RecordDepthTiles(gfx::CommandList* cl)
	{
		if (!depthTilesGroup)
		{
			gfx::Device::BindGroupEntry e[3];
			e[0].binding = 1; e[0].texture = prepassDepth;
			e[1].binding = 2; e[1].sampler = pointClamp;
			e[2].binding = 3; e[2].buffer = depthTiles; e[2].size = depthTilesBytes;
			depthTilesGroup = device->CreateBindGroup(depthTilesPipeline, e, 3);
		}
		const uint32 tx = (targetWidth + kDepthTile - 1) / kDepthTile, ty = (targetHeight + kDepthTile - 1) / kDepthTile;
		f32 dd[20]; memcpy(dd, cullViewProjection.m, 64);
		dd[16] = (f32)targetWidth; dd[17] = (f32)targetHeight; dd[18] = (f32)tx; dd[19] = (f32)ty;
		cl->SetPipeline(depthTilesPipeline);
		cl->SetBindGroup(depthTilesGroup, nullptr, 0);
		cl->DrawData(dd, sizeof(dd));
		cl->Dispatch((tx + 7) / 8, (ty + 7) / 8, 1);
		gfx::Barrier b; b.buffer = depthTiles; b.from = gfx::Access::ShaderWrite; b.to = gfx::Access::ShaderRead;
		cl->Barriers(&b, 1);
	}

	// (PYROS_IMPOSTOR_PREPASS=0: impostors left to the lit pass alone, to compare)
	static bool ImpostorsInPrepass() { static const TestSwitch unwanted("PYROS_IMPOSTOR_PREPASS", "0"); return !unwanted.On(); }

	void SceneRenderer::RecordDepthAndAO(gfx::CommandList* cl, SceneGraph* scene, const uint32 frameOffset, const bool cullByDepth)
	{
		// The depth prepass
		graph.Use(cl, { { prepassDepth, gfx::Access::DepthTarget } });
		graph.Use(cl, { { velocityTex, gfx::Access::ColorTarget } });
		gfx::PassDesc pass; pass.colorCount = 1;
		// (where nothing is drawn, a move no surface has: the resolve then goes by the depth)
		pass.colors[0].texture = velocityTex; pass.colors[0].load = gfx::Load::Clear; pass.colors[0].store = gfx::StoreOp::Store;
		pass.colors[0].clear[0] = pass.colors[0].clear[1] = 10000.f; pass.colors[0].clear[2] = pass.colors[0].clear[3] = 0.f;
		pass.depth.texture = prepassDepth; pass.depth.clear = 0.f; pass.depth.store = gfx::StoreOp::Store;
		pass.width = targetWidth; pass.height = targetHeight; pass.debugName = "DepthPrepass";
		// (in two halves where plants are to be tested against the rest: what is solid, what that hides, then the plants left)
		for (int half = 0; half < (cullByDepth ? 2 : 1); half++)
		{
		if (half == 1)
		{
			graph.Use(cl, { { prepassDepth, gfx::Access::ShaderRead } });
			RecordDepthTiles(cl);
			RecordInstanceCull(cl, (uint32)(frameNumber % kFramesInFlight), true);
			graph.Use(cl, { { prepassDepth, gfx::Access::DepthTarget } });
			pass.colors[0].load = gfx::Load::Keep; pass.depth.load = gfx::Load::Keep; pass.debugName = "DepthPrepass (plants)";
		}
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)targetWidth, (f32)targetHeight);
		if (scene && device->PipelineReady(depthPipeline))
		{
			if (!depthGroup)
			{
				gfx::Device::BindGroupEntry e[3]; e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
				e[1].binding = 1; e[1].buffer = taaData; e[1].size = 208;
				e[2].binding = 2; e[2].buffer = bonePalette;
				depthGroup = device->CreateBindGroup(depthPipeline, e, 3);
			}
			const uint32 depthOffsets[2] = { frameOffset, (uint32)(frameNumber % kFramesInFlight) * 256 };
			cl->SetPipeline(depthPipeline);
			cl->SetBindGroup(depthGroup, depthOffsets, 2);
			const bool instReady = device->PipelineReady(depthInstPipeline);
			int instBound = 0;
			// (what it draws: the opaque, not alpha-cut, not moved by a vertex stage of its own; in their order - by mesh
			// within a material - so the same mesh one after another is one instanced draw)
			std::vector<uint32> depthOrder, ownVertices, impostors;
			depthOrder.reserve(opaqueOrder.size());
			// (alpha-cut surfaces - foliage - too, cut by their base colour's alpha, where those pipelines are ready: the lit
			// pass then rejects a crown's hidden leaves before lighting them)
			const bool alphaReady = device->PipelineReady(depthAlphaPipeline) && device->PipelineReady(depthInstAlphaPipeline);
			for (uint32 i : opaqueOrder)
			{
				const DrawItem &it = items[i];
				if (cullByDepth && (it.cullArgs ? 1 : 0) != half) continue;
				// (a surface of its own that may let a pixel go: whole here, what is seen through it would be missing from the light)
				if (sceneDepth && it.mayDiscard) continue;
				if (it.material && it.alphaTestOption && !it.impostor && !(alphaReady && it.alphaCut && it.baseMap && !it.skinned)) continue;
				if (it.lodFade != 0.f && !it.impostor && !alphaReady) continue;     // (a crossfade's levels: in the prepass dithered, or not at all)
				if (it.impostor) { impostors.push_back(i); continue; }     // (cut by a stage of their own, below)
				if (it.movesItself) { ownVertices.push_back(i); continue; }     // (drawn by their own vertex stage, below)
				if (it.instances && !instReady) continue;
				depthOrder.push_back(i);
			}
			static const Matrix identity;
			for (size_t k = 0; k < depthOrder.size();)
			{
				const DrawItem &it = items[depthOrder[k]];
				size_t e = k + 1;
				if (instReady && !it.instances)
					while (e < depthOrder.size() && items[depthOrder[e]].gpu == it.gpu && !items[depthOrder[e]].instances && !items[depthOrder[e]].moved && !it.moved && !it.skinned && !items[depthOrder[e]].skinned
						&& SameWind(items[depthOrder[e]], it) && items[depthOrder[e]].alphaCut == it.alphaCut && it.lodFade == 0.f && items[depthOrder[e]].lodFade == 0.f
						&& items[depthOrder[e]].sided == it.sided && items[depthOrder[e]].cull == it.cull
						&& (!it.alphaCut || items[depthOrder[e]].material == it.material)) e++;     // (a batch carries no last-frame matrices: what moved, alone)
				uint64 batchAt = 0;
				const uint32 count = (uint32)(e - k);
				const bool batch = count > 1 && BatchWrite(depthOrder, (uint32)k, count, batchAt);
				const uint32 drawn = batch ? 1 : count;
				for (uint32 d = 0; d < drawn; d++)
				{
					const DrawItem &di = items[depthOrder[k + d]];
					const bool instanced = batch || di.instances;
					// (the pipeline: 0 plain, 1 instanced, 2 skinned; alpha-cut 3 plain, 4 instanced - each with its base colour map's group)
					const bool cut = (di.alphaCut || di.lodFade != 0.f || di.fades) && di.baseMap;
					const int want = cut ? (instanced ? 4 : 3) : instanced ? 1 : di.skinned ? 2 : 0;
					if (want == 2 && !device->PipelineReady(depthSkinPipeline)) continue;
					// (the faces the light culls, culled here too where the light starts from this depth)
					// (and faces back to back, each with a picture of its own - SidedFor: only the one towards the eye, as the light. Both
					// laid down, the back one's picture - its mirror image - left holes in the light wherever it passed the front's)
					const int side = !sceneDepth ? -1 : di.sided ? 0 : di.cull == CullFace::DoubleSided ? -1 : di.cull == CullFace::FrontFace ? 1 : 0;
					if (cut)
					{
						gfx::BindGroup &g = depthAlphaGroups[di.baseMap.id];
						if (!g)
						{
							gfx::Device::BindGroupEntry e[5]; e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
							e[1].binding = 1; e[1].buffer = taaData; e[1].size = 208;
							e[2].binding = 2; e[2].buffer = bonePalette;
							e[3].binding = 3; e[3].texture = di.baseMap;
							e[4].binding = 4; e[4].sampler = materialSampler;
							g = device->CreateBindGroup(depthAlphaPipeline, e, 5);
						}
						cl->SetPipeline(side >= 0 ? depthCulled[side][want] : want == 4 ? depthInstAlphaPipeline : depthAlphaPipeline); cl->SetBindGroup(g, depthOffsets, 2); instBound = -1;
					}
					else if (want + (side + 1) * 8 != instBound) { cl->SetPipeline(side >= 0 ? depthCulled[side][want] : want == 1 ? depthInstPipeline : want == 2 ? depthSkinPipeline : depthPipeline); cl->SetBindGroup(depthGroup, depthOffsets, 2); instBound = want + (side + 1) * 8; }
					f32 models[52] = {};
					if (cut)
					{
						models[40] = di.uv[0]; models[41] = di.uv[1]; models[42] = di.uv[2]; models[43] = di.uv[3];
						models[44] = di.alphaCut ? di.alphaCutoff : 0.f;
						models[47] = di.lodFade;     // (a crossfade's dither - depthalpha.frag)
					}
					memcpy(models, batch ? identity.m : di.model.m, 64); memcpy(models + 16, batch ? identity.m : di.previousModel.m, 64);
					models[46] = di.lensCut && lensCutting ? 1.f : 0.f;     // (cut by the screen's lens: its depth not in the glass - depth.vert's alpha.z)
					models[32] = (f32)di.boneBase; models[33] = drawSeconds; models[34] = drawPreviousSeconds;
					models[36] = di.wind[0]; models[37] = di.wind[1]; models[38] = di.wind[2]; models[39] = di.wind[3];
					if (!batch) memcpy(models + 48, di.shape, sizeof(di.shape));
					cl->DrawData(models, sizeof(models));
					if (!batch) { DrawItemGeometry(cl, di, true); continue; }
					cl->SetVertexBuffer(0, di.gpu->vertices, 0);
					cl->SetVertexBuffer(1, batchRing, batchAt);
					cl->SetIndexBuffer(di.sided ? di.gpu->sided : di.gpu->indices, 0, true);
					cl->DrawIndexed(di.sided ? di.gpu->sidedCount : di.gpu->indexCount, count, 0, 0, 0);
				}
				k = e;
			}
			// Impostors: with their depth and their move on screen here, the temporal resolve follows a tree as one drives past
			// it (without, it took it for the sky behind and smeared it), and the light meets each pixel of a wood once
			if (ImpostorsInPrepass())
			for (uint32 i : impostors)
			{
				const DrawItem &it = items[i];
				const gfx::Pipeline p = impostorDepthPipeline[it.instances ? 1 : 0];
				if (it.dataIndex == ~0u || !it.baseMap || !it.impostorNormal || !device->PipelineReady(p)) continue;
				gfx::BindGroup &g = impostorDepthGroups[std::make_pair(it.baseMap.id, it.impostorNormal.id)];
				if (!g)
				{
					gfx::Device::BindGroupEntry e[5]; e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
					e[1].binding = 1; e[1].buffer = taaData; e[1].size = 208;
					e[2].binding = 2; e[2].texture = it.baseMap;
					e[3].binding = 3; e[3].texture = it.impostorNormal;
					e[4].binding = 4; e[4].sampler = materialSampler;
					g = device->CreateBindGroup(p, e, 5);
				}
				cl->SetPipeline(p);
				cl->SetBindGroup(g, depthOffsets, 2);
				DrawData dd;
				memcpy(&dd, &itemData[it.dataIndex], sizeof(dd));
				cl->DrawData(&dd, sizeof(dd));
				DrawItemGeometry(cl, it, true);
			}
			// Surfaces that move their own vertices (the sea's sheet): through their own vertex stage, where they are
			const uint32 slot = (uint32)(frameNumber % kFramesInFlight);
			for (uint32 i : ownVertices)
			{
				const DrawItem &it = items[i];
				// (its pipeline, group and parameters made as the frame was prepared - PrepareItems)
				if (!it.custom || !it.customPrepass || !it.customPrepassGroup || !device->PipelineReady(it.customPrepass) || it.dataIndex == ~0u) continue;
				cl->SetPipeline(it.customPrepass);
				const uint32 offsets[4] = { frameOffset, slot * kLightDataSlot, slot * kShadowDataSlot, it.customParams };
				cl->SetBindGroup(it.customPrepassGroup, offsets, 4);
				DrawData dd;
				memcpy(&dd, &itemData[it.dataIndex], sizeof(dd));
				cl->DrawData(&dd, sizeof(dd));
				DrawItemGeometry(cl, it);
			}
		}
		cl->EndPass();
		}
		graph.Use(cl, { { velocityTex, gfx::Access::ShaderRead } });
		graph.Use(cl, { { prepassDepth, gfx::Access::ShaderRead } });

		// GTAO, then the blur both ways: aoA -> aoB -> aoA
		const uint32 w = std::max(1u, targetWidth / 2), h = std::max(1u, targetHeight / 2);
		if (!device->PipelineReady(gtaoPipeline) || !device->PipelineReady(aoBlurPipeline)) return;
		gfx::Device::BindGroupEntry e[4];
		e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
		e[1].binding = 1; e[1].texture = prepassDepth;
		e[2].binding = 2; e[2].sampler = pointClamp;
		if (!gtaoGroup) gtaoGroup = device->CreateBindGroup(gtaoPipeline, e, 3);
		e[3].binding = 3; e[3].texture = aoA;
		if (!aoBlurGroupH) aoBlurGroupH = device->CreateBindGroup(aoBlurPipeline, e, 4);
		e[3].texture = aoB;
		if (!aoBlurGroupV) aoBlurGroupV = device->CreateBindGroup(aoBlurPipeline, e, 4);
		auto pass2 = [&](gfx::Texture target, gfx::Pipeline pipe, gfx::BindGroup group, const f32* dir, const char* name)
		{
			graph.Use(cl, { { target, gfx::Access::ColorTarget } });
			gfx::PassDesc pd; pd.colorCount = 1; pd.colors[0].texture = target; pd.colors[0].load = gfx::Load::DontCare;
			pd.width = w; pd.height = h; pd.debugName = name;
			cl->BeginPass(pd);
			cl->SetViewport(0.f, 0.f, (f32)w, (f32)h);
			cl->SetPipeline(pipe);
			if (dir) cl->DrawData(dir, 16);
			cl->SetBindGroup(group, &frameOffset, 1);
			cl->Draw(3, 1, 0, 0);
			cl->EndPass();
			graph.Use(cl, { { target, gfx::Access::ShaderRead } });
		};
		const f32 horizontal[4] = { 1.f / w, 0.f, 0.f, 0.f }, vertical[4] = { 0.f, 1.f / h, 0.f, 0.f };
		const f32 aoParams[4] = { aoRadius, aoStrength, 0.f, 0.f };
		pass2(aoA, gtaoPipeline, gtaoGroup, aoParams, "GTAO");
		pass2(aoB, aoBlurPipeline, aoBlurGroupH, horizontal, "AOBlurH");
		pass2(aoA, aoBlurPipeline, aoBlurGroupV, vertical, "AOBlurV");
	}

	void SceneRenderer::CreatePost()
	{
		const gfx::BindingDesc src = { 1, gfx::BindingKind::Texture2D, false, true }, samp = { 2, gfx::BindingKind::Sampler, false, true };
		gfx::GraphicsPipelineDesc p;
		p.vertex = fullscreenVS; p.cull = gfx::Cull::None; p.depthTest = p.depthWrite = false; p.colorCount = 1;
		p.material = { src, samp }; p.drawDataBytes = 32;
		p.colorFormats[0] = BloomFormat();
		p.fragment = bloomDownFS; p.debugName = "Renderer.BloomDown"; bloomDownPipeline = device->CreatePipeline(p);
		{
			// (a reflection probe's six views into its block of the probe atlas, a level of roughness a draw)
			gfx::GraphicsPipelineDesc f = p;
			f.material.clear();
			for (uint32_t b = 1; b <= 6; b++) f.material.push_back({ b, gfx::BindingKind::Texture2D, false, true });
			f.material.push_back({ 7, gfx::BindingKind::Sampler, false, true });
			f.colorFormats[0] = kHdrFormat; f.fragment = probeFilterFS; f.debugName = "Renderer.ProbeFilter";
			probeFilterPipeline = device->CreatePipeline(f);
		}
		p.fragment = bloomUpFS; p.blend[0] = gfx::Blend::Additive; p.debugName = "Renderer.BloomUp"; bloomUpPipeline = device->CreatePipeline(p);
		p.blend[0] = gfx::Blend::Opaque; p.drawDataBytes = 0;
		p.colorFormats[0] = gfx::Format::RG32F;
		{
			// (with the prepass's depth: metered on what was drawn - SceneRenderer::RecordBloomAndExposure)
			gfx::GraphicsPipelineDesc l = p;
			l.material.push_back({ 3, gfx::BindingKind::DepthTexture, false, true }); l.drawDataBytes = 16;
			l.fragment = luminanceFS; l.debugName = "Renderer.Luminance"; luminancePipeline = device->CreatePipeline(l);
		}
		p.fragment = reduceFS; p.debugName = "Renderer.Reduce"; reducePipeline = device->CreatePipeline(p);
		p.colorFormats[0] = gfx::Format::R32F; p.drawDataBytes = 16;
		p.material = { { 0, gfx::BindingKind::Uniform, true, true, false, true }, { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::Texture2D, false, true }, { 3, gfx::BindingKind::Sampler, false, true } };
		p.fragment = adaptFS; p.debugName = "Renderer.Adapt"; adaptPipeline = device->CreatePipeline(p);
		gfx::TextureDesc t; t.usage = gfx::TexColorTarget | gfx::TexSampled; t.format = gfx::Format::RG32F;
		t.width = t.height = 64; t.debugName = "Renderer.Lum64"; lum64 = MakeTexture(t);
		t.width = t.height = 16; t.debugName = "Renderer.Lum16"; lum16 = MakeTexture(t);
		t.width = t.height = 4; t.debugName = "Renderer.Lum4"; lum4 = MakeTexture(t);
		t.width = t.height = 1; t.debugName = "Renderer.Lum1"; lum1 = MakeTexture(t);
		t.format = gfx::Format::R32F; t.debugName = "Renderer.Exposure";
		const f32 one = 1.f; gfx::TextureData d; d.bytes = &one; d.size = 4;
		exposureTex[0] = MakeTexture(t, &d, 1); exposureTex[1] = MakeTexture(t, &d, 1);
	}

	void SceneRenderer::RecordBloomAndExposure(gfx::CommandList* cl, const uint32 frameOffset)
	{
		for (gfx::Pipeline p : { bloomDownPipeline, bloomUpPipeline, luminancePipeline, reducePipeline, adaptPipeline }) if (!device->PipelineReady(p)) return;
		auto group = [&](gfx::BindGroup &g, gfx::Pipeline layout, gfx::Texture source, gfx::Sampler sampler)
		{
			if (g) return g;
			gfx::Device::BindGroupEntry e[2]; e[0].binding = 1; e[0].texture = source; e[1].binding = 2; e[1].sampler = sampler;
			g = device->CreateBindGroup(layout, e, 2);
			return g;
		};
		auto pass = [&](gfx::Texture target, uint32 w, uint32 h, gfx::Pipeline pipe, gfx::BindGroup g, const void* dd, uint32 ddBytes, bool keep, const char* name, const uint32* offsets = nullptr, uint32 offsetCount = 0)
		{
			graph.Use(cl, { { target, gfx::Access::ColorTarget } });
			gfx::PassDesc pd; pd.colorCount = 1; pd.colors[0].texture = target; pd.colors[0].load = keep ? gfx::Load::Keep : gfx::Load::DontCare;
			pd.width = w; pd.height = h; pd.debugName = name;
			cl->BeginPass(pd);
			cl->SetViewport(0.f, 0.f, (f32)w, (f32)h);
			cl->SetPipeline(pipe);
			if (dd) cl->DrawData(dd, ddBytes);
			cl->SetBindGroup(g, offsets, offsetCount);
			cl->Draw(3, 1, 0, 0);
			cl->EndPass();
			graph.Use(cl, { { target, gfx::Access::ShaderRead } });
		};
		// Bloom: down the chain, then back up it, each level adding the one below
		for (uint32 i = 0; i < kBloomLevels; i++)
		{
			const gfx::Texture source = i == 0 ? picture : bloom[i - 1];
			const uint32 sw = i == 0 ? outputWidth : bloomW[i - 1], sh = i == 0 ? outputHeight : bloomH[i - 1];
			const f32 dd[8] = { 1.f / sw, 1.f / sh, 0.f, 0.f, i == 0 ? 1.f : 0.f, 0.f, 0.f, 0.f };
			pass(bloom[i], bloomW[i], bloomH[i], bloomDownPipeline, group(bloomDownGroup[i], bloomDownPipeline, source, linearClamp), dd, 32, false, "BloomDown");
		}
		for (int i = (int)kBloomLevels - 2; i >= 0; i--)
		{
			const f32 dd[8] = { 1.f / bloomW[i + 1], 1.f / bloomH[i + 1], 0.f, 0.f, 1.f, 0.f, 0.f, 0.f };
			pass(bloom[i], bloomW[i], bloomH[i], bloomUpPipeline, group(bloomUpGroup[i], bloomUpPipeline, bloom[i + 1], linearClamp), dd, 32, true, "BloomUp");
		}
		// Exposure: the scene's log luminance at 64x64, summed down to 1x1, then adapted from the last frame's
		if (!lumGroup)
		{
			gfx::Device::BindGroupEntry e[3]; e[0].binding = 1; e[0].texture = hdr; e[1].binding = 2; e[1].sampler = linearClamp; e[2].binding = 3; e[2].texture = prepassDepth;
			lumGroup = device->CreateBindGroup(luminancePipeline, e, 3);
		}
		const f32 meter[4] = { meterBackground ? 1.f : 0.f, meterDepth, 0.f, 0.f };
		pass(lum64, 64, 64, luminancePipeline, lumGroup, meter, 16, false, "Luminance");
		pass(lum16, 16, 16, reducePipeline, group(reduceGroup[0], reducePipeline, lum64, pointClamp), nullptr, 0, false, "Reduce");
		pass(lum4, 4, 4, reducePipeline, group(reduceGroup[1], reducePipeline, lum16, pointClamp), nullptr, 0, false, "Reduce");
		pass(lum1, 1, 1, reducePipeline, group(reduceGroup[2], reducePipeline, lum4, pointClamp), nullptr, 0, false, "Reduce");
		const uint32 cur = (uint32)(frameNumber & 1), prev = cur ^ 1;
		if (!adaptGroup[cur])
		{
			gfx::Device::BindGroupEntry e[4];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = lum1; e[2].binding = 2; e[2].texture = exposureTex[prev]; e[3].binding = 3; e[3].sampler = pointClamp;
			adaptGroup[cur] = device->CreateBindGroup(adaptPipeline, e, 4);
		}
		const f32 ap[4] = { rec.exposureEV, rec.autoExposure ? 1.f : 0.f, std::pow(2.f, rec.exposureEV), rec.exposureRestart ? 1.f : 0.f };
		pass(exposureTex[cur], 1, 1, adaptPipeline, adaptGroup[cur], ap, 16, false, "Adapt", &frameOffset, 1);
	}

	bool SceneRenderer::PrepareSunShadow(SceneGraph* scene, const View &view, const uint32 slot)
	{
		PYROS_PROFILE_SCOPE("R.PrepareSunShadow");
		ShadowData sd = {};
		sunShadowOn = false; focusOn = false;
		lastSunShadowFar = 0.f;     // (none, unless the sun below casts: Gather's next frame keeps off-screen casters this far)
		// The clouds' shadow map: where it lies and how dark (none until it is made)
		sd.cloudGrid[0] = Sky().cloudGrid[0]; sd.cloudGrid[1] = Sky().cloudGrid[1]; sd.cloudGrid[2] = 1.f / Sky().cloudGrid[2]; sd.cloudGrid[3] = Sky().cloudShadowOn ? cloudShadow : 0.f;
		// (the reflections: only once there is a last frame's picture to find things in)
		sd.rain[0] = (f32)rainTile;
		sd.rain[2] = aoDirect;     // (the AO's share on direct light - surface.frag)
		// (a deck of overcast all but puts the sun out, wherever its gaps are: the sun on surfaces dimmed by the cover - the
		// clouds' shadow map shapes it, this is the deck's whole weight - and only where there are clouds and a sky)
		{
			const f32 deck = std::min(std::max((cloudCover - 0.6f) / 0.35f, 0.f), 1.f);
			sd.rain[1] = skyOn ? 1.f - 0.85f * deck * deck * (3.f - 2.f * deck) : 1.f;
		}
		// (2: the rays' - uPreviousColor is theirs; 1: the screen's - also where traced ones were asked for and refused)
		sd.reflections[0] = RtReflections() && rtReflectTex ? 2.f : ScreenReflections() && hdrPreviousMade ? 1.f : 0.f;
		sd.reflections[1] = reflectionReach; sd.reflections[2] = (f32)reflectionSteps; sd.reflections[3] = (f32)(frameNumber % 1024);
		// The atlas, and the point and spot lights' tiles (WriteLights chose them)
		sd.atlas[0] = 1.f / kShadowAtlasW; sd.atlas[1] = 1.f / kShadowAtlasH; sd.atlas[2] = (f32)kLocalTile / kShadowAtlasW; sd.atlas[3] = (f32)kLocalTile / kShadowAtlasH;
		for (uint32 t = 0; t < localTiles.size(); t++)
		{
			if (!localTiles[t].used) continue;
			sd.localRect[t][0] = (f32)(kShadowAtlasW / 2 + (t % kLocalTilesAcross) * kLocalTile) / kShadowAtlasW;
			sd.localRect[t][1] = (f32)((t / kLocalTilesAcross) * kLocalTile) / kShadowAtlasH;
			sd.localRect[t][2] = localTiles[t].tanHalf;
			sd.localRect[t][3] = localTiles[t].softness;     // (its light's filter radius, texels - shadows.glsl's LocalShadow)
			memcpy(sd.local[t], localTiles[t].viewProjection.m, sizeof(sd.local[t]));
			device->Upload(cascadeData, (slot * kShadowSlots + kCascades + t) * 256, localTiles[t].viewProjection.m, sizeof(localTiles[t].viewProjection.m));
		}
		DirectionalLight* sun = nullptr;
		if (scene)
			for (IComponent* c : scene->GetLights())
				if (c && c->GetComponentType() == ComponentType::DirectionalLight) { sun = static_cast<DirectionalLight*>(c); break; }
		const Vec3 forward = (view.cameraWorld * Vec4(0.f, 0.f, -1.f, 0.f)).xyz().normalize();
		sd.cameraForward[0] = forward.x; sd.cameraForward[1] = forward.y; sd.cameraForward[2] = forward.z;
		if (sun && sun->IsCastingShadows() && sun->GetOwner() && sunShadowReach >= 0.f)
		{
			Vec3 toLight;
			sun->GetLightRadianceNow(&toLight);
			const Vec3 l = toLight.normalize() * -1.f;                       // (the way the light goes)
			const f32 shadowDistance = std::min(std::min(std::max(sun->GetShadowFar(), 10.f), 1000.f), sunShadowReach > 0.f ? std::max(sunShadowReach, 10.f) : 1e9f);
			lastSunShadowFar = shadowDistance; lastSunGoes = l;
			// (a shadow falls at most this many of its caster's sizes beyond it: the sun's slant - long when it is low)
			shadowStretch = std::sqrt(std::max(0.f, 1.f - l.y * l.y)) / std::max(std::fabs(l.y), 0.15f);
			shadowEye = view.cameraWorld.GetTranslation(); shadowForward = forward;
			shadowLightForward = l.dotProduct(forward);
			const f32 n = std::max(view.nearZ, 0.05f);
			const f32 aspect = view.height ? (f32)view.width / (f32)view.height : 1.f;
			const f32 tanY = std::tan(view.fovY * (f32)PI / 360.f), tanX = tanY * aspect;
			const Vec3 eye = view.cameraWorld.GetTranslation();
			const Vec3 right = (view.cameraWorld * Vec4(1.f, 0.f, 0.f, 0.f)).xyz().normalize(), up = (view.cameraWorld * Vec4(0.f, 1.f, 0.f, 0.f)).xyz().normalize();

			// The light's basis (a fixed one for a sun: its cascades only move by whole texels)
			const Vec3 helper = std::fabs(l.y) > 0.99f ? Vec3(1.f, 0.f, 0.f) : Vec3(0.f, 1.f, 0.f);
			const Vec3 lx = helper.cross(l).normalize(), ly = l.cross(lx).normalize();

			// How far toward the light the casters reach: every caster's sphere along the light's way
			f32 casterMin = 1e30f, casterMax = -1e30f;
			shadowFloorY = 1e30f;
			for (const DrawItem &it : items) shadowFloorY = std::min(shadowFloorY, it.center.y - it.radius);
			shadowLightDown = std::max(std::fabs(l.y), 0.15f);
			for (const DrawItem &it : items)
			{
				if (!it.caster) continue;
				const f32 d = it.center.dotProduct(l);
				casterMin = std::min(casterMin, d - it.radius); casterMax = std::max(casterMax, d + it.radius);
			}
			if (casterMin > casterMax) { device->Upload(shadowData, slot * kShadowDataSlot, &sd, sizeof(sd)); return false; }

			f32 prev = n;
			for (uint32 c = 0; c < kCascades; c++)
			{
				// Practical split: between logarithmic and uniform
				const f32 i = (f32)(c + 1) / kCascades;
				const f32 split = 0.8f * n * std::pow(shadowDistance / n, i) + 0.2f * (n + (shadowDistance - n) * i);
				// The slice's bounding sphere - the same size whatever way the camera turns (no shimmer)
				const f32 mid = (prev + split) * 0.5f;
				const Vec3 center = eye + forward * mid;
				f32 radius = 0.f;
				const f32 ds[2] = { prev, split };
				for (int k = 0; k < 2; k++)
					for (int sxi = -1; sxi <= 1; sxi += 2)
						for (int syi = -1; syi <= 1; syi += 2)
						{
							// (orthographic: the same width at every distance)
							const f32 sx = view.orthographic ? view.orthoHeight * 0.5f * aspect : tanX * ds[k], sy = view.orthographic ? view.orthoHeight * 0.5f : tanY * ds[k];
							const Vec3 corner = eye + forward * ds[k] + right * (sxi * sx) + up * (syi * sy);
							radius = std::max(radius, (corner - center).magnitude());
						}
				radius = std::ceil(radius * 16.f) / 16.f;
				// (a far cascade - the third and the fourth, by turns - as it was drawn last frame: at a hundred frames a second
				// and more, what it holds has moved a few centimetres, over texels as big. A little wider than its slice, for
				// how far the eye has gone and turned since. PYROS_CASCADES_EVERY=1: each every frame)
				static const TestSwitch turnsOff("PYROS_CASCADES_EVERY"), keepNone("PYROS_SHADOW_KEEP_OFF");
				static const bool turnsAlways = getenv("PYROS_CASCADES_TURNS") != nullptr;     // (at any frame rate: to look at)
				CascadeDrawn &was = cascadeDrawn[c];
				cascadeKept[c] = false;
				if (c >= 2 && !turnsOff.On() && !keepNone.On())
				{
					radius *= 1.02f;
					if (((frameNumber + c) & 1) && was.frame + 1 == frameNumber && shadowAtlasDrawn && device->PipelineReady(shadowClearPipeline)
						&& (postFrameSeconds < 0.0125f || turnsAlways) && was.reach == shadowDistance && (eye - was.eye).magnitude() < radius * 0.005f && forward.dotProduct(was.forward) > 0.99995f && l.dotProduct(was.light) > 0.999999f)
					{
						cascadeKept[c] = true;
						memcpy(sd.cascades[c], cascadeMatrix[c].m, sizeof(sd.cascades[c]));
						sd.splits[c] = split; sd.texelWorld[c] = was.texel;
						cascadeNear[c] = prev; cascadeFar[c] = split;
						prev = split;
						continue;
					}
				}
				was.reach = shadowDistance; was.eye = eye; was.forward = forward; was.light = l; was.frame = frameNumber;
				// Its centre in the light's plane, snapped to whole texels
				const f32 texel = 2.f * radius / kCascadeSize;
				f32 cx = center.dotProduct(lx), cy = center.dotProduct(ly);
				cx = std::floor(cx / texel) * texel; cy = std::floor(cy / texel) * texel;
				// Light view: x along lx, y along ly, looking down l; depth from the nearest caster to the farthest
				const f32 nearD = casterMin - 1.f, farD = std::max(casterMax, center.dotProduct(l) + radius) + 1.f;
				Matrix v;
				v.m[0] = lx.x; v.m[4] = lx.y; v.m[8] = lx.z;  v.m[12] = -cx;
				v.m[1] = ly.x; v.m[5] = ly.y; v.m[9] = ly.z;  v.m[13] = -cy;
				v.m[2] = l.x;  v.m[6] = l.y;  v.m[10] = l.z;  v.m[14] = 0.f;      // (z: distance along the light)
				v.m[3] = 0.f;  v.m[7] = 0.f;  v.m[11] = 0.f;  v.m[15] = 1.f;
				// Reversed Z ortho: depth 1 nearest the light, 0 farthest
				Matrix p;
				for (int k = 0; k < 16; k++) p.m[k] = 0.f;
				p.m[0] = 1.f / radius; p.m[5] = 1.f / radius;
				p.m[10] = -1.f / (farD - nearD); p.m[14] = farD / (farD - nearD);
				p.m[15] = 1.f;
				cascadeMatrix[c] = p * v;
				cascadeRadius[c] = radius;
				memcpy(sd.cascades[c], cascadeMatrix[c].m, sizeof(sd.cascades[c]));
				sd.splits[c] = split;
				sd.texelWorld[c] = texel; was.texel = texel;
				cascadeNear[c] = prev; cascadeFar[c] = split;
				prev = split;
			}
			sd.params[0] = sun->GetShadowSoftness(); sd.params[1] = 1.f; sd.params[2] = shadowDistance; sd.params[3] = 1.5f;     // (x: the sun's filter radius, texels)
			// The focus shadow: the same light's view, over the focus's sphere alone - its 2048 texels over a few metres
			focusOn = false;
			if (sun->GetShadowFocusRadius() > 0.f)
			{
				const f32 radius = sun->GetShadowFocusRadius();
				const Vec3 centre = sun->GetShadowFocusCentre();
				const f32 texel = 2.f * radius / kFocusSize;
				f32 cx = centre.dotProduct(lx), cy = centre.dotProduct(ly);
				cx = std::floor(cx / texel) * texel; cy = std::floor(cy / texel) * texel;
				const f32 nearD = casterMin - 1.f, farD = std::max(casterMax, centre.dotProduct(l) + radius) + 1.f;
				Matrix v;
				v.m[0] = lx.x; v.m[4] = lx.y; v.m[8] = lx.z;  v.m[12] = -cx;
				v.m[1] = ly.x; v.m[5] = ly.y; v.m[9] = ly.z;  v.m[13] = -cy;
				v.m[2] = l.x;  v.m[6] = l.y;  v.m[10] = l.z;  v.m[14] = 0.f;
				v.m[3] = 0.f;  v.m[7] = 0.f;  v.m[11] = 0.f;  v.m[15] = 1.f;
				Matrix p;
				for (int k = 0; k < 16; k++) p.m[k] = 0.f;
				p.m[0] = 1.f / radius; p.m[5] = 1.f / radius;
				p.m[10] = -1.f / (farD - nearD); p.m[14] = farD / (farD - nearD);
				p.m[15] = 1.f;
				focusMatrix = p * v; focusRadius = radius; focusOn = true;
				memcpy(sd.focus, focusMatrix.m, sizeof(sd.focus));
				sd.focusParams[0] = 1.f; sd.focusParams[1] = texel;
				device->Upload(cascadeData, (slot * kShadowSlots + kFocusSlot) * 256, focusMatrix.m, sizeof(focusMatrix.m));
			}
			sunShadowOn = true;
			// Each cascade's matrix for the shadow pass, in the frame's slots
			for (uint32 c = 0; c < kCascades; c++) device->Upload(cascadeData, (slot * kShadowSlots + c) * 256, cascadeMatrix[c].m, sizeof(cascadeMatrix[c].m));
		}
		device->Upload(shadowData, slot * kShadowDataSlot, &sd, sizeof(sd));
		return sunShadowOn;
	}

	void SceneRenderer::RecordSunShadow(gfx::CommandList* cl, SceneGraph* scene, const uint32 slot)
	{
		graph.Use(cl, { { shadowAtlas, gfx::Access::DepthTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 0;
		pass.depth.texture = shadowAtlas; pass.depth.clear = 0.f; pass.depth.store = gfx::StoreOp::Store;
		// (kept from frame to frame: each cascade and tile cleared as it is drawn again, the local tiles whose light and
		// casters are as they were left alone - a circuit's floodlights, a standing car's lamps. Until the clearing
		// pipeline is ready, the whole atlas cleared and drawn as before)
		static const bool keepOff = getenv("PYROS_SHADOW_KEEP_OFF") != nullptr, keepLog = getenv("PYROS_TILE_LOG") != nullptr;
		const bool keeping = !keepOff && shadowAtlasDrawn && device->PipelineReady(shadowClearPipeline);     // (its first pass clears all of it: nothing to keep)
		shadowAtlasDrawn = true;
		if (keeping) pass.depth.load = gfx::Load::Keep;
		else for (KeptTile &k : localKept) k.drawn = false;
		static const bool boxOff = getenv("PYROS_SHADOW_BOX_OFF") != nullptr;
		uint32 tilesKept = 0, tilesDrawn = 0; uint32 why[9] = {};     // (PYROS_TILE_LOG: why the drawn ones were - bones, wind, culled, fading, self-moved, its turn, new, casters, matrix)
		uint64 drawnTris[3] = {};     // (and the triangles drawn: into the tiles in pieces, into the tiles whole, into the cascades)
		pass.width = kShadowAtlasW; pass.height = kShadowAtlasH; pass.debugName = "Shadows";
		cl->BeginPass(pass);
		if ((sunShadowOn || localTilesUsed) && device->PipelineReady(shadowPipeline))
		{
			if (!shadowGroup)
			{
				gfx::Device::BindGroupEntry e[2]; e[0].binding = 0; e[0].buffer = cascadeData; e[0].size = 64;
				e[1].binding = 3; e[1].buffer = bonePalette;
				shadowGroup = device->CreateBindGroup(shadowPipeline, e, 2);
			}
			// (kinds: 1 instanced, 2 alpha-cut, 4 skinned - instanced and skinned never both)
			const bool ready[8] = { true, device->PipelineReady(shadowInstPipeline), device->PipelineReady(shadowAlphaPipeline), device->PipelineReady(shadowInstAlphaPipeline),
				device->PipelineReady(shadowSkinPipeline), false, device->PipelineReady(shadowSkinAlphaPipeline), false };
			const gfx::Pipeline pipes[8] = { shadowPipeline, shadowInstPipeline, shadowAlphaPipeline, shadowInstAlphaPipeline, shadowSkinPipeline, gfx::Pipeline(), shadowSkinAlphaPipeline, gfx::Pipeline() };
			// (the sun's cascades, then each local tile: one pass, a viewport each)
			const uint32 firstPass = sunShadowOn ? 0 : kCascades;
			// (and the focus shadow last: a pass of its own after the local tiles)
			const uint32 focusPass = kCascades + (uint32)localTiles.size();
			for (uint32 c = firstPass; c < focusPass + (focusOn && sunShadowOn ? 1u : 0u); c++)
			{
				const bool focus = c == focusPass;
				const bool local = c >= kCascades && !focus;
				const uint32 t = c - kCascades;
				if (local && (borrowing || !localTiles[t].used)) continue;
				if (!local && !focus && keeping && cascadeKept[c]) continue;     // (as it was drawn last frame: PrepareSunShadow)
				if (focus)
				{
					const uint32 x = kShadowAtlasW / 2, y = kShadowAtlasH - kFocusSize;
					cl->SetViewport((f32)x, (f32)y, (f32)kFocusSize, (f32)kFocusSize);
					cl->SetScissor((int32_t)x, (int32_t)y, kFocusSize, kFocusSize);
				}
				else if (!local)
				{
					cl->SetViewport((f32)((c & 1) * kCascadeSize), (f32)((c >> 1) * kCascadeSize), (f32)kCascadeSize, (f32)kCascadeSize);
					cl->SetScissor((int32_t)((c & 1) * kCascadeSize), (int32_t)((c >> 1) * kCascadeSize), kCascadeSize, kCascadeSize);
				}
				else
				{
					const uint32 x = kShadowAtlasW / 2 + (t % kLocalTilesAcross) * kLocalTile, y = (t / kLocalTilesAcross) * kLocalTile;
					cl->SetViewport((f32)x, (f32)y, (f32)kLocalTile, (f32)kLocalTile);
					cl->SetScissor((int32_t)x, (int32_t)y, kLocalTile, kLocalTile);
				}
				const uint32 offset = (slot * kShadowSlots + (focus ? kFocusSlot : c)) * 256;
				int boundKind = -1; gfx::BindGroup boundGroup;
				// (the casters this cascade or tile holds, in the casters' order)
				std::vector<uint32> visible;
				visible.reserve(casterOrder.size());
				for (uint32 ci : casterOrder)
				{
					const DrawItem &it = items[ci];
					const int kind = (it.instances ? 1 : 0) + (it.alphaCut ? 2 : 0) + (it.skinned ? 4 : 0);
					if (!ready[kind]) continue;
					if (focus)
					{
						// (only what the focus's square can hold - what stands round it, and what stands between it and the sun)
						const Vec4 lc = focusMatrix * Vec4(it.center, 1.f);
						const f32 rn = it.radius / focusRadius;
						if (lc.x + rn < -1.f || lc.x - rn > 1.f || lc.y + rn < -1.f || lc.y - rn > 1.f) continue;
					}
					else if (local)
					{
						// (only what this tile's frustum can hold: within the light's reach, inside its four sides)
						const LocalTile &lt = localTiles[t];
						const Vec4 vc = lt.view * Vec4(it.center, 1.f);
						const f32 depth = -vc.z, r = it.radius, slant = r * std::sqrt(1.f + lt.tanHalf * lt.tanHalf);
						if (depth + r < lt.nearZ || depth - r > lt.farZ) continue;
						if (lt.ortho) { if (std::fabs(vc.x) - r > lt.halfSize || std::fabs(vc.y) - r > lt.halfSize) continue; }
						else if (std::fabs(vc.x) - slant > depth * lt.tanHalf || std::fabs(vc.y) - slant > depth * lt.tanHalf) continue;
						// (and its box against the same sides, where its sphere passed: a part's sphere holds far more than the part -
						// a car's cabin, wheels and wing all stood "in" the light of its own headlamps, the lamp being inside each
						// one's sphere, and the whole car was drawn into both lamps' tiles to be clipped away: two thirds of every
						// triangle the local shadows drew at night. Only what stands still in its own space - bones, the wind, an
						// instanced set and a surface that moves its vertices reach past their mesh's box)
						if (!boxOff && it.gpu && it.gpu->boxed && !it.skinned && !it.instances && !it.movesItself && it.wind[0] <= 0.f)
						{
							const Matrix toLight = lt.view * it.model;
							const Vec3 &bc = it.gpu->center, &bh = it.gpu->half;
							uint32 out = 0x3f;      // (the sides every corner so far is outside of: near, far, left, right, below, above)
							for (uint32 k = 0; k < 8 && out; k++)
							{
								const Vec4 q = toLight * Vec4(bc.x + ((k & 1) ? bh.x : -bh.x), bc.y + ((k & 2) ? bh.y : -bh.y), bc.z + ((k & 4) ? bh.z : -bh.z), 1.f);
								const f32 d = -q.z, w = lt.ortho ? lt.halfSize : d * lt.tanHalf;
								uint32 o = 0;
								if (d < lt.nearZ) o |= 1; if (d > lt.farZ) o |= 2;
								if (q.x < -w) o |= 4; if (q.x > w) o |= 8; if (q.y < -w) o |= 16; if (q.y > w) o |= 32;
								out &= o;
							}
							if (out) continue;
						}
					}
					else
					{
						// (only into the cascades whose slice its shadow can reach - a blade of grass into the one it stands in. Its
						// shadow runs from it along the light as far as there is anything to fall on: with the light going away from
						// the eye, into every slice from its own outward; toward the eye, inward. A margin of its size alone held
						// for what stands on the ground, and dropped the shadows of what is high above what it shades - a teapot
						// in the air lost its shadow as the slice it fell in changed, and found it again a few metres on)
						// (how far it runs: down to the lowest thing drawn, at the light's slant - a blade of grass a hand's
						// width, a teapot in the air hundreds of metres - and only the way the light goes along the view)
						const f32 along = (it.center - shadowEye).dotProduct(shadowForward), reach = it.radius * (1.f + shadowStretch);
						const f32 run = std::max(0.f, it.center.y + it.radius - shadowFloorY) / shadowLightDown * std::fabs(shadowLightForward);
						const f32 lo = shadowLightForward < 0.f ? along - reach - run : along - reach, hi = shadowLightForward > 0.f ? along + reach + run : along + reach;
						if (hi < cascadeNear[c] || lo > cascadeFar[c]) continue;
						// (and only what this cascade's square can hold)
						const Vec4 lc = cascadeMatrix[c] * Vec4(it.center, 1.f);
						const f32 rn = it.radius / cascadeRadius[c];
						if (lc.x + rn < -1.f || lc.x - rn > 1.f || lc.y + rn < -1.f || lc.y - rn > 1.f) continue;
					}
					visible.push_back(ci);
				}
				if (local && keeping)
				{
					// (what the tile would be drawn with, as one number: each caster's mesh, place and cut. What moves by
					// itself - bones, the wind, a set culled or faded by the eye - is never the same twice; and each tile is
					// drawn again every 64th frame whatever it holds, for what the number cannot see - a texture streamed in)
					uint64 h = 1469598103934665603ull;
					const auto mix = [&h](const void* p, size_t n) { const uint8* b = (const uint8*)p; for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; } };
					const bool again = (frameNumber + t) % 64 == 0; bool alive = false;
					for (uint32 ci : visible)
					{
						const DrawItem &it = items[ci];
						if (it.skinned || it.wind[0] > 0.f || it.cullVisible || it.fades || it.movesItself) { alive = true; if (keepLog) { why[it.skinned ? 0 : it.cullVisible ? 2 : it.fades ? 3 : it.movesItself ? 4 : 1]++; } break; }
						mix(&it.gpu, sizeof(it.gpu)); mix(it.model.m, sizeof(it.model.m)); mix(&it.baseMap.id, sizeof(it.baseMap.id));
						mix(&it.alphaCutoff, sizeof(it.alphaCutoff)); mix(it.uv, sizeof(it.uv)); mix(it.shape, sizeof(it.shape)); mix(&it.lodFade, sizeof(it.lodFade));
						mix(&it.instances.id, sizeof(it.instances.id)); mix(&it.instanceCount, sizeof(it.instanceCount));
					}
					KeptTile &kept = localKept[t];
					if (!alive && !again && kept.drawn && kept.casters == h && memcmp(kept.viewProjection.m, localTiles[t].viewProjection.m, sizeof(kept.viewProjection.m)) == 0) { tilesKept++; continue; }
					if (keepLog && !alive) why[again ? 5 : !kept.drawn ? 6 : kept.casters != h ? 7 : 8]++;
					kept.drawn = !alive; kept.casters = h; kept.viewProjection = localTiles[t].viewProjection;
					tilesDrawn++;
				}
				if (keeping)
				{
					if (!shadowClearGroup)
					{
						gfx::Device::BindGroupEntry e[2]; e[0].binding = 0; e[0].buffer = cascadeData; e[0].size = 64;
						e[1].binding = 3; e[1].buffer = bonePalette;
						shadowClearGroup = device->CreateBindGroup(shadowClearPipeline, e, 2);
					}
					ShadowDrawData none = {};
					cl->SetPipeline(shadowClearPipeline); cl->SetBindGroup(shadowClearGroup, &offset, 1); cl->DrawData(&none, sizeof(none)); cl->Draw(3, 1, 0, 0);
				}
				for (size_t k = 0; k < visible.size();)
				{
					const DrawItem &it = items[visible[k]];
					const int kind = (it.instances ? 1 : 0) + (it.alphaCut ? 2 : 0) + (it.skinned ? 4 : 0);
					// (the same mesh - and alpha map - one after another: one instanced draw, where its pipeline is ready; a
					// skinned one alone - its pose is its own)
					size_t e = k + 1;
					if (!it.instances && !it.skinned && ready[kind | 1])
						while (e < visible.size())
						{
							const DrawItem &n = items[visible[e]];
							if (n.gpu != it.gpu || n.instances || n.alphaCut != it.alphaCut || (it.alphaCut && !(n.baseMap == it.baseMap)) || !SameWind(n, it)) break;
							e++;
						}
					const uint32 count = (uint32)(e - k);
					uint64 batchAt = 0;
					const bool batch = count > 1 && BatchWrite(visible, (uint32)k, count, batchAt);
					const uint32 drawn = batch ? 1 : count;
					for (uint32 d = 0; d < drawn; d++)
					{
						const DrawItem &di = items[visible[k + d]];
						const int drawKind = batch ? (kind | 1) : (di.instances ? 1 : 0) + (di.alphaCut ? 2 : 0) + (di.skinned ? 4 : 0);
						gfx::BindGroup g = shadowGroup;
						if (di.alphaCut)
						{
							gfx::BindGroup &a = shadowAlphaGroups[di.baseMap.id];
							if (!a)
							{
								gfx::Device::BindGroupEntry en[4];
								en[0].binding = 0; en[0].buffer = cascadeData; en[0].size = 64;
								en[1].binding = 1; en[1].texture = di.baseMap;
								en[2].binding = 2; en[2].sampler = materialSampler;
								en[3].binding = 3; en[3].buffer = bonePalette;
								a = device->CreateBindGroup(shadowAlphaPipeline, en, 4);
							}
							g = a;
						}
						if (drawKind != boundKind) { cl->SetPipeline(pipes[drawKind]); boundKind = drawKind; boundGroup = gfx::BindGroup(); }
						if (!(g == boundGroup)) { cl->SetBindGroup(g, &offset, 1); boundGroup = g; }
						ShadowDrawData dd = {};
						const Matrix model = batch ? Matrix() : di.model;
						memcpy(dd.model, model.m, sizeof(dd.model));
						if (di.alphaCut)
						{
							dd.uvTransform[0] = di.uv[0]; dd.uvTransform[1] = di.uv[1]; dd.uvTransform[2] = di.uv[2]; dd.uvTransform[3] = di.uv[3];
							dd.alpha[0] = di.alphaCutoff;
						}
						dd.skin[0] = (f32)di.boneBase; dd.skin[1] = drawSeconds;
						dd.wind[0] = di.wind[0]; dd.wind[1] = di.wind[1]; dd.wind[2] = di.wind[2]; dd.wind[3] = di.wind[3];
						if (!batch) { dd.shape[0] = di.shape[0]; dd.shape[1] = di.shape[1]; }
						cl->DrawData(&dd, sizeof(dd));
						if (!batch && di.gpu->chunked && di.radius > (focus ? focusRadius : local ? (localTiles[t].ortho ? localTiles[t].halfSize : localTiles[t].farZ * std::min(localTiles[t].tanHalf, 1.f)) : cascadeRadius[c]) * 0.25f && !di.instances && !di.skinned && di.wind[0] <= 0.f)
						{
							// (a mesh in pieces: the pieces this cascade or tile can hold, the ones next to each other one draw)
							const f32 scale = std::sqrt(std::max(di.model.m[0] * di.model.m[0] + di.model.m[1] * di.model.m[1] + di.model.m[2] * di.model.m[2], std::max(di.model.m[4] * di.model.m[4] + di.model.m[5] * di.model.m[5] + di.model.m[6] * di.model.m[6], di.model.m[8] * di.model.m[8] + di.model.m[9] * di.model.m[9] + di.model.m[10] * di.model.m[10])));
							const Matrix to = (focus ? focusMatrix : local ? localTiles[t].view : cascadeMatrix[c]) * di.model;
							const f32 across = focus ? focusRadius : local ? 1.f : cascadeRadius[c];
							cl->SetVertexBuffer(0, di.gpu->vertices, 0);
							cl->SetIndexBuffer(di.gpu->chunked, 0, true);
							uint32 runFirst = 0, runCount = 0;
							const auto holds = [&](const MeshGpu::Chunk &ch) -> bool
							{
								const Vec4 q = to * Vec4(ch.center, 1.f);
								const f32 r = ch.radius * scale;
								if (!local) { const f32 rn = r / across; return !(q.x + rn < -1.f || q.x - rn > 1.f || q.y + rn < -1.f || q.y - rn > 1.f); }
								const LocalTile &lt = localTiles[t];
								const f32 depth = -q.z;
								if (depth + r < lt.nearZ || depth - r > lt.farZ) return false;
								if (lt.ortho) return !(std::fabs(q.x) - r > lt.halfSize || std::fabs(q.y) - r > lt.halfSize);
								const f32 slant = r * std::sqrt(1.f + lt.tanHalf * lt.tanHalf);
								return !(std::fabs(q.x) - slant > depth * lt.tanHalf || std::fabs(q.y) - slant > depth * lt.tanHalf);
							};
							for (const MeshGpu::Chunk &gr : di.gpu->chunkGroups)
							{
								if (!holds(gr)) continue;
								for (uint32 k = 0; k < gr.count; k++)
								{
									const MeshGpu::Chunk &ch = di.gpu->chunks[gr.first + k];
									if (!holds(ch)) continue;
									if (runCount && runFirst + runCount == ch.first) { runCount += ch.count; continue; }
									if (runCount) { cl->DrawIndexed(runCount, 1, runFirst, 0, 0); drawnTris[local ? 0 : 2] += runCount / 3; }
									runFirst = ch.first; runCount = ch.count;
								}
							}
							if (runCount) { cl->DrawIndexed(runCount, 1, runFirst, 0, 0); drawnTris[local ? 0 : 2] += runCount / 3; }
							continue;
						}
						drawnTris[local ? 1 : 2] += (uint64)(di.gpu->indexCount / 3) * (batch ? count : di.instances ? di.instanceCount : 1);
						if (!batch) { DrawItemGeometry(cl, di); continue; }
						cl->SetVertexBuffer(0, di.gpu->vertices, 0);
						cl->SetVertexBuffer(1, batchRing, batchAt);
						cl->SetIndexBuffer(di.gpu->indices, 0, true);
						cl->DrawIndexed(di.gpu->indexCount, count, 0, 0, 0);
					}
					k = e;
				}
			}
		}
		if (borrowing && shadowLender && shadowLender->shadowAtlas && localTilesUsed && device->PipelineReady(shadowCopyPipeline))
		{
			// (the lender's tiles as it last drew them, texel for texel: the rows of the atlas the tiles may stand in)
			if (!shadowCopyGroup || !(shadowCopyFrom == shadowLender->shadowAtlas))
			{
				if (shadowCopyGroup) device->Destroy(shadowCopyGroup);
				gfx::Device::BindGroupEntry e[3]; e[0].binding = 0; e[0].buffer = cascadeData; e[0].size = 64;
				e[1].binding = 1; e[1].texture = shadowLender->shadowAtlas; e[2].binding = 2; e[2].sampler = pointClamp;
				shadowCopyGroup = device->CreateBindGroup(shadowCopyPipeline, e, 3);
				shadowCopyFrom = shadowLender->shadowAtlas;
			}
			const uint32 x = kShadowAtlasW / 2, rows = (localCap + kLocalTilesAcross - 1) / kLocalTilesAcross, hgt = rows * kLocalTile;
			const uint32 at = slot * kShadowSlots * 256;
			cl->SetViewport((f32)x, 0.f, (f32)(kShadowAtlasW / 2), (f32)hgt);
			cl->SetScissor((int32_t)x, 0, kShadowAtlasW / 2, hgt);
			cl->SetPipeline(shadowCopyPipeline); cl->SetBindGroup(shadowCopyGroup, &at, 1); cl->Draw(3, 1, 0, 0);
		}
		cl->EndPass();
		if (keepLog && frameNumber % 120 == 0) echo("INFO: Renderer - local tiles kept " + std::to_string(tilesKept) + ", drawn " + std::to_string(tilesDrawn) + " (bones " + std::to_string(why[0]) + ", wind " + std::to_string(why[1]) + ", culled " + std::to_string(why[2]) + ", fading " + std::to_string(why[3]) + ", self-moved " + std::to_string(why[4]) + ", turn " + std::to_string(why[5]) + ", new " + std::to_string(why[6]) + ", casters " + std::to_string(why[7]) + ", matrix " + std::to_string(why[8]) + "); triangles: tiles in pieces " + std::to_string(drawnTris[0]) + ", tiles whole " + std::to_string(drawnTris[1]) + ", cascades " + std::to_string(drawnTris[2]));
		graph.Use(cl, { { shadowAtlas, gfx::Access::ShaderRead } });
	}

	// A culled set's streams kept for another: its groups go, they read that set's instances
	void SceneRenderer::SpareCull(InstanceCull &c)
	{
		for (uint32 k = 0; k < kFramesInFlight; k++) if (c.group[k]) { device->Destroy(c.group[k]); c.group[k] = gfx::BindGroup(); }
		if (c.visible[0])
		{
			InstanceCull s; s.capacity = c.capacity; s.seen = frameNumber;
			for (uint32 k = 0; k < kFramesInFlight; k++) { s.visible[k] = c.visible[k]; s.args[k] = c.args[k]; c.visible[k] = gfx::Buffer(); c.args[k] = gfx::Buffer(); }
			cullSpares.push_back(s);
		}
		c.capacity = 0;
	}

	void SceneRenderer::DropInstanceCulls()
	{
		for (std::unordered_map<uint64, InstanceCull>::iterator c = instanceCulls.begin(); c != instanceCulls.end(); ++c) SpareCull(c->second);
		instanceCulls.clear();
		for (InstanceCull &s : cullSpares) for (uint32 k = 0; k < kFramesInFlight; k++) { device->Destroy(s.visible[k]); device->Destroy(s.args[k]); }
		cullSpares.clear();
	}

	void SceneRenderer::DropInstances()
	{
		DropInstanceCulls();
		for (std::map<RenderingInstancedComponent*, InstancesGpu>::iterator i = instanceBuffers.begin(); i != instanceBuffers.end(); ++i)
		{
			if (i->second.buffer) device->Destroy(i->second.buffer);
			for (const InstancesGpu::Spare &s : i->second.spares) device->Destroy(s.buffer);
		}
		instanceBuffers.clear();
	}

	SceneRenderer::InstancesGpu* SceneRenderer::InstancesFor(RenderingInstancedComponent* rc, MeshGpu* mesh)
	{
		InstancesGpu &g = instanceBuffers[rc];
		if (g.buffer && g.revision == rc->instanceRevision && g.count == rc->transform.size()) return &g;
		PYROS_PROFILE_SCOPE("R.InstancesFor");     // (only where there is work: the scope itself was its cost, a thousand times a frame)
		if (rc->transform.empty()) return nullptr;     // (instances the GPU fills - not read back here)
		const bool tinted = rc->instanceColor.size() == rc->transform.size();
		std::vector<Instance> data(rc->transform.size());
		Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
		f32 scale = 0.f;
		for (size_t i = 0; i < data.size(); i++)
		{
			const Matrix &m = rc->transform[i];
			memcpy(data[i].model, m.m, sizeof(data[i].model));
			data[i].model[3] = ((f32)i + 0.5f) / (f32)data.size();     // (its rank: which go first as the set thins - instancing.glsl)
			const Vec4 t = tinted ? rc->instanceColor[i] : Vec4(1.f, 1.f, 1.f, 1.f);
			data[i].tint[0] = t.x; data[i].tint[1] = t.y; data[i].tint[2] = t.z; data[i].tint[3] = t.w;
			const Vec3 p = m.GetTranslation();
			lo = Vec3(std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)); hi = Vec3(std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z));
			scale = std::max(scale, std::max(Vec3(m.m[0], m.m[1], m.m[2]).magnitude(), std::max(Vec3(m.m[4], m.m[5], m.m[6]).magnitude(), Vec3(m.m[8], m.m[9], m.m[10]).magnitude())));
		}
		// (the sphere round every instance: their positions' box, grown by the mesh's own sphere at the largest scale)
		g.center = (lo + hi) * 0.5f;
		g.radius = (hi - g.center).magnitude() + (mesh->center.magnitude() + mesh->radius) * scale;
		gfx::BufferDesc b; b.size = data.size() * sizeof(Instance); b.usage = gfx::BufVertex | gfx::BufStorage; b.debugName = "Renderer.Instances";     // (storage too: read by the GPU culling, instance_cull.comp)
		// (as many as before, and not for the first few times: a set that keeps changing. Its buffers by turns, written
		// straight; one that was only touched - grass a car went over - made again where the GPU reads it fastest)
		const bool keepsChanging = g.buffer && g.count == data.size() && ++g.remade > 8;
		if (g.count != data.size()) { for (const InstancesGpu::Spare &s : g.spares) device->Destroy(s.buffer); g.spares.clear(); g.remade = 0; }
		if (keepsChanging)
		{
			g.spares.push_back({ g.buffer, frameNumber });
			g.buffer = gfx::Buffer();
			// (the ninth's own, from before, is not one of them: it goes)
			if (g.remade == 9) { device->Destroy(g.spares.back().buffer); g.spares.pop_back(); }
			if (!g.spares.empty() && g.spares.front().left + kFramesInFlight < frameNumber)
			{
				g.buffer = g.spares.front().buffer; g.spares.erase(g.spares.begin());
				device->Upload(g.buffer, 0, data.data(), b.size);
			}
			else { b.memory = gfx::Memory::Upload; g.buffer = device->CreateBuffer(b, data.data()); }
		}
		else
		{
			if (g.buffer) device->Destroy(g.buffer);
			g.buffer = device->CreateBuffer(b, data.data());
		}
		g.revision = rc->instanceRevision; g.count = (uint32)data.size();
		g.serial = ++instanceSerials;
		static std::atomic<uint32> sets{ 0 };     // (one count for every renderer: a view draws with another's sets)
		if (g.set == 0) g.set = ++sets;
		return &g;
	}

	void SceneRenderer::ForgetScene()
	{
		WaitIdle();
		// (the views drawn with this one's meshes and textures first: what they keep by them)
		for (SceneRenderer* r : std::vector<SceneRenderer*>(Live())) if (r != this && r->shareFrom == this) r->ForgetScene();
		for (std::unordered_map<IGeometry*, MeshGpu>::iterator i = meshes.begin(); i != meshes.end(); ++i)
			for (gfx::Buffer b : { i->second.vertices, i->second.indices, i->second.colors, i->second.skin, i->second.sided, i->second.chunked, i->second.sidedChunked }) if (b) device->Destroy(b);
		meshes.clear(); bufferUsers.clear();
		for (std::map<std::pair<Texture*, bool>, TextureGpu>::iterator i = textures.begin(); i != textures.end(); ++i) { if (i->second.texture) device->Destroy(i->second.texture); if (i->second.placeholder) device->Destroy(i->second.placeholder); }
		textures.clear();
		DropInstances();
		for (std::map<CustomShaderMaterial*, CustomGroup>* m : { &customGroups, &customPrepassGroups })
		{
			for (std::map<CustomShaderMaterial*, CustomGroup>::iterator i = m->begin(); i != m->end(); ++i) if (i->second.group) device->Destroy(i->second.group);
			m->clear();
		}
		for (std::map<uint32_t, gfx::BindGroup>* m : { &uiGroups, &particleGroups, &shadowAlphaGroups, &depthAlphaGroups })
		{
			for (std::map<uint32_t, gfx::BindGroup>::iterator i = m->begin(); i != m->end(); ++i) if (i->second) device->Destroy(i->second);
			m->clear();
		}
		for (std::unordered_map<ParticleSystem*, GpuParticles>::iterator i = gpuParticles.begin(); i != gpuParticles.end(); ++i) ForgetGpuParticles(i->second);
		gpuParticles.clear();
		ForgetRayTracing();
		for (std::map<std::array<uint32_t, 5>, gfx::BindGroup>::iterator i = surfaceGroups.begin(); i != surfaceGroups.end(); ++i) if (i->second) device->Destroy(i->second);
		surfaceGroups.clear();
		for (std::pair<const std::pair<uint32_t, uint32_t>, gfx::BindGroup> &g : impostorDepthGroups) if (g.second) device->Destroy(g.second);
		impostorDepthGroups.clear();
		if (skyboxGroup) { device->Destroy(skyboxGroup); skyboxGroup = gfx::BindGroup(); }
		if (skyboxTableGroup) { device->Destroy(skyboxTableGroup); skyboxTableGroup = gfx::BindGroup(); }
		if (skyboxTex) { device->Destroy(skyboxTex); skyboxTex = gfx::Texture(); }
		skyboxMadeFrom = nullptr; skyboxSource = nullptr;
		meshDraws.clear(); surfaceRefs.clear(); meshDrawGeneration = NewDrawGeneration();
		items.clear(); opaqueOrder.clear(); transparentOrder.clear(); worldTextOrder.clear(); casterOrder.clear();
		// (a new place: nothing of the last picture blended into the first ones of the new)
		taaHistory = false; cloudHistory = false; hdrPreviousMade = false;
	}

	void SceneRenderer::BatchFrameStart()
	{
		// (the ring as big as the last frame wanted, and some: made anew at a frame's start, never in its middle)
		if (batchWanted > batchRingBytes)
		{
			batchRingBytes = std::max<uint64>(batchWanted + batchWanted / 2, 1u << 20);
			if (batchRing) device->Destroy(batchRing);
			gfx::BufferDesc b; b.size = batchRingBytes * kFramesInFlight; b.usage = gfx::BufVertex; b.memory = gfx::Memory::Upload; b.debugName = "Renderer.Batches";
			batchRing = device->CreateBuffer(b);
		}
		batchCursor = 0; batchWanted = 0;
	}

	void SceneRenderer::SetAntiAliasing(const AntiAliasing mode)
	{
		static f32 taaCrossfade = -1.f;     // (the crossfade the game set, kept while TAA is off)
		const bool taa = mode == AntiAliasing::TAA;
		if (taa != taaOn) taaHistory = false;
		if (!taa && RenderingComponent::GetLODCrossfade() > 0.f) { taaCrossfade = RenderingComponent::GetLODCrossfade(); RenderingComponent::SetLODCrossfade(0.f); }
		else if (taa && taaCrossfade > 0.f && RenderingComponent::GetLODCrossfade() == 0.f) RenderingComponent::SetLODCrossfade(taaCrossfade);
		taaOn = taa; fxaaOn = mode == AntiAliasing::FXAA;
	}

	bool SceneRenderer::BatchWrite(const std::vector<uint32> &order, const uint32 first, const uint32 count, uint64 &offset)
	{
		const uint64 bytes = (uint64)count * sizeof(Instance);
		batchWanted += bytes;
		if (!batchRing || batchCursor + bytes > batchRingBytes) return false;
		batchScratch.resize((size_t)bytes);
		Instance* out = (Instance*)batchScratch.data();
		for (uint32 k = 0; k < count; k++, out++)
		{
			memcpy(out->model, items[order[first + k]].model.m, sizeof(out->model));
			out->tint[0] = out->tint[1] = out->tint[2] = out->tint[3] = 1.f;
		}
		offset = (uint64)batchSlot * batchRingBytes + batchCursor;
		device->Upload(batchRing, offset, batchScratch.data(), bytes);
		batchCursor += bytes;
		return true;
	}

	void SceneRenderer::DrawItemGeometry(gfx::CommandList* cl, const DrawItem &it, const bool culled)
	{
		cl->SetVertexBuffer(0, it.gpu->vertices, 0);
		// (a big instanced set, culled on the GPU this frame: its visible instances, drawn as many as were counted)
		if (culled && it.cullArgs)
		{
			cl->SetVertexBuffer(1, it.cullVisible, 0);
			if (it.skinned) cl->SetVertexBuffer(2, it.gpu->skin, 0);
			if (it.vertexColor && it.colors) cl->SetVertexBuffer(3, it.colors, 0);     // (PrepareItems)
			cl->SetIndexBuffer(it.sided ? it.gpu->sided : it.gpu->indices, 0, true);
			cl->DrawIndexedIndirect(it.cullArgs, 0, 1);
			return;
		}
		if (it.instances) cl->SetVertexBuffer(1, it.instances, 0);
		if (it.skinned) cl->SetVertexBuffer(2, it.gpu->skin, 0);
		if (it.vertexColor && it.colors) cl->SetVertexBuffer(3, it.colors, 0);     // (PrepareItems)
		// (a big mesh in pieces - a circuit, a town: the pieces this view can see, those next to each other one draw. Whole, all
		// of it was drawn whichever way the eye looked)
		static const TestSwitch whole("PYROS_WHOLE_MESHES");     // (to compare)
		if (culled && !whole.On() && cullingOn && (it.sided ? it.gpu->sidedChunked : it.gpu->chunked) && !it.instances && !it.skinned && !it.movesItself && !it.transparent && it.wind[0] == 0.f && it.radius > 30.f)
		{
			const Matrix &w = it.model;
			const f32 scale = std::sqrt(std::max(w.m[0] * w.m[0] + w.m[1] * w.m[1] + w.m[2] * w.m[2], std::max(w.m[4] * w.m[4] + w.m[5] * w.m[5] + w.m[6] * w.m[6], w.m[8] * w.m[8] + w.m[9] * w.m[9] + w.m[10] * w.m[10])));
			const auto seen = [&](const MeshGpu::Chunk &ch, const bool one) -> bool
			{
				const Vec4 q = w * Vec4(ch.center, 1.f);
				const f32 r = ch.radius * scale;
				for (int k = 0; k < 6; k++) if (cullPlanes[k].x * q.x + cullPlanes[k].y * q.y + cullPlanes[k].z * q.z + cullPlanes[k].w < -r) return false;
				return !(one && smallestDrawn > 0.f && r < smallestDrawn * cullEye.distance(Vec3(q.x, q.y, q.z)));
			};
			const std::vector<MeshGpu::Chunk> &chunks = it.sided ? it.gpu->sidedChunks : it.gpu->chunks;
			cl->SetIndexBuffer(it.sided ? it.gpu->sidedChunked : it.gpu->chunked, 0, true);
			uint32 first = 0, count = 0;
			for (const MeshGpu::Chunk &gr : (it.sided ? it.gpu->sidedGroups : it.gpu->chunkGroups))
			{
				if (!seen(gr, false)) continue;
				for (uint32 k = 0; k < gr.count; k++)
				{
					const MeshGpu::Chunk &ch = chunks[gr.first + k];
					if (!seen(ch, true)) continue;
					if (count && first + count == ch.first) { count += ch.count; continue; }
					if (count) cl->DrawIndexed(count, 1, first, 0, 0);
					first = ch.first; count = ch.count;
				}
			}
			if (count) cl->DrawIndexed(count, 1, first, 0, 0);
			return;
		}
		cl->SetIndexBuffer(it.sided ? it.gpu->sided : it.gpu->indices, 0, true);
		cl->DrawIndexed(it.sided ? it.gpu->sidedCount : it.gpu->indexCount, it.instances ? it.instanceCount : 1, 0, 0, 0);
	}

	gfx::Buffer SceneRenderer::ColorsFor(IGeometry* g, MeshGpu* mesh)
	{
		if (mesh->colors && !mesh->colorsStale) return mesh->colors;
		PYROS_PROFILE_SCOPE("R.ColorsFor");     // (past the cache: asked for every mesh of the HUD, every frame, its timer was its cost)
		std::vector<f32> c((size_t)mesh->vertexCount * 4, 1.f);
		const VertexAttribute* a = FindAttribute(g, "aColor");
		if (a && a->DataLength == mesh->vertexCount && a->Data.size() >= (size_t)mesh->vertexCount * sizeof(Vec4)) memcpy(c.data(), a->Data.data(), c.size() * 4);
		else if (a)
			for (AttributeArray* aa : g->Attributes)
			{
				AttributeBuffer* ab = dynamic_cast<AttributeBuffer*>(aa);
				if (!ab || !ab->Buffer || ab->BufferOffset == 0 || ab->Buffer->CpuData.size() < (size_t)ab->BufferOffset * mesh->vertexCount) continue;
				bool here = false; for (VertexAttribute* va : ab->Attributes) if (va == a) here = true;
				if (!here) continue;
				for (uint32 v = 0; v < mesh->vertexCount; v++) memcpy(&c[v * 4], &ab->Buffer->CpuData[(size_t)v * ab->BufferOffset + a->Offset], sizeof(Vec4));
			}
		const uint64 bytes = c.size() * 4;
		mesh->colorsStale = false;
		if (mesh->colors && bytes <= mesh->colorCapacity) { device->Upload(mesh->colors, 0, c.data(), bytes); return mesh->colors; }
		if (mesh->colors) device->Destroy(mesh->colors);
		mesh->colorCapacity = mesh->colors ? bytes * 2 : bytes;
		gfx::BufferDesc b; b.size = mesh->colorCapacity; b.usage = gfx::BufVertex; b.debugName = "Renderer.VertexColours";
		mesh->colors = device->CreateBuffer(b, nullptr);
		device->Upload(mesh->colors, 0, c.data(), bytes);
		return mesh->colors;
	}

	// A UI mesh as a command: its buffers, its texture's group, its colour and place - read now, from its material and
	// geometry, while the scene is still
	bool SceneRenderer::MakeUICommand(RenderingMesh* m, const Matrix &transform, const bool inWorld, UICommand &out)
	{
		GenericShaderMaterial* gm = static_cast<GenericShaderMaterial*>(m->Material.get());
		MeshGpu* mesh = MeshFor(m->Geometry);
		if (!mesh || !gm) return false;
		const uint64 options = gm->GetOptions();
		const bool text = (options & ShaderUsage::TextRendering) != 0;
		Texture* source = text ? gm->GetFontMap() : gm->GetColorMap();
		const gfx::Texture tex = TextureFor(source, !text, white);     // (a font's atlas is coverage, not colour)
		gfx::BindGroup &g = uiGroups[tex.id];
		if (!g)
		{
			gfx::Device::BindGroupEntry e[2]; e[0].binding = 1; e[0].texture = tex; e[1].binding = 2; e[1].sampler = linearClamp;
			g = device->CreateBindGroup(uiPipeline, e, 2);
		}
		static_assert(sizeof(UIDrawData) == sizeof(out.dd), "UICommand::dd holds a UIDrawData");
		UIDrawData dd;
		memcpy(dd.transform, transform.m, sizeof(dd.transform));
		// (the material's colour where it has one - not a text's, whose characters carry theirs; the vertices' where
		// a batched quad carries it)
		const bool vertexColours = (options & ShaderUsage::VertexColor) != 0;
		const Vec4 c = (options & ShaderUsage::Color) && !text ? SrgbToLinear(gm->GetColor()) : Vec4(1.f, 1.f, 1.f, 1.f);
		dd.colour[0] = c.x; dd.colour[1] = c.y; dd.colour[2] = c.z; dd.colour[3] = c.w * gm->GetOpacity();
		dd.flags[0] = text ? ((options & ShaderUsage::TextSDF) ? 2.f : 1.f) : 0.f;
		dd.flags[1] = source ? 1.f : 0.f; dd.flags[2] = vertexColours ? 1.f : 0.f; dd.flags[3] = inWorld ? 1.f : 0.f;
		memcpy(out.dd, &dd, sizeof(dd));
		out.mesh = mesh; out.group = g; out.colors = ColorsFor(m->Geometry, mesh);
		return true;
	}

	void SceneRenderer::DrawUIMesh(gfx::CommandList* cl, const UICommand &c)
	{
		cl->SetBindGroup(c.group);
		cl->DrawData(c.dd, sizeof(c.dd));
		cl->SetVertexBuffer(0, c.mesh->vertices, 0);
		cl->SetVertexBuffer(1, c.colors, 0);
		cl->SetIndexBuffer(c.mesh->indices, 0, true);
		cl->DrawIndexed(c.mesh->indexCount, 1, 0, 0, 0);
	}

	// A scene's UI, solved and made into commands (RecordUI draws them): canvases laid out, each mesh's clip and place
	void SceneRenderer::PrepareUI(SceneGraph* scene, const uint32 width, const uint32 height)
	{
		if (!scene || !uiReady) return;
		std::vector<UICanvas*> canvases = UICanvas::GetCanvasesOnScene(scene);
		for (UICanvas* canvas : canvases)
		{
			{ PYROS_PROFILE_SCOPE("UI.Solve"); canvas->Solve(width, height); }
			const UIRectValue &rect = canvas->GetCanvasRect();
			if (rect.width <= 0.f || rect.height <= 0.f) continue;
			// (the canvas's units over the whole window: x right, y up from its top edge's -height)
			Projection ortho;
			ortho.Ortho(0.f, rect.width, -rect.height, 0.f, -1000.f, 1000.f);
			const Matrix projection = ortho.m;
			FrameProfiler::Instance().Begin("UI.Batch");
			const std::vector<RenderingMesh*> &list = canvas->GetBatchedDrawList();
			FrameProfiler::Instance().End();
			const std::vector<UIRectValue> &clips = canvas->GetBatchedDrawClips();
			const f32 ppu = canvas->GetPixelsPerUnit();
			for (size_t i = 0; i < list.size(); i++)
			{
				RenderingMesh* m = list[i];
				if (!m || !m->renderingComponent || !m->renderingComponent->IsActive() || !m->Active || !m->renderingComponent->GetOwner()) continue;
				GenericShaderMaterial* gm = dynamic_cast<GenericShaderMaterial*>(m->Material.get());
				if (!gm || !m->Geometry) continue;
				UICommand c;
				// (clipped to its scroll view or mask, in pixels from the window's top left)
				if (i < clips.size())
				{
					const UIRectValue &r = clips[i];
					if (r.width <= 0.f || r.height <= 0.f) continue;
					c.sx = (int32_t)std::max(0.f, r.x * ppu); c.sy = (int32_t)std::max(0.f, r.y * ppu);
					c.sw = (uint32_t)std::max(0.f, std::min(r.width * ppu, (f32)width - c.sx)); c.sh = (uint32_t)std::max(0.f, std::min(r.height * ppu, (f32)height - c.sy));
					c.scissor = true;
				}
				if (MakeUICommand(m, projection * m->renderingComponent->GetOwner()->GetDrawWorld() * m->Pivot, false, c)) uiCommands.push_back(c);
			}
		}
	}

	void SceneRenderer::RecordUI(gfx::CommandList* cl, const std::vector<UICommand> &commands, const uint32 width, const uint32 height)
	{
		if (commands.empty() || !device->PipelineReady(uiPipeline)) return;
		cl->SetPipeline(uiPipeline);
		for (const UICommand &c : commands)
		{
			if (c.scissor) cl->SetScissor(c.sx, c.sy, c.sw, c.sh);
			else cl->SetScissor(0, 0, width, height);
			DrawUIMesh(cl, c);
		}
		cl->SetScissor(0, 0, width, height);
	}

	namespace
	{
		// Tileable noise for the clouds: periodic Perlin and Worley over a lattice that wraps
		f32 Fade(f32 t) { return t * t * t * (t * (t * 6.f - 15.f) + 10.f); }
		uint32 Hash3(int32 x, int32 y, int32 z) { uint32 h = (uint32)x * 73856093u ^ (uint32)y * 19349663u ^ (uint32)z * 83492791u; h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15; return h; }
		f32 Grad(uint32 h, f32 x, f32 y, f32 z)
		{
			switch (h & 15) { case 0: return x + y; case 1: return -x + y; case 2: return x - y; case 3: return -x - y; case 4: return x + z; case 5: return -x + z;
			case 6: return x - z; case 7: return -x - z; case 8: return y + z; case 9: return -y + z; case 10: return y - z; case 11: return -y - z;
			case 12: return x + y; case 13: return -y + z; case 14: return -x + y; default: return -y - z; }
		}
		// (in 0..1; `period` lattice cells across the tile)
		f32 PerlinTiled(f32 x, f32 y, f32 z, int32 period)
		{
			const int32 xi = (int32)std::floor(x), yi = (int32)std::floor(y), zi = (int32)std::floor(z);
			const f32 xf = x - xi, yf = y - yi, zf = z - zi, u = Fade(xf), v = Fade(yf), w = Fade(zf);
			auto g = [&](int32 a, int32 b, int32 c) { return Grad(Hash3(((xi + a) % period + period) % period, ((yi + b) % period + period) % period, ((zi + c) % period + period) % period), xf - a, yf - b, zf - c); };
			const f32 x00 = g(0, 0, 0) + u * (g(1, 0, 0) - g(0, 0, 0)), x10 = g(0, 1, 0) + u * (g(1, 1, 0) - g(0, 1, 0));
			const f32 x01 = g(0, 0, 1) + u * (g(1, 0, 1) - g(0, 0, 1)), x11 = g(0, 1, 1) + u * (g(1, 1, 1) - g(0, 1, 1));
			const f32 y0 = x00 + v * (x10 - x00), y1 = x01 + v * (x11 - x01);
			return std::min(std::max((y0 + w * (y1 - y0)) * 0.5f + 0.5f, 0.f), 1.f);
		}
		// (1 at a feature point, 0 far from all: inverted distance to the nearest of one point a cell)
		f32 WorleyTiled(f32 x, f32 y, f32 z, int32 cells)
		{
			const int32 xi = (int32)std::floor(x), yi = (int32)std::floor(y), zi = (int32)std::floor(z);
			f32 best = 1e9f;
			for (int32 a = -1; a <= 1; a++) for (int32 b = -1; b <= 1; b++) for (int32 c = -1; c <= 1; c++)
			{
				const int32 cx = xi + a, cy = yi + b, cz = zi + c;
				const uint32 h = Hash3((cx % cells + cells) % cells, (cy % cells + cells) % cells, (cz % cells + cells) % cells);
				const f32 px = cx + (h & 1023) / 1023.f, py = cy + ((h >> 10) & 1023) / 1023.f, pz = cz + ((h >> 20) & 1023) / 1023.f;
				const f32 dx = px - x, dy = py - y, dz = pz - z;
				best = std::min(best, dx * dx + dy * dy + dz * dz);
			}
			return 1.f - std::min(std::sqrt(best), 1.f);
		}
	}

	void SceneRenderer::CreateClouds()
	{
		// The noise: 64^3, tiling. r: Perlin fbm cut by Worley (the clouds' shapes), gba: Worley at 4, 8 and 16 cells (wearing them away)
		// (made once a run, the same for every renderer: 90 ms of the CPU's - each renderer made, an impostor bake's too, stood
		// still a frame for it)
		const uint32 n = 64;
		static const std::vector<uint8> made = [n]() {
			std::vector<uint8> texels((size_t)n * n * n * 4);
			for (uint32 z = 0; z < n; z++)
				for (uint32 y = 0; y < n; y++)
					for (uint32 x = 0; x < n; x++)
					{
						const f32 fx = (x + 0.5f) / n, fy = (y + 0.5f) / n, fz = (z + 0.5f) / n;
						f32 perlin = 0.f, amp = 1.f, sum = 0.f;
						for (int32 o = 0, p = 4; o < 4; o++, p *= 2) { perlin += PerlinTiled(fx * p, fy * p, fz * p, p) * amp; sum += amp; amp *= 0.5f; }
						perlin /= sum;
						const f32 w4 = WorleyTiled(fx * 4, fy * 4, fz * 4, 4), w8 = WorleyTiled(fx * 8, fy * 8, fz * 8, 8), w16 = WorleyTiled(fx * 16, fy * 16, fz * 16, 16);
						const f32 worley = w4 * 0.625f + w8 * 0.25f + w16 * 0.125f;
						// (the Perlin's billows lifted by the Worley's cells: from the Worley's floor up)
						const f32 pw = worley + perlin * (1.f - worley);
						uint8* t = &texels[(((size_t)z * n + y) * n + x) * 4];
						t[0] = (uint8)std::min(pw * 255.f + 0.5f, 255.f); t[1] = (uint8)(w4 * 255.f + 0.5f); t[2] = (uint8)(w8 * 255.f + 0.5f); t[3] = (uint8)(w16 * 255.f + 0.5f);
					}
			// (the shapes' channel made even - each value as common as any other: a cover of c leaves about c of the slab's
			// middle in cloud)
			{
				std::vector<std::pair<uint8, uint32> > ranked;
				ranked.reserve((size_t)n * n * n);
				for (uint32 k = 0; k < n * n * n; k++) ranked.push_back(std::make_pair(texels[(size_t)k * 4], k));
				std::sort(ranked.begin(), ranked.end());
				for (size_t r = 0; r < ranked.size(); r++) texels[(size_t)ranked[r].second * 4] = (uint8)(r * 255 / (ranked.size() - 1));
			}
			return texels;
		}();
		const std::vector<uint8> &texels = made;
		gfx::TextureDesc d; d.kind = gfx::TextureKind::Tex3D; d.width = d.height = n; d.depthOrLayers = n; d.format = gfx::Format::RGBA8;
		d.usage = gfx::TexSampled; d.debugName = "Renderer.CloudNoise";
		std::vector<gfx::TextureData> slices(n);
		for (uint32 z = 0; z < n; z++) { slices[z].layer = z; slices[z].bytes = &texels[(size_t)z * n * n * 4]; slices[z].size = (uint64)n * n * 4; }
		cloudNoise = MakeTexture(d, slices.data(), n);
		gfx::SamplerDesc rs; rs.u = rs.v = rs.w = gfx::Address::Repeat; rs.mip = gfx::Filter::Nearest; rs.anisotropy = 1.f;
		repeatLinear = device->CreateSampler(rs);
		gfx::GraphicsPipelineDesc p;
		p.vertex = fullscreenVS; p.fragment = cloudsFS; p.cull = gfx::Cull::None; p.depthTest = p.depthWrite = false;
		p.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::Texture3D, false, true }, { 2, gfx::BindingKind::Sampler, false, true },
			{ 3, gfx::BindingKind::Texture2D, false, true }, { 4, gfx::BindingKind::Sampler, false, true }, { 5, gfx::BindingKind::Uniform, false, true, false, true },
			{ 6, gfx::BindingKind::Texture2D, false, true } };
		p.colorCount = 1; p.colorFormats[0] = gfx::Format::RGBA16F;
		p.debugName = "Renderer.Clouds";
		cloudsPipeline = device->CreatePipeline(p);
		p.fragment = cloudsDomeFS; p.debugName = "Renderer.CloudsDome";
		cloudsDomePipeline = device->CreatePipeline(p);
		p.fragment = cloudShadowFS; p.colorFormats[0] = gfx::Format::R16F; p.debugName = "Renderer.CloudShadow";
		p.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::Texture3D, false, true }, { 2, gfx::BindingKind::Sampler, false, true },
			{ 5, gfx::BindingKind::Uniform, false, true, false, true } };
		cloudShadowPipeline = device->CreatePipeline(p);
		// (1024 texels over the 16 km round the camera: 16 m each. At 256, 62 m texels magnified on the road were hard-edged
		// blocks a grid wide - "wtf is this shadow")
		gfx::TextureDesc st; st.width = st.height = kCloudShadowSize; st.format = gfx::Format::R16F; st.usage = gfx::TexColorTarget | gfx::TexSampled; st.debugName = "Renderer.CloudShadow";
		cloudShadowTex = MakeTexture(st);
		// (the temporal anti-aliasing's resolve, with these: a full screen, into the HDR format)
		{
			gfx::GraphicsPipelineDesc t;
			t.vertex = fullscreenVS; t.fragment = taaFS; t.cull = gfx::Cull::None; t.depthTest = t.depthWrite = false;
			t.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::Sampler, false, true },
				{ 3, gfx::BindingKind::Texture2D, false, true }, { 4, gfx::BindingKind::DepthTexture, false, true }, { 5, gfx::BindingKind::Uniform, false, true, false, true },
				{ 6, gfx::BindingKind::Texture2D, false, true }, { 7, gfx::BindingKind::Texture2D, false, true }, { 8, gfx::BindingKind::Texture2D, false, true } };
			t.colorCount = 1; t.colorFormats[0] = kHdrFormat; t.debugName = "Renderer.TemporalAA";
			taaPipeline = device->CreatePipeline(t);
			// (the lens and shutter: the picture, its moves on screen, its depth - post.frag)
			gfx::GraphicsPipelineDesc po;
			po.vertex = fullscreenVS; po.fragment = postFS; po.cull = gfx::Cull::None; po.depthTest = po.depthWrite = false;
			po.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::Sampler, false, true },
				{ 3, gfx::BindingKind::Texture2D, false, true }, { 4, gfx::BindingKind::DepthTexture, false, true } };
			po.drawDataBytes = 64; po.colorCount = 1; po.colorFormats[0] = kHdrFormat; po.debugName = "Renderer.Post";
			postPipeline = device->CreatePipeline(po);
			// (the smoke: its march at half size, and laid over the picture - premultiplied, what it hides in its alpha)
			gfx::GraphicsPipelineDesc sm;
			sm.vertex = fullscreenVS; sm.fragment = smokeFS; sm.cull = gfx::Cull::None; sm.depthTest = sm.depthWrite = false;
			sm.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::DepthTexture, false, true }, { 2, gfx::BindingKind::StorageRead, false, true },
				{ 3, gfx::BindingKind::Sampler, false, true }, { 4, gfx::BindingKind::Uniform, false, true, false, true }, { 5, gfx::BindingKind::Texture2D, false, true },
				{ 6, gfx::BindingKind::Texture2D, false, true } };
			sm.colorCount = 2; sm.colorFormats[0] = sm.colorFormats[1] = gfx::Format::RGBA16F; sm.debugName = "Renderer.Smoke";
			smokePipeline = device->CreatePipeline(sm);
			gfx::GraphicsPipelineDesc sc;
			sc.vertex = fullscreenVS; sc.fragment = smokeCompositeFS; sc.cull = gfx::Cull::None; sc.depthTest = sc.depthWrite = false;
			sc.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::DepthTexture, false, true },
				{ 3, gfx::BindingKind::Sampler, false, true }, { 4, gfx::BindingKind::Texture2D, false, true } };
			sc.drawDataBytes = 32; sc.colorCount = 1; sc.colorFormats[0] = kHdrFormat; sc.blend[0] = gfx::Blend::PremultipliedAlpha; sc.debugName = "Renderer.SmokeComposite";
			smokeCompositePipeline = device->CreatePipeline(sc);
			// (FXAA: the picture's edges blended, the anti-aliasing in place of the temporal resolve where it is asked for)
			gfx::GraphicsPipelineDesc fx;
			fx.vertex = fullscreenVS; fx.fragment = fxaaFS; fx.cull = gfx::Cull::None; fx.depthTest = fx.depthWrite = false;
			fx.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::Sampler, false, true } };
			fx.colorCount = 1; fx.colorFormats[0] = kHdrFormat; fx.debugName = "Renderer.FXAA";
			fxaaPipeline = device->CreatePipeline(fx);
			// (the lamps' beams: marched at half size, added to the picture)
			gfx::GraphicsPipelineDesc bm;
			bm.vertex = fullscreenVS; bm.fragment = beamsFS; bm.cull = gfx::Cull::None; bm.depthTest = bm.depthWrite = false;
			bm.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::StorageRead, false, true, false, true },
				{ 7, gfx::BindingKind::Uniform, false, true, false, true }, { 8, gfx::BindingKind::ShadowTexture, false, true }, { 9, gfx::BindingKind::ComparisonSampler, false, true },
				{ 15, gfx::BindingKind::Texture2D, false, true }, { 20, gfx::BindingKind::DepthTexture, false, true }, { 21, gfx::BindingKind::Sampler, false, true } };
			bm.drawDataBytes = 128; bm.colorCount = 1; bm.colorFormats[0] = gfx::Format::RGBA16F; bm.debugName = "Renderer.Beams";
			beamsPipeline = device->CreatePipeline(bm);
			gfx::GraphicsPipelineDesc bc;
			bc.vertex = fullscreenVS; bc.fragment = beamsCompositeFS; bc.cull = gfx::Cull::None; bc.depthTest = bc.depthWrite = false;
			bc.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::DepthTexture, false, true },
				{ 3, gfx::BindingKind::Sampler, false, true } };
			bc.colorCount = 1; bc.colorFormats[0] = kHdrFormat; bc.blend[0] = gfx::Blend::PremultipliedAlpha; bc.debugName = "Renderer.BeamsComposite";
			beamsCompositePipeline = device->CreatePipeline(bc);
			gfx::BufferDesc sb; sb.size = (uint64)kSmokeDataSlot * kFramesInFlight; sb.usage = gfx::BufUniform; sb.memory = gfx::Memory::Upload; sb.debugName = "Renderer.SmokeData";
			smokeData = device->CreateBuffer(sb);
			{
				static std::mutex sharedMutex; static std::map<gfx::Device*, std::weak_ptr<FluidVolumes> > shared;
				std::lock_guard<std::mutex> l(sharedMutex);
				fluidsShared = shared[device].lock();
				if (!fluidsShared) { fluidsShared = std::make_shared<FluidVolumes>(); fluidsShared->Create(device, fluidCS); shared[device] = fluidsShared; }
				fluidsP = fluidsShared.get();
			}
			{
				gfx::ComputePipelineDesc cp;
				cp.compute = instanceCullCS;
				cp.material = { { 1, gfx::BindingKind::StorageRead, false, false, true }, { 2, gfx::BindingKind::StorageReadWrite, false, false, true }, { 3, gfx::BindingKind::StorageReadWrite, false, false, true }, { 4, gfx::BindingKind::StorageRead, false, false, true } };
				cp.drawDataBytes = 224; cp.debugName = "Renderer.InstanceCull";
				instanceCullPipeline = device->CreatePipeline(cp);
				cp.compute = depthTilesCS;
				cp.material = { { 1, gfx::BindingKind::DepthTexture, false, false, true }, { 2, gfx::BindingKind::Sampler, false, false, true }, { 3, gfx::BindingKind::StorageReadWrite, false, false, true } };
				cp.drawDataBytes = 80; cp.debugName = "Renderer.DepthTiles";
				depthTilesPipeline = device->CreatePipeline(cp);
			}
			{
				// (the planar reflection: a point a pixel, where its mirror image falls - the nearest the plane on top)
				gfx::GraphicsPipelineDesc m;
				m.vertex = ssprVS; m.fragment = ssprFS; m.topology = gfx::Topology::Points; m.cull = gfx::Cull::None;
				m.material = { { 0, gfx::BindingKind::Uniform, true, false, false, true }, { 1, gfx::BindingKind::DepthTexture, true, false },
					{ 2, gfx::BindingKind::Texture2D, true, false }, { 3, gfx::BindingKind::Sampler, true, false } };
				m.colorCount = 1; m.colorFormats[0] = gfx::Format::RGBA16F; m.depthFormat = gfx::Format::D32F;
				m.depthTest = true; m.depthWrite = true; m.depthCompare = gfx::Compare::LessEqual; m.debugName = "Renderer.MirrorPlane";
				ssprPipeline = device->CreatePipeline(m);
			}
			// (the ray-traced shadows: the depth, the AO, the scene's triangles - rtshadow.frag)
			gfx::GraphicsPipelineDesc rt;
			rt.vertex = fullscreenVS; rt.fragment = rtShadowFS; rt.cull = gfx::Cull::None; rt.depthTest = rt.depthWrite = false;
			rt.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::DepthTexture, false, true }, { 2, gfx::BindingKind::Texture2D, false, true },
				{ 3, gfx::BindingKind::Sampler, false, true }, { 4, gfx::BindingKind::StorageRead, false, true }, { 5, gfx::BindingKind::StorageRead, false, true }, { 6, gfx::BindingKind::StorageRead, false, true } };
			rt.drawDataBytes = 16; rt.colorCount = 1; rt.colorFormats[0] = gfx::Format::RG8; rt.debugName = "Renderer.RTShadows";
			rtShadowPipeline = device->CreatePipeline(rt);
			gfx::GraphicsPipelineDesc rr = rt;
			rr.fragment = rtReflectFS;
			rr.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::DepthTexture, false, true }, { 3, gfx::BindingKind::Sampler, false, true },
				{ 4, gfx::BindingKind::StorageRead, false, true }, { 5, gfx::BindingKind::StorageRead, false, true }, { 6, gfx::BindingKind::StorageRead, false, true },
				{ 7, gfx::BindingKind::StorageRead, false, true }, { 9, gfx::BindingKind::Texture2D, false, true }, { 10, gfx::BindingKind::Texture2D, false, true } };
			rr.colorFormats[0] = kHdrFormat; rr.debugName = "Renderer.RTReflections";
			rtReflectPipeline = device->CreatePipeline(rr);
			// (the GPU's own ray tracing: the same, with the frame's scene where the BVH's buffers were - binding 8)
			if (rtShadowRQFS && rtReflectRQFS)
			{
				gfx::GraphicsPipelineDesc q = rt;
				q.fragment = rtShadowRQFS; q.debugName = "Renderer.RTShadows (ray queries)";
				q.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::DepthTexture, false, true }, { 2, gfx::BindingKind::Texture2D, false, true },
					{ 3, gfx::BindingKind::Sampler, false, true }, { 8, gfx::BindingKind::RayScene, false, true } };
				rtShadowRQPipeline = device->CreatePipeline(q);
				gfx::GraphicsPipelineDesc qr = rr;
				qr.fragment = rtReflectRQFS; qr.debugName = "Renderer.RTReflections (ray queries)";
				qr.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::DepthTexture, false, true }, { 3, gfx::BindingKind::Sampler, false, true },
					{ 7, gfx::BindingKind::StorageRead, false, true }, { 8, gfx::BindingKind::RayScene, false, true }, { 9, gfx::BindingKind::Texture2D, false, true }, { 10, gfx::BindingKind::Texture2D, false, true } };
				rtReflectRQPipeline = device->CreatePipeline(qr);
			}
			gfx::BufferDesc b; b.size = 256 * kFramesInFlight; b.usage = gfx::BufUniform; b.memory = gfx::Memory::Upload; b.debugName = "Renderer.TemporalAA";
			taaData = device->CreateBuffer(b);
			if (const char* e = getenv("PYROS_RENDERER_TAA")) taaOn = e[0] != '0';
			if (const char* e = getenv("PYROS_TAA_MOTION")) taaMotion = (f32)atof(e);     // (test: this frame's share where things move, at 60 Hz; 0 the old third)
			if (const char* e = getenv("PYROS_TAA_SHARPEN")) taaSharpen = (f32)atof(e);     // (test: the sharpen after the resolve, 0 off)
			if (const char* e = getenv("PYROS_RENDERER_AA")) SetAntiAliasing(!strcmp(e, "fxaa") ? AntiAliasing::FXAA : !strcmp(e, "none") ? AntiAliasing::None : AntiAliasing::TAA);     // (taa, fxaa, none)
		}
	}

	void SceneRenderer::RecordClouds(gfx::CommandList* cl, const uint32 frameOffset, const uint32 slot, const uint32 cur)
	{
		if (!device->PipelineReady(cloudsPipeline) || !cloudTex[cur]) return;
		gfx::BindGroup &group = cloudsGroup[cur];
		if (!group)
		{
			gfx::Device::BindGroupEntry e[7];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = cloudNoise;
			e[2].binding = 2; e[2].sampler = repeatLinear;
			e[3].binding = 3; e[3].texture = Sky().skyView;
			e[4].binding = 4; e[4].sampler = linearClamp;
			e[5].binding = 5; e[5].buffer = skyData; e[5].size = 192;
			e[6].binding = 6; e[6].texture = cloudTex[cur ^ 1];      // (last frame's)
			group = device->CreateBindGroup(cloudsPipeline, e, 7);
		}
		graph.Use(cl, { { cloudTex[cur], gfx::Access::ColorTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 1; pass.colors[0].texture = cloudTex[cur]; pass.colors[0].load = gfx::Load::DontCare;
		pass.width = std::max(1u, targetWidth / 2); pass.height = std::max(1u, targetHeight / 2); pass.debugName = "Clouds";
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)pass.width, (f32)pass.height);
		cl->SetPipeline(cloudsPipeline);
		const uint32 offsets[2] = { frameOffset, slot * 256 };
		cl->SetBindGroup(group, offsets, 2);
		cl->Draw(3, 1, 0, 0);
		cl->EndPass();
		graph.Use(cl, { { cloudTex[cur], gfx::Access::ShaderRead } });
	}

	void SceneRenderer::RecordCloudShadow(gfx::CommandList* cl, const uint32 frameOffset, const uint32 slot)
	{
		if (!device->PipelineReady(cloudShadowPipeline)) return;
		if (!cloudShadowGroup)
		{
			gfx::Device::BindGroupEntry e[4];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = cloudNoise;
			e[2].binding = 2; e[2].sampler = repeatLinear;
			e[3].binding = 5; e[3].buffer = skyData; e[3].size = 192;
			cloudShadowGroup = device->CreateBindGroup(cloudShadowPipeline, e, 4);
		}
		graph.Use(cl, { { cloudShadowTex, gfx::Access::ColorTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 1; pass.colors[0].texture = cloudShadowTex; pass.colors[0].load = gfx::Load::DontCare;
		pass.width = pass.height = kCloudShadowSize; pass.debugName = "CloudShadow";
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)kCloudShadowSize, (f32)kCloudShadowSize);
		cl->SetPipeline(cloudShadowPipeline);
		const uint32 offsets[2] = { frameOffset, slot * 256 };
		cl->SetBindGroup(cloudShadowGroup, offsets, 2);
		cl->Draw(3, 1, 0, 0);
		cl->EndPass();
		graph.Use(cl, { { cloudShadowTex, gfx::Access::ShaderRead } });
		cloudShadowOn = true;
	}

	// What the drawn items' recording takes of their materials, custom surfaces and meshes, made now, while the scene is
	// still: each one's draw data, a custom surface's parameters (and, moving its own vertices, its prepass pipeline and
	// group), the colours' stream - so that recording the frame reads nothing of the scene's objects, which a script or the
	// next frame's update may be changing by then
	void SceneRenderer::PrepareItems()
	{
		static_assert(sizeof(DrawData) == sizeof(DrawDataBlock), "DrawDataBlock holds a DrawData");
		itemData.clear();
		itemData.reserve(opaqueOrder.size() + transparentOrder.size() + 16);
		const uint32 slot = (uint32)(frameNumber % kFramesInFlight);
		auto prepare = [&](DrawItem &it)
		{
			if (it.dataIndex != ~0u) return;
			it.dataIndex = (uint32)itemData.size();
			itemData.emplace_back();
			FillDrawData(it, false, &itemData.back());
			if (it.vertexColor && it.mesh && it.mesh->Geometry) it.colors = ColorsFor(it.mesh->Geometry, it.gpu);
			if (it.custom)
			{
				uint64 hash = 0;
				CustomSurface* cs = SurfaceFor(it.custom, hash);
				if (!cs) return;
				it.customParams = WriteCustomParams(it.custom, cs);
				if (it.movesItself)
				{
					CustomKey key; key.surface = hash; key.cull = it.customCull; key.blend = kPrepassBlend; key.instanced = it.instances ? 1 : 0;
					key.skinned = it.skinned ? 1 : 0;
					it.customPrepass = CustomPipeline(key, cs);
					if (device->PipelineReady(it.customPrepass)) it.customPrepassGroup = CustomGroupFor(it.custom, cs, it.customPrepass, true);
				}
			}
		};
		(void)slot;
		for (uint32 i : opaqueOrder) prepare(items[i]);
		for (uint32 i : transparentOrder) prepare(items[i]);
		// (the casters' colours too: a shadow drawn with vertex colours takes the same stream)
		for (uint32 i : casterOrder) if (items[i].vertexColor && !items[i].colors && items[i].mesh && items[i].mesh->Geometry) items[i].colors = ColorsFor(items[i].mesh->Geometry, items[i].gpu);
	}

	// (a batch's draw data: its own with no matrix of its own - its instances carry theirs - and no shape)
	static void AsBatch(DrawData &dd)
	{
		const Matrix identity;
		memcpy(dd.model, identity.m, sizeof(dd.model));
		for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) dd.normalRows[r * 4 + c] = r == c ? 1.f : 0.f;
		memset(dd.shape, 0, sizeof(dd.shape));
	}

	void SceneRenderer::FillDrawData(const DrawItem &it, const bool batch, void* out)
	{
		DrawData &dd = *(DrawData*)out;
		dd = DrawData();
		const Matrix model = batch ? Matrix() : it.model;
		memcpy(dd.model, model.m, sizeof(dd.model));
		if (!batch) memcpy(dd.shape, it.shape, sizeof(dd.shape));
		dd.skin[0] = (f32)it.boneBase;
		const Matrix normal = model.Inverse().Transpose();      // (rows of its 3x3: column-major m[col * 4 + row])
		for (int r = 0; r < 3; r++) { dd.normalRows[r * 4 + 0] = normal.m[0 * 4 + r]; dd.normalRows[r * 4 + 1] = normal.m[1 * 4 + r]; dd.normalRows[r * 4 + 2] = normal.m[2 * 4 + r]; }
		dd.normalRows[11] = it.impostor ? 9.f : (f32)it.lodLevel;     // (its level of detail, for the debug view; 9 an impostor)
		if (it.custom)
		{
			dd.baseColor[0] = dd.baseColor[1] = dd.baseColor[2] = 1.f; dd.baseColor[3] = it.custom->GetOpacity();
			dd.surface[0] = 0.5f; dd.surface[2] = 0.5f;
			dd.uvTransform[0] = dd.uvTransform[1] = 1.f;
			return;
		}
		GenericShaderMaterial* gm = it.material;
		// (the material's colour where it says it has one - ShaderUsage::Color; a textured one without it is the map alone)
		const Vec4 albedo = (gm->GetOptions() & ShaderUsage::Color) ? SrgbToLinear(gm->GetColor()) : Vec4(1.f, 1.f, 1.f, 1.f);
		dd.baseColor[0] = albedo.x; dd.baseColor[1] = albedo.y; dd.baseColor[2] = albedo.z; dd.baseColor[3] = albedo.w * gm->GetOpacity();
		if (gm->GetOptions() & ShaderUsage::PBR)
		{
			dd.surface[0] = gm->GetRoughness(); dd.surface[1] = gm->GetMetallic();
		}
		else
		{
			// (a classic material's shininess as a roughness: the Blinn-Phong exponent s ~ 2 / a^2 - 2, a = roughness^2)
			dd.surface[0] = std::sqrt(std::sqrt(2.f / (std::max(gm->GetShininess(), 0.f) + 2.f))); dd.surface[1] = 0.f;
			// (and no glossier than its own roughness says - a leaf's 0.8: the default shininess made every classic surface
			// a 0.44, and a crown of two-sided leaf cards seen edge on was white with the sky's reflection)
			dd.surface[0] = std::max(dd.surface[0], gm->GetRoughness());
		}
		dd.surface[2] = 0.5f * gm->GetSpecularFactor();     // (surface.frag: f0 = 0.08 x this - the usual 4 %, scaled)
		// (w: 1 with a normal map, twice its clear coat in hundredths over that, and its grain in 512s - the DrawData is full)
		dd.surface[3] = (gm->GetNormalMap() ? 1.f : 0.f) + 2.f * std::floor(gm->GetClearcoat() * 100.f + 0.5f) + 512.f * (f32)gm->GetGrain() + (gm->GetWearMap() ? (gm->IsWearGlass() ? 4096.f : 2048.f) : 0.f);     // (and 2048 worn: its wear map in the height map's place)
		// (its own light, as its flags say - surface.frag: lit by none without Diffuse, PBR or cel shading; by distance
		// alone with Lighting2D) and an additive one's colour by its cover
		{
			const uint32 o = gm->GetOptions();
			const bool lit = (o & (ShaderUsage::Diffuse | ShaderUsage::PBR | ShaderUsage::CellShading)) != 0;
			dd.skin[2] = !lit ? 1.f : (o & ShaderUsage::Lighting2D) && !(o & ShaderUsage::PBR) ? 2.f : 0.f;
			const uint32 sf = gm->GetBlendingSFactor(), df = gm->GetBlendingDFactor();
			const bool multiply = (sf == BlendFunc::Dst_Color && df == BlendFunc::Zero) || (sf == BlendFunc::Zero && df == BlendFunc::Src_Color);
			dd.skin[3] = !Blended(gm) ? 0.f : multiply ? 2.f : df == BlendFunc::One ? 1.f : 0.f;     // (1 added, 2 multiplied)
		}
		dd.skin[1] = gm->GetDisplacementMap() && !gm->GetWearMap() ? std::max(gm->GetDisplacementHeight(), 0.f) : 0.f;     // (parallax: how deep its height map goes, in texcoord units)
		const Vec3 em = gm->GetEmission();
		dd.emission[0] = em.x; dd.emission[1] = em.y; dd.emission[2] = em.z;
		dd.emission[3] = (gm->GetOptions() & ShaderUsage::AlphaTest) ? gm->GetAlphaCutoff() : 0.f;
		const Vec2 uvScale = gm->GetUVScale(), uvOffset = gm->GetUVOffset();
		dd.uvTransform[0] = uvScale.x; dd.uvTransform[1] = uvScale.y; dd.uvTransform[2] = uvOffset.x; dd.uvTransform[3] = uvOffset.y;
		if (it.impostor && it.material)
		{
			// (an octahedral impostor's numbers in place of the texcoord's: radius, centre height, grid side - surface.vert/.frag IMPOSTOR)
			const Vec4 &imp = it.material->GetImpostor();
			dd.uvTransform[0] = imp.y; dd.uvTransform[1] = imp.z; dd.uvTransform[2] = imp.x; dd.uvTransform[3] = imp.w;     // (w: 2 a full sphere's atlas)
		}
		// (a plant: its sway, and how much sunlight it lets through - surface.vert, surface.frag)
		const Vec4 wind = gm->GetWind();
		dd.wind[0] = wind.x; dd.wind[1] = wind.y; dd.wind[2] = wind.z; dd.wind[3] = wind.w;
		dd.normalRows[3] = std::max(gm->GetLightThrough(), 0.f);
		dd.normalRows[7] = gm->GetSSRStrength();
		dd.normalRows[11] = it.impostor ? 9.f : (f32)it.lodLevel;     // (its level of detail, for the debug view; 9 an impostor)     // (its mirror floor's strength - surface.frag's MirrorFloor)
		// (wet - and its puddles - and the light under the skin: surface.frag)
		dd.wet[0] = gm->GetWetness(); dd.wet[1] = gm->GetPuddles(); dd.wet[2] = gm->GetPuddleSize();
		dd.wet[3] = it.lodFade;
		const Vec3 sss = SrgbToLinear(gm->GetSubsurfaceColor());
		dd.subsurface[0] = sss.x; dd.subsurface[1] = sss.y; dd.subsurface[2] = sss.z; dd.subsurface[3] = gm->GetSubsurfaceStrength();
		if (dd.subsurface[3] <= 0.f) dd.subsurface[1] = gm->GetShadowLift();     // (... and how far toward the sun it asks for its shadow)
		if (dd.subsurface[3] <= 0.f) dd.subsurface[0] = gm->GetAlbedoFloor();     // (nothing under the skin: its colour's place holds the albedo's floor)
		if (it.lensCut) dd.subsurface[3] = -1.f;     // (not inside the screen's lens: surface.frag - a gun's light under the skin is none)
		}

	void SceneRenderer::AddOverlay(const std::vector<OverlayVertex> &vertices, const bool lines, const bool depthTested)
	{
		const uint32 per = lines ? 2u : 3u;
		const uint32 count = (uint32)vertices.size() / per * per;
		if (!count) return;
		OverlayBatch b; b.first = (uint32)overlayVertices.size(); b.count = count; b.lines = lines; b.depthTested = depthTested;
		overlayVertices.insert(overlayVertices.end(), vertices.begin(), vertices.begin() + count);
		overlayBatches.push_back(b);
	}

	void SceneRenderer::RecordOverlay(gfx::CommandList* cl, const Matrix &viewProjection, const uint32 slot)
	{
		if (overlayFrameBatches.empty() || !device->PipelineReady(overlayLinePipeline) || !device->PipelineReady(overlayTrianglePipeline)) return;
		// (this frame's vertices in its slot of the ring, grown to hold them - the old one freed when its frames are done)
		const uint64 bytes = (uint64)overlayFrameVertices.size() * sizeof(OverlayVertex);
		if (bytes > overlayRingBytes)
		{
			if (overlayRing) device->Destroy(overlayRing);
			overlayRingBytes = std::max<uint64>(bytes * 2, 1 << 16);
			gfx::BufferDesc b; b.size = overlayRingBytes * kFramesInFlight; b.usage = gfx::BufVertex; b.memory = gfx::Memory::Upload; b.debugName = "Renderer.Overlay";
			overlayRing = device->CreateBuffer(b);
		}
		const uint64 base = overlayRingBytes * slot;
		device->Upload(overlayRing, base, overlayFrameVertices.data(), bytes);
		if (!overlayGroup)
		{
			gfx::Device::BindGroupEntry e[2]; e[0].binding = 1; e[0].texture = prepassDepth; e[1].binding = 2; e[1].sampler = pointClamp;
			overlayGroup = device->CreateBindGroup(overlayLinePipeline, e, 2);
		}
		f32 dd[20];
		memcpy(dd, viewProjection.m, 64);
		for (const OverlayBatch &b : overlayFrameBatches)
		{
			cl->SetPipeline(b.lines ? overlayLinePipeline : overlayTrianglePipeline);
			cl->SetBindGroup(overlayGroup, nullptr, 0);
			dd[16] = b.depthTested ? 1.f : 0.f; dd[17] = dd[18] = dd[19] = 0.f;
			cl->DrawData(dd, sizeof(dd));
			cl->SetVertexBuffer(0, overlayRing, base);
			cl->Draw(b.count, 1, b.first, 0);
		}
	}

	// (at half resolution only big soft ones - smoke, dust - where it cannot be seen: what is small or streaked, sparks and
	// rain a pixel or two across, at full size, or a half-size pixel blurs it away)
	bool SceneRenderer::ParticleWantsHalf(const ParticleSystem* ps) const
	{
		const ParticleSystemDesc &d = ps->GetDesc();
		return halfParticles && d.stretch <= 0.f && std::max(d.startSize, d.endSize) >= 0.1f;
	}

	void SceneRenderer::RecordParticleLayer(gfx::CommandList* cl, const uint32 frameOffset, const bool half)
	{
		const gfx::Texture layer = half ? particleTex : particleFullTex;
		if (particleSystems.empty() || !layer || !device->PipelineReady(particleCompositePipeline)) return;
		const uint32 w = half ? std::max(1u, targetWidth / 2) : targetWidth, h = half ? std::max(1u, targetHeight / 2) : targetHeight;
		graph.Use(cl, { { layer, gfx::Access::ColorTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 1; pass.colors[0].texture = layer; pass.colors[0].load = gfx::Load::Clear;
		pass.colors[0].clear[0] = pass.colors[0].clear[1] = pass.colors[0].clear[2] = pass.colors[0].clear[3] = 0.f;
		pass.width = w; pass.height = h; pass.debugName = "Particles";
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)w, (f32)h);
		RecordParticles(cl, frameOffset, half);
		cl->EndPass();
		graph.Use(cl, { { layer, gfx::Access::ShaderRead } });
		// Over the picture: their light, and what is behind them dimmed by their cover
		gfx::BindGroup &group = half ? particleCompositeGroup : particleFullCompositeGroup;
		if (!group)
		{
			gfx::Device::BindGroupEntry e[2]; e[0].binding = 1; e[0].texture = layer; e[1].binding = 2; e[1].sampler = linearClamp;
			group = device->CreateBindGroup(particleCompositePipeline, e, 2);
		}
		graph.Use(cl, { { hdr, gfx::Access::ColorTarget } });
		gfx::PassDesc cp;
		cp.colorCount = 1; cp.colors[0].texture = hdr; cp.colors[0].load = gfx::Load::Keep;
		cp.width = targetWidth; cp.height = targetHeight; cp.debugName = "ParticleComposite";
		cl->BeginPass(cp);
		cl->SetViewport(0.f, 0.f, (f32)targetWidth, (f32)targetHeight);
		cl->SetPipeline(particleCompositePipeline);
		cl->SetBindGroup(group, nullptr, 0);
		cl->Draw(3, 1, 0, 0);
		cl->EndPass();
		graph.Use(cl, { { hdr, gfx::Access::ShaderRead } });
	}

	void SceneRenderer::RecordTemporalAA(gfx::CommandList* cl, const uint32 frameOffset, const uint32 slot, const uint32 cur)
	{
		if (!device->PipelineReady(taaPipeline) || !taaTex[cur]) return;
		gfx::BindGroup &g = taaGroups[cur];
		if (!g)
		{
		gfx::Device::BindGroupEntry e[6];
		e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
		e[1].binding = 1; e[1].texture = hdr;
		e[2].binding = 2; e[2].sampler = linearClamp;
		e[3].binding = 3; e[3].texture = taaTex[cur ^ 1];      // (last frame's result)
		e[4].binding = 4; e[4].texture = prepassDepth;
		e[5].binding = 5; e[5].buffer = taaData; e[5].size = 208;
		e[5].size = 224;
		gfx::Device::BindGroupEntry all[9] = { e[0], e[1], e[2], e[3], e[4], e[5], gfx::Device::BindGroupEntry(), gfx::Device::BindGroupEntry(), gfx::Device::BindGroupEntry() };
		all[6].binding = 6; all[6].texture = velocityTex;
		all[7].binding = 7; all[7].texture = particleFullTex;
		all[8].binding = 8; all[8].texture = particleTex;
		g = device->CreateBindGroup(taaPipeline, all, 9);
		}
		graph.Use(cl, { { taaTex[cur], gfx::Access::ColorTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 1; pass.colors[0].texture = taaTex[cur]; pass.colors[0].load = gfx::Load::DontCare;
		pass.width = outputWidth; pass.height = outputHeight; pass.debugName = "TemporalAA";
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)outputWidth, (f32)outputHeight);
		cl->SetPipeline(taaPipeline);
		const uint32 offsets[2] = { frameOffset, slot * 256 };
		cl->SetBindGroup(g, offsets, 2);
		cl->Draw(3, 1, 0, 0);
		cl->EndPass();
		// (the result back where the rest reads the picture from: bloom, exposure, the tonemap, the reflections' copy)
		graph.Use(cl, { { taaTex[cur], gfx::Access::CopySrc }, { picture, gfx::Access::CopyDst } });
		cl->CopyTexture(taaTex[cur], picture);
		graph.Use(cl, { { taaTex[cur], gfx::Access::ShaderRead }, { picture, gfx::Access::ShaderRead } });
	}

	void SceneRenderer::RecordPost(gfx::CommandList* cl, const View &view, const uint32 frameOffset)
	{
		if (!device->PipelineReady(postPipeline) || !postTex) return;
		if (!postGroup)
		{
			gfx::Device::BindGroupEntry e[5];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = hdr;
			e[2].binding = 2; e[2].sampler = linearClamp;
			e[3].binding = 3; e[3].texture = velocityTex;
			e[4].binding = 4; e[4].texture = prepassDepth;
			postGroup = device->CreateBindGroup(postPipeline, e, 5);
		}
		// (where the sun is on the screen: through this frame's view)
		f32 dd[16] = {};
		if (rec.shaftsStrength > 0.f && skyOn && lastSunDirection.w > 0.f)
		{
			const Vec3 sunDir(lastSunDirection.x, lastSunDirection.y, lastSunDirection.z);
			const Vec4 c = lastViewProjection * Vec4(view.cameraWorld.GetTranslation() + sunDir * 10000.f, 1.f);
			if (c.w > 0.f)
			{
				dd[0] = rec.shaftsStrength; dd[1] = 0.965f; dd[2] = 0.85f;
				dd[4] = c.x / c.w * 0.5f + 0.5f; dd[5] = 0.5f - c.y / c.w * 0.5f; dd[6] = 1.f; dd[7] = sunDir.y;
			}
		}
		dd[8] = rec.dofFocus; dd[9] = rec.dofRange; dd[10] = rec.dofBlur;
		// (the shutter as a time - its share of a 60 Hz frame - not of whatever this frame lasted: as a share of each frame,
		// the blur shrank to a quarter at 240 fps and changed length with every uneven frame - the picture pulsed)
		dd[12] = rec.motionShutter * (1.f / 60.f) / std::max(postFrameSeconds, 1.f / 500.f);
		dd[13] = rec.motionLongest > 0.f ? std::max(rec.motionLongest * (f32)targetHeight, 1.f) : 24.f; dd[14] = rec.motionLongest > 0.f ? 1.f : 0.f;
		graph.Use(cl, { { postTex, gfx::Access::ColorTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 1; pass.colors[0].texture = postTex; pass.colors[0].load = gfx::Load::DontCare;
		pass.width = targetWidth; pass.height = targetHeight; pass.debugName = "Post";
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)targetWidth, (f32)targetHeight);
		cl->SetPipeline(postPipeline);
		cl->SetBindGroup(postGroup, &frameOffset, 1);
		cl->DrawData(dd, sizeof(dd));
		cl->Draw(3, 1, 0, 0);
		cl->EndPass();
		// (back where the rest reads the picture from)
		graph.Use(cl, { { postTex, gfx::Access::CopySrc }, { hdr, gfx::Access::CopyDst } });
		cl->CopyTexture(postTex, hdr);
		graph.Use(cl, { { postTex, gfx::Access::ShaderRead }, { hdr, gfx::Access::ShaderRead } });
	}

	void SceneRenderer::CreateParticles()
	{
		particleRingBytes = kParticleRingStart;
		gfx::BufferDesc b; b.size = particleRingBytes * kFramesInFlight; b.usage = gfx::BufVertex; b.memory = gfx::Memory::Upload; b.debugName = "Renderer.Particles";
		particleRing = device->CreateBuffer(b);
		gfx::GraphicsPipelineDesc p;
		p.vertex = particleVS; p.fragment = particleFS;
		// (5: the frame's lights - a lit particle takes the point and spot lights too: a car's spray at night lit by the
		// headlights crossing it, not by the moon alone - dark blue sheets in the beams' pool)
		p.material = { { 0, gfx::BindingKind::Uniform, true, true, false, true }, { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::Sampler, false, true },
			{ 3, gfx::BindingKind::DepthTexture, false, true }, { 4, gfx::BindingKind::Texture2D, false, true }, { 5, gfx::BindingKind::StorageRead, false, true, false, true } };
		p.drawDataBytes = 80;
		p.bindings = { { 0, 32, true } };
		p.attributes = { { 0, 0, gfx::Format::RGBA32F, 0 }, { 1, 0, gfx::Format::RGBA32F, 16 } };
		// (full size: a layer of their own, as half resolution's - no depth target, no multisampling, the prepass's depth
		// hides them - laid over the picture after the scene pass, which keeps its picture for the reflections first)
		p.fragment = particleScreenFS;
		p.cull = gfx::Cull::None; p.depthTest = false; p.depthWrite = false;
		p.colorCount = 1; p.colorFormats[0] = gfx::Format::RGBA16F; p.depthFormat = gfx::Format::Unknown; p.samples = 1;
		p.blend[0] = gfx::Blend::PremultipliedAlpha; p.debugName = "Renderer.Particles";
		particleAlphaPipeline = device->CreatePipeline(p);
		p.blend[0] = gfx::Blend::Additive; p.debugName = "Renderer.Particles (additive)";
		particleAddPipeline = device->CreatePipeline(p);
		// (half resolution: no depth target, no multisampling - the prepass's depth hides them; colour and cover kept)
		p.fragment = particleHalfFS; p.depthTest = false; p.depthFormat = gfx::Format::Unknown; p.samples = 1; p.colorFormats[0] = gfx::Format::RGBA16F;
		p.blend[0] = gfx::Blend::PremultipliedAlpha; p.debugName = "Renderer.Particles (half)";
		particleHalfAlphaPipeline = device->CreatePipeline(p);
		p.blend[0] = gfx::Blend::Additive; p.debugName = "Renderer.Particles (half, additive)";
		particleHalfAddPipeline = device->CreatePipeline(p);
		gfx::GraphicsPipelineDesc c;
		c.vertex = fullscreenVS; c.fragment = particleCompositeFS; c.cull = gfx::Cull::None; c.depthTest = c.depthWrite = false;
		c.material = { { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::Sampler, false, true } };
		c.colorCount = 1; c.colorFormats[0] = kHdrFormat; c.blend[0] = gfx::Blend::PremultipliedAlpha; c.debugName = "Renderer.ParticleComposite";
		particleCompositePipeline = device->CreatePipeline(c);
		// (the systems simulated on the GPU: their step, a thread a particle - particle_sim.comp)
		{
			gfx::ComputePipelineDesc cp;
			cp.compute = particleSimCS;
			gfx::BindingDesc state = { 1, gfx::BindingKind::StorageReadWrite, false, false, true }, stream = { 2, gfx::BindingKind::StorageReadWrite, false, false, true };
			cp.material = { state, stream };
			cp.drawDataBytes = 112; cp.debugName = "Renderer.ParticleSim";
			particleSimPipeline = device->CreatePipeline(cp);
		}
		// (the skybox: behind everything - only where the depth is still the clear's far, reversed Z 0)
		gfx::GraphicsPipelineDesc k;
		k.vertex = fullscreenVS; k.fragment = skyboxFS; k.cull = gfx::Cull::None;
		k.material = { { 0, gfx::BindingKind::Uniform, true, true, false, true }, { 1, gfx::BindingKind::TextureCube, false, true }, { 2, gfx::BindingKind::Sampler, false, true } };
		k.colorCount = 1; k.colorFormats[0] = kHdrFormat; k.depthFormat = kDepthFormat; k.depthTest = true; k.depthWrite = false; k.depthCompare = gfx::Compare::GreaterEqual;
		k.samples = kSceneSamples; k.debugName = "Renderer.Skybox";
		skyboxPipeline = device->CreatePipeline(k);
		k.fragment = skyboxTableFS; k.depthFormat = gfx::Format::Unknown; k.depthTest = false; k.samples = 1; k.colorFormats[0] = gfx::Format::RGBA16F;
		k.debugName = "Renderer.SkyboxTable";
		skyboxTablePipeline = device->CreatePipeline(k);
		// (the overlay: over the tonemapped picture - the backbuffer's format, or a texture made with it)
		gfx::GraphicsPipelineDesc o;
		o.vertex = overlayVS; o.fragment = overlayFS;
		o.material = { { 1, gfx::BindingKind::DepthTexture, false, true }, { 2, gfx::BindingKind::Sampler, false, true } };
		o.drawDataBytes = 80;
		o.bindings = { { 0, (uint16_t)sizeof(OverlayVertex), false } };
		o.attributes = { { 0, 0, gfx::Format::RGB32F, 0 }, { 1, 0, gfx::Format::RGBA32F, 12 } };
		o.cull = gfx::Cull::None; o.depthTest = false; o.depthWrite = false;
		o.colorCount = 1; o.colorFormats[0] = gfx::Format::Unknown; o.blend[0] = gfx::Blend::Alpha;
		o.topology = gfx::Topology::Lines; o.debugName = "Renderer.Overlay (lines)";
		overlayLinePipeline = device->CreatePipeline(o);
		o.topology = gfx::Topology::Triangles; o.debugName = "Renderer.Overlay (triangles)";
		overlayTrianglePipeline = device->CreatePipeline(o);
		if (const char* e = getenv("PYROS_RENDERER_HALF_PARTICLES")) halfParticles = e[0] != '0';
	}

	void SceneRenderer::HideOccluded(SceneGraph* scene, const View &view, const Matrix &projection)
	{
		// As the old renderer did (OcclusionCulling.cpp, lost with it): what the big still things in view hide, and what
		// is behind a hill, is not drawn - it still casts its shadow (the shadow passes list their casters themselves).
		// Each renderer from its own camera: a scope's picture is another renderer, and asks from where the scope looks.
		// It errs toward drawing: nothing crossing the near plane, nothing see-through, nothing drawn without a depth test
		// is hidden; only still, opaque things that are not instanced occlude (OcclusionBuffer::CanOcclude); a thing the
		// eye is inside does not occlude (a cave's rock, a house, from within); and nothing under the ground - in a cave, a
		// cellar - is hidden by the ground, whose horizon is made from its surface.
		PYROS_PROFILE_SCOPE("R.Occlusion");
		if (!scene || projection.m[15] != 0.f) return;     // (perspective views only)
		const Vec3 eye = view.cameraWorld.GetTranslation();
		// (resting where it does not pay: thirty frames hiding under kWorth triangles, it looks only every fifteenth - and
		// not again while the view stays where it was)
		static const uint32 kWorth = 50000, kQuietFrames = 30, kRestEvery = 15;
		occlusionTick++;
		// (the ground's horizon the same: on a circuit it was worked out and every item asked of it each frame, 0.4 ms of
		// them, to hide next to nothing)
		const bool groundResting = groundQuiet >= kQuietFrames && (occlusionTick % kRestEvery) != 0;
		const bool byGround = !groundResting && TerrainOcclusion::GetEnabled() && terrainOcclusion.Update(scene, eye);
		bool resting = occlusionQuiet >= kQuietFrames && (occlusionTick % kRestEvery) != 0;
		const Vec3 along = (view.cameraWorld * Vec4(0.f, 0.f, -1.f, 0.f)).xyz().normalize();
		if (occlusionQuiet >= kQuietFrames && !resting)
		{
			const bool same = items.size() == occlusionLookedAt && eye.distanceSQR(occlusionLookedFrom) < 0.0625f && along.dotProduct(occlusionLookedAlong) > 0.9995f;
			if (same) resting = true;
			else { occlusionLookedFrom = eye; occlusionLookedAlong = along; occlusionLookedAt = items.size(); }
		}
		else if (occlusionQuiet < kQuietFrames) occlusionLookedAt = (size_t)-1;
		bool byOccluders = false;
		const f32 nearZ = view.nearZ > 0.f ? view.nearZ : 0.1f;
		if (OcclusionBuffer::GetEnabled() && !resting)
		{
			PYROS_PROFILE_SCOPE("R.Occluders");
			occlusionBuffer.Begin(view.cameraWorld.Inverse(), projection, eye, nearZ);
			std::vector<std::pair<f32, RenderingComponent*> > picks;
			for (const DrawItem &it : items)
			{
				if (!it.visible || it.transparent || it.instances || it.skinned || it.movesItself || !it.mesh) continue;
				RenderingComponent* rc = it.mesh->renderingComponent;
				if (!rc || !rc->GetOwner()) continue;
				const f32 r = std::max(it.radius, rc->GetOwner()->GetBoundingSphereRadiusWorldSpace());
				if (eye.distanceSQR(it.center) < r * r) continue;     // (the eye inside it)
				if (!occlusionBuffer.CanOcclude(rc, r)) continue;
				const f32 dist = std::max(0.5f, sqrtf(eye.distanceSQR(it.center)) - r * 0.5f);
				picks.push_back(std::make_pair(r / dist, rc));
			}
			std::sort(picks.begin(), picks.end(), [](const std::pair<f32, RenderingComponent*> &a, const std::pair<f32, RenderingComponent*> &b) { return a.first > b.first || (a.first == b.first && a.second < b.second); });
			std::vector<RenderingComponent*> drawn;
			for (size_t i = 0; i < picks.size() && drawn.size() < OcclusionBuffer::kMaxOccluders; i++)
			{
				if (std::find(drawn.begin(), drawn.end(), picks[i].second) != drawn.end()) continue;
				drawn.push_back(picks[i].second);
				occlusionBuffer.Draw(picks[i].second);
			}
			occlusionBuffer.Finish();
			byOccluders = occlusionBuffer.Ready();
			FrameProfiler::Instance().Counter("Occlusion.Occluders", (f64)occlusionBuffer.OccludersDrawn());
		}
		if (!byOccluders && !byGround) return;
		uint32 hidden = 0; uint64 hiddenTris = 0, groundTris = 0;
		for (DrawItem &it : items)
		{
			if (!it.visible || it.transparent || it.radius <= 0.f || it.movesItself || !it.mesh) continue;
			if (it.mesh->Material && !it.mesh->Material->IsDepthTesting()) continue;
			if (eye.distanceSQR(it.center) < (it.radius + nearZ) * (it.radius + nearZ)) continue;     // (round the eye: never)
			bool gone = byOccluders && occlusionBuffer.Hidden(it.center, it.radius);
			if (!gone && byGround && terrainOcclusion.Hidden(it.center, it.radius))
			{
				// (under the ground - in a cave: the ground's horizon says nothing of it; asked again only when it moved)
				RenderingComponent* rc = it.mesh->renderingComponent;
				std::pair<Vec3, bool> &known = underGround[rc];
				if (!(known.first.x == it.center.x && known.first.y == it.center.y && known.first.z == it.center.z) || underGround.size() == 1)
				{
					f32 ground = 0.f;
					known.second = TerrainEditor::HeightAt(scene, it.center.x, it.center.z, ground) && it.center.y - it.radius < ground - 0.3f;
					known.first = it.center;
				}
				gone = !known.second;
				if (gone && it.mesh->Geometry) groundTris += it.mesh->Geometry->GetIndexData().size() / 3 * std::max<uint32>(1u, it.instanceCount);
			}
			if (!gone) continue;
			it.visible = false; hidden++;
			if (it.mesh->Geometry) hiddenTris += it.mesh->Geometry->GetIndexData().size() / 3 * std::max<uint32>(1u, it.instanceCount);
		}
		if ((frameNumber & 1023) == 0 && underGround.size() > 20000) underGround.clear();
		FrameProfiler::Instance().Counter("Occlusion.Hidden", (f64)hidden);
		FrameProfiler::Instance().Counter("Occlusion.HiddenTris", (f64)hiddenTris);
		if (byOccluders) occlusionQuiet = hiddenTris >= kWorth ? 0 : occlusionQuiet + 1;
		if (byGround) groundQuiet = groundTris >= kWorth ? 0 : groundQuiet + 1;
	}

	void SceneRenderer::ForgetRayTracing()
	{
		for (std::unordered_map<IGeometry*, RtGeometry>::iterator i = rtGeometries.begin(); i != rtGeometries.end(); ++i) device->Destroy(i->second.geometry);
		rtGeometries.clear();
		rtScene.reset(); rtSceneOf = nullptr; rtRefused = false;
	}

	void SceneRenderer::BuildRayInstances()
	{
		PYROS_PROFILE_SCOPE("R.BuildRayInstances");
		// The frame's scene for the GPU's ray tracing: every opaque thing gathered - in view or not, what casts a shadow
		// into it or shows in a mirror may be anywhere - its mesh built once (again where it changed), and its colour
		// and glow by its place in the list (what a reflected ray found, rtreflect.frag)
		std::vector<gfx::Device::RayInstance> instances;
		std::vector<f32> mats;
		instances.reserve(items.size());
		uint32 instancedBudget = 50000;     // (an instanced set's members, at most this many in all)
		auto rows = [](const Matrix &m, f32* t) { for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++) t[r * 4 + c] = m.m[c * 4 + r]; };
		for (const DrawItem &it : items)
		{
			if (it.transparent || !it.mesh || !it.mesh->Geometry) continue;
			IGeometry* g = it.mesh->Geometry;
			RtGeometry &rg = rtGeometries[g];
			const uint64 content = ContentRevision(g);
			if (!rg.geometry || rg.revision != content || rg.geometryId != g->GetInstanceID())
			{
				if (rg.geometry) device->Destroy(rg.geometry);
				rg = RtGeometry(); rg.revision = content; rg.geometryId = g->GetInstanceID();
				AttributeSource pos = SourceOf(g, "aPosition"), nor = SourceOf(g, "aNormal"), uv = SourceOf(g, "aTexcoord");
				PrimitiveArrays(g, pos, nor, uv);
				const uint32* indexData = nullptr; size_t indexCount = 0;
				IndicesOf(g, indexData, indexCount);
				if (pos.base && indexData && indexCount >= 3 && pos.stride % 4 == 0)
					rg.geometry = device->CreateRayGeometry((const f32*)pos.base, pos.count, (uint32)(pos.stride / 4), indexData, (uint32)indexCount);
			}
			if (!rg.geometry) continue;
			Vec4 albedo(0.7f, 0.7f, 0.7f, 1.f); Vec3 glow;
			if (GenericShaderMaterial* gm = it.material)
			{
				if (gm->GetOptions() & ShaderUsage::Color) albedo = SrgbToLinear(gm->GetColor());
				glow = gm->GetEmission();
			}
			const f32 mat[8] = { albedo.x, albedo.y, albedo.z, 1.f, glow.x, glow.y, glow.z, 0.f };
			auto add = [&](const Matrix &world) { gfx::Device::RayInstance ri; ri.geometry = rg.geometry; rows(world, ri.transform); instances.push_back(ri); mats.insert(mats.end(), mat, mat + 8); };
			if (it.instances)
			{
				RenderingInstancedComponent* ic = it.mesh && it.mesh->renderingComponent && it.mesh->renderingComponent->GetComponentType() == ComponentType::RenderingInstancedComponent
					? static_cast<RenderingInstancedComponent*>(it.mesh->renderingComponent) : nullptr;
				if (!ic) continue;
				const uint32 n = std::min((uint32)ic->transform.size(), it.instanceCount);
				if (n > instancedBudget) continue;
				instancedBudget -= n;
				for (uint32 i = 0; i < n; i++) add(it.model * ic->transform[i]);
			}
			else add(it.model);
		}
		device->SetRayScene(instances.data(), (uint32)instances.size());
		if (mats.empty()) mats.assign(8, 0.7f);
		rtInstanceCount = (uint32)(mats.size() / 8);
		const uint64 bytes = mats.size() * 4;
		if (bytes > rtInstanceMaterialsBytes || !rtInstanceMaterials)
		{
			if (rtInstanceMaterials) device->Destroy(rtInstanceMaterials);
			gfx::BufferDesc d; d.size = std::max<uint64>(bytes + bytes / 2, 4096); d.usage = gfx::BufStorage | gfx::BufCopyDst; d.debugName = "Renderer.RTInstanceMaterials";
			rtInstanceMaterials = device->CreateBuffer(d); rtInstanceMaterialsBytes = d.size;
			if (rtReflectRQGroup) { device->Destroy(rtReflectRQGroup); rtReflectRQGroup = gfx::BindGroup(); }
		}
		device->Upload(rtInstanceMaterials, 0, mats.data(), bytes);
	}

	void SceneRenderer::PrepareRayTracing(SceneGraph* scene)
	{
		PYROS_PROFILE_SCOPE("R.PrepareRayTracing");
		// The scene's triangles as rays see them: made where the scene is another, made again where something came or
		// went, refitted where things only moved - and what changed uploaded
		bool upload = false;
		if (!rtScene || rtSceneOf != scene)
		{
			rtScene.reset(new RayScene());
			rtSceneOf = scene;
			rtRefused = false;
			if (scene && rtScene->BuildFromScene(scene))
			{
				// (more than the shaders' own walk does in a frame: neither tracer - the shadow maps and the screen's reflections)
				// (PYROS_RT_SOFTWARE_LIMIT=<triangles>: another limit - to see the fallback on a small scene)
				static const uint32 limit = getenv("PYROS_RT_SOFTWARE_LIMIT") ? (uint32)atol(getenv("PYROS_RT_SOFTWARE_LIMIT")) : kSoftwareRayTriangles;
				if (rtScene->TriangleCount() > limit)
				{
					fprintf(stderr, "[renderer] %u triangles: more than the shaders' own ray tracer takes (%u) and no ray-tracing hardware - the shadow maps and the screen's reflections\n", rtScene->TriangleCount(), limit);
					rtScene->Clear(); rtRefused = true; targetWidth = 0; rtSceneOf = scene;
					return;
				}
				rtScene->Build(4);
			}
			upload = true;
		}
		else
		{
			const RaySceneChange::Enum change = rtScene->RefreshTransforms();
			if (change == RaySceneChange::NeedsRebuild) { rtScene->Clear(); if (rtScene->BuildFromScene(scene)) rtScene->Build(4); upload = true; }
			else if (change == RaySceneChange::Moved) { rtScene->RefitBVH(); upload = true; }
		}
		if (!upload) return;
		std::vector<f32> tris, nodes; std::vector<uint32> indices;
		rtScene->PackForGPU(tris, nodes, indices);
		if (tris.empty()) { tris.assign(RayScene::kTriangleStrideFloats, 0.f); }
		if (nodes.empty()) { nodes.assign(RayScene::kNodeStrideFloats, 0.f); }
		if (indices.empty()) indices.push_back(0);
		auto put = [&](gfx::Buffer &b, uint64 &have, const void* data, uint64 bytes, const char* name)
		{
			if (bytes > have || !b)
			{
				if (b) device->Destroy(b);
				gfx::BufferDesc d; d.size = bytes; d.usage = gfx::BufStorage | gfx::BufCopyDst; d.memory = gfx::Memory::GpuOnly; d.debugName = name;
				b = device->CreateBuffer(d); have = bytes;
				if (rtShadowGroup) { device->Destroy(rtShadowGroup); rtShadowGroup = gfx::BindGroup(); }
		if (rtShadowRQGroup) { device->Destroy(rtShadowRQGroup); rtShadowRQGroup = gfx::BindGroup(); }
		if (rtReflectRQGroup) { device->Destroy(rtReflectRQGroup); rtReflectRQGroup = gfx::BindGroup(); }
			}
			device->Upload(b, 0, data, bytes);
		};
		put(rtTriangles, rtTrianglesBytes, tris.data(), tris.size() * 4, "Renderer.RTTriangles");
		put(rtNodes, rtNodesBytes, nodes.data(), nodes.size() * 4, "Renderer.RTNodes");
		put(rtIndices, rtIndicesBytes, indices.data(), indices.size() * 4, "Renderer.RTIndices");
		// (each material's colour and glow - what a reflected ray finds)
		std::vector<f32> mats;
		for (const RayMaterial &m : rtScene->materials) { const f32 a[8] = { m.albedo.x, m.albedo.y, m.albedo.z, 1.f, m.emissive.x, m.emissive.y, m.emissive.z, 0.f }; mats.insert(mats.end(), a, a + 8); }
		if (mats.empty()) mats.assign(8, 0.8f);
		rtMaterialCount = (uint32)(mats.size() / 8);
		const uint64 before = rtMaterialsBytes;
		put(rtMaterials, rtMaterialsBytes, mats.data(), mats.size() * 4, "Renderer.RTMaterials");
		if (rtMaterialsBytes != before && rtReflectGroup) { device->Destroy(rtReflectGroup); rtReflectGroup = gfx::BindGroup(); }
	}

	void SceneRenderer::RecordRTReflections(gfx::CommandList* cl, const uint32 frameOffset)
	{
		const bool hw = RtHardware();
		const gfx::Pipeline pipe = hw ? rtReflectRQPipeline : rtReflectPipeline;
		if (!device->PipelineReady(pipe) || !hdrPrevious) return;
		if (hw ? !rtInstanceMaterials : (!rtTriangles || !rtMaterials)) return;
		if (hw && !rtReflectRQGroup)
		{
			gfx::Device::BindGroupEntry e[6];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = prepassDepth;
			e[2].binding = 3; e[2].sampler = pointClamp;
			e[3].binding = 7; e[3].buffer = rtInstanceMaterials; e[3].size = rtInstanceMaterialsBytes;
			e[4].binding = 9; e[4].texture = hdrPrevious;
			e[5].binding = 10; e[5].texture = Sky().skySH;
			rtReflectRQGroup = device->CreateBindGroup(rtReflectRQPipeline, e, 6);
		}
		if (!hw && !rtReflectGroup)
		{
			gfx::Device::BindGroupEntry e[9];
			e[8].binding = 9; e[8].texture = hdrPrevious;
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = prepassDepth;
			e[2].binding = 3; e[2].sampler = pointClamp;
			e[3].binding = 4; e[3].buffer = rtTriangles; e[3].size = rtTrianglesBytes;
			e[4].binding = 5; e[4].buffer = rtNodes; e[4].size = rtNodesBytes;
			e[5].binding = 6; e[5].buffer = rtIndices; e[5].size = rtIndicesBytes;
			e[6].binding = 7; e[6].buffer = rtMaterials; e[6].size = rtMaterialsBytes;
			e[7].binding = 10; e[7].texture = Sky().skySH;
			rtReflectGroup = device->CreateBindGroup(rtReflectPipeline, e, 9);
		}
		graph.Use(cl, { { rtReflectTex, gfx::Access::ColorTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 1; pass.colors[0].texture = rtReflectTex; pass.colors[0].load = gfx::Load::DontCare;
		pass.width = targetWidth; pass.height = targetHeight; pass.debugName = "RTReflections";
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)targetWidth, (f32)targetHeight);
		cl->SetPipeline(pipe);
		cl->SetBindGroup(hw ? rtReflectRQGroup : rtReflectGroup, &frameOffset, 1);
		{ static int said = -1; if (said != (int)hw) { said = (int)hw; fprintf(stderr, "[renderer] ray-traced %s: %s\n", "reflections", hw ? "the GPU's ray tracing (ray queries)" : "the shaders' own BVH walk"); } }
		const f32 dd[4] = { 500.f, hw || (rtScene && rtScene->TriangleCount() > 0) ? 1.f : 0.f, (f32)(hw ? rtInstanceCount : rtMaterialCount), (f32)(frameNumber % 1024) };
		cl->DrawData(dd, sizeof(dd));
		cl->Draw(3, 1, 0, 0);
		cl->EndPass();
		graph.Use(cl, { { rtReflectTex, gfx::Access::ShaderRead } });
	}

	void SceneRenderer::RecordRTShadows(gfx::CommandList* cl, const uint32 frameOffset)
	{
		// (the GPU's own ray tracing where it has it: the frame's scene in place of the BVH's buffers)
		const bool hw = RtHardware();
		const gfx::Pipeline pipe = hw ? rtShadowRQPipeline : rtShadowPipeline;
		if (!device->PipelineReady(pipe) || (!hw && !rtTriangles)) return;
		if (hw && !rtShadowRQGroup)
		{
			gfx::Device::BindGroupEntry e[4];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = prepassDepth;
			e[2].binding = 2; e[2].texture = aoA;
			e[3].binding = 3; e[3].sampler = linearClamp;
			rtShadowRQGroup = device->CreateBindGroup(rtShadowRQPipeline, e, 4);
		}
		if (!hw && !rtShadowGroup)
		{
			gfx::Device::BindGroupEntry e[7];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = prepassDepth;
			e[2].binding = 2; e[2].texture = aoA;
			e[3].binding = 3; e[3].sampler = linearClamp;
			e[4].binding = 4; e[4].buffer = rtTriangles; e[4].size = rtTrianglesBytes;
			e[5].binding = 5; e[5].buffer = rtNodes; e[5].size = rtNodesBytes;
			e[6].binding = 6; e[6].buffer = rtIndices; e[6].size = rtIndicesBytes;
			rtShadowGroup = device->CreateBindGroup(rtShadowPipeline, e, 7);
		}
		graph.Use(cl, { { aoRT, gfx::Access::ColorTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 1; pass.colors[0].texture = aoRT; pass.colors[0].load = gfx::Load::DontCare;
		pass.width = targetWidth; pass.height = targetHeight; pass.debugName = "RTShadows";
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)targetWidth, (f32)targetHeight);
		cl->SetPipeline(pipe);
		cl->SetBindGroup(hw ? rtShadowRQGroup : rtShadowGroup, &frameOffset, 1);
		{ static int said = -1; if (said != (int)hw) { said = (int)hw; fprintf(stderr, "[renderer] ray-traced %s: %s\n", "shadows", hw ? "the GPU's ray tracing (ray queries)" : "the shaders' own BVH walk"); } }
		const f32 dd[4] = { rtShadowsOn ? rtSunAngle : rtSunSoftness, hw || (rtScene && rtScene->TriangleCount() > 0) ? 1.f : 0.f, (f32)(frameNumber % 1024), 2000.f };
		cl->DrawData(dd, sizeof(dd));
		cl->Draw(3, 1, 0, 0);
		cl->EndPass();
		graph.Use(cl, { { aoRT, gfx::Access::ShaderRead } });
	}

	// The grids (FluidVolumes) and their light, packed fresh: smoke.frag's SmokeData - made while the frame is prepared
	// (the smoke's lamps, sun and wind are its own statics, which scripts set: RecordSmoke reads none of them)
	void SceneRenderer::PrepareSmoke(const uint32 slot)
	{
		std::vector<f32> b(kSmokeDataSlot / 4, 0.f);
		auto put = [&](uint32 vec4Index, f32 x, f32 y, f32 z, f32 w) { f32* p = &b[vec4Index * 4]; p[0] = x; p[1] = y; p[2] = z; p[3] = w; };
		const std::vector<FluidVolumes::Volume> &volumes = Fluids().Volumes();
		const uint32 count = std::min((uint32)volumes.size(), FluidVolumes::MaxVolumes);
		f32 finest = 1e9f;
		for (uint32 v = 0; v < count; v++)
		{
			const FluidVolumes::Volume &g = volumes[v];
			finest = std::min(finest, g.cell);
			put(6 + v, g.origin.x, g.origin.y, g.origin.z, g.cell);
			put(14 + v, (f32)g.nx, (f32)g.ny, (f32)g.nz, (f32)g.offset);
			put(22 + v, g.color.x, g.color.y, g.color.z, g.emission);
			put(30 + v, g.fade, g.thickness, g.kind, 0.f);
		}
		// (a step about a cell of the finest grid: what the simulation resolves, and no more)
		put(0, (f32)count, 0.f, 5.f, std::min(std::max(finest * 1.1f, 0.06f), 0.35f));     // (grids, -, extinction, step)
		put(1, 3.2f, 0.45f, 0.f, 150.f);                                                   // (detail scale, its strength, -, max steps)
		uint32 used = 0;
		const std::vector<VolumetricSmoke::LocalLight> &lamps = VolumetricSmoke::GetLocalLights();
		for (size_t l = 0; l < lamps.size() && used < 8; l++)
		{
			const VolumetricSmoke::LocalLight &lamp = lamps[l];
			bool reaches = false;
			for (uint32 v = 0; v < count && !reaches; v++)
			{
				const FluidVolumes::Volume &g = volumes[v];
				const Vec3 lo = g.origin, hi = g.origin + Vec3((f32)g.nx, (f32)g.ny, (f32)g.nz) * g.cell;
				const f32 dx = std::max(std::max(lo.x - lamp.position.x, lamp.position.x - hi.x), 0.f);
				const f32 dy = std::max(std::max(lo.y - lamp.position.y, lamp.position.y - hi.y), 0.f);
				const f32 dz = std::max(std::max(lo.z - lamp.position.z, lamp.position.z - hi.z), 0.f);
				reaches = dx * dx + dy * dy + dz * dz < lamp.radius * lamp.radius;
			}
			if (!reaches) continue;
			put(38 + used, lamp.position.x, lamp.position.y, lamp.position.z, std::max(lamp.radius, 0.01f));
			put(46 + used, lamp.color.x, lamp.color.y, lamp.color.z, lamp.cosOuter);
			put(54 + used, lamp.direction.x, lamp.direction.y, lamp.direction.z, lamp.cosInner);
			used++;
		}
		// (and the fires' own light: smoke near a fire glows with it)
		{
			std::vector<FireLight> fires;
			FireLights(RendererSeconds(), fires);
			for (const FireLight &f : fires)
			{
				if (used >= 8) break;
				// (nearer than it lights the scene: a fire lights the smoke round it, not a grenade's across the yard)
				put(38 + used, f.position.x, f.position.y, f.position.z, f.radius * 0.5f);
				put(46 + used, f.radiance.x / (f32)PI, f.radiance.y / (f32)PI, f.radiance.z / (f32)PI, -1.f);
				put(54 + used, 0.f, -1.f, 0.f, -1.f);
				used++;
			}
		}
		const Vec3 &sun = VolumetricSmoke::GetLightDirection(), &sunColor = VolumetricSmoke::GetLightColor(), &amb = VolumetricSmoke::GetAmbient(), &wind = VolumetricSmoke::GetWind();
		put(2, sun.x, sun.y, sun.z, (f32)used);
		put(3, sunColor.x, sunColor.y, sunColor.z, 0.f);
		put(4, amb.x, amb.y, amb.z, 0.f);
		put(5, wind.x, wind.y, wind.z, 0.f);
		device->Upload(smokeData, (uint64)slot * kSmokeDataSlot, b.data(), kSmokeDataBytes);
		if (!smokeGroup && device->PipelineReady(smokePipeline))
		{
			gfx::Device::BindGroupEntry e[7];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = prepassDepth;
			e[2].binding = 2; e[2].buffer = Fluids().RenderPool(); e[2].size = Fluids().RenderPoolBytes();
			e[3].binding = 3; e[3].sampler = linearClamp;
			e[4].binding = 4; e[4].buffer = smokeData; e[4].size = kSmokeDataBytes;
			e[5].binding = 5; e[5].texture = Sky().skySH;
			e[6].binding = 6; e[6].texture = hdr;
			smokeGroup = device->CreateBindGroup(smokePipeline, e, 7);
		}
	}

	void SceneRenderer::RecordSmoke(gfx::CommandList* cl, const uint32 frameOffset, const uint32 slot)
	{
		if (!smokeGroup) return;
		const uint32 w = std::max(1u, targetWidth / 2), h = std::max(1u, targetHeight / 2);
		graph.Use(cl, { { smokeTex, gfx::Access::ColorTarget }, { smokeReflectTex, gfx::Access::ColorTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 2; pass.colors[0].texture = smokeTex; pass.colors[0].load = gfx::Load::DontCare;
		pass.colors[1].texture = smokeReflectTex; pass.colors[1].load = gfx::Load::DontCare;
		pass.width = w; pass.height = h; pass.debugName = "Smoke";
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)w, (f32)h);
		cl->SetPipeline(smokePipeline);
		const uint32 offsets[2] = { frameOffset, slot * kSmokeDataSlot };
		cl->SetBindGroup(smokeGroup, offsets, 2);
		cl->Draw(3, 1, 0, 0);
		cl->EndPass();
		graph.Use(cl, { { smokeTex, gfx::Access::ShaderRead }, { smokeReflectTex, gfx::Access::ShaderRead } });
	}

	SceneRenderer::AssetEffectGpu* SceneRenderer::AssetEffectFor(const AssetEffect &effect)
	{
		uint64 hash = 14695981039346656037ull;
		for (unsigned char c : effect.source) { hash ^= c; hash *= 1099511628211ull; }
		std::map<uint64, AssetEffectGpu>::iterator found = assetEffectGpus.find(hash);
		if (found != assetEffectGpus.end()) return found->second.failed ? nullptr : &found->second;
		AssetEffectGpu &g = assetEffectGpus[hash];
		// Its header: inputs in order (uTex0, uTex1, ...: LastRTT the picture, Depth the depth) and parameters (16 at most)
		std::vector<std::string> inputs;
		std::string defines;
		std::istringstream lines(effect.source);
		std::string line;
		while (std::getline(lines, line))
		{
			std::istringstream w(line);
			std::string tag, kind, type, name, value;
			w >> tag >> kind;
			if (tag != "//!") continue;
			if (kind == "input") { w >> name; inputs.push_back(name); }
			else if (kind == "param" && g.paramNames.size() < 16)
			{
				w >> type >> name >> value;
				Vec4 d(0.f, 0.f, 0.f, 0.f);
				f32 parts[4] = { 0.f, 0.f, 0.f, 0.f }; int n = 0;
				std::istringstream v(value); std::string part;
				while (n < 4 && std::getline(v, part, ',')) parts[n++] = (f32)atof(part.c_str());
				d = Vec4(parts[0], parts[1], parts[2], parts[3]);
				const int i = (int)g.paramNames.size();
				const std::string swizzle = type == "float" || type == "int" ? ".x" : type == "vec2" ? ".xy" : type == "vec3" ? ".xyz" : "";
				defines += "#define " + name + " (pyrosParams.p[" + std::to_string(i) + "]" + swizzle + ")\n";
				g.paramNames.push_back(name); g.paramDefaults.push_back(d);
			}
		}
		// The old renderer's world round it: texture_2D(uTexN, uv) its inputs, read as GL had them (uv's y up), vTexcoord,
		// FragColor; the depth as GL's (0 near .. 1 far between the effect's uNear and uFar, where it says them, else the
		// view's near and 1500 m; 1 where nothing was drawn) from the renderer's reversed, infinite one
		std::set<std::string> done;
		std::string text = "#version 450\n" + Resolve("common.glsl", done);
		text += "layout(set = 1, binding = 1) uniform texture2D pyrosPicture;\n"
			"layout(set = 1, binding = 2) uniform texture2D pyrosDepth;\n"
			"layout(set = 1, binding = 3) uniform sampler pyrosLinear;\n"
			"layout(set = 0, binding = 0, std140) uniform DrawData { vec4 p[16]; } pyrosParams;\n"
			"layout(location = 0) in vec2 vUV;\n"
			"layout(location = 0) out vec4 pyrosOut;\n";
		text += defines;
		const bool hasNear = std::find(g.paramNames.begin(), g.paramNames.end(), "uNear") != g.paramNames.end();
		const bool hasFar = std::find(g.paramNames.begin(), g.paramNames.end(), "uFar") != g.paramNames.end();
		text += std::string("float pyrosNear() { return ") + (hasNear ? "uNear" : "uFrame.projection.z") + "; }\n";
		text += std::string("float pyrosFar() { return ") + (hasFar ? "uFar" : "1500.0") + "; }\n";
		text += "vec4 pyrosReadPicture(vec2 uv) { return textureLod(sampler2D(pyrosPicture, pyrosLinear), vec2(uv.x, 1.0 - uv.y), 0.0); }\n"
			"vec4 pyrosReadDepth(vec2 uv)\n"
			"{\n"
			"\tivec2 size = textureSize(sampler2D(pyrosDepth, pyrosLinear), 0);\n"
			"\tfloat d = texelFetch(sampler2D(pyrosDepth, pyrosLinear), clamp(ivec2(vec2(uv.x, 1.0 - uv.y) * vec2(size)), ivec2(0), size - 1), 0).r;\n"
			"\tif (d <= 0.0) return vec4(1.0);\n"
			"\tfloat z = DepthDistance(d), n = pyrosNear(), f = pyrosFar();\n"
			"\treturn vec4(clamp(f / (f - n) * (1.0 - n / max(z, n)), 0.0, 1.0));\n"
			"}\n";
		for (size_t k = 0; k < inputs.size() && k < 4; k++)
			text += "vec4 pyrosTex_uTex" + std::to_string(k) + "(vec2 uv) { return " + (inputs[k] == "Depth" ? "pyrosReadDepth" : "pyrosReadPicture") + "(uv); }\n";
		text += "#define texture_2D(t, uv) pyrosTex_##t(uv)\n"
			"#define vTexcoord vec2(vUV.x, 1.0 - vUV.y)\n"
			"#define FragColor pyrosOut\n";
		text += "#line 1\n" + effect.source;
		std::vector<uint32> spirv; std::string wgsl, error;
		if (!SurfaceProgram(text, gfx::Stage::Fragment, spirv, wgsl, error))
		{
			fprintf(stderr, "Renderer: the post effect %s did not compile:\n%s\n", effect.name.c_str(), error.c_str());
			g.failed = true;
			return nullptr;
		}
		gfx::ShaderDesc sd; sd.stage = gfx::Stage::Fragment; sd.spirv = spirv.data(); sd.spirvWords = spirv.size(); sd.debugName = "post effect (asset)";
		if (!wgsl.empty()) sd.wgsl = wgsl.c_str();
		g.shader = device->CreateShader(sd);
		if (!g.shader) { g.failed = true; return nullptr; }
		gfx::GraphicsPipelineDesc p;
		p.vertex = fullscreenVS; p.fragment = g.shader; p.cull = gfx::Cull::None; p.depthTest = p.depthWrite = false;
		p.material = { { 0, gfx::BindingKind::Uniform, false, true, false, true }, { 1, gfx::BindingKind::Texture2D, false, true },
			{ 2, gfx::BindingKind::DepthTexture, false, true }, { 3, gfx::BindingKind::Sampler, false, true } };
		p.drawDataBytes = 256; p.colorCount = 1; p.colorFormats[0] = kHdrFormat; p.debugName = "Renderer.PostEffect (asset)";
		g.pipeline = device->CreatePipeline(p);
		return &g;
	}

	void SceneRenderer::RecordMirrorPlane(gfx::CommandList* cl, const uint32 frameOffset)
	{
		const uint32 w = std::max(1u, targetWidth), h = std::max(1u, targetHeight);
		if (!ssprGroup)
		{
			gfx::Device::BindGroupEntry e[4];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = prepassDepth;
			e[2].binding = 2; e[2].texture = hdrPrevious;
			e[3].binding = 3; e[3].sampler = linearClamp;
			ssprGroup = device->CreateBindGroup(ssprPipeline, e, 4);
		}
		graph.Use(cl, { { mirrorTex, gfx::Access::ColorTarget }, { mirrorDepth, gfx::Access::DepthTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 1; pass.colors[0].texture = mirrorTex; pass.colors[0].load = gfx::Load::Clear;
		pass.colors[0].clear[0] = pass.colors[0].clear[1] = pass.colors[0].clear[2] = pass.colors[0].clear[3] = 0.f;
		pass.depth.texture = mirrorDepth; pass.depth.clear = 1.f; pass.depth.store = gfx::StoreOp::DontCare;
		pass.width = w; pass.height = h; pass.debugName = "MirrorPlane";
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)w, (f32)h);
		cl->SetPipeline(ssprPipeline);
		cl->SetBindGroup(ssprGroup, &frameOffset, 1);
		cl->Draw(w * h, 1, 0, 0);     // (a point a pixel of the scene)
		cl->EndPass();
		graph.Use(cl, { { mirrorTex, gfx::Access::ShaderRead } });
	}

	void SceneRenderer::RecordInstanceCull(gfx::CommandList* cl, const uint32 slot, const bool byDepth)
	{
		bool any = false;
		for (const DrawItem &it : items) if (it.cullArgs) { any = true; break; }
		if (!any) return;
		cl->SetPipeline(instanceCullPipeline);
		// (all the arguments reset, one wait, all the sets tested, one wait: each its own two waits, the GPU ran one small
		// dispatch at a time - some sixty sets a frame, a wide GPU idle between them: 0.4 ms of a 5 ms frame, 0.02 of it work)
		std::vector<gfx::Barrier> between, after;
		std::vector<const DrawItem*> sets; std::unordered_set<uint32> seen;
		for (const DrawItem &it : items) if (it.cullArgs && seen.insert(it.cullArgs.id).second) sets.push_back(&it);     // (the same set twice: tested once)
		for (int stage = 0; stage < 2; stage++)
		{
			for (const DrawItem* sp : sets)
			{
				const DrawItem &it = *sp;
				const InstanceCull &ic = instanceCulls[it.cullKey];
				cl->SetBindGroup(ic.group[slot], nullptr, 0);
				f32 dd[56] = {};
				memcpy(dd, it.model.m, 64);
				for (int k = 0; k < 6; k++) { dd[16 + k * 4] = cullPlanes[k].x; dd[17 + k * 4] = cullPlanes[k].y; dd[18 + k * 4] = cullPlanes[k].z; dd[19 + k * 4] = cullPlanes[k].w; }
				dd[40] = it.gpu->center.x; dd[41] = it.gpu->center.y; dd[42] = it.gpu->center.z; dd[43] = it.gpu->radius;
				// (an impostor's quad is a unit square: its sphere is the baked thing's - its radius about its centre's height)
				if (it.impostor && it.material) { const Vec4 &imp = it.impostorData; dd[40] = 0.f; dd[41] = imp.z; dd[42] = 0.f; dd[43] = imp.y; }
				dd[44] = cullEye.x; dd[45] = cullEye.y; dd[46] = cullEye.z; dd[47] = it.cullFade;
				dd[48] = (f32)it.instanceCount; dd[49] = 1.f; dd[50] = (f32)(it.sided ? it.gpu->sidedCount : it.gpu->indexCount);
				dd[51] = 2.f * smallestDrawn;     // (thousands of them - blades, leaves: gone at twice the size an object of its own is)
				dd[52] = it.instanceLod.x; dd[53] = it.instanceLod.y; dd[54] = it.instanceLod.z; dd[55] = it.instanceLod.w;     // (its level's distances)
				if (stage == 0)
				{
					// (its arguments reset - the index count, nothing counted)
					cl->DrawData(dd, sizeof(dd));
					cl->Dispatch(1, 1, 1);
					gfx::Barrier reset; reset.buffer = it.cullArgs; reset.from = gfx::Access::ShaderWrite; reset.to = gfx::Access::ShaderWrite;
					between.push_back(reset);
					continue;
				}
				dd[49] = 0.f;
				if (byDepth)
				{
					uint32 grown; memcpy(&grown, &it.shape[0], 4);
					dd[49] = -std::max(1.f, std::max(HalfToFloat((uint16)(grown & 0xFFFF)), HalfToFloat((uint16)(grown >> 16))));
					dd[55] += 2.f;
				}
				cl->DrawData(dd, sizeof(dd));
				cl->Dispatch((it.instanceCount + 63) / 64, 1, 1);
				gfx::Barrier v, a;
				v.buffer = it.cullVisible; v.from = gfx::Access::ShaderWrite; v.to = gfx::Access::VertexIndex;
				a.buffer = it.cullArgs; a.from = gfx::Access::ShaderWrite; a.to = gfx::Access::Indirect;
				after.push_back(v); after.push_back(a);
			}
			std::vector<gfx::Barrier> &b = stage == 0 ? between : after;
			if (!b.empty()) cl->Barriers(b.data(), (uint32_t)b.size());
		}
	}

	void SceneRenderer::RecordFXAA(gfx::CommandList* cl, const uint32 frameOffset)
	{
		if (!fxaaGroup)
		{
			gfx::Device::BindGroupEntry e[3];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = hdr;
			e[2].binding = 2; e[2].sampler = linearClamp;
			fxaaGroup = device->CreateBindGroup(fxaaPipeline, e, 3);
		}
		graph.Use(cl, { { taaTex[0], gfx::Access::ColorTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 1; pass.colors[0].texture = taaTex[0]; pass.colors[0].load = gfx::Load::DontCare;
		pass.width = outputWidth; pass.height = outputHeight; pass.debugName = "FXAA";
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)outputWidth, (f32)outputHeight);
		cl->SetPipeline(fxaaPipeline);
		cl->SetBindGroup(fxaaGroup, &frameOffset, 1);
		cl->Draw(3, 1, 0, 0);
		cl->EndPass();
		// (the result back where the rest reads the picture from, as the temporal resolve's)
		graph.Use(cl, { { taaTex[0], gfx::Access::CopySrc }, { picture, gfx::Access::CopyDst } });
		cl->CopyTexture(taaTex[0], picture);
		graph.Use(cl, { { taaTex[0], gfx::Access::ShaderRead }, { picture, gfx::Access::ShaderRead } });
	}

	void SceneRenderer::RecordBeams(gfx::CommandList* cl, const uint32 frameOffset, const uint32 slot)
	{
		if (!beamsGroup)
		{
			gfx::Device::BindGroupEntry e[8];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].buffer = lightData; e[1].size = kLightDataSlot;
			e[2].binding = 7; e[2].buffer = shadowData; e[2].size = sizeof(ShadowData);
			e[3].binding = 8; e[3].texture = shadowAtlas;
			e[4].binding = 9; e[4].sampler = shadowCompare;
			e[5].binding = 15; e[5].texture = Sky().cloudShadowTex;
			e[6].binding = 20; e[6].texture = prepassDepth;
			e[7].binding = 21; e[7].sampler = pointClamp;
			beamsGroup = device->CreateBindGroup(beamsPipeline, e, 8);
		}
		const uint32 w = std::max(1u, targetWidth / 2), h = std::max(1u, targetHeight / 2);
		graph.Use(cl, { { beamsTex, gfx::Access::ColorTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 1; pass.colors[0].texture = beamsTex; pass.colors[0].load = gfx::Load::DontCare;
		pass.width = w; pass.height = h; pass.debugName = "Beams";
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)w, (f32)h);
		cl->SetPipeline(beamsPipeline);
		const uint32 offsets[3] = { frameOffset, slot * kLightDataSlot, slot * kShadowDataSlot };
		cl->SetBindGroup(beamsGroup, offsets, 3);
		// (the lamps, their steps - the most any asked for, 24 if none did - and how far a ray goes)
		f32 dd[32] = {};
		dd[0] = (f32)beamLamps.size(); dd[1] = (f32)std::min(std::max(beamSteps ? beamSteps : 24u, 8u), 64u); dd[2] = 80.f;
		for (size_t k = 0; k < beamLamps.size() && k < 16; k++) dd[4 + k] = (f32)beamLamps[k];
		// (the fog's: beams.frag's fog0, fog1, fogTint)
		const VolumetricFog &f = fogNow;
		dd[20] = f.density; dd[21] = f.anisotropy; dd[22] = f.falloff; dd[23] = f.baseHeight;
		dd[24] = f.maxDistance; dd[25] = std::min(std::max(f.steps, 8.f), 128.f); dd[26] = f.scattering; dd[27] = f.ambient;
		dd[28] = f.tint.x; dd[29] = f.tint.y; dd[30] = f.tint.z;
		cl->DrawData(dd, sizeof(dd));
		cl->Draw(3, 1, 0, 0);
		cl->EndPass();
		graph.Use(cl, { { beamsTex, gfx::Access::ShaderRead } });
	}

	void SceneRenderer::RecordBeamsComposite(gfx::CommandList* cl, const uint32 frameOffset)
	{
		if (!beamsCompositeGroup)
		{
			gfx::Device::BindGroupEntry e[4];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = beamsTex;
			e[2].binding = 2; e[2].texture = prepassDepth;
			e[3].binding = 3; e[3].sampler = linearClamp;
			beamsCompositeGroup = device->CreateBindGroup(beamsCompositePipeline, e, 4);
		}
		graph.Use(cl, { { hdr, gfx::Access::ColorTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 1; pass.colors[0].texture = hdr; pass.colors[0].load = gfx::Load::Keep;
		pass.width = targetWidth; pass.height = targetHeight; pass.debugName = "BeamsComposite";
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)targetWidth, (f32)targetHeight);
		cl->SetPipeline(beamsCompositePipeline);
		cl->SetBindGroup(beamsCompositeGroup, &frameOffset, 1);
		cl->Draw(3, 1, 0, 0);
		cl->EndPass();
		graph.Use(cl, { { hdr, gfx::Access::ShaderRead } });
	}

	void SceneRenderer::RecordSmokeComposite(gfx::CommandList* cl, const uint32 frameOffset)
	{
		if (!smokeCompositeGroup)
		{
			gfx::Device::BindGroupEntry e[5];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = smokeTex;
			e[2].binding = 2; e[2].texture = prepassDepth;
			e[3].binding = 3; e[3].sampler = linearClamp;
			e[4].binding = 4; e[4].texture = smokeReflectTex;
			smokeCompositeGroup = device->CreateBindGroup(smokeCompositePipeline, e, 5);
		}
		graph.Use(cl, { { hdr, gfx::Access::ColorTarget } });
		gfx::PassDesc pass;
		pass.colorCount = 1; pass.colors[0].texture = hdr; pass.colors[0].load = gfx::Load::Keep;
		pass.width = targetWidth; pass.height = targetHeight; pass.debugName = "SmokeComposite";
		cl->BeginPass(pass);
		cl->SetViewport(0.f, 0.f, (f32)targetWidth, (f32)targetHeight);
		cl->SetPipeline(smokeCompositePipeline);
		cl->SetBindGroup(smokeCompositeGroup, &frameOffset, 1);
		const Vec3 &fc = screenFlashColorNow;     // (as the frame was prepared)
		const f32 dd[8] = { fc.x, fc.y, fc.z, screenFlashNow, smokeOn ? 1.f : 0.f, 0.f, 0.f, 0.f };
		cl->DrawData(dd, sizeof(dd));
		cl->Draw(3, 1, 0, 0);
		cl->EndPass();
		graph.Use(cl, { { hdr, gfx::Access::ShaderRead } });
	}

	void SceneRenderer::ForgetGpuParticles(GpuParticles &g)
	{
		if (g.group) device->Destroy(g.group);
		if (g.state) device->Destroy(g.state);
		if (g.stream) device->Destroy(g.stream);
		g = GpuParticles();
	}

	// The particles, made ready while the frame is prepared: the GPU-simulated systems' rings and steps, every system's
	// data uploaded into this frame's share of the ring (the full-size ones first, then the half-size), its group, its
	// colours and sizes - RecordParticleSim and RecordParticles record from these alone
	void SceneRenderer::PrepareParticles()
	{
		particleSteps.clear(); particleDraws.clear();
		if (particleSystems.empty()) return;
		// (the GPU-simulated: their rings made - again where they grew or shrank - and this frame's step)
		if (device->PipelineReady(particleSimPipeline))
		{
			for (const std::pair<f32, ParticleSystem*> &e : particleSystems)
			{
				ParticleSystem* ps = e.second;
				if (!ps->SimulatedOnGPU()) continue;
				const ParticleSystem::GpuStep &st = ps->GetGpuStep();
				if (st.capacity == 0) continue;
				GpuParticles &g = gpuParticles[ps];
				g.seen = frameNumber;
				bool fresh = false;
				if (g.capacity != st.capacity || !g.state)
				{
					ForgetGpuParticles(g);
					gfx::BufferDesc b; b.usage = gfx::BufStorage; b.memory = gfx::Memory::GpuOnly;
					b.size = (uint64)st.capacity * 48; b.debugName = "Renderer.ParticleState"; g.state = device->CreateBuffer(b);
					b.usage = gfx::BufStorage | gfx::BufVertex; b.size = (uint64)st.capacity * 32; b.debugName = "Renderer.ParticleStream"; g.stream = device->CreateBuffer(b);
					gfx::Device::BindGroupEntry en[2];
					en[0].binding = 1; en[0].buffer = g.state; en[0].size = (uint64)st.capacity * 48;
					en[1].binding = 2; en[1].buffer = g.stream; en[1].size = (uint64)st.capacity * 32;
					g.group = device->CreateBindGroup(particleSimPipeline, en, 2);
					g.capacity = st.capacity;
					fresh = true;
				}
				if (g.step == st.id && !fresh) continue;     // (stepped already: another view of the same frame)
				g.step = st.id;
				const ParticleSystemDesc &d = ps->GetDesc();
				const Vec3 axis = d.direction.magnitude() > 1e-6f ? d.direction.normalize() : Vec3(0.f, 1.f, 0.f);
				ParticleSimStep s;
				const f32 dd[28] = {
					st.origin.x, st.origin.y, st.origin.z, st.time,
					axis.x, axis.y, axis.z, cosf(d.spreadAngle),
					d.minSpeed, d.maxSpeed, d.minLifetime, d.maxLifetime,
					d.gravity.x, d.gravity.y, d.gravity.z, d.damping,
					(f32)st.start, (f32)st.count, (f32)st.capacity, (st.reset || fresh) ? 1.f : 0.f,
					st.dt, d.minRotationSpeed, d.maxRotationSpeed, 0.f,
					d.turbulence, 1.f / std::max(d.turbulenceScale, 1e-3f), d.collideFloor ? d.floorHeight : -1e30f, d.bounce };
				memcpy(s.dd, dd, sizeof(dd));
				s.g = &g; s.fresh = fresh; s.capacity = st.capacity;
				particleSteps.push_back(s);
			}
			// (the rings of systems no longer drawn: let go a few frames on)
			for (std::unordered_map<ParticleSystem*, GpuParticles>::iterator i = gpuParticles.begin(); i != gpuParticles.end();)
				if (i->second.seen + 8 < frameNumber) { ForgetGpuParticles(i->second); i = gpuParticles.erase(i); }
				else ++i;
		}
		// (the ring grown to hold the frame's particles - every frame slot's share at once; the old one is freed when the
		// frames still reading it are done)
		uint64 needed = 0;
		for (const std::pair<f32, ParticleSystem*> &e : particleSystems) if (!e.second->SimulatedOnGPU()) needed += (uint64)e.second->GetLiveParticleCount() * 32;
		if (needed > particleRingBytes)
		{
			while (particleRingBytes < needed) particleRingBytes *= 2;
			device->Destroy(particleRing);
			gfx::BufferDesc b; b.size = particleRingBytes * kFramesInFlight; b.usage = gfx::BufVertex; b.memory = gfx::Memory::Upload; b.debugName = "Renderer.Particles";
			particleRing = device->CreateBuffer(b);
		}
		const uint64 slotStart = (uint64)particleSlot * particleRingBytes;
		uint64 used = 0;
		for (int pass = 0; pass < 2; pass++)     // (the full-size ones, then the half-size)
			for (const std::pair<f32, ParticleSystem*> &e : particleSystems)
			{
				ParticleSystem* ps = e.second;
				const bool half = ParticleWantsHalf(ps);
				if (half != (pass == 1)) continue;
				const ParticleSystemDesc &d = ps->GetDesc();
				// (on the GPU: its own stream, as the compute pass leaves it - every slot of its ring, the dead with no size)
				const std::unordered_map<ParticleSystem*, GpuParticles>::const_iterator onGpu = ps->SimulatedOnGPU() ? gpuParticles.find(ps) : gpuParticles.end();
				if (ps->SimulatedOnGPU() && (onGpu == gpuParticles.end() || !onGpu->second.stream)) continue;
				ParticleDraw pd;
				pd.half = half;
				pd.n = onGpu != gpuParticles.end() ? onGpu->second.capacity : ps->GetLiveParticleCount();
				const uint64 bytes = onGpu != gpuParticles.end() ? 0 : (uint64)pd.n * 32;
				if (bytes && used + bytes <= particleRingBytes) device->Upload(particleRing, slotStart + used, ps->GetParticleData(), bytes);
				else if (bytes) continue;
				if (onGpu != gpuParticles.end()) pd.stream = onGpu->second.stream;
				else { pd.stream = particleRing; pd.ringAt = slotStart + used; }
				used += bytes;
				// (its picture made on a thread, the puffs not drawn till then: a first puff of smoke held the frame 15 ms)
				textureDeferred = false;
				const gfx::Texture tex = TextureFor(d.texture.get(), true, white, true);
				if (textureDeferred) continue;
				gfx::BindGroup &g = particleGroups[tex.id];
				if (!g && device->PipelineReady(particleAlphaPipeline))
				{
					gfx::Device::BindGroupEntry en[6];
					en[0].binding = 0; en[0].buffer = frameData; en[0].size = sizeof(FrameData);
					en[1].binding = 1; en[1].texture = tex;
					en[2].binding = 2; en[2].sampler = linearClamp;
					en[3].binding = 3; en[3].texture = prepassDepth;
					en[4].binding = 4; en[4].texture = Sky().skySH;
					en[5].binding = 5; en[5].buffer = lightData; en[5].size = kLightDataSlot;
					g = device->CreateBindGroup(particleAlphaPipeline, en, 6);
				}
				if (!g) continue;
				pd.group = g;
				pd.additive = d.blendMode == ParticleBlendMode::Additive;
				const Vec4 c0 = SrgbToLinear(d.startColor), c1 = SrgbToLinear(d.endColor);
				// (sheet: the texture a grid of frames - columns, rows, how many; w 1 each particle runs through them over its
				// life from a frame of its own, 0 it keeps its own one)
				const f32 dd[24] = { c0.x, c0.y, c0.z, c0.w, c1.x, c1.y, c1.z, c1.w,
					d.startSize, d.endSize, d.sizeRandomJitter, (f32)d.sizeEase,
					(f32)d.colorEase, d.fadeInFraction, d.fadeOutFraction, d.softness,
					ps->IsLit() ? 1.f + ps->GetLocalLightGain() : 0.f, ps->GetForwardScatter(), pd.additive ? 1.f : 0.f, d.stretch,     // (light.x: lit, 1 + its share of the lamps)
					(f32)std::max(1u, d.sheetColumns), (f32)std::max(1u, d.sheetRows), (f32)(d.sheetFrames ? d.sheetFrames : std::max(1u, d.sheetColumns) * std::max(1u, d.sheetRows)), d.sheetAnimate ? 1.f : 0.f };
				memcpy(pd.dd, dd, sizeof(dd));
				particleDraws.push_back(pd);
			}
	}

	void SceneRenderer::RecordParticleSim(gfx::CommandList* cl)
	{
		if (!device->PipelineReady(particleSimPipeline)) return;
		for (const ParticleSimStep &s : particleSteps)
		{
			gfx::Barrier before; before.buffer = s.g->stream; before.from = s.fresh ? gfx::Access::Undefined : gfx::Access::VertexIndex; before.to = gfx::Access::ShaderWrite;
			cl->Barriers(&before, 1);
			cl->SetPipeline(particleSimPipeline);
			cl->SetBindGroup(s.g->group, nullptr, 0);
			cl->DrawData(s.dd, sizeof(s.dd));
			cl->Dispatch((s.capacity + 63) / 64, 1, 1);
			gfx::Barrier after; after.buffer = s.g->stream; after.from = gfx::Access::ShaderWrite; after.to = gfx::Access::VertexIndex;
			cl->Barriers(&after, 1);
		}
	}

	void SceneRenderer::RecordParticles(gfx::CommandList* cl, const uint32 frameOffset, const bool half)
	{
		const gfx::Pipeline alphaPipe = half ? particleHalfAlphaPipeline : particleAlphaPipeline, addPipe = half ? particleHalfAddPipeline : particleAddPipeline;
		if (particleDraws.empty() || !device->PipelineReady(alphaPipe) || !device->PipelineReady(addPipe)) return;
		gfx::Pipeline bound;
		for (const ParticleDraw &pd : particleDraws)
		{
			if (pd.half != half) continue;
			const gfx::Pipeline pipe = pd.additive ? addPipe : alphaPipe;
			if (!(pipe == bound)) { cl->SetPipeline(pipe); bound = pipe; }
			const uint32 offsets[2] = { frameOffset, particleLightOffset };
			cl->SetBindGroup(pd.group, offsets, 2);
			cl->DrawData(pd.dd, sizeof(pd.dd));
			cl->SetVertexBuffer(0, pd.stream, pd.ringAt);
			cl->Draw(6, pd.n, 0, 0);
		}
	}

	namespace
	{
		// A compiled text's name in a surface cache: by the whole text it is compiled from (the engine's surface.frag/.vert
		// changed is another key) and its stage
		std::string SurfaceCacheName(const std::string &text, const gfx::Stage stage)
		{
			uint64 key = 14695981039346656037ull;
			for (unsigned char c : text) { key ^= c; key *= 1099511628211ull; }
			char name[48]; snprintf(name, sizeof(name), "/%016llx.%s", (unsigned long long)key, stage == gfx::Stage::Vertex ? "vert" : "frag");
			return name;
		}
	}

	bool SceneRenderer::WriteSurfaceCache(const std::string &source, const std::string &directory, std::string &error)
	{
#if defined(PYROS_RENDERER_GLSLANG) && defined(PYROS_GFX_SPIRV_TO_WGSL)
		std::vector<std::pair<std::string, bool> > params; std::vector<std::string> textures;
		std::string fragment, vertex[3];
		SurfaceTexts(source, params, textures, fragment, vertex);
		const std::pair<const std::string*, gfx::Stage> texts[4] = { { &fragment, gfx::Stage::Fragment },
			{ &vertex[0], gfx::Stage::Vertex }, { &vertex[1], gfx::Stage::Vertex }, { &vertex[2], gfx::Stage::Vertex } };
		for (const std::pair<const std::string*, gfx::Stage> &t : texts)
		{
			if (t.first->empty()) continue;
			std::vector<uint32> spirv; std::string wgsl, e;
			if (!GlslToSpirv(*t.first, t.second, spirv, e)) { error = e; return false; }
			if (!gfx::SpirvToWgsl(spirv.data(), spirv.size(), wgsl, e)) { error = "its WGSL: " + e; return false; }
			const std::string base = directory + SurfaceCacheName(*t.first, t.second);
			FILE* f = fopen((base + ".spv").c_str(), "wb");
			if (!f) { error = "could not write " + base + ".spv"; return false; }
			fwrite(spirv.data(), 4, spirv.size(), f); fclose(f);
			f = fopen((base + ".wgsl").c_str(), "wb");
			if (!f) { error = "could not write " + base + ".wgsl"; return false; }
			fwrite(wgsl.data(), 1, wgsl.size(), f); fclose(f);
		}
		return true;
#else
		(void)source; (void)directory;
		error = "this build makes no WGSL (it has no WebGPU) - a build with it writes a web game's surfaces";
		return false;
#endif
	}

	bool SceneRenderer::SurfaceProgram(const std::string &text, const gfx::Stage stage, std::vector<uint32> &spirv, std::string &wgsl, std::string &error)
	{
		if (surfaceCache.empty() && getenv("PYROS_RENDERER_SURFACE_CACHE")) surfaceCache = getenv("PYROS_RENDERER_SURFACE_CACHE");
		const std::string base = surfaceCache.empty() ? std::string() : surfaceCache + SurfaceCacheName(text, stage);
		std::vector<char> bytes;
		auto readFile = [&](const std::string &path) -> bool {
			FILE* f = path.empty() ? nullptr : fopen(path.c_str(), "rb");
			if (!f) return false;
			fseek(f, 0, SEEK_END); const long n = ftell(f); fseek(f, 0, SEEK_SET);
			bytes.resize(n > 0 ? (size_t)n : 0);
			const bool ok = n > 0 && fread(bytes.data(), 1, bytes.size(), f) == bytes.size();
			fclose(f);
			return ok;
		};
#if defined(PYROS_RENDERER_WGSL)
		// (a browser build: the WGSL a native run wrote beside the SPIR-V)
		if (readFile(base + ".wgsl")) { wgsl.assign(bytes.begin(), bytes.end()); return true; }
		error = "not in the surface cache (" + (base.empty() ? std::string("none set") : base + ".wgsl") + "): a native run with PYROS_RENDERER_SURFACE_CACHE writes it";
		return false;
#else
		if (readFile(base + ".spv") && bytes.size() % 4 == 0)
		{
			spirv.resize(bytes.size() / 4); memcpy(spirv.data(), bytes.data(), bytes.size());
			return true;
		}
#if defined(PYROS_RENDERER_GLSLANG)
		if (!GlslToSpirv(text, stage, spirv, error)) return false;
		if (!base.empty())
		{
			if (FILE* f = fopen((base + ".spv").c_str(), "wb")) { fwrite(spirv.data(), 4, spirv.size(), f); fclose(f); }
#if defined(PYROS_GFX_SPIRV_TO_WGSL)
			// (and its WGSL, for a browser build of the same game)
			std::string w, werr;
			if (gfx::SpirvToWgsl(spirv.data(), spirv.size(), w, werr)) { if (FILE* f = fopen((base + ".wgsl").c_str(), "wb")) { fwrite(w.data(), 1, w.size(), f); fclose(f); } }
			else fprintf(stderr, "Renderer: a surface's WGSL could not be made: %s\n", werr.c_str());
#endif
		}
		return true;
#else
		error = "not in the surface cache (" + (base.empty() ? std::string("none set") : base + ".spv") + "), and this build compiles no GLSL";
		return false;
#endif
#endif
	}

	void SceneRenderer::SurfaceTexts(const std::string &source, std::vector<std::pair<std::string, bool> > &params, std::vector<std::string> &textures,
		std::string &fragment, std::string vertex[3])
	{
		// Its parameters and textures, from its //@ lines
		params.clear(); textures.clear();
		std::istringstream lines(source);
		std::string line;
		while (std::getline(lines, line))
		{
			std::istringstream w(line);
			std::string tag, name, type;
			w >> tag >> name >> type;
			if (tag == "//@param") params.push_back(std::make_pair(name, type == "vec4"));
			else if (tag == "//@texture") textures.push_back(name);
		}
		// surface.frag with CUSTOM_SURFACE, the parameters' block and the textures declared, and the surface in
		std::ostringstream decl;
		decl << "layout(set = 1, binding = 20, std140) uniform MaterialParams { vec4 v[" << std::max<size_t>(1, params.size()) << "]; } uParams;\n";
		for (size_t i = 0; i < params.size(); i++) decl << "#define p_" << params[i].first << " (uParams.v[" << i << "]" << (params[i].second ? "" : ".x") << ")\n";
		for (size_t i = 0; i < textures.size(); i++)
			decl << "layout(set = 1, binding = " << (28 + i) << ") uniform texture2D p3d_texture" << i << ";\n#define " << textures[i] << " sampler2D(p3d_texture" << i << ", p3d_materialSampler)\n";
		// (both stages name the material's sampler the same: the fragment stage's is binding 6, the vertex stage declares it)
		const std::string vertexDecl = "layout(set = 1, binding = 6) uniform sampler p3d_materialSampler;\n" + decl.str();
		const std::string fragmentDecl = "#define p3d_materialSampler uMaterialSampler\n" + decl.str();
		std::set<std::string> done;
		fragment = Resolve("surface.frag", done);
		const size_t v = fragment.find('\n');
		fragment.insert(v + 1, "#define CUSTOM_SURFACE\n");
		const size_t d = fragment.find("//P3D_SURFACE_DECLARATIONS");
		if (d != std::string::npos) fragment.replace(d, strlen("//P3D_SURFACE_DECLARATIONS"), fragmentDecl);
		const size_t sfc = fragment.find("//P3D_SURFACE\n");
		if (sfc != std::string::npos) fragment.replace(sfc, strlen("//P3D_SURFACE"), source);
		// Its own vertex stage, where it has one: surface.vert with CUSTOM_VERTEX - plain, instanced (1) and posed by bones (2)
		for (int variant = 0; variant < 3; variant++) vertex[variant].clear();
		if (source.find("void Vertex(") == std::string::npos) return;
		for (int variant = 0; variant < 3; variant++)
		{
			std::set<std::string> vdone;
			std::string &vt = vertex[variant];
			vt = Resolve("surface.vert", vdone);
			const size_t vl = vt.find('\n');
			vt.insert(vl + 1, std::string("#define CUSTOM_VERTEX\n") + (variant == 1 ? "#define INSTANCED\n" : variant == 2 ? "#define SKINNED\n" : ""));
			const size_t vd = vt.find("//P3D_SURFACE_DECLARATIONS");
			if (vd != std::string::npos) vt.replace(vd, strlen("//P3D_SURFACE_DECLARATIONS"), vertexDecl);
			const size_t vs = vt.find("//P3D_SURFACE\n");
			if (vs != std::string::npos) vt.replace(vs, strlen("//P3D_SURFACE"), source);
		}
	}

	bool SceneRenderer::CheckSurface(const std::string &source, std::string &error)
	{
#if defined(PYROS_RENDERER_WGSL) || !defined(PYROS_RENDERER_GLSLANG)
		// (a build without glslang - the browser's, or a native one built without it - compiles none: its surfaces
		// come from the cache, so there is nothing here to check them with)
		(void)source;
		error.clear();
		return true;
#else
		std::vector<std::pair<std::string, bool> > params; std::vector<std::string> textures;
		std::string fragment, vertex[3];
		SurfaceTexts(source, params, textures, fragment, vertex);
		std::vector<uint32> spirv;
		std::string e;
		if (!GlslToSpirv(fragment, gfx::Stage::Fragment, spirv, e)) { error = "[surface] " + e; return false; }
		if (!vertex[0].empty() && !GlslToSpirv(vertex[0], gfx::Stage::Vertex, spirv, e)) { error = "[vertex] " + e; return false; }
		error.clear();
		return true;
#endif
	}

	SceneRenderer::CustomSurface* SceneRenderer::SurfaceFor(CustomShaderMaterial* material, uint64 &hash)
	{
		SurfaceRef &ref = surfaceRefs[material];
		if (ref.revision == material->GetSurfaceRevision() && ref.materialId == material->GetInternalID()) { hash = ref.hash; return ref.surface; }
		PYROS_PROFILE_SCOPE("R.SurfaceFor");
		ref.revision = material->GetSurfaceRevision(); ref.surface = nullptr; ref.materialId = material->GetInternalID();
		const std::string &source = material->GetSurfaceSource();
		const bool mayDiscard = source.find("discard") != std::string::npos;
		hash = 14695981039346656037ull;
		for (unsigned char c : source) { hash ^= c; hash *= 1099511628211ull; }
		ref.hash = hash;
		std::map<uint64, CustomSurface>::iterator found = customSurfaces.find(hash);
		if (found != customSurfaces.end()) return ref.surface = found->second.failed ? nullptr : &found->second;
		CustomSurface &cs = customSurfaces[hash];
		cs.mayDiscard = mayDiscard;
		{
			const std::string &file = material->GetShaderFile();
			const std::string base = file.substr(file.find_last_of("/\\") == std::string::npos ? 0 : file.find_last_of("/\\") + 1);
			cs.name = "Renderer.CustomSurface " + base; cs.prepassName = cs.name + " (depth prepass)";
		}
		std::string text, vertexTexts[3];
		SurfaceTexts(source, cs.params, cs.textures, text, vertexTexts);
		std::vector<uint32> spirv;
		std::string error, wgsl;
		if (!SurfaceProgram(text, gfx::Stage::Fragment, spirv, wgsl, error))
		{
			fprintf(stderr, "Renderer: a material's surface did not compile:\n%s\n", error.c_str());
			cs.failed = true;
			return nullptr;
		}
		gfx::ShaderDesc sd; sd.stage = gfx::Stage::Fragment; sd.spirv = spirv.data(); sd.spirvWords = spirv.size(); sd.debugName = cs.name.c_str();
		if (!wgsl.empty()) sd.wgsl = wgsl.c_str();
		cs.shader = device->CreateShader(sd);
		if (!cs.shader) { cs.failed = true; return nullptr; }
		// Its own vertex stage, where it has one: surface.vert with CUSTOM_VERTEX - plain, instanced (1) and posed by bones (2)
		if (!vertexTexts[0].empty())
			for (int variant = 0; variant < 3; variant++)
			{
				const std::string &vt = vertexTexts[variant];
				std::vector<uint32> vspirv;
				std::string vwgsl;
				if (!SurfaceProgram(vt, gfx::Stage::Vertex, vspirv, vwgsl, error))
				{
					fprintf(stderr, "Renderer: a material's vertex stage did not compile:\n%s\n", error.c_str());
					cs.failed = true;
					return nullptr;
				}
				gfx::ShaderDesc vsd; vsd.stage = gfx::Stage::Vertex; vsd.spirv = vspirv.data(); vsd.spirvWords = vspirv.size(); vsd.debugName = "surface.vert (custom)";
				if (!vwgsl.empty()) vsd.wgsl = vwgsl.c_str();
				(variant == 1 ? cs.vertexInstanced : variant == 2 ? cs.vertexSkinned : cs.vertex) = device->CreateShader(vsd);
			}
		return ref.surface = &cs;
	}

	gfx::Pipeline SceneRenderer::CustomPipeline(const CustomKey &key, CustomSurface* cs)
	{
		std::map<CustomKey, gfx::Pipeline>::iterator i = customPipelines.find(key);
		if (i != customPipelines.end()) return i->second;
		PYROS_PROFILE_SCOPE("R.CustomPipeline");
		gfx::GraphicsPipelineDesc p;
		p.vertex = key.instanced ? (cs->vertexInstanced ? cs->vertexInstanced : surfaceInstVS)
			: key.skinned ? (cs->vertexSkinned ? cs->vertexSkinned : surfaceSkinVS) : (cs->vertex ? cs->vertex : surfaceVS);
		p.fragment = cs->shader;
		p.material = { { 0, gfx::BindingKind::Uniform, true, true, false, true }, { 1, gfx::BindingKind::StorageRead, false, true, false, true },
			{ 2, gfx::BindingKind::Texture2D, false, true }, { 3, gfx::BindingKind::Texture2D, false, true }, { 4, gfx::BindingKind::Texture2D, false, true },
			{ 5, gfx::BindingKind::Texture2D, false, true }, { 6, gfx::BindingKind::Sampler, false, true },
			{ 7, gfx::BindingKind::Uniform, false, true, false, true }, { 8, gfx::BindingKind::ShadowTexture, false, true }, { 9, gfx::BindingKind::ComparisonSampler, false, true },
			{ 10, gfx::BindingKind::Texture2D, false, true }, { 11, gfx::BindingKind::Texture2D, false, true },
			{ 12, gfx::BindingKind::Texture2D, false, true }, { 13, gfx::BindingKind::DepthTexture, false, true }, { 14, gfx::BindingKind::Sampler, false, true },
			{ 15, gfx::BindingKind::Texture2D, false, true }, { 16, gfx::BindingKind::Texture2D, false, true },
			{ 17, gfx::BindingKind::StorageRead, true, false },     // (the skinned's bones: every custom group has them, as every surface group)
			{ 19, gfx::BindingKind::Texture2D, false, true },     // (the reflection probes' atlas)
			{ 20, gfx::BindingKind::Uniform, true, true, false, true },     // (18 kept for the renderer's own)
			{ 21, gfx::BindingKind::Texture2D, false, true }, { 22, gfx::BindingKind::UnfilteredTexture2D, false, true }, { 23, gfx::BindingKind::UnfilteredTexture2D, false, true },
			{ 24, gfx::BindingKind::Texture2D, false, true },     // (the DDGI's: 24-27 kept for the renderer's own)
			{ 25, gfx::BindingKind::Texture2D, false, true } };     // (a still water's planar reflection - sspr.vert)
		// (its textures, and the material sampler, seen by its vertex stage too where it has one)
		if (cs->vertex) p.material[6].vertex = true;
		for (size_t t = 0; t < cs->textures.size(); t++) p.material.push_back({ (uint32_t)(28 + t), gfx::BindingKind::Texture2D, cs->vertex ? true : false, true });
		p.drawDataBytes = sizeof(DrawData);
		p.bindings = { { 0, (uint16_t)sizeof(Vertex), false } };
		p.attributes = { { 0, 0, gfx::Format::RGB32F, 0 }, { 1, 0, gfx::Format::RGB32F, 12 }, { 2, 0, gfx::Format::RG32F, 24 } };
		if (key.instanced) AddInstanceStream(p);
		if (key.skinned) { p.bindings.push_back({ 2, 32, false }); p.attributes.push_back({ 8, 2, gfx::Format::RGBA32F, 0 }); p.attributes.push_back({ 9, 2, gfx::Format::RGBA32F, 16 }); }
		p.cull = key.cull == CullFace::DoubleSided ? gfx::Cull::None : key.cull == CullFace::FrontFace ? gfx::Cull::Front : gfx::Cull::Back;
		p.depthTest = true; p.depthWrite = key.blend == (uint8)gfx::Blend::Opaque; p.depthCompare = gfx::Compare::GreaterEqual;
		p.colorCount = 1; p.colorFormats[0] = kHdrFormat; p.blend[0] = (gfx::Blend)key.blend;
		p.depthFormat = kDepthFormat; p.samples = kSceneSamples;
		p.debugName = cs->name.c_str();
		if (key.blend == kPrepassBlend)
		{
			// (its depth prepass: its own vertex stage - where it moves its vertices, there it is - no move of its own known)
			p.fragment = noVelocityFS; p.depthWrite = true;
			p.colorFormats[0] = gfx::Format::RG16F; p.blend[0] = gfx::Blend::Opaque; p.samples = 1;
			p.debugName = cs->prepassName.c_str();
		}
		const gfx::Pipeline made = device->CreatePipeline(p);
		customPipelines[key] = made;
		return made;
	}

	gfx::BindGroup SceneRenderer::CustomGroupFor(CustomShaderMaterial* m, CustomSurface* cs, gfx::Pipeline layoutOf, const bool prepass)
	{
		// (looked at once a frame for each material: it was asked for by every object drawn with it - each time two vectors
		// made and its sampler names compared as strings, thousands of times a frame on an island of rocks)
		CustomGroup &g = (prepass ? customPrepassGroups : customGroups)[m];
		if (g.group && g.checkedFrame == frameNumber && g.revision == m->GetSurfaceRevision() && g.materialId == m->GetInternalID()) return g.group;
		PYROS_PROFILE_SCOPE("R.CustomGroupFor");
		g.checkedFrame = frameNumber;
		// (its textures, by the names its surface reads them by - the material's AddSampler() names)
		std::vector<gfx::Texture> tex(cs->textures.size(), white);
		const std::vector<std::string> &names = m->GetSamplerNames();
		for (size_t t = 0; t < cs->textures.size(); t++)
			for (size_t k = 0; k < names.size() && k < m->textures.size(); k++)
				if (names[k] == cs->textures[t]) tex[t] = TextureFor(m->textures[k].get(), false, white, true);     // (as stored: a surface decodes its colours itself - p3d_DecodeSRGB. Made off the frame: a street's custom kit's maps, read or made in blocks here, held frames 50-340 ms; asked again next frame - checkedFrame)
		std::vector<uint32_t> ids; for (const gfx::Texture &t : tex) ids.push_back(t.id);
		if (g.group && g.textures == ids && g.revision == m->GetSurfaceRevision() && g.materialId == m->GetInternalID()) return g.group;
		if (g.group) device->Destroy(g.group);
		g.materialId = m->GetInternalID();
		std::vector<gfx::Device::BindGroupEntry> e(25 + tex.size());
		e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
		e[1].binding = 1; e[1].buffer = lightData; e[1].size = kLightDataSlot;
		e[2].binding = 2; e[2].texture = white; e[3].binding = 3; e[3].texture = flatNormal; e[4].binding = 4; e[4].texture = white; e[5].binding = 5; e[5].texture = white;
		e[6].binding = 6; e[6].sampler = materialSampler;
		e[7].binding = 7; e[7].buffer = shadowData; e[7].size = sizeof(ShadowData);
		e[8].binding = 8; e[8].texture = shadowAtlas;
		e[9].binding = 9; e[9].sampler = shadowCompare;
		e[10].binding = 10; e[10].texture = Sky().skySH;
		e[11].binding = 11; e[11].texture = AOForSurfaces();
		e[12].binding = 12; e[12].texture = Sky().skyViewClouded;     // (the sky with its clouds: what the surface mirrors)
		e[13].binding = 13; e[13].texture = prepass ? standInDepth : prepassDepth;     // (not the depth being drawn)
		e[14].binding = 14; e[14].sampler = linearClamp;
		e[15].binding = 15; e[15].texture = Sky().cloudShadowTex;     // (the clouds' shadow on the sun)
		e[16].binding = 16; e[16].texture = PreviousForSurfaces();      // (last frame's picture: what the reflections find)
		e[17].binding = 20; e[17].buffer = materialParams; e[17].size = 16 * std::max<size_t>(1, cs->params.size());
		e[18].binding = 17; e[18].buffer = bonePalette;
		e[19].binding = 19; e[19].texture = probeAtlas ? probeAtlas : white;
		e[20].binding = 21; e[20].texture = giIrradiance ? giIrradiance : white;
		e[21].binding = 22; e[21].texture = giVisibility ? giVisibility : white;
		e[22].binding = 23; e[22].texture = giProbes ? giProbes : white;
		e[23].binding = 24; e[23].texture = giRadiance ? giRadiance : white;
		e[24].binding = 25; e[24].texture = mirrorTex ? mirrorTex : white;
		for (size_t t = 0; t < tex.size(); t++) { e[25 + t].binding = (uint32_t)(28 + t); e[25 + t].texture = tex[t]; }
		g.group = device->CreateBindGroup(layoutOf, e.data(), (uint32_t)e.size());
		g.textures = ids; g.revision = m->GetSurfaceRevision();
		return g.group;
	}

	uint32 SceneRenderer::WriteCustomParams(CustomShaderMaterial* m, CustomSurface* cs)
	{
		// (this frame's values, in a 256-aligned slice of the ring: a vec4 each, in the //@param order)
		const uint32 bytes = 16 * (uint32)std::max<size_t>(1, cs->params.size());
		const uint32 at = materialParamsUsed;
		if (at + bytes > kMaterialParamsSlot) return 0;
		materialParamsUsed += (bytes + 255) / 256 * 256;
		std::vector<f32> values(bytes / 4, 0.f);
		for (size_t i = 0; i < cs->params.size(); i++)
		{
			const Vec4 v = m->GetParameter(cs->params[i].first);
			values[i * 4 + 0] = v.x; values[i * 4 + 1] = v.y; values[i * 4 + 2] = v.z; values[i * 4 + 3] = v.w;
		}
		const uint32 slotBase = particleSlot * kMaterialParamsSlot;
		device->Upload(materialParams, slotBase + at, values.data(), bytes);
		return slotBase + at;
	}

	void SceneRenderer::Gather(SceneGraph* scene, const View &view, const Matrix &vp)
	{
		PYROS_PROFILE_SCOPE("R.Gather");
		textureMsThisFrame = 0.0;     // (the frame's budget for making textures: TextureFor)
		texturesHeld = 0;
		items.clear(); opaqueOrder.clear(); transparentOrder.clear(); worldTextOrder.clear();
		boneScratch.clear(); sharedBoneBase.clear();
		skyboxSource = nullptr;
		if (!scene) return;
		// Sprites and 2D lines that changed since the scene was last drawn get their quads now, and their batches
		// re-merge; levels of detail made since are given - before the meshes below are listed (as the old renderer did)
		{ PYROS_PROFILE_SCOPE("G.Flush"); Sprite2D::FlushScene(scene);
		Line2D::FlushScene(scene);
		RenderingComponent::PollAutomaticLODs(); }
		NoteBuffersWritten();     // (after the sprites' quads: what changed this frame, as of now)
		const Vec3 eye = view.cameraWorld.GetTranslation();
		const Vec3 sortForward = (view.cameraWorld * Vec4(0.f, 0.f, -1.f, 0.f)).xyz().normalize();     // (the way the camera looks)
		// The frustum's planes, from the view-projection's rows (column-major: row r is m[r], m[4 + r], m[8 + r], m[12 + r]):
		// left, right, bottom, top and near - reversed Z with no far plane
		Vec4 planes[5];
		auto row = [&](int r) { return Vec4(vp.m[r], vp.m[4 + r], vp.m[8 + r], vp.m[12 + r]); };
		const Vec4 r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
		planes[0] = r3 + r0; planes[1] = r3 - r0; planes[2] = r3 + r1; planes[3] = r3 - r1; planes[4] = r3 - r2;
		for (Vec4 &p : planes) { const f32 len = Vec3(p.x, p.y, p.z).magnitude(); if (len > 0.f) p = p / len; }
		for (int k = 0; k < 5; k++) cullPlanes[k] = planes[k];
		cullEye = view.cameraWorld.GetTranslation();
		cullViewProjection = vp; cullPerspective = !view.orthographic;
		// (no far plane: reversed Z, infinite - but where the view is to go no further: SetFarthestDrawn)
		cullPlanes[5] = farthestDrawn > 0.f ? Vec4(-sortForward.x, -sortForward.y, -sortForward.z, sortForward.dotProduct(cullEye) + farthestDrawn) : Vec4(0.f, 0.f, 0.f, 1e30f);
		// What is worth listing at all: what is in view, or casts a shadow that can reach a shadow drawn - the sun's out to its
		// shadow distance (its reach beyond its caster as the cascades take it), a lamp's within its reach. Everything was listed
		// - an island's 16000 meshes made into draw items every frame, two thirds of them neither seen nor shadowing anything that
		// is drawn - and Gather was a quarter of the main thread. (Last frame's shadows say how far: the first frame keeps all;
		// and all of it with traced rays, which see what is off-screen.)
		static const bool gatherAll = getenv("PYROS_GATHER_ALL") && getenv("PYROS_GATHER_ALL")[0] == '1';     // (to compare: every mesh listed, as before)
		const bool keepAll = gatherAll || !cullingOn || lastSunShadowFar < 0.f || RtShadows() || RtReflections();
		// (squared distances only: asked of every component, every frame)
		// Small-object culling: the sphere's radius over its distance below which it covers fewer than PYROS_SMALL_CULL_PX
		// pixels of this view (1.5; 0 none) - in its own pixels and field of view, so a scope's zoom brings them back
		static const f32 smallCullPx = getenv("PYROS_SMALL_CULL_PX") ? (f32)atof(getenv("PYROS_SMALL_CULL_PX")) : 1.5f;
		const f32 smallCullAngle = (smallCullPx > 0.f && !view.orthographic && view.height > 0)
			? smallCullPx * 0.5f * tanf(view.fovY * 0.5f * 3.14159265f / 180.f) * 2.f / (f32)view.height : 0.f;
		auto needed = [&](const Vec3 &c, const f32 r, const bool caster) -> bool {
			if (keepAll) return true;
			bool inView = true;
			for (const Vec4 &p : planes) if (p.x * c.x + p.y * c.y + p.z * c.z + p.w < -r) { inView = false; break; }
			if (inView) return true;
			if (!caster) return false;
			const f32 dx = c.x - eye.x, dy = c.y - eye.y, dz = c.z - eye.z, d2 = dx * dx + dy * dy + dz * dz;
			if (lastSunShadowFar > 0.f)
			{
				// (its sphere swept along the sun's way, down to the lowest thing drawn: where that does not cross the view - out to
				// the shadow distance - its shadow falls on nothing seen. By distance alone everything round the eye was kept, what
				// is behind it with the sun behind it too)
				const f32 run = std::min(std::max(0.f, c.y + r - shadowFloorY) / shadowLightDown, 4.f * lastSunShadowFar);
				const Vec3 e2(c.x + lastSunGoes.x * run, c.y + lastSunGoes.y * run, c.z + lastSunGoes.z * run);
				bool crosses = true;
				for (const Vec4 &p : planes)
					if (p.x * c.x + p.y * c.y + p.z * c.z + p.w < -r && p.x * e2.x + p.y * e2.y + p.z * e2.z + p.w < -r) { crosses = false; break; }
				if (crosses)
				{
					// (and the far side: what is seen of its shadow is within the shadow distance)
					const f32 far = sortForward.dotProduct(eye) + lastSunShadowFar;
					if (sortForward.dotProduct(c) - r > far && sortForward.dotProduct(e2) - r > far) crosses = false;
				}
				if (crosses) return true;
			}
			for (const LocalTile &t : localTiles)
			{
				if (!t.used || borrowing) continue;     // (a borrowed tile: its casters are the lender's to gather)
				if (t.ortho) { const f32 w = 3.f * t.halfSize + 100.f + r; if (d2 < w * w) return true; }
				else
				{
					const f32 lx = c.x - t.position.x, ly = c.y - t.position.y, lz = c.z - t.position.z, w = t.farZ + r;
					if (lx * lx + ly * ly + lz * lz < w * w) return true;
				}
			}
			return false;
		};
		// (the scene lists each component's first level; a component at another level is drawn from its own list of it)
		std::vector<RenderingMesh*> chosen;
		static uint64 gatherSerial = 0;
		const uint64 serial = ++gatherSerial;     // (a component listed twice in a gather: its mark this serial - a set of them made each frame was most of a millisecond)
		lodFades.clear();
		instanceLodPicks.clear();
		lodClock = std::chrono::duration<f64>(std::chrono::steady_clock::now().time_since_epoch()).count();
		// (the levels of what has not been seen for a while let go - a component gone, or far off-screen)
		if ((frameNumber & 127) == 0)
		{
			bool letGo = false;
			for (std::unordered_map<RenderingComponent*, LodState>::iterator i = lodStates.begin(); i != lodStates.end();)
				if (i->second.seen + 120 < frameNumber + 1) { i = lodStates.erase(i); letGo = true; } else ++i;
			if (letGo || lodStateGeneration == 0) lodStateGeneration = NewDrawGeneration();
		}
		if (lodStateGeneration == 0) lodStateGeneration = NewDrawGeneration();
		particleSystems.clear();
		std::set<ParticleSystem*> seenSystems;
		// The components with levels of detail, from the scene's components - not from its meshes: it lists the meshes
		// of the level the old renderer last chose, and none of one it put past its last level (an Erangel terrain tile,
		// set so by a view of another renderer, was never drawn again). A model with none gets its own the first time it
		// is seen, as the old renderer gives them; the level by the distance to its sphere (past its last: its last)
		FrameProfiler::Instance().Begin("G.Levels");
		if (lodOn)
		{
			const std::vector<RenderingComponent*> &components = scene->GetRenderingComponents();
			const uint32 componentCount = (uint32)components.size();
			// Each component's level, on every core: its distance, its level and its crossfade's state (each its own - no
			// two threads write one), into levelPicks; then, in the scene's order on this thread, what is drawn of it. What
			// changes a component (its automatic levels and impostor tried, its record made) is done on this thread too,
			// for the few that want it (state 2).
			levelPicks.resize(componentCount);
			const bool instancedLevels = device->PipelineReady(instanceCullPipeline);
			auto choose = [&](const uint32 ci, LevelPick &pk)
			{
				RenderingComponent* rc = components[ci];
				pk.rc = rc; pk.state = 0;
				// (switched off - IComponent::Disable - is not drawn at any level: a scope hides the gun in front of its lens
				// while its own picture is drawn, and the gun, with levels of its own, was drawn anyway - the glass grey)
				if (!rc || !rc->GetOwner() || !rc->IsActive() || rc->GetRenderLayer() != RenderLayer::World || rc->GetComponentType() == ComponentType::ParticleSystem) return;
				// (an instanced set with nothing to draw now - a block of plants emptied or not yet filled: at no level. On this
				// thread it was a set handed on, every level's meshes listed, to be dropped one by one - 2000 of them)
				if (rc->GetComponentType() == ComponentType::RenderingInstancedComponent && static_cast<RenderingInstancedComponent*>(rc)->InstancesToDraw() == 0) return;
				if (rc->NeedsAutomaticTry() || !(rc->lodRecordOwner == this && rc->lodRecordGeneration == lodStateGeneration)) { pk.state = 2; return; }
				if (!rc->HasLOD()) return;
				// Its level by its distance - with a little room either way (5%), so one hovering at a hand-over does not
				// switch back and forth - and when it changes, the two levels dissolved into each other over a quarter of a
				// second on the moving dither (common.glsl's LodDither), then the new one alone: nothing rests half-way,
				// as it did when the crossfade was a band of distance (a teapot standing in it was a screen-door for good)
				const f32 d2 = rc->LODDistanceSQR(eye, rc->GetOwner()->GetDrawWorldPosition(), rc->GetOwner()->GetScale());
				LodState &ls = *static_cast<LodState*>(rc->lodRecord);
				const uint32 coarser = rc->LevelAtDistanceSQR(d2), finer = rc->LevelAtDistanceSQR(d2 * 1.1025f);
				const bool fresh = ls.seen == 0 || ls.seen + 3 < frameNumber + 1;     // (newly seen, or back after a while: as it is now, no fade)
				if (fresh) { ls.level = ls.from = coarser; ls.start = -1.0; }
				else
				{
					const uint32 want = coarser > ls.level ? coarser : finer < ls.level ? finer : ls.level;
					if (want != ls.level) { ls.from = ls.level; ls.level = want; ls.start = lodClock; }
				}
				ls.seen = frameNumber + 1;
				// (and only under TAA: its dither is what the temporal resolve smooths - SetAntiAliasing)
				pk.t = ls.start < 0.0 || !lodCrossfade || !taaOn ? 1.f : (f32)std::min(1.0, (lodClock - ls.start) / 0.25);
				pk.level = std::min<uint32>(ls.level, (uint32)rc->GetLODSize() - 1);
				pk.from = ls.from;
				pk.crossfade = pk.t < 1.f && ls.from != ls.level && ls.from < rc->GetLODSize();
				// (and what is drawn of it, found here too - read only - with its mark: the thread that adds them up then only adds)
				pk.instanced = rc->IsInstanced() && instancedLevels && rc->GetLODSize() >= 2 && rc->GetLODSize() <= 6;
				pk.meshes = pk.instanced ? nullptr : rc->FindMeshes(pk.level);
				pk.fromMeshes = pk.crossfade && !pk.instanced ? rc->FindMeshes(pk.from) : nullptr;
				if (rc->gatherMark == serial) return;     // (a component twice in the list: once)
				rc->gatherMark = serial;
				pk.state = 1;
			};
			auto chooseRange = [&](const uint32 begin, const uint32 end)
			{
				for (uint32 ci = begin; ci < end; ci++)
				{
					// (read ahead: the component, then its owner's place and its level's record)
					if (ci + 8 < end) { const char* a = (const char*)components[ci + 8]; PYROS_PREFETCH(a); PYROS_PREFETCH(a + 64); PYROS_PREFETCH(a + 128); }
					if (ci + 4 < end) if (RenderingComponent* a = components[ci + 4])
					{
						if (GameObject* o = a->GetOwner()) { PYROS_PREFETCH(o->DrawWorldHint()); PYROS_PREFETCH((const char*)o->DrawWorldHint() + 63); }
						if (a->lodRecordOwner == this) PYROS_PREFETCH(a->lodRecord);
					}
					choose(ci, levelPicks[ci]);
				}
			};
			static thread_local JobSystem::SharedLoop levelsLoop;
			if (levelsLoop.Begin(componentCount, 2048)) JobSystem::Instance().ParallelFor(componentCount, 512, chooseRange);
			else chooseRange(0, componentCount);
			levelsLoop.End();
			{ static uint32 said = 0; if (getenv("PYROS_LEVELS_LOG") && (said++ % 300) == 0) fprintf(stderr, "[levels] %u components, shared %d, workers %u\n", componentCount, (int)levelsLoop.shared, JobSystem::Instance().WorkerCount()); }
			for (uint32 ci = 0; ci < componentCount; ci++)
			{
				LevelPick &pk = levelPicks[ci];
				RenderingComponent* rc = pk.rc;
				if (pk.state == 0) continue;
				if (pk.state == 2)
				{
					// (what changes it, here: its automatic levels and impostor tried, its record made - then its level)
					if (!rc->HasLOD()) rc->TryAutomaticLODs();
					rc->TryAutomaticImpostor();     // (an impostor as its last level - ImpostorBank)
					if (!rc->HasLOD()) continue;
					if (!(rc->lodRecordOwner == this && rc->lodRecordGeneration == lodStateGeneration))
					{ LodState* lsp = &lodStates[rc]; rc->lodRecordOwner = this; rc->lodRecord = lsp; rc->lodRecordGeneration = lodStateGeneration; }
					choose(ci, pk);
					if (pk.state != 1) continue;
				}
				// An instanced set - a block of a forest - by each tree, not by the block: every level drawn, the GPU culling
				// sending each instance to the level its own distance says, across a band dissolved one into the next. By
				// the block, its hundred trees swapped to their far mesh at once as it crossed the distance - a pop
				if (pk.instanced)
				{
					const std::vector<f32> &ld = rc->GetLODDistances();
					const f32 scale = RenderingComponent::GetLODDistanceScale();
					// (only the levels some of it can be at: by its sphere's nearest and furthest from the eye. A block of
					// grass is 16 m of a field drawn at five - each level listed is a cull, a depth draw and a lit one)
					const Vec3 owned = rc->GetOwner()->GetScale();
					const f32 size = std::max(std::fabs(owned.x), std::max(std::fabs(owned.y), std::fabs(owned.z)));
					const f32 reach = rc->GetBoundingSphereRadius() * size, off = rc->GetBoundingSphereCenter().magnitude() * size;
					const f32 middle = rc->GetOwner()->GetDrawWorldPosition().distance(eye);
					const f32 nearest = std::max(0.f, middle - reach - off - 1.f), furthest = middle + reach + off + 1.f;
					static const bool every = getenv("PYROS_LEVELS_ALL") != nullptr;     // (all of them, to compare)
					const bool casts = rc->IsCastingShadows();
					for (uint32 l = 0; l < rc->GetLODSize(); l++)
					{
						const f32 lo = l == 0 ? 0.f : ld[l - 1] * scale, hi = l < ld.size() && ld[l] < 1e8f ? ld[l] * scale : 1e30f;
						if (reach > 0.f && (hi <= nearest || lo * 0.88f > furthest) && !(l == 0 && casts) && !every) continue;     // (0.88: the band before a hand-over, both drawn)
						for (RenderingMesh* m : rc->GetMeshes(l))
						{
							chosen.push_back(m);
							InstanceLodPick &ip = instanceLodPicks[m];
							ip.range = Vec4(lo, hi, 0.12f, 1.f); ip.caster = l == 0;     // (the shadow from the full mesh: the block's own level was a far one for the near trees of a big block - a simplified crown's leaf cards collapsed into solid triangles, their shadows dark triangles in every tree)
						}
					}
					continue;
				}
				// (the coming level keeps the dither's pixels below t, the going one the rest: complementary, one surface)
				// (a further level's mesh as its model's own is now - RenderingMesh::FollowStandsFor: its glass's shape, its material)
				if (pk.meshes) for (RenderingMesh* m : *pk.meshes) { if (m->standsFor) m->FollowStandsFor(); chosen.push_back(m); if (pk.crossfade) lodFades[m] = -std::max(pk.t, 0.001f); }
				if (pk.fromMeshes) for (RenderingMesh* m : *pk.fromMeshes) { if (m->standsFor) m->FollowStandsFor(); chosen.push_back(m); lodFades[m] = std::max(pk.t, 0.001f); }
			}
		}
		FrameProfiler::Instance().End();
		FrameProfiler::Instance().Begin("G.Meshes");
		const std::vector<RenderingMesh*> &sceneMeshes = scene->GetRenderingMeshes();
		const size_t sceneMeshCount = sceneMeshes.size();
		for (size_t mi = 0; mi < sceneMeshCount; mi++)
		{
			if (mi + 8 < sceneMeshCount) PYROS_PREFETCH(sceneMeshes[mi + 8]);
			if (mi + 4 < sceneMeshCount) if (const RenderingMesh* a = sceneMeshes[mi + 4]) { PYROS_PREFETCH(a->renderingComponent); PYROS_PREFETCH((const char*)a->renderingComponent + 64); }
			RenderingMesh* base = sceneMeshes[mi];
			if (!base || !base->renderingComponent || !base->renderingComponent->GetOwner()) continue;
			RenderingComponent* rc = base->renderingComponent;
			if (!rc->IsActive()) continue;      // (switched off - IComponent::Disable: a script hiding it, a scope's glass while its own view is drawn)
			if (rc->GetRenderLayer() != RenderLayer::World) continue;      // (the UI's - and the hidden layer's - are not the world's)
			if (rc->GetComponentType() == ComponentType::ParticleSystem)
			{
				ParticleSystem* ps = static_cast<ParticleSystem*>(rc);
				if (seenSystems.insert(ps).second && ps->GetLiveParticleCount() > 0 && (ps->GetParticleData() || (ps->SimulatedOnGPU() && ps->GetGpuStep().capacity > 0)))
					particleSystems.push_back(std::make_pair((rc->GetOwner()->GetDrawWorldPosition() - eye).magnitude(), ps));
				continue;
			}
			if (!rc->HasLOD() || !lodOn) { chosen.push_back(base); continue; }
		}

		FrameProfiler::Instance().End();
		FrameProfiler::Instance().Begin("G.Items");
		uint32 passedOver = 0;
		const size_t listedCount = chosen.size();
		{
			// What is passed over - not moved, made as it was, neither in view nor shadowing anything in it: most of an island's
			// meshes - found on every core first (each reads its own record and writes only its own mark), and the list left
			// with the rest, in its order, for the work below on this thread. Those with no record yet, or one of another
			// generation, are never passed over here: making a record changes the renderer's map
			const uint32 n = (uint32)listedCount;
			passFlags.resize(n);
			const uint64 scanNow = contentScan, lostAt = shareFrom ? ~0ull : contentLostAt;     // (shared meshes: their writes are counted by their owner's gathers, not this one's - each one's content asked)
			auto passRange = [&](const uint32 begin, const uint32 end)
			{
				for (uint32 ci = begin; ci < end; ci++)
				{
					if (ci + 12 < end) { const char* a = (const char*)chosen[ci + 12]; PYROS_PREFETCH(a); PYROS_PREFETCH(a + 64); PYROS_PREFETCH(a + 128); }
					if (ci + 6 < end) if (const RenderingMesh* a = chosen[ci + 6])
					{
						PYROS_PREFETCH(a->renderingComponent); PYROS_PREFETCH((const char*)a->renderingComponent + 64);
						if (a->drawRecordOwner == this) { const char* r = (const char*)a->drawRecord; PYROS_PREFETCH(r); PYROS_PREFETCH(r + 64); PYROS_PREFETCH(r + 128); PYROS_PREFETCH(r + 192); }
					}
					if (ci + 3 < end) if (const RenderingMesh* a = chosen[ci + 3]) if (a->renderingComponent) if (GameObject* o = a->renderingComponent->GetOwner())
						{ const char* w = (const char*)o->DrawWorldHint(); PYROS_PREFETCH(w); PYROS_PREFETCH(w + 63); }
					uint8 &flag = passFlags[ci];
					flag = 0;
					RenderingMesh* rm = chosen[ci];
					if (!rm || !rm->Active || !rm->Geometry || !rm->renderingComponent || !rm->renderingComponent->GetOwner()) { flag = 2; continue; }     // (dropped below as well)
					RenderingComponent* rc = rm->renderingComponent;
					// (an instanced set with nothing to draw now - a block of plants emptied, or not yet filled: dropped here,
					// most of the list the work below walked, one cache miss each)
					if (rc->GetComponentType() == ComponentType::RenderingInstancedComponent) { if (static_cast<RenderingInstancedComponent*>(rc)->InstancesToDraw() == 0) flag = 2; continue; }
					// (its record: the mesh's pointer to it where this renderer holds that; a second view's - a mirror's -
					// from its own table, the pointer being the main view's. Both took the pointer in turn, each found
					// none of its own there and made every mesh's draw again: 17-70 ms a mirror, then as much for the
					// main view the frame after - "I can feel some stutters")
					const MeshDraw* rec = NULL;
					if (rm->drawRecordOwner == this && rm->drawRecordGeneration == meshDrawGeneration) rec = static_cast<const MeshDraw*>(rm->drawRecord);
					else if (secondaryView) { std::unordered_map<RenderingMesh*, MeshDraw>::iterator f = meshDraws.find(rm); if (f != meshDraws.end()) rec = &f->second; }
					if (!rec) continue;
					MeshDraw &md = *const_cast<MeshDraw*>(rec);
					const Matrix &ownerWorld = rc->GetOwner()->GetDrawWorld();
					if (md.placeKnown && memcmp(ownerWorld.m, md.ownerWorld.m, sizeof(ownerWorld.m)) == 0 && memcmp(rm->Pivot.m, md.pivot.m, sizeof(rm->Pivot.m)) == 0
						&& !md.movesItself && !md.skybox && md.gpu && md.material == rm->Material.get() && md.geometry == rm->Geometry
						&& md.geometryRevision == rm->Geometry->buffersRevision && !needed(md.center, md.radius, rc->IsCastingShadows() && !md.impostor)
						&& ((md.contentSeenAt > lostAt && md.gpu->writtenAt < md.contentSeenAt) || ContentRevision(rm->Geometry) == md.content))
					{ md.contentSeenAt = scanNow; flag = 1; }
				}
			};
			static thread_local JobSystem::SharedLoop passLoop;
			if (passLoop.Begin(n, 4096)) JobSystem::Instance().ParallelFor(n, 1024, passRange);
			else passRange(0, n);
			passLoop.End();
			size_t kept = 0;
			for (uint32 ci = 0; ci < n; ci++)
			{
				if (passFlags[ci] == 1) { passedOver++; continue; }
				if (passFlags[ci] == 2) continue;
				chosen[kept++] = chosen[ci];
			}
			chosen.resize(kept);
		}
		const size_t chosenCount = chosen.size();
		for (size_t ci = 0; ci < chosenCount; ci++)
		{
			// (what the meshes a few ahead will read, asked of memory now - the mesh, then its component and its record, then
			// its owner's matrix: the loop waited on memory, mesh after mesh, scattered over the heap)
			if (ci + 12 < chosenCount) { const char* a = (const char*)chosen[ci + 12]; PYROS_PREFETCH(a); PYROS_PREFETCH(a + 64); PYROS_PREFETCH(a + 128); }
			if (ci + 6 < chosenCount) if (const RenderingMesh* a = chosen[ci + 6])
			{
				PYROS_PREFETCH(a->renderingComponent); PYROS_PREFETCH((const char*)a->renderingComponent + 64);
				if (a->drawRecordOwner == this) { const char* r = (const char*)a->drawRecord; PYROS_PREFETCH(r); PYROS_PREFETCH(r + 64); PYROS_PREFETCH(r + 128); PYROS_PREFETCH(r + 192); }
				PYROS_PREFETCH(a->Geometry);
			}
			if (ci + 3 < chosenCount) if (const RenderingMesh* a = chosen[ci + 3]) if (a->renderingComponent) if (GameObject* o = a->renderingComponent->GetOwner())
				{ const char* w = (const char*)o->DrawWorldHint(); PYROS_PREFETCH(w); PYROS_PREFETCH(w + 63); }
			RenderingMesh* rm = chosen[ci];
			if (!rm || !rm->Active || !rm->Geometry || !rm->renderingComponent || !rm->renderingComponent->GetOwner()) continue;
			RenderingComponent* rc = rm->renderingComponent;
			GameObject* owner = rc->GetOwner();
			if (view.leftOut && !view.leftOut->empty())
			{
				bool out = false;
				for (GameObject* o = owner; o && !out; o = o->GetParent()) out = std::find(view.leftOut->begin(), view.leftOut->end(), o) != view.leftOut->end();
				if (out) continue;
			}
			const bool instancedComponent = rc->GetComponentType() == ComponentType::RenderingInstancedComponent;
			// (an instanced set with nothing to draw now - a block of plants emptied, or not yet filled: passed over before anything
			// else of it is looked at. Thousands of an island's were made into draw items every frame, to be dropped at the end)
			if (instancedComponent && static_cast<RenderingInstancedComponent*>(rc)->InstancesToDraw() == 0) continue;
			// What it is drawn with - kept while nothing it depends on has changed
			MeshDraw* mdp;
			if (rm->drawRecordOwner == this && rm->drawRecordGeneration == meshDrawGeneration) mdp = static_cast<MeshDraw*>(rm->drawRecord);
			else if (secondaryView) mdp = &meshDraws[rm];     // (its own, the main view's pointer left alone)
			else { mdp = &meshDraws[rm]; rm->drawRecordOwner = this; rm->drawRecord = mdp; rm->drawRecordGeneration = meshDrawGeneration; }
			MeshDraw &md = *mdp;
			IMaterial* material = rm->Material.get();
			// (where it is: as it was last frame - its owner and its pivot where they were - its matrix and sphere as they were)
			const Matrix &ownerWorld = owner->GetDrawWorld();
			const bool placeSame = md.placeKnown && memcmp(ownerWorld.m, md.ownerWorld.m, sizeof(ownerWorld.m)) == 0 && memcmp(rm->Pivot.m, md.pivot.m, sizeof(rm->Pivot.m)) == 0;
			// (not moved, made as it was, and neither in view nor shadowing anything in it: passed over here, before its material,
			// textures and geometry are looked at - most of an island's meshes, every frame)
			if (placeSame && !instancedComponent && !md.movesItself && !md.skybox && md.gpu && md.material == material && md.geometry == rm->Geometry
				&& md.geometryRevision == rm->Geometry->buffersRevision && !needed(md.center, md.radius, rc->IsCastingShadows() && !md.impostor)
				&& ((!shareFrom && md.contentSeenAt > contentLostAt && md.gpu->writtenAt < md.contentSeenAt) || ContentRevision(rm->Geometry) == md.content)) { md.contentSeenAt = contentScan; passedOver++; continue; }     // (and its vertices not written again since: a trail or a rope built in the world each frame - its sphere is theirs)
			bool stale = md.material != material || md.geometry != rm->Geometry || md.geometryRevision != rm->Geometry->buffersRevision || md.instanced != instancedComponent
				|| md.materialId != material->GetInternalID() || md.geometryId != rm->Geometry->GetInstanceID();
			if (!stale && md.cm) stale = md.surfaceRevision != md.cm->GetSurfaceRevision();
			if (!stale) stale = md.transparent != Blended(material) || md.cull != (uint32)material->GetCullFace();
			if (!stale && md.gpu) stale = md.sided != (md.cull == CullFace::DoubleSided && md.gpu->sidedCount > 0 && md.gpu->sidedRevision == md.gpu->revision);     // (its mesh made again, with or without faces back to back)
			if (!stale && md.gm)
			{
				Texture* const maps[5] = { md.gm->GetColorMap(), md.gm->GetNormalMap(), md.gm->GetMetallicRoughnessMap(), md.gm->GetEmissionMap(), md.gm->GetWearMap() ? md.gm->GetWearMap() : md.gm->GetDisplacementMap() };
				for (int k = 0; k < 5 && !stale; k++) stale = maps[k] != md.maps[k] || (maps[k] && maps[k]->GetCpuRevision() != md.mapRevisions[k]);
				if (!stale) stale = md.textureEpoch != textureEpoch;     // (a texture forgotten: its group, its baseMap may have been it)
			}
			if (stale)
			{
				md = MeshDraw();
				md.material = material; md.geometry = rm->Geometry; md.instanced = instancedComponent;
				md.materialId = material->GetInternalID(); md.geometryId = rm->Geometry->GetInstanceID();
				md.textureEpoch = textureEpoch;
				md.gm = dynamic_cast<GenericShaderMaterial*>(material);
				md.cm = md.gm ? nullptr : dynamic_cast<CustomShaderMaterial*>(material);
				md.skybox = md.gm ? md.gm->GetSkyboxMap() : nullptr;
				if (md.cm && md.cm->GetSurfaceSource().empty()) md.cm = nullptr;      // (a custom material without the renderer's surface: not drawn)
				// (PYROS_RENDERER_SKIP=<text>: materials whose shader file names it not drawn - to measure what one costs)
				static const char* skip = getenv("PYROS_RENDERER_SKIP");
				if (md.cm && skip && md.cm->GetShaderFile().find(skip) != std::string::npos) md.cm = nullptr;
				md.gpu = (md.gm || md.cm) ? MeshFor(rm->Geometry) : nullptr;
				md.content = ContentRevision(rm->Geometry);
				md.geometryRevision = rm->Geometry->buffersRevision;
				md.transparent = Blended(material); md.cull = (uint32)material->GetCullFace();
				md.sided = md.cull == CullFace::DoubleSided && md.gpu && SidedFor(rm->Geometry, md.gpu);
				if (md.cm)
				{
					md.surfaceRevision = md.cm->GetSurfaceRevision();
					md.surface = SurfaceFor(md.cm, md.surfaceHash);
					// (a material with a vertex stage of its own moves its vertices - the sea's sheet follows the eye: its
					// bounds say nothing of where it is drawn)
					md.movesItself = md.surface && md.surface->vertex;
				}
				if (md.gm)
				{
					Texture* const maps[5] = { md.gm->GetColorMap(), md.gm->GetNormalMap(), md.gm->GetMetallicRoughnessMap(), md.gm->GetEmissionMap(), md.gm->GetWearMap() ? md.gm->GetWearMap() : md.gm->GetDisplacementMap() };
					for (int k = 0; k < 5; k++) { md.maps[k] = maps[k]; md.mapRevisions[k] = maps[k] ? maps[k]->GetCpuRevision() : 0; }
					md.impostor = (md.gm->GetOptions() & ShaderUsage::Impostor) != 0 && md.gm->GetImpostor().w > 0.f;     // (an instanced set's, or one object's - a far level of detail)
					md.alphaCut = (md.gm->GetOptions() & ShaderUsage::AlphaTest) != 0 && maps[0] != nullptr && !md.impostor;     // (an impostor cuts in its own stage)
					// (its colours per vertex - a sprite's tint; and how it blends where it is see-through: added, premultiplied, or over)
					md.vertexColor = (md.gm->GetOptions() & ShaderUsage::VertexColor) != 0;
					const uint32 sf = md.gm->GetBlendingSFactor(), df = md.gm->GetBlendingDFactor();
					// (and multiplied - grime on a wall, a puddle's dark rim: the colour under it times the decal's. Taken as alpha, its
					// white - which leaves what is under it as it was - was laid on as white: whole facades and roads)
					const bool multiply = (sf == BlendFunc::Dst_Color && df == BlendFunc::Zero) || (sf == BlendFunc::Zero && df == BlendFunc::Src_Color);
					md.blend = (uint8)(multiply ? gfx::Blend::Multiply : df == BlendFunc::One ? gfx::Blend::Additive : sf == BlendFunc::One && df == BlendFunc::One_Minus_Src_Alpha ? gfx::Blend::PremultipliedAlpha : gfx::Blend::Alpha);
					if (md.alphaCut) { textureDeferred = false; md.baseMap = TextureFor(maps[0], true, white, true); md.texturesPending = textureDeferred; }
				}
			}
			if (md.skybox) { skyboxSource = md.skybox; continue; }     // (the scene's background, by direction: not its mesh)
			// (its bytes changed in place - a sprite's next frame: its GPU copy made again)
			if (md.gpu) { const uint64 c = ContentRevision(rm->Geometry); if (c != md.content) { md.gpu = MeshFor(rm->Geometry); md.content = c; md.placeKnown = false; if (md.gpu && md.cull == CullFace::DoubleSided) SidedFor(rm->Geometry, md.gpu); } md.contentSeenAt = contentScan; }
			if (!md.gpu || (md.cm && !md.surface)) continue;
			DrawItem it;
			it.mesh = rm; it.material = md.gm; it.custom = md.cm; it.movesItself = md.movesItself; it.mayDiscard = md.surface && md.surface->mayDiscard;
			it.vertexColor = md.vertexColor && md.gm; it.sortOrder = rc->GetSortOrder(); it.lensCut = rc->screenLensCut;
			it.gpu = md.gpu;
			it.sided = md.sided && md.gpu->sided && md.gpu->sidedCount > 0;
			const bool placeKept = placeSame && md.placeKnown;     // (and its geometry's bounds not changed since)
			it.model = placeKept ? md.model : ownerWorld * rm->Pivot;
			// (its matrix last frame, where it was drawn then: its move on screen)
			it.previousModel = md.modelFrame + 1 == frameNumber ? md.lastModel : it.model;
			// (one whose turning is not to be blurred: as it is now, where its object stood then)
			const Vec3 place = ownerWorld.GetTranslation();
			if (!rc->spinBlur && md.modelFrame + 1 == frameNumber)
			{
				it.previousModel = it.model;
				it.previousModel.m[12] += md.lastPlace.x - place.x; it.previousModel.m[13] += md.lastPlace.y - place.y; it.previousModel.m[14] += md.lastPlace.z - place.z;
			}
			md.lastPlace = place;
			for (int k = 0; k < 16 && !it.moved; k++) it.moved = it.previousModel.m[k] != it.model.m[k];
			md.lastModel = it.model; md.modelFrame = frameNumber;
			if (instancedComponent)
			{
				RenderingInstancedComponent* ic = static_cast<RenderingInstancedComponent*>(rc);
				InstancesGpu* inst = InstancesFor(ic, it.gpu);
				if (!inst) continue;
				it.instances = inst->buffer; it.instanceSerial = inst->serial; it.instanceSet = inst->set; it.instanceAll = inst->count;
				it.instanceCount = std::min(ic->InstancesToDraw(), inst->count);
				if (it.instanceCount == 0) continue;
				WorldSphere(inst->center, inst->radius, it.model, it.center, it.radius);
				// (how it is drawn now: its instances grown - a thinned layer's - and faded with distance; and thinned here,
				// where it says to, by how far its nearest point is - fewer, each grown to cover the ground the others did)
				Vec2 grow = ic->GrowthToDraw();
				f32 thinKeep = 1.f;
				// (PYROS_INSTANCE_SHAPE=0: every instance drawn as it is - to compare)
				static const bool shaping = !(getenv("PYROS_INSTANCE_SHAPE") && getenv("PYROS_INSTANCE_SHAPE")[0] == '0');
				if (shaping && ic->thinTo > ic->thinFrom)
				{
					const f32 d = std::max(0.f, (it.center - eye).magnitude() - it.radius);
					const f32 t = std::min(std::max((d - ic->thinFrom) / (ic->thinTo - ic->thinFrom), 0.f), 1.f);
					const f32 keep = 1.f + (std::max(ic->thinLeast, 0.02f) - 1.f) * t * t * (3.f - 2.f * t);
					thinKeep = keep;
					it.instanceCount = std::max(1u, std::min(it.instanceCount, (uint32)std::ceil(it.instanceCount * keep)));
					const f32 area = 1.f / keep;
					grow = Vec2(grow.x * powf(area, 0.75f), grow.y * powf(area, 0.25f));
				}
				// (the count its owner asked for, to a fraction - a foliage block thinning and fading with distance,
				// SetInstanceKeep: the last of them dissolving rather than dropping out, block by block)
				if (shaping && ic->KeepToDraw() > 0.f && inst->count > 0 && ic->KeepToDraw() < (f32)inst->count)
					thinKeep = std::min(thinKeep, ic->KeepToDraw() / (f32)inst->count);
				if (shaping)
				{
					// (grown, two halves; and how much of it is kept - its last ones dissolving, not dropped: instancing.glsl)
					it.shape[0] = PackHalves(grow.x, grow.y); it.shape[1] = std::max(thinKeep, 0.001f);
					it.fades = thinKeep < 0.999f || ic->fadeIn.y > ic->fadeIn.x || ic->fadeOut.y > ic->fadeOut.x;
					it.shape[2] = PackHalves(ic->fadeIn.x, ic->fadeIn.y); it.shape[3] = PackHalves(ic->fadeOut.x, ic->fadeOut.y);
					// (all of it faded away - nearer than its fade in begins, or further than its fade out ends: not drawn)
					if (ic->fadeIn.y > ic->fadeIn.x && (it.center - eye).magnitude() + it.radius < ic->fadeIn.x) continue;
					if (ic->fadeOut.y > ic->fadeOut.x && (it.center - eye).magnitude() - it.radius > ic->fadeOut.y) continue;
				}
			}
			else if (placeKept) { it.center = md.center; it.radius = md.radius; }
			else
			{
				WorldSphere(it.gpu->center, it.gpu->radius, it.model, it.center, it.radius);
				md.placeKnown = true; md.ownerWorld = ownerWorld; md.pivot = rm->Pivot; md.model = it.model; md.center = it.center; md.radius = it.radius;
			}
			it.distance = (it.center - eye).magnitude();
			// Component and material both: paint/decals on a casting tile used to
			// cast from a few mm of lift and draw black contact rims under every line.
			it.caster = rc->IsCastingShadows() && material->IsCastingShadows();
			if (!md.movesItself && !needed(it.center, it.radius, it.caster && !md.impostor)) continue;
			// (smaller on screen than a pixel or two - a box of rounds on a floor across the town, a door's knob 80 m off: a
			// quarter of a town's items, each a draw in every pass, for nothing that can be seen; its shadow as small)
			if (smallCullAngle > 0.f && !md.movesItself && !instancedComponent && it.radius < it.distance * smallCullAngle) continue;
			// (what the passes take of its material: read here, while the scene is still, not as they are recorded - once it is known to be wanted: most that come this far are not)
			if (md.gm)
			{
				const Vec2 uvScale = md.gm->GetUVScale(), uvOffset = md.gm->GetUVOffset();
				it.uv[0] = uvScale.x; it.uv[1] = uvScale.y; it.uv[2] = uvOffset.x; it.uv[3] = uvOffset.y;
				it.alphaCutoff = md.gm->GetAlphaCutoff();
				const uint32 o = md.gm->GetOptions();
				it.alphaTestOption = (o & ShaderUsage::AlphaTest) != 0; it.textRendering = (o & ShaderUsage::TextRendering) != 0;
				const Vec4 w = md.gm->GetWind(); it.wind[0] = w.x; it.wind[1] = w.y; it.wind[2] = w.z; it.wind[3] = w.w;
				it.impostorData = md.gm->GetImpostor();
			}
			else if (md.cm) it.customCull = (uint8)(md.sided ? (uint32)CullFace::BackFace : (uint32)md.cm->GetCullFace());
			{
				const Vec3 place = owner->GetDrawWorldPosition();
				it.sortDepth = view.orthographic ? (place - eye).dotProduct(sortForward) : (place - eye).dotProduct(place - eye);
			}
			it.transparent = md.transparent;
			it.alphaCut = md.alphaCut;
			it.cull = it.sided ? (uint8)CullFace::DoubleSided : md.cm ? it.customCull : (uint8)md.cull;     // (sided: its faces are both there)
			if (it.alphaCut) it.baseMap = md.baseMap;     // (the shadow's cut, and the depth prepass's)
			it.impostor = md.impostor;
			it.lodLevel = rm->LodLevel;
			{
				const std::unordered_map<RenderingMesh*, InstanceLodPick>::const_iterator p = instancedComponent && !instanceLodPicks.empty() ? instanceLodPicks.find(rm) : instanceLodPicks.end();
				if (p != instanceLodPicks.end() && instancedComponent)
				{
					it.instanceLod = p->second.range;
					it.fades = true;                            // (its crossfade cut in the cut pass and the prepass)
					if (!p->second.caster) it.caster = false;     // (the shadow: the block's own level's, whole)
				}
			}
			if (it.impostor) it.caster = false;     // (a far tree's picture: its shadow would be its quad's)
			{
				const std::unordered_map<RenderingMesh*, f32>::const_iterator f = lodFades.empty() ? lodFades.end() : lodFades.find(rm);
				// (a level mid crossfade: drawn as the alpha-cut are - its cut, then its light at that depth - opaque, plain
				// materials only: the rest switch as before)
				// (an instanced set dissolving plants - thinned, or past their fade: drawn as the alpha-cut are, so the cut and
				// the prepass discard the same pixels)
				// (and what is round the eye - a cockpit, a gun: its panels lie one behind another, two and three deep over half
				// the picture. Its depth alone first, each pixel of it is lit once)
				it.roundEye = it.radius < 6.f && it.distance - it.radius < 1.5f && md.gm && !md.transparent && !md.impostor && !instancedComponent && !md.movesItself && !secondaryView;
				if ((it.fades || it.roundEye) && md.gm && !md.transparent && !md.impostor)
				{
					if (!it.baseMap) it.baseMap = white;
					// (its pipelines made again where they were made before it first faded - without the cut ones)
					if (!md.wantsCut && md.pipeline && !md.cut) { md.group = gfx::BindGroup(); md.pipeline = gfx::Pipeline(); md.pipelineInstanced = gfx::Pipeline(); }
					md.wantsCut = true;
				}
				if (f != lodFades.end() && md.impostor)
					it.lodFade = f->second;     // (an impostor: its own stages dither - impostordepth.frag, surface.frag)
				else if (f != lodFades.end() && md.gm && !md.transparent && !it.skinned && !instancedComponent)
				{
					it.lodFade = f->second;
					if (!it.baseMap) it.baseMap = white;
					md.wantsCut = true;
					if (it.lodFade < 0.f) it.caster = false;     // (the shadow: the going level's, whole)
				}
			}
			it.visible = true;
			// (posed by its bones: this frame's into the palette)
			{
				// (or another's: a palette shared by many meshes - RenderingMesh::BonesFrom - sent once, each reading it)
				const RenderingMesh* from = rm->BonesFrom ? rm->BonesFrom : rm;
				const std::vector<Matrix> &bones = from->BonesToDraw();
				if (!bones.empty() && it.gpu->skin && !instancedComponent)
				{
					const std::unordered_map<const RenderingMesh*, uint32>::const_iterator sent = rm->BonesFrom ? sharedBoneBase.find(from) : sharedBoneBase.end();
					if (sent != sharedBoneBase.end()) { it.skinned = true; it.boneBase = sent->second; }
					else if (rm->BonesFrom && from->HashToDraw() && (it.boneBase = KeepBones(from->HashToDraw(), bones)) != 0)
					{
						it.skinned = true;
						sharedBoneBase[from] = it.boneBase;
					}
					else if (boneScratch.size() + bones.size() <= kMaxBones)
					{
						it.skinned = true;
						it.boneBase = (uint32)((frameNumber % kFramesInFlight) * kMaxBones + boneScratch.size());
						boneScratch.insert(boneScratch.end(), bones.begin(), bones.end());
						if (rm->BonesFrom) sharedBoneBase[from] = it.boneBase;
					}
					else if (!warnedBones) { warnedBones = true; fprintf(stderr, "[renderer] more than %u bones in a frame: the rest drawn unposed\n", kMaxBones); }
				}
				// (its pipeline is chosen posed or not: chosen again where that changed)
				if (it.skinned != md.skinnedPipeline) { md.group = gfx::BindGroup(); md.pipeline = gfx::Pipeline(); md.pipelineInstanced = gfx::Pipeline(); }
				md.skinnedPipeline = it.skinned;
			}
			// (a crossfade's levels: posed ones switch at once - the coming one not drawn; the coming one casts no shadow,
			// the going one does; and the cut pipelines made where the crossfade is the first to want them)
			if (it.lodFade != 0.f)
			{
				if (it.skinned) { if (it.lodFade < 0.f) continue; it.lodFade = 0.f; }
				else if (md.wantsCut && !md.cut && md.pipeline) { md.group = gfx::BindGroup(); md.pipeline = gfx::Pipeline(); md.pipelineInstanced = gfx::Pipeline(); }
			}
			if (cullingOn && !md.movesItself) for (const Vec4 &p : cullPlanes)
				if (p.x * it.center.x + p.y * it.center.y + p.z * it.center.z + p.w < -it.radius) { it.visible = false; break; }
			// (a view that is a small blurred picture - a reflection probe's: what would be a few of its pixels, not drawn)
			if (smallestDrawn > 0.f && it.visible && !md.movesItself && it.radius > 0.f && it.radius < smallestDrawn * eye.distance(it.center)) it.visible = false;
			// (a shadow alone - GenericShaderMaterial::SetShadowOnly: a caster as one out of sight is, never drawn to be seen)
			if (md.gm && md.gm->IsShadowOnly()) { it.visible = false; if (!it.caster) continue; }
			// (seen: what poses itself only while it is seen - a skinned body, WasSeenRecently - is told so. Lost when the old
			// renderer went, every bot the game animates only in sight stood in whatever pose it last had, or its bind pose)
			if (it.visible && rm->renderingComponent) rm->renderingComponent->MarkSeen();
			// (a custom material's group asked for again each frame it is seen: its textures can change under it - a sampler
			// added from a script, an FFT sea's - and asking is what writes a float texture's new data. Made once, the sea
			// drew its first group's white placeholders - its swell 1 m everywhere, the water stood 1.75 m high)
			if (it.visible && md.group && md.cm && md.pipeline) md.group = CustomGroupFor(md.cm, md.surface, md.pipeline);
			// (made with a fallback for a map that was past the frame's budget: made again, while there is budget, until it has them all)
			// (a caster out of sight too - its cut picture is its shadow's: a shadow-only tree card with the white stand-in cast a square)
			if ((it.visible || it.caster) && md.texturesPending && md.gm && textureMsThisFrame < std::max(4.0, TextureBudget()))
			{
				md.texturesPending = false;
				textureDeferred = false;
				if (md.alphaCut) md.baseMap = TextureFor(md.maps[0], true, white, true);
				if (md.group) md.group = gfx::BindGroup();
				if (textureDeferred) md.texturesPending = true;
			}
			// (a SceneView's picture changed since its group was made, and it shows one: the group made again)
			if (md.group && !md.cm && md.viewTexGen != g_viewTexGen.load())
			{
				md.viewTexGen = g_viewTexGen.load();
				bool shows = false;
				for (Texture* t : md.maps) if (t && ViewTextures().count(t)) shows = true;
				if (shows) md.group = gfx::BindGroup();
			}
			// (its pipelines and bind group: made once, the group once the pipeline is ready)
			if (it.visible && !md.group)
			{
				if (md.cm)
				{
					CustomKey key; key.surface = md.surfaceHash; key.cull = (uint8)(md.sided ? (uint32)CullFace::BackFace : md.cull);
					key.blend = (uint8)(md.transparent ? gfx::Blend::Alpha : gfx::Blend::Opaque); key.instanced = instancedComponent ? 1 : 0;
					key.skinned = it.skinned ? 1 : 0;
					md.pipeline = CustomPipeline(key, md.surface);
					if (!instancedComponent && !md.transparent && !it.skinned) { CustomKey ik = key; ik.instanced = 1; md.pipelineInstanced = CustomPipeline(ik, md.surface); }
					if (device->PipelineReady(md.pipeline)) md.group = CustomGroupFor(md.cm, md.surface, md.pipeline);
				}
				else
				{
					PipelineKey key;
					key.cull = (uint8)(md.sided ? (uint32)CullFace::BackFace : md.cull);     // (faces back to back: each seen from its own side - SidedFor)
					key.blend = md.transparent ? md.blend : (uint8)gfx::Blend::Opaque;
					key.instanced = instancedComponent ? 1 : 0;
					key.skinned = it.skinned ? 1 : 0;
					key.vertexColor = md.vertexColor && !it.skinned ? 1 : 0;     // (instanced too: a foliage layer's tufts, coloured blade by blade - white without)
					key.impostor = md.impostor ? 1 : 0;
					// (a field's blades: lit by a program of their own - PYROS_GRASS_LIGHT=0: as every surface, to compare. One
					// whose picture is cut by its alpha only where the cut is a draw of its own: this one has none)
					static const bool grassWanted = !(getenv("PYROS_GRASS_LIGHT") && getenv("PYROS_GRASS_LIGHT")[0] == '0');
					const bool grass = grassWanted && md.gm && md.gm->GetWind().w > 0.f && !md.gm->GetNormalMap() && !md.transparent && !md.impostor && !it.skinned
						&& (md.gm->GetOptions() & (ShaderUsage::Diffuse | ShaderUsage::PBR));
					key.grass = grass && !md.alphaCut ? 1 : 0;
					md.pipeline = SurfacePipeline(key);
					if (!instancedComponent && !md.transparent && !it.skinned && !key.vertexColor) { PipelineKey ik = key; ik.instanced = 1; md.pipelineInstanced = SurfacePipeline(ik); }
					// (alpha-cut and opaque: its two draws as well - its cut, then its light at that depth. And a posed one round the
					// eye: a car bent by a crash is posed by its bones, all of it - without them its cockpit was lit three times over)
					md.plain = md.pipeline; md.plainInstanced = md.pipelineInstanced; md.cut = gfx::Pipeline(); md.cutInstanced = gfx::Pipeline();
					if ((md.alphaCut || md.wantsCut) && !md.transparent && !(it.skinned && md.alphaCut))
					{
						PipelineKey ck = key; ck.cut = 1; md.cut = SurfacePipeline(ck);
						PipelineKey lk = key; lk.cut = 2; lk.grass = grass ? 1 : 0; md.pipeline = SurfacePipeline(lk);
						if (md.plainInstanced) { ck.instanced = lk.instanced = 1; md.cutInstanced = SurfacePipeline(ck); md.pipelineInstanced = SurfacePipeline(lk); }
					}
					if (device->PipelineReady(md.plain))
					{
						textureDeferred = false;
						const std::array<gfx::Texture, 5> maps = { TextureFor(md.maps[0], true, white, true), TextureFor(md.maps[1], false, flatNormal, true),
							TextureFor(md.maps[2], false, white, true), TextureFor(md.maps[3], true, white, true), TextureFor(md.maps[4], false, white, true) };
						md.group = SurfaceGroupFor(md.plain, maps);
						if (textureDeferred) md.texturesPending = true;     // (a map past the frame's budget: its fallback for now)
					}
				}
			}
			// (cut by its picture's alpha - leaves, an impostor's far trees - and that picture not made yet: not drawn till it is.
			// With the white stand-in, each was a white card)
			// (counted: drawn with a stand-in for a map not made yet, or held back till it is - PendingDraws, a bake waits)
			if (it.visible && md.texturesPending) texturesHeld++;
			if (md.texturesPending && (md.alphaCut || md.impostor) && md.maps[0])
			{
				std::map<std::pair<Texture*, bool>, TextureGpu>::const_iterator b = textures.find(std::make_pair(md.maps[0], true));
				if (b == textures.end() || !b->second.texture) continue;
			}
			if (md.impostor) { it.baseMap = TextureFor(md.maps[0], true, white, true); it.impostorNormal = TextureFor(md.maps[1], false, flatNormal, true); }     // (what its prepass cuts by)
			it.pipeline = md.pipeline; it.pipelineInstanced = md.pipelineInstanced; it.group = md.group;
			// (nothing to cut, not dissolving now, and not round the eye - its two draws made for a crossfade that is over: its
			// one. Left on the two, every mesh that had faded once between its levels was drawn twice from then on)
			if (md.cut && !md.alphaCut && !it.fades && it.lodFade == 0.f && !it.roundEye) { it.pipeline = md.plain; it.pipelineInstanced = md.plainInstanced; }
			else if (md.cut)
			{
				// (its two draws once all of theirs are ready - until then the one, with the cut in it)
				if (device->PipelineReady(md.cut) && device->PipelineReady(md.pipeline)) { it.cutPipeline = md.cut; it.cutPipelineInstanced = md.cutInstanced; it.plain = md.plain; it.plainInstanced = md.plainInstanced; }
				else { it.pipeline = md.plain; it.pipelineInstanced = md.plainInstanced; }
				if (it.cutPipeline && md.pipelineInstanced && !(device->PipelineReady(md.cutInstanced) && device->PipelineReady(md.pipelineInstanced))) { it.pipelineInstanced = gfx::Pipeline(); it.cutPipelineInstanced = gfx::Pipeline(); }
			}
			items.push_back(it);
		}
		FrameProfiler::Instance().End();
		// (how many meshes were looked at, how many passed over before anything else of them was, how many drawn)
		FrameProfiler::Instance().Counter("G.Listed", (f64)listedCount); FrameProfiler::Instance().Counter("G.PassedOver", (f64)passedOver);
		FrameProfiler::Instance().Counter("G.ItemsMade", (f64)items.size());
		HideOccluded(scene, view, ProjectionFor(view));
		FrameProfiler::Instance().Begin("G.Tail");
		// The big instanced sets seen: culled on the GPU (RecordInstanceCull) - their buffers for this frame in flight
		if (device->PipelineReady(instanceCullPipeline))
		{
			const uint32 cslot = (uint32)(frameNumber % kFramesInFlight);
			// (what the solid things hide, by tiles: as many as the picture has)
			{
				const uint32 tx = (targetWidth + kDepthTile - 1) / kDepthTile, ty = (targetHeight + kDepthTile - 1) / kDepthTile;
				const uint64 bytes = 80 + (uint64)std::max(1u, tx) * std::max(1u, ty) * 4;
				if (!depthTiles || bytes > depthTilesBytes)
				{
					if (depthTiles) device->Destroy(depthTiles);
					if (depthTilesGroup) { device->Destroy(depthTilesGroup); depthTilesGroup = gfx::BindGroup(); }
					gfx::BufferDesc b; b.size = bytes; b.usage = gfx::BufStorage; b.memory = gfx::Memory::GpuOnly; b.debugName = "Renderer.DepthTiles";
					depthTiles = device->CreateBuffer(b); depthTilesBytes = bytes;
				}
			}
			for (DrawItem &x : items)
			{
				if (!x.visible || !x.instances || (x.instanceCount < kCullInstances && x.instanceLod.w <= 0.f) || x.skinned) continue;
				// (by the set, not the buffer it is in now: one that keeps changing goes round a few)
				x.cullKey = ((uint64)x.instanceSet << 32) ^ (uint64)(uintptr_t)x.gpu;
				InstanceCull &ic = instanceCulls[x.cullKey];
				ic.seen = frameNumber;
				if (ic.capacity < x.instanceCount)
				{
					// (room to grow, up to all the set has: how many are drawn goes up by a few every frame as the eye comes nearer.
					// Made to fit, each was made again each time - 100 buffers a frame in a race, 2.8 GB in 24 s)
					// By powers of two, so what one set has done with serves the next: sets come into view and go all round a lap
					uint32 room = 64; while (room < x.instanceCount) room *= 2;
					SpareCull(ic);
					for (size_t k = 0; k < cullSpares.size(); k++)
						if (cullSpares[k].capacity == room && cullSpares[k].seen + kFramesInFlight < frameNumber)
						{
							for (uint32 f = 0; f < kFramesInFlight; f++) { ic.visible[f] = cullSpares[k].visible[f]; ic.args[f] = cullSpares[k].args[f]; }
							cullSpares[k] = cullSpares.back(); cullSpares.pop_back();
							break;
						}
					if (!ic.visible[0]) for (uint32 k = 0; k < kFramesInFlight; k++)
					{
						gfx::BufferDesc b; b.memory = gfx::Memory::GpuOnly;
						b.size = (uint64)room * 80; b.usage = gfx::BufStorage | gfx::BufVertex; b.debugName = "Renderer.CulledInstances";
						ic.visible[k] = device->CreateBuffer(b);
						b.size = 256; b.usage = gfx::BufStorage | gfx::BufIndirect; b.debugName = "Renderer.CulledArgs";
						ic.args[k] = device->CreateBuffer(b);
					}
					ic.capacity = room;
				}
				// (its stream made again since this slot's group was bound - a set whose instances a script moves: the
				// device gave the new buffer the old one's id, so the key matched and the group read the destroyed buffer.
				// Every piece of track debris laid after the first frame of a race was never drawn)
				if (ic.group[cslot] && (ic.boundSerial[cslot] != x.instanceSerial || ic.boundTiles[cslot] != depthTiles.id)) { device->Destroy(ic.group[cslot]); ic.group[cslot] = gfx::BindGroup(); }
				if (!ic.group[cslot])
				{
					ic.boundSerial[cslot] = x.instanceSerial;
					ic.boundTiles[cslot] = depthTiles.id;
					gfx::Device::BindGroupEntry e[4];
					e[3].binding = 4; e[3].buffer = depthTiles; e[3].size = depthTilesBytes;
					e[0].binding = 1; e[0].buffer = x.instances; e[0].size = (uint64)x.instanceAll * 80;
					e[1].binding = 2; e[1].buffer = ic.visible[cslot]; e[1].size = (uint64)ic.capacity * 80;
					e[2].binding = 3; e[2].buffer = ic.args[cslot]; e[2].size = 20;
					ic.group[cslot] = device->CreateBindGroup(instanceCullPipeline, e, 4);
				}
				x.cullVisible = ic.visible[cslot]; x.cullArgs = ic.args[cslot];
				// (past where the set fades out with distance - its shape's fade-out, two halves: from, to)
				uint32 bits; memcpy(&bits, &x.shape[3], 4);
				const f32 fadeFrom = HalfToFloat((uint16)(bits & 0xFFFF)), fadeTo = HalfToFloat((uint16)(bits >> 16));
				x.cullFade = fadeTo > fadeFrom ? fadeTo : 0.f;
			}
			// (how many instances the GPU tests: once a level listed - work its passes' times do not show)
			uint64 tested = 0; for (const DrawItem &x : items) if (x.cullArgs) tested += x.instanceCount;
			FrameProfiler::Instance().Counter("G.InstancesTested", (f64)tested);
			// (the sets no longer seen, let go a few seconds on: one at the edge of the view comes and goes)
			for (std::unordered_map<uint64, InstanceCull>::iterator c = instanceCulls.begin(); c != instanceCulls.end();)
				if (c->second.seen + 240 < frameNumber) { SpareCull(c->second); c = instanceCulls.erase(c); }
				else ++c;
			// (and those no set has wanted for long: gone)
			for (size_t k = 0; k < cullSpares.size();)
				if (cullSpares[k].seen + 1800 < frameNumber)
				{
					for (uint32 f = 0; f < kFramesInFlight; f++) { device->Destroy(cullSpares[k].visible[f]); device->Destroy(cullSpares[k].args[f]); }
					cullSpares[k] = cullSpares.back(); cullSpares.pop_back();
				}
				else k++;
		}
		notDrawnYet = 0;
		for (const DrawItem &x : items) if (x.visible && !x.group) notDrawnYet++;     // (its pipeline still being made: not drawn this frame)
		notDrawnYet += texturesHeld;     // (and those whose maps were not all made: the oak's leaves, black in 58 of an impostor bake's 64 views)
		sceneDepth = SceneDepthReady(!view.orthographic);
		// (what had its depth drawn ahead of its light, in one draw now - but for leaves, and what is mid crossfade, whose light
		// alone does not cut as the prepass did)
		if (sceneDepth) for (DrawItem &x : items) if (x.cutPipeline && !x.alphaCut && x.lodFade == 0.f)
		{
			x.pipeline = x.plain; x.pipelineInstanced = x.plainInstanced;
			x.cutPipeline = gfx::Pipeline(); x.cutPipelineInstanced = gfx::Pipeline();
		}
		for (uint32 i = 0; i < items.size(); i++)
		{
			// (text in the world: drawn unlit, as text - the characters' colours ride in its normals)
			if (items[i].visible && items[i].material && (items[i].material->GetOptions() & ShaderUsage::TextRendering)) { worldTextOrder.push_back(i); items[i].caster = false; continue; }
			if (items[i].visible && items[i].group) (items[i].transparent ? transparentOrder : opaqueOrder).push_back(i);
		}
		// Opaque by state - pipeline, then material, then mesh; transparent from the back to the front
		std::sort(opaqueOrder.begin(), opaqueOrder.end(), [&](uint32 a, uint32 b) {
			const DrawItem &x = items[a], &y = items[b];
			if (x.pipeline.id != y.pipeline.id) return x.pipeline.id < y.pipeline.id;
			if (x.group.id != y.group.id) return x.group.id < y.group.id;
			return x.gpu < y.gpu;
		});
		// As the old renderer ordered them (a 2D scene's layering is authored against it): by their components' sort order,
		// lower first, then far to near by their owners' places; at one place, the scene's later before its earlier - its
		// stable sort of (-order, depth), drawn backwards
		std::stable_sort(transparentOrder.begin(), transparentOrder.end(), [&](uint32 a, uint32 b) {
			if (items[a].sortOrder != items[b].sortOrder) return -items[a].sortOrder < -items[b].sortOrder;
			return items[a].sortDepth < items[b].sortDepth; });
		std::reverse(transparentOrder.begin(), transparentOrder.end());
		// This frame's bones, into its slot of the palette
		if (!boneScratch.empty()) device->Upload(bonePalette, (uint64)(frameNumber % kFramesInFlight) * kMaxBones * 64, boneScratch.data(), boneScratch.size() * 64);
		// The shadow casters by how they are drawn - instanced or not, alpha-cut by which map - then by mesh: a cascade's
		// casters of the same mesh one after another, drawn as one
		casterOrder.clear();
		for (uint32 i = 0; i < items.size(); i++) if (items[i].caster) casterOrder.push_back(i);
		std::sort(casterOrder.begin(), casterOrder.end(), [&](uint32 a, uint32 b) {
			const DrawItem &x = items[a], &y = items[b];
			if (!!x.instances != !!y.instances) return !x.instances;
			if (x.alphaCut != y.alphaCut) return !x.alphaCut;
			if (x.alphaCut && x.baseMap.id != y.baseMap.id) return x.baseMap.id < y.baseMap.id;
			return x.gpu < y.gpu;
		});
		std::sort(particleSystems.begin(), particleSystems.end(), [](const std::pair<f32, ParticleSystem*> &a, const std::pair<f32, ParticleSystem*> &b) { return a.first > b.first; });
		FrameProfiler::Instance().End();
	}

	gfx::Pipeline SceneRenderer::SurfacePipeline(const PipelineKey &key)
	{
		std::map<PipelineKey, gfx::Pipeline>::iterator i = surfacePipelines.find(key);
		if (i != surfacePipelines.end()) return i->second;
		PYROS_PROFILE_SCOPE("R.SurfacePipeline");
		gfx::GraphicsPipelineDesc p;
		p.vertex = key.impostor ? (key.instanced ? surfaceImpostorVS : surfaceImpostorPlainVS) : key.instanced ? (key.vertexColor ? surfaceInstColorVS : surfaceInstVS) : key.skinned ? surfaceSkinVS : key.vertexColor ? surfaceColorVS : surfaceVS;
		p.fragment = key.impostor ? surfaceImpostorFS : key.cut == 1 ? alphaCutFS : key.grass ? surfaceGrassFS : key.cut == 2 ? surfaceNoCutFS : surfaceFS;
		p.material = { { 0, gfx::BindingKind::Uniform, true, true, false, true }, { 1, gfx::BindingKind::StorageRead, false, true, false, true },
			{ 2, gfx::BindingKind::Texture2D, false, true }, { 3, gfx::BindingKind::Texture2D, false, true }, { 4, gfx::BindingKind::Texture2D, false, true },
			{ 5, gfx::BindingKind::Texture2D, false, true }, { 6, gfx::BindingKind::Sampler, false, true },
			{ 7, gfx::BindingKind::Uniform, false, true, false, true }, { 8, gfx::BindingKind::ShadowTexture, false, true }, { 9, gfx::BindingKind::ComparisonSampler, false, true },
			{ 10, gfx::BindingKind::Texture2D, false, true }, { 11, gfx::BindingKind::Texture2D, false, true },
			{ 12, gfx::BindingKind::Texture2D, false, true }, { 13, gfx::BindingKind::DepthTexture, false, true }, { 14, gfx::BindingKind::Sampler, false, true },
			{ 15, gfx::BindingKind::Texture2D, false, true }, { 16, gfx::BindingKind::Texture2D, false, true },
			{ 17, gfx::BindingKind::StorageRead, true, false },     // (the skinned's bones: every surface group has them)
			{ 18, gfx::BindingKind::Texture2D, false, true },     // (the height map: parallax)
			{ 19, gfx::BindingKind::Texture2D, false, true },     // (the reflection probes' atlas)
			{ 21, gfx::BindingKind::Texture2D, false, true }, { 22, gfx::BindingKind::UnfilteredTexture2D, false, true }, { 23, gfx::BindingKind::UnfilteredTexture2D, false, true },
			{ 24, gfx::BindingKind::Texture2D, false, true },     // (the DDGI's: 24-27 kept for the renderer's own)
			{ 25, gfx::BindingKind::Texture2D, false, true } };     // (a still water's planar reflection - sspr.vert)
		p.drawDataBytes = sizeof(DrawData);
		p.bindings = { { 0, (uint16_t)sizeof(Vertex), false } };
		p.attributes = { { 0, 0, gfx::Format::RGB32F, 0 }, { 1, 0, gfx::Format::RGB32F, 12 }, { 2, 0, gfx::Format::RG32F, 24 } };
		if (key.instanced) AddInstanceStream(p);
		if (key.skinned) { p.bindings.push_back({ 2, 32, false }); p.attributes.push_back({ 8, 2, gfx::Format::RGBA32F, 0 }); p.attributes.push_back({ 9, 2, gfx::Format::RGBA32F, 16 }); }
		if (key.vertexColor) { p.bindings.push_back({ 3, 16, false }); p.attributes.push_back({ 10, 3, gfx::Format::RGBA32F, 0 }); }     // (ColorsFor)
		p.cull = key.cull == CullFace::DoubleSided ? gfx::Cull::None : key.cull == CullFace::FrontFace ? gfx::Cull::Front : gfx::Cull::Back;
		p.frontCounterClockwise = true;
		p.depthTest = true; p.depthWrite = key.blend == (uint8)gfx::Blend::Opaque; p.depthCompare = gfx::Compare::GreaterEqual;
		p.colorCount = 1; p.colorFormats[0] = kHdrFormat; p.blend[0] = (gfx::Blend)key.blend;
		p.depthFormat = kDepthFormat; p.samples = kSceneSamples;
		p.debugName = "Renderer.Surface";
		// (an alpha-cut surface's two draws: its cut, depth alone; then its light where the cut left it - the same vertex
		// stage both times, so the depths are the same to the bit)
		if (key.cut == 1) { p.colorWrite = false; p.debugName = "Renderer.Surface (cut)"; }
		if (key.cut == 2) { p.depthWrite = false; p.depthCompare = gfx::Compare::Equal; p.debugName = "Renderer.Surface (lit at the cut)"; }
		gfx::Pipeline made = device->CreatePipeline(p);
		surfacePipelines[key] = made;
		return made;
	}

	void SceneRenderer::EnsureTargets(const uint32 outW, const uint32 outH)
	{
		PYROS_PROFILE_SCOPE("R.EnsureTargets");
		// (the scene's targets at the render scale's share of the view - the resolved picture, and what reads it, at the view's)
		const f32 scale = taaOn ? renderScale : 1.f;
		const uint32 width = std::max(1u, (uint32)std::lround(outW * scale)), height = std::max(1u, (uint32)std::lround(outH * scale));
		if (hdr && width == targetWidth && height == targetHeight && outW == outputWidth && outH == outputHeight) return;
		outputWidth = outW; outputHeight = outH;
		if (picture && !(picture == hdr)) device->Destroy(picture);
		picture = gfx::Texture();
		graph.Reset();
		if (overlayGroup) { device->Destroy(overlayGroup); overlayGroup = gfx::BindGroup(); }     // (it holds the prepass depth, made again)
		if (hdr) device->Destroy(hdr);
		if (hdrPrevious) device->Destroy(hdrPrevious);
		if (depth) device->Destroy(depth);
		if (msaaColor) device->Destroy(msaaColor);
		gfx::TextureDesc t; t.width = width; t.height = height;
		t.format = kHdrFormat; t.usage = gfx::TexColorTarget | gfx::TexSampled | gfx::TexCopySrc; t.debugName = "Renderer.HDR";     // (copied: last frame's, for the reflections)
		hdr = MakeTexture(t);
		if (width != outW || height != outH)
		{
			gfx::TextureDesc pt = t; pt.width = outW; pt.height = outH; pt.debugName = "Renderer.Picture";
			pt.usage = gfx::TexColorTarget | gfx::TexSampled | gfx::TexCopySrc | gfx::TexCopyDst;
			picture = MakeTexture(pt);
		}
		else picture = hdr;
		t.usage = gfx::TexSampled | gfx::TexCopySrc; t.debugName = "Renderer.HDRPrevious";
		hdrPrevious = MakeTexture(t);
		if (mirrorTex) device->Destroy(mirrorTex);
		if (mirrorDepth) device->Destroy(mirrorDepth);
		if (ssprGroup) { device->Destroy(ssprGroup); ssprGroup = gfx::BindGroup(); }
		{
			// (the picture's own size: at half, a mirrored box's edges came out in steps two pixels high)
			gfx::TextureDesc mt; mt.width = std::max(1u, width); mt.height = std::max(1u, height); mt.format = gfx::Format::RGBA16F;
			mt.usage = gfx::TexColorTarget | gfx::TexSampled; mt.debugName = "Renderer.MirrorPlane";
			mirrorTex = MakeTexture(mt);
			mt.format = gfx::Format::D32F; mt.usage = gfx::TexDepthTarget; mt.debugName = "Renderer.MirrorPlaneDepth";
			mirrorDepth = MakeTexture(mt);
		}
		hdrPreviousMade = false;
		t.usage = gfx::TexColorTarget | gfx::TexSampled;
		t.samples = kSceneSamples; t.transient = true;
		t.format = kHdrFormat; t.usage = gfx::TexColorTarget; t.debugName = "Renderer.SceneMSAA";
		msaaColor = MakeTexture(t);
		t.format = kDepthFormat; t.usage = gfx::TexDepthTarget; t.debugName = "Renderer.Depth";
		depth = MakeTexture(t);
		// The AO's targets, and every bind group that names them, made again at the new size
		for (gfx::Texture x : { prepassDepth, aoA, aoB, aoRT, rtReflectTex }) if (x) device->Destroy(x);
		aoRT = gfx::Texture(); rtReflectTex = gfx::Texture();
		if (rtReflectGroup) { device->Destroy(rtReflectGroup); rtReflectGroup = gfx::BindGroup(); }
		if (rtShadowGroup) { device->Destroy(rtShadowGroup); rtShadowGroup = gfx::BindGroup(); }
		for (gfx::BindGroup* g : { &sceneDepthGroup, &depthGroup, &depthTilesGroup, &gtaoGroup, &aoBlurGroupH, &aoBlurGroupV }) if (*g) { device->Destroy(*g); *g = gfx::BindGroup(); }
		for (std::map<std::array<uint32_t, 5>, gfx::BindGroup>::iterator i = surfaceGroups.begin(); i != surfaceGroups.end(); ++i) device->Destroy(i->second);
		surfaceGroups.clear();
		for (std::map<CustomShaderMaterial*, CustomGroup>::iterator i = customGroups.begin(); i != customGroups.end(); ++i) if (i->second.group) device->Destroy(i->second.group);
		customGroups.clear();
		for (std::map<CustomShaderMaterial*, CustomGroup>::iterator i = customPrepassGroups.begin(); i != customPrepassGroups.end(); ++i) if (i->second.group) device->Destroy(i->second.group);
		customPrepassGroups.clear();
		for (std::map<uint32_t, gfx::BindGroup>::iterator i = particleGroups.begin(); i != particleGroups.end(); ++i) device->Destroy(i->second);
		particleGroups.clear();
		// (and every mesh's copy of its group: chosen again - it named a group just let go, and the next frame drew with it)
		for (std::unordered_map<RenderingMesh*, MeshDraw>::iterator i = meshDraws.begin(); i != meshDraws.end(); ++i) i->second.group = gfx::BindGroup();
		for (DrawItem &it : items) it.group = gfx::BindGroup();
		gfx::TextureDesc a; a.width = width; a.height = height;
		a.format = kDepthFormat; a.usage = gfx::TexDepthTarget | gfx::TexSampled; a.debugName = "Renderer.PrepassDepth";
		prepassDepth = MakeTexture(a);
		a.width = std::max(1u, width / 2); a.height = std::max(1u, height / 2);
		a.format = gfx::Format::R8; a.usage = gfx::TexColorTarget | gfx::TexSampled; a.debugName = "Renderer.AO";
		aoA = MakeTexture(a);
		aoB = MakeTexture(a);
		// (the ray-traced shadows' - the AO and the sun's share, at the full size)
		if (RtShadows())
		{
			gfx::TextureDesc r; r.width = width; r.height = height; r.format = gfx::Format::RG8; r.usage = gfx::TexColorTarget | gfx::TexSampled; r.debugName = "Renderer.AOAndRTShadow";
			aoRT = MakeTexture(r);
		}
		if (RtReflections())
		{
			gfx::TextureDesc r; r.width = width; r.height = height; r.format = kHdrFormat; r.usage = gfx::TexColorTarget | gfx::TexSampled; r.debugName = "Renderer.RTReflections";
			rtReflectTex = MakeTexture(r);
		}
		// The bloom chain, from half the size down; and the groups that name it or the HDR target
		for (uint32 i = 0; i < kBloomLevels; i++)
		{
			if (bloom[i]) device->Destroy(bloom[i]);
			for (gfx::BindGroup* g : { &bloomDownGroup[i], &bloomUpGroup[i] }) if (*g) { device->Destroy(*g); *g = gfx::BindGroup(); }
			bloomW[i] = std::max(1u, outW >> (i + 1)); bloomH[i] = std::max(1u, outH >> (i + 1));
			gfx::TextureDesc bt; bt.width = bloomW[i]; bt.height = bloomH[i]; bt.format = BloomFormat(); bt.usage = gfx::TexColorTarget | gfx::TexSampled; bt.debugName = "Renderer.Bloom";
			bloom[i] = MakeTexture(bt);
		}
		for (gfx::BindGroup* g : { &lumGroup, &tonemapGroups[0], &tonemapGroups[1], &tonemapToDisplayGroups[0], &tonemapToDisplayGroups[1] }) if (*g) { device->Destroy(*g); *g = gfx::BindGroup(); }
		for (gfx::Texture &t : displayTex) if (t) { device->Destroy(t); t = gfx::Texture(); }     // (made again at the new size where asset effects want them)
		// The clouds' target, at half the size, and the sky's group that names it
		for (gfx::Texture &t : cloudTex) if (t) { device->Destroy(t); t = gfx::Texture(); }
		for (gfx::BindGroup* g : { &skyGroups[0], &skyGroups[1], &cloudsGroup[0], &cloudsGroup[1] }) if (*g) { device->Destroy(*g); *g = gfx::BindGroup(); }
		for (gfx::Texture &t : cloudTex)
		{
			gfx::TextureDesc ct; ct.width = std::max(1u, width / 2); ct.height = std::max(1u, height / 2); ct.format = gfx::Format::RGBA16F;
			ct.usage = gfx::TexColorTarget | gfx::TexSampled; ct.debugName = "Renderer.Clouds";
			t = MakeTexture(ct);
		}
		cloudHistory = false;     // (the new targets hold nothing to blend into)
		for (gfx::Texture &t : taaTex) if (t) { device->Destroy(t); t = gfx::Texture(); }
		if (fxaaGroup) { device->Destroy(fxaaGroup); fxaaGroup = gfx::BindGroup(); }
		for (gfx::BindGroup &g : taaGroups) if (g) { device->Destroy(g); g = gfx::BindGroup(); }
		if (postTex) device->Destroy(postTex);
		if (postGroup) { device->Destroy(postGroup); postGroup = gfx::BindGroup(); }
		for (gfx::Texture* t : { &smokeTex, &smokeReflectTex, &beamsTex }) if (*t) { device->Destroy(*t); *t = gfx::Texture(); }
		for (gfx::BindGroup* g : { &beamsGroup, &beamsCompositeGroup }) if (*g) { device->Destroy(*g); *g = gfx::BindGroup(); }
		for (gfx::BindGroup* g : { &smokeGroup, &smokeCompositeGroup }) if (*g) { device->Destroy(*g); *g = gfx::BindGroup(); }
		{
			gfx::TextureDesc st; st.width = std::max(1u, width / 2); st.height = std::max(1u, height / 2); st.format = gfx::Format::RGBA16F;
			st.usage = gfx::TexColorTarget | gfx::TexSampled; st.debugName = "Renderer.Smoke";
			smokeTex = MakeTexture(st);
			st.debugName = "Renderer.SmokeReflection";     // (the smoke along the mirrored rays, weighed by how much each surface mirrors)
			smokeReflectTex = MakeTexture(st);
			st.debugName = "Renderer.Beams";
			beamsTex = MakeTexture(st);
		}
		{
			gfx::TextureDesc pt; pt.width = width; pt.height = height; pt.format = kHdrFormat;
			pt.usage = gfx::TexColorTarget | gfx::TexSampled | gfx::TexCopySrc; pt.debugName = "Renderer.Post";
			postTex = MakeTexture(pt);
		}
		if (particleTex) device->Destroy(particleTex);
		if (particleCompositeGroup) { device->Destroy(particleCompositeGroup); particleCompositeGroup = gfx::BindGroup(); }
		{
			gfx::TextureDesc pt; pt.width = std::max(1u, width / 2); pt.height = std::max(1u, height / 2); pt.format = gfx::Format::RGBA16F;
			pt.usage = gfx::TexColorTarget | gfx::TexSampled; pt.debugName = "Renderer.HalfParticles";
			particleTex = MakeTexture(pt);
		}
		if (particleFullTex) device->Destroy(particleFullTex);
		if (particleFullCompositeGroup) { device->Destroy(particleFullCompositeGroup); particleFullCompositeGroup = gfx::BindGroup(); }
		{
			gfx::TextureDesc pt; pt.width = width; pt.height = height; pt.format = gfx::Format::RGBA16F;
			pt.usage = gfx::TexColorTarget | gfx::TexSampled; pt.debugName = "Renderer.Particles";
			particleFullTex = MakeTexture(pt);
		}
		if (velocityTex) device->Destroy(velocityTex);
		{
			gfx::TextureDesc vt; vt.width = width; vt.height = height; vt.format = gfx::Format::RG16F; vt.usage = gfx::TexColorTarget | gfx::TexSampled; vt.debugName = "Renderer.Velocity";
			velocityTex = MakeTexture(vt);
			graph.Transient(velocityTex); graph.Transient(aoB); graph.Transient(particleTex); graph.Transient(particleFullTex);     // (this frame's only)
		}
		for (gfx::Texture &t : taaTex)
		{
			gfx::TextureDesc tt; tt.width = outW; tt.height = outH; tt.format = kHdrFormat;     // (the resolved picture's size)
			tt.usage = gfx::TexColorTarget | gfx::TexSampled | gfx::TexCopySrc; tt.debugName = "Renderer.TemporalAA";
			t = MakeTexture(tt);
		}
		taaHistory = false;
		targetWidth = width; targetHeight = height;
	}

	// A geometry's vertex attribute, as its bytes are kept on the CPU: its own array, or - a geometry packed for the GPU
	// (a terrain tile) - its place in the interleaved buffer (kept on the CPU while the old device is off:
	// GeometryBuffer::CpuData)
	AttributeSource SceneRenderer::SourceOf(IGeometry* g, const char* name)
	{
		AttributeSource src;
		for (AttributeArray* aa : g->Attributes)
		{
			if (!aa) continue;
			for (VertexAttribute* va : aa->Attributes)
			{
				if (!va || va->Name != name) continue;
				src.count = va->DataLength;
				if (!va->Data.empty()) { src.base = &va->Data[0]; src.stride = va->byteSize; return src; }
				AttributeBuffer* ab = dynamic_cast<AttributeBuffer*>(aa);
				if (ab && ab->Buffer && ab->BufferOffset > 0 && ab->Buffer->CpuData.size() >= (size_t)ab->BufferOffset * va->DataLength)
				{
					// (its count as the buffer's size says, where the attribute was declared without one - a sprite's quads)
					if (src.count == 0) src.count = (uint32)(ab->Buffer->CpuData.size() / ab->BufferOffset);
					src.base = &ab->Buffer->CpuData[va->Offset]; src.stride = ab->BufferOffset; return src;
				}
				return src;
			}
		}
		return src;
	}
	// (or a primitive's own arrays - a terrain's distant pieces keep theirs there)
	uint64 SceneRenderer::ContentRevision(IGeometry* g)
	{
		uint64 key = (uint64)g->buffersRevision << 40;
		for (AttributeArray* aa : g->Attributes) if (aa) if (GeometryBuffer* b = aa->PackedBuffer()) key += (uint64)b->cpuRevision * 0x9E3779B1ull;
		if (g->IndexBuffer) key += (uint64)g->IndexBuffer->cpuRevision * 0x85EBCA77ull;
		return key;
	}

	void SceneRenderer::PrimitiveArrays(IGeometry* g, AttributeSource &pos, AttributeSource &nor, AttributeSource &uv)
	{
		if (pos.base) return;
		PrimitiveGeometry* pg = dynamic_cast<PrimitiveGeometry*>(g);
		if (!pg || pg->tVertex.empty()) return;
		pos.base = (const uchar*)pg->tVertex.data(); pos.stride = sizeof(Vec3); pos.count = (uint32)pg->tVertex.size();
		if (pg->tNormal.size() == pg->tVertex.size()) { nor.base = (const uchar*)pg->tNormal.data(); nor.stride = sizeof(Vec3); nor.count = pos.count; }
		if (pg->tTexcoord.size() == pg->tVertex.size()) { uv.base = (const uchar*)pg->tTexcoord.data(); uv.stride = sizeof(Vec2); uv.count = pos.count; }
	}
	// (the indices: the geometry's own, or its index buffer's bytes)
	void SceneRenderer::IndicesOf(IGeometry* g, const uint32* &data, size_t &count)
	{
		data = g->index.empty() ? nullptr : g->index.data();
		count = g->index.size();
		if (!data && g->IndexBuffer && !g->IndexBuffer->CpuData.empty())
		{
			data = (const uint32*)g->IndexBuffer->CpuData.data();
			count = g->IndexBuffer->CpuData.size() / sizeof(uint32);
		}
	}

	RenderingMesh* SceneRenderer::Pick(const View &view, const f32 x, const f32 y, f32* distance)
	{
		if (view.width == 0 || view.height == 0) return nullptr;
		// The pixel's ray: through the view's near plane and a point beyond (reversed Z: 1 the near, 0.5 further)
		const Matrix inv = (ProjectionFor(view) * view.cameraWorld.Inverse()).Inverse();
		const f32 nx = x / (f32)view.width * 2.f - 1.f, ny = 1.f - y / (f32)view.height * 2.f;
		auto unproject = [&](const f32 z) { const Vec4 p = inv * Vec4(nx, ny, z, 1.f); return Vec3(p.x / p.w, p.y / p.w, p.z / p.w); };
		const Vec3 origin = unproject(1.f), dir = (unproject(0.5f) - origin).normalize();
		RenderingMesh* best = nullptr; f32 bestT = 1e30f;
		static const bool debugPick = getenv("PYROS_RENDERER_PICK_DEBUG") != nullptr;     // (what each item did in the pick)
		if (debugPick) fprintf(stderr, "[pick] %.0f,%.0f of %ux%u: ray %.2f %.2f %.2f -> %.3f %.3f %.3f, %zu items\n", x, y, view.width, view.height, origin.x, origin.y, origin.z, dir.x, dir.y, dir.z, items.size());
		for (const DrawItem &it : items)
		{
			if (debugPick && it.mesh && it.mesh->renderingComponent && it.mesh->renderingComponent->GetOwner())
				fprintf(stderr, "[pick]   %s visible %d centre %.1f %.1f %.1f radius %.1f\n", it.mesh->renderingComponent->GetOwner()->GetName().c_str(), (int)it.visible, it.center.x, it.center.y, it.center.z, it.radius);
			if (!it.visible || !it.mesh || !it.mesh->Geometry) continue;
			// (its bounding sphere first: the ray must pass within it, nearer than the best yet)
			const Vec3 oc = it.center - origin;
			const f32 along = oc.dotProduct(dir), miss = oc.dotProduct(oc) - along * along;
			if (miss > it.radius * it.radius || along + it.radius < 0.f || along - it.radius > bestT) continue;
			AttributeSource pos = SourceOf(it.mesh->Geometry, "aPosition"), n, uv;
			PrimitiveArrays(it.mesh->Geometry, pos, n, uv);
			const uint32* index = nullptr; size_t count = 0;
			IndicesOf(it.mesh->Geometry, index, count);
			if (debugPick) fprintf(stderr, "[pick]     tested: positions %s (%u), %zu indices\n", pos.base ? "yes" : "none", pos.count, count);
			if (!pos.base || !index) continue;
			auto at = [&](const uint32 i) { Vec3 p; memcpy(&p, pos.base + (size_t)i * pos.stride, sizeof(Vec3)); const Vec4 w = it.model * Vec4(p.x, p.y, p.z, 1.f); return Vec3(w.x, w.y, w.z); };
			for (size_t k = 0; k + 2 < count; k += 3)
			{
				if (index[k] >= pos.count || index[k + 1] >= pos.count || index[k + 2] >= pos.count) continue;
				// (Moller-Trumbore, both faces)
				const Vec3 a = at(index[k]), e1 = at(index[k + 1]) - a, e2 = at(index[k + 2]) - a;
				const Vec3 p = dir.cross(e2);
				const f32 det = e1.dotProduct(p);
				if (std::fabs(det) < 1e-10f) continue;
				const f32 invDet = 1.f / det;
				const Vec3 s = origin - a;
				const f32 u = s.dotProduct(p) * invDet;
				if (u < 0.f || u > 1.f) continue;
				const Vec3 q = s.cross(e1);
				const f32 v = dir.dotProduct(q) * invDet;
				if (v < 0.f || u + v > 1.f) continue;
				const f32 t = e2.dotProduct(q) * invDet;
				if (t > 0.f && t < bestT) { bestT = t; best = it.mesh; }
			}
		}
		if (distance) *distance = bestT;
		return best;
	}

	void SceneRenderer::NoteBuffersWritten()
	{
		contentScan++;
		const uint64 now = GeometryBuffer::s_anyWritten.load(std::memory_order_acquire);
		if (now - writtenRead > GeometryBuffer::kWrittenRing) contentLostAt = contentScan;     // (more than the ring holds: none known as it was)
		else
			for (uint64 i = writtenRead; i < now; i++)
			{
				const std::unordered_map<GeometryBuffer*, std::vector<IGeometry*> >::const_iterator u = bufferUsers.find(GeometryBuffer::s_written[i % GeometryBuffer::kWrittenRing].load(std::memory_order_acquire));
				if (u == bufferUsers.end()) continue;
				for (IGeometry* g : u->second) { const std::unordered_map<IGeometry*, MeshGpu>::iterator m = meshes.find(g); if (m != meshes.end()) m->second.writtenAt = contentScan; }
			}
		writtenRead = now;
	}

	// A two-sided mesh whose faces come back to back - a tree's card made as two triangles on the same three corners, one
	// wound each way, each with its own picture, in a material that is two-sided all the same: drawn two-sided, the two lie
	// in one plane, and which of them a pixel shows is left to the last bit of two depths rounded apart - one way on one
	// GPU, pixel by pixel and frame by frame on another (NVIDIA's, on Vulkan: trees that flickered between a picture and
	// its mirror image, and lit a card's cut-away texels where the other picture had a leaf). Such a mesh is drawn
	// one-sided instead, each face seen from its own side, as it was made to be: from an index set of its own - every
	// triangle, and each that has no other at its back a second time, turned round, so that it is still seen from both
	// sides. True when the mesh has such faces (PYROS_RENDERER_SIDED=0: never - to compare; =log: said for each mesh).
	// A face at a triangle's back is found two ways: one on its own three corners, wound the other way; or one that
	// shares an edge with it, faces the other way in its plane and lies on its side of that edge - a card's two faces
	// are two quads, and the two are not always cut into triangles along the same diagonal (Spa's conifers: four tree
	// triangles in five had a back that the first test alone did not see, were taken for faces on their own and given a
	// second back - four layers in one plane, and the crowns that crawled in blocks as the camera moved).
	// The index set itself (out), from the mesh's own data alone - the same for every renderer: worked out once a mesh and
	// kept (SidedIndices), each renderer - the main view's, each mirror's - only uploading it. Worked out by each, the first
	// time each saw a mesh: 20-80 ms frames on the first lap, a mirror meeting a stretch of trees it had not seen.
	bool SceneRenderer::BuildSided(IGeometry* g, std::vector<uint32> &out)
	{
		out.clear();
		static const char* mode = getenv("PYROS_RENDERER_SIDED");
		AttributeSource pos = SourceOf(g, "aPosition"), nor = SourceOf(g, "aNormal"), uv = SourceOf(g, "aTexcoord");
		PrimitiveArrays(g, pos, nor, uv);
		const uint32* index = nullptr; size_t count = 0;
		IndicesOf(g, index, count);
		if (!pos.base || !index || count < 6) return false;
		PYROS_PROFILE_SCOPE("R.SidedFor");
		// (each vertex's place, as a number: two vertices at one point - a card's two faces have their own, for their own
		// texture coordinates - are one corner)
		struct Place { uint32 x, y, z; bool operator==(const Place &o) const { return x == o.x && y == o.y && z == o.z; } };
		struct PlaceHash { size_t operator()(const Place &p) const { uint64 h = p.x * 0x9E3779B97F4A7C15ull; h ^= (h >> 29) + p.y * 0xBF58476D1CE4E5B9ull; h ^= (h >> 31) + p.z * 0x94D049BB133111EBull; return (size_t)(h ^ (h >> 32)); } };
		std::vector<uint32> corner(pos.count);
		{
			std::unordered_map<Place, uint32, PlaceHash> places; places.reserve(pos.count);
			for (uint32 i = 0; i < pos.count; i++)
			{
				f32 p[3]; memcpy(p, pos.base + (size_t)i * pos.stride, sizeof(p));
				for (int k = 0; k < 3; k++) p[k] += 0.f;      // (-0 is 0)
				Place pl; memcpy(&pl, p, sizeof(pl));
				corner[i] = places.insert(std::make_pair(pl, (uint32)places.size())).first->second;
			}
		}
		// (each triangle's three corners in order, and which way round it goes through them: 1 or 2)
		const size_t triangles = count / 3;
		std::vector<uint8> way(triangles, 0);
		std::unordered_map<Place, uint8, PlaceHash> faces; faces.reserve(triangles);
		std::vector<Place> key(triangles);
		for (size_t t = 0; t < triangles; t++)
		{
			if (index[t * 3] >= pos.count || index[t * 3 + 1] >= pos.count || index[t * 3 + 2] >= pos.count) return false;
			uint32 a = corner[index[t * 3]], b = corner[index[t * 3 + 1]], c = corner[index[t * 3 + 2]];
			if (a == b || b == c || a == c) continue;      // (no face)
			bool even = true;
			if (a > b) { std::swap(a, b); even = !even; }
			if (b > c) { std::swap(b, c); even = !even; }
			if (a > b) { std::swap(a, b); even = !even; }
			key[t].x = a; key[t].y = b; key[t].z = c; way[t] = even ? 1 : 2;
			faces[key[t]] |= way[t];
		}
		// (which have a face at their back: 1 on their own corners, 2 across an edge)
		std::vector<uint8> backed(triangles, 0);
		size_t twins = 0;
		for (size_t t = 0; t < triangles; t++) if (way[t] && faces[key[t]] == 3) { backed[t] = 1; twins++; }
		if (twins < triangles)
		{
			// (every edge of the others, by its two corners: the triangles on one edge lie together once sorted)
			struct Edge { uint64 key; uint32 triangle; uint32 opposite; };     // (opposite: the vertex not on the edge)
			std::vector<Edge> edges; edges.reserve((triangles - twins) * 3);
			for (size_t t = 0; t < triangles; t++)
			{
				if (!way[t] || backed[t]) continue;
				for (int e = 0; e < 3; e++)
				{
					const uint32 a = corner[index[t * 3 + e]], b = corner[index[t * 3 + (e + 1) % 3]];
					Edge ed; ed.key = ((uint64)(a < b ? a : b) << 32) | (uint64)(a < b ? b : a); ed.triangle = (uint32)t; ed.opposite = index[t * 3 + (e + 2) % 3];
					edges.push_back(ed);
				}
			}
			std::sort(edges.begin(), edges.end(), [](const Edge &x, const Edge &y) { return x.key < y.key; });
			const auto point = [&](uint32 v, f64* o) { f32 p[3]; memcpy(p, pos.base + (size_t)v * pos.stride, sizeof(p)); o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; };
			const auto normal = [&](uint32 t, f64* n)
			{
				f64 a[3], b[3], c[3]; point(index[t * 3], a); point(index[t * 3 + 1], b); point(index[t * 3 + 2], c);
				const f64 u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
				n[0] = u[1] * v[2] - u[2] * v[1]; n[1] = u[2] * v[0] - u[0] * v[2]; n[2] = u[0] * v[1] - u[1] * v[0];
				const f64 l = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
				if (l > 0.0) { n[0] /= l; n[1] /= l; n[2] /= l; }
				return l > 0.0;
			};
			for (size_t i = 0; i < edges.size(); )
			{
				size_t j = i + 1;
				while (j < edges.size() && edges[j].key == edges[i].key) j++;
				// (an edge with very many triangles on it is no card's: left as it is)
				if (j - i >= 2 && j - i <= 32)
					for (size_t x = i; x < j; x++)
						for (size_t y = x + 1; y < j; y++)
						{
							const Edge &p = edges[x], &q = edges[y];
							if (p.triangle == q.triangle || (backed[p.triangle] && backed[q.triangle])) continue;
							f64 n1[3], n2[3];
							if (!normal(p.triangle, n1) || !normal(q.triangle, n2)) continue;
							if (n1[0] * n2[0] + n1[1] * n2[1] + n1[2] * n2[2] > -0.9999) continue;     // (not back to back: within 0.8 degrees of it)
							// (the edge's two ends, as the first triangle has them, and the two corners off it: on one side of it?)
							uint32 ea = 0, eb = 0;
							for (int e = 0; e < 3; e++) if (index[p.triangle * 3 + (e + 2) % 3] == p.opposite) { ea = index[p.triangle * 3 + e]; eb = index[p.triangle * 3 + (e + 1) % 3]; }
							f64 a[3], b[3], c[3], d[3]; point(ea, a); point(eb, b); point(p.opposite, c); point(q.opposite, d);
							const f64 ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
							const f64 side[3] = { ab[1] * n1[2] - ab[2] * n1[1], ab[2] * n1[0] - ab[0] * n1[2], ab[0] * n1[1] - ab[1] * n1[0] };
							const f64 sc = (c[0] - a[0]) * side[0] + (c[1] - a[1]) * side[1] + (c[2] - a[2]) * side[2];
							const f64 sd = (d[0] - a[0]) * side[0] + (d[1] - a[1]) * side[1] + (d[2] - a[2]) * side[2];
							if (sc * sd > 0.0) { if (!backed[p.triangle]) backed[p.triangle] = 2; if (!backed[q.triangle]) backed[q.triangle] = 2; }
						}
				i = j;
			}
		}
		size_t paired = 0, alone = 0, across = 0;
		for (size_t t = 0; t < triangles; t++) if (way[t]) { if (backed[t]) { paired++; if (backed[t] == 2) across++; } else alone++; }
		if (mode && mode[0] == 'l') fprintf(stderr, "[renderer] two-sided mesh: %zu triangles, %zu back to back (%zu of them across an edge), %zu alone\n", triangles, paired, across, alone);
		if (!paired) return false;
		out.reserve(count + alone * 3);
		out.insert(out.end(), index, index + triangles * 3);
		for (size_t t = 0; t < triangles; t++)
			if (way[t] && !backed[t]) { out.push_back(index[t * 3]); out.push_back(index[t * 3 + 2]); out.push_back(index[t * 3 + 1]); }
		return true;
	}

	// (kept by the geometry, its instance - another made where a freed one was is not it - and its content's revision;
	// empty: not such a mesh. Every renderer's, so locked: a mirror's renderer and the main view's may ask on two threads)
	namespace { struct SidedKey { IGeometry* g; uint32 id; uint64 revision; bool operator<(const SidedKey &o) const { return g != o.g ? g < o.g : id != o.id ? id < o.id : revision < o.revision; } }; }
	static std::mutex g_sidedGuard;
	static std::map<SidedKey, std::shared_ptr<const std::vector<uint32> > > g_sided;
	std::shared_ptr<const std::vector<uint32> > SceneRenderer::SidedIndices(IGeometry* g, const uint64 revision)
	{
		const SidedKey key{ g, g->GetInstanceID(), revision };
		{
			std::lock_guard<std::mutex> lock(g_sidedGuard);
			std::map<SidedKey, std::shared_ptr<const std::vector<uint32> > >::iterator f = g_sided.find(key);
			if (f != g_sided.end() && f->second) return f->second;     // (one let go once uploaded - SidedFor - worked out again)
		}
		std::shared_ptr<std::vector<uint32> > made = std::make_shared<std::vector<uint32> >();
		{
			PYROS_PROFILE_SCOPE("R.SidedFor");
			if (!BuildSided(g, *made)) made->clear();
			made->shrink_to_fit();
		}
		std::lock_guard<std::mutex> lock(g_sidedGuard);
		// (an older revision of the same geometry, or a freed one's at its address: no longer asked for)
		for (std::map<SidedKey, std::shared_ptr<const std::vector<uint32> > >::iterator i = g_sided.lower_bound(SidedKey{ g, 0, 0 }); i != g_sided.end() && i->first.g == g; )
			i = (i->first.id != key.id || i->first.revision != revision) ? g_sided.erase(i) : std::next(i);
		g_sided[key] = made;
		return made;
	}

	bool SceneRenderer::SidedFor(IGeometry* g, MeshGpu* m)
	{
		if (m->sidedRevision == m->revision) return m->sidedCount > 0;
		m->sidedRevision = m->revision; m->sidedCount = 0;
		static const char* mode = getenv("PYROS_RENDERER_SIDED");
		if (mode && mode[0] == '0') return false;
		const std::shared_ptr<const std::vector<uint32> > out = SidedIndices(g, m->revision);
		if (!out || out->empty()) return false;
		if (m->sided) device->Destroy(m->sided);
		gfx::BufferDesc ib; ib.size = (uint64)out->size() * sizeof(uint32); ib.usage = gfx::BufIndex; ib.debugName = "Renderer.Indices (sided)";
		m->sided = device->CreateBuffer(ib, nullptr);
		device->Upload(m->sided, 0, out->data(), ib.size);
		m->sidedCount = (uint32)out->size();
		// (and in pieces, as its one-sided list is: a circuit's rail, its poles, its signs and its trees - each one mesh round
		// all of it, millions of triangles in all - were drawn whole in every view, whichever way it looked)
		if (m->sidedChunked) { device->Destroy(m->sidedChunked); m->sidedChunked = gfx::Buffer(); }
		m->sidedChunks.clear(); m->sidedGroups.clear();
		AttributeSource pos = SourceOf(g, "aPosition"), nor, uv;
		if (!pos.base) { nor = SourceOf(g, "aNormal"); uv = SourceOf(g, "aTexcoord"); PrimitiveArrays(g, pos, nor, uv); }
		std::vector<uint32> pieces;
		if (pos.base && !m->skin && CutIntoPieces((const uint8*)pos.base, pos.stride, pos.count, out->data(), (uint32)(out->size() / 3), m->center - m->half, m->center + m->half, pieces, m->sidedChunks, m->sidedGroups))
		{
			gfx::BufferDesc cb; cb.size = pieces.size() * sizeof(uint32); cb.usage = gfx::BufIndex; cb.debugName = "Renderer.Chunked (sided)";
			m->sidedChunked = device->CreateBuffer(cb, pieces.data());
		}
		// (kept for the other renderers that will upload it. Where every one there is shares this one's meshes, nobody will: let
		// go, its place kept so that it is not worked out ahead a second time - 190 MB of a circuit's trees)
		bool others = false;
		for (SceneRenderer* r : Live()) if (r != this && r->shareFrom != this) others = true;
		if (!others)
		{
			std::lock_guard<std::mutex> lock(g_sidedGuard);
			std::map<SidedKey, std::shared_ptr<const std::vector<uint32> > >::iterator f = g_sided.find(SidedKey{ g, g->GetInstanceID(), m->revision });
			if (f != g_sided.end()) f->second.reset();
		}
		return true;
	}

	// Every two-sided mesh of the scene, at every level, worked out ahead (SidedIndices) - under a game's loading curtain,
	// a few ms a frame - so that no view meets one for the first time while it is played. The number still to do.
	f64 &SceneRenderer::TextureBudget()
	{
		static f64 ms = getenv("PYROS_TEXTURE_BUDGET_MS") ? atof(getenv("PYROS_TEXTURE_BUDGET_MS")) : 4.0;
		return ms;
	}
	size_t SceneRenderer::PrepareMeshes(SceneGraph* scene, const f64 budgetMs)
	{
		if (!scene) return 0;
		static const char* mode = getenv("PYROS_RENDERER_SIDED");
		if (mode && mode[0] == '0') return 0;
		const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
		std::vector<std::pair<IGeometry*, uint64> > todo;
		std::set<IGeometry*> seen;
		for (RenderingComponent* rc : scene->GetRenderingComponents())
		{
			if (!rc) continue;
			for (uint32 lod = 0; lod <= rc->GetHighestLOD(); lod++)
				if (const std::vector<RenderingMesh*>* ms = rc->FindMeshes(lod))
					for (RenderingMesh* rm : *ms)
					{
						if (!rm || !rm->Geometry || !rm->Material || rm->Material->GetCullFace() != CullFace::DoubleSided || !seen.insert(rm->Geometry).second) continue;
						todo.push_back(std::make_pair(rm->Geometry, ContentRevision(rm->Geometry)));
					}
		}
		size_t left = 0;
		for (const std::pair<IGeometry*, uint64> &t : todo)
		{
			{
				std::lock_guard<std::mutex> lock(g_sidedGuard);
				if (g_sided.count(SidedKey{ t.first, t.first->GetInstanceID(), t.second })) continue;
			}
			if (std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - t0).count() >= budgetMs) { left++; continue; }
			SidedIndices(t.first, t.second);
		}
		return left;
	}

	size_t SceneRenderer::UploadMeshes(SceneGraph* scene, const f64 budgetMs)
	{
		if (!scene) return 0;
		if (shareFrom) return shareFrom->UploadMeshes(scene, budgetMs);
		const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
		std::set<IGeometry*> seen;
		size_t left = 0;
		for (RenderingComponent* rc : scene->GetRenderingComponents())
		{
			if (!rc) continue;
			for (uint32 lod = 0; lod <= rc->GetHighestLOD(); lod++)
				if (const std::vector<RenderingMesh*>* ms = rc->FindMeshes(lod))
					for (RenderingMesh* rm : *ms)
					{
						if (!rm || !rm->Geometry || !rm->Material || !seen.insert(rm->Geometry).second) continue;
						const bool sided = rm->Material->GetCullFace() == CullFace::DoubleSided;
						const std::unordered_map<IGeometry*, MeshGpu>::const_iterator k = meshes.find(rm->Geometry);
						// (there already - or looked at and nothing to draw: not asked again)
						if (k != meshes.end() && k->second.geometryId == rm->Geometry->GetInstanceID() && (!k->second.vertices || (k->second.revision == ContentRevision(rm->Geometry) && (!sided || k->second.sidedRevision == k->second.revision)))) continue;
						if (std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - t0).count() >= budgetMs) { left++; continue; }
						MeshGpu* m = MeshFor(rm->Geometry);
						if (m && sided) SidedFor(rm->Geometry, m);
					}
		}
		return left;
	}

	void SceneRenderer::ForgetPreparedMeshes()
	{
		std::lock_guard<std::mutex> lock(g_sidedGuard);
		g_sided.clear();
	}

	// (by address alone: the buffers may be gone)
	void SceneRenderer::ForgetBuffers(IGeometry* g, MeshGpu &m)
	{
		for (GeometryBuffer* b : m.from)
		{
			const std::unordered_map<GeometryBuffer*, std::vector<IGeometry*> >::iterator u = bufferUsers.find(b);
			if (u == bufferUsers.end()) continue;
			u->second.erase(std::remove(u->second.begin(), u->second.end(), g), u->second.end());
			if (u->second.empty()) bufferUsers.erase(u);
		}
		m.from.clear();
	}

	// A mesh of many triangles in pieces: its triangles in the order of their centres along a curve that keeps neighbours
	// together (out), cut into runs - each with the sphere of its own vertices - and the runs in eights
	bool SceneRenderer::CutIntoPieces(const uint8* positions, const size_t stride, const uint32 count, const uint32* indexData, const uint32 triangles, const Vec3 &lo, const Vec3 &hi,
		std::vector<uint32> &out, std::vector<MeshGpu::Chunk> &chunks, std::vector<MeshGpu::Chunk> &groups)
	{
		chunks.clear(); groups.clear();
		static const bool chunksOff = getenv("PYROS_CHUNKS_OFF") != nullptr;
		const uint32 kChunkTriangles = 1024, kChunkGroup = 8;
		if (chunksOff || triangles < kChunkTriangles * 2) return false;
		const auto at = [&](const uint32 i) { const f32* p = (const f32*)(positions + (size_t)i * stride); return Vec3(p[0], p[1], p[2]); };
		{
			const Vec3 size(std::max(hi.x - lo.x, 1e-6f), std::max(hi.y - lo.y, 1e-6f), std::max(hi.z - lo.z, 1e-6f));
			const auto spread = [](uint32 x) { x &= 1023; x = (x | (x << 16)) & 0x030000ff; x = (x | (x << 8)) & 0x0300f00f; x = (x | (x << 4)) & 0x030c30c3; x = (x | (x << 2)) & 0x09249249; return x; };
			std::vector<std::pair<uint32, uint32> > order(triangles);
			bool sound = true;
			for (uint32 t = 0; t < triangles && sound; t++)
			{
				const uint32 a = indexData[t * 3], b = indexData[t * 3 + 1], c = indexData[t * 3 + 2];
				if (a >= count || b >= count || c >= count) { sound = false; break; }
				const Vec3 A = at(a), B = at(b), C = at(c);
				const f32 cx = (A.x + B.x + C.x) / 3.f, cy = (A.y + B.y + C.y) / 3.f, cz = (A.z + B.z + C.z) / 3.f;
				const uint32 qx = (uint32)std::min(1023.f, std::max(0.f, (cx - lo.x) / size.x * 1023.f)), qy = (uint32)std::min(1023.f, std::max(0.f, (cy - lo.y) / size.y * 1023.f)), qz = (uint32)std::min(1023.f, std::max(0.f, (cz - lo.z) / size.z * 1023.f));
				order[t] = std::make_pair(spread(qx) | (spread(qy) << 1) | (spread(qz) << 2), t);
			}
			if (sound)
			{
				std::sort(order.begin(), order.end());
				out.assign((size_t)triangles * 3, 0);
				for (uint32 first = 0; first < triangles; first += kChunkTriangles)
				{
					const uint32 n = std::min(kChunkTriangles, triangles - first);
					Vec3 clo(1e30f, 1e30f, 1e30f), chi(-1e30f, -1e30f, -1e30f);
					for (uint32 k = 0; k < n; k++)
						for (uint32 e = 0; e < 3; e++)
						{
							const uint32 vi = indexData[order[first + k].second * 3 + e];
							out[(size_t)(first + k) * 3 + e] = vi;
							const Vec3 p = at(vi);
							clo = Vec3(std::min(clo.x, p.x), std::min(clo.y, p.y), std::min(clo.z, p.z)); chi = Vec3(std::max(chi.x, p.x), std::max(chi.y, p.y), std::max(chi.z, p.z));
						}
					MeshGpu::Chunk ch; ch.center = (clo + chi) * 0.5f; ch.radius = (chi - ch.center).magnitude(); ch.first = first * 3; ch.count = n * 3;
					chunks.push_back(ch);
				}
				for (uint32 first = 0; first < chunks.size(); first += kChunkGroup)
				{
					const uint32 n = std::min(kChunkGroup, (uint32)chunks.size() - first);
					Vec3 glo(1e30f, 1e30f, 1e30f), ghi(-1e30f, -1e30f, -1e30f);
					for (uint32 k = 0; k < n; k++)
					{
						const MeshGpu::Chunk &ch = chunks[first + k];
						glo = Vec3(std::min(glo.x, ch.center.x - ch.radius), std::min(glo.y, ch.center.y - ch.radius), std::min(glo.z, ch.center.z - ch.radius));
						ghi = Vec3(std::max(ghi.x, ch.center.x + ch.radius), std::max(ghi.y, ch.center.y + ch.radius), std::max(ghi.z, ch.center.z + ch.radius));
					}
					MeshGpu::Chunk gr; gr.center = (glo + ghi) * 0.5f; gr.first = first; gr.count = n;
					for (uint32 k = 0; k < n; k++) gr.radius = std::max(gr.radius, (chunks[first + k].center - gr.center).magnitude() + chunks[first + k].radius);
					groups.push_back(gr);
				}
				return true;
			}
		}
		return false;
	}

	SceneRenderer::MeshGpu* SceneRenderer::MeshFor(IGeometry* g)
	{
		if (shareFrom) return shareFrom->MeshFor(g);     // (the meshes of the view it is drawn beside: SetShareFrom)
		MeshGpu &m = meshes[g];
		// (another geometry made where a freed one was: not its buffers - made again)
		if (m.geometryId != g->GetInstanceID())
		{
			for (gfx::Buffer b : { m.vertices, m.indices, m.colors, m.skin, m.sided, m.chunked, m.sidedChunked }) if (b) device->Destroy(b);
			ForgetBuffers(g, m);
			m = MeshGpu();
			m.geometryId = g->GetInstanceID();
		}
		const uint64 content = ContentRevision(g);
		if (m.revision == content && m.vertices) return &m;
		PYROS_PROFILE_SCOPE("R.MeshFor");     // (past the cache: asked for every mesh of the HUD, every frame, its timer was its cost)
		// Each attribute's bytes for vertex i: its own array, or - a geometry packed for the GPU (a terrain tile) -
		// its place in the interleaved buffer (kept on the CPU while the old device is off: GeometryBuffer::CpuData)
		AttributeSource pos = SourceOf(g, "aPosition"), nor = SourceOf(g, "aNormal"), uv = SourceOf(g, "aTexcoord");
		PrimitiveArrays(g, pos, nor, uv);
		const uint32* indexData = nullptr; size_t indexCount = 0;
		IndicesOf(g, indexData, indexCount);
		if (!pos.base || !indexData || indexCount == 0)
		{
			// (said once for each geometry the renderer cannot draw, and why)
			static std::set<IGeometry*> said;
			if (said.insert(g).second)
			{
				std::string names;
				for (AttributeArray* aa : g->Attributes) if (aa) for (VertexAttribute* va : aa->Attributes) if (va) names += va->Name + "(" + std::to_string(va->Data.size()) + "/" + std::to_string(va->DataLength) + ") ";
				fprintf(stderr, "[renderer] geometry not drawn: positions %s, %zu indices; attributes: %s\n", pos.base ? "yes" : "none", indexCount, names.c_str());
			}
			return nullptr;
		}
		const uint32 count = pos.count;
		std::vector<Vertex> v(count);
		for (uint32 i = 0; i < count; i++)
		{
			memcpy(v[i].p, pos.base + i * pos.stride, sizeof(f32) * 3);
			if (nor.base && nor.count == count) memcpy(v[i].n, nor.base + i * nor.stride, sizeof(f32) * 3);
			else { v[i].n[0] = 0.f; v[i].n[1] = 1.f; v[i].n[2] = 0.f; }
			if (uv.base && uv.count == count) memcpy(v[i].uv, uv.base + i * uv.stride, sizeof(f32) * 2);
			else v[i].uv[0] = v[i].uv[1] = 0.f;
		}
		// (into the buffers it has where they hold it - a text rebuilt each frame is written, not made anew; else made,
		// with room to grow)
		const uint64 vertexBytes = v.size() * sizeof(Vertex), indexBytes = (uint64)indexCount * sizeof(uint32);
		FrameProfiler::Instance().Begin("R.MeshFor.Buffers");
		if (m.vertices && vertexBytes <= m.vertexCapacity) device->Upload(m.vertices, 0, v.data(), vertexBytes);
		else
		{
			if (m.vertices) device->Destroy(m.vertices);
			const bool grows = (bool)m.vertices;
			m.vertexCapacity = grows ? vertexBytes * 2 : vertexBytes;
			gfx::BufferDesc vb; vb.size = m.vertexCapacity; vb.usage = gfx::BufVertex; vb.debugName = "Renderer.Vertices";
			m.vertices = device->CreateBuffer(vb, nullptr);
			device->Upload(m.vertices, 0, v.data(), vertexBytes);
		}
		if (m.indices && indexBytes <= m.indexCapacity) device->Upload(m.indices, 0, indexData, indexBytes);
		else
		{
			if (m.indices) device->Destroy(m.indices);
			const bool grows = (bool)m.indices;
			m.indexCapacity = grows ? indexBytes * 2 : indexBytes;
			gfx::BufferDesc ib; ib.size = m.indexCapacity; ib.usage = gfx::BufIndex; ib.debugName = "Renderer.Indices";
			m.indices = device->CreateBuffer(ib, nullptr);
			device->Upload(m.indices, 0, indexData, indexBytes);
		}
		FrameProfiler::Instance().End();
		m.indexCount = (uint32)indexCount;
		m.vertexCount = count;
		m.colorsStale = true;     // (written again when next asked for - ColorsFor)
		// (a skinned mesh's: each vertex's four bones and their weights, a stream of its own)
		if (m.skin) { device->Destroy(m.skin); m.skin = gfx::Buffer(); }
		{
			const AttributeSource ids = SourceOf(g, "aBonesID"), weights = SourceOf(g, "aBonesWeight");
			if (ids.base && weights.base && ids.count == count && weights.count == count)
			{
				std::vector<f32> sk((size_t)count * 8);
				for (uint32 i = 0; i < count; i++) { memcpy(&sk[(size_t)i * 8], ids.base + i * ids.stride, 16); memcpy(&sk[(size_t)i * 8 + 4], weights.base + i * weights.stride, 16); }
				gfx::BufferDesc sb; sb.size = sk.size() * 4; sb.usage = gfx::BufVertex; sb.debugName = "Renderer.Skin";
				m.skin = device->CreateBuffer(sb, sk.data());
			}
		}
		m.revision = content;
		// (its buffers: whose writes say this geometry has changed)
		{
			// (those it was read from before are let go first: a HUD's text, rewritten, has new ones each time, and theirs were
			// never taken out - on Windows a thousand new addresses a second, and the table's every doubling a frame held up,
			// twice as long each time: 16, 42, 77, 172 ms)
			ForgetBuffers(g, m);
			auto note = [&](GeometryBuffer* b) { if (!b) return; std::vector<IGeometry*> &u = bufferUsers[b]; if (std::find(u.begin(), u.end(), g) == u.end()) { u.push_back(g); m.from.push_back(b); } };
			for (AttributeArray* aa : g->Attributes) if (aa) note(aa->PackedBuffer());
			note(g->IndexBuffer);
		}
		// (how many it knows: they are let go with what they were for)
		FrameProfiler::Instance().Counter("R.BufferUsers", (f64)bufferUsers.size());
		FrameProfiler::Instance().Counter("R.Meshes", (f64)meshes.size());
		// Its bounding sphere from its own vertices (a geometry's own bounds are not always computed)
		Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
		for (const Vertex &vx : v) { lo = Vec3(std::min(lo.x, vx.p[0]), std::min(lo.y, vx.p[1]), std::min(lo.z, vx.p[2])); hi = Vec3(std::max(hi.x, vx.p[0]), std::max(hi.y, vx.p[1]), std::max(hi.z, vx.p[2])); }
		m.center = (lo + hi) * 0.5f;
		m.half = hi - m.center; m.boxed = !v.empty();
		m.radius = 0.f;
		for (const Vertex &vx : v) m.radius = std::max(m.radius, (Vec3(vx.p[0], vx.p[1], vx.p[2]) - m.center).magnitude());
		// (a geometry whose vertex stage puts it elsewhere - an ImpostorQuad: the bounds it states)
		if (g->HasStatedBounds())
		{
			m.center = g->GetBoundingSphereCenter(); m.radius = g->GetBoundingSphereRadius();
			m.half = (g->GetBoundingMaxValue() - g->GetBoundingMinValue()) * 0.5f;
		}
		// Its pieces: the triangles in the order of their centres along a curve that keeps neighbours together, cut
		// into runs - each with the sphere of its own vertices
		if (m.chunked) { device->Destroy(m.chunked); m.chunked = gfx::Buffer(); }
		m.chunks.clear(); m.chunkGroups.clear();
		const uint32 triangles = (uint32)(indexCount / 3);
		std::vector<uint32> pieces;
		if (!m.skin && CutIntoPieces((const uint8*)v.data(), sizeof(Vertex), count, indexData, triangles, lo, hi, pieces, m.chunks, m.chunkGroups))
		{
			gfx::BufferDesc cb; cb.size = pieces.size() * sizeof(uint32); cb.usage = gfx::BufIndex; cb.debugName = "Renderer.Chunked";
			m.chunked = device->CreateBuffer(cb, pieces.data());
		}
		return &m;
	}

	bool SceneRenderer::SolveGlobalIllumination(SceneGraph* scene, const SceneGISettings &settings)
	{
		if (gi == ownGI.get()) SetGlobalIllumination(nullptr);
		ownGI.reset(new DDGIVolume());
		ownGIRays.reset();
		if (!scene || !SolveSceneGI(scene, settings, *ownGI)) { ownGI.reset(); return false; }
		ownGIRays.reset(new RayScene());
		if (ownGIRays->BuildFromScene(scene)) ownGIRays->Build(4); else ownGIRays.reset();
		SetGlobalIllumination(ownGI.get());
		return true;
	}

	void SceneRenderer::RefreshGlobalIllumination(SceneGraph* scene, const uint32 raysPerProbe, const uint32 probes, const f32 hysteresis, const f32 budgetMs)
	{
		if (!scene || !ownGI || !ownGIRays || gi != ownGI.get()) return;
		const RaySceneChange::Enum change = ownGIRays->RefreshTransforms();
		if (change == RaySceneChange::NeedsRebuild) { if (ownGIRays->BuildFromScene(scene)) ownGIRays->Build(4); }
		else if (change == RaySceneChange::Moved) ownGIRays->RefitBVH();
		ownGI->SetUpdateTimeBudget(budgetMs);
		UpdateSceneGI(scene, *ownGIRays, *ownGI, raysPerProbe, ownGIFrame++, hysteresis, probes);
		GlobalIlluminationChanged();
	}

	void SceneRenderer::UploadGlobalIllumination()
	{
		giUploaded = true;
		// (a volume of the shape already uploaded - a refresh, every frame of a dynamic one - written into its
		// textures; another made anew, and every surface group, which names them, made again with the targets)
		const bool same = gi && giIrradiance && giShape[0] == gi->GetIrradianceAtlas().GetWidth() && giShape[1] == gi->GetIrradianceAtlas().GetHeight()
			&& giShape[2] == gi->GetVisibilityAtlas().GetWidth() && giShape[3] == gi->GetRadianceAtlas().GetWidth() && giShape[4] == gi->ProbeCount();
		auto make = [&](gfx::Texture &tex, const gfx::TextureDesc &t, const gfx::TextureData &td) {
			if (same && tex) device->Upload(tex, &td, 1); else tex = MakeTexture(t, &td, 1); };
		if (!same)
		{
			for (gfx::Texture* t : { &giIrradiance, &giVisibility, &giProbes, &giRadiance }) if (*t) { device->Destroy(*t); *t = gfx::Texture(); }
			targetWidth = 0;
		}
		if (!gi || gi->ProbeCount() == 0) return;
		giShape[0] = gi->GetIrradianceAtlas().GetWidth(); giShape[1] = gi->GetIrradianceAtlas().GetHeight();
		giShape[2] = gi->GetVisibilityAtlas().GetWidth(); giShape[3] = gi->GetRadianceAtlas().GetWidth(); giShape[4] = gi->ProbeCount();
		const ProbeAtlas &irr = gi->GetIrradianceAtlas(), &vis = gi->GetVisibilityAtlas();
		if (irr.GetWidth() == 0 || vis.GetWidth() == 0) return;
		auto half = [](const f32 f) -> uint16 {
			uint32 x; memcpy(&x, &f, 4);
			const uint32 sign = (x >> 16) & 0x8000u; const int32 e = (int32)((x >> 23) & 0xff) - 127 + 15; const uint32 m = x & 0x7fffffu;
			if (e <= 0) return (uint16)sign;
			if (e >= 31) return (uint16)(sign | 0x7bffu);
			return (uint16)(sign | ((uint32)e << 10) | (m >> 13));
		};
		// Irradiance as half floats (light needs no finer, and they filter everywhere); its channels to four
		{
			const uint32 w = irr.GetWidth(), h = irr.GetHeight(), ch = irr.GetChannels();
			std::vector<uint16> px((size_t)w * h * 4, 0);
			const std::vector<f32> &d = irr.GetData();
			for (size_t i = 0; i < (size_t)w * h; i++)
				for (uint32 c = 0; c < 4; c++) px[i * 4 + c] = c < ch ? half(d[i * ch + c]) : half(1.f);
			gfx::TextureDesc t; t.width = w; t.height = h; t.format = gfx::Format::RGBA16F; t.usage = gfx::TexSampled | gfx::TexCopyDst; t.debugName = "Renderer.DDGIIrradiance";
			gfx::TextureData td; td.bytes = px.data(); td.size = px.size() * 2;
			make(giIrradiance, t, td);
		}
		// Visibility as floats (squared distances: past a half float's range at a street's scale), two channels
		{
			const uint32 w = vis.GetWidth(), h = vis.GetHeight(), ch = vis.GetChannels();
			std::vector<f32> px((size_t)w * h * 2, 0.f);
			const std::vector<f32> &d = vis.GetData();
			for (size_t i = 0; i < (size_t)w * h; i++) for (uint32 c = 0; c < 2 && c < ch; c++) px[i * 2 + c] = d[i * ch + c];
			gfx::TextureDesc t; t.width = w; t.height = h; t.format = gfx::Format::RG32F; t.usage = gfx::TexSampled | gfx::TexCopyDst; t.debugName = "Renderer.DDGIVisibility";
			gfx::TextureData td; td.bytes = px.data(); td.size = px.size() * 4;
			make(giVisibility, t, td);
		}
		// Its reflections, where it has them (half floats, every level's tiles one after another)
		const ProbeAtlas &rad = gi->GetRadianceAtlas();
		if (rad.GetResolution() > 0 && rad.GetWidth() > 0 && !rad.GetData().empty())
		{
			const uint32 w = rad.GetWidth(), h = rad.GetHeight(), ch = rad.GetChannels();
			std::vector<uint16> px((size_t)w * h * 4, 0);
			const std::vector<f32> &d = rad.GetData();
			for (size_t i = 0; i < (size_t)w * h; i++)
				for (uint32 c = 0; c < 4; c++) px[i * 4 + c] = c < ch ? half(d[i * ch + c]) : half(1.f);
			gfx::TextureDesc t; t.width = w; t.height = h; t.format = gfx::Format::RGBA16F; t.usage = gfx::TexSampled | gfx::TexCopyDst; t.debugName = "Renderer.DDGIRadiance";
			gfx::TextureData td; td.bytes = px.data(); td.size = px.size() * 2;
			make(giRadiance, t, td);
		}
		// The probes' offsets (w: 1 active), a texel each, as many a row as the atlases have
		{
			const uint32 perRow = std::max(irr.GetProbesPerRow(), 1u), rows = (gi->ProbeCount() + perRow - 1) / perRow;
			std::vector<Vec4> px((size_t)perRow * rows, Vec4(0.f, 0.f, 0.f, 1.f));
			const std::vector<Vec4> &d = gi->GetProbeData();
			for (size_t i = 0; i < d.size() && i < px.size(); i++) px[i] = d[i];
			gfx::TextureDesc t; t.width = perRow; t.height = rows; t.format = gfx::Format::RGBA32F; t.usage = gfx::TexSampled | gfx::TexCopyDst; t.debugName = "Renderer.DDGIProbes";
			gfx::TextureData td; td.bytes = px.data(); td.size = px.size() * sizeof(Vec4);
			make(giProbes, t, td);
		}
	}

	Vec3 SceneRenderer::ProbeFaceForward(const int i)
	{
		// (probefilter.frag's Forward: the same)
		static const Vec3 f[6] = { Vec3(1, 0, 0), Vec3(-1, 0, 0), Vec3(0, 1, 0), Vec3(0, -1, 0), Vec3(0, 0, 1), Vec3(0, 0, -1) };
		return f[i];
	}
	Vec3 SceneRenderer::ProbeFaceUp(const int i) { return i == 2 ? Vec3(0, 0, 1) : i == 3 ? Vec3(0, 0, -1) : Vec3(0, 1, 0); }

	bool SceneRenderer::IsProbeCaptured(ReflectionProbe* probe) const
	{
		std::map<ReflectionProbe*, ProbeState>::const_iterator it = probeStates.find(probe);
		return it != probeStates.end() && it->second.seen && it->second.slot >= 0 && it->second.revision == probe->GetCaptureRevision();
	}

	uint32 SceneRenderer::ProbesPending(SceneGraph* scene) const
	{
		uint32 n = 0;
		for (ReflectionProbe* p : ReflectionProbes::All())
			if (p && p->GetScene() == scene && p->GetOwner() && !IsProbeCaptured(p)) n++;
		return n;
	}

	void SceneRenderer::CaptureProbe(SceneGraph* scene)
	{
		// (what was a probe and is no longer: its block free)
		const std::vector<ReflectionProbe*> &all = ReflectionProbes::All();
		for (std::map<ReflectionProbe*, ProbeState>::iterator i = probeStates.begin(); i != probeStates.end(); )
			if (std::find(all.begin(), all.end(), i->first) == all.end()) i = probeStates.erase(i); else ++i;
		// The one being seen goes on (a view a frame: a renderer's frame data is its frame's, and six views in one frame
		// would all be drawn with the last one's), else the first one waiting: never seen, asked again (Capture), or
		// moved since (one dragged in an editor)
		if (probeSeeing && std::find(all.begin(), all.end(), probeSeeing) == all.end()) probeSeeing = nullptr;
		ReflectionProbe* next = probeSeeing;
		if (!next)
			for (ReflectionProbe* p : all)
			{
				if (!p || p->GetScene() != scene || !p->GetOwner()) continue;
				if (secondaryView && p->IsLive()) continue;     // (a mirror's, a monitor's view: seen all over again for each of them, for a few pixels of paint)
				const ProbeState &st = probeStates[p];
				const Vec3 at = p->GetOwner()->GetWorldPosition();
				if (!st.seen || p->IsLive() || st.revision != p->GetCaptureRevision() || (at - st.seenFrom).magnitude() > 0.01f) { next = p; break; }
			}
		if (!next || next->GetScene() != scene || !next->GetOwner()) return;
		ProbeState &st = probeStates[next];
		if (st.slot < 0)
		{
			bool used[kProbeColumns * kProbeRows] = {};
			for (const std::pair<ReflectionProbe* const, ProbeState> &o : probeStates) if (o.second.slot >= 0) used[o.second.slot] = true;
			for (int32 b = 0; b < (int32)(kProbeColumns * kProbeRows); b++) if (!used[b]) { st.slot = b; break; }
			if (st.slot < 0) { st.seen = true; st.revision = next->GetCaptureRevision(); st.seenFrom = next->GetOwner()->GetWorldPosition(); return; }     // (no block left: not reflected)
		}
		if (!device->PipelineReady(probeFilterPipeline)) return;
		// (a live one's views at most sixty a second: one every frame was a second look through the whole scene each time, at
		// 150 frames a second for a picture nobody can tell from one a few hundredths older)
		if (st.seen && next->IsLive())
		{
			const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
			if (std::chrono::duration<f64>(now - probeDrawnAt).count() < 1.0 / 66.0) return;
			probeDrawnAt = now;
		}
		if (!probeSeeing) { probeSeeing = next; probeFace = 0; probeRevision = next->GetCaptureRevision(); probeAt = next->GetOwner()->GetWorldPosition(); }
		// Its views by a renderer of its own as this one draws (its sky, clouds and ambient), no probes of its own,
		// nothing carried from frame to frame, into this renderer's six pictures
		if (!probeRenderer)
		{
			probeRenderer.reset(new SceneRenderer(device));
			probeRenderer->SetShareFrom(this);     // (this one's meshes and textures: not a copy of the scene for its faces)
			probeRenderer->SetName("Reflection probes");
			probeRenderer->probesOn = false;
			probeRenderer->SetDebugView(0);     // (its pictures as they are, whatever this one is asked to show)
			probeRenderer->SetTemporalAA(false);
			probeRenderer->SetReflections(false);
			// (a small blurred picture seen in paint: this one's sky, not worked out again for each of its views, and no sun's
			// shadows - its own cascades were as many draws again as the view itself)
			probeRenderer->skyLender = this;
			probeRenderer->SetSunShadowReach(-1.f);
			probeRenderer->smallestDrawn = 0.03f;     // (about four of its 128 pixels across)
		}
		SceneRenderer &r = *probeRenderer;
		r.SetShadowLender(this);     // (the local lights' shadow tiles: this one's, not drawn again for each face)
		r.ambient = ambient; r.background = background; r.skyOn = skyOn; r.hazeDensity = hazeDensity;
		r.cloudCover = cloudCover; r.cloudSize = cloudSize; r.cloudSteps = cloudSteps; r.cloudShadow = cloudShadow;
		r.surfaceCache = surfaceCache; r.lodOn = lodOn; r.cullingOn = cullingOn;
		if (r.gi != gi) r.SetGlobalIllumination(gi);     // (the probe's views lit as the scene is)
		r.SetAmbientEnvironment(ambientMode, ambientSky, ambientEquator, ambientGround, ambientSH);
		{
			const int i = probeFace;
			const Vec3 f = ProbeFaceForward(i), u = ProbeFaceUp(i), rt = f.cross(u);
			View v;
			Matrix &m = v.cameraWorld;
			m.m[0] = rt.x; m.m[1] = rt.y; m.m[2] = rt.z; m.m[3] = 0.f;
			m.m[4] = u.x; m.m[5] = u.y; m.m[6] = u.z; m.m[7] = 0.f;
			m.m[8] = -f.x; m.m[9] = -f.y; m.m[10] = -f.z; m.m[11] = 0.f;
			m.m[12] = probeAt.x; m.m[13] = probeAt.y; m.m[14] = probeAt.z; m.m[15] = 1.f;
			v.fovY = 90.f; v.nearZ = next->GetNear(); v.width = v.height = kProbeFace;
			v.target = probeFaceLdr; v.hdrCopy = probeFaces[i]; v.hostFrame = true; v.ui = false; v.leftOut = &next->GetLeftOut();
			r.Render(scene, v);
			// (a view with something not drawn yet - its pipeline still being made - is drawn again next frame)
			if (r.notDrawnYet == 0) probeFace++;
		}
		if (probeFace < 6) return;
		probeSeeing = nullptr;
		st.seen = true; st.revision = probeRevision; st.seenFrom = probeAt;
		probeFilterSlot = (uint32)st.slot;
		if (!next->IsLive()) echo("INFO: Renderer - reflection probe '" + next->GetOwner()->GetName() + "' seen, into block " + std::to_string(st.slot));
	}

	// Where in the bone buffer these are, sent if they are not there yet; 0: no room (sent with the frame's own, then).
	// What no frame under way reads any more makes room for the new.
	uint32 SceneRenderer::KeepBones(const uint64 hash, const std::vector<Matrix> &bones)
	{
		const uint32 n = (uint32)bones.size(), first = kMaxBones * kFramesInFlight;
		std::unordered_map<uint64, KeptBones>::iterator have = keptBones.find(hash);
		if (have != keptBones.end() && have->second.count == n) { have->second.used = frameNumber; return have->second.at; }
		if (n > kKeptBones || have != keptBones.end()) return 0;
		std::vector<std::pair<uint32, uint32> > taken;
		for (std::unordered_map<uint64, KeptBones>::iterator i = keptBones.begin(); i != keptBones.end();)
		{
			if (i->second.used + kFramesInFlight + 1 < frameNumber) { i = keptBones.erase(i); continue; }
			taken.push_back(std::make_pair(i->second.at, i->second.count)); ++i;
		}
		std::sort(taken.begin(), taken.end());
		uint32 at = first;
		for (const std::pair<uint32, uint32> &t : taken) { if (t.first - at >= n) break; at = t.first + t.second; }
		if (at + n > first + kKeptBones) return 0;
		device->Upload(bonePalette, (uint64)at * 64, bones.data(), (uint64)n * 64);
		KeptBones k; k.at = at; k.count = n; k.used = frameNumber;
		keptBones[hash] = k;
		return at;
	}

	void SceneRenderer::SetRenderThread(const bool on)
	{
		if (on == threaded || (on && !device->Caps().otherThreads)) return;     // (a browser's device: its own thread's alone)
		WaitIdle();
		if (on)
		{
			workerQuit = false;
			worker = std::thread([this]() {
				std::unique_lock<std::mutex> l(workerMutex);
				for (;;)
				{
					workerWake.wait(l, [this] { return workerQuit || workerBusy; });
					if (workerBusy)
					{
						std::function<void()> job = std::move(workerJob); workerJob = nullptr;
						l.unlock();
						job();
						l.lock();
						workerBusy = false;
						workerDone.notify_all();
					}
					if (workerQuit) return;
				}
			});
			threaded = true;
		}
		else
		{
			{ std::lock_guard<std::mutex> l(workerMutex); workerQuit = true; }
			workerWake.notify_one();
			if (worker.joinable()) worker.join();
			threaded = false;
		}
	}

	void SceneRenderer::WaitIdle()
	{
		if (!threaded) return;
		std::unique_lock<std::mutex> l(workerMutex);
		if (!workerBusy) return;
		device->HostWaits(true);     // (a frame held for its turn now holds the game: VulkanDevice's PacePresent)
		workerDone.wait(l, [this] { return !workerBusy; });
		device->HostWaits(false);
	}

	void SceneRenderer::WaitAllIdle()
	{
		for (SceneRenderer* r : LiveRenderers()) r->WaitIdle();
	}

	void SceneRenderer::Render(SceneGraph* scene, const View &view)
	{
		// (the last frame's recording, on the render thread, done: everything below is the renderer's again)
		{ PYROS_PROFILE_SCOPE("R.WaitRender"); WaitIdle(); }
		PYROS_PROFILE_SCOPE("R.Render");
		// (the settings the recording reads, as they are now: the game's thread may set them again while the render thread
		// records this frame - a shot's focus or grade then landed a frame early, an exposure restart was lost)
		rec.dofFocus = dofFocus; rec.dofRange = dofRange; rec.dofBlur = dofBlur; rec.motionShutter = motionShutter; rec.motionLongest = motionLongest;
		rec.shaftsStrength = shaftsStrength; rec.grade = grade;
		rec.bloomIntensity = bloomIntensity; rec.bloomThreshold = bloomThreshold; rec.bloomKnee = bloomKnee;
		rec.exposureEV = exposureEV; rec.autoExposure = autoExposure; rec.exposureRestart = exposureRestart; exposureRestart = false;
		const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
		FrameProfiler::Instance().Begin("R.BeginFrame");
		if (!view.hostFrame) device->BeginFrame();
		FrameProfiler::Instance().End();
		// (what the GPU took, every backend - the newest frame it has finished: the frame's whole as deviceWork in the
		// profile and a perf.log's lines, and each pass of a quarter of a millisecond or more as GPU.<pass>. Measured,
		// they went nowhere: a game slow on someone else's GPU said only what its CPU did)
		if (!view.hostFrame)
		{
			const gfx::FrameStats &st = device->LastFrameStats();
			if (st.gpuMs > 0.0)
			{
				FrameProfiler &fp = FrameProfiler::Instance();
				FrameProfiler::NoteDeviceFrame(st.gpuMs);
				fp.Counter("GPU.ms", st.gpuMs);
				if (st.gpuSpanMs > 0.0) fp.Counter("GPU.span", st.gpuSpanMs);
				fp.Counter("GPU.draws", (f64)st.draws); fp.Counter("GPU.pipelines", (f64)st.pipelineChanges); fp.Counter("GPU.groups", (f64)st.bindGroupChanges);
				char name[64];
				for (const gfx::FrameStats::Pass &pass : st.passes)
					if (pass.gpuMs >= 0.25) { snprintf(name, sizeof(name), "GPU.%s", pass.name.c_str()); fp.Counter(name, pass.gpuMs); }
			}
		}
		// (impostors the scene's models asked for - ImpostorBank, a model's last level of detail: one baked a frame, by a
		// renderer of its own inside this frame; not from that renderer's own frames, nor a probe's)
		{
			static bool baking = false;
			if (!baking) ImpostorBank::LetPicturesGo();
			if (!baking && ImpostorBank::AnyPending())
			{
				baking = true;
				{ PYROS_PROFILE_SCOPE("R.ImpostorBake"); ImpostorBank::BakePending(device, impostorRenderer); }
				baking = false;
			}
		}
		drawingInto = view.target;
		// (the weather a game set over the scene's own: its clouds and haze - and the scene's back when it lets go)
		{
			const f32 cover = RenderGlobals::CloudCover(), haze = RenderGlobals::Haze();
			if (cover >= 0.f) { if (!weatherCloud) { sceneCloudCover = cloudCover; weatherCloud = true; } cloudCover = cover; }
			else if (weatherCloud) { cloudCover = sceneCloudCover; weatherCloud = false; }
			if (haze >= 0.f) { if (!weatherHaze) { sceneHaze = hazeDensity; weatherHaze = true; } hazeDensity = haze; }
			else if (weatherHaze) { hazeDensity = sceneHaze; weatherHaze = false; }
		}
		const std::chrono::steady_clock::time_point t1 = std::chrono::steady_clock::now();
		waitMs = std::chrono::duration<f64, std::milli>(t1 - t0).count();
		FrameProfiler::Instance().Begin("R.Setup");
		const uint32 slot = (uint32)(frameNumber % kFramesInFlight);
		const uint32 frameOffset = (frameDataNext++ % kFrameDataSlots) * kFrameDataSlot;
		// The scene's reflection probes: their atlas made the first time a scene has one (every surface group names it:
		// made again with the targets), and the next one waiting seen - before this frame's own passes, which filter it
		int32 probeFiltered = -1;
		if (probesOn && scene)
		{
			bool any = false;
			for (ReflectionProbe* pr : ReflectionProbes::All()) if (pr && pr->GetScene() == scene && pr->GetOwner() && !(secondaryView && pr->IsLive())) { any = true; break; }
			if (any && !probeAtlas)
			{
				gfx::TextureDesc a; a.width = kProbeColumns * kProbeBlockWidth; a.height = kProbeRows * kProbeBlockHeight;
				a.format = kHdrFormat; a.usage = gfx::TexColorTarget | gfx::TexSampled; a.debugName = "Renderer.ProbeAtlas";
				probeAtlas = MakeTexture(a);
				a.width = a.height = kProbeFace; a.usage = gfx::TexCopyDst | gfx::TexSampled;
				for (int i = 0; i < 6; i++) { a.debugName = "Renderer.ProbeFace"; probeFaces[i] = MakeTexture(a); }
				a.format = device->BackbufferFormat(); a.usage = gfx::TexColorTarget | gfx::TexSampled; a.debugName = "Renderer.ProbeFacePicture";
				probeFaceLdr = MakeTexture(a);
				targetWidth = 0;     // (the targets and their groups made again: with the atlas in them)
			}
			if (probeAtlas)
			{
				probeFilterSlot = UINT32_MAX;
				CaptureProbe(scene);
				probeFiltered = probeFilterSlot != UINT32_MAX ? (int32)probeFilterSlot : -1;
			}
		}
		if (!giUploaded) UploadGlobalIllumination();
		// (the shaders' own tracer's scene made before the targets: too big for it, and no hardware - refused, the targets
		// made without the rays' - the shadow maps and the screen's reflections)
		if (rtRefused && rtSceneOf != scene) { rtRefused = false; rtScene.reset(); rtSceneOf = nullptr; targetWidth = 0; }     // (another scene: asked again)
		// (what the scene's sun asks for: its ray-traced shadows - with its softness - and reflections; a change, the targets
		// made again with the rays' or without)
		{
			bool sunShadows = false, sunReflections = false; f32 softness = rtSunSoftness;
			if (scene)
				for (IComponent* c : scene->GetLights())
					if (c && c->GetComponentType() == ComponentType::DirectionalLight)
					{
						DirectionalLight* sun = static_cast<DirectionalLight*>(c);
						sunShadows = sun->GetRayTracedShadows(); sunReflections = sun->GetRayTracedReflections(); softness = sun->GetRayTracedShadowSoftness();
						break;
					}
			if (sunShadows != rtSunShadows || sunReflections != rtSunReflections) { rtSunShadows = sunShadows; rtSunReflections = sunReflections; targetWidth = 0; }
			rtSunSoftness = softness;
		}
		if ((RtShadows() || RtReflections()) && !RtHardware()) PrepareRayTracing(scene);
		EnsureTargets(view.width, view.height);

		// The frame's data: camera, sun, ambient
		FrameData fd = {};
		const Matrix viewMatrix = view.cameraWorld.Inverse();
		const Matrix vp = ProjectionFor(view) * viewMatrix;
		lastViewProjection = vp;
		// (drawn a sub-pixel off each frame for the temporal anti-aliasing - Halton 2, 3 over 8 frames; culling, the sky and
		// the reprojection keep the matrix without it)
		Matrix drawn = vp;
		if (taaOn && device->PipelineReady(taaPipeline))
		{
			auto halton = [](uint32 i, uint32 b) { f32 f = 1.f, r = 0.f; while (i > 0) { f /= (f32)b; r += f * (f32)(i % b); i /= b; } return r; };
			const uint32 k = (taaFrame % 8) + 1;
			Matrix jitter;
			jitter.m[12] = (halton(k, 2) - 0.5f) * 2.f / (f32)std::max(1u, targetWidth);
			jitter.m[13] = (halton(k, 3) - 0.5f) * 2.f / (f32)std::max(1u, targetHeight);
			taaJitter[0] = jitter.m[12] * 0.5f; taaJitter[1] = -jitter.m[13] * 0.5f;
			drawn = jitter * vp;
		}
		memcpy(fd.viewProjection, drawn.m, sizeof(fd.viewProjection));
		// (and the resolve's: this frame's inverse and last frame's, both without the jitter)
		{
			const Matrix inv = vp.Inverse();
			f32 td[56];
			memcpy(td, inv.m, 64); memcpy(td + 16, taaPreviousViewProjection.m, 64); memcpy(td + 32, vp.m, 64);
			memcpy(fd.previousViewProjection, taaPreviousViewProjection.m, 64);
			fd.temporal[0] = 0.f; fd.temporal[3] = 0.f;     // (the dither held still: moved each frame, every crossfade and thinned plant shimmered a pixel at a time, the temporal resolve not settling it - the whole forest flickered)
			// (a still water's mirror: its plane's height, and on - where there is last frame's picture to take it from)
			{
				const f32 level = RenderGlobals::MirrorLevel();
				static const bool noMirror = getenv("PYROS_NO_SSPR") != nullptr;     // (to measure what the planar reflection costs)
				mirrorOn = !noMirror && level == level && hdrPreviousMade && mirrorTex && device->PipelineReady(ssprPipeline) && (ScreenReflections() || RtReflections());
				mirrorLevel = mirrorOn ? level : 0.f;
				fd.temporal[1] = mirrorLevel; fd.temporal[2] = mirrorOn ? 1.f : 0.f;
			}
			td[48] = taaHistory ? 1.f : 0.f; td[49] = 1.f - std::pow(1.f - (targetWidth < outputWidth ? 0.08f : 0.1f), std::max(postFrameSeconds, 1.f / 500.f) * 60.f); td[50] = taaJitter[0]; td[51] = taaJitter[1];     // (td[49], this frame's share, as a time: 0.1 at 60 Hz - a fixed 0.1 a frame kept the history a quarter as long at 240 fps)
			td[52] = td[53] = td[54] = td[55] = 0.f;     // (the particle layers': written once they are gathered, below)
			td[55] = taaMotion > 0.f ? std::min(0.25f, 1.f - std::pow(1.f - std::min(taaMotion, 0.9f), std::max(postFrameSeconds, 1.f / 500.f) * 60.f)) : 0.f;     // (w: this frame's share where things move - taaMotion at 60 Hz, by time; 0: the shader's old third)
			td[54] = (1.f / 60.f) / std::max(postFrameSeconds, 1.f / 500.f);     // (z: frames of 60 Hz in this one - its moves read as speeds, taa.frag)
			device->Upload(taaData, slot * 256, td, sizeof(td));
			taaPreviousViewProjection = vp;
		}
		// (the screen's lens, on the picture that goes to the screen: what is cut by it - RenderingComponent::SetScreenLensCut)
		if (!view.target && RenderGlobals::ScreenLens().z > 0.f)
		{ fd.lens[0] = RenderGlobals::ScreenLens().x; fd.lens[1] = RenderGlobals::ScreenLens().y; fd.lens[2] = RenderGlobals::ScreenLens().z; }
		lensCutting = fd.lens[2] > 0.f;
		const Vec3 eye = view.cameraWorld.GetTranslation();
		fd.cameraPosition[0] = eye.x; fd.cameraPosition[1] = eye.y; fd.cameraPosition[2] = eye.z; fd.cameraPosition[3] = 1.f;
		if (scene)
			for (IComponent* c : scene->GetLights())
				if (c && c->GetComponentType() == ComponentType::DirectionalLight)
				{
					Vec3 toLight;
					const Vec4 radiance = static_cast<DirectionalLight*>(c)->GetLightRadianceNow(&toLight);
					fd.sunDirection[0] = toLight.x; fd.sunDirection[1] = toLight.y; fd.sunDirection[2] = toLight.z; fd.sunDirection[3] = 1.f;
					lastSunDirection = Vec4(toLight.x, toLight.y, toLight.z, 1.f);
					// (a light's intensity is what a white diffuse surface it lights head-on gives back: the
					// illuminance it means is pi times that - the shader's Lambert term divides by pi)
					const f32 k = (f32)PI;
					fd.sunRadiance[0] = radiance.x * k; fd.sunRadiance[1] = radiance.y * k; fd.sunRadiance[2] = radiance.z * k;
					break;
				}
		// (scaled by what the game says for every view: RenderGlobals::AmbientScale)
		const f32 ambientScale = RenderGlobals::AmbientScale();
		fd.ambient[0] = ambient.x * ambientScale; fd.ambient[1] = ambient.y * ambientScale; fd.ambient[2] = ambient.z * ambientScale;
		{
			const Vec3* g[3] = { &ambientSky, &ambientEquator, &ambientGround };
			f32* to[3] = { fd.ambientSky, fd.ambientEquator, fd.ambientGround };
			for (int i = 0; i < 3; i++) { to[i][0] = g[i]->x * ambientScale; to[i][1] = g[i]->y * ambientScale; to[i][2] = g[i]->z * ambientScale; }
			fd.ambientSky[3] = (f32)ambientMode;
			for (int i = 0; i < 9; i++) { fd.ambientSH[i][0] = ambientSH[i].x * ambientScale; fd.ambientSH[i][1] = ambientSH[i].y * ambientScale; fd.ambientSH[i][2] = ambientSH[i].z * ambientScale; }
		}
		{
			const f64 now = std::chrono::duration<f64>(std::chrono::steady_clock::now().time_since_epoch()).count();
			fd.frame[0] = lastFrameTime > 0.0 ? (f32)std::min(now - lastFrameTime, 0.25) : 0.f;     // (seconds since the last frame)
			const f32 moved = RenderGlobals::FrameSeconds();     // (the game's own step: what this frame's moves are of)
			postFrameSeconds = moved > 0.f ? std::min(moved, 0.25f) : fd.frame[0] > 0.f ? fd.frame[0] : 1.f / 60.f;
			lastFrameTime = now;
		}
		fd.frame[1] = toneCurve ? exposure : -exposure;     // (negative: no curve - tonemap.frag)
		{
			// (PYROS_RENDERER_DEBUG: cascades - tinted by shadow cascade; ao-off; ao - the AO alone)
			const char* dbg = getenv("PYROS_RENDERER_DEBUG");
			const std::string d = dbg ? dbg : "";
			fd.frame[3] = d == "cascades" ? 1.f : d == "ao-off" ? 2.f : d == "ao" ? 3.f : d == "shadows-off" ? 4.f : d == "cloudshadow" ? 5.f
				: d == "albedo" ? 6.f : d == "normal" ? 7.f : d == "depth" ? 8.f : d == "ssr" ? 9.f : d == "ssrcolor" ? 10.f : d == "lod" ? 11.f : d == "beads" ? 12.f : d == "coatssr" ? 13.f : d == "nobeads" ? 14.f : d == "ssrturn" ? 15.f : d == "glassssr" ? 16.f : d == "probe" ? 17.f : 0.f;
			if (debugView >= 0) fd.frame[3] = (f32)debugView;
		}
		{
			// (the sky follows the sun where the game says it is - below the horizon at night, the light then the moon's)
			const Vec4 &said = RenderGlobals::SkySun();
			if (said.w > 0.f) { fd.skySun[0] = said.x; fd.skySun[1] = said.y; fd.skySun[2] = said.z; fd.skySun[3] = 1.f; }
			else for (int i = 0; i < 4; i++) fd.skySun[i] = fd.sunDirection[i];
			// (and its light above the air, where the game gave it: as a sun's light - its colour times its intensity - is
			// what is left of it under the air overhead, PhysicalSunTransmittance at noon. Taken from the scene's light
			// (its radiance over the air's transmittance toward the sun) the sky at dusk had the moon's blue the game gives
			// that light, and with the sun under the horizon was divided by next to nothing: a bright, violet sky over a
			// moonlit island.)
			const Vec4 &light = RenderGlobals::SkySunLight();
			if (said.w > 0.f && light.w > 0.f)
			{
				const Vec3 noon = PhysicalSunTransmittance(1.f, GetSunAirHaze());
				fd.skySunTop[0] = light.x * (f32)PI / std::max(noon.x, 1e-3f); fd.skySunTop[1] = light.y * (f32)PI / std::max(noon.y, 1e-3f);
				fd.skySunTop[2] = light.z * (f32)PI / std::max(noon.z, 1e-3f); fd.skySunTop[3] = 1.f;
			}
			else for (int i = 0; i < 4; i++) fd.skySunTop[i] = 0.f;
			// The clouds' own light: the sun's as it falls on their tops - through the air, and never through the weather. A
			// game with an overcast day dims the scene's light to what a deck lets down to the ground (and the clouds' shadow
			// takes more); lit by that remnant, the clouds had next to none of the sun's white in them and were the clear
			// sky's blue all through - a day of rain under a pale blue sky. Where the game gave the sky its sun and it is up:
			// that light, through the air toward it; else the scene's light as it is (the moon's, at night).
			for (int i = 0; i < 3; i++) fd.cloudLight[i] = fd.sunRadiance[i];
			if (fd.skySunTop[3] > 0.f)
			{
				const Vec3 to = Vec3(fd.skySun[0], fd.skySun[1], fd.skySun[2]).normalize();
				if (to.y > 0.02f)
				{
					const Vec3 air = PhysicalSunTransmittance(to.y, GetSunAirHaze());
					fd.cloudLight[0] = fd.skySunTop[0] * air.x; fd.cloudLight[1] = fd.skySunTop[1] * air.y; fd.cloudLight[2] = fd.skySunTop[2] * air.z;
				}
			}
			// (and how much of a deck they are: under one the clear sky is shut out - clouds.frag)
			const f32 deck = std::min(std::max((cloudCover - 0.6f) / 0.35f, 0.f), 1.f);
			fd.cloudLight[3] = deck * deck * (3.f - 2.f * deck);
			// (the sky's state in the log, when it changes and every half minute: a sky seen wrong on a machine not at hand -
			// a day of rain under a clear blue sky on one card only - is read off its PyrosLog.txt)
			{
				// (each renderer its own - the mirrors' and the dash's say theirs; only one that draws a sun with its light)
				struct Said { f32 cover = -1.f, deck = -1.f; int ready = -1; f64 at = -1e9; };
				static std::unordered_map<const void*, Said> said;
				Said &sd0 = said[this];
				const int ready = device->PipelineReady(cloudsPipeline) ? 1 : 0;
				const f64 now = RendererSeconds();
				if (fd.sunDirection[3] > 0.f && (std::fabs(sd0.cover - cloudCover) > 0.02f || std::fabs(sd0.deck - fd.cloudLight[3]) > 0.02f || sd0.ready != ready || now - sd0.at > 30.0))
				{
					sd0.cover = cloudCover; sd0.deck = fd.cloudLight[3]; sd0.ready = ready; sd0.at = now;
					char t[256];
					snprintf(t, sizeof(t), "INFO: Renderer - sky: cover %.2f, deck %.2f, clouds pipeline %s, steps %u, sun %.2f %.2f %.2f (w %.0f), rt %d",
						cloudCover, fd.cloudLight[3], ready ? "ready" : "NOT ready", (unsigned)cloudSteps, fd.sunDirection[0], fd.sunDirection[1], fd.sunDirection[2], fd.sunDirection[3],
						RtHardware() ? 1 : 0);
					echo(t);
				}
			}
		}
		const bool skyLit = skyOn && fd.sunDirection[3] > 0.f;
		fd.frame[2] = skyLit ? 1.f : 0.f;
		fd.sky[0] = std::max(eye.y, 0.f) * 0.001f + 0.05f;       // (km: the scene's units are metres)
		fd.sky[1] = 0.00465f * 2.f;                              // (the sun's angular radius, a little larger than it is)
		{
			fd.sky[2] = RendererSeconds();     // (seconds: a material's uTime)
			drawPreviousSeconds = drawSeconds > 0.f ? drawSeconds : fd.sky[2]; drawSeconds = fd.sky[2];
		}
		fd.sky[3] = skyLit ? hazeDensity : 0.f;
		{
			const Vec4 &hl = RenderGlobals::HazeLayer();
			fd.haze[0] = skyLit ? hl.x : 0.f; fd.haze[1] = hl.y; fd.haze[2] = hl.z; fd.haze[3] = hl.w;
		}
		fd.weather[0] = RenderGlobals::Rain();
		fd.weather[2] = view.transparent ? 1.f : 0.f;
		fd.weather[1] = RtShadows() && aoRT ? 1.f : 0.f;     // (the sun's shadow from the rays: uAO's green)
		fd.weather[3] = view.target ? 1.f : device->OutputHeadroom();     // (only what goes to the screen itself)
		{
			const Matrix proj = ProjectionFor(view);
			fd.projection[0] = proj.m[0]; fd.projection[1] = proj.m[5]; fd.projection[2] = view.nearZ;
			fd.projection[3] = view.orthographic ? std::max(view.farZ, view.nearZ + 0.01f) : 0.f;
			fd.viewport[0] = (f32)targetWidth; fd.viewport[1] = (f32)targetHeight; fd.viewport[2] = 1.f / std::max(1u, targetWidth); fd.viewport[3] = 1.f / std::max(1u, targetHeight);
			memcpy(fd.view, viewMatrix.m, sizeof(fd.view));
			{
				memset(fd.heat, 0, sizeof(fd.heat));
				const std::vector<RenderGlobals::HeatPlume> &hot = RenderGlobals::HeatPlumes();
				if (!hot.empty())
				{
					const Vec3 e = view.cameraWorld.GetTranslation();
					std::vector<std::pair<f32, uint32> > near_;
					for (uint32 h = 0; h < hot.size(); h++)
					{
						const f32 d = (hot[h].from - e).magnitude();
						if (hot[h].strength > 0.01f && hot[h].radius > 0.f && d < 60.f) near_.push_back(std::make_pair(d, h));
					}
					std::sort(near_.begin(), near_.end());
					for (uint32 k = 0; k < near_.size() && k < 8; k++)
					{
						const RenderGlobals::HeatPlume &p = hot[near_[k].second];
						f32* a = fd.heat[k * 2]; f32* b = fd.heat[k * 2 + 1];
						a[0] = p.from.x; a[1] = p.from.y; a[2] = p.from.z; a[3] = p.radius;
						b[0] = p.to.x; b[1] = p.to.y; b[2] = p.to.z; b[3] = p.strength;
					}
				}
			}
			for (uint32 g = 0; g < ShaderGlobals::kCount; g++) { const Vec4 &v = ShaderGlobals::Get(g); fd.globals[g][0] = v.x; fd.globals[g][1] = v.y; fd.globals[g][2] = v.z; fd.globals[g][3] = v.w; }
		}
		if (skyLit)
		{
			const Matrix inv = vp.Inverse();
			// (and the clouds': cover, extinction, the slab 1.5-3.5 km up; the wind's drift, steps)
			const f32 seconds = fd.sky[2];
			f32 sd[48] = { inv.m[0], inv.m[1], inv.m[2], inv.m[3], inv.m[4], inv.m[5], inv.m[6], inv.m[7], inv.m[8], inv.m[9], inv.m[10], inv.m[11], inv.m[12], inv.m[13], inv.m[14], inv.m[15],
				// (the cover as a scene means it - 0.52 a sky of scattered clouds: of one level of the slab, its 1.6th power)
				device->PipelineReady(cloudsPipeline) ? std::pow(cloudCover, 1.6f) : 0.f, 0.03f, 1500.f, 3500.f, seconds * 9.f, seconds * 3.f, seconds * 0.004f, (f32)cloudSteps };
			// (last frame's view, to find where these clouds were in its picture; each frame an eighth of the new)
			memcpy(&sd[24], previousViewProjection.m, sizeof(previousViewProjection.m));
			// (sd[43]: seconds since the last frame's clouds - their drift between, for finding them in its picture)
			// (no blending into last frame's clouds: with the steps' offset fixed per pixel it smoothed no noise - it only dragged
			// the clouds behind the camera as the car shook it, a smear that caught up a few frames later: "the sky shakes".
			// Measured under a shaken camera: up to 18 levels off the true picture at their edges; each frame fresh, none.
			// PYROS_CLOUD_HISTORY=1 brings it back)
			static const bool noCloudHistory = getenv("PYROS_CLOUD_HISTORY") == nullptr;
			sd[40] = (cloudHistory && !noCloudHistory) ? 1.f : 0.f; sd[41] = 0.125f; sd[42] = cloudSize;
			sd[43] = (cloudLastSeconds > 0.f) ? std::min(std::max(seconds - cloudLastSeconds, 0.f), 0.25f) : 0.f; cloudLastSeconds = seconds;
			// (the clouds' clock, once a second, into the log - PyrosLog.txt beside the program on Windows: the clouds stood still for
			// seconds on Duarte's PC, then jumped, where they drift on the Mac. PYROS_CLOUD_LOG: every frame)
			{
				static const bool everyFrame = getenv("PYROS_CLOUD_LOG") != nullptr;
				if (sd[16] > 0.f && everyFrame)     // (PYROS_CLOUD_LOG only: once a second, it was most of a player's log)
				{
					cloudLogAt = seconds;
					fprintf(stdout, "[clouds] frame %llu seconds %.4f wind %.2f %.2f cover %.3f steps %.0f history %.0f drawn %d\n", (unsigned long long)frameNumber, seconds, sd[20], sd[21], sd[16], sd[23], sd[40], (int)cloudFrame);
					fflush(stdout);
				}
			}
			// (the clouds' shadow map round the camera, 16 km, its corner snapped to whole texels: it does not crawl)
			{
				const Vec3 e = view.cameraWorld.GetTranslation();
				const f32 texel = cloudGrid[2] / (f32)kCloudShadowSize;
				cloudGrid[0] = std::floor((e.x - cloudGrid[2] * 0.5f) / texel) * texel; cloudGrid[1] = std::floor((e.z - cloudGrid[2] * 0.5f) / texel) * texel;
				cloudGrid[3] = cloudShadow;
			}
			memcpy(&sd[44], cloudGrid, sizeof(cloudGrid));
			device->Upload(skyData, slot * 256, sd, sizeof(sd));
			previousViewProjection = vp;
		}
		FrameProfiler::Instance().End(); FrameProfiler::Instance().Begin("R.Lights");
		WriteLights(scene, view, slot);
		particleSlot = slot; batchSlot = slot;
		BatchFrameStart();
		materialParamsUsed = 0;
		const std::chrono::steady_clock::time_point g0 = std::chrono::steady_clock::now();
		FrameProfiler::Instance().End();
		Gather(scene, view, vp);
		PrepareItems();
		PrepareParticles();
		// (the UI as commands - the scene's, then its overlays' - and the text in the world: made now, recorded later)
		uiReady = device->PipelineReady(uiPipeline);
		uiCommands.clear(); worldTextCommands.clear();
		{
			PYROS_PROFILE_SCOPE("R.PrepareUI");
			if (view.ui)
			{
				PrepareUI(scene, view.width, view.height);
				for (SceneGraph* overlay : overlayScenes) if (overlay) PrepareUI(overlay, view.width, view.height);
			}
			for (uint32 index : worldTextOrder) { UICommand c; if (MakeUICommand(items[index].mesh, vp * items[index].model, true, c)) worldTextCommands.push_back(c); }
		}
		// (which particle layers this frame draws - and the resolve, which takes this frame over its history where they are)
		particlesFull = particlesHalf = false;
		for (const std::pair<f32, ParticleSystem*> &e : particleSystems) (ParticleWantsHalf(e.second) ? particlesHalf : particlesFull) = true;
		{
			const f32 layers[4] = { particlesFull ? 1.f : 0.f, particlesHalf ? 1.f : 0.f, (1.f / 60.f) / std::max(postFrameSeconds, 1.f / 500.f), 0.f };     // (z: as td[54])
			device->Upload(taaData, slot * 256 + 208, layers, sizeof(layers));
		}
		gatherMs = std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - g0).count();
		FrameProfiler::Instance().Begin("R.SunShadowPrep");
		PrepareSunShadow(scene, view, slot);
		// (with a skybox - Gather found it - the sky's table and harmonics are its, all round: the surfaces lit by the sky)
		const gfx::Texture skybox = SkyboxFor(skyboxSource);
		fd.ambient[3] = skybox ? 1.f : 0.f;
		meterBackground = skyOn || skybox;     // (a sky behind everything is light, metered; a cleared background is not)
		meterDepth = meterFrom > view.nearZ && !view.orthographic ? view.nearZ / meterFrom : 0.f;     // (reversed Z, the far plane at infinity: near / distance)
		if (skybox) fd.frame[2] = 1.f;
		device->Upload(frameData, frameOffset, &fd, sizeof(fd));
		const uint32 dynamicOffsets[3] = { frameOffset, slot * kLightDataSlot, slot * kShadowDataSlot };
		particleLightOffset = slot * kLightDataSlot;

		// The frame, as a graph (FrameGraph.h): each pass what it writes and reads, recorded in this order with the
		// barriers between made by the graph
		FrameProfiler::Instance().End(); FrameProfiler::Instance().Begin("R.Record");
		graph.Begin();
		// (render targets made since the last frame: cleared before anything reads them - MakeTexture)
		if (!pendingClears.empty())
		{
			// (the ones still alive: a target remade - a resize - was destroyed before its first frame, and a pass on it has
			// no attachment at all, which WebGPU refuses with the whole frame)
			std::vector<std::pair<gfx::Texture, std::pair<uint32, uint32> > > clears;
			// (and each handle once, its newest: a slot freed and handed out again at once is the new texture, its size the
			// newer entry's)
			std::set<uint32> seen;
			for (size_t k = pendingClears.size(); k-- > 0;)
				if (device->Alive(pendingClears[k].first) && seen.insert(pendingClears[k].first.id).second) clears.push_back(pendingClears[k]);
			pendingClears.clear();
			graph.AddPass("ClearNew", {}, {}, [this, clears](gfx::CommandList* cl)
			{
				for (const std::pair<gfx::Texture, std::pair<uint32, uint32> > &c : clears)
				{
					graph.Use(cl, { { c.first, gfx::Access::ColorTarget } });
					gfx::PassDesc pd; pd.colorCount = 1; pd.colors[0].texture = c.first; pd.colors[0].load = gfx::Load::Clear;
					pd.colors[0].clear[0] = pd.colors[0].clear[1] = pd.colors[0].clear[2] = 0.f; pd.colors[0].clear[3] = 0.f;
					pd.width = c.second.first; pd.height = c.second.second; pd.debugName = "ClearNew";
					cl->BeginPass(pd);
					cl->EndPass();
					graph.Use(cl, { { c.first, gfx::Access::ShaderRead } });
				}
			});
		}
		typedef FrameGraph::Write W;
		const gfx::Access Color = gfx::Access::ColorTarget, Depth = gfx::Access::DepthTarget;
		// The probe seen this frame, filtered into its block: a level of roughness a draw, 256 wide halving to 32
		if (probeFiltered >= 0 && device->PipelineReady(probeFilterPipeline))
		{
			if (!probeFilterGroup)
			{
				gfx::Device::BindGroupEntry e[7];
				for (int i = 0; i < 6; i++) { e[i].binding = (uint32_t)(1 + i); e[i].texture = probeFaces[i]; }
				e[6].binding = 7; e[6].sampler = linearClamp;
				probeFilterGroup = device->CreateBindGroup(probeFilterPipeline, e, 7);
			}
			const uint32 block = (uint32)probeFiltered;
			graph.AddPass("ProbeFilter", { { probeAtlas, Color } }, { probeFaces[0], probeFaces[1], probeFaces[2], probeFaces[3], probeFaces[4], probeFaces[5] }, [=](gfx::CommandList* cl)
			{
				gfx::PassDesc pass;
				pass.colorCount = 1; pass.colors[0].texture = probeAtlas; pass.colors[0].load = gfx::Load::Keep;     // (the other probes' blocks kept)
				pass.width = kProbeColumns * kProbeBlockWidth; pass.height = kProbeRows * kProbeBlockHeight; pass.debugName = "ProbeFilter";
				cl->BeginPass(pass);
				cl->SetPipeline(probeFilterPipeline);
				cl->SetBindGroup(probeFilterGroup, nullptr, 0);
				const uint32 ox = (block % kProbeColumns) * kProbeBlockWidth, oy0 = (block / kProbeColumns) * kProbeBlockHeight;
				uint32 oy = oy0;
				for (uint32 k = 0; k < 6; k++)
				{
					const uint32 lw = std::max(kProbeBlockWidth >> k, 32u), lh = lw / 2;
					cl->SetViewport((f32)ox, (f32)oy, (f32)lw, (f32)lh);
					cl->SetScissor((int32)ox, (int32)oy, lw, lh);
					// (the sharpest level as seen; the rougher ones the more samples their wider lobes want)
					const f32 dd[8] = { (f32)ox, (f32)oy, (f32)lw, (f32)lh, (f32)k / 5.f, k == 0 ? 1.f : k < 3 ? 128.f : 384.f, 0.f, 0.f };
					cl->DrawData(dd, sizeof(dd));
					cl->Draw(3, 1, 0, 0);
					oy += lh;
				}
				cl->EndPass();
			}, true);
		}
		// The sky's tables, then the sun's shadow (cleared even when off: the surfaces sample it either way)
		if (skybox)
			graph.AddPass("SkyboxTables", { { skyViewClouded, Color }, { skySHPartial, Color }, { skySH, Color } }, { skybox }, [=](gfx::CommandList* cl) { RecordSkyboxTables(cl, frameOffset); });
		else if (skyLit && !skyLender)     // (a lender's: drawn by it, read here as they are)
		{
			std::vector<W> w = { { skyView, Color }, { skyViewClouded, Color }, { skySHPartial, Color }, { skySH, Color } };
			if (!transmittanceMade) w.push_back({ transmittance, Color });
			graph.AddPass("SkyTables", w, { cloudNoise }, [=](gfx::CommandList* cl) { RecordSkyTables(cl, frameOffset, slot); });
		}
		// (which of the two cloud pictures this frame draws and shows - chosen here, as the frame is built, and kept by its
		// passes. Read when each pass was recorded, with the frame's end moving it on another thread, a frame now and then
		// showed the last frame's clouds while all else moved: the clouds stopped, then jumped - "the sky shakes", more the
		// higher the frame rate)
		const uint32 cloudCur = cloudFrame & 1;
		if (!skybox && skyLit && cloudCover > 0.f)     // (with a skybox: its own clouds, none of these - nor their shadow)
		{
			const uint32 cur = cloudCur;
			graph.AddPass("Clouds", { { cloudTex[cur], Color } }, { cloudTex[cur ^ 1], skyView, transmittance },
				[=](gfx::CommandList* cl) { RecordClouds(cl, frameOffset, slot, cur); });
			cloudHistory = true; cloudFrame++;     // (the next frame blends into this one's)
			if (cloudShadow > 0.f && !skyLender) graph.AddPass("CloudShadow", { { cloudShadowTex, Color } }, { cloudNoise }, [=](gfx::CommandList* cl) { RecordCloudShadow(cl, frameOffset, slot); });
		}
		else cloudShadowOn = false;
		// (only with something casting: an 8192 x 4096 depth atlas cleared every frame for nothing was a scene without a
		// sun's - and every impostor bake view's - largest cost)
		if (scene && (sunShadowOn || localTilesUsed)) graph.AddPass("Shadows", { { shadowAtlas, Depth } }, {}, [=](gfx::CommandList* cl) { RecordSunShadow(cl, scene, slot); });
		// (the big instanced sets culled instance by instance, before anything draws them)
		// (or, with the solid things' depth to test them by, in the prepass itself, between those and the plants)
		const bool cullByDepth = CullsByDepth();
		if (!cullByDepth) graph.AddPass("InstanceCull", {}, {}, [=](gfx::CommandList* cl) { RecordInstanceCull(cl, slot, false); });
		graph.AddPass("DepthAndAO", { { prepassDepth, Depth }, { velocityTex, Color }, { aoA, Color }, { aoB, Color } }, {},
			[=](gfx::CommandList* cl) { RecordDepthAndAO(cl, scene, frameOffset, cullByDepth); });
		if (mirrorOn)
			graph.AddPass("MirrorPlane", { { mirrorTex, Color }, { mirrorDepth, Depth } }, { prepassDepth, hdrPrevious }, [=](gfx::CommandList* cl) { RecordMirrorPlane(cl, frameOffset); });
		if (((RtShadows() && aoRT) || (RtReflections() && rtReflectTex)) && RtHardware()) BuildRayInstances();
		if (RtShadows() && aoRT)
			graph.AddPass("RTShadows", { { aoRT, Color } }, { prepassDepth, aoA }, [=](gfx::CommandList* cl) { RecordRTShadows(cl, frameOffset); });
		if (RtReflections() && rtReflectTex)
			graph.AddPass("RTReflections", { { rtReflectTex, Color } }, { prepassDepth, skySH, hdrPrevious }, [=](gfx::CommandList* cl) { RecordRTReflections(cl, frameOffset); });

		// (the scene's skybox, where a material has one: its group made here, drawn in the scene pass)
		if (skybox && !skyboxGroup && device->PipelineReady(skyboxPipeline))
		{
			gfx::Device::BindGroupEntry e[3];
			e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
			e[1].binding = 1; e[1].texture = skybox;
			e[2].binding = 2; e[2].sampler = linearClamp;
			skyboxGroup = device->CreateBindGroup(skyboxPipeline, e, 3);
		}
		const bool drawSkybox = skybox && skyboxGroup;
		// Scene pass: linear HDR, reversed Z (what the target and depth held before: not wanted)
		// (what the game asked every view to clear to, over the scene's own: RenderGlobals::BackgroundOverride)
		const Vec4 &backgroundOverride = RenderGlobals::BackgroundOverride();
		const Vec3 clearColour = backgroundOverride.w > 0.f ? SrgbToLinear(Vec3(backgroundOverride.x, backgroundOverride.y, backgroundOverride.z)) : background;
		backdropNow = clearColour;
		// (the systems simulated on the GPU stepped first: their streams are what the scene draws them from)
		{
			bool anyOnGpu = false;
			for (const std::pair<f32, ParticleSystem*> &e : particleSystems) anyOnGpu = anyOnGpu || e.second->SimulatedOnGPU();
			if (anyOnGpu) graph.AddPass("ParticleSim", {}, {}, [=](gfx::CommandList* cl) { RecordParticleSim(cl); });
		}
		graph.AddPass("Scene", { { hdr, Color, true }, { depth, Depth, true, false } },
			{ shadowAtlas, prepassDepth, aoA, skySH, skyView, skyViewClouded, transmittance, cloudShadowTex, hdrPrevious, cloudTex[cloudCur], skybox, mirrorTex },
			[=](gfx::CommandList* cl)
		{
				gfx::PassDesc pass;
				pass.colorCount = 1;
				if (kSceneSamples > 1) { pass.colors[0].texture = msaaColor; pass.colors[0].store = gfx::StoreOp::Resolve; pass.colors[0].resolve = hdr; }
				else { pass.colors[0].texture = hdr; pass.colors[0].store = gfx::StoreOp::Store; }
				pass.colors[0].clear[0] = clearColour.x; pass.colors[0].clear[1] = clearColour.y; pass.colors[0].clear[2] = clearColour.z; pass.colors[0].clear[3] = 1.f;
				pass.depth.texture = depth; pass.depth.clear = 0.f; pass.depth.store = gfx::StoreOp::DontCare;
				pass.width = targetWidth; pass.height = targetHeight; pass.debugName = "Scene";
				cl->BeginPass(pass);
				cl->SetViewport(0.f, 0.f, (f32)targetWidth, (f32)targetHeight);
				if (sceneDepth && scene)
				{
					if (!sceneDepthGroup)
					{
						gfx::Device::BindGroupEntry e[3];
						e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
						e[1].binding = 1; e[1].texture = prepassDepth;
						e[2].binding = 2; e[2].sampler = pointClamp;
						sceneDepthGroup = device->CreateBindGroup(sceneDepthPipeline, e, 3);
					}
					cl->SetPipeline(sceneDepthPipeline);
					cl->SetBindGroup(sceneDepthGroup, &frameOffset, 1);
					cl->Draw(3, 1, 0, 0);
				}

				if (scene)
				{
					gfx::Pipeline bound;
					gfx::BindGroup boundGroup;
					// One draw's data: its matrix (identity for a batch - its instances carry theirs) and its material's values
					// (made while the frame was prepared - PrepareItems)
					auto fillDrawData = [&](const DrawItem &it, const bool batch, DrawData &dd) { memcpy(&dd, &itemData[it.dataIndex], sizeof(dd)); if (batch) AsBatch(dd); };
					// (the same mesh, material and pipeline: drawn as one)
					auto sameBatch = [&](const DrawItem &a, const DrawItem &b)
					{
						return a.gpu == b.gpu && a.material == b.material && a.custom == b.custom && a.pipeline == b.pipeline && a.group == b.group && a.lodFade == 0.f && b.lodFade == 0.f
							&& !a.instances && !b.instances && a.pipelineInstanced == b.pipelineInstanced && !a.skinned && !b.skinned
							&& !(a.material && a.material->GetWearMap());     // (worn: read in its own frame - the draw's matrix, which a batch has not)
					};
					auto drawList = [&](const std::vector<uint32> &order, const bool batching, const bool cutOnly = false)
					{
					// The runs that are drawn as one
					std::vector<std::pair<uint32, uint32> > runs;      // (where in `order`, how many)
					for (size_t k = 0; k < order.size();)
					{
						const DrawItem &a = items[order[k]];
						size_t e = k + 1;
						if (batching && a.pipelineInstanced && device->PipelineReady(a.pipelineInstanced))
							while (e < order.size() && sameBatch(a, items[order[e]])) e++;
						runs.push_back(std::make_pair((uint32)k, (uint32)(e - k)));
						k = e;
					}
					// One draw - a single item, or a batch of `count` from its instances at `batchAt` in the ring
					auto drawOne = [&](const DrawItem &it, const uint32 count, const uint64 batchAt)
					{
						const bool batch = count > 1;
						const gfx::Pipeline pipe = cutOnly ? (batch ? it.cutPipelineInstanced : it.cutPipeline) : batch ? it.pipelineInstanced : it.pipeline;
						const gfx::BindGroup group = it.group;
						if (!(pipe == bound))
						{
							cl->SetPipeline(pipe);
							bound = pipe;
							boundGroup = gfx::BindGroup();
						}
						if (it.custom)
						{
							// (its surface's parameters this frame at their own offset - written as the frame was prepared)
							const uint32 offsets[4] = { dynamicOffsets[0], dynamicOffsets[1], dynamicOffsets[2], it.customParams };
							cl->SetBindGroup(group, offsets, 4);
							boundGroup = gfx::BindGroup();
						}
						else if (!(group == boundGroup))
						{
							cl->SetBindGroup(group, dynamicOffsets, 3);
							boundGroup = group;
						}
						DrawData dd;
						fillDrawData(it, batch, dd);
						cl->DrawData(&dd, sizeof(dd));
						if (!batch) { DrawItemGeometry(cl, it, true); return; }
						cl->SetVertexBuffer(0, it.gpu->vertices, 0);
						cl->SetVertexBuffer(1, batchRing, batchAt);
						cl->SetIndexBuffer(it.sided ? it.gpu->sided : it.gpu->indices, 0, true);
						cl->DrawIndexed(it.sided ? it.gpu->sidedCount : it.gpu->indexCount, count, 0, 0, 0);
					};
					for (const std::pair<uint32, uint32> &r : runs)
					{
						uint64 batchAt = 0;
						if (r.second > 1 && BatchWrite(order, r.first, r.second, batchAt)) drawOne(items[order[r.first]], r.second, batchAt);
						else for (uint32 k = 0; k < r.second; k++) drawOne(items[order[r.first + k]], 1, 0);     // (no room in the ring: one by one)
					}
					};
					cl->BeginMarker("cut");
					// Opaque - the alpha-cut's cuts first, so their light comes at the depth they leave - then the sky behind it,
					// then what is seen through: transparent surfaces (in their order: not batched), particles
					{
						std::vector<uint32> cuts;
						// (what is round the eye ahead of them all - a cockpit, a gun: half the picture, no leaf cut behind it)
						for (uint32 i : opaqueOrder) if (items[i].cutPipeline && items[i].roundEye) cuts.push_back(i);
						for (uint32 i : opaqueOrder) if (items[i].cutPipeline && !items[i].roundEye) cuts.push_back(i);
						if (!cuts.empty()) drawList(cuts, true, true);
					}
					cl->EndMarker(); cl->BeginMarker("lit");
					drawList(opaqueOrder, true);
					cl->EndMarker(); cl->BeginMarker("sky");
				// The sky, behind everything drawn
					// (a skybox in its place, where the scene has one)
				if (drawSkybox)
				{
					cl->SetPipeline(skyboxPipeline);
					cl->SetBindGroup(skyboxGroup, &frameOffset, 1);
					cl->Draw(3, 1, 0, 0);
				}
				else if (skyLit && device->PipelineReady(skyPipeline))
					{
						gfx::BindGroup &skyGroup = skyGroups[cloudCur];
						if (!skyGroup)
						{
							gfx::Device::BindGroupEntry e[5];
							e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
							e[1].binding = 1; e[1].texture = Sky().transmittance;
							e[2].binding = 2; e[2].texture = Sky().skyView;
							e[3].binding = 3; e[3].sampler = linearClamp;
							e[4].binding = 4; e[4].buffer = skyData; e[4].size = 192;
							gfx::Device::BindGroupEntry all[6] = { e[0], e[1], e[2], e[3], e[4], gfx::Device::BindGroupEntry() };
							all[5].binding = 5; all[5].texture = cloudTex[cloudCur];
							skyGroup = device->CreateBindGroup(skyPipeline, all, 6);
						}
						const uint32 offsets[2] = { frameOffset, slot * 256 };
						cl->SetPipeline(skyPipeline);
						cl->SetBindGroup(skyGroup, offsets, 2);
						cl->Draw(3, 1, 0, 0);
					}
					bound = gfx::Pipeline(); boundGroup = gfx::BindGroup();     // (the sky changed both)
					cl->EndMarker(); cl->BeginMarker("see-through");
					drawList(transparentOrder, false);
					cl->EndMarker();
					if (!worldTextOrder.empty() && device->PipelineReady(worldTextPipeline))
					{
						cl->SetPipeline(worldTextPipeline);
						for (const UICommand &c : worldTextCommands) DrawUIMesh(cl, c);     // (PrepareItems' world text)
					}
				}
				cl->EndPass();
		});
		// This frame's picture kept for the next one's reflections - as the scene pass left it, before anything is laid
		// in the air over it: what is in front of a surface for the eye (particles, smoke, fog) is not in front of it for a
		// mirror, and kept in, a glossy floor showed the smoke and sparks over it a second time
		if ((ScreenReflections() || RtReflections() || keepPicture) && hdr && hdrPrevious)
		{
			graph.AddPass("KeepPicture", { { hdrPrevious, gfx::Access::CopyDst } }, {}, [=](gfx::CommandList* cl)
			{
				graph.Use(cl, { { hdr, gfx::Access::CopySrc } });
				cl->CopyTexture(hdr, hdrPrevious);
			});
			hdrPreviousMade = true;
		}
		// Over the picture: the particles - small and streaked ones at full size, big soft ones at half resolution
		if (particlesFull)
			graph.AddPass("Particles", { { particleFullTex, Color }, { hdr, Color } }, { prepassDepth, skySH }, [=](gfx::CommandList* cl) { RecordParticleLayer(cl, frameOffset, false); });
		if (particlesHalf)
			graph.AddPass("HalfParticles", { { particleTex, Color }, { hdr, Color } }, { prepassDepth, skySH }, [=](gfx::CommandList* cl) { RecordParticleLayer(cl, frameOffset, true); });
		// The light in the air - the fog (the sun's SetVolumetric, else the scene's), the lamps' beams (SetVolumetricScattering) -
		// laid over the picture before the smoke
		{
			fogNow = fog;
			if (scene)
				for (IComponent* c : scene->GetLights())
					if (c && c->GetComponentType() == ComponentType::DirectionalLight)
					{
						const DirectionalLight* dl = static_cast<DirectionalLight*>(c);
						const Vec4 &v = dl->GetVolumetric(), &tint = dl->GetVolumetricTint();
						if (v.x > 0.f) { fogNow.density = v.x; fogNow.anisotropy = v.y; fogNow.falloff = v.z; fogNow.maxDistance = v.w > 0.f ? v.w : 150.f; fogNow.tint = Vec3(tint.x, tint.y, tint.z); fogNow.steps = tint.w > 0.f ? tint.w : 32.f; fogNow.baseHeight = 0.f; }
						break;
					}
		}
		if ((!beamLamps.empty() || fogNow.density > 0.f) && device->PipelineReady(beamsPipeline) && device->PipelineReady(beamsCompositePipeline))
		{
			graph.AddPass("Beams", { { beamsTex, Color } }, { prepassDepth, shadowAtlas, cloudShadowTex }, [=](gfx::CommandList* cl) { RecordBeams(cl, frameOffset, slot); });
			graph.AddPass("BeamsComposite", { { hdr, Color } }, { beamsTex, prepassDepth }, [=](gfx::CommandList* cl) { RecordBeamsComposite(cl, frameOffset); });
		}
		// The volumetric smoke and fire, where there is any (VolumetricSmoke), and a screen flash: lit by this scene's lights,
		// marched at half size, laid over the picture - ahead of the temporal resolve, which smooths the march's grain
		{
			bool anyCloud = false;
			for (uint32 i = 0; i < VolumetricSmoke::MaxClouds && !anyCloud; i++) anyCloud = VolumetricSmoke::GetCloud(i).active;
			if (anyCloud && scene) VolumetricSmoke::CaptureLights(scene->GetLights(), ambient);
			// (each cloud's fluid stepped on: FluidVolumes - its grids made, kept or let go here, on the CPU)
			if (fluidsP) Fluids().Prepare();
			const bool anySmoke = fluidsP && Fluids().Any();
			smokeOn = anySmoke;
			if (anySmoke)
			{
				const Vec3 toSun = VolumetricSmoke::GetLightDirection();
				graph.AddPass("Fluid", {}, {}, [=](gfx::CommandList* cl) { Fluids().Record(cl, toSun); });
			}
			if (anySmoke && device->PipelineReady(smokePipeline)) PrepareSmoke(slot);
			if (anySmoke && device->PipelineReady(smokePipeline))
				graph.AddPass("Smoke", { { smokeTex, Color }, { smokeReflectTex, Color } }, { prepassDepth, skySH, hdr }, [=](gfx::CommandList* cl) { RecordSmoke(cl, frameOffset, slot); });
			// (this frame's picture kept for the next one's reflections before the smoke is laid on: the reflections
			// find surfaces in it, and the smoke the eye sees in front of one is not in front of it for a mirror -
			// the smoke a mirror shows is its own, marched along its rays)
			// (kept already, after the scene pass)
			screenFlashNow = VolumetricSmoke::GetScreenFlash(); screenFlashColorNow = VolumetricSmoke::GetScreenFlashColor();
			if ((anySmoke || VolumetricSmoke::GetScreenFlash() > 0.f) && device->PipelineReady(smokeCompositePipeline))
				graph.AddPass("SmokeComposite", { { hdr, Color } }, { smokeTex, smokeReflectTex, prepassDepth }, [=](gfx::CommandList* cl) { RecordSmokeComposite(cl, frameOffset); });
		}
		// The lens and shutter, where any of it is on: shafts, depth of field, motion blur (post.frag) - ahead of the temporal resolve, which smooths their sampling noise
		if ((shaftsStrength > 0.f && skyOn) || dofBlur > 0.f || motionShutter > 0.f)
			graph.AddPass("Post", { { postTex, Color } }, { hdr, velocityTex, prepassDepth }, [=](gfx::CommandList* cl) { RecordPost(cl, view, frameOffset); });
		if (taaOn)
		{
			// (its picture chosen here and kept by the pass, the count moved on here: as the clouds' - not on the render thread,
			// where a turn of the setting from the game's thread could be lost against it)
			const uint32 taaCur = taaFrame & 1;
			graph.AddPass("TemporalAA", { { taaTex[taaCur], Color } }, { hdr, taaTex[taaCur ^ 1], velocityTex, prepassDepth, particleFullTex, particleTex },     // (hdr read, then the result copied into it: Use())
				[=](gfx::CommandList* cl) { RecordTemporalAA(cl, frameOffset, slot, taaCur); });
			taaHistory = true; taaFrame++;
		}
		else if (fxaaOn && device->PipelineReady(fxaaPipeline))
			graph.AddPass("FXAA", { { taaTex[0], Color } }, { hdr }, [=](gfx::CommandList* cl) { RecordFXAA(cl, frameOffset); });
		// (its chain of targets its own: said within it, Use())
		graph.AddPass("BloomAndExposure", {}, { hdr, picture, prepassDepth }, [=](gfx::CommandList* cl) { RecordBloomAndExposure(cl, frameOffset); });
		// Tonemap: the HDR scene into the backbuffer, with its bloom and this frame's exposure; the UI over it
		std::vector<W> tonemapWrites;
		if (view.target) tonemapWrites.push_back({ view.target, Color, true });     // (left sampleable: its reader's)
		// (the tone curve's draw - its bloom, exposure, the scene's grade - with `pipe`: to the screen, or to a texture)
		// (the overlay's lines and triangles as the frame is prepared: scripts may add the next frame's while this is recorded)
		overlayFrameVertices.swap(overlayVertices); overlayFrameBatches.swap(overlayBatches);
		overlayVertices.clear(); overlayBatches.clear();
		// (the screen's lens as the frame is prepared - the tone map is recorded later)
		const bool lensOnNow = !view.target && RenderGlobals::ScreenLens().z > 0.f;
		const Vec4 lensNow = RenderGlobals::ScreenLens(), lensLookNow = RenderGlobals::ScreenLensLook();
		auto drawTonemap = [=](gfx::CommandList* cl, const gfx::Pipeline pipe, gfx::BindGroup* groups)
		{
			const uint32 cur = (uint32)(frameNumber & 1);
			if (!groups[cur])
			{
				gfx::Device::BindGroupEntry e[7];
				e[0].binding = 0; e[0].buffer = frameData; e[0].size = sizeof(FrameData);
				e[1].binding = 1; e[1].texture = picture;
				e[2].binding = 2; e[2].sampler = linearClamp;
				e[3].binding = 3; e[3].texture = bloom[0];
				e[4].binding = 4; e[4].texture = exposureTex[cur];
				e[5].binding = 5; e[5].texture = prepassDepth;     // (where nothing was drawn: the background as it was set)
				e[6].binding = 6; e[6].texture = bloom[kLensBlurLevel];     // (the screen's lens: the picture blurred, outside its circle)
				groups[cur] = device->CreateBindGroup(pipe, e, 7);
			}
			cl->SetPipeline(pipe);
			cl->SetBindGroup(groups[cur], &frameOffset, 1);
			const Grade &g = rec.grade;
			// (the screen's lens - RenderGlobals::ScreenLens - on the picture that goes to the screen only, not a view's texture)
			const bool lensOn = lensOnNow;
			const Vec4 lens = lensNow, lensLook = lensLookNow;
			const f32 dd[52] = {
				g.exposure, g.shoulder, g.temperature, g.tint,
				g.contrast, g.pivot, g.saturation, g.vibrance,
				g.lift.x, g.lift.y, g.lift.z, g.lift.w, g.gamma.x, g.gamma.y, g.gamma.z, g.gamma.w, g.gain.x, g.gain.y, g.gain.z, g.gain.w,
				g.shadowTint.x, g.shadowTint.y, g.shadowTint.z, g.shadowTint.w, g.highlightTint.x, g.highlightTint.y, g.highlightTint.z, g.highlightTint.w,
				g.vignette, g.grain, g.chromatic, g.on ? 1.f : 0.f,
				0.06f * rec.bloomIntensity, backdropNow.x, backdropNow.y, backdropNow.z,
				rec.bloomThreshold, rec.bloomKnee, pipe == tonemapToDisplayPipeline ? 1.f : 0.f, taaOn ? taaSharpen : 0.f,     // (w: the picture sharpened after the temporal resolve)
				lens.x, lens.y, lensOn ? lens.z : 0.f, std::max(lens.w, 1e-4f),
				std::min(std::max(lensLook.x, 0.f), 1.f), std::min(std::max(lensLook.y, 0.f), 1.f), 1.f / (f32)(kBloomLevels - kLensBlurLevel), std::max(lensLook.z, 0.f),
				lensLook.w > 0.f ? std::min(lensLook.w, 1.f) : 1.f, 0.f, 0.f, 0.f };     // (z: into the display texture - sRGB-encoded, for the asset effects)
			cl->DrawData(dd, sizeof(dd));
			cl->Draw(3, 1, 0, 0);
		};
		// (the overlay - an editor's grid, gizmos, debug lines - then the UI over it, in display terms: the scene's, then its overlays')
		auto drawOverlays = [=](gfx::CommandList* cl)
		{
			RecordOverlay(cl, vp, slot);
			if (view.ui)
			{
				RecordUI(cl, uiCommands, view.width, view.height);     // (the scene's and its overlays', made as the frame was prepared)
			}
		};
		// The scene's asset effects (SetAssetEffects), where it has any compiled: the picture in display terms into a texture,
		// each effect on it in turn, then that to the screen
		std::vector<std::pair<AssetEffectGpu*, const AssetEffect*> > effectsNow;
		for (const AssetEffect &e : assetEffects)
			if (AssetEffectGpu* g = AssetEffectFor(e)) if (device->PipelineReady(g->pipeline)) effectsNow.push_back(std::make_pair(g, &e));
		const bool viaDisplay = !effectsNow.empty() && device->PipelineReady(tonemapToDisplayPipeline) && device->PipelineReady(presentPipeline);
		if (viaDisplay)
		{
			for (int k = 0; k < 2; k++)
				if (!displayTex[k])
				{
					gfx::TextureDesc d; d.width = outputWidth; d.height = outputHeight; d.format = kHdrFormat; d.usage = gfx::TexColorTarget | gfx::TexSampled;
					d.debugName = k ? "Renderer.Display B" : "Renderer.Display A";
					displayTex[k] = MakeTexture(d);
				}
			graph.AddPass("Tonemap", { { displayTex[0], Color } }, { picture, prepassDepth }, [=](gfx::CommandList* cl)
			{
				graph.Use(cl, { { displayTex[0], gfx::Access::ColorTarget } });
				gfx::PassDesc pass;
				pass.colorCount = 1; pass.colors[0].texture = displayTex[0]; pass.colors[0].load = gfx::Load::DontCare;
				pass.width = outputWidth; pass.height = outputHeight; pass.debugName = "Tonemap";
				cl->BeginPass(pass);
				cl->SetViewport(0.f, 0.f, (f32)outputWidth, (f32)outputHeight);
				drawTonemap(cl, tonemapToDisplayPipeline, tonemapToDisplayGroups);
				cl->EndPass();
				graph.Use(cl, { { displayTex[0], gfx::Access::ShaderRead } });
			});
			for (size_t k = 0; k < effectsNow.size(); k++)
			{
				const gfx::Texture from = displayTex[k & 1], to = displayTex[(k + 1) & 1];
				AssetEffectGpu* g = effectsNow[k].first;
				const AssetEffect* e = effectsNow[k].second;
				graph.AddPass("PostEffect", { { to, Color } }, { from, prepassDepth }, [=](gfx::CommandList* cl)
				{
					gfx::Device::BindGroupEntry be[4];
					be[0].binding = 0; be[0].buffer = frameData; be[0].size = sizeof(FrameData);
					be[1].binding = 1; be[1].texture = from;
					be[2].binding = 2; be[2].texture = prepassDepth;
					be[3].binding = 3; be[3].sampler = linearClamp;
					const gfx::BindGroup group = device->CreateBindGroup(g->pipeline, be, 4);
					graph.Use(cl, { { to, gfx::Access::ColorTarget } });
					gfx::PassDesc pass;
					pass.colorCount = 1; pass.colors[0].texture = to; pass.colors[0].load = gfx::Load::DontCare;
					pass.width = outputWidth; pass.height = outputHeight; pass.debugName = "PostEffect";
					cl->BeginPass(pass);
					cl->SetViewport(0.f, 0.f, (f32)outputWidth, (f32)outputHeight);
					cl->SetPipeline(g->pipeline);
					cl->SetBindGroup(group, &frameOffset, 1);
					// (its parameters: the scene's, else the effect's own defaults - and what the engine fills: uTime, uLens)
					f32 dd[64] = {};
					for (size_t i = 0; i < g->paramNames.size() && i < 16; i++)
					{
						Vec4 v = g->paramDefaults[i];
						const std::map<std::string, std::vector<f32> >::const_iterator o = e->params.find(g->paramNames[i]);
						if (o != e->params.end()) { const std::vector<f32> &f = o->second; v = Vec4(f.size() > 0 ? f[0] : v.x, f.size() > 1 ? f[1] : v.y, f.size() > 2 ? f[2] : v.z, f.size() > 3 ? f[3] : v.w); }
						if (g->paramNames[i] == "uTime") v = Vec4(RendererSeconds(), 0.f, 0.f, 0.f);
						if (g->paramNames[i] == "uLens") v = Vec4(tanf(view.fovY * 0.5f * (f32)PI / 180.f), (f32)view.width / (f32)std::max(view.height, 1u), 0.f, 0.f);
						dd[i * 4 + 0] = v.x; dd[i * 4 + 1] = v.y; dd[i * 4 + 2] = v.z; dd[i * 4 + 3] = v.w;
					}
					cl->DrawData(dd, sizeof(dd));
					cl->Draw(3, 1, 0, 0);
					cl->EndPass();
					graph.Use(cl, { { to, gfx::Access::ShaderRead } });
					device->Destroy(group);
				});
			}
			const gfx::Texture shown = displayTex[effectsNow.size() & 1];
			std::vector<W> presentWrites;
			if (view.target) presentWrites.push_back({ view.target, Color, true });
			graph.AddPass("Present", presentWrites, { shown }, [=](gfx::CommandList* cl)
			{
				const std::chrono::steady_clock::time_point a0 = std::chrono::steady_clock::now();
				const gfx::Texture back = view.target ? view.target : device->AcquireBackbuffer();
				acquireMs = std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - a0).count();
				gfx::PassDesc pass;
				pass.colorCount = 1; pass.colors[0].texture = back; pass.colors[0].load = gfx::Load::DontCare;
				pass.width = view.width; pass.height = view.height; pass.debugName = "Present";
				cl->BeginPass(pass);
				cl->SetViewport(0.f, 0.f, (f32)view.width, (f32)view.height);
				gfx::Device::BindGroupEntry be[3];
				be[0].binding = 0; be[0].buffer = frameData; be[0].size = sizeof(FrameData);
				be[1].binding = 1; be[1].texture = shown;
				be[2].binding = 2; be[2].sampler = linearClamp;
				const gfx::BindGroup group = device->CreateBindGroup(presentPipeline, be, 3);
				cl->SetPipeline(presentPipeline);
				cl->SetBindGroup(group, &frameOffset, 1);
				cl->Draw(3, 1, 0, 0);
				drawOverlays(cl);
				cl->EndPass();
				device->Destroy(group);
			}, true);
		}
		else
		graph.AddPass("Tonemap", tonemapWrites, { picture, prepassDepth }, [=](gfx::CommandList* cl)
		{
				// (the display's pace shows here too: Metal's nextDrawable waits for one the display let go)
				const std::chrono::steady_clock::time_point a0 = std::chrono::steady_clock::now();
				const gfx::Texture back = view.target ? view.target : device->AcquireBackbuffer();
				acquireMs = std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - a0).count();
				gfx::PassDesc pass;
				pass.colorCount = 1; pass.colors[0].texture = back; pass.colors[0].load = gfx::Load::DontCare;
				pass.width = view.width; pass.height = view.height; pass.debugName = "Tonemap";
				cl->BeginPass(pass);
				cl->SetViewport(0.f, 0.f, (f32)view.width, (f32)view.height);
				if (device->PipelineReady(tonemapPipeline)) drawTonemap(cl, tonemapPipeline, tonemapGroups);
				drawOverlays(cl);
				cl->EndPass();
		}, true);
		// The picture before its exposure, where the view wants it too (a reflection probe's view)
		if (view.hdrCopy && hdr)
			graph.AddPass("CopyHDR", { { view.hdrCopy, gfx::Access::CopyDst } }, {}, [=](gfx::CommandList* cl)
			{
				graph.Use(cl, { { picture, gfx::Access::CopySrc } });
				cl->CopyTexture(picture, view.hdrCopy);
			}, true);
		// The picture's mips (View::mipped): level 0 copied in, then each level the mean of the 2x2 above it (viewmip.frag)
		// drawn into its own target and copied in
		if (view.mipped && view.target && view.mipScratch.size() > 1)
		{
			const gfx::Format f = device->BackbufferFormat();
			if (!viewMipPipeline || viewMipFormat != f)
			{
				gfx::GraphicsPipelineDesc p;
				p.vertex = fullscreenVS; p.fragment = viewMipFS; p.cull = gfx::Cull::None; p.depthTest = p.depthWrite = false;
				p.colorCount = 1; p.colorFormats[0] = f; p.drawDataBytes = 0;
				p.material = { { 1, gfx::BindingKind::Texture2D, false, true }, { 2, gfx::BindingKind::Sampler, false, true } };
				p.debugName = "Renderer.ViewMips"; viewMipPipeline = device->CreatePipeline(p); viewMipFormat = f;
			}
			if (device->PipelineReady(viewMipPipeline))
				graph.AddPass("ViewMips", { { view.mipped, gfx::Access::CopyDst } }, {}, [=](gfx::CommandList* cl)
				{
					graph.Use(cl, { { view.target, gfx::Access::CopySrc } });
					cl->CopyTextureToMip(view.target, view.mipped, 0);
					graph.Use(cl, { { view.target, gfx::Access::ShaderRead } });
					gfx::Texture src = view.target;
					for (size_t k = 1; k < view.mipScratch.size(); k++)
					{
						const gfx::Texture dst = view.mipScratch[k];
						const uint32 w = std::max(1u, view.width >> k), h = std::max(1u, view.height >> k);
						graph.Use(cl, { { dst, gfx::Access::ColorTarget } });
						gfx::PassDesc pd; pd.colorCount = 1; pd.colors[0].texture = dst; pd.colors[0].load = gfx::Load::DontCare;
						pd.width = w; pd.height = h; pd.debugName = "ViewMip";
						cl->BeginPass(pd);
						cl->SetViewport(0.f, 0.f, (f32)w, (f32)h);
						cl->SetPipeline(viewMipPipeline);
						gfx::Device::BindGroupEntry e[2]; e[0].binding = 1; e[0].texture = src; e[1].binding = 2; e[1].sampler = pointClamp;
						const gfx::BindGroup group = device->CreateBindGroup(viewMipPipeline, e, 2);
						cl->SetBindGroup(group);
						cl->Draw(3, 1, 0, 0);
						cl->EndPass();
						device->Destroy(group);
						graph.Use(cl, { { dst, gfx::Access::CopySrc } });
						cl->CopyTextureToMip(dst, view.mipped, (uint32_t)k);
						graph.Use(cl, { { dst, gfx::Access::ShaderRead } });
						src = dst;
					}
					graph.Use(cl, { { view.mipped, gfx::Access::ShaderRead } });
					viewMipsMade = true;
				}, true);
		}
		FrameProfiler::Instance().End();
		// (recorded here, or on the render thread while the caller goes on with its game)
		if (threaded && !view.hostFrame)
		{
			std::unique_lock<std::mutex> l(workerMutex);
			const View v = view;
			workerJob = [this, v, t1]() { ExecuteFrame(v, t1); };
			workerBusy = true;
			workerWake.notify_one();
		}
		else ExecuteFrame(view, t1);
	}

	// The frame as prepared, recorded, submitted and presented: what this reads is the renderer's own - its items, the
	// commands made for the UI, particles and smoke, its targets - never the scene's objects (Render, PrepareItems)
	void SceneRenderer::ExecuteFrame(const View &view, const std::chrono::steady_clock::time_point t1)
	{
		// (how long the frame's recording, submit and present took - RT.Execute in perf.log, wherever it ran: on the render
		// thread its scopes are not the frame thread's and would say nothing)
		struct Took { std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now(); ~Took() { FrameProfiler::Instance().Counter("RT.Execute", std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - t0).count()); } } took;
		gfx::CommandList* cl = device->NewCommandList(name == "The renderer" ? "" : name.c_str());     // (another view's passes told from the picture's own)
		FrameProfiler::Instance().Begin("R.Execute");
		graph.Execute(cl);
		overlayFrameVertices.clear(); overlayFrameBatches.clear();     // (the next frame says its own)
		const std::chrono::steady_clock::time_point s0 = std::chrono::steady_clock::now();
		FrameProfiler::Instance().End(); FrameProfiler::Instance().Begin("R.Submit");
		device->Submit(&cl, 1);
		const std::chrono::steady_clock::time_point s1 = std::chrono::steady_clock::now();
		FrameProfiler::Instance().End(); FrameProfiler::Instance().Begin("R.Present");
		if (!view.hostFrame) device->Present();     // (else the host's, after its own over this)
		submitMs = std::chrono::duration<f64, std::milli>(s1 - s0).count();
		presentMs = std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - s1).count();
		FrameProfiler::Instance().End();
		const std::chrono::steady_clock::time_point s2 = std::chrono::steady_clock::now();
		if (!view.hostFrame) device->EndFrame();
		// (its parts, wherever it ran: recording, submit, present, the frame's end)
		FrameProfiler::Instance().Counter("RT.Record", std::chrono::duration<f64, std::milli>(s0 - took.t0).count());
		FrameProfiler::Instance().Counter("RT.Submit", submitMs);
		FrameProfiler::Instance().Counter("RT.Present", presentMs);
		FrameProfiler::Instance().Counter("RT.EndFrame", std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - s2).count());
		frameNumber++;
		cpuMs = std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - t1).count() - acquireMs;
		waitMs += acquireMs;
	}

}
