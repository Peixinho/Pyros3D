//============================================================================
// Name        : RendererLua.cpp
// Author      : Duarte Peixinho
// Description : See RendererLua.h
//============================================================================

#include <algorithm>
#include <vector>
#include <string>
#include <cstdio>
#include <Pyros3D/Rendering/Renderer/RendererLua.h>
#if defined(LUA_BINDINGS)
#include <Pyros3D/Rendering/Renderer/SceneRenderer.h>
#include <Pyros3D/Rendering/Renderer/SceneView.h>
#include <Pyros3D/Rendering/ColourSpace.h>
#include <Pyros3D/Rendering/ShaderGlobals.h>
#include <Pyros3D/Rendering/GI/SceneGI.h>
#include <Pyros3D/SceneGraph/SceneGraph.h>
#include <Pyros3D/Rendering/Components/Foliage/Foliage.h>

namespace p3d {

	void BindRenderer(sol::state &lua)
	{
		if (lua["Renderer"].valid()) return;
		lua.new_usertype<SceneRenderer>("Renderer", sol::no_constructor,
			"setBackground", [](SceneRenderer &r, const Vec4 &c) { r.SetBackground(SrgbToLinear(Vec3(c.x, c.y, c.z))); },
			"unsetBackground", [](SceneRenderer &r) { r.SetBackground(Vec3(0.f, 0.f, 0.f)); },
			"setGlobalLight", [](SceneRenderer &r, const Vec4 &c) { r.SetAmbient(Vec3(c.x, c.y, c.z)); },
			"enableLOD", [](SceneRenderer &r) { r.SetLOD(true); },
			"disableLOD", [](SceneRenderer &r) { r.SetLOD(false); },
			"activateCulling", [](SceneRenderer &r, sol::optional<int>) { r.SetFrustumCulling(true); },
			"deactivateCulling", [](SceneRenderer &r) { r.SetFrustumCulling(false); },
			"setSky", [](SceneRenderer &r, bool on) { r.SetSky(on); },
			"setHaze", [](SceneRenderer &r, float density) { r.SetHaze(density); },
			// (renderer:prepareMeshes(scene, ms): the scene's two-sided meshes worked out ahead, for every view - how many are left)
			"prepareMeshes", [](SceneRenderer &, SceneGraph* scene, sol::optional<f64> ms) { return (int)SceneRenderer::PrepareMeshes(scene, ms.value_or(4.0)); },
			// (renderer:uploadMeshes(scene, ms): every mesh of the scene on the GPU ahead - how many are left;
			// the frame being recorded on the render thread done first: it reads the same meshes)
			"uploadMeshes", [](SceneRenderer &r, SceneGraph* scene, sol::optional<f64> ms) { SceneRenderer::WaitAllIdle(); return (int)r.UploadMeshes(scene, ms.value_or(4.0)); },
			// (renderer:pendingDraws(): how many of the last frame's draws were not as they will be - a pipeline or a texture still
			// being made; 0: all there, a loading screen can go. renderer:setTextureBudget(ms): what of a frame making textures
			// may take - more under a loading screen; without a number, as it was)
			"pendingDraws", [](SceneRenderer &r) { return (int)r.PendingDraws(); },
			"setTextureBudget", [](SceneRenderer &, sol::optional<f64> ms) { static const f64 usual = SceneRenderer::TextureBudget(); SceneRenderer::TextureBudget() = ms.value_or(usual); },
			// (a game's grass and plants: how far they reach and how many of them, 1 and 1 as authored - a settings menu)
			"setFoliageQuality", [](SceneRenderer &, float reach, float amount) { FoliageComponent::SetQuality(reach, amount); },
			// (renderer:pressFoliage(a, b, radius, height, lean): the grass and plants within radius of a..b laid down - kept at
			// height of their own, leaning lean along a->b - until renderer:unpressFoliage(); how many were laid down)
			"pressFoliage", [](SceneRenderer &, const Vec3 &a, const Vec3 &b, float radius, sol::optional<float> height, sol::optional<float> lean) { return (int)FoliageComponent::Press(a, b, radius, height.value_or(0.25f), lean.value_or(0.6f)); },
			"unpressFoliage", [](SceneRenderer &) { FoliageComponent::Unpress(); },
			// (the scene's reflection probes seen and mirrored, or none: their capture costs nothing then)
			"setReflectionProbes", [](SceneRenderer &r, bool on) { r.SetReflectionProbes(on); },
			"setReflections", [](SceneRenderer &r, bool on, sol::optional<float> reach) { r.SetReflections(on, reach.value_or(150.f)); },
			"setTemporalMotion", [](SceneRenderer &r, float share) { r.SetTemporalMotion(share); },
			// (what the last frame cost the GPU, pass by pass - the heaviest twelve: a game's own performance report from
			// the machine it is slow on)
			"setLocalShadowLimit", [](SceneRenderer &r, float reach, int most) { r.SetLocalShadowLimit(reach, (uint32)std::max(most, 0)); },
			// renderer:setFramePacing(on): frames shown evenly apart. renderer:shown(): how many frames were shown, the ms by
			// which each interval differed from the one before, summed, and how many by over a third of a frame - since the start
			"setFramePacing", [](SceneRenderer &r, const bool on) { r.SetFramePacing(on); },
			"shown", [](SceneRenderer &r) { const gfx::FrameStats &s = r.Stats(); return std::make_tuple((f64)s.shownFrames, s.shownUneven, (f64)s.shownJerks); },
			// renderer:waited(): ms the processor waited since the start - for the GPU (long: it is what limits the frame rate),
			// for an image of the window's, for a frame's turn to be shown
			"waited", [](SceneRenderer &r) { const gfx::FrameStats &s = r.Stats(); return std::make_tuple(s.waitedGpuMs, s.waitedImageMs, s.waitedTurnMs); },
			// renderer:gpuPasses(): { ["Scene"] = ms, ["Scene view/Scene"] = ms, ... } of the newest frame the GPU has finished -
			// every view's, a second one's under its name -, and that frame's number (the same again: nothing new).
			// "+Scene": the time between the pass before and that one - compute, copies, waits
			"gpuPasses", [](SceneRenderer &r, sol::this_state ts) {
				const gfx::FrameStats &s = r.Stats();
				sol::state_view lua(ts);
				sol::table t = lua.create_table();
				std::map<std::string, f64> sum;
				for (const gfx::FrameStats::Pass &p : s.passes) sum[p.name] += p.gpuMs;
				for (const std::pair<const std::string, f64> &p : sum) t[p.first] = p.second;
				return std::make_tuple(t, (f64)s.frame, s.gpuSpanMs > 0.0 ? s.gpuSpanMs : s.gpuMs, r.CpuMilliseconds());
			},
			"gpuStats", [](SceneRenderer &r) {
				const gfx::FrameStats &s = r.Stats();
				std::vector<gfx::FrameStats::Pass> ps = s.passes;
				std::sort(ps.begin(), ps.end(), [](const gfx::FrameStats::Pass &a, const gfx::FrameStats::Pass &b) { return a.gpuMs > b.gpuMs; });
				char b[160]; snprintf(b, sizeof(b), "GPU %.2f ms (span %.2f), CPU %.2f, draws %u |", s.gpuMs, s.gpuSpanMs, r.CpuMilliseconds(), s.draws);
				std::string out = b;
				for (size_t i = 0; i < ps.size() && i < 12; i++) { snprintf(b, sizeof(b), " %s=%.2f", ps[i].name.c_str(), ps[i].gpuMs); out += b; }
				return out;
			},
			// (renderer:setCloudSize(k): 1 as they are, 2 twice as broad and as far apart - fewer, larger clouds)
			"setCloudSize", [](SceneRenderer &r, float size) { r.SetCloudSize(size); },
			"setClouds", [](SceneRenderer &r, float cover, sol::optional<int> steps, sol::optional<float> shadow) { r.SetClouds(cover, (uint32)steps.value_or(40), shadow.value_or(0.45f)); },
			"setAutoExposure", [](SceneRenderer &r, bool on, sol::optional<f32> ev) { r.SetAutoExposure(on, ev.value_or(0.f)); },
			// setExposureMeterFrom(metres): the auto exposure meters only what is that far and further - a cabin's view (0: all)
			"setExposureMeterFrom", [](SceneRenderer &r, f32 metres) { r.SetExposureMeterFrom(metres); },
			"setKeepPicture", [](SceneRenderer &r, bool on) { r.SetKeepPicture(on); },
			// The lens and shutter: setSunShafts(strength), setDepthOfField(focus, range, blur) - blur 0 off - setMotionBlur(shutter,
			// longest: the most smeared, a share of the picture's height - left out, 24 pixels)
			"setSunShafts", [](SceneRenderer &r, f32 strength) { r.SetSunShafts(strength); },
			"setDepthOfField", [](SceneRenderer &r, f32 focus, f32 range, f32 blur) { r.SetDepthOfField(focus, range, blur); },
			"setMotionBlur", [](SceneRenderer &r, f32 shutter, sol::optional<f32> longest) { r.SetMotionBlur(shutter, longest.value_or(0.f)); },
			// (the sun's shadows ray-traced: setRayTracedShadows(on, sun's angular radius in degrees - 0.53 if not said))
			"setRayTracedReflections", [](SceneRenderer &r, bool on) { r.SetRayTracedReflections(on); },
			"setRayTracedShadows", [](SceneRenderer &r, bool on, sol::optional<f32> degrees) { r.SetRayTracedShadows(on, degrees.value_or(0.53f) * 0.017453293f); },
			// (fewer pixels drawn than shown, 0.5..1 - resolved up to the view by the temporal anti-aliasing)
			"setRenderScale", [](SceneRenderer &r, f32 scale) { r.SetRenderScale(scale); },
			// (the anti-aliasing after the MSAA: "taa" - the default - "fxaa", or "none")
			"setAntiAliasing", [](SceneRenderer &r, const std::string &mode) {
				r.SetAntiAliasing(mode == "fxaa" ? SceneRenderer::AntiAliasing::FXAA : mode == "none" ? SceneRenderer::AntiAliasing::None : SceneRenderer::AntiAliasing::TAA); },
			"getAntiAliasing", [](SceneRenderer &r) { const SceneRenderer::AntiAliasing m = r.GetAntiAliasing(); return std::string(m == SceneRenderer::AntiAliasing::FXAA ? "fxaa" : m == SceneRenderer::AntiAliasing::None ? "none" : "taa"); },
			"getRenderScale", [](SceneRenderer &r) { return r.GetRenderScale(); },
			"setShaderGlobal", [](SceneRenderer &, int index, const Vec4 &v) { if (index >= 0) ShaderGlobals::Set((uint32)index, v); },
			// The scene's light (DDGI): bakeGI(scene, { counts = {x, y, z}, rays, passes, sky = {r, g, b} }) solves it,
			// updateGI(scene, probes, hysteresis) traces a share of it again (a light that moves); on the CPU
			"bakeGI", [](SceneRenderer &r, SceneGraph* scene, sol::optional<sol::table> t) {
				SceneRenderer::WaitAllIdle();     // (it uses the device: no frame being recorded meanwhile)
				SceneGISettings s;
				s.enabled = true;
				if (t)
				{
					sol::optional<sol::table> counts = (*t)["counts"];
					if (counts) for (int i = 0; i < 3; i++) s.counts[i] = (*counts)[i + 1].get_or(s.counts[i]);
					s.raysPerProbe = (*t)["rays"].get_or(s.raysPerProbe);
					s.passes = (*t)["passes"].get_or(s.passes);
					sol::optional<sol::table> sky = (*t)["sky"];
					if (sky) s.skyColor = Vec3((*sky)[1].get_or(0.f), (*sky)[2].get_or(0.f), (*sky)[3].get_or(0.f));
				}
				r.ownGIFrame = s.passes; r.ownGIRayCount = s.raysPerProbe;
				return r.SolveGlobalIllumination(scene, s);
			},
			"updateGI", [](SceneRenderer &r, SceneGraph* scene, sol::optional<int> probes, sol::optional<f32> hysteresis) {
				SceneRenderer::WaitAllIdle();
				r.RefreshGlobalIllumination(scene, r.ownGIRayCount, (uint32)std::max(0, probes.value_or(0)), hysteresis.value_or(0.9f));
			},
			"isGIOnGPU", [](SceneRenderer &) { return false; });
	}

	void SetScriptRenderer(sol::state &lua, SceneRenderer* renderer)
	{
		BindRenderer(lua);
		lua["renderer"] = renderer;
		SceneView::SetMainRenderer(renderer);     // (what its scripts' second views are drawn beside)
	}

}
#endif
