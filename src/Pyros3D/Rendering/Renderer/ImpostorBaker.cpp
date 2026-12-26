//============================================================================
// Name        : ImpostorBaker.cpp
// Author      : Duarte Peixinho
// Description : Octahedral impostors made by the engine - see ImpostorBaker.h
//============================================================================

#include <Pyros3D/Rendering/Renderer/ImpostorBaker.h>
#include <atomic>
#include <Pyros3D/Rendering/Renderer/SceneRenderer.h>
#include <Pyros3D/Utils/Bindings/PyrosEmbind.h>
#include <Pyros3D/Rendering/Device/RenderDevice.h>
#include <Pyros3D/SceneGraph/SceneGraph.h>
#include <Pyros3D/GameObjects/GameObject.h>
#include <Pyros3D/Rendering/Components/Rendering/RenderingComponent.h>
#include <Pyros3D/Assets/Renderable/Models/Model.h>
#include <Pyros3D/Assets/Renderable/Primitives/Shapes/ImpostorQuad.h>
#include <Pyros3D/Materials/GenericShaderMaterials/GenericShaderMaterial.h>
#include <Pyros3D/Materials/CustomShaderMaterials/CustomShaderMaterial.h>
#include <Pyros3D/Materials/GenericShaderMaterials/ShaderLib.h>
#include <Pyros3D/Assets/Texture/Texture.h>
#include <Pyros3D/Assets/Texture/PaintableImage.h>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <fstream>
#include <thread>
#include <future>
#include <chrono>
#include <mutex>
#include <map>
#include <cstring>
#include <cstdlib>
#include <cmath>

namespace p3d {

	bool BakeOctahedralImpostor(gfx::Device* device, SceneRenderer &renderer, const std::shared_ptr<GameObject> &subject,
		const uint32 frames, const uint32 size, const bool hostFrame, OctahedralImpostorBake &out, std::string &err, const bool fullSphere,
		const uint32 firstView, const uint32 viewCount, const int onlyPhase, std::vector<gfx::Texture>* keepTargets, std::vector<std::vector<uint8_t> >* readBackIn)
	{
		if (!device || !subject) { err = "no device or nothing to bake"; return false; }
		const uint32 N = std::max(2u, std::min(16u, frames));
		const uint32 F = std::max(32u, std::min(1024u, size));
		// A view of its own, the light switched off for the surface's outputs - see the loop
		SceneRenderer* r2r = &renderer;
		// (the view's target: the device's backbuffer format, as an editor view's - the bytes read back are what was said)
		gfx::TextureDesc td; td.width = td.height = F; td.format = device->BackbufferFormat();
		td.usage = gfx::TexColorTarget | gfx::TexSampled | gfx::TexCopySrc; td.debugName = "Renderer.ImpostorBake";
		const gfx::Texture target = device->CreateTexture(td);
		auto draw = [&](SceneGraph* sc, View vw, const gfx::Texture into) { vw.target = into; vw.hostFrame = hostFrame; r2r->Render(sc, vw); };
		// (each view's three pictures into targets of their own - all drawn first, then all read back: read back one by one,
		// each read waited for the GPU to finish the draw just made, 20 ms apiece, 432 times a bake)
		std::vector<gfx::Texture> targets;
		auto targetFor = [&](const size_t i) { while (targets.size() <= i) targets.push_back(device->CreateTexture(td)); return targets[i]; };
		r2r->SetToneCurve(false); r2r->SetAutoExposure(false, 0.f); r2r->SetTemporalAA(false); r2r->SetBackground(Vec3(0.f, 0.f, 0.f));

		SceneGraph* scene = new SceneGraph();
		scene->Add(subject);
		std::shared_ptr<GameObject> cam = std::make_shared<GameObject>();
		scene->Add(cam);
		scene->Update(0);

		// Its bounds, in its own space: every renderable's box through its owner's transform
		Vec3 bmin, bmax; bool any = false;
		std::function<void(GameObject*)> visit = [&](GameObject* g) {
			for (size_t c = 0; c < g->GetComponents().size(); c++)
				if (RenderingComponent* rc = dynamic_cast<RenderingComponent*>(g->GetComponents()[c].get()))
				{
					if (!rc->GetRenderable()) continue;
					const Vec3 lo = rc->GetRenderable()->GetBoundingMinValue(), hi = rc->GetRenderable()->GetBoundingMaxValue();
					const Matrix m = g->GetWorldTransformation();
					for (int k = 0; k < 8; k++)
					{
						const Vec3 p = m * Vec3(k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z);
						if (!any) { bmin = bmax = p; any = true; }
						bmin = Vec3(Min(bmin.x, p.x), Min(bmin.y, p.y), Min(bmin.z, p.z));
						bmax = Vec3(Max(bmax.x, p.x), Max(bmax.y, p.y), Max(bmax.z, p.z));
					}
				}
			for (size_t i = 0; i < g->GetChildren().size(); i++) visit(g->GetChildren()[i].get());
		};
		visit(subject.get());
		if (!any) { delete scene; device->Destroy(target); err = "nothing to bake"; return false; }
		// on its own upright axis (what an instance turns about), at half its height
		const f32 centreY = 0.5f * (bmin.y + bmax.y);
		const Vec3 C(0.f, centreY, 0.f);
		// (the farthest point of the tree itself from the centre, not its box's corner: a round crown's box
		// corners stand a third further out, and every view would spend that much of its picture on nothing)
		f32 radius = 0.f;
		std::function<void(GameObject*)> reach = [&](GameObject* g) {
			const Matrix m = g->GetWorldTransformation();
			for (size_t c = 0; c < g->GetComponents().size(); c++)
				if (RenderingComponent* rc = dynamic_cast<RenderingComponent*>(g->GetComponents()[c].get()))
					if (rc->GetRenderable())
						for (size_t gi = 0; gi < rc->GetRenderable()->Geometries.size(); gi++)
						{
							const std::vector<Vec3> &v = rc->GetRenderable()->Geometries[gi]->GetVertexData();
							for (size_t k = 0; k < v.size(); k++) radius = Max(radius, (m * v[k] - C).magnitude());
						}
			for (size_t i = 0; i < g->GetChildren().size(); i++) reach(g->GetChildren()[i].get());
		};
		reach(subject.get());
		if (radius <= 0.f)
			for (int k = 0; k < 8; k++)
			{
				const Vec3 p(k & 1 ? bmax.x : bmin.x, k & 2 ? bmax.y : bmin.y, k & 4 ? bmax.z : bmin.z);
				radius = Max(radius, (p - C).magnitude());
			}
		radius *= 1.02f;   // (a leaf's edge, filtered, not cut off)

		auto hemiOctDecode = [](f32 ex, f32 ey) {
			const f32 tx = (ex + ey) * 0.5f, ty = (ex - ey) * 0.5f;
			return Vec3(tx, 1.f - fabsf(tx) - fabsf(ty), ty).normalize();
		};
		auto halfToFloat = [](uint16_t h) -> f32 {
			const uint32 s = (h >> 15) & 1, e = (h >> 10) & 31, m = h & 1023;
			uint32 f;
			if (e == 0) { if (m == 0) f = s << 31; else { int ee = -1; uint32 mm = m; do { ee++; mm <<= 1; } while (!(mm & 1024)); f = (s << 31) | ((uint32)(127 - 15 - ee) << 23) | ((mm & 1023) << 13); } }
			else if (e == 31) f = (s << 31) | 0x7f800000 | (m << 13);
			else f = (s << 31) | ((e - 15 + 127) << 23) | (m << 13);
			f32 r; memcpy(&r, &f, 4); return r;
		};
		auto toSrgb8 = [](f32 c) {
			c = Max(0.f, Min(1.f, c));
			c = c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1.f / 2.4f) - 0.055f;
			return (unsigned char)(c * 255.f + 0.5f);
		};

		const uint32 A = N * F;
		// (the atlases kept in `out` from one call to the next: a bake spread over frames - firstView, viewCount - fills
		// them a few views at a time)
		const bool firstCall = firstView == 0 || out.albedo.size() != (size_t)A * A * 4;
		if (firstCall) { out.albedo.assign((size_t)A * A * 4, 0); out.normals.assign((size_t)A * A * 4, 0); }
		std::vector<unsigned char> &albedo = out.albedo, &normals = out.normals;
		const uint32 lastView = std::min(N * N, firstView + std::min(viewCount, N * N));
		bool ok = true, notReady = false;
		std::vector<std::vector<uint8_t> > readBack;
		// (onlyPhase 0: drawn only, into *keepTargets, for the caller to read back; 1: taken in only, from *readBackIn)
		if (onlyPhase == 0 && keepTargets) targets.swap(*keepTargets);
		for (int phase = onlyPhase == 1 ? 1 : 0; phase < (onlyPhase == 0 ? 1 : 2) && ok; phase++)     // (0: every view drawn; 1: every view read back and taken in)
		{
		// (all of them read back at once, between the two: one submission, one wait - or read already, by the caller)
		if (phase == 1 && readBackIn) readBack.swap(*readBackIn);
		else if (phase == 1 && !targets.empty() && !device->ReadTextures(targets.data(), (uint32_t)targets.size(), readBack)) { ok = false; err = "read back failed"; break; }
		for (uint32 fy = 0; fy < N && ok && !notReady; fy++)
			for (uint32 fx = 0; fx < N && ok && !notReady; fx++)
			{
				if (fy * N + fx < firstView || fy * N + fx >= lastView) continue;     // (another call's views)
				const size_t slot = (size_t)(fy * N + fx - firstView) * 3;
				// the frame's direction (grid cell -> -1..1 -> hemi-octahedral)
				const f32 ex = (f32)fx / (f32)(N - 1) * 2.f - 1.f, ey = (f32)fy / (f32)(N - 1) * 2.f - 1.f;
				// (the frame's way: the upper half's, or - a full sphere - the octahedron's, its lower half folded to the corners)
				Vec3 d;
				if (fullSphere)
				{
					Vec3 o(ex, 1.f - fabsf(ex) - fabsf(ey), ey);
					if (o.y < 0.f) { const f32 ox = o.x; o.x = (1.f - fabsf(o.z)) * (ox >= 0.f ? 1.f : -1.f); o.z = (1.f - fabsf(ox)) * (o.z >= 0.f ? 1.f : -1.f); }
					d = o.normalize();
				}
				else d = hemiOctDecode(ex, ey);
				const Vec3 up0 = fabsf(d.y) > 0.999f ? Vec3(0.f, 0.f, -1.f) : Vec3(0.f, 1.f, 0.f);
				const Vec3 r = up0.cross(d).normalize();
				const Vec3 u = d.cross(r);
				const f32 dist = radius * 3.f;
				const Vec3 eye = C + d * dist;
				// the camera's frame written out (right r, up u, looking down -d): the same basis the shader
				// rebuilds, whatever LookAt's own convention is
				Matrix world;
				world.identity();
				world.m[0] = r.x; world.m[1] = r.y; world.m[2] = r.z;
				world.m[4] = u.x; world.m[5] = u.y; world.m[6] = u.z;
				world.m[8] = d.x; world.m[9] = d.y; world.m[10] = d.z;
				world.m[12] = eye.x; world.m[13] = eye.y; world.m[14] = eye.z;
				cam->SetTransformationMatrix(world);
				scene->Update(0);
				// This view's surface, in one form whichever renderer drew it: its albedo (sRGB bytes), its normal in view space
				// (x right, y up, z toward the camera; zero where nothing was drawn) and its depth across the view (0 near, 1 far
				// or nothing) - rows from the top
				std::vector<unsigned char> albB((size_t)F * F * 3, 0);
				std::vector<Vec3> nrmV((size_t)F * F, Vec3(0.f, 0.f, 0.f));
				std::vector<f32> depV((size_t)F * F, 1.f);
				bool haveDepth = false;
				{
					// (three views of the surface's own outputs - SetDebugView 6, 7, 8 - on black, read back)
					View v;
					v.cameraWorld = world; v.orthographic = true; v.orthoHeight = radius * 2.f;
					v.nearZ = dist - radius * 1.1f; v.farZ = dist + radius * 1.1f; v.width = v.height = F;
					std::vector<uint8_t> px[3];
					for (int k = 0; k < 3 && ok; k++)
					{
						if (phase == 1)
						{
							if (slot + (size_t)k >= readBack.size() || readBack[slot + k].size() != (size_t)F * F * 4) { ok = false; err = "read back failed"; }
							else px[k].swap(readBack[slot + k]);
							continue;
						}
						const gfx::Texture into = targetFor(slot + (size_t)k);
						r2r->SetDebugView(6 + k);
						// (drawn again, a moment apart, while any of it was left undrawn: its pipelines are made as it is first drawn,
						// and until they are its draws are skipped - the first view came out black, on WebGPU every view)
						draw(scene, v, into);
						// (a bake spread over frames does not wait: the slice is given up, its pipelines left to be made, and
						// drawn again next frame - waited for here, the first slice stood still the game 1.5 s on Vulkan)
						if (onlyPhase == 0 && r2r->PendingDraws() > 0) { device->PollPipelines(); notReady = true; break; }
						for (int again = 0; again < 600 && r2r->PendingDraws() > 0; again++)
						{
							device->PollPipelines();
							std::this_thread::sleep_for(std::chrono::milliseconds(5));
							draw(scene, v, into);
						}
					}
					if (phase == 0 || notReady) continue;     // (drawn: read back in the second pass)
					if (!ok) break;
					const gfx::Format bf = device->BackbufferFormat();
					const bool bgra = bf == gfx::Format::BGRA8 || bf == gfx::Format::BGRA8_sRGB;
					for (size_t t = 0; t < (size_t)F * F; t++)
					{
						const uint8_t* n8 = &px[1][t * 4];
						const f32 nx = (bgra ? n8[2] : n8[0]) / 255.f, ny = n8[1] / 255.f, nz = (bgra ? n8[0] : n8[2]) / 255.f;
						if (nx + ny + nz < 0.02f) continue;     // (the black behind: nothing drawn)
						nrmV[t] = Vec3(nx * 2.f - 1.f, ny * 2.f - 1.f, nz * 2.f - 1.f);
						const uint8_t* a8 = &px[0][t * 4];
						albB[t * 3] = bgra ? a8[2] : a8[0]; albB[t * 3 + 1] = a8[1]; albB[t * 3 + 2] = bgra ? a8[0] : a8[2];
						depV[t] = px[2][t * 4 + 1] / 255.f;
					}
					haveDepth = true;
				}
				// The crown's own shadow, the same whatever the sun: how much of the leaves round a point stand
				// in front of it, from this view's depth (orthographic: linear, 0..1 across 2.2 radii). A leaf deep
				// in the crown, seen through a gap, is mostly shut in; one on the outside is open. (Without it an
				// impostor was every leaf in full sun - flat and lighter than the tree it stood for.)
				std::vector<f32> occ((size_t)F * F, 1.f);
				if (haveDepth)
				{
					auto depthAt = [&](int x, int y) {
						x = std::max(0, std::min((int)F - 1, x)); y = std::max(0, std::min((int)F - 1, y));
						return depV[(size_t)y * F + x];
					};
					const int R = std::max(2, (int)(F * 0.06f));                 // (a disc of an eighth of the radius... in pixels)
					const f32 nearDz = 0.04f / 2.2f, farDz = 0.6f / 2.2f;        // (in front by 0.04 to 0.6 radii counts - not near/far: Windows' headers make those empty macros)
					static const f32 kDisc[16][2] = { {0.18f,0.05f},{-0.31f,0.22f},{0.07f,-0.44f},{0.52f,0.33f},{-0.58f,-0.27f},{0.29f,-0.71f},{-0.12f,0.79f},{0.81f,-0.18f},
						{-0.86f,0.31f},{0.45f,0.82f},{-0.47f,-0.80f},{0.95f,0.21f},{-0.22f,-0.97f},{-0.93f,-0.05f},{0.69f,-0.69f},{-0.62f,0.73f} };
					for (int y = 0; y < (int)F; y++)
						for (int x = 0; x < (int)F; x++)
						{
							const f32 z = depV[(size_t)y * F + x];
							if (z >= 0.9999f) continue;
							int shut = 0;
							for (int k = 0; k < 16; k++)
							{
								const f32 dzk = z - depthAt(x + (int)(kDisc[k][0] * R), y + (int)(kDisc[k][1] * R));
								if (dzk > nearDz && dzk < farDz) shut++;
							}
							occ[(size_t)y * F + x] = 1.f - (f32)shut / 16.f;
						}
				}
				else if (fy == 0 && fx == 0) fprintf(stderr, "bake_octahedral_impostor: depth not read back - no crown occlusion\n");
				// The normal atlas (the depth layout - GenericShaderMaterial::SetImpostorDepth): RG the normal in the object's own
				// frame, octahedral (y the pole), B the depth across the view (0.5 the view's plane through the centre), A the
				// crown's occlusion. Every texel of the view written: an empty one takes the nearest drawn one's normal, depth and
				// colour (coverage still none) - the shader's depth parallax reads the depth where nothing was drawn and moves
				// from there, so it must go on smoothly past the outline; and the colour bilinear filtering pulls in at the
				// edge is the leaf's own, not the black - nor the next view's, as a bleed over the whole atlas left it
				std::vector<int32> from((size_t)F * F, -1);
				{
					std::vector<int64> best((size_t)F * F, INT64_MAX);
					for (size_t t = 0; t < (size_t)F * F; t++)
						if (nrmV[t].magnitude() >= 0.5f) { from[t] = (int32)t; best[t] = 0; }
					static const int32 kFwd[4][2] = { { -1, 0 }, { 0, -1 }, { -1, -1 }, { 1, -1 } }, kBwd[4][2] = { { 1, 0 }, { 0, 1 }, { 1, 1 }, { -1, 1 } };
					for (int pass = 0; pass < 2; pass++)     // (two sweeps of nearest-source propagation: Texture's BleedTransparentEdges)
						for (int32 j = 0; j < (int32)F; j++)
							for (int32 i = 0; i < (int32)F; i++)
							{
								const int32 x = pass == 0 ? i : (int32)F - 1 - i, y = pass == 0 ? j : (int32)F - 1 - j;
								const size_t t = (size_t)y * F + x;
								if (best[t] == 0) continue;
								for (int k = 0; k < 4; k++)
								{
									const int32 nx = x + (pass == 0 ? kFwd[k][0] : kBwd[k][0]), ny = y + (pass == 0 ? kFwd[k][1] : kBwd[k][1]);
									if (nx < 0 || ny < 0 || nx >= (int32)F || ny >= (int32)F) continue;
									const int32 s = from[(size_t)ny * F + nx];
									if (s < 0) continue;
									const int64 dx = (int64)(s % (int32)F) - x, dy = (int64)(s / (int32)F) - y, d2 = dx * dx + dy * dy;
									if (d2 < best[t]) { best[t] = d2; from[t] = s; }
								}
							}
				}
				for (uint32 y = 0; y < F; y++)
					for (uint32 x = 0; x < F; x++)
					{
						const size_t t0 = (size_t)y * F + x;
						const size_t di = ((size_t)(fy * F + y) * A + (fx * F + x)) * 4;
						if (from[t0] < 0) continue;          // (nothing drawn in the whole view: left clear)
						const size_t t = (size_t)from[t0];
						const Vec3 nv = nrmV[t];
						// view space (x right, y up, z toward the camera) into the object's own frame
						const Vec3 n = (r * nv.x + u * nv.y + d * nv.z) * (1.f / nv.magnitude());
						albedo[di] = albB[t * 3]; albedo[di + 1] = albB[t * 3 + 1]; albedo[di + 2] = albB[t * 3 + 2];
						albedo[di + 3] = t == t0 ? 255 : 0;
						const f32 l1 = fabsf(n.x) + fabsf(n.y) + fabsf(n.z);
						f32 ox = n.x / l1, oz = n.z / l1;
						if (n.y < 0.f) { const f32 px = ox; ox = (1.f - fabsf(oz)) * (px >= 0.f ? 1.f : -1.f); oz = (1.f - fabsf(px)) * (oz >= 0.f ? 1.f : -1.f); }
						normals[di] = (unsigned char)((ox * 0.5f + 0.5f) * 255.f + 0.5f);
						normals[di + 1] = (unsigned char)((oz * 0.5f + 0.5f) * 255.f + 0.5f);
						normals[di + 2] = (unsigned char)(Max(0.f, Min(1.f, haveDepth ? depV[t] : 0.5f)) * 255.f + 0.5f);     // (no depth read back: the plane - no shift)
						// (alpha: the crown's occlusion - for an impostor's shading to darken the leaves by)
						normals[di + 3] = (unsigned char)(Max(0.f, Min(1.f, occ[t])) * 255.f + 0.5f);
					}
			}
		}
		delete scene;
		device->Destroy(target);
		if (onlyPhase == 0 && keepTargets && !notReady) keepTargets->swap(targets);     // (not ready: none kept - the caller tries again)
		for (gfx::Texture t : targets) device->Destroy(t);
		if (!ok) return false;
		if (onlyPhase == 0) return true;     // (drawn: taken in by a later call)
		out.frames = N; out.size = F; out.radius = radius; out.centre = centreY; out.fullSphere = fullSphere;
		if (lastView < N * N) return true;     // (more views to come, in later calls)
		// Views whose colour came back black where their shape was drawn (the colour draw skipped - its pipeline not made yet -
		// while the normals' was not): seen from that way the impostor was a black tree. A view mostly black takes a whole
		// neighbouring view's place; a few black points are dropped
		{
			std::vector<char> bad((size_t)N * N, 0);
			for (uint32 c = 0; c < N * N; c++)
			{
				const uint32 cx = c % N, cy = c / N;
				size_t cov = 0, blk = 0;
				for (uint32 y = 0; y < F; y++)
					for (uint32 x = 0; x < F; x++)
					{
						const size_t di = ((size_t)(cy * F + y) * A + (cx * F + x)) * 4;
						if (!albedo[di + 3]) continue;
						cov++;
						if (albedo[di] < 3 && albedo[di + 1] < 3 && albedo[di + 2] < 3) blk++;
					}
				if (cov && blk * 5 > cov) bad[c] = 1;
				else if (blk)
					for (uint32 y = 0; y < F; y++)
						for (uint32 x = 0; x < F; x++)
						{
							const size_t di = ((size_t)(cy * F + y) * A + (cx * F + x)) * 4;
							if (albedo[di + 3] && albedo[di] < 3 && albedo[di + 1] < 3 && albedo[di + 2] < 3) { albedo[di + 3] = 0; normals[di] = normals[di + 1] = normals[di + 2] = normals[di + 3] = 0; }
						}
			}
			size_t mended = 0;
			for (uint32 c = 0; c < N * N; c++)
			{
				if (!bad[c]) continue;
				const int cx = (int)(c % N), cy = (int)(c / N);
				int from = -1;
				for (int dist = 1; dist < (int)N && from < 0; dist++)
				{
					const int cand[4][2] = { { cx - dist, cy }, { cx + dist, cy }, { cx, cy - dist }, { cx, cy + dist } };
					for (int k = 0; k < 4 && from < 0; k++)
						if (cand[k][0] >= 0 && cand[k][0] < (int)N && cand[k][1] >= 0 && cand[k][1] < (int)N && !bad[(size_t)cand[k][1] * N + cand[k][0]])
							from = cand[k][1] * (int)N + cand[k][0];
				}
				const uint32 fx = from >= 0 ? (uint32)from % N : 0, fy = from >= 0 ? (uint32)from / N : 0;
				for (uint32 y = 0; y < F; y++)
				{
					const size_t di = ((size_t)(cy * F + y) * A + (cx * F)) * 4, si = ((size_t)(fy * F + y) * A + (fx * F)) * 4;
					if (from >= 0) { memcpy(&albedo[di], &albedo[si], (size_t)F * 4); memcpy(&normals[di], &normals[si], (size_t)F * 4); }
					else { memset(&albedo[di], 0, (size_t)F * 4); memset(&normals[di], 0, (size_t)F * 4); }
				}
				mended++;
			}
			if (mended) fprintf(stderr, "[renderer] impostor: %zu of %u views came out black - taken from their neighbours\n", mended, N * N);
		}
		// (nothing drawn into it - every view left undrawn - is no impostor: a quad of nothing, where the model was)
		size_t covered = 0;
		for (size_t t = 3; t < albedo.size(); t += 4) covered += albedo[t] != 0;
		if (covered == 0) { err = "nothing was drawn (its pipelines never became ready)"; return false; }
		return true;
	}

	namespace
	{
		// (state: 0 asked, 1 made, 2 could not be, 3 its cached pictures being read on a thread - `reading`)
		struct BankItem
		{
			int state = 0; ImpostorBank::Entry entry; std::string path; std::shared_ptr<IMaterial> material;
			std::shared_future<std::shared_ptr<OctahedralImpostorBake> > reading; std::string base;
		};
		std::mutex bankMutex;
		std::map<std::string, BankItem> bankItems;     // (by MaterialKey: the model and the material's values)
		std::vector<std::string> bankQueue;
		// (made: its two pictures, whether they are in their files yet, the frames since)
		struct InMemory { std::weak_ptr<Texture> albedo, normal; std::shared_ptr<std::atomic<bool> > written; uint32 frames = 0; };
		std::vector<InMemory> bankInMemory;
		void NoteInMemory(const ImpostorBank::Entry &e, const std::shared_ptr<std::atomic<bool> > &written)
		{
			InMemory m; m.albedo = e.albedo; m.normal = e.normal; m.written = written;
			bankInMemory.push_back(m);
		}
		// What an impostor of the model looks like through this material: its colour, maps and shine - not which object it
		// is (ten thousand teapots of one grey, each its own material, are one impostor)
		std::string MaterialKey(const std::string &path, const std::shared_ptr<IMaterial> &material)
		{
			std::string k = path;
			const GenericShaderMaterial* gm = dynamic_cast<const GenericShaderMaterial*>(material.get());
			// (a material of its own - a rock's, a .mat's - by what it is too: its surface, parameters and textures. By its
			// address it was another material every run, and every instance's - the impostors baked on disk were never
			// found again, a whole island's rocks baked anew at each start, and two of one rock baked twice)
			if (const CustomShaderMaterial* cm = dynamic_cast<const CustomShaderMaterial*>(material.get()))
			{
				uint64 h = 14695981039346656037ull;
				auto mix = [&h](const std::string &s) { for (unsigned char ch : s) { h ^= ch; h *= 1099511628211ull; } h ^= 0xff; h *= 1099511628211ull; };
				mix(cm->GetShaderFile()); mix(cm->GetSurfaceSource());
				for (const std::string &n : cm->GetParameterNames())
				{
					const Vec4 v = cm->GetParameter(n);
					char b[128]; snprintf(b, sizeof(b), "%s=%.4f,%.4f,%.4f,%.4f", n.c_str(), v.x, v.y, v.z, v.w); mix(b);
				}
				for (size_t t = 0; t < cm->textures.size(); t++) mix(cm->textures[t] ? cm->textures[t]->GetFilename() : std::string("-"));
				char b[64]; snprintf(b, sizeof(b), "|custom:%016llx|%d", (unsigned long long)h, (int)cm->GetCullFace());
				return k + b;
			}
			if (!gm) return material ? k + "|" + std::to_string((unsigned long long)(uintptr_t)material.get()) : k;
			char b[256];
			const Vec4 &c = gm->GetColor(), &sp = gm->GetSpecular();
			snprintf(b, sizeof(b), "|%llx|%.4f,%.4f,%.4f,%.4f|%.4f,%.4f,%.4f|%.3f,%.3f", (unsigned long long)gm->GetOptions(), c.x, c.y, c.z, c.w, sp.x, sp.y, sp.z, gm->GetRoughness(), gm->GetMetallic());
			k += b;
			if (gm->GetColorMap()) k += "|" + gm->GetColorMap()->GetFilename();
			return k;
		}
		bool bankEnabled = !(std::getenv("PYROS_AUTO_IMPOSTOR") && std::getenv("PYROS_AUTO_IMPOSTOR")[0] == '0');
		const uint32 kBankFrames = 12, kBankSize = 128;     // (a full sphere: 144 views, every way round - 1536 square)

		std::string BankCacheDir()
		{
			namespace fs = std::filesystem;
			std::error_code ec;
			const char* env = std::getenv("PYROS_IMPOSTOR_CACHE");
			const fs::path dir = env && env[0] ? fs::path(env) : fs::temp_directory_path(ec) / "pyros3d-impostors";
			fs::create_directories(dir, ec);
			return dir.string();
		}
		// A path as every install of the game has it: forward slashes, and relative to the game's folder where it is under it
		// (a model loaded by its full path - C:\Users\<who>\Downloads\<package>\assets/... - was a new impostor in each
		// folder the game was unzipped to, and on each machine)
		std::string Portable(std::string s)
		{
			namespace fs = std::filesystem;
			std::replace(s.begin(), s.end(), '\\', '/');
			std::error_code ec;
			std::string root = fs::current_path(ec).string();
			if (ec || root.empty()) return s;
			std::replace(root.begin(), root.end(), '\\', '/');
			if (root.back() != '/') root += '/';
			auto lower = [](std::string t) { for (char &c : t) c = (char)std::tolower((unsigned char)c); return t; };
#ifdef _WIN32
			const std::string hay = lower(s), needle = lower(root);
#else
			const std::string &hay = s, &needle = root;
#endif
			std::string out; size_t from = 0;
			for (size_t at = hay.find(needle); at != std::string::npos; at = hay.find(needle, from))
			{ out.append(s, from, at - from); from = at + needle.size(); }
			out.append(s, from, std::string::npos);
			return out;
		}
		// What the model's file holds: its size and its first and last megabyte. (By its time it was another model in every
		// package - unzipped, every file is new - and every impostor of a whole map was baked again at each install.)
		std::string ContentKey(const std::string &path)
		{
			static std::mutex m; static std::map<std::string, std::string> known;
			{ std::lock_guard<std::mutex> l(m); std::map<std::string, std::string>::iterator i = known.find(path); if (i != known.end()) return i->second; }
			uint64 h = 14695981039346656037ull;
			auto mixBytes = [&h](const char* p, size_t n) { for (size_t i = 0; i < n; i++) { h ^= (unsigned char)p[i]; h *= 1099511628211ull; } };
			std::ifstream in(path, std::ios::binary | std::ios::ate);
			uint64 size = 0;
			if (in)
			{
				size = (uint64)in.tellg();
				const uint64 chunk = 1u << 20;
				std::vector<char> buf((size_t)std::min<uint64>(size, chunk));
				in.seekg(0); in.read(buf.data(), (std::streamsize)buf.size()); mixBytes(buf.data(), (size_t)in.gcount());
				if (size > chunk) { in.clear(); in.seekg((std::streamoff)(size - std::min<uint64>(size - chunk, chunk))); buf.resize((size_t)std::min<uint64>(size - chunk, chunk)); in.read(buf.data(), (std::streamsize)buf.size()); mixBytes(buf.data(), (size_t)in.gcount()); }
			}
			char k[64]; snprintf(k, sizeof(k), "%llu:%016llx", (unsigned long long)size, (unsigned long long)h);
			std::lock_guard<std::mutex> l(m);
			return known[path] = k;
		}
		// (the model's file, by what it holds - a changed model is baked again - and the look it is drawn with)
		std::string BankKey(const std::string &path, const std::string &look)
		{
			uint64 h = 14695981039346656037ull;
			auto mix = [&h](const std::string &s) { for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; } };
			mix(Portable(path)); mix(ContentKey(path));
			mix(Portable(look)); mix("oct-v6-depth-sphere-" + std::to_string(kBankFrames) + "-" + std::to_string(kBankSize));
			char k[24]; snprintf(k, sizeof(k), "%016llx", (unsigned long long)h);
			return BankCacheDir() + "/" + k;
		}
		bool MakeEntry(ImpostorBank::Entry &e, const std::string &base, const f32 radius, const f32 centre, const uint32 frames, const std::shared_ptr<IMaterial> &source,
			const OctahedralImpostorBake* baked = nullptr)
		{
			e.albedo = std::make_shared<Texture>(); e.normal = std::make_shared<Texture>();
			// (just baked: from its pixels in memory - read back from the files it is written to, with the PNGs' encoding
			// and decoding, it held the game still half a second at the end of every bake)
			if (baked)
			{
				const int32 A = (int32)(baked->frames * baked->size);
				// (its pixels bled already, on a thread of their own: BakePending)
				if (!e.albedo->LoadTextureFromPixels(baked->albedo.data(), A, A, true, base + "_albedo.png", false) || !e.normal->LoadTextureFromPixels(baked->normals.data(), A, A, true, base + "_normal.png", false))
					return false;
			}
			else if (!e.albedo->LoadTexture(base + "_albedo.png", TextureType::Texture, true) || !e.normal->LoadTexture(base + "_normal.png", TextureType::Texture, true))
				return false;
			e.material = std::make_shared<GenericShaderMaterial>(ShaderUsage::Texture | ShaderUsage::Diffuse | ShaderUsage::SpecularColor | ShaderUsage::AlphaTest | ShaderUsage::Impostor);
			e.material->SetColorMap(e.albedo);
			e.material->SetNormalMap(e.normal);
			e.material->SetColor(Vec4(1.f, 1.f, 1.f, 1.f));     // (white: its colour is the atlas's - left at the default, nothing, every tree far off was black)
			// (its shine as the object's own material has it - the colour is in the atlas)
			const GenericShaderMaterial* src = dynamic_cast<const GenericShaderMaterial*>(source.get());
			if (src) { e.material->SetSpecular(src->GetSpecular()); e.material->SetRoughness(src->GetRoughness()); e.material->SetMetallic(src->GetMetallic()); }
			else e.material->SetSpecular(Vec4(0.25f, 0.25f, 0.25f, 1.f));
			e.material->SetImpostorFullSphere(true);     // (the bank bakes every way round: what it is given may be seen from below)
			e.material->SetImpostorDepth(true);     // (and in the depth layout: BakeOctahedralImpostor's)
			e.material->SetImpostor((f32)frames, radius, centre);
			e.material->SetAlphaCutoff(0.5f);
			e.material->SetCullFace(CullFace::DoubleSided);
			e.quad = std::make_shared<ImpostorQuad>(radius, centre);
			e.radius = radius; e.centre = centre;
			return true;
		}
		// Where the cached impostor is and what it is (its .txt), without its pictures: base, radius, centre, frames
		bool CachedDescription(const std::string &path, const std::string &look, std::string &base, f32 &radius, f32 &centre, uint32 &frames)
		{
			base = BankKey(path, look);
			auto read = [&](const std::string &b) { std::ifstream in(b + ".txt"); return (bool)(in >> radius >> centre >> frames) && radius > 0.f && frames >= 2; };
			if (read(base)) return true;
			namespace fs = std::filesystem;
			const std::string shipped = (fs::path("impostor-cache") / fs::path(base).filename()).string();
			if (!read(shipped)) return false;
			base = shipped;
			return true;
		}
		// Its two pictures decoded on a thread (two 1536 squares from PNG: 50 ms, in the frame a far tree first wanted one)
		std::shared_future<std::shared_ptr<OctahedralImpostorBake> > ReadCachedLater(const std::string &base, const f32 radius, const f32 centre, const uint32 frames)
		{
			return std::async(std::launch::async, [base, radius, centre, frames]() {
				std::shared_ptr<OctahedralImpostorBake> b = std::make_shared<OctahedralImpostorBake>();
				Texture::DecodedImage a, n;
				if (!Texture::DecodeFile(base + "_albedo.png", a) || !Texture::DecodeFile(base + "_normal.png", n) || a.width <= 0 || a.width != a.height || n.width != a.width || n.height != a.height)
					return std::shared_ptr<OctahedralImpostorBake>();
				b->frames = frames; b->size = (uint32)a.width / frames; b->radius = radius; b->centre = centre; b->fullSphere = true;
				if (b->size * frames != (uint32)a.width) return std::shared_ptr<OctahedralImpostorBake>();
				b->albedo = std::move(a.pixels); b->normals = std::move(n.pixels);
				return b;
			}).share();
		}
	}

	bool ImpostorBank::Enabled() { return bankEnabled; }
	void ImpostorBank::SetEnabled(const bool on) { bankEnabled = on; }
	bool ImpostorBank::AnyPending() { std::lock_guard<std::mutex> l(bankMutex); return !bankQueue.empty(); }

	const ImpostorBank::Entry* ImpostorBank::Request(const std::string &modelPath, const std::shared_ptr<IMaterial> &material)
	{
		if (!bankEnabled || modelPath.empty()) return nullptr;
		const std::string key = MaterialKey(modelPath, material);
		std::lock_guard<std::mutex> l(bankMutex);
		std::map<std::string, BankItem>::iterator i = bankItems.find(key);
		if (i == bankItems.end())
		{
			i = bankItems.insert(std::make_pair(key, BankItem())).first;
			if (std::getenv("PYROS_IMPOSTOR_LOG")) fprintf(stderr, "[renderer] impostor asked for: %s\n", key.c_str());
			i->second.path = modelPath; i->second.material = material;
			// (made on an earlier run: its pictures read on a thread, the model drawn as it is till then)
			f32 radius = 0.f, centre = 0.f; uint32 frames = 0;
			if (CachedDescription(modelPath, key, i->second.base, radius, centre, frames))
			{
				if (std::getenv("PYROS_IMPOSTOR_LOG")) fprintf(stderr, "[renderer] impostor cached %s <- %s\n", i->second.base.c_str(), modelPath.c_str());
				i->second.reading = ReadCachedLater(i->second.base, radius, centre, frames);
				i->second.state = 3;
			}
			else bankQueue.push_back(key);
		}
		if (i->second.state == 3 && i->second.reading.valid() && i->second.reading.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
		{
			std::shared_ptr<OctahedralImpostorBake> b = i->second.reading.get();
			i->second.reading = std::shared_future<std::shared_ptr<OctahedralImpostorBake> >();
			// (read: its textures made from its pixels; unreadable, baked again)
			if (b && MakeEntry(i->second.entry, i->second.base, b->radius, b->centre, b->frames, material, b.get())) { i->second.state = 1; NoteInMemory(i->second.entry, std::make_shared<std::atomic<bool> >(true)); }
			else { i->second.state = 0; bankQueue.push_back(key); }
		}
		return i->second.state == 1 ? &i->second.entry : nullptr;
	}

	namespace
	{
		// The bake under way: a row of views a frame - a stall of seconds in one frame, before - its model loaded once
		struct BankJob
		{
			std::string key, path;
			std::shared_ptr<IMaterial> material;
			std::shared_ptr<Model> mesh;
			OctahedralImpostorBake bake;
			uint32 nextView = 0;
			// (a slice drawn, its reads in flight: its targets, the device's ticket for them, its first view)
			std::vector<gfx::Texture> targets;
			uint64_t ticket = 0;
			uint32 readingView = 0, unready = 0;     // (unready: frames its pipelines were still being made)
			f64 ms = 0.0, worst = 0.0;     // (its work in all, and the most of it in one frame)
			// (the views all in: its two atlases' clear texels bled on a thread of their own - two 1536 squares, 50 ms
			// in the frame the bake ended, every half second through a whole map's worth of them - then made textures)
			std::future<void> bleeding;
			bool bled = false;
			bool active = false;
		};
		BankJob bankJob;
		const uint32 kBankViewsAFrame = 4;     // (a third of a row a frame: 36 frames for a full sphere, each a small share)
	}

	void ImpostorBank::BakePending(gfx::Device* device, std::unique_ptr<SceneRenderer> &renderer)
	{
		if (!device) return;
		BankJob &job = bankJob;
		if (!job.active)
		{
			std::lock_guard<std::mutex> l(bankMutex);
			if (bankQueue.empty()) return;
			job = BankJob();
			job.key = bankQueue.front();
			job.path = bankItems[job.key].path; job.material = bankItems[job.key].material;
			job.active = true;
		}
		std::string err;
		bool ok = true;
		if (job.bleeding.valid())
		{
			if (job.bleeding.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;     // (still bleeding)
			job.bleeding.get();
			job.bled = true;
		}
		const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
		if (job.bled) goto finish;
		if (!renderer) { renderer.reset(new SceneRenderer(device)); renderer->SetName("Impostor bakes"); }
		if (!job.mesh) job.mesh = std::make_shared<Model>(job.path, true);
		ok = job.mesh && !job.mesh->Geometries.empty();
		if (ok)
		{
			std::shared_ptr<GameObject> subject = std::make_shared<GameObject>();
			// (through the object's own material where it has one - the colour it is drawn in - else the model's own)
			if (job.material) subject->Add(std::make_shared<RenderingComponent>(job.mesh, job.material));
			else subject->Add(std::make_shared<RenderingComponent>(job.mesh, ShaderUsage::Diffuse | ShaderUsage::SpecularColor));
			// A slice a frame, its reads not waited for: drawn, the copies of it submitted, and taken in a frame or two on,
			// when the GPU has got to them - the next slice drawn as the last is taken in. (Read at once, each slice
			// waited for everything the GPU had before it, the frame too: 30 to 80 ms a frame for the whole bake.)
			if (job.ticket)
			{
				std::vector<std::vector<uint8_t> > got;
				if (device->ReadTexturesDone(job.ticket, got))
				{
					ok = BakeOctahedralImpostor(device, *renderer, subject, kBankFrames, kBankSize, true, job.bake, err, true, job.readingView, kBankViewsAFrame, 1, nullptr, &got);
					for (gfx::Texture t : job.targets) device->Destroy(t);
					job.targets.clear(); job.ticket = 0;
				}
			}
			if (ok && !job.ticket && job.nextView < kBankFrames * kBankFrames)
			{
				ok = BakeOctahedralImpostor(device, *renderer, subject, kBankFrames, kBankSize, true, job.bake, err, true, job.nextView, kBankViewsAFrame, 0, &job.targets);
				if (ok && job.targets.empty() && ++job.unready > 1200) { ok = false; err = "its pipelines were never made"; }
				if (ok && !job.targets.empty())     // (none: its pipelines still being made - the same slice next frame)
				{
					job.ticket = device->ReadTexturesLater(job.targets.data(), (uint32_t)job.targets.size());
					if (!job.ticket) { ok = false; err = "read back failed"; }
					job.readingView = job.nextView;
					job.nextView += kBankViewsAFrame;
				}
			}
		}
		{
			const f64 spent = std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - t0).count();
			job.ms += spent; job.worst = std::max(job.worst, spent);
		}
		if (ok && (job.ticket || job.nextView < kBankFrames * kBankFrames)) return;     // (the next slice next frame)
		for (gfx::Texture t : job.targets) device->Destroy(t);
		job.targets.clear();
		if (ok)
		{
			// (all its views in: bled on a thread, the textures made from them a frame or two on)
			OctahedralImpostorBake* b = &job.bake;
			const int32 A = (int32)(b->frames * b->size);
			job.bleeding = std::async(std::launch::async, [b, A]() { Texture::BleedEdges(b->albedo, A, A); Texture::BleedEdges(b->normals, A, A); });
			return;
		}
	finish:
		{
			const f64 spent = std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - t0).count();
			job.ms += spent; job.worst = std::max(job.worst, spent);
		}
		ImpostorBank::Entry entry;
		std::shared_ptr<std::atomic<bool> > written = std::make_shared<std::atomic<bool> >(false);
		if (ok)
		{
			const std::string base = BankKey(job.path, job.key);
			const int32 A = (int32)(job.bake.frames * job.bake.size);
			ok = MakeEntry(entry, base, job.bake.radius, job.bake.centre, job.bake.frames, job.material, &job.bake);
			if (!ok) err = "could not make its textures";
			else
			{
				// (written to the cache on a thread of its own: the PNGs' encoding was a quarter of a second each, in the
				// frame; the .txt last, so a cache read never finds the description without its pictures)
				std::shared_ptr<OctahedralImpostorBake> keep = std::make_shared<OctahedralImpostorBake>(job.bake);
				std::thread([keep, base, A, written]() {
					if (PaintableImage::WritePNG(base + "_albedo.png", A, A, 4, keep->albedo.data()) && PaintableImage::WritePNG(base + "_normal.png", A, A, 4, keep->normals.data()))
					{ std::ofstream o(base + ".txt"); o << keep->radius << " " << keep->centre << " " << keep->frames << "\n"; written->store(true); }
				}).detach();
			}
		}
		if (ok) fprintf(stderr, "[renderer] impostor of %s made (%.0f ms of work, %.0f at most in a frame, over %u slices) - cached in %s\n", job.path.c_str(), job.ms, job.worst, (kBankFrames * kBankFrames + kBankViewsAFrame - 1) / kBankViewsAFrame, BankCacheDir().c_str());
		else fprintf(stderr, "[renderer] no impostor for %s: %s\n", job.path.c_str(), err.c_str());
		std::lock_guard<std::mutex> l(bankMutex);
		bankQueue.erase(std::remove(bankQueue.begin(), bankQueue.end(), job.key), bankQueue.end());
		BankItem &item = bankItems[job.key];
		item.state = ok ? 1 : 2;
		if (ok) { item.entry = entry; NoteInMemory(entry, written); }
		job = BankJob();
	}

	void ImpostorBank::LetPicturesGo()
	{
		std::lock_guard<std::mutex> l(bankMutex);
		for (size_t i = 0; i < bankInMemory.size(); )
		{
			InMemory &m = bankInMemory[i];
			std::shared_ptr<Texture> a = m.albedo.lock(), n = m.normal.lock();
			// (a few seconds: it is asked for when it is in view, and sent to the GPU as it is first drawn)
			if (a && n && (++m.frames < 240 || !m.written->load())) { i++; continue; }
			if (a && n) { a->KeepInFile(); n->KeepInFile(); }
			bankInMemory[i] = bankInMemory.back(); bankInMemory.pop_back();
		}
	}

	void ImpostorBank::ForgetUnused()
	{
		std::map<std::string, BankItem> gone;     // (freed last, the lock let go)
		std::lock_guard<std::mutex> l(bankMutex);
		for (std::map<std::string, BankItem>::iterator i = bankItems.begin(); i != bankItems.end(); )
		{
			const bool baking = bankJob.active && bankJob.key == i->first, drawn = i->second.state == 1 && i->second.entry.material.use_count() > 1;
			if (baking || drawn || i->second.state == 2) { ++i; continue; }
			bankQueue.erase(std::remove(bankQueue.begin(), bankQueue.end(), i->first), bankQueue.end());
			gone.insert(*i); i = bankItems.erase(i);
		}
	}
};
