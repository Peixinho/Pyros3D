#include <Pyros3D/Assets/Renderable/Primitives/Shapes/ImpostorQuad.h>
#include <Pyros3D/Assets/Renderable/Primitives/Shapes/Card.h>
#include <Pyros3D/Assets/Renderable/Primitives/Primitive.h>
#include <Pyros3D/Rendering/Renderer/ImpostorBaker.h>
#include <Pyros3D/Materials/CustomShaderMaterials/CustomShaderMaterial.h>
#include <chrono>
#include <cstdlib>
#include <cstdio>
//============================================================================
// Name        : RenderingComponent
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : Component For Rendering
//============================================================================

#include <Pyros3D/Rendering/Components/Rendering/RenderingComponent.h>
#include <Pyros3D/Assets/Renderable/Terrains/Heightfield.h>
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#endif
#include <map>
#include <set>
#include <cmath>
#include <string>
#include <algorithm>
#include <Pyros3D/Physics/Cloth/ClothComponent.h>
#include <Pyros3D/Utils/Navigation/NavAgentComponent.h>
#include <Pyros3D/Utils/Tween/TweenComponent.h>
#include <Pyros3D/Physics/CharacterController.h>
#include <mutex>
#include <Pyros3D/Rendering/RenderState.h>
#include <Pyros3D/Assets/Renderable/Models/Model.h>
// In the .cpp only: the AnimationManager headers include this one, so pulling
// them into the header would be circular - which is why activeTextureAnimation
// is a void* in the first place.
#include <Pyros3D/AnimationManager/TextureAnimation.h>
#include <Pyros3D/AnimationManager/SkeletonAnimation.h>
#include <Pyros3D/AnimationManager/Components/AnimatorComponent.h>
#include <Pyros3D/SceneGraph/SceneGraph.h>
#include <Pyros3D/Utils/Profiler/FrameProfiler.h>
#include <Pyros3D/Utils/Jobs/JobSystem.h>
#include <Pyros3D/Materials/GenericShaderMaterials/GenericShaderMaterial.h>
#include <Pyros3D/Rendering/Components/UI/UIImage.h>

namespace p3d {

	// Initialize Rendering Components vector
	std::vector<IComponent*> RenderingComponent::Components;

	namespace {
		std::mutex g_bonesForDrawMutex;
		std::vector<RenderingMesh*> g_bonesForDraw;
	}
	void RenderingMesh::NoteBonesForDraw(RenderingMesh* mesh)
	{
		if (!GameObject::DrawCopies() || mesh == NULL) return;
		std::lock_guard<std::mutex> lock(g_bonesForDrawMutex);
		if (mesh->DrawBoneSlot >= 0) return;
		mesh->DrawBoneSlot = (int32)g_bonesForDraw.size();
		g_bonesForDraw.push_back(mesh);
	}
	void RenderingMesh::TakeDrawBones()
	{
		if (!GameObject::DrawCopies()) return;
		std::lock_guard<std::mutex> lock(g_bonesForDrawMutex);
		for (size_t i = 0; i < g_bonesForDraw.size(); i++)
		{
			RenderingMesh* m = g_bonesForDraw[i];
			if (m == NULL) continue;
			m->DrawSkinningBones = m->SkinningBones; m->DrawSkinningHash = m->SkinningHash;
			m->DrawShadowSkinningBones = m->ShadowSkinningBones;
			m->DrawBonesTakenAt = GameObject::s_drawEpoch;
			m->DrawBoneSlot = -1;
		}
		g_bonesForDraw.clear();
	}

	RenderingMesh::~RenderingMesh()
	{
		if (DrawBoneSlot >= 0)
		{
			std::lock_guard<std::mutex> lock(g_bonesForDrawMutex);
			if ((size_t)DrawBoneSlot < g_bonesForDraw.size() && g_bonesForDraw[DrawBoneSlot] == this) g_bonesForDraw[DrawBoneSlot] = NULL;
		}
	}

	// (automatic levels are made on a thread of their own - SimplifiedModel::PrepareAutomatic: a build without threads, a
	// browser's, makes none - hundreds of models simplified on the page's one thread would be minutes of hitches)
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
	namespace { bool g_autoLod = false, g_autoLodInUse = true; uint32 g_autoLodChanges = 0; }
#else
	namespace { bool g_autoLod = !(std::getenv("PYROS_AUTO_LOD") && std::getenv("PYROS_AUTO_LOD")[0] == '0'), g_autoLodInUse = true; uint32 g_autoLodChanges = 0; }
#endif
	namespace {
		// PYROS_AUTO_LOD_AHEAD=0: levels made on the spot, the first time a model is listed, as they were (to compare)
		const bool g_autoLodAhead = !(std::getenv("PYROS_AUTO_LOD_AHEAD") && std::getenv("PYROS_AUTO_LOD_AHEAD")[0] == '0');
		std::vector<RenderingComponent*> g_autoLodWaiting;     // (drawing thread only)
		std::vector<RenderingComponent*> g_impostorWaiting;    // (their impostors being baked - drawing thread only)
	}

	RenderingComponent::RenderingComponent(const std::shared_ptr<Renderable> &renderable, const std::shared_ptr<IMaterial> &Material, const f32 Distance) : IComponent()
	{
		// Keep renderable pointer
		this->renderable = renderable;
		// (its levels of detail begun now, on their own thread: ready by the time it is drawn)
		if (g_autoLod && g_autoLodAhead) SimplifiedModel::PrepareAutomatic(std::dynamic_pointer_cast<Model>(renderable));
		isHeightfield = dynamic_cast<Heightfield*>(this->renderable.get()) != NULL;

		isInstanced = false;

		renderLayer = RenderLayer::World;

		// By Default Is Casting Shadows
		isCastingShadows = true;

		// By Default is Cull Testing
		cullTest = true;

		for (uint32 i = 0; i < renderable->Geometries.size(); i++)
		{
			// Rendering Mesh Instance
			RenderingMesh* r_submesh = new RenderingMesh();

			// Save Geometry Pointer
			r_submesh->Geometry = renderable->Geometries[i];
			// Get Geometry Specific Stuff
			if (renderable->Geometries[i]->materialProperties.haveBones)
			{
				r_submesh->MapBoneIDs = renderable->Geometries[i]->MapBoneIDs;
				r_submesh->BoneOffsetMatrix = renderable->Geometries[i]->BoneOffsetMatrix;
			}
			r_submesh->Material = Material;

			// Own this Mothafuckah!
			r_submesh->renderingComponent = this;

			// Push Mesh
			Meshes[0].push_back(r_submesh);
		}

		// Keep Skeleton
		skeleton = renderable->GetSkeleton();
		hasBones = (skeleton.size() > 0 ? true : false);

		// Bounding
		BoundingSphereRadius = renderable->GetBoundingSphereRadius();
		BoundingSphereCenter = renderable->GetBoundingSphereCenter();
		maxBounds = renderable->GetBoundingMaxValue();
		minBounds = renderable->GetBoundingMinValue();

		if (Distance > 0.f)
		{
			LODDistances.push_back(Distance);
			LOD = true;
		}
		else {
			// LOD
			LOD = false;
			LodInUse = 0;
			LastLodDistance = 0.f;
		}

	}

	RenderingComponent::RenderingComponent(const std::shared_ptr<Renderable> &renderable, const ShaderOptions MaterialOptions, const f32 Distance) : IComponent()
	{

		isInstanced = false;

		renderLayer = RenderLayer::World;

		this->renderable = renderable;
		isHeightfield = dynamic_cast<Heightfield*>(this->renderable.get()) != NULL;

		uint32 LODLVL = Meshes.size();
		for (uint32 i = 0; i < renderable->Geometries.size(); i++)
		{
			// Rendering Mesh Instance
			RenderingMesh* r_submesh = new RenderingMesh(LODLVL);

			// Save Geometry Pointer
			r_submesh->Geometry = renderable->Geometries[i];
			// Get Geometry Specific Stuff
			r_submesh->BuildMaterials(MaterialOptions);
			if (renderable->Geometries[i]->materialProperties.haveBones)
			{
				r_submesh->MapBoneIDs = renderable->Geometries[i]->MapBoneIDs;
				r_submesh->BoneOffsetMatrix = renderable->Geometries[i]->BoneOffsetMatrix;
			}

			// Own this Mothafuckah!
			r_submesh->renderingComponent = this;

			// Push Mesh
			Meshes[LODLVL].push_back(r_submesh);
		}

		// Keep Skeleton
		skeleton = renderable->GetSkeleton();
		hasBones = (skeleton.size() > 0 ? true : false);

		// Bounding
		BoundingSphereRadius = renderable->GetBoundingSphereRadius();
		BoundingSphereCenter = renderable->GetBoundingSphereCenter();
		maxBounds = renderable->GetBoundingMaxValue();
		minBounds = renderable->GetBoundingMinValue();

		if (Distance > 0.f)
		{
			LODDistances.push_back(Distance);
			LOD = true;
		} else {
			// LOD
			LOD = false;
			LodInUse = 0;
			LastLodDistance = 0.f;
		}
		
	}

	// Neither overload sets `isInstanced = false` any more. It used to, which
	// silently turned an instanced component into a non-instanced one the
	// moment it was given an LOD level - the draw stopped being a
	// DrawElementsInstanced and every chunk collapsed to a single item at the
	// component's own model matrix, with no diagnostic.
	//
	// It was defensible once: the per-instance transform buffer used to live
	// on the base Renderable's geometries, so an LOD level built from a
	// *different* renderable would never have received it. That is no longer
	// where it lives - see RenderingComponent::ownAttributeBuffers - and
	// BindMesh() appends the component's own buffers to every mesh it owns,
	// LOD levels included. Verified by logging the VAO build: each LOD mesh
	// binds its own component's transform buffer and draws the full instance
	// count, and a field of instanced chunks switches to its LOD mesh with
	// every instance still in place.
	void RenderingComponent::AddLOD(const std::shared_ptr<Renderable> &renderable, const f32 Distance, const std::shared_ptr<IMaterial> &Material)
	{
		SayLevelsChanged();
		uint32 LODLVL = Meshes.size();
		for (uint32 i = 0; i < renderable->Geometries.size(); i++)
		{
			// Rendering Mesh Instance
			RenderingMesh* r_submesh = new RenderingMesh(LODLVL);

			// Save Geometry Pointer
			r_submesh->Geometry = renderable->Geometries[i];
			// Get Geometry Specific Stuff
			if (renderable->Geometries[i]->materialProperties.haveBones)
			{
				r_submesh->MapBoneIDs = renderable->Geometries[i]->MapBoneIDs;
				r_submesh->BoneOffsetMatrix = renderable->Geometries[i]->BoneOffsetMatrix;
			}
			r_submesh->Material = Material;

			// Own this Mothafuckah!
			r_submesh->renderingComponent = this;

			// Push Mesh
			Meshes[LODLVL].push_back(r_submesh);
		}

		LODDistances.push_back(Distance);
		LOD = true;
		lodRenderables.push_back(renderable);
		BindNewDeformMeshes();
	}

	void RenderingComponent::AddLOD(const std::shared_ptr<Renderable> &renderable, const f32 Distance, const ShaderOptions MaterialOptions)
	{
		SayLevelsChanged();
		uint32 LODLVL = Meshes.size();
		for (uint32 i = 0; i < renderable->Geometries.size(); i++)
		{
			// Rendering Mesh Instance
			RenderingMesh* r_submesh = new RenderingMesh(LODLVL);

			// Save Geometry Pointer
			r_submesh->Geometry = renderable->Geometries[i];
			// Get Geometry Specific Stuff
			if (renderable->Geometries[i]->materialProperties.haveBones)
			{
				r_submesh->MapBoneIDs = renderable->Geometries[i]->MapBoneIDs;
				r_submesh->BoneOffsetMatrix = renderable->Geometries[i]->BoneOffsetMatrix;
			}
			r_submesh->BuildMaterials(MaterialOptions);

			// Own this Mothafuckah!
			r_submesh->renderingComponent = this;

			// Push Mesh
			Meshes[LODLVL].push_back(r_submesh);
		}

		LODDistances.push_back(Distance);
		LOD = true;
		lodRenderables.push_back(renderable);
		BindNewDeformMeshes();
	}

	void RenderingComponent::AddLODOwnMaterials(const std::shared_ptr<Renderable> &renderable, const f32 Distance)
	{
		SayLevelsChanged();
		const std::vector<RenderingMesh*> &own = Meshes[0];
		if (!renderable || own.empty()) return;
		const uint32 LODLVL = (uint32)Meshes.size();
		for (uint32 i = 0; i < renderable->Geometries.size(); i++)
		{
			RenderingMesh* m = new RenderingMesh(LODLVL);
			m->Geometry = renderable->Geometries[i];
			if (renderable->Geometries[i]->materialProperties.haveBones)
			{
				m->MapBoneIDs = renderable->Geometries[i]->MapBoneIDs;
				m->BoneOffsetMatrix = renderable->Geometries[i]->BoneOffsetMatrix;
			}
			RenderingMesh* like = own[std::min((size_t)i, own.size() - 1)];
			m->standsFor = like;
			m->Material = like->Material;
			m->CullingGeometry = like->CullingGeometry;
			m->renderingComponent = this;
			Meshes[LODLVL].push_back(m);
		}
		LODDistances.push_back(Distance);
		LOD = true;
		lodRenderables.push_back(renderable);
		lodOwnMaterials.resize(LODLVL + 1, false);
		lodOwnMaterials[LODLVL] = true;
		BindNewDeformMeshes();
	}

	void RenderingComponent::AddHiddenLOD()
	{
		SayLevelsChanged();
		const uint32 LODLVL = (uint32)Meshes.size();
		Meshes[LODLVL];         // a level, and no meshes in it
		LODDistances.push_back(1e9f);
		LOD = true;
		lodRenderables.push_back(std::make_shared<Renderable>());
		lodOwnMaterials.resize(LODLVL + 1, false);
	}

	namespace
	{
		// (a geometry's positions where they can be written: its attribute's own bytes, its packed buffer's, or a
		// primitive's array - as the renderer reads them, SceneRenderer::SourceOf)
		struct Positions { uchar* base = nullptr; size_t stride = 0; size_t count = 0; };
		Positions AttributeOf(IGeometry* g, const char* name)
		{
			Positions p;
			for (AttributeArray* aa : g->Attributes)
			{
				if (!aa) continue;
				for (VertexAttribute* va : aa->Attributes)
				{
					if (!va || va->Name != name) continue;
					if (!va->Data.empty()) { p.base = &va->Data[0]; p.stride = va->byteSize; p.count = va->Data.size() / std::max<size_t>(1, va->byteSize); return p; }
					AttributeBuffer* ab = dynamic_cast<AttributeBuffer*>(aa);
					if (ab && ab->Buffer && ab->BufferOffset > 0 && !ab->Buffer->CpuData.empty())
					{
						p.base = &ab->Buffer->CpuData[va->Offset]; p.stride = ab->BufferOffset;
						p.count = (ab->Buffer->CpuData.size() - va->Offset + ab->BufferOffset - 12) / ab->BufferOffset;
						return p;
					}
					return p;
				}
			}
			PrimitiveGeometry* pg = dynamic_cast<PrimitiveGeometry*>(g);
			const std::vector<Vec3>* v = pg ? (std::string(name) == "aPosition" ? &pg->tVertex : std::string(name) == "aNormal" ? &pg->tNormal : nullptr) : nullptr;
			if (v && !v->empty()) { p.base = (uchar*)v->data(); p.stride = sizeof(Vec3); p.count = v->size(); }
			return p;
		}
		Positions PositionsOf(IGeometry* g) { return AttributeOf(g, "aPosition"); }

	}

	// (a geometry bound to deform bones, process-wide: the bones its own numbers are - a model shared between components
	// is bound once)
	namespace
	{
		struct BoundKey { IGeometry* g; uint32 id; bool operator<(const BoundKey &o) const { return g != o.g ? g < o.g : id < o.id; } };
		std::mutex g_boundGuard;
		std::map<BoundKey, std::vector<uint32> > g_bound;
	}

	std::vector<RenderingMesh*> RenderingComponent::DeformedMeshes() const
	{
		std::vector<RenderingMesh*> out;
		for (uint32 lod = 0; lod <= GetHighestLOD(); lod++)
			if (const std::vector<RenderingMesh*>* ms = FindMeshes(lod)) for (RenderingMesh* m : *ms) if (m && m->Geometry) out.push_back(m);
		for (RenderingMesh* m : shadowMeshes) if (m && m->Geometry) out.push_back(m);
		return out;
	}

	// (a point's four nearest bones and their weights: by how near, to nothing at the radius - the nearest always some)
	void RenderingComponent::NearestDeformBones(const f32* v, uint32* best, f32* weight) const
	{
		f32 bd[4] = { 1e30f, 1e30f, 1e30f, 1e30f };
		for (int i = 0; i < 4; i++) best[i] = 0;
		const auto consider = [&](const uint32 b) {
			const f32 dx = deformBones[b].x - v[0], dy = deformBones[b].y - v[1], dz = deformBones[b].z - v[2], d = dx * dx + dy * dy + dz * dz;
			if (d >= bd[3]) return;
			int s = 3; while (s > 0 && bd[s - 1] > d) { bd[s] = bd[s - 1]; best[s] = best[s - 1]; s--; }
			bd[s] = d; best[s] = b;
		};
		const f32 l[3] = { deformLo.x, deformLo.y, deformLo.z };
		int32 c[3];
		for (int a = 0; a < 3; a++) c[a] = std::max(0, std::min(deformN[a] - 1, (int32)std::floor((v[a] - l[a]) / deformCell)));
		for (int32 z = std::max(0, c[2] - 1); z <= std::min(deformN[2] - 1, c[2] + 1); z++)
			for (int32 y = std::max(0, c[1] - 1); y <= std::min(deformN[1] - 1, c[1] + 1); y++)
				for (int32 x = std::max(0, c[0] - 1); x <= std::min(deformN[0] - 1, c[0] + 1); x++)
					for (uint32 b : deformCells[x + deformN[0] * (y + deformN[1] * z)]) consider(b);
		if (bd[0] >= 1e29f) for (uint32 b = 0; b < (uint32)deformBones.size(); b++) consider(b);     // (none near: the nearest of all)
		f32 sum = 0.f;
		for (int i = 0; i < 4; i++)
		{
			weight[i] = 0.f;
			if (bd[i] >= 1e29f) continue;
			const f32 q = std::max(0.f, 1.f - std::sqrt(bd[i]) / deformRadius);
			weight[i] = i == 0 ? std::max(q * q, 1e-3f) : q * q;
			sum += weight[i];
		}
		for (int i = 0; i < 4; i++) weight[i] /= sum;
	}

	void RenderingComponent::SetDeformBones(const std::vector<Vec3> &points, const f32 radius)
	{
		PYROS_PROFILE_SCOPE("RC.BindDeformBones");
		deformBones = points;
		deformPalettes.clear();
		const size_t nb = points.size();
		deformMove.assign(nb, Vec3()); deformTurn.assign(nb, Vec3()); deformCrumple.assign(nb, Vec3());
		deformMatrices.assign(nb, Matrix()); deformMoved.assign(nb, 0);
		if (!deformPalette) deformPalette = new RenderingMesh();
		deformNear.assign(nb, std::vector<uint32>());
		if (points.empty() || radius <= 0.f) return;
		deformRadius = radius; deformCell = radius;
		// (the bones in a grid of cells as big as the radius: a vertex looks in the 27 round its own)
		Vec3 lo(1e30f, 1e30f, 1e30f), hi(-1e30f, -1e30f, -1e30f);
		for (const Vec3 &b : points) { lo = Vec3(std::min(lo.x, b.x), std::min(lo.y, b.y), std::min(lo.z, b.z)); hi = Vec3(std::max(hi.x, b.x), std::max(hi.y, b.y), std::max(hi.z, b.z)); }
		deformLo = lo; deformHi = lo; for (const Vec3 &p : points) { deformHi.x = std::max(deformHi.x, p.x); deformHi.y = std::max(deformHi.y, p.y); deformHi.z = std::max(deformHi.z, p.z); }
		const f32 l[3] = { lo.x, lo.y, lo.z }, h[3] = { hi.x, hi.y, hi.z };
		for (int a = 0; a < 3; a++) deformN[a] = (int32)((h[a] - l[a]) / radius) + 1;
		deformCells.assign((size_t)deformN[0] * deformN[1] * deformN[2], std::vector<uint32>());
		for (uint32 i = 0; i < (uint32)nb; i++)
		{
			const f32 v[3] = { points[i].x, points[i].y, points[i].z };
			int32 c[3];
			for (int a = 0; a < 3; a++) c[a] = std::max(0, std::min(deformN[a] - 1, (int32)std::floor((v[a] - l[a]) / radius)));
			deformCells[c[0] + deformN[0] * (c[1] + deformN[1] * c[2])].push_back(i);
		}
		// (each bone's neighbours: within the radius)
		for (uint32 i = 0; i < (uint32)nb; i++)
		{
			int32 c[3]; const f32 v[3] = { points[i].x, points[i].y, points[i].z };
			for (int a = 0; a < 3; a++) c[a] = std::max(0, std::min(deformN[a] - 1, (int32)std::floor((v[a] - l[a]) / radius)));
			for (int32 z = std::max(0, c[2] - 1); z <= std::min(deformN[2] - 1, c[2] + 1); z++)
				for (int32 y = std::max(0, c[1] - 1); y <= std::min(deformN[1] - 1, c[1] + 1); y++)
					for (int32 x = std::max(0, c[0] - 1); x <= std::min(deformN[0] - 1, c[0] + 1); x++)
						for (uint32 b : deformCells[x + deformN[0] * (y + deformN[1] * z)])
						{
							if (b == i) continue;
							const f32 dx = points[b].x - v[0], dy = points[b].y - v[1], dz = points[b].z - v[2];
							if (dx * dx + dy * dy + dz * dz <= radius * radius) deformNear[i].push_back(b);
						}
		}
		BindDeformMeshes();
	}

	// A level of detail or a shadow's mesh made after the bones were set (the automatic levels are, the first time the
	// component is drawn): bound to them too, and bent as the rest is. (They were not: a wrecked car was whole again from
	// thirty metres on, and bent as it came near)
	void RenderingComponent::BindNewDeformMeshes()
	{
		if (deformBones.empty() || deformRadius <= 0.f) return;
		BindDeformMeshes();
		for (const uint8 m : deformMoved) if (m) { ApplyDeformBones(); break; }
	}

	void RenderingComponent::BindDeformMeshes()
	{
		std::set<IGeometry*> done;
		for (RenderingMesh* rm : DeformedMeshes())
		{
			IGeometry* g = rm->Geometry;
			if (!done.insert(g).second) continue;
			const BoundKey key{ g, g->GetInstanceID() };
			{
				std::lock_guard<std::mutex> lock(g_boundGuard);
				std::map<BoundKey, std::vector<uint32> >::const_iterator f = g_bound.find(key);
				if (f != g_bound.end()) { deformPalettes[g] = f->second; continue; }
			}
			// (a skeleton of its own already: not this one's)
			bool skinned = false;
			for (AttributeArray* aa : g->Attributes) if (aa) for (VertexAttribute* va : aa->Attributes) if (va && va->Name == "aBonesID") skinned = true;
			if (skinned) continue;
			const Positions p = PositionsOf(g);
			if (!p.base || !p.count) continue;
			std::vector<Vec4> ids(p.count), weights(p.count);
			std::map<uint32, uint32> local;
			std::vector<uint32> palette;
			for (size_t k = 0; k < p.count; k++)
			{
				f32 v[3]; memcpy(v, p.base + k * p.stride, sizeof(v));
				uint32 best[4]; f32 w[4];
				NearestDeformBones(v, best, w);
				f32 id[4];
				// (the bone's own number: every mesh of the component reads the one palette of all its bones - a palette of
				// its own each, the bones round it, was 5000 bones a frame for one damaged car, past the renderer's 8192 with
				// a few of them: the rest drawn unposed, the damage coming and going as the camera moved)
				for (int i = 0; i < 4; i++)
				{
					if (w[i] <= 0.f) { id[i] = 0.f; continue; }
					if (local.insert(std::make_pair(best[i], 0u)).second) palette.push_back(best[i]);
					id[i] = (f32)best[i];
				}
				ids[k] = Vec4(id[0], id[1], id[2], id[3]); weights[k] = Vec4(w[0], w[1], w[2], w[3]);
			}
			AttributeBuffer* ab = new AttributeBuffer(Buffer::Type::Attribute, Buffer::Draw::Static);
			ab->AddAttribute("aBonesID", Buffer::Attribute::Type::Vec4, ids.data(), p.count);
			ab->AddAttribute("aBonesWeight", Buffer::Attribute::Type::Vec4, weights.data(), p.count);
			ab->SendBuffer();
			g->Attributes.push_back(ab);
			g->buffersRevision++;
			deformPalettes[g] = palette;
			std::lock_guard<std::mutex> lock(g_boundGuard);
			g_bound[key] = palette;
		}
	}

	// (each bone's matrix from its move and turn - turned about its own point, then moved, in its meshes' own space - and
	// handed to the meshes whose bones moved)
	void RenderingComponent::ApplyDeformBones()
	{
		const size_t nb = deformBones.size();
		for (size_t i = 0; i < nb; i++)
		{
			const Vec3 &P = deformBones[i], &d = deformMove[i];
			const Vec3 t(deformTurn[i].x + deformCrumple[i].x, deformTurn[i].y + deformCrumple[i].y, deformTurn[i].z + deformCrumple[i].z);
			deformMoved[i] = (d.x != 0.f || d.y != 0.f || d.z != 0.f || t.x != 0.f || t.y != 0.f || t.z != 0.f);
			f32 R[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
			const f32 a = std::sqrt(t.x * t.x + t.y * t.y + t.z * t.z);
			if (a > 1e-7f)
			{
				const f32 x = t.x / a, y = t.y / a, z = t.z / a, c = std::cos(a), s = std::sin(a), C = 1.f - c;
				const f32 r[9] = { c + x * x * C, x * y * C - z * s, x * z * C + y * s,
					y * x * C + z * s, c + y * y * C, y * z * C - x * s,
					z * x * C - y * s, z * y * C + x * s, c + z * z * C };
				memcpy(R, r, sizeof(R));
			}
			Matrix &m = deformMatrices[i];
			for (int row = 0; row < 3; row++) for (int col = 0; col < 3; col++) m.m[col * 4 + row] = R[row * 3 + col];
			m.m[3] = m.m[7] = m.m[11] = 0.f; m.m[15] = 1.f;
			m.m[12] = P.x + d.x - (R[0] * P.x + R[1] * P.y + R[2] * P.z);
			m.m[13] = P.y + d.y - (R[3] * P.x + R[4] * P.y + R[5] * P.z);
			m.m[14] = P.z + d.z - (R[6] * P.x + R[7] * P.y + R[8] * P.z);
		}
		static const bool trace = getenv("PYROS_DEFORM_TRACE") != nullptr;
		if (trace)
		{
			size_t moved = 0; f32 big = 0.f; size_t meshes = 0, known = 0;
			for (size_t i = 0; i < nb; i++) { moved += deformMoved[i]; const f32* m = deformMatrices[i].m; big = std::max(big, std::fabs(m[0] - 1.f) + std::fabs(m[5] - 1.f) + std::fabs(m[10] - 1.f)); }
			size_t sent = 0, largest = 0;
			for (RenderingMesh* rm : DeformedMeshes()) { meshes++; known += deformPalettes.count(rm->Geometry); if (rm->BonesFrom) sent++; }
			fprintf(stderr, "[deform] %p %zu meshes posed by its one palette of %zu bones\n", (void*)this, sent, nb); (void)largest;
			fprintf(stderr, "[deform] %p apply: %zu bones, %zu moved, max diag off %.3f, %zu meshes (%zu with a palette)\n", (void*)this, nb, moved, big, meshes, known);
		}
		// (the one palette: every bone, sent once a frame for all the meshes it poses; a mesh none of whose bones moved
		// stays unposed - drawn as it was, batched as it was)
		if (!deformPalette) deformPalette = new RenderingMesh();
		deformPalette->SkinningBones = deformMatrices;
		{
			uint64 h = 1469598103934665603ull ^ (uint64)nb;
			for (const Matrix &m : deformMatrices) { uint64 w[8]; memcpy(w, m.m, sizeof(w)); for (int k = 0; k < 8; k++) { h = (h ^ w[k]) * 1099511628211ull; h ^= h >> 29; } }
			deformPalette->SkinningHash = h ? h : 1;
		}
		RenderingMesh::NoteBonesForDraw(deformPalette);
		for (RenderingMesh* rm : DeformedMeshes())
		{
			std::map<IGeometry*, std::vector<uint32> >::const_iterator f = deformPalettes.find(rm->Geometry);
			if (f == deformPalettes.end()) continue;
			bool any = false;
			for (uint32 b : f->second) if (deformMoved[b]) { any = true; break; }
			rm->BonesFrom = any ? deformPalette : NULL;
		}
	}

	void RenderingComponent::SetDeformBoneMoves(const std::vector<Vec3> &move, const std::vector<Vec3> &turn)
	{
		const size_t nb = deformBones.size();
		if (move.size() != nb || turn.size() != nb) return;
		PYROS_PROFILE_SCOPE("RC.DeformBones");
		deformMove = move; deformTurn = turn; deformCrumple.assign(nb, Vec3());
		ApplyDeformBones();
	}

	uint32 RenderingComponent::PushDeformBones(const Vec3 &centre, const Vec3 &direction, const f32 depth, const f32 radius, const f32 reach, const f32 buckle, const f32 crumple)
	{
		const size_t nb = deformBones.size();
		if (!nb || depth <= 0.f || radius <= 0.f) return 0;
		PYROS_PROFILE_SCOPE("RC.PushDeformBones");
		const auto hash = [](const f32 x, const f32 y, const f32 z) { f32 h = std::sin(x * 127.1f + y * 311.7f + z * 74.7f) * 43758.5453f; return h - std::floor(h); };
		const f32 r2 = radius * radius, rc = std::max(reach, 1e-3f);
		std::vector<uint32> pushed;
		for (uint32 i = 0; i < (uint32)nb; i++)
		{
			const Vec3 &P = deformBones[i];
			const f32 qx = P.x - centre.x, qy = P.y - centre.y, qz = P.z - centre.z;
			const f32 along = qx * direction.x + qy * direction.y + qz * direction.z;
			if (along >= rc || along <= -radius) continue;
			const f32 lx = qx - direction.x * along, ly = qy - direction.y * along, lz = qz - direction.z * along;
			const f32 lat2 = lx * lx + ly * ly + lz * lz;
			if (lat2 >= r2) continue;
			f32 wl = 1.f - lat2 / r2; wl *= wl;
			const f32 wa = along <= 0.f ? 1.f : std::pow(1.f - along / rc, 1.5f);
			const f32 m = depth * wl * wa;
			// (buckled: where the push runs out, out to the side and up - by the bone, the same fold every time)
			const f32 b = depth * buckle * wl * 4.f * wa * (1.f - wa) * (0.4f + 0.6f * hash(P.x, P.y, P.z));
			const f32 ll = std::sqrt(lat2) + 1e-4f;
			deformMove[i].x += direction.x * m + lx / ll * b * 0.6f;
			deformMove[i].y += direction.y * m + ly / ll * b * 0.6f + b * 0.5f;
			deformMove[i].z += direction.z * m + lz / ll * b * 0.6f;
			// (crumpled: turned about an axis of its own, as much as it was pushed)
			if (crumple > 0.f)
			{
				const f32 ang = m * crumple * (0.5f + hash(P.z, P.x, P.y));
				f32 ax = hash(P.x + 3.f, P.y, P.z) - 0.5f, ay = hash(P.x, P.y + 5.f, P.z) - 0.5f, az = hash(P.x, P.y, P.z + 7.f) - 0.5f;
				const f32 al = std::sqrt(ax * ax + ay * ay + az * az) + 1e-6f;
				deformCrumple[i].x += ax / al * ang; deformCrumple[i].y += ay / al * ang; deformCrumple[i].z += az / al * ang;
			}
			pushed.push_back(i);
		}
		if (pushed.empty()) return 0;
		TurnDeformBones(pushed);
		ApplyDeformBones();
		return (uint32)pushed.size();
	}
	void RenderingComponent::TurnDeformBones(const std::vector<uint32> &pushed)
	{
		// (and turned as the shape bends round it: from how its neighbours moved against it - for a turn w, each
		// neighbour at r moved w x r more, and r x (w x r) over |r|^2, averaged about it, is 2/3 of w)
		std::vector<uint32> turnThese; std::vector<uint8_t> in(deformBones.size(), 0);
		const auto add = [&](const uint32 b) { if (!in[b]) { in[b] = 1; turnThese.push_back(b); } };
		for (uint32 i : pushed) { add(i); for (uint32 j : deformNear[i]) add(j); }
		for (uint32 i : turnThese)
		{
			f32 w[3] = { 0, 0, 0 }; uint32 n = 0;
			const Vec3 &P = deformBones[i], &u = deformMove[i];
			for (uint32 j : deformNear[i])
			{
				const f32 rx = deformBones[j].x - P.x, ry = deformBones[j].y - P.y, rz = deformBones[j].z - P.z;
				const f32 dx = deformMove[j].x - u.x, dy = deformMove[j].y - u.y, dz = deformMove[j].z - u.z;
				const f32 rr = rx * rx + ry * ry + rz * rz;
				if (rr < 1e-8f) continue;
				w[0] += (ry * dz - rz * dy) / rr; w[1] += (rz * dx - rx * dz) / rr; w[2] += (rx * dy - ry * dx) / rr;
				n++;
			}
			deformTurn[i] = n ? Vec3(w[0], w[1], w[2]) * (1.5f / (f32)n) : Vec3();
		}
	}
	// A bone at P that would move by d: what it moves by with the solids in the way
	Vec3 RenderingComponent::AgainstDeformSolids(const Vec3 &P, const Vec3 &d0) const
	{
		Vec3 d = d0;
		for (const DeformSolid &s : deformSolids)
		{
			const f32 p[3] = { P.x - s.centre.x, P.y - s.centre.y, P.z - s.centre.z }, h[3] = { s.half.x, s.half.y, s.half.z };
			// (how far from it: what is close goes with it - an arch stays round its wheel)
			f32 out2 = 0.f;
			for (int a = 0; a < 3; a++) { const f32 o = std::max(0.f, std::fabs(p[a]) - h[a]); out2 += o * o; }
			const f32 k = std::max(0.f, std::min(1.f, (std::sqrt(out2) - 0.06f) / 0.30f)), own = k * k * (3.f - 2.f * k);
			d = s.move + (d - s.move) * own;
			// (and what comes at it from further off stops at it, some of the way short: sheet has a thickness, folded)
			const f32 m[3] = { d.x - s.move.x, d.y - s.move.y, d.z - s.move.z }, g[3] = { h[0] + 0.04f, h[1] + 0.22f, h[2] + 0.05f };
			f32 in = 0.f, leave = 1.f; bool meets = true, inside = true;
			for (int a = 0; a < 3 && meets; a++)
			{
				if (std::fabs(p[a]) > g[a]) inside = false;
				if (std::fabs(m[a]) < 1e-6f) { if (std::fabs(p[a]) > g[a]) meets = false; continue; }
				f32 t0 = (-g[a] - p[a]) / m[a], t1 = (g[a] - p[a]) / m[a];
				if (t0 > t1) std::swap(t0, t1);
				in = std::max(in, t0); leave = std::min(leave, t1);
				if (in > leave) meets = false;
			}
			if (meets && !inside) d = s.move + (d - s.move) * (in * 0.9f);
		}
		return d;
	}
	uint32 RenderingComponent::CrushDeformBones(const Vec3 &centre, const Vec3 &direction, const f32 depth, const f32 radius, const f32 reach, const f32 fold, const f32 height, const f32 most)
	{
		const size_t nb = deformBones.size();
		if (!nb || depth <= 0.f || radius <= 0.f) return 0;
		PYROS_PROFILE_SCOPE("RC.CrushDeformBones");
		const auto ease = [](const f32 t) { const f32 k = std::max(0.f, std::min(1.f, t)); return k * k * (3.f - 2.f * k); };
		const Vec3 mid = (deformLo + deformHi) * 0.5f;
		const bool strengths = deformGives.size() == nb;
		std::vector<uint32> pushed;
		// (the solids first, each by its near face: then the shape against them where they are now)
		for (DeformSolid &s : deformSolids)
		{
			const Vec3 q = s.centre - centre;
			const f32 deep = std::fabs(direction.x) * s.half.x + std::fabs(direction.y) * s.half.y + std::fabs(direction.z) * s.half.z;
			const f32 middle = q.dotProduct(direction), along = middle - deep;
			const f32 lat = std::max(0.f, (q - direction * middle).magnitude() - 0.3f);
			if (along >= reach || middle < 0.f || lat >= radius) continue;
			const f32 across = 1.f - ease((lat / radius - 0.35f) / 0.65f), behind = along <= 0.f ? 1.f : 1.f - ease(along / reach);
			const f32 had = std::max(0.f, s.move.dotProduct(direction));
			s.move = s.move + direction * (depth * across * behind * s.give * std::max(0.f, 1.f - had / std::max(0.01f, s.most)));
			const f32 far = s.move.magnitude();
			if (far > s.most) s.move = s.move * (s.most / far);
		}
		for (uint32 i = 0; i < (uint32)nb; i++)
		{
			const Vec3 &P = deformBones[i];
			const Vec3 q = P - centre;
			const f32 along = q.dotProduct(direction);
			if (along >= reach) continue;
			const Vec3 side = q - direction * along;
			const f32 lat = side.magnitude();
			if (lat >= radius) continue;
			const f32 give = strengths ? deformGives[i] : 1.f;
			if (give <= 0.f) continue;
			const f32 across = 1.f - ease((lat / radius - 0.35f) / 0.65f);           // (flat over the middle third)
			const f32 behind = along <= 0.f ? 1.f : 1.f - ease(along / reach);        // (and eased out into the car)
			Vec3 &d = deformMove[i];
			// (what it has given already, and the most it may: each blow finds it harder)
			const f32 limit = std::max(0.02f, most * give), had = std::max(0.f, d.dotProduct(direction));
			const f32 m = depth * across * behind * give * std::max(0.f, 1.f - had / limit);
			if (m < 1e-5f) continue;
			d = d + direction * m;
			// (the folds: out from the car's middle and in again, along the way it was pushed - the same place each time,
			// from where the bone stands, not from where the blow fell: the next push deepens the crease that is there)
			if (height > 0.f && fold > 0.01f)
			{
				Vec3 out = P - mid; out = out - direction * out.dotProduct(direction);
				const f32 ol = out.magnitude();
				if (ol > 0.05f)
				{
					out = out * (1.f / ol);
					const f32 phase = (P.dotProduct(direction) + 0.35f * (P.x + P.y * 0.5f) * (direction.z < 0.f ? 1.f : -1.f)) / fold;
					// (nearer a fold than a wave: flat between the creases, and narrower out than in)
					const f32 c = std::cos(phase * 6.2831853f), crease = 0.55f * c + 0.45f * (2.f * std::fabs(phase - std::floor(phase) - 0.5f) * 2.f - 1.f);
					const f32 folding = 4.f * behind * (1.f - behind) * 0.75f + 0.25f * behind;
					const f32 h = m * height * folding * crease;
					const f32 off = d.dotProduct(out), high = 0.16f * give;
					d = d + out * (std::max(-high, std::min(high, off + h)) - off);
				}
			}
			if (!deformSolids.empty()) d = AgainstDeformSolids(P, d);
			pushed.push_back(i);
		}
		if (pushed.empty()) return 0;
		TurnDeformBones(pushed);
		ApplyDeformBones();
		return (uint32)pushed.size();
	}

	Vec3 RenderingComponent::DeformPoint(const Vec3 &p) const
	{
		if (deformBones.empty() || deformMatrices.size() != deformBones.size()) return p;
		const f32 v[3] = { p.x, p.y, p.z };
		uint32 best[4]; f32 w[4];
		NearestDeformBones(v, best, w);
		Vec3 out(0.f, 0.f, 0.f);
		for (int i = 0; i < 4; i++)
		{
			if (w[i] <= 0.f) continue;
			const f32* m = deformMatrices[best[i]].m;
			out.x += w[i] * (m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]);
			out.y += w[i] * (m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]);
			out.z += w[i] * (m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]);
		}
		return out;
	}

	void RenderingComponent::ClearDeformBoneMoves()
	{
		if (getenv("PYROS_DEFORM_TRACE")) fprintf(stderr, "[deform] %p clear: %zu bones\n", (void*)this, deformBones.size());
		for (DeformSolid &o : deformSolids) o.move = Vec3();
		std::fill(deformMove.begin(), deformMove.end(), Vec3());
		std::fill(deformTurn.begin(), deformTurn.end(), Vec3());
		std::fill(deformCrumple.begin(), deformCrumple.end(), Vec3());
		std::fill(deformMoved.begin(), deformMoved.end(), (uint8)0);
		for (Matrix &m : deformMatrices) m = Matrix();
		for (RenderingMesh* rm : DeformedMeshes()) if (rm->BonesFrom == deformPalette) rm->BonesFrom = NULL;
		if (deformPalette) { deformPalette->SkinningBones.clear(); deformPalette->SkinningHash = 0; RenderingMesh::NoteBonesForDraw(deformPalette); }
	}

	bool RenderingComponent::AddSimplifiedLOD(const f32 ratio, const f32 reach)
	{
		Model* model = dynamic_cast<Model*>(renderable.get());
		if (!model || model->GetPath().empty()) return false;
		std::shared_ptr<SimplifiedModel> simple = SimplifiedModel::LoadShared(model->GetPath(), ratio);
		if (!simple || simple->Geometries.empty()) return false;
		AddLODOwnMaterials(simple, reach);
		return true;
	}

	// PYROS_AUTO_LOD=0: no automatic levels are made - for telling whether something seen is theirs.
	void RenderingComponent::SetAutoLOD(const bool on) { g_autoLod = on; }
	bool RenderingComponent::GetAutoLOD() { return g_autoLod; }
	void RenderingComponent::SetAutoLODInUse(const bool on) { if (on != g_autoLodInUse) { g_autoLodInUse = on; g_autoLodChanges++; RenderState::Touch(); } }
	bool RenderingComponent::GetAutoLODInUse() { return g_autoLodInUse; }
	// How far each level of detail reaches, as a multiple of what the scene says: the
	// application's quality setting for the machine it is on (1: as authored; 2: every
	// level kept to twice the distance; 0.5: half).
	namespace {
		f32 g_lodScale = 1.f;
		f32 g_lodFade = 0.25f;
		f64 LodClock() { return std::chrono::duration<f64>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
	}
	void RenderingComponent::SetLODCrossfade(const f32 seconds) { g_lodFade = seconds > 0.f ? seconds : 0.f; }
	f32 RenderingComponent::GetLODCrossfade() { return g_lodFade; }
	void RenderingComponent::SetLODDistanceScale(const f32 scale) { const f32 s = std::max(0.05f, scale); if (s != g_lodScale) { g_lodScale = s; g_autoLodChanges++; RenderState::Touch(); } }
	f32 RenderingComponent::GetLODDistanceScale() { return g_lodScale; }

	// The first time it is listed, a model of no levels gets its own - made ahead (SimplifiedModel::
	// PrepareAutomatic, from the moment the component was made: at load, mostly), so here they are only
	// taken. One still being made is drawn as it is meanwhile and asked again every frame.
	void RenderingComponent::TryAutomaticLODs()
	{
		if (autoLodTried && !autoLodWaiting) return;
		autoLodTried = true;
		if (!g_autoLod || autoLevels != 0 || Meshes.size() != 1 || IsInstanced() || !Owner || !renderable) { autoLodWaiting = false; return; }
		std::shared_ptr<Model> model = std::dynamic_pointer_cast<Model>(renderable);
		// (not for what bends: a simplified copy of a skinned body was drawn with no pose of its own - a bot far off stood
		// in its bind pose, arms out, legs still)
		if (model) for (size_t i = 0; i < model->Geometries.size(); i++) if (model->Geometries[i]->materialProperties.haveBones) { autoLodWaiting = false; return; }
		if (g_autoLodAhead && model && !model->GetPath().empty())
		{
			SimplifiedModel::PrepareAutomatic(model);        // (one made since loading: begun now)
			if (!SimplifiedModel::AutomaticReady(model->GetPath(), false))
			{
				if (!autoLodWaiting) { autoLodWaiting = true; g_autoLodWaiting.push_back(this); }
				return;
			}
		}
		if (autoLodWaiting) { autoLodWaiting = false; g_autoLodWaiting.erase(std::remove(g_autoLodWaiting.begin(), g_autoLodWaiting.end(), this), g_autoLodWaiting.end()); }
		const Vec3 &scale = Owner->GetScale();
		AddAutomaticLODs(renderable->GetBoundingSphereRadius() * std::max(fabs(scale.x), std::max(fabs(scale.y), fabs(scale.z))));
	}

	void RenderingComponent::PollAutomaticLODs()
	{
		if (!g_autoLodWaiting.empty())
		{
			const std::vector<RenderingComponent*> waiting = g_autoLodWaiting;
			for (size_t i = 0; i < waiting.size(); i++) waiting[i]->TryAutomaticLODs();
		}
		if (!g_impostorWaiting.empty() && !ImpostorBank::AnyPending())
		{
			const std::vector<RenderingComponent*> waiting = g_impostorWaiting;
			for (size_t i = 0; i < waiting.size(); i++) { waiting[i]->autoImpostorTried = false; waiting[i]->TryAutomaticImpostor(); }
		}
	}

	void RenderingComponent::TryAutomaticImpostor()
	{
		if (autoImpostorTried) return;
		autoImpostorTried = true;
		auto stopWaiting = [this]() {
			if (!autoImpostorWaiting) return;
			autoImpostorWaiting = false;
			g_impostorWaiting.erase(std::remove(g_impostorWaiting.begin(), g_impostorWaiting.end(), this), g_impostorWaiting.end());
		};
		Model* model = dynamic_cast<Model*>(renderable.get());
		if (!g_autoLod || !ImpostorBank::Enabled() || IsInstanced() || !Owner || !model || model->GetPath().empty() || autoLodWaiting)
		{
			if (autoLodWaiting) autoImpostorTried = false;     // (its mesh levels first)
			else stopWaiting();
			return;
		}
		// (not for what bends - a skinned model - nor what already ends in a picture of itself)
		for (size_t i = 0; i < model->Geometries.size(); i++) if (model->Geometries[i]->materialProperties.haveBones) { stopWaiting(); return; }
		// (nor what places its own vertices - a custom surface's Vertex(): a sea drawn round the eye, grass in the wind; a
		// picture of it as it stands in its file is nothing like it - NatureLab's sea baked one for 5 s, every first run)
		// (walked, not indexed: Meshes[l] INSERTS a missing level, and each insert raised the bound - a component whose
		// levels were not 0..n-1 grew the map by one empty level a step, for as long as its highest key: a Windows player
		// froze here, the main thread in malloc under TryAutomaticImpostor, with no frame for 8 s)
		for (const auto &level : Meshes)
			for (RenderingMesh* m : level.second)
				if (CustomShaderMaterial* cm = dynamic_cast<CustomShaderMaterial*>(m->Material.get()))
					if (cm->GetSurfaceSource().find("void Vertex(") != std::string::npos) { stopWaiting(); return; }
		if (!lodRenderables.empty() && (std::dynamic_pointer_cast<ImpostorQuad>(lodRenderables.back()) || std::dynamic_pointer_cast<Card>(lodRenderables.back()))) { stopWaiting(); return; }
		uint32 triangles = 0;
		for (size_t i = 0; i < model->Geometries.size(); i++) triangles += (uint32)(model->Geometries[i]->GetIndexData().size() / 3);
		if (triangles < 200) { stopWaiting(); return; }      // (a box is cheaper drawn as it is)
		// (in its own colour: the nearest level's material, where every mesh of it has the same one)
		std::shared_ptr<IMaterial> look;
		if (!Meshes[0].empty() && Meshes[0][0]->Material)
		{
			look = Meshes[0][0]->Material;
			for (RenderingMesh* m : Meshes[0]) if (m->Material != look) { look.reset(); break; }
		}
		// (nor what is see-through: a glow round a thing - the game's pulsing outline of the loot nearest, its alpha new every
		// frame - was a new impostor asked for every frame, 800 of one bandage in half a minute, each 100 ms of baking)
		for (const auto &level : Meshes)
			for (RenderingMesh* m : level.second)
				if (m->Material && m->Material->IsTransparent()) { stopWaiting(); return; }
		const ImpostorBank::Entry* e = ImpostorBank::Request(model->GetPath(), look);
		if (!e)
		{
			if (!autoImpostorWaiting) { autoImpostorWaiting = true; g_impostorWaiting.push_back(this); }
			return;
		}
		stopWaiting();
		// From where its screen size is a view's worth of the bake (40 radii - a few dozen pixels), and not before its
		// last mesh level has had its own reach
		const Vec3 &scale = Owner->GetScale();
		const f32 worldRadius = renderable->GetBoundingSphereRadius() * std::max(fabs(scale.x), std::max(fabs(scale.y), fabs(scale.z)));
		f32 from = std::max(worldRadius * 40.f, 1.f);
		std::shared_ptr<IMaterial> material = e->material;
		if (Meshes.size() == 1 && LODDistances.empty()) { SetFirstLODDistance(from); AddLOD(e->quad, 1e9f, material); }
		else if (LODDistances.size() == Meshes.size())         // (its last level reaching all the way out: ended at the impostor)
		{
			const f32 lastFrom = LODDistances.size() >= 2 ? LODDistances[LODDistances.size() - 2] : 0.f;
			from = std::max(from, lastFrom * 1.5f);
			LODDistances.back() = from;
			AddLOD(e->quad, 1e9f, material);
		}
		else if (LODDistances.size() + 1 == Meshes.size())     // (levels given: the last runs on past its own start)
		{
			from = std::max(from, LODDistances.back() * 1.5f);
			AddLOD(e->quad, from, material);
		}
		else return;
		autoImpostorLevel = (int32)GetLODSize() - 1;
		LastLodDistance = -1.f;
		RenderState::Touch();
	}

	bool RenderingComponent::AddAutomaticLODs(const f32 worldRadius, const f32 given)
	{
		const uint32 kLightest = SimplifiedModel::AutoLightest;
		static const f32 kFrom[3] = { 12.f, 28.f, 60.f };
		const f32* kRatio = SimplifiedModel::AutoRatios;
		if (!g_autoLod || autoLevels != 0 || worldRadius <= 0.f) return false;
		Model* model = dynamic_cast<Model*>(renderable.get());
		if (!model || model->GetPath().empty()) return false;
		uint32 triangles = 0;
		for (size_t i = 0; i < model->Geometries.size(); i++)
		{
			if (model->Geometries[i]->materialProperties.haveBones) return false;     // (a skinned body: see TryAutomaticLODs)
			triangles += (uint32)(model->Geometries[i]->GetIndexData().size() / 3);
		}
		if (triangles < kLightest) return false;
		const f32 first = worldRadius * kFrom[0];
		if (given > 0.f)
		{
			// one level, between the model itself and the levels it was given -
			// where they leave room for one
			if (given < first * 1.4f || Meshes.size() != 1) return false;
			SetFirstLODDistance(first);
			if (!AddSimplifiedLOD(0.4f, given)) { SetFirstLODDistance(given); return false; }
			autoLevels = 1;
			return true;
		}
		if (Meshes.size() != 1) return false;
		// (a model that cannot be simplified - loose cards, a crowd's people: SimplifiedModel keeps it as it is - gets no
		// levels: each would be the model again, crossfaded into itself)
		{
			const std::shared_ptr<SimplifiedModel> lightest = SimplifiedModel::LoadShared(model->GetPath(), kRatio[0]);
			if (lightest && lightest->GetTriangleCount() * 10 > lightest->GetSourceTriangleCount() * 9) return false;
		}
		SetFirstLODDistance(first);
		for (int l = 0; l < 3; l++)
		{
			const f32 reach = (l < 2) ? worldRadius * kFrom[l + 1] : 1e9f;
			if (AddSimplifiedLOD(kRatio[l], reach)) autoLevels++;
			else break;
		}
		if (autoLevels == 0) { SetFirstLODDistance(1e9f); return false; }
		// (the last level made reaches all the way out)
		LODDistances.back() = 1e9f;
		autoLodRadius = worldRadius;
		// (a quarter of the model for its shadow - unless it was given a shadow mesh of its own, which
		// this used to throw away: a scene's "shadowRenderable" never cast on any model with levels)
		if (shadowDetail <= 0.f && !shadowRenderable && triangles >= 3000) SetShadowDetail(0.25f);
		return true;
	}

	void RenderingComponent::RescaleAutomaticLODs(const f32 worldRadius)
	{
		if (autoLevels == 0 || autoLodRadius <= 0.f || worldRadius <= 0.f) return;
		const f32 k = worldRadius / autoLodRadius;
		if (k > 0.8f && k < 1.25f) return;           // (not for an arm's swing: for a size that was wrong)
		for (size_t i = 0; i < LODDistances.size(); i++)
			if (LODDistances[i] < 1e8f) LODDistances[i] *= k;
		autoLodRadius = worldRadius;
		LastLodDistance = -1.f;                         // (asked again next time, at this size)
		RenderState::Touch();
	}

	void RenderingComponent::ClearLODs()
	{
		RenderState::Touch();
		FinishLODFade();
		if (Meshes.size() <= 1) { LOD = false; if (LODDistances.size() > 1) LODDistances.resize(1); return; }
		// the scene is drawing one level's meshes: make that the nearest
		// before the others go
		if (LodInUse != 0)
		{
			if (Registered && Scene) UpdateLOD(0, true);
			else LodInUse = 0;
		}
		for (std::map<uint32, std::vector<RenderingMesh*> >::iterator i = Meshes.begin(); i != Meshes.end();)
		{
			if (i->first == 0) { ++i; continue; }
			for (size_t k = 0; k < i->second.size(); k++) delete i->second[k];
			i = Meshes.erase(i);
		}
		if (LODDistances.size() > 1) LODDistances.resize(1);
		// (GetLODRenderables() puts the nearest level's first by itself)
		lodRenderables.clear();
		lodOwnMaterials.clear();
		LOD = false;
	}

	void RenderingComponent::SetShadowRenderable(const std::shared_ptr<Renderable> &renderable, const f32 from)
	{
		SayDrawnChanged();        // (a kept list holds nothing of the shadow's mesh: only this component's entries are read again)
		for (size_t i = 0; i < shadowMeshes.size(); i++) delete shadowMeshes[i];
		shadowMeshes.clear();
		shadowRenderable.reset();
		if (!renderable || renderable->Geometries.empty()) return;
		const std::vector<RenderingMesh*> &own = Meshes[0];
		if (own.empty()) return;
		shadowRenderable = renderable;
		{
			f32 size = this->renderable ? this->renderable->GetBoundingSphereRadius() : 0.f;
			if (Owner) { const Vec3 &sc = Owner->GetScale(); size *= std::max(fabs(sc.x), std::max(fabs(sc.y), fabs(sc.z))); }
			shadowMeshFromSQR = (3.f * size) * (3.f * size);
			if (from >= 0.f) shadowMeshFromSQR = from * from;
		}
		for (size_t i = 0; i < renderable->Geometries.size(); i++)
		{
			RenderingMesh* m = new RenderingMesh(0);
			m->Geometry = renderable->Geometries[i];
			// (a skinned one is posed with the model: SkeletonAnimationInstance
			// fills the matrices of every mesh the component has)
			if (renderable->Geometries[i]->materialProperties.haveBones)
			{
				m->MapBoneIDs = renderable->Geometries[i]->MapBoneIDs;
				m->BoneOffsetMatrix = renderable->Geometries[i]->BoneOffsetMatrix;
			}
			m->standsFor = own[std::min(i, own.size() - 1)];
			m->Material = own[std::min(i, own.size() - 1)]->Material;
			// (a stand-in with fewer parts than the model borrows the material of a part that casts:
			// the Polo's first is its glass, and a see-through caster casts nothing)
			if (renderable->Geometries.size() < own.size() && m->Material && m->Material->IsTransparent())
				for (size_t k = 0; k < own.size(); k++)
					if (own[k]->Material && !own[k]->Material->IsTransparent() && own[k]->Material->IsCastingShadows())
					{ m->standsFor = NULL; m->Material = own[k]->Material; break; }
			m->CullingGeometry = own[std::min(i, own.size() - 1)]->CullingGeometry;
			m->renderingComponent = this;
			shadowMeshes.push_back(m);
		}
		BindNewDeformMeshes();
	}

	bool RenderingComponent::SetShadowDetail(const f32 ratio)
	{
		shadowDetail = 0.f;
		// (1: casts itself, asked for - kept so: the levels made later gave it a quarter after all. A car's wheel cast a
		// quarter of its triangles - a spiky blot that turned as the wheel did)
		if (ratio >= 0.999f) { SetShadowRenderable(std::shared_ptr<Renderable>()); shadowDetail = 1.f; return true; }
		if (ratio <= 0.f) { SetShadowRenderable(std::shared_ptr<Renderable>()); return true; }
		Model* model = dynamic_cast<Model*>(renderable.get());
		if (!model || model->GetPath().empty()) { SetShadowRenderable(std::shared_ptr<Renderable>()); return false; }
		SetShadowRenderable(SimplifiedModel::LoadShared(model->GetPath(), ratio));
		if (shadowMeshes.empty()) return false;
		shadowDetail = ratio;
		return true;
	}

	const uint32 RenderingComponent::GetLODSize() const
	{
		return Meshes.size();
	}

	uint32 RenderingComponent::LevelAtDistanceSQR(const f32 Distance) const
	{
		for (size_t i = 0; i < LODDistances.size(); i++)
			if (Distance < LODDistances[i] * LODDistances[i] * g_lodScale * g_lodScale)
				return (autoLevels != 0 && !g_autoLodInUse && i >= 1 && i <= autoLevels) ? 0 : (uint32)i;
		return (uint32)LODDistances.size();
	}
	f32 RenderingComponent::LevelFadeAtDistanceSQR(const f32 Distance, uint32 &level) const
	{
		level = LevelAtDistanceSQR(Distance);
		if (level >= LODDistances.size()) return 0.f;
		// (the last eighth of the way to where the next level takes over)
		const f32 handOver = LODDistances[level] * g_lodScale;
		const f32 d = sqrtf(Distance), from = handOver * 0.875f;
		return d <= from ? 0.f : std::min((d - from) / std::max(handOver - from, 1e-4f), 1.f);
	}
	namespace
	{
		struct MergeGroup { std::shared_ptr<IMaterial> material; PrimitiveGeometry* geometry = nullptr; bool tangents = false; };
		struct MergeWork { std::vector<MergeGroup> casters, others; std::vector<std::pair<GameObject*, std::shared_ptr<GameObject> > > taken; };

		// A child that can be baked: one rendering component, a Primitive's geometry, nothing else
		RenderingComponent* Mergeable(const std::shared_ptr<GameObject> &child)
		{
			if (!child || !child->GetChildren().empty() || child->GetComponents().size() != 1) return nullptr;
			RenderingComponent* rc = dynamic_cast<RenderingComponent*>(child->GetComponents()[0].get());
			if (!rc || rc->HasLOD() || rc->GetLODSize() > 1 || rc->IsInstanced() || rc->HasBones() || !rc->IsActive()) return nullptr;
			std::vector<RenderingMesh*> &meshes = rc->GetMeshes(0);
			if (meshes.empty()) return nullptr;
			for (RenderingMesh* m : meshes)
			{
				PrimitiveGeometry* pg = m ? dynamic_cast<PrimitiveGeometry*>(m->Geometry) : nullptr;
				if (!pg || !m->Material || pg->tVertex.empty() || pg->tNormal.size() != pg->tVertex.size() || pg->tTexcoord.size() != pg->tVertex.size()) return nullptr;
			}
			return rc;
		}

		// Its meshes into the groups, placed by `place` (the child's matrix in the merged mesh's space)
		void Bake(RenderingComponent* rc, const Matrix &place, MergeWork &w)
		{
			const Matrix turn = place.Inverse().Transpose();     // (its normals')
			std::vector<MergeGroup> &groups = rc->IsCastingShadows() ? w.casters : w.others;
			for (RenderingMesh* m : rc->GetMeshes(0))
			{
				PrimitiveGeometry* src = static_cast<PrimitiveGeometry*>(m->Geometry);
				const Matrix toMesh = place * m->Pivot;
				MergeGroup* g = nullptr;
				for (MergeGroup &x : groups) if (x.material == m->Material) { g = &x; break; }
				if (!g) { groups.push_back(MergeGroup()); g = &groups.back(); g->material = m->Material; g->geometry = new PrimitiveGeometry(); }
				PrimitiveGeometry* dst = g->geometry;
				if (!src->tTangent.empty()) g->tangents = true;     // (made again over the whole, where a part had them: a normal map's)
				const __INDEX_C_TYPE__ base = (__INDEX_C_TYPE__)dst->tVertex.size();
				for (size_t v = 0; v < src->tVertex.size(); v++)
				{
					dst->tVertex.push_back(toMesh * src->tVertex[v]);
					const Vec3 n = turn * src->tNormal[v] - turn * Vec3(0.f, 0.f, 0.f);
					dst->tNormal.push_back(n.normalize());
					dst->tTexcoord.push_back(src->tTexcoord[v]);
				}
				for (__INDEX_C_TYPE__ i : src->index) dst->index.push_back(base + i);
			}
		}

		// The groups as one child "Merged" of `target` (a component for what casts shadows, one for what does not), and
		// the baked children taken away
		uint32 Finish(GameObject* target, MergeWork &w, const bool keep = false)
		{
			if (w.taken.empty()) return 0;
			std::shared_ptr<GameObject> holder = std::make_shared<GameObject>();
			holder->SetName("Merged");
			for (int pass = 0; pass < 2; pass++)
			{
				std::vector<MergeGroup> &groups = pass == 0 ? w.casters : w.others;
				if (groups.empty()) continue;
				std::shared_ptr<Renderable> renderable = std::make_shared<Renderable>();
				for (MergeGroup &g : groups)
				{
					g.geometry->CreateBuffers(g.tangents);
					g.geometry->SendBuffers();
					g.geometry->materialProperties.haveColor = true; g.geometry->materialProperties.Color = Vec4(1.f, 1.f, 1.f, 1.f);
					renderable->Geometries.push_back(g.geometry);
				}
				renderable->CalculateBounding();
				std::shared_ptr<RenderingComponent> rc = std::make_shared<RenderingComponent>(renderable, groups[0].material);
				std::vector<RenderingMesh*> &meshes = rc->GetMeshes(0);
				for (size_t i = 0; i < meshes.size() && i < groups.size(); i++) if (meshes[i]) meshes[i]->Material = groups[i].material;
				if (pass == 1) rc->DisableCastShadows();
				holder->Add(std::static_pointer_cast<IComponent>(rc));
			}
			if (!keep) for (std::pair<GameObject*, std::shared_ptr<GameObject> > &t : w.taken) t.first->RemoveGameObject(t.second);
			target->Add(holder);
			return (uint32)w.taken.size();
		}

		// Its matrix in the world as its own and its parents' positions say now (a scene just loaded has not been walked yet)
		Matrix WorldNow(GameObject* go)
		{
			std::vector<GameObject*> chain;
			for (GameObject* g = go; g; g = g->GetParent()) chain.push_back(g);
			for (size_t i = chain.size(); i-- > 0;) chain[i]->RefreshTransformation();
			return go->GetWorldTransformation();
		}
	}

	uint32 RenderingComponent::MergeChildMeshes(GameObject* parent)
	{
		if (!parent) return 0;
		MergeWork w;
		const std::vector<std::shared_ptr<GameObject> > kids = parent->GetChildren();
		for (const std::shared_ptr<GameObject> &child : kids)
		{
			RenderingComponent* rc = Mergeable(child);
			if (!rc) continue;
			child->RefreshTransformation();     // (where it is in the parent: its own matrix, as its position, rotation and scale say now)
			Bake(rc, child->GetLocalTransformation(), w);
			w.taken.push_back(std::make_pair(parent, child));
		}
		return Finish(parent, w);
	}

	uint32 RenderingComponent::MergeMeshesInto(GameObject* target, const std::vector<GameObject*> &sources, const bool keep)
	{
		if (!target) return 0;
		MergeWork w;
		const Matrix toTarget = WorldNow(target).Inverse();
		for (GameObject* source : sources)
		{
			if (!source || source == target) continue;
			const std::vector<std::shared_ptr<GameObject> > kids = source->GetChildren();
			bool any = false;
			for (const std::shared_ptr<GameObject> &child : kids)
			{
				RenderingComponent* rc = Mergeable(child);
				if (!rc) continue;
				if (!any) { WorldNow(source); any = true; }
				child->RefreshTransformation();
				Bake(rc, toTarget * child->GetWorldTransformation(), w);
				w.taken.push_back(std::make_pair(source, child));
			}
		}
		return Finish(target, w, keep);
	}

	uint32 RenderingComponent::MergeMeshesByCell(GameObject* parent, const std::vector<GameObject*> &sources, const f32 cellSize)
	{
		if (!parent || sources.empty()) return 0;
		const f32 cell = cellSize > 1.f ? cellSize : 128.f;
		// (each by where it is, into the square of the ground it stands in; one merged object a square, at its middle)
		std::map<std::pair<int32, int32>, std::vector<GameObject*> > cells;
		for (GameObject* g : sources)
		{
			if (!g) continue;
			const Vec3 at = WorldNow(g).GetTranslation();
			cells[std::make_pair((int32)std::floor(at.x / cell), (int32)std::floor(at.z / cell))].push_back(g);
		}
		uint32 merged = 0;
		for (std::map<std::pair<int32, int32>, std::vector<GameObject*> >::iterator c = cells.begin(); c != cells.end(); ++c)
		{
			std::shared_ptr<GameObject> target = std::make_shared<GameObject>();
			target->SetName("MergedCell_" + std::to_string(c->first.first) + "_" + std::to_string(c->first.second));
			target->SetPosition(Vec3((c->first.first + 0.5f) * cell, 0.f, (c->first.second + 0.5f) * cell));
			parent->Add(target);
			merged += MergeMeshesInto(target.get(), c->second);
		}
		return merged;
	}

	f32 RenderingComponent::LODDistanceSQR(const Vec3 &from, const Vec3 &ownerPosition, const Vec3 &ownerScale)
	{
		const f32 maxScale = std::max(fabs(ownerScale.x), std::max(fabs(ownerScale.y), fabs(ownerScale.z)));
		Vec3 sphere; f32 sphereRadius;
		GetLODSphere(sphere, sphereRadius);
		const f32 d = std::max(0.f, from.distance(ownerPosition + sphere * ownerScale) - sphereRadius * maxScale);
		return d * d;
	}
	void RenderingComponent::GetLODSphere(Vec3 &centre, f32 &radius)
	{
		const size_t parts = GetOwner() ? GetOwner()->GetComponents().size() : 0;
		if (lodSphereRadius < 0.f || parts != lodSphereParts)
		{
			lodSphereParts = parts;
			lodSphereCentre = BoundingSphereCenter;
			lodSphereRadius = BoundingSphereRadius;
			if (GetOwner())
			{
				const std::vector<std::shared_ptr<IComponent> > &comps = GetOwner()->GetComponents();
				for (size_t i = 0; i < comps.size(); i++)
				{
					IComponent* c = comps[i].get();
					if (!c || c == this) continue;
					const uint32 t = c->GetComponentType();
					if (t != ComponentType::RenderingComponent && t != ComponentType::RenderingInstancedComponent) continue;
					RenderingComponent* o = static_cast<RenderingComponent*>(c);
					if (!o->HasLOD()) continue;
					// grow the sphere to hold the other part's (Ritter's step)
					const Vec3 oc = o->GetBoundingSphereCenter();
					const f32 orad = o->GetBoundingSphereRadius();
					const f32 d = (oc - lodSphereCentre).magnitude();
					if (d + orad <= lodSphereRadius) continue;
					if (d + lodSphereRadius <= orad) { lodSphereCentre = oc; lodSphereRadius = orad; continue; }
					const f32 r = (lodSphereRadius + d + orad) * 0.5f;
					lodSphereCentre = lodSphereCentre + (oc - lodSphereCentre) * ((r - lodSphereRadius) / d);
					lodSphereRadius = r;
				}
			}
		}
		centre = lodSphereCentre;
		radius = lodSphereRadius;
	}

	uint32 RenderingComponent::GetLODByDistance(const f32 Distance)
	{
		if (Distance != LastLodDistance || autoLodSeen != g_autoLodChanges)
		{
			LastLodDistance = Distance;
			autoLodSeen = g_autoLodChanges;
			for (size_t i = 0; i < LODDistances.size(); i++)
			{
				if (Distance < LODDistances[i] * LODDistances[i] * g_lodScale * g_lodScale)
				{
					// (automatic levels not in use: the model itself in their place)
					if (autoLevels != 0 && !g_autoLodInUse && i >= 1 && i <= autoLevels) return 0;
					return i;
				}
			}
			return LODDistances.size();
		}
		else return LodInUse;
	}

	void RenderingComponent::Register(SceneGraph* Scene)
	{
		if (!Registered)
		{
			// Add Self to Components vector
			Components.push_back(this);

			// Add Meshes to Rendering Meshes - and say so, mesh by mesh: whoever
			// keeps a list of what the scene draws puts them into it (it was
			// told only that something had changed, and made its list again)
			RenderState::Touch();
			for (std::vector<RenderingMesh*>::iterator k = Meshes[LodInUse].begin(); k != Meshes[LodInUse].end(); k++)
			{
				Scene->GetRenderingMeshes().push_back((*k));
				RenderState::Touch();
			}

			Registered = true;
			this->Scene = Scene;
			Scene->GetRenderingComponents().push_back(this);
		}
	}
	void RenderingComponent::UpdateLOD(const uint32 lod, const bool instant)
	{
		// Check if LOD Level is Different
		if (LodInUse != lod && lod < GetLODSize())
		{
			// (one change at a time: a level still going goes now)
			if (lodFadeFrom >= 0) FinishLODFade();
			std::vector<RenderingMesh*> &listed = Scene->GetRenderingMeshes();
			const std::vector<RenderingMesh*> &was = Meshes[LodInUse];
			const std::vector<RenderingMesh*> &now = Meshes[lod];
			// Crossfading: the new level's meshes are listed beside the old one's, which stay until it
			// has dissolved into them (FinishLODFade). A level's pop, as the camera came closer, was
			// the most visible thing about a big world.
			if (!instant && g_lodFade > 0.f)
			{
				for (size_t m = 0; m < now.size(); m++) { listed.push_back(now[m]); RenderState::Touch(); now[m]->LodFade = 1e-3f; }
				for (size_t m = 0; m < was.size(); m++) was[m]->LodFade = -1.f + 1e-3f;
				lodFadeFrom = (int32)LodInUse;
				lodFadeStart = LodClock();
				LodInUse = lod;
				return;
			}
			// The scene lists the meshes of the level in use, and only those:
			// they are taken out and the new level's put in - in the places the
			// old ones had, as far as there are as many. (Every mesh of EVERY
			// level was looked for through the scene's whole list, one at a
			// time, and each one found was closed up behind: with a few hundred
			// things changing level as the camera ran, that was most of a frame.)
			size_t put = 0;
			for (size_t m = 0; m < was.size(); m++)
			{
				// (looked for from the end: what was listed last is found first,
				// and a thing that has just come into the scene is at the end)
				for (size_t k = listed.size(); k-- > 0;)
				{
					if (listed[k] != was[m]) continue;
					if (put < now.size()) { listed[k] = now[put]; RenderState::Touch(); put++; }
					else { listed.erase(listed.begin() + k); RenderState::Touch(); }
					break;
				}
			}
			for (; put < now.size(); put++) { listed.push_back(now[put]); RenderState::Touch(); }
			LodInUse = lod;
		}
	}
	void RenderingComponent::StepLODFade()
	{
		if (lodFadeFrom < 0) return;
		const f32 p = g_lodFade > 0.f ? (f32)((LodClock() - lodFadeStart) / (f64)g_lodFade) : 1.f;
		if (p >= 1.f) { FinishLODFade(); return; }
		const f32 in = std::max(p, 1e-3f), out = -1.f + std::max(p, 1e-3f);
		std::vector<RenderingMesh*> &now = Meshes[LodInUse], &was = Meshes[(uint32)lodFadeFrom];
		for (size_t m = 0; m < now.size(); m++) now[m]->LodFade = in;
		for (size_t m = 0; m < was.size(); m++) was[m]->LodFade = out;
	}
	void RenderingComponent::FinishLODFade()
	{
		if (lodFadeFrom < 0) return;
		const std::vector<RenderingMesh*> &was = Meshes[(uint32)lodFadeFrom];
		const std::vector<RenderingMesh*> &now = Meshes[LodInUse];
		if (Scene != NULL)
		{
			std::vector<RenderingMesh*> &listed = Scene->GetRenderingMeshes();
			for (size_t m = 0; m < was.size(); m++)
				for (size_t k = listed.size(); k-- > 0;)
					if (listed[k] == was[m]) { listed.erase(listed.begin() + k); RenderState::Touch(); break; }
		}
		for (size_t m = 0; m < was.size(); m++) was[m]->LodFade = 0.f;
		for (size_t m = 0; m < now.size(); m++) now[m]->LodFade = 0.f;
		lodFadeFrom = -1;
	}
	void RenderingComponent::Unregister(SceneGraph* Scene)
	{
		if (Registered)
		{
			// (always: a component with no mesh in the scene at the moment - one
			// past its last level of detail - is still in the renderers' kept
			// lists of components to watch. Said first: whoever reads the log
			// forgets the component before anything of it.)
			RenderState::Touch();
			// Remove from Components vector. This one is a process-wide list,
			// not the scene's, so it happens whether or not there is a scene
			// to unregister from - leaving a destroyed component in it is a
			// dangling pointer every later Register() walks past.
			for (std::vector<IComponent*>::iterator i = Components.begin(); i != Components.end(); i++)
			{
				if ((*i) == this)
				{
					Components.erase(i);
					break;
				}
			}

			// Everything below is the SCENE's bookkeeping, and there may be
			// no scene: GameObject::Remove passes FindScene(), which returns
			// NULL for an object that has already been detached from the
			// graph - and tearing an editor document down does exactly that
			// before its components are removed. Dereferencing it there is a
			// null read that desktop happened to survive and a browser does
			// not: it came back as "Aborted(segmentation fault)" inside
			// GameObject::Remove with no further explanation.
			//
			// Nothing is leaked by skipping it. A scene that does not have
			// this component has nothing of it to erase.
			if (Scene == NULL)
			{
				Registered = false;
				this->Scene = NULL;
				return;
			}

			// (a level that was going: its meshes are listed too, and go with the rest below)
			if (lodFadeFrom >= 0)
			{
				for (std::map<uint32, std::vector<RenderingMesh*> >::iterator i = Meshes.begin(); i != Meshes.end(); i++)
					for (size_t m = 0; m < i->second.size(); m++) i->second[m]->LodFade = 0.f;
				lodFadeFrom = -1;
			}
			// Remove from Meshes vector
			for (std::map<uint32, std::vector<RenderingMesh*> >::iterator i = Meshes.begin(); i != Meshes.end(); i++)
				for (std::vector<RenderingMesh*>::iterator i1 = (*i).second.begin(); i1 != (*i).second.end(); i1++)
				{
					for (std::vector<RenderingMesh*>::iterator k = Scene->GetRenderingMeshes().begin(); k != Scene->GetRenderingMeshes().end(); k++)
					{
						if ((*k) == (*i1))
						{
							Scene->GetRenderingMeshes().erase(k);
							RenderState::Touch();
							break;
						}
					}
				}

			// Remove Rendering Component From vector
			for (std::vector<RenderingComponent*>::iterator i = Scene->GetRenderingComponents().begin(); i != Scene->GetRenderingComponents().end();)
			{
				if ((*i) == this)
				{
					i = Scene->GetRenderingComponents().erase(i);
				}
				else i++;
			}

			Registered = false;
			this->Scene = NULL;
		}
	}

	std::vector<IComponent*> &RenderingComponent::GetComponents()
	{
		return Components;
	}

	std::vector<RenderingComponent*> &RenderingComponent::GetRenderingComponents(SceneGraph* Scene)
	{
		return Scene->GetRenderingComponents();
	}

	std::vector<RenderingMesh*> &RenderingComponent::GetRenderingMeshes(SceneGraph* scene)
	{
		return scene->GetRenderingMeshes();
	}

	std::vector<RenderingMesh*> &RenderingComponent::GetRenderingMeshesSorted(SceneGraph* scene)
	{
		return scene->GetRenderingMeshesSorted().size()>0 ? scene->GetRenderingMeshesSorted() : scene->GetRenderingMeshes();
	}

	ModelGeometry* RenderingComponent::OwnGeometry(RenderingMesh* m)
	{
		if (!m || !m->Geometry) return NULL;
		for (size_t k = 0; k < ownGeometries.size(); k++) if (ownGeometries[k].get() == m->Geometry) return ownGeometries[k].get();
		ModelGeometry* g = dynamic_cast<ModelGeometry*>(m->Geometry);
		std::unique_ptr<ModelGeometry> copy(new ModelGeometry());
		if (!g)
		{
			// (a primitive's: the same attributes under the same names, but for vertex colours,
			// which a model's geometry has no place for)
			PrimitiveGeometry* pg = dynamic_cast<PrimitiveGeometry*>(m->Geometry);
			if (!pg || !pg->tColor.empty() || pg->tVertex.empty()) return NULL;
			copy->tVertex = pg->tVertex; copy->tNormal = pg->tNormal; copy->tTexcoord = pg->tTexcoord;
			copy->tTangent = pg->tTangent; copy->tBitangent = pg->tBitangent;
			copy->index = pg->index;
			copy->CreateBuffers();
			copy->SendBuffers();
			ModelGeometry* own = copy.get();
			ownOriginals.push_back(std::make_pair(m, m->Geometry));
			m->Geometry = own;
			ownGeometries.push_back(std::move(copy));
			ownBuffersRevision++;
			RenderState::Touch();
			return own;
		}
		copy->tVertex = g->tVertex; copy->tNormal = g->tNormal; copy->tTexcoord = g->tTexcoord;
		copy->tTangent = g->tTangent; copy->tBitangent = g->tBitangent;
		copy->tBonesID = g->tBonesID; copy->tBonesWeight = g->tBonesWeight;
		copy->MapBoneIDs = g->MapBoneIDs; copy->BoneOffsetMatrix = g->BoneOffsetMatrix;
		copy->morphTargets = g->morphTargets; copy->morphBaseVertex = g->morphBaseVertex; copy->morphBaseNormal = g->morphBaseNormal;
		copy->index = g->index; copy->materialProperties = g->materialProperties;
		copy->CreateBuffers();
		copy->SendBuffers();
		if (getenv("PYROS_DENT_TRACE")) fprintf(stderr, "[dent] %s: own copy of geometry %p -> %p\n", GetOwner() ? GetOwner()->GetName().c_str() : "?", (void*)g, (void*)copy.get());
		ModelGeometry* own = copy.get();
		ownOriginals.push_back(std::make_pair(m, m->Geometry));
		m->Geometry = own;
		ownGeometries.push_back(std::move(copy));
		ownBuffersRevision++;              // (cached bindings were of the shared buffers)
		RenderState::Touch();              // (the kept draw list batched it with the others)
		return own;
	}

	void RenderingComponent::RestoreOwnGeometry()
	{
		// (the last generation goes now: by the next Stop its frames are long done)
		retiredGeometries.clear();
		if (ownOriginals.empty() && ownGeometries.empty() && morphWeights.empty()) return;
		for (size_t k = 0; k < ownOriginals.size(); k++)
			if (ownOriginals[k].first) ownOriginals[k].first->Geometry = ownOriginals[k].second;
		ownOriginals.clear();
		// (kept a generation, not freed: a Stop clicked in the editor runs while a frame that
		// draws them is being recorded)
		for (size_t k = 0; k < ownGeometries.size(); k++) retiredGeometries.push_back(std::move(ownGeometries[k]));
		ownGeometries.clear();
		morphWeights.clear();
		if (renderable)
		{
			minBounds = renderable->GetBoundingMinValue(); maxBounds = renderable->GetBoundingMaxValue();
			BoundingSphereRadius = renderable->GetBoundingSphereRadius();
			BoundingSphereCenter = renderable->GetBoundingSphereCenter();
			if (Owner) Owner->RefreshComponentBounds();
		}
		ownBuffersRevision++;
		RenderState::Touch();
	}

	std::vector<std::string> RenderingComponent::GetMorphTargetNames()
	{
		std::vector<std::string> names;
		for (RenderingMesh* m : GetMeshes(0))
		{
			ModelGeometry* g = m ? dynamic_cast<ModelGeometry*>(m->Geometry) : NULL;
			if (!g) continue;
			for (const MorphTarget &t : g->morphTargets)
				if (std::find(names.begin(), names.end(), t.name) == names.end()) names.push_back(t.name);
		}
		return names;
	}

	f32 RenderingComponent::GetMorphWeight(const std::string &name) const
	{
		std::map<std::string, f32>::const_iterator it = morphWeights.find(name);
		return it == morphWeights.end() ? 0.f : it->second;
	}

	void RenderingComponent::SetMorphWeight(const std::string &name, const f32 weight)
	{
		if (GetMorphWeight(name) == weight && morphWeights.count(name)) return;
		morphWeights[name] = weight;
		for (RenderingMesh* m : GetMeshes(0))
		{
			ModelGeometry* g = m ? dynamic_cast<ModelGeometry*>(m->Geometry) : NULL;
			if (!g || g->morphTargets.empty()) continue;
			bool has = false;
			for (const MorphTarget &t : g->morphTargets) if (t.name == name) { has = true; break; }
			if (has) ApplyMorphs(m);
		}
	}

	void RenderingComponent::ApplyMorphs(RenderingMesh* m)
	{
		ModelGeometry* g = OwnGeometry(m);
		if (!g) return;
		if (g->morphBaseVertex.size() != g->tVertex.size()) { g->morphBaseVertex = g->tVertex; g->morphBaseNormal = g->tNormal; }
		const size_t n = g->tVertex.size();
		g->tVertex = g->morphBaseVertex;
		std::vector<Vec3> nrm = g->morphBaseNormal;
		bool normals = nrm.size() == n;
		for (const MorphTarget &t : g->morphTargets)
		{
			const f32 w = GetMorphWeight(t.name);
			if (w == 0.f || t.dPos.size() != n) continue;
			for (size_t v = 0; v < n; v++) g->tVertex[v] = g->tVertex[v] + t.dPos[v] * w;
			if (normals && t.dNrm.size() == n) for (size_t v = 0; v < n; v++) nrm[v] = nrm[v] + t.dNrm[v] * w;
		}
		if (normals) { for (size_t v = 0; v < n; v++) { const f32 l = nrm[v].magnitude(); if (l > 1e-8f) nrm[v] = nrm[v] / l; } g->tNormal = nrm; }
		g->RecalculateBounding();
		g->ResendVertices();
	}

	uint32 RenderingComponent::Dent(const Vec3 &worldPoint, const f32 radius, const Vec3 &worldPush)
	{
		if (!GetOwner() || radius <= 0.f) return 0;
		const Matrix world = GetOwner()->GetWorldTransformation();
		const Matrix inv = world.Inverse();
		const Vec3 c = inv * worldPoint;
		// (the push in the object's own space: through the inverse without its translation)
		const Vec3 push = inv * (worldPoint + worldPush) - c;
		// (the radius in its own units: an object scaled 0.01 has a centimetre model)
		const Vec3 r1 = inv * (worldPoint + Vec3(radius, 0.f, 0.f)) - c;
		const f32 r = std::max(1e-5f, r1.magnitude());
		uint32 moved = 0;
		std::vector<RenderingMesh*> &meshes = GetMeshes(0);
		for (RenderingMesh* m : meshes)
		{
			ModelGeometry* g = m ? dynamic_cast<ModelGeometry*>(m->Geometry) : NULL;
			if (!g || !g->tBonesID.empty() || g->tVertex.empty()) continue;
			// (nothing of it touched: left as it is, shared)
			{
				bool touched = false;
				for (size_t v = 0; v < g->tVertex.size() && !touched; v++) touched = g->tVertex[v].distance(c) < r;
				if (!touched) continue;
			}
			// (its own copy, the first time: the model file's geometry is every user's)
			g = OwnGeometry(m);
			std::vector<uint8> touched(g->tVertex.size(), 0);
			bool any = false;
			for (size_t v = 0; v < g->tVertex.size(); v++)
			{
				const f32 d = g->tVertex[v].distance(c);
				if (d >= r) continue;
				f32 w = 1.f - d / r; w = w * w * (3.f - 2.f * w);
				g->tVertex[v] = g->tVertex[v] + push * w;
				// (and the shape morph weights are applied over, or the next weight set undid the dent)
				if (g->morphBaseVertex.size() == g->tVertex.size()) g->morphBaseVertex[v] = g->morphBaseVertex[v] + push * w;
				touched[v] = 1; any = true; moved++;
			}
			if (!any) continue;
			// the normals of what moved, from the triangles that hold it (area-weighted)
			if (g->tNormal.size() == g->tVertex.size())
			{
				for (size_t v = 0; v < touched.size(); v++) if (touched[v]) g->tNormal[v] = Vec3(0.f, 0.f, 0.f);
				const std::vector<__INDEX_C_TYPE__> &ix = g->index;
				for (size_t t = 0; t + 2 < ix.size(); t += 3)
				{
					const uint32 a = ix[t], b = ix[t + 1], cc = ix[t + 2];
					if (!(touched[a] || touched[b] || touched[cc])) continue;
					const Vec3 fn = (g->tVertex[b] - g->tVertex[a]).cross(g->tVertex[cc] - g->tVertex[a]);
					if (touched[a]) g->tNormal[a] = g->tNormal[a] + fn;
					if (touched[b]) g->tNormal[b] = g->tNormal[b] + fn;
					if (touched[cc]) g->tNormal[cc] = g->tNormal[cc] + fn;
				}
				for (size_t v = 0; v < touched.size(); v++)
					if (touched[v]) { const f32 l = g->tNormal[v].magnitude(); g->tNormal[v] = l > 1e-12f ? g->tNormal[v] / l : Vec3(0.f, 1.f, 0.f); }
				// (the base's normals take the dent's: exact with no weight on, close with one)
				if (g->morphBaseNormal.size() == g->tNormal.size())
					for (size_t v = 0; v < touched.size(); v++) if (touched[v]) g->morphBaseNormal[v] = g->tNormal[v];
			}
			g->RecalculateBounding();
			g->ResendVertices();
		}
		return moved;
	}

	std::vector<RenderingMesh*> &RenderingComponent::GetMeshes(const uint32 LODLevel)
	{
		// Never index past the levels that exist. With no meshes at all (a 2D
		// character with bones and no sprites yet), the old fallback indexed
		// Meshes[GetLODSize() - 1] = Meshes[UINT_MAX], which INSERTED a level;
		// every later Meshes[l] inserted another, so any loop bounded by
		// GetLODSize() - UploadSkinning's - never ended. An empty component
		// gets one empty level 0 instead, and the count stops growing.
		if (Meshes.empty()) return Meshes[0];
		std::map<uint32, std::vector<RenderingMesh*> >::iterator it = Meshes.find(LODLevel);
		if (it != Meshes.end()) return it->second;
		return Meshes.rbegin()->second;
	}

	void RenderingComponent::SetCullingGeometry(const uint32 Geometry)
	{
		// Set Culling Geometry to all  Meshes
		CullingGeometry = Geometry;
		for (std::map<uint32, std::vector<RenderingMesh*> >::iterator i = Meshes.begin(); i != Meshes.end(); i++)
		{
			for (std::vector<RenderingMesh*>::iterator k = (*i).second.begin(); k != (*i).second.end(); k++)
				(*k)->CullingGeometry = Geometry;
		}
	}

	void RenderingComponent::EnableCastShadows()
	{
		const bool was = isCastingShadows;
		isCastingShadows = true;
		if (!was) SayDrawnChanged();
	}
	void RenderingComponent::DisableCastShadows()
	{
		const bool was = isCastingShadows;
		isCastingShadows = false;
		if (was) SayDrawnChanged();
	}
	// Switched on or off, casting or not, tested for culling or not: a few
	// bits of each of its meshes in a renderer's kept list, which are read
	// again where an object that has moved is (the moved log). One that is in
	// no scene yet is in no list - a game sets these on everything it makes,
	// before it is there to be drawn, and each one had every list made again.
	void RenderingComponent::SayDrawnChanged()
	{
		if (!Registered) return;
		RenderState::Touch();
	}
	// Levels given to one already in a scene: said as the component coming
	// (whoever keeps the components that have levels takes it up).
	void RenderingComponent::SayLevelsChanged()
	{
		if (!Registered) return;
		RenderState::Touch();
	}
	bool RenderingComponent::IsCastingShadows()
	{
		return isCastingShadows;
	}
	RenderingComponent::~RenderingComponent()
	{
		delete deformPalette; deformPalette = NULL;     // (its meshes, posed by it, go with it below)
		if (autoLodWaiting) g_autoLodWaiting.erase(std::remove(g_autoLodWaiting.begin(), g_autoLodWaiting.end(), this), g_autoLodWaiting.end());
		if (autoImpostorWaiting) g_impostorWaiting.erase(std::remove(g_impostorWaiting.begin(), g_impostorWaiting.end(), this), g_impostorWaiting.end());
		if (animatedSlot >= 0) SetActiveSkeletonAnimation(NULL);
		for (std::map<uint32, std::vector<RenderingMesh*> >::iterator i = Meshes.begin(); i != Meshes.end(); i++)
		{
			for (std::vector<RenderingMesh*>::iterator k = (*i).second.begin(); k != (*i).second.end(); k++)
				// Delete Mesh
				delete (*k);
		}
		// Clear Meshes List
		Meshes.clear();
		ownOriginals.clear();              // (the meshes those were of are gone)
		for (size_t i = 0; i < shadowMeshes.size(); i++) delete shadowMeshes[i];
		shadowMeshes.clear();
	}
};

namespace p3d {

	void RenderingComponent::StartAutoPlayOn(const std::vector<GameObject*> &all)
	{
		for (size_t i = 0; i < all.size(); i++)
		{
			if (!all[i]) continue;
			const std::vector<std::shared_ptr<IComponent> > &comps = all[i]->GetComponents();
			for (size_t c = 0; c < comps.size(); c++)
			{
				// A state machine starts with the game too, not while the scene
				// is being authored (it would drive the rig being posed).
				if (comps[c] && comps[c]->GetComponentType() == ComponentType::Animator)
					static_cast<AnimatorComponent*>(comps[c].get())->SetRunning(true);
				// (cloth too: in the editor the mesh stays as made)
				if (comps[c] && comps[c]->GetComponentType() == ComponentType::Cloth)
					static_cast<ClothComponent*>(comps[c].get())->SetRunning(true);
				if (comps[c] && comps[c]->GetComponentType() == ComponentType::NavAgent)
					static_cast<NavAgentComponent*>(comps[c].get())->SetRunning(true);
				if (comps[c] && comps[c]->GetComponentType() == ComponentType::Tween)
					static_cast<TweenComponent*>(comps[c].get())->SetRunning(true);
				if (comps[c] && comps[c]->GetComponentType() == ComponentType::CharacterController)
					static_cast<CharacterController*>(comps[c].get())->SetRunning(true);
				if (!comps[c] || comps[c]->GetComponentType() != ComponentType::RenderingComponent) continue;
				RenderingComponent* rc = static_cast<RenderingComponent*>(comps[c].get());
				if (rc->autoPlayClip.empty()) continue;
				SkeletonAnimationInstance* inst =
					static_cast<SkeletonAnimationInstance*>(rc->GetActiveSkeletonAnimation());
				if (!inst || !inst->GetOwner()) continue;
				const std::vector<Animation> clips = inst->GetOwner()->GetAnimations();
				for (size_t k = 0; k < clips.size(); k++)
					if (clips[k].AnimationName == rc->autoPlayClip)
					{
						// -1 is the loop-forever sentinel; 0 would read as
						// "no repetitions left" and stop on the final pose.
						inst->Play((uint32)k, 0.f, rc->autoPlayLoop ? -1.f : 1.f);
						break;
					}
			}
		}
	}

	void RenderingComponent::StartAutoPlayInScene(SceneGraph* scene)
	{
		if (scene == NULL) return;
		std::vector<GameObject*> all;
		scene->CollectGameObjectsRecursive(all);
		StartAutoPlayOn(all);
	}

	void RenderingComponent::StartAutoPlayIn(GameObject* root)
	{
		if (root == NULL) return;
		std::vector<GameObject*> all(1, root);
		for (size_t i = 0; i < all.size(); i++)
		{
			const std::vector<std::shared_ptr<GameObject> > &kids = all[i]->GetChildren();
			for (size_t k = 0; k < kids.size(); k++) all.push_back(kids[k].get());
		}
		StartAutoPlayOn(all);
	}

	void RenderingComponent::SetSkeleton(const std::vector<Bone> &bones)
	{
		skeleton.clear();
		for (size_t i = 0; i < bones.size(); i++)
			skeleton[MakeStringID(bones[i].name)] = bones[i];
		hasBones = !skeleton.empty();
	}

	void RenderingComponent::SetSpriteRig2D(const std::vector<SpritePart2D> &parts,
		const std::function<std::string(const std::string&)> &resolve)
	{
		spriteParts2D = parts;
		spriteResolve2D = resolve;
		spritePartShownTexture.clear();
		spritePartShownColor.clear();
		for (size_t i = 0; i < parts.size(); i++)
		{
			spritePartShownTexture.push_back(parts[i].texture);
			spritePartShownColor.push_back(Vec4(1.f, 1.f, 1.f, 1.f));
		}

		// The skeleton in id order, for parts that bend across two bones.
		std::vector<Bone> bones(skeleton.size());
		for (std::map<StringID, Bone>::const_iterator b = skeleton.begin(); b != skeleton.end(); ++b)
			if (b->second.self >= 0 && (size_t)b->second.self < bones.size()) bones[b->second.self] = b->second;
		SpriteRig2DBuild built = BuildSpriteRig2D(parts, resolve, bones.empty() ? NULL : &bones);
		if (!built.renderable) return;
		spritePartHalfExtents = built.halfExtents;

		AdoptGeneratedRenderable(built.renderable, built.materials);

		RefreshSpriteParts2D();
	}

	void RenderingComponent::AdoptGeneratedRenderable(
		const std::shared_ptr<Renderable> &built,
		const std::vector<std::shared_ptr<IMaterial> > &materials)
	{
		if (!built) return;

		// Off the scene's render list FIRST. The list holds raw RenderingMesh*
		// and nothing else removes them, so deleting the meshes while still
		// registered leaves the renderer walking freed pointers every frame -
		// and the re-Register below would push `this` into the component lists
		// a second time. Re-authoring a character in the editor, and repainting
		// a tilemap chunk into or out of existence, are the two cases that do
		// this.
		const bool wasRegistered = Registered;
		SceneGraph* wasIn = Scene;
		if (wasRegistered && wasIn) Unregister(wasIn);

		// Out with the old meshes. Materials are shared_ptr and go with them;
		// the geometries belong to the renderable, which is replaced below.
		for (std::map<uint32, std::vector<RenderingMesh*> >::iterator i = Meshes.begin(); i != Meshes.end(); i++)
			for (std::vector<RenderingMesh*>::iterator k = (*i).second.begin(); k != (*i).second.end(); k++)
				delete (*k);
		Meshes.clear();

		renderable = built;
		isHeightfield = dynamic_cast<Heightfield*>(this->renderable.get()) != NULL;

		for (uint32 i = 0; i < renderable->Geometries.size(); i++)
		{
			RenderingMesh* m = new RenderingMesh();
			m->Geometry = renderable->Geometries[i];
			m->Material = (i < materials.size()) ? materials[i] : std::shared_ptr<IMaterial>();
			m->renderingComponent = this;
			// A skinned piece (a 2D part that bends across two bones) needs
			// its bone map, as the constructor copies it for a model.
			if (m->Geometry && m->Geometry->materialProperties.haveBones)
			{
				m->MapBoneIDs = m->Geometry->MapBoneIDs;
				m->BoneOffsetMatrix = m->Geometry->BoneOffsetMatrix;
			}
			// Carry the component's choice onto the new meshes. RenderingMesh
			// constructs with Sphere, so without this a geometry swap silently
			// reverts a component that had been set to Box - and the caller
			// cannot fix it by setting it first, because these meshes do not
			// exist yet at that point.
			m->CullingGeometry = CullingGeometry;
			Meshes[0].push_back(m);
		}

		BoundingSphereRadius = renderable->GetBoundingSphereRadius();
		BoundingSphereCenter = renderable->GetBoundingSphereCenter();
		maxBounds = renderable->GetBoundingMaxValue();
		minBounds = renderable->GetBoundingMinValue();

		// The owner aggregated our bounds when we were ADDED, from whatever
		// geometry we were constructed with - a placeholder, for anything
		// generated. CullingBoxTest tests the owner's box, so without this a
		// tilemap keeps the 2x2 box of the Plane it was built over and is
		// culled the moment the origin leaves the view.
		if (Owner) Owner->RefreshComponentBounds();

		// Back on, with the new meshes, if it was on before. Without this a
		// re-authored character draws nothing until the scene is reloaded.
		if (wasRegistered && wasIn) Register(wasIn);
	}

	// Each part follows its bone by way of its own mesh's Pivot, which the
	// renderer composes with the owner's world matrix
	// (ModelMatrix = ownerWorld * rmesh->Pivot). No child objects and no
	// transform writes: the character is one object whose pieces are drawn in
	// different places.
	void RenderingComponent::RefreshSpriteParts2D()
	{
		if (spriteParts2D.empty()) return;
		SkeletonAnimationInstance* inst =
			static_cast<SkeletonAnimationInstance*>(activeSkeletonAnimation);
		if (!inst) return;

		const std::vector<Bone> &bones = inst->GetSkeletonBones();
		std::vector<RenderingMesh*> &ms = GetMeshes(0);

		for (size_t i = 0; i < spriteParts2D.size() && i < ms.size(); i++)
		{
			const SpritePart2D &part = spriteParts2D[i];

			// A clip's property tracks for this part, else its own rest values.
			SkeletonAnimationInstance::TrackValue tv;
			const bool tracks = inst->HasTrackValues();
			f32 z = part.z;
			if (tracks && inst->GetTrackValue(part.name, "z", tv) && tv.hasValue) z = tv.value.x;
			bool visible = true;
			if (tracks && inst->GetTrackValue(part.name, "visible", tv) && tv.hasValue) visible = tv.value.x > 0.5f;
			ms[i]->Active = visible;
			Vec4 color(1.f, 1.f, 1.f, 1.f);
			if (tracks && inst->GetTrackValue(part.name, "color", tv) && tv.hasValue) color = tv.value;
			std::string texture = part.texture;
			if (tracks && inst->GetTrackValue(part.name, "sprite", tv) && tv.hasText) texture = tv.text;
			GenericShaderMaterial* gm = (i < spritePartShownColor.size() && ms[i]->Material)
				? dynamic_cast<GenericShaderMaterial*>(ms[i]->Material.get()) : NULL;
			if (gm)
			{
				const Vec4 &was = spritePartShownColor[i];
				if (was.x != color.x || was.y != color.y || was.z != color.z || was.w != color.w)
				{
					gm->SetColor(color);
					spritePartShownColor[i] = color;
				}
				if (texture != spritePartShownTexture[i])
				{
					// Shared: a swap cycle (mouth shapes, a hand opening) reuses
					// the same few textures every time round.
					const std::string path = spriteResolve2D ? spriteResolve2D(texture) : texture;
					std::shared_ptr<Texture> t = texture.empty() ? std::shared_ptr<Texture>()
						: Texture::LoadShared(path, TextureType::Texture, true, true);
					gm->SetColorMap(t ? t : UIImage::WhiteTexture());
					spritePartShownTexture[i] = texture;
				}
			}

			// A bent part is skinned: its grid is already in rest space and the
			// bones move it, so its Pivot only carries an animated draw order.
			if (!part.bendBone.empty() && !ms[i]->MapBoneIDs.empty())
			{
				Matrix zOnly;
				zOnly.Translate(Vec3(0.f, 0.f, z - part.z));
				ms[i]->Pivot = zOnly;
				continue;
			}

			Matrix m;
			if (!part.bone.empty())
			{
				int32 id = -1;
				for (size_t b = 0; b < bones.size(); b++)
					if (bones[b].name == part.bone) { id = bones[b].self; break; }
				if (id >= 0) m = inst->GetBoneGlobalTransform(id);
			}

			// Offset then scale, in the bone's frame: the offset places the
			// artwork relative to the joint it turns about, and the scale must
			// not move it.
			Matrix off;
			off.Translate(Vec3(part.offset.x, part.offset.y, z));
			Matrix sc;
			sc.Scale(Vec3(part.scale.x, part.scale.y, 1.f));

			// The artwork's own pivot goes innermost, so it moves the quad
			// under everything else - that is what makes a limb turn about its
			// joint instead of about the middle of its texture.
			Matrix pv;
			if (i < spritePartHalfExtents.size())
			{
				const Vec2 &he = spritePartHalfExtents[i];
				const f32 lx = -he.x + part.pivot.x * (he.x * 2.f);
				const f32 ly = -he.y + part.pivot.y * (he.y * 2.f);
				pv.Translate(Vec3(-lx, -ly, 0.f));
			}

			ms[i]->Pivot = m * off * sc * pv;
		}
	}

	bool RenderingComponent::GetSpriteParts2DBounds(Vec2 &outMin, Vec2 &outMax) const
	{
		if (spriteParts2D.empty()) return false;

		// Read straight off the meshes: their Pivot is where each quad ends up
		// (RefreshSpriteParts2D wrote it), so this measures what is on screen
		// rather than re-deriving the placement and risking a second opinion.
		const std::vector<RenderingMesh*> &ms =
			const_cast<RenderingComponent*>(this)->GetMeshes(0);

		bool any = false;
		for (size_t i = 0; i < ms.size() && i < spritePartHalfExtents.size(); i++)
		{
			if (!ms[i]) continue;
			// A bent part is a skinned grid in rest space with an identity
			// Pivot, so its corners mean nothing here - its geometry's own box
			// (the rest pose, which is what framing is for) does.
			if (!spriteParts2D[i].bendBone.empty() && !ms[i]->MapBoneIDs.empty() && ms[i]->Geometry)
			{
				const Vec3 mn = ms[i]->Geometry->GetBoundingMinValue(), mx = ms[i]->Geometry->GetBoundingMaxValue();
				if (!any) { outMin = Vec2(mn.x, mn.y); outMax = Vec2(mx.x, mx.y); any = true; }
				else
				{
					outMin.x = std::min(outMin.x, mn.x); outMin.y = std::min(outMin.y, mn.y);
					outMax.x = std::max(outMax.x, mx.x); outMax.y = std::max(outMax.y, mx.y);
				}
				continue;
			}
			const Vec2 &he = spritePartHalfExtents[i];
			const Vec2 &sc = spriteParts2D[i].scale;
			// The quad's four corners, each through the part's placement. All
			// four, not just two: a bone's rotation turns the quad, so the
			// axis-aligned box of the corners is not the box of two of them.
			const f32 hx = he.x * sc.x, hy = he.y * sc.y;
			const Vec3 corners[4] = {
				Vec3(-hx, -hy, 0.f), Vec3(hx, -hy, 0.f),
				Vec3(hx,  hy, 0.f),  Vec3(-hx, hy, 0.f)
			};
			for (int c = 0; c < 4; c++)
			{
				const Vec3 p = ms[i]->Pivot * corners[c];
				if (!any) { outMin = outMax = Vec2(p.x, p.y); any = true; continue; }
				if (p.x < outMin.x) outMin.x = p.x;
				if (p.y < outMin.y) outMin.y = p.y;
				if (p.x > outMax.x) outMax.x = p.x;
				if (p.y > outMax.y) outMax.y = p.y;
			}
		}
		return any;
	}

	std::atomic<uint32> RenderingComponent::SeenEpoch(0);

	std::atomic<uint64_t> RenderState::Structure(1);
	std::atomic<uint64_t> RenderState::Moved(1);

	namespace {
		std::vector<RenderingComponent*> &Animated() { static std::vector<RenderingComponent*> v; return v; }
		bool g_parallelAnimation = true;
	}
	void RenderingComponent::SetParallelAnimation(const bool on) { g_parallelAnimation = on; }
	bool RenderingComponent::GetParallelAnimation() { return g_parallelAnimation; }
	void RenderingComponent::SetActiveSkeletonAnimation(void* instance)
	{
		activeSkeletonAnimation = instance;
		std::vector<RenderingComponent*> &all = Animated();
		if (instance != NULL && animatedSlot < 0) { animatedSlot = (int32)all.size(); all.push_back(this); }
		else if (instance == NULL && animatedSlot >= 0)
		{
			all[animatedSlot] = all.back(); all[animatedSlot]->animatedSlot = animatedSlot;
			all.pop_back(); animatedSlot = -1;
			animatedReached = animatedAhead = false;
		}
		WakeOwner();
	}
	void RenderingComponent::AnimateAhead(SceneGraph* scene, const f64 time)
	{
		std::vector<RenderingComponent*> &all = Animated();
		std::vector<RenderingComponent*> now;
		for (size_t i = 0; i < all.size(); i++)
		{
			RenderingComponent* c = all[i];
			if (!c->Registered || c->Scene != scene) continue;
			// (posed ahead of the last walk and never come to: no longer walked)
			const bool reached = c->animatedReached && !c->animatedAhead;
			c->animatedReached = false; c->animatedAhead = false;
			if (!reached || !g_parallelAnimation) continue;
			SkeletonAnimationInstance* si = static_cast<SkeletonAnimationInstance*>(c->activeSkeletonAnimation);
			if (si->GetOwner() == NULL || si->HasPoseModifiers()) continue;
			if (!(c->animateWhenUnseen || c->WasSeenRecently())) continue;
			now.push_back(c);
		}
		if (now.size() < 2) return;       // (one alone is as well posed by the walk)
		PYROS_PROFILE_SCOPE("Scene.AnimateAhead");
		const f32 at = (f32)time;
		JobSystem::Instance().ParallelFor((uint32)now.size(), 1, [&now, at](uint32 begin, uint32 end) {
			for (uint32 i = begin; i < end; i++)
			{
				SkeletonAnimationInstance* si = static_cast<SkeletonAnimationInstance*>(now[i]->activeSkeletonAnimation);
				si->GetOwner()->UpdateInstance(si, at);
			}
		});
		for (size_t i = 0; i < now.size(); i++) now[i]->animatedAhead = true;
	}

	void RenderingComponent::Update(const f64 time)
	{

		// Skeleton animation. Nothing outside the editor's own animation
		// preview ever called SkeletonAnimation::Update(), so a clip playing
		// in a running game never advanced a frame - the same gap texture
		// animation had. Safe to run with nothing playing: Update() leaves
		// the pose alone when the playing list is empty, which is what lets
		// the editor's posing and the IK solver hold.
		if (activeSkeletonAnimation != NULL)
		{
			animatedReached = true;
			// (posed already, ahead of this walk: AnimateAhead)
			if (animatedAhead) animatedAhead = false;
			else
			{
				SkeletonAnimationInstance* si =
					static_cast<SkeletonAnimationInstance*>(activeSkeletonAnimation);
				if (si->GetOwner() && (animateWhenUnseen || WasSeenRecently())) si->GetOwner()->UpdateInstance(si, (f32)time);
			}
			// Back on the main thread: events to scripts, root motion to the
			// owner. The update itself may have run on a worker (AnimateAhead).
			static_cast<SkeletonAnimationInstance*>(activeSkeletonAnimation)->DeliverPending();
		}

		// After the pose for this frame, not before it: placing the parts
		// first drew every 2D character one frame behind its own skeleton.
		RefreshSpriteParts2D();

		if (activeTextureAnimation == NULL) return;

		TextureAnimationInstance* inst = static_cast<TextureAnimationInstance*>(activeTextureAnimation);
		TextureAnimation* owner = inst->GetOwner();
		if (owner == NULL || owner->GetNumberFrames() == 0) return;

		// Absolute time, not a delta: Update() derives the frame from
		// (timer - timeStart), so feeding it the same value twice in one
		// frame lands on the same frame rather than double-advancing.
		owner->Update((f32)time);

		const int32 frame = (int32)inst->GetFrame();
		if (frame == lastAppliedTextureFrame) return;
		lastAppliedTextureFrame = frame;

		const std::shared_ptr<Texture> tex = inst->GetTextureShared();
		if (!tex) return;
		// Every LOD, not just LOD 0: a sprite has one, but a model that
		// carries an animated texture would otherwise stop animating the
		// moment it switched LOD.
		for (std::map<uint32, std::vector<RenderingMesh*> >::iterator lod = Meshes.begin(); lod != Meshes.end(); ++lod)
		{
			std::vector<RenderingMesh*> &list = lod->second;
			for (size_t i = 0; i < list.size(); i++)
			{
				if (!list[i] || !list[i]->Material) continue;
				GenericShaderMaterial* gm = dynamic_cast<GenericShaderMaterial*>(list[i]->Material.get());
				if (gm) gm->SetColorMap(tex);
			}
		}
	}

};
