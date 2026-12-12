//============================================================================
// Name        : SceneView.cpp
// Author      : Duarte Peixinho
// Description : A second view of a scene, drawn into a texture a material shows
//============================================================================

#include <cstdlib>
#include <Pyros3D/Rendering/Renderer/SceneView.h>
#include <Pyros3D/Rendering/Renderer/SceneRenderer.h>
#include <Pyros3D/Assets/Texture/Texture.h>
#include <Pyros3D/Core/Projection/Projection.h>
#include <Pyros3D/GameObjects/GameObject.h>
#include <algorithm>

namespace p3d {

	namespace { SceneRenderer* mainRenderer = nullptr; }
	void SceneView::SetMainRenderer(SceneRenderer* main) { mainRenderer = main; }
	SceneRenderer* SceneView::MainRenderer()
	{
		const std::vector<SceneRenderer*> &live = SceneRenderer::Live();
		if (mainRenderer && std::find(live.begin(), live.end(), mainRenderer) != live.end()) return mainRenderer;
		return live.empty() ? nullptr : live.front();
	}

	SceneView::SceneView(gfx::Device* d, const uint32 w, const uint32 h) : device(d), renderer(new SceneRenderer(d)), width(std::max(w, 1u)), height(std::max(h, 1u)),
		texture(new Texture())
	{
		renderer->SetName("Scene view");
		renderer->SetSecondaryView(true);
		MakeTarget();
	}

	SceneView::~SceneView()
	{
		SceneRenderer::SetViewTexture(texture.get(), gfx::Texture());
		DropMips();
		if (target) device->Destroy(target);
	}

	void SceneView::DropMips()
	{
		if (mipped) device->Destroy(mipped);
		for (gfx::Texture &t : mipScratch) if (t) device->Destroy(t);
		mipped = gfx::Texture(); mipScratch.clear(); showingMips = false;
	}

	void SceneView::SetMipmaps(const bool on)
	{
		if (on == mipmaps) return;
		mipmaps = on;
		MakeTarget();
	}

	void SceneView::MakeTarget()
	{
		if (target) { SceneRenderer::SetViewTexture(texture.get(), gfx::Texture()); device->Destroy(target); }
		DropMips();
		// (the device's picture format - what the renderer's last pass writes; an sRGB one where the device's is, so a
		// material reads its colours back as light)
		gfx::TextureDesc t; t.width = width; t.height = height; t.format = device->BackbufferFormat();
		t.usage = gfx::TexColorTarget | gfx::TexSampled | gfx::TexCopySrc; t.debugName = "SceneView";
		target = device->CreateTexture(t);
		// (mipmapped: the texture shown is its chain, each level made after the picture is drawn - shown once it is made)
		if (mipmaps)
		{
			uint32 levels = 1; for (uint32 d = std::max(width, height); d > 1; d >>= 1) levels++;
			if (levels > 1)
			{
				gfx::TextureDesc m = t; m.mips = levels; m.usage = gfx::TexSampled | gfx::TexCopyDst; m.debugName = "SceneView.Mips";
				mipped = device->CreateTexture(m);
				mipScratch.assign(levels, gfx::Texture());
				for (uint32 k = 1; k < levels; k++)
				{
					gfx::TextureDesc s = t; s.width = std::max(1u, width >> k); s.height = std::max(1u, height >> k); s.debugName = "SceneView.Mip";
					mipScratch[k] = device->CreateTexture(s);
				}
			}
		}
		// (its size said on the texture too: what shows it - a UI image's nine-slice, its aspect - asks it)
		texture->Resize(width, height);
		SceneRenderer::SetViewTexture(texture.get(), target);
	}

	void SceneView::Resize(const uint32 w, const uint32 h)
	{
		if (std::max(w, 1u) == width && std::max(h, 1u) == height) return;
		width = std::max(w, 1u); height = std::max(h, 1u);
		MakeTarget();
	}

	void SceneView::Render(SceneGraph* scene, GameObject* camera, const Projection &projection)
	{
		if (!scene || !target) return;
		// (PYROS_NO_RENDER: a simulation - nothing drawn, these views neither: a car's mirrors and dash screen were 16 of a
		// headless race's 19 ms a frame)
		static const bool noRender = std::getenv("PYROS_NO_RENDER") != NULL;
		if (noRender) return;
		// (a renderer's frame still being recorded on its thread: done first - this uses the device, and the smoke's grids)
		SceneRenderer::WaitAllIdle();
		// (the look of the view it was made beside, where that one is still drawing)
		if (follow)
		{
			const std::vector<SceneRenderer*> &live = SceneRenderer::Live();
			if (std::find(live.begin(), live.end(), follow) != live.end()) renderer->CopySettingsFrom(*follow);
			else follow = nullptr;
			renderer->SetShareFrom(follow);       // (its meshes and textures on the GPU: not a copy of the scene for each view)
			renderer->SetShadowLender(follow);     // (its local lights' shadow tiles, not drawn again)
		}
		if (ownBackground) renderer->SetBackground(background);
		// (the frame it is part of: begun here where nothing has begun it yet - the frame's own view, after, adds to it)
		device->BeginFrame();
		View v;
		if (camera) v.cameraWorld = camera->GetDrawWorld();
		// (perspective or orthographic, told apart by the matrix: the fields the other one sets are left as they were)
		if (projection.m.m[15] == 1.f)
		{
			v.orthographic = true;
			v.orthoHeight = std::max(projection.Top - projection.Bottom, 0.001f);
			v.nearZ = projection.Near; v.farZ = projection.Far;
		}
		else
		{
			v.fovY = projection.Fov > 0.f ? projection.Fov : 70.f;
			v.nearZ = projection.Near > 0.f ? projection.Near : 0.1f;
		}
		v.width = width; v.height = height;
		v.target = target; v.hostFrame = true; v.ui = false; v.transparent = transparent;
		if (mipped) { v.mipped = mipped; v.mipScratch = mipScratch; }
		renderer->Render(scene, v);
		// (its chain made: shown from now - before, the picture itself, its chain not yet whole)
		if (mipped && !showingMips && renderer->ViewMipsMade()) { SceneRenderer::SetViewTexture(texture.get(), mipped); showingMips = true; }
		if (getenv("PYROS_VIEWMIPS_LOG")) { static int n = 0; if (n++ < 6) fprintf(stderr, "[viewmips] %ux%u mipmaps %d mipped %u scratch %zu made %d showing %d\n", width, height, (int)mipmaps, mipped.id, mipScratch.size(), (int)renderer->ViewMipsMade(), (int)showingMips); }
	}

}
