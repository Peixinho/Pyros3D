//============================================================================
// Name        : Model.cpp
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : Model Geometry
//============================================================================

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <unordered_map>
#include <filesystem>
#include <algorithm>
#include <map>
#include <mutex>
#include <thread>
#include <deque>
#include <condition_variable>
#include <Pyros3D/Assets/Renderable/Models/Model.h>
#include <Pyros3D/Utils/Profiler/FrameProfiler.h>
#include <chrono>
#include <Pyros3D/Utils/Streaming/LoadStats.h>
#include <Pyros3D/Utils/Streaming/AssetBundle.h>

namespace p3d {

	void ModelGeometry::CreateBuffers()
	{
		// Calculate SubMesh Bounding Box
		CalculateBounding();

		AttributeBuffer* Vertex = new AttributeBuffer(Buffer::Type::Attribute, Buffer::Draw::Static);
		if (tVertex.size() > 0) Vertex->AddAttribute("aPosition", Buffer::Attribute::Type::Vec3, &tVertex[0], tVertex.size());
		if (tNormal.size() > 0) Vertex->AddAttribute("aNormal", Buffer::Attribute::Type::Vec3, &tNormal[0], tNormal.size());
		if (tTexcoord.size() > 0) Vertex->AddAttribute("aTexcoord", Buffer::Attribute::Type::Vec2, &tTexcoord[0], tTexcoord.size());
		if (tTangent.size() > 0) Vertex->AddAttribute("aTangent", Buffer::Attribute::Type::Vec3, &tTangent[0], tTangent.size());
		if (tBitangent.size() > 0) Vertex->AddAttribute("aBitangent", Buffer::Attribute::Type::Vec3, &tBitangent[0], tBitangent.size());
		if (tBonesID.size() > 0) Vertex->AddAttribute("aBonesID", Buffer::Attribute::Type::Vec4, &tBonesID[0], tBonesID.size());
		if (tBonesWeight.size() > 0) Vertex->AddAttribute("aBonesWeight", Buffer::Attribute::Type::Vec4, &tBonesWeight[0], tBonesWeight.size());
		Vertex->sentOnce = true;
		Attributes.push_back(Vertex);
	}

	bool ModelGeometry::ResendVertices()
	{
		if (Attributes.empty()) return false;
		AttributeBuffer* ab = dynamic_cast<AttributeBuffer*>(Attributes[0]);
		if (!ab || !ab->Buffer || tVertex.empty()) return false;
		const size_t n = tVertex.size();
		uint32 stride = 0;
		std::vector<std::pair<const uchar*, uint32> > from;
		for (VertexAttribute* a : ab->Attributes)
		{
			const uchar* src = NULL; size_t have = 0;
			if (a->Name == "aPosition") { src = (const uchar*)tVertex.data(); have = tVertex.size(); }
			else if (a->Name == "aNormal") { src = (const uchar*)tNormal.data(); have = tNormal.size(); }
			else if (a->Name == "aTexcoord") { src = (const uchar*)tTexcoord.data(); have = tTexcoord.size(); }
			else if (a->Name == "aTangent") { src = (const uchar*)tTangent.data(); have = tTangent.size(); }
			else if (a->Name == "aBitangent") { src = (const uchar*)tBitangent.data(); have = tBitangent.size(); }
			else if (a->Name == "aBonesID") { src = (const uchar*)tBonesID.data(); have = tBonesID.size(); }
			else if (a->Name == "aBonesWeight") { src = (const uchar*)tBonesWeight.data(); have = tBonesWeight.size(); }
			if (!src || have != n) return false;
			from.push_back(std::make_pair(src, a->byteSize));
			stride += a->byteSize;
		}
		std::vector<uchar> packed(n * stride);
		for (size_t v = 0; v < n; v++)
		{
			uchar* o = &packed[v * stride];
			for (size_t k = 0; k < from.size(); k++) { memcpy(o, from[k].first + v * from[k].second, from[k].second); o += from[k].second; }
		}
		delete ab->Buffer;
		ab->Buffer = new GeometryBuffer(ab->bufferType, ab->bufferDraw);
		ab->Buffer->InitOwned(std::move(packed));
		buffersRevision++;
		return true;
	}

	void ModelGeometry::CalculateBounding()
	{
		// Bounding Box
		for (uint32 i = 0; i < tVertex.size(); i++)
		{
			if (i == 0) {
				minBounds = tVertex[i];
				maxBounds = tVertex[i];
			}
			else {
				if (tVertex[i].x < minBounds.x) minBounds.x = tVertex[i].x;
				if (tVertex[i].y < minBounds.y) minBounds.y = tVertex[i].y;
				if (tVertex[i].z < minBounds.z) minBounds.z = tVertex[i].z;
				if (tVertex[i].x > maxBounds.x) maxBounds.x = tVertex[i].x;
				if (tVertex[i].y > maxBounds.y) maxBounds.y = tVertex[i].y;
				if (tVertex[i].z > maxBounds.z) maxBounds.z = tVertex[i].z;
			}
		}
		// Bounding Sphere — center on the AABB, not the origin (offset meshes
		// used to get a huge radius = distance from 0 to the farthest corner).
		BoundingSphereCenter = (minBounds + maxBounds) * 0.5f;
		BoundingSphereRadius = maxBounds.distance(BoundingSphereCenter);
	}

	namespace {
		std::map<std::string, std::weak_ptr<Model> > &SharedModels() { static std::map<std::string, std::weak_ptr<Model> > m; return m; }
		std::vector<std::string> &SharedModelRequests() { static std::vector<std::string> v; return v; }
		std::mutex &SharedModelsMutex() { static std::mutex m; return m; }
	}

	std::shared_ptr<Model> Model::LoadShared(const std::string &ModelPath, bool mergeMeshes)
	{
		// (one spelling for a file, however it was written: "assets/x" and
		// "/the/game/assets/x" are the same model)
		std::error_code ec;
		std::string full = std::filesystem::absolute(std::filesystem::path(ModelPath), ec).lexically_normal().string();
		if (ec || full.empty()) full = ModelPath;
		const std::string key = full + (mergeMeshes ? "|m" : "|s");
		{
			std::lock_guard<std::mutex> lock(SharedModelsMutex());
			std::vector<std::string> &asked = SharedModelRequests();
			if (std::find(asked.begin(), asked.end(), full) == asked.end()) asked.push_back(full);
			std::map<std::string, std::weak_ptr<Model> >::iterator it = SharedModels().find(key);
			if (it != SharedModels().end())
			{
				if (std::shared_ptr<Model> hit = it->second.lock()) return hit;
				SharedModels().erase(it);
			}
		}
		std::shared_ptr<Model> made = std::make_shared<Model>(ModelPath, mergeMeshes);
		std::lock_guard<std::mutex> lock(SharedModelsMutex());
		SharedModels()[key] = made;
		return made;
	}

	void Model::ForgetShared(const std::string &ModelPath)
	{
		std::lock_guard<std::mutex> lock(SharedModelsMutex());
		std::error_code ec;
		std::string full = std::filesystem::absolute(std::filesystem::path(ModelPath), ec).lexically_normal().string();
		if (ec || full.empty()) full = ModelPath;
		SharedModels().erase(full + "|m");
		SharedModels().erase(full + "|s");
	}

	std::vector<std::string> Model::SharedRequests(const bool clear)
	{
		std::lock_guard<std::mutex> lock(SharedModelsMutex());
		std::vector<std::string> out = SharedModelRequests();
		if (clear) SharedModelRequests().clear();
		return out;
	}

	Model::Model(const std::string ModelPath, bool mergeMeshes)
	{
		Path = ModelPath;
		MergeMeshes = mergeMeshes;

		bool loaded = true;
		if (ModelLoader* parked = AssetBundle::TakeModel(ModelPath))
			mesh = parked;
		else
		{
			mesh = new ModelLoader();
			LoadStats::Scope t(LoadStats::ModelParse);
			loaded = mesh->Load(ModelPath);
		}
		LoadStats::Scope build(LoadStats::ModelBuild);
		if (!loaded)
		{
			echo(std::string("ERROR: Model - failed to load ") + ModelPath);
			delete mesh;
			mesh = NULL;
			return;
		}

		std::map<uint32, ModelGeometry*> meshes;

		// List of Material Properties
		std::vector<MaterialProperties> materialProperties;
		// Build Materials
		for (uint32 i = 0; i < mesh->materials.size(); i++)
		{
			materialProperties.push_back(mesh->materials[i]);
		}

		for (uint32 i = 0; i < mesh->subMeshes.size(); i++)
		{
			if (mesh->subMeshes[i].tIndex.size()>0)
			{
				// (a submesh with morph targets is kept to itself: joined to another, its targets' offsets
				// would no longer line up with its vertices)
				const bool morphs = !mesh->subMeshes[i].morphTargets.empty();
				if (mergeMeshes && !morphs)
				{
					if (meshes.find(mesh->subMeshes[i].materialID) == meshes.end())
					{

						ModelGeometry* c_submesh = new ModelGeometry();

						// Set Material From ID
						c_submesh->materialProperties = materialProperties[mesh->subMeshes[i].materialID];

						c_submesh->index = mesh->subMeshes[i].tIndex;

						if (mesh->subMeshes[i].hasVertex == true)
							c_submesh->tVertex = std::move(mesh->subMeshes[i].tVertex);
						if (mesh->subMeshes[i].hasNormal == true)
							c_submesh->tNormal = std::move(mesh->subMeshes[i].tNormal);
						if (mesh->subMeshes[i].hasTexcoord == true)
							c_submesh->tTexcoord = std::move(mesh->subMeshes[i].tTexcoord);
						if (mesh->subMeshes[i].hasTangentBitangent == true)
						{
							c_submesh->tTangent = std::move(mesh->subMeshes[i].tTangent);
							c_submesh->tBitangent = std::move(mesh->subMeshes[i].tBitangent);
						}
						if (mesh->subMeshes[i].hasBones == true)
						{
							c_submesh->tBonesID = std::move(mesh->subMeshes[i].tBonesID);
							c_submesh->tBonesWeight = std::move(mesh->subMeshes[i].tBonesWeight);

							// Save SubMesh Map
							c_submesh->MapBoneIDs = mesh->subMeshes[i].MapBoneIDs;
							// Save SubMesh Bones Offset Matrix
							c_submesh->BoneOffsetMatrix = mesh->subMeshes[i].BoneOffsetMatrix;
							// Set Skinning Flag on
							c_submesh->materialProperties.haveBones = true;
						}

						meshes[mesh->subMeshes[i].materialID] = c_submesh;

					}
					else {

						// JOIN MESHES

						// Set SubMesh From Material ID
						ModelGeometry* c_submesh = meshes[mesh->subMeshes[i].materialID];

						uint32 offset = (uint32)c_submesh->tVertex.size();
						const size_t addIdx = mesh->subMeshes[i].tIndex.size();
						c_submesh->index.reserve(c_submesh->index.size() + addIdx);
						for (uint32 k = 0; k < addIdx; k++)
							c_submesh->index.push_back(mesh->subMeshes[i].tIndex[k] + offset);

						if (mesh->subMeshes[i].hasVertex == true)
						{
							c_submesh->tVertex.resize(offset + mesh->subMeshes[i].tVertex.size());
							memcpy(&c_submesh->tVertex[offset], &mesh->subMeshes[i].tVertex[0], mesh->subMeshes[i].tVertex.size()*sizeof(Vec3));
						}
						if (mesh->subMeshes[i].hasNormal == true)
						{
							c_submesh->tNormal.resize(offset + mesh->subMeshes[i].tNormal.size());
							memcpy(&c_submesh->tNormal[offset], &mesh->subMeshes[i].tNormal[0], mesh->subMeshes[i].tNormal.size()*sizeof(Vec3));
						}
						if (mesh->subMeshes[i].hasTexcoord == true)
						{
							c_submesh->tTexcoord.resize(offset + mesh->subMeshes[i].tTexcoord.size());
							memcpy(&c_submesh->tTexcoord[offset], &mesh->subMeshes[i].tTexcoord[0], mesh->subMeshes[i].tTexcoord.size()*sizeof(Vec2));
						}
						if (mesh->subMeshes[i].hasTangentBitangent == true)
						{
							c_submesh->tTangent.resize(offset + mesh->subMeshes[i].tTangent.size());
							memcpy(&c_submesh->tTangent[offset], &mesh->subMeshes[i].tTangent[0], mesh->subMeshes[i].tTangent.size()*sizeof(Vec3));

							c_submesh->tBitangent.resize(offset + mesh->subMeshes[i].tBitangent.size());
							memcpy(&c_submesh->tBitangent[offset], &mesh->subMeshes[i].tBitangent[0], mesh->subMeshes[i].tBitangent.size()*sizeof(Vec3));
						}
						if (mesh->subMeshes[i].hasBones == true)
						{
							// (after what is already there: at [0] this wrote the second submesh's weights over
							// the first's, sized to the second - a merged skinned model skinned its first part
							// with another part's bones)
							const size_t nv = mesh->subMeshes[i].tVertex.size();
							c_submesh->tBonesID.resize(offset + nv);
							memcpy(&c_submesh->tBonesID[offset], &mesh->subMeshes[i].tBonesID[0], nv*sizeof(Vec4));

							c_submesh->tBonesWeight.resize(offset + nv);
							memcpy(&c_submesh->tBonesWeight[offset], &mesh->subMeshes[i].tBonesWeight[0], nv*sizeof(Vec4));

							// Save SubMesh Map
							c_submesh->MapBoneIDs = mesh->subMeshes[i].MapBoneIDs;
							// Save SubMesh Bones Offset Matrix
							c_submesh->BoneOffsetMatrix = mesh->subMeshes[i].BoneOffsetMatrix;
							// Set Skinning Flag on
							c_submesh->materialProperties.haveBones = true;
						}
					}
				}
				else {

					// Not Merging
					ModelGeometry* c_submesh = new ModelGeometry();
					c_submesh->morphTargets = mesh->subMeshes[i].morphTargets;

					// Set Material From ID
					c_submesh->materialProperties = materialProperties[mesh->subMeshes[i].materialID];

					// Fix passing for short if needed
					for (uint32 indexx = 0; indexx < mesh->subMeshes[i].tIndex.size(); indexx++)
					{
						c_submesh->index.push_back(mesh->subMeshes[i].tIndex[indexx]);
					}

					if (mesh->subMeshes[i].hasVertex == true)
					{
						c_submesh->tVertex.resize(mesh->subMeshes[i].tVertex.size());
						memcpy(&c_submesh->tVertex[0], &mesh->subMeshes[i].tVertex[0], mesh->subMeshes[i].tVertex.size()*sizeof(Vec3));
					}

					if (mesh->subMeshes[i].hasNormal == true)
					{
						c_submesh->tNormal.resize(mesh->subMeshes[i].tNormal.size());
						memcpy(&c_submesh->tNormal[0], &mesh->subMeshes[i].tNormal[0], mesh->subMeshes[i].tNormal.size()*sizeof(Vec3));
					}

					if (mesh->subMeshes[i].hasTexcoord == true)
					{
						c_submesh->tTexcoord.resize(mesh->subMeshes[i].tTexcoord.size());
						memcpy(&c_submesh->tTexcoord[0], &mesh->subMeshes[i].tTexcoord[0], mesh->subMeshes[i].tTexcoord.size()*sizeof(Vec2));
					}

					if (mesh->subMeshes[i].hasTangentBitangent == true)
					{
						c_submesh->tTangent.resize(mesh->subMeshes[i].tTangent.size());
						memcpy(&c_submesh->tTangent[0], &mesh->subMeshes[i].tTangent[0], mesh->subMeshes[i].tTangent.size()*sizeof(Vec3));

						c_submesh->tBitangent.resize(mesh->subMeshes[i].tBitangent.size());
						memcpy(&c_submesh->tBitangent[0], &mesh->subMeshes[i].tBitangent[0], mesh->subMeshes[i].tBitangent.size()*sizeof(Vec3));
					}

					if (mesh->subMeshes[i].hasBones == true)
					{
						c_submesh->tBonesID.resize(mesh->subMeshes[i].tVertex.size());
						memcpy(&c_submesh->tBonesID[0], &mesh->subMeshes[i].tBonesID[0], mesh->subMeshes[i].tBonesID.size()*sizeof(Vec4));

						c_submesh->tBonesWeight.resize(mesh->subMeshes[i].tVertex.size());
						memcpy(&c_submesh->tBonesWeight[0], &mesh->subMeshes[i].tBonesWeight[0], mesh->subMeshes[i].tBonesWeight.size()*sizeof(Vec4));

						// Save SubMesh Map
						c_submesh->MapBoneIDs = mesh->subMeshes[i].MapBoneIDs;
						// Save SubMesh Bones Offset Matrix
						c_submesh->BoneOffsetMatrix = mesh->subMeshes[i].BoneOffsetMatrix;
						// Set Skinning Flag on
						c_submesh->materialProperties.haveBones = true;
					}

					Geometries.push_back(c_submesh);

				}
			}
		}

		// Add Merged Meshes
		if (mergeMeshes)
			for (std::map<uint32, ModelGeometry*>::iterator i = meshes.begin(); i != meshes.end(); i++)
			{
				Geometries.push_back((*i).second);
			}

		// Save Skeleton
		skeleton = mesh->skeleton;

		// Build Meshes
		Build();

		// Delete Model Loader - its data has already been copied into
		// Geometries above; NULL it so the public mesh member can't be
		// mistaken for a live pointer afterward.
		delete mesh;
		mesh = NULL;
	}

	void Model::Build()
	{
		for (std::vector<IGeometry*>::iterator i = Geometries.begin(); i != Geometries.end(); i++)
		{
			ModelGeometry *geometry = (ModelGeometry*)(*i);
			// Create Attributes Buffers
			geometry->CreateBuffers();
			// Send Index and Attributes Buffers
			geometry->SendBuffers();
		}

		// Calculate Model's Bounding Box
		CalculateBounding();
	}

	namespace {
		// The cell of a grid a point falls in, as one number.
		inline uint64_t CellOf(const Vec3 &p, const Vec3 &lo, const f32 inv)
		{
			const uint64_t x = (uint64_t)std::max(0.f, (p.x - lo.x) * inv) & 0x1FFFFF;
			const uint64_t y = (uint64_t)std::max(0.f, (p.y - lo.y) * inv) & 0x1FFFFF;
			const uint64_t z = (uint64_t)std::max(0.f, (p.z - lo.z) * inv) & 0x1FFFFF;
			return (x << 42) | (y << 21) | z;
		}
		// How many triangles are left with cells this big (three corners in
		// three different cells).
		// What two vertices must also share to become one: the part of the
		// texture they are on, and the way their surface faces. Vertices that
		// stand together but belong to different pieces of the picture - a
		// baked texture is many pieces - joined into one that had a single
		// place on it, and every triangle round it was smeared across the
		// picture from one piece to another; and the two sides of a thin wall
		// became one sheet.
		inline uint64_t SurfaceOf(const ModelGeometry &g, const size_t v, const f32 cell, const f32 diagonal)
		{
			uint64_t key = 0;
			if (g.tTexcoord.size() == g.tVertex.size())
			{
				// (as fine on the picture as the cell is on the model: a cell a
				// tenth of the model is a tenth of the picture)
				const f32 per = std::max(2.f, std::min(64.f, diagonal / cell * 0.5f));
				const Vec2 &t = g.tTexcoord[v];
				const int64_t u = (int64_t)floorf(t.x * per), w = (int64_t)floorf(t.y * per);
				key = (uint64_t)(u & 0xFFFF) | ((uint64_t)(w & 0xFFFF) << 16);
			}
			if (g.tNormal.size() == g.tVertex.size())
			{
				const Vec3 &n = g.tNormal[v];
				const f32 ax = fabsf(n.x), ay = fabsf(n.y), az = fabsf(n.z);
				const uint64_t facing = (ax >= ay && ax >= az) ? (n.x >= 0.f ? 0 : 1) : ((ay >= az) ? (n.y >= 0.f ? 2 : 3) : (n.z >= 0.f ? 4 : 5));
				key |= facing << 32;
			}
			return key;
		}
		uint32 TrianglesLeft(const ModelGeometry &g, const Vec3 &lo, const f32 cell, std::vector<uint64_t> &cells, const f32 diagonal)
		{
			const f32 inv = 1.f / cell;
			cells.resize(g.tVertex.size());
			for (size_t v = 0; v < g.tVertex.size(); v++)
			{
				// (the place and the surface, mixed into one number)
				const uint64_t place = CellOf(g.tVertex[v], lo, inv), surface = SurfaceOf(g, v, cell, diagonal);
				cells[v] = place ^ (surface * 0x9E3779B97F4A7C15ull + (place << 6) + (place >> 2));
			}
			uint32 left = 0;
			for (size_t t = 0; t + 2 < g.index.size(); t += 3)
			{
				const uint64_t a = cells[g.index[t]], b = cells[g.index[t + 1]], c = cells[g.index[t + 2]];
				if (a != b && b != c && a != c) left++;
			}
			return left;
		}
		// Loose cards: a geometry made of quads that touch nothing else - a crowd's people, each on a card of their own; blades
		// of grass. There is nothing in it to simplify: joining vertices by their place joins one card's corner to another
		// card's, and the triangles left run from one to the other across the model, each with a corner of some picture on it
		// (a grandstand's people, 200 m off, were coloured streaks across the seats - and nobody). Told by its pieces: vertices
		// joined by the triangles they share and by standing in the same place, and nine triangles in ten in a piece of two.
		bool LooseCards(const ModelGeometry &g)
		{
			const size_t n = g.tVertex.size(), tris = g.index.size() / 3;
			std::vector<uint32> parent(n);
			for (size_t v = 0; v < n; v++) parent[v] = (uint32)v;
			auto root = [&](uint32 v) { while (parent[v] != v) { parent[v] = parent[parent[v]]; v = parent[v]; } return v; };
			auto join = [&](const uint32 a, const uint32 b) { const uint32 ra = root(a), rb = root(b); if (ra != rb) parent[rb] = ra; };
			struct Place { size_t operator()(const Vec3 &p) const { uint32 b[3]; memcpy(b, &p.x, 4); memcpy(b + 1, &p.y, 4); memcpy(b + 2, &p.z, 4); return (size_t)((b[0] * 73856093u) ^ (b[1] * 19349663u) ^ (b[2] * 83492791u)); } };
			struct Same { bool operator()(const Vec3 &a, const Vec3 &b) const { return a.x == b.x && a.y == b.y && a.z == b.z; } };
			std::unordered_map<Vec3, uint32, Place, Same> at;
			at.reserve(n);
			for (size_t v = 0; v < n; v++)
			{
				const std::pair<std::unordered_map<Vec3, uint32, Place, Same>::iterator, bool> p = at.insert(std::make_pair(g.tVertex[v], (uint32)v));
				if (!p.second) join(p.first->second, (uint32)v);
			}
			for (size_t t = 0; t < tris; t++) { join(g.index[t * 3], g.index[t * 3 + 1]); join(g.index[t * 3], g.index[t * 3 + 2]); }
			std::vector<uint32> count(n, 0);
			for (size_t t = 0; t < tris; t++) count[root(g.index[t * 3])]++;
			size_t loose = 0;
			for (size_t v = 0; v < n; v++) if (count[v] > 0 && count[v] <= 2) loose += count[v];
			return loose * 10 >= tris * 9;
		}
	}

	SimplifiedModel::SimplifiedModel(const std::shared_ptr<Model> &source, const f32 ratio, const bool upload)
		: Ratio(std::max(0.01f, std::min(1.f, ratio))), Triangles(0), SourceTriangles(0)
	{
		if (!source) return;
		Path = source->GetPath();
		skeleton = source->GetSkeleton();
		f32 whole = 0.f;     // (the whole model's size: what a vertex may move by goes by it)
		{
			bool any = false; Vec3 lo, hi;
			for (IGeometry* geometry : source->Geometries)
				for (const Vec3 &p : static_cast<ModelGeometry*>(geometry)->tVertex)
				{
					if (!any) { lo = hi = p; any = true; continue; }
					lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y); lo.z = std::min(lo.z, p.z);
					hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y); hi.z = std::max(hi.z, p.z);
				}
			if (any) whole = std::max(1e-5f, hi.distance(lo));
		}
		for (size_t gi = 0; gi < source->Geometries.size(); gi++)
		{
			const ModelGeometry &g = *static_cast<ModelGeometry*>(source->Geometries[gi]);
			const uint32 tris = (uint32)(g.index.size() / 3);
			SourceTriangles += tris;
			ModelGeometry* out = new ModelGeometry();
			out->materialProperties = g.materialProperties;
			out->MapBoneIDs = g.MapBoneIDs;
			out->BoneOffsetMatrix = g.BoneOffsetMatrix;

			const uint32 want = std::max(4u, (uint32)((f32)tris * Ratio));
			// A triangle list that names a vertex the geometry does not have
			// (seen in old .p3dm files) cannot be simplified - and reading
			// it as if it could took the editor down, from a thumbnail.
			bool sound = true;
			for (size_t i = 0; i < g.index.size(); i++)
				if (g.index[i] >= g.tVertex.size()) { sound = false; break; }
			if (!sound)
				fprintf(stderr, "SimplifiedModel: '%s' geometry %d has %d vertices and a triangle list that goes past them - kept as it is\n",
					Path.c_str(), (int)gi, (int)g.tVertex.size());
			if (!sound || tris <= 16 || want >= tris || g.tVertex.empty() || LooseCards(g))
			{
				// nothing to gain: as it is
				out->index = g.index;
				out->tVertex = g.tVertex; out->tNormal = g.tNormal; out->tTexcoord = g.tTexcoord;
				out->tTangent = g.tTangent; out->tBitangent = g.tBitangent;
				out->tBonesID = g.tBonesID; out->tBonesWeight = g.tBonesWeight;
			}
			else
			{
				Vec3 lo = g.tVertex[0], hi = g.tVertex[0];
				for (size_t v = 1; v < g.tVertex.size(); v++)
				{
					const Vec3 &p = g.tVertex[v];
					lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y); lo.z = std::min(lo.z, p.z);
					hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y); hi.z = std::max(hi.z, p.z);
				}
				const f32 diagonal = std::max(1e-5f, hi.distance(lo));
				// The smallest cell that leaves no more than was asked for,
				// halved in on.
				std::vector<uint64_t> cells;
				// (and never one that joins what stands apart: a hundredth of the whole model at half its triangles, a twentieth at a
				// tenth, nor much of the piece itself. Where the picture repeats, or a piece is many small ones, no cell leaves as few
				// as was asked for: the search ended at half the model - a car's cabin with its corners a metre and a half from where
				// they were, its triangles drawn through the windscreen from forty metres on. More are left there instead)
				const f32 furthest = std::min(whole * 0.005f / Ratio, diagonal * 0.15f);
				f32 small = std::min(diagonal / 1024.f, furthest * 0.5f), big = furthest;
				for (int step = 0; step < 14; step++)
				{
					const f32 mid = sqrtf(small * big);
					if (TrianglesLeft(g, lo, mid, cells, diagonal) > want) small = mid; else big = mid;
				}
				TrianglesLeft(g, lo, big, cells, diagonal);

				std::unordered_map<uint64_t, uint32> vertexOf;
				std::vector<uint32> members;      // how many of the model's vertices each new one stands for
				std::vector<uint32> newIndex(g.tVertex.size());
				const bool n = g.tNormal.size() == g.tVertex.size(), uv = g.tTexcoord.size() == g.tVertex.size();
				const bool tb = g.tTangent.size() == g.tVertex.size() && g.tBitangent.size() == g.tVertex.size();
				const bool bones = g.tBonesID.size() == g.tVertex.size() && g.tBonesWeight.size() == g.tVertex.size();
				for (size_t v = 0; v < g.tVertex.size(); v++)
				{
					std::unordered_map<uint64_t, uint32>::iterator it = vertexOf.find(cells[v]);
					if (it == vertexOf.end())
					{
						const uint32 id = (uint32)out->tVertex.size();
						vertexOf[cells[v]] = id;
						newIndex[v] = id;
						out->tVertex.push_back(g.tVertex[v]);
						members.push_back(1);
						// what cannot be averaged is the first one's: where on the
						// texture, which bones
						if (n) out->tNormal.push_back(g.tNormal[v]);
						if (uv) out->tTexcoord.push_back(g.tTexcoord[v]);
						if (tb) { out->tTangent.push_back(g.tTangent[v]); out->tBitangent.push_back(g.tBitangent[v]); }
						if (bones) { out->tBonesID.push_back(g.tBonesID[v]); out->tBonesWeight.push_back(g.tBonesWeight[v]); }
					}
					else
					{
						newIndex[v] = it->second;
						out->tVertex[it->second] += g.tVertex[v];
						members[it->second]++;
						if (n) out->tNormal[it->second] += g.tNormal[v];
					}
				}
				for (size_t v = 0; v < out->tVertex.size(); v++)
				{
					out->tVertex[v] = out->tVertex[v] / (f32)members[v];
					if (n)
					{
						const Vec3 &nn = out->tNormal[v];
						out->tNormal[v] = (nn.x * nn.x + nn.y * nn.y + nn.z * nn.z > 1e-12f) ? nn.normalize() : Vec3(0.f, 1.f, 0.f);
					}
				}
				for (size_t t = 0; t + 2 < g.index.size(); t += 3)
				{
					const uint32 a = newIndex[g.index[t]], b = newIndex[g.index[t + 1]], c = newIndex[g.index[t + 2]];
					if (a == b || b == c || a == c) continue;
					out->index.push_back((__INDEX_C_TYPE__)a); out->index.push_back((__INDEX_C_TYPE__)b); out->index.push_back((__INDEX_C_TYPE__)c);
				}
			}
			Triangles += (uint32)(out->index.size() / 3);
			// (made a vertex at a time: up to twice the room taken)
			for (std::vector<Vec3>* v : { &out->tVertex, &out->tNormal, &out->tTangent, &out->tBitangent }) v->shrink_to_fit();
			out->tTexcoord.shrink_to_fit(); out->tBonesID.shrink_to_fit(); out->tBonesWeight.shrink_to_fit(); out->index.shrink_to_fit();
			if (upload) { out->CreateBuffers(); out->SendBuffers(); }
			Geometries.push_back(out);
		}
		CalculateBounding();
	}

	void SimplifiedModel::Upload()
	{
		for (size_t i = 0; i < Geometries.size(); i++) { ModelGeometry* g = static_cast<ModelGeometry*>(Geometries[i]); g->CreateBuffers(); g->SendBuffers(); }
	}

	namespace
	{
		std::map<std::string, std::weak_ptr<SimplifiedModel> > &SimplifiedCache() { static std::map<std::string, std::weak_ptr<SimplifiedModel> > cache; return cache; }
		std::mutex &SimplifiedGuard() { static std::mutex guard; return guard; }
		std::string SimplifiedKey(const std::string &ModelPath, const f32 ratio)
		{
			std::error_code ec;
			std::string full = std::filesystem::absolute(std::filesystem::path(ModelPath), ec).lexically_normal().string();
			if (ec || full.empty()) full = ModelPath;
			return full + "|" + std::to_string((int)(std::max(0.01f, std::min(1.f, ratio)) * 1000.f + 0.5f));
		}
	}

	std::shared_ptr<SimplifiedModel> SimplifiedModel::FindShared(const std::string &ModelPath, const f32 ratio)
	{
		const std::string key = SimplifiedKey(ModelPath, ratio);
		std::lock_guard<std::mutex> lock(SimplifiedGuard());
		std::map<std::string, std::weak_ptr<SimplifiedModel> >::iterator it = SimplifiedCache().find(key);
		if (it == SimplifiedCache().end()) return std::shared_ptr<SimplifiedModel>();
		std::shared_ptr<SimplifiedModel> hit = it->second.lock();
		if (!hit) SimplifiedCache().erase(it);
		return hit;
	}

	std::shared_ptr<SimplifiedModel> SimplifiedModel::Share(const std::string &ModelPath, const f32 ratio, const std::shared_ptr<SimplifiedModel> &made)
	{
		const std::string key = SimplifiedKey(ModelPath, ratio);
		std::lock_guard<std::mutex> lock(SimplifiedGuard());
		std::weak_ptr<SimplifiedModel> &slot = SimplifiedCache()[key];
		if (std::shared_ptr<SimplifiedModel> there = slot.lock()) return there;
		slot = made;
		return made;
	}

	const f32 SimplifiedModel::AutoRatios[3] = { 0.5f, 0.25f, 0.1f };

	namespace
	{
		// One worker, oldest first: a model's levels are a burst of a few hundred milliseconds - not a
		// thing for the frame's job workers, and not a thread each for the hundreds a scene loads.
		struct Prepared
		{
			std::shared_ptr<Model> source;
			std::string path;
			std::shared_ptr<SimplifiedModel> made[3];      // (held: the shared cache only keeps them weakly)
			bool done = false, sent = false;
		};
		std::mutex g_prepLock;
		std::condition_variable g_prepChanged;
		std::deque<std::shared_ptr<Prepared> > g_prepQueue;
		std::map<std::string, std::shared_ptr<Prepared> > g_prepared;
		bool g_prepWorker = false;
		uint32 g_prepBusy = 0;
		std::string PrepKey(const std::string &path)
		{
			std::error_code ec;
			std::string full = std::filesystem::absolute(std::filesystem::path(path), ec).lexically_normal().string();
			return (ec || full.empty()) ? path : full;
		}
		void PrepWorker()
		{
			std::unique_lock<std::mutex> lock(g_prepLock);
			for (;;)
			{
				g_prepChanged.wait(lock, [] { return !g_prepQueue.empty(); });
				std::shared_ptr<Prepared> p = g_prepQueue.front();
				g_prepQueue.pop_front();
				g_prepBusy++;
				lock.unlock();
				std::shared_ptr<SimplifiedModel> made[3];
				for (int l = 0; l < 3; l++) made[l] = std::make_shared<SimplifiedModel>(p->source, SimplifiedModel::AutoRatios[l], false);
				lock.lock();
				for (int l = 0; l < 3; l++) p->made[l] = made[l];
				p->done = true;
				p->source.reset();
				g_prepBusy--;
				g_prepChanged.notify_all();
			}
		}
		// (on the drawing thread, the lock held: sent to the GPU and shared)
		void SendPrepared(Prepared &p)
		{
			if (p.sent || !p.done) return;
			p.sent = true;
			for (int l = 0; l < 3; l++)
			{
				if (!p.made[l] || p.made[l]->Geometries.empty()) continue;
				if (std::shared_ptr<SimplifiedModel> there = SimplifiedModel::FindShared(p.path, SimplifiedModel::AutoRatios[l])) { p.made[l] = there; continue; }
				p.made[l]->Upload();
				p.made[l] = SimplifiedModel::Share(p.path, SimplifiedModel::AutoRatios[l], p.made[l]);
			}
		}
	}

	void SimplifiedModel::PrepareAutomatic(const std::shared_ptr<Model> &model)
	{
		if (!model || model->GetPath().empty() || dynamic_cast<SimplifiedModel*>(model.get()) != NULL) return;
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
		return;     // (no thread to make them on: RenderingComponent's automatic levels are off in such a build)
#endif
		uint32 triangles = 0;
		for (size_t i = 0; i < model->Geometries.size(); i++) triangles += (uint32)(model->Geometries[i]->GetIndexData().size() / 3);
		if (triangles < AutoLightest) return;
		const std::string key = PrepKey(model->GetPath());
		std::lock_guard<std::mutex> lock(g_prepLock);
		if (g_prepared.count(key)) return;
		std::shared_ptr<Prepared> p = std::make_shared<Prepared>();
		p->source = model; p->path = model->GetPath();
		g_prepared[key] = p;
		g_prepQueue.push_back(p);
		if (!g_prepWorker) { g_prepWorker = true; std::thread(PrepWorker).detach(); }
		g_prepChanged.notify_all();
	}

	bool SimplifiedModel::AutomaticReady(const std::string &ModelPath, const bool wait)
	{
		std::unique_lock<std::mutex> lock(g_prepLock);
		std::map<std::string, std::shared_ptr<Prepared> >::iterator it = g_prepared.find(PrepKey(ModelPath));
		if (it == g_prepared.end()) return true;
		std::shared_ptr<Prepared> p = it->second;
		if (!p->done)
		{
			if (!wait) return false;
			g_prepChanged.wait(lock, [&p] { return p->done; });
		}
		SendPrepared(*p);
		return true;
	}

	void SimplifiedModel::FinishPreparing()
	{
		std::unique_lock<std::mutex> lock(g_prepLock);
		g_prepChanged.wait(lock, [] { return g_prepQueue.empty() && g_prepBusy == 0; });
		for (std::map<std::string, std::shared_ptr<Prepared> >::iterator it = g_prepared.begin(); it != g_prepared.end(); ++it) SendPrepared(*it->second);
	}

	void SimplifiedModel::ForgetPrepared()
	{
		std::map<std::string, std::shared_ptr<Prepared> > gone;     // (freed last, the lock let go)
		std::lock_guard<std::mutex> lock(g_prepLock);
		g_prepQueue.clear();
		// (one being made now finishes on its own, and goes with it)
		gone.swap(g_prepared);
		for (std::map<std::string, std::shared_ptr<Prepared> >::iterator it = gone.begin(); it != gone.end(); ++it)
			if (!it->second->done) it->second->sent = true;
	}

	std::shared_ptr<SimplifiedModel> SimplifiedModel::LoadShared(const std::string &ModelPath, const f32 ratio)
	{
		if (std::shared_ptr<SimplifiedModel> hit = FindShared(ModelPath, ratio)) return hit;
		std::shared_ptr<Model> source = Model::LoadShared(ModelPath, true);
		if (!source || source->Geometries.empty()) return std::shared_ptr<SimplifiedModel>();
		// (made here, on the spot: Lod.MadeHereMs - in a frame, it is a hitch; ahead of time it is PrepareAutomatic)
		const std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
		std::shared_ptr<SimplifiedModel> made = std::make_shared<SimplifiedModel>(source, ratio);
		FrameProfiler::Instance().Counter("Lod.MadeHereMs", std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - t0).count());
		return Share(ModelPath, ratio, made);
	}

	// Debug Skeleton
	void Model::DebugSkeleton()
	{
		// show skeleton
		for (std::map<StringID, Bone>::iterator i = skeleton.begin(); i != skeleton.end(); i++)
		{
			if ((*i).second.self == 0)
			{
				std::cout << "ID: " << (*i).second.self << " Name: " << (*i).second.name << std::endl;
				GetBoneChilds(skeleton, 0, 0);
			}
		}
	}

	void Model::GetBoneChilds(std::map<StringID, Bone> Skeleton, const int32 id, const uint32 iterations)
	{
		for (std::map<StringID, Bone>::iterator i = Skeleton.begin(); i != Skeleton.end(); i++)
		{
			if ((*i).second.parent == id)
			{
				for (uint32 j = 0; j < iterations + 1; j++) if (j == iterations) std::cout << " |_"; else std::cout << "     ";
				std::cout << "___" << "ID: " << (*i).second.self << " Name: " << (*i).second.name << std::endl;
				GetBoneChilds(Skeleton, (*i).second.self, iterations + 1);
			}
		}
	}
};