//============================================================================
// Name        : RenderingComponent
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : Component For Rendering
//============================================================================

#ifndef RENDERINGCOMPONENT_H
#define	RENDERINGCOMPONENT_H

#include <cmath>
#include <cstdio>
#include <atomic>
#include <functional>
#include <Pyros3D/Components/IComponent.h>
#include <Pyros3D/Rendering/RenderState.h>
#include <Pyros3D/Assets/Renderable/Renderables.h>
#include <Pyros3D/Assets/Renderable/Models/Model.h>
#include <Pyros3D/Materials/IMaterial.h>
#include <Pyros3D/Materials/GenericShaderMaterials/GenericShaderMaterial.h>
#include <Pyros3D/SceneGraph/SceneGraph.h>
#include <Pyros3D/Rendering/Components/Rendering/SpriteRig2D.h>
#include <functional>
#include <vector>
#include <memory>

namespace p3d {

	// Drawing Type
	namespace DrawingType
	{
		enum {
			Triangles = 0,
			Lines,
			Line_Loop,
			Line_Strip,
			Triangle_Fan,
			Triangle_Strip,
			Quads,
			Points,
			Polygons
		};
	}

	// Which pass a component belongs to. The renderer picks one layer and
	// draws only that, which is the piece tag filtering could never do:
	// GroupAndSortAssets()'s Tag filter is include-only (keep meshes that
	// HAVE the tag), so there was no way to say "everything except the UI"
	// and a screen-space canvas would otherwise be drawn a second time out
	// in the 3D world by the main pass.
	//
	// Deliberately a layer number on the component rather than a tag on the
	// GameObject: tags are user data that serialize into the scene file and
	// are matched by name, so borrowing one for engine bookkeeping would put
	// a reserved name into every project's tag list.
	namespace RenderLayer
	{
		enum {
			World = 0,
			UI = 1,
			// A layer no renderer draws. Two uses: point a renderer at it to
			// draw nothing at all - which is not the same as pointing it at
			// another real layer, where it would happily draw somebody else's
			// meshes with its own projection - or put a component on it to
			// keep that component out of every pass while still drawing it
			// by hand through RenderOverlayObject(), which is how the
			// editor's grid stays out of the G-buffer (see SceneEditor::Init).
			None = 2
		};
	}

	// Circular Dependency
	class PYROS3D_API RenderingComponent;

	class PYROS3D_API RenderingMesh {

	public:

		RenderingMesh(const uint32 lod = 0) : drawingType(DrawingType::Triangles), CullingGeometry(0), Active(true), Clickable(true), hasTexcoordAttribute(-1), LodLevel(lod) {} // Triangles by Default

		virtual ~RenderingMesh();

		uint32 GetDrawingType() { return drawingType; }

		// Pointer to Geometry
		IGeometry* Geometry;

		// Materials - shared_ptr so many meshes/components can share one
		// IMaterial (and Lua/C++ share one refcount). BuildMaterials()
		// assigns a freshly-made material here; a caller-supplied material
		// is stored the same way.
		std::shared_ptr<IMaterial> Material;

		// Drawing Type
		uint32 drawingType;

		// Pointer to Owner
		RenderingComponent* renderingComponent;

		// Culling Method
		uint32 CullingGeometry;

		// Pivot
		Matrix Pivot;

		// Clickable
		bool Clickable, Active;
		// For a mesh of a further level of detail, or of the shadow's own model:
		// the mesh of the model itself it stands for. It is drawn only while that
		// one is switched on (a part hidden on the model is hidden at every level).
		RenderingMesh* standsFor = NULL;
		// (a further level's own simplified geometry, while its Geometry is the model's own - a transparent mesh keeps its shape)
		IGeometry* simplifiedGeometry = NULL;
		// A further level's mesh as its model's own is now: switched off with it (a part a script hides - a car's cracked-glass
		// overlay, a model's own driver - was drawn again at every further level: a car's windscreen a milky white from 20 m,
		// its driver hidden behind it), the same material (a script may have given the model's mesh another since - the
		// rain's on a car's glass), and, seen through, the model's own shape (a simplified pane is a few triangles folded
		// through the ones behind it, and glass reflects every fold; few triangles: nothing to gain). The renderer calls it on
		// each such mesh it draws
		void FollowStandsFor()
		{
			RenderingMesh* like = standsFor;
			if (!like || !like->Geometry) return;
			Active = like->Active;
			if (like->Material && Material != like->Material) Material = like->Material;
			if (!simplifiedGeometry) simplifiedGeometry = Geometry;
			IGeometry* want = (Material && Material->IsTransparent()) ? like->Geometry : simplifiedGeometry;
			if (Geometry != want) Geometry = want;
		}
		// (the record of how a renderer draws it, kept on it by the renderer that last listed it - SceneRenderer: found
		// without a lookup. Tens of thousands of meshes looked up in a table every frame was a millisecond on its own)
		void* drawRecordOwner = NULL; void* drawRecord = NULL; uint32 drawRecordGeneration = 0;

		// Map Bone ID's
		std::map<int32, int32> MapBoneIDs;
		// Bone Offset Matrix
		std::map<int32, Matrix> BoneOffsetMatrix;
		// Bones Matrix List
		std::vector<Matrix> SkinningBones;
		// The same for shadow maps, where it differs (a bone scaled for the
		// view only - SkeletonAnimationInstance::SetBoneScaleInView). Empty: the same.
		std::vector<Matrix> ShadowSkinningBones;
		// The pose it is DRAWN in: a copy of the two above, taken at the frame's
		// hand-over with the transforms (GameObject::TakeDrawTransforms) when
		// PYROS_FRAME_SPLIT is on - the bones themselves are written again by the
		// next update while this frame is still being drawn. Until taken, the
		// bones themselves.
		std::vector<Matrix> DrawSkinningBones, DrawShadowSkinningBones;
		// Posed by another's bones: a palette shared by every mesh of a component (its damage bones - SetDeformBones),
		// sent once a frame however many of its meshes use it. NULL: its own (SkinningBones)
		RenderingMesh* BonesFrom = NULL;
		// (what such a palette holds, as a number - 0: not said. The same number is the same bones: the renderer sends them
		// once and keeps them, for every component that has them, until they change)
		uint64 SkinningHash = 0, DrawSkinningHash = 0;
		uint64 HashToDraw() const { return (DrawBonesTakenAt == GameObject::s_drawEpoch && GameObject::s_drawEpoch != 0) ? DrawSkinningHash : SkinningHash; }
		uint32 DrawBonesTakenAt = 0;
		int32 DrawBoneSlot = -1;
		const std::vector<Matrix> &BonesToDraw() const { return (DrawBonesTakenAt == GameObject::s_drawEpoch && GameObject::s_drawEpoch != 0) ? DrawSkinningBones : SkinningBones; }
		const std::vector<Matrix> &ShadowBonesToDraw() const { return (DrawBonesTakenAt == GameObject::s_drawEpoch && GameObject::s_drawEpoch != 0) ? DrawShadowSkinningBones : ShadowSkinningBones; }
		static void NoteBonesForDraw(RenderingMesh* mesh);
		static void TakeDrawBones();

		// Whether this mesh's geometry actually supplies aTexcoord, cached
		// because a shadow pass has to know it per draw (a cut-out needs its texcoords).
		// A cutout caster only gets the alpha-test shadow material if its
		// geometry can feed that shader's texcoord attribute: Vulkan
		// requires every attribute a compiled shader declares to have a
		// matching vertex buffer attribute
		// (VUID-VkGraphicsPipelineCreateInfo-Input-07904), the same rule
		// BuildMaterials() masks ShaderUsage::Skinning off for.
		// -1 not yet determined, 0 no, 1 yes.
		int8 hasTexcoordAttribute;

		// LOD
		uint32 LodLevel;
		// Changing level, a level crossfades (RenderingComponent::SetLODCrossfade): (0, 1] the level
		// coming in, how far; [-1, 0) the one going, -1 + how far; 0 neither. (Worked out here; the
		// renderer does not dither between the two yet - it shows the level chosen.)
		f32 LodFade = 0.f;

		void BuildMaterials(const ShaderOptions &MaterialOptions)
		{
			
			// From Properties
			ShaderOptions options = 0;
			// Get Material Options
			if (Geometry->materialProperties.haveColor) options = options | ShaderUsage::Color;
			if (Geometry->materialProperties.haveSpecular) options = options | ShaderUsage::SpecularColor;
			if (Geometry->materialProperties.haveColorMap) options = options | ShaderUsage::Texture;
			if (Geometry->materialProperties.haveSpecularMap) options = options | ShaderUsage::SpecularMap;
			if (Geometry->materialProperties.haveNormalMap) options = options | ShaderUsage::BumpMapping;
			if (Geometry->materialProperties.havePBR) options = options | ShaderUsage::PBR;
			if (Geometry->materialProperties.havePBR && Geometry->materialProperties.haveMetallicRoughnessMap) options = options | ShaderUsage::PBRMap;
			// what the model says the surface gives off itself - where its file kept the map the colour multiplies
			const Vec4 &emissive = Geometry->materialProperties.Emissive;
			const bool emits = Geometry->materialProperties.emissiveKept && Geometry->materialProperties.haveEmissive
				&& (emissive.x > 0.f || emissive.y > 0.f || emissive.z > 0.f);
			if (emits && Geometry->materialProperties.haveEmissiveMap) options = options | ShaderUsage::EmissionMap;

			// Callers can pass ShaderUsage::Skinning explicitly (e.g. one
			// material applied uniformly across every submesh of an
			// animated Model, see SkeletonAnimationExample.cpp) even for a
			// submesh that has no per-vertex bone data at all (a rigid
			// prop submesh within an otherwise-skinned model, or any
			// geometry loaded without bone weights) - GL silently
			// tolerated this (the aBonesID/aBonesWeight attributes just
			// went unbound and were never sampled), but Vulkan requires
			// every attribute a compiled shader variant declares to have
			// a matching vertex buffer attribute
			// (VUID-VkGraphicsPipelineCreateInfo-Input-07904, found via a
			// live SkeletonAnimationExample crash). Mask it off here,
			// the same "derive from what the geometry actually has"
			// pattern already used for Color/Texture/etc above, so a
			// caller's blanket MaterialOptions can't request a shader
			// variant this specific submesh's vertex data can't satisfy.
			uint32 requestedOptions = MaterialOptions;
			if (!Geometry->materialProperties.haveBones) requestedOptions &= ~ShaderUsage::Skinning;

			// (beside its colour map, <name>_cut.png: the same picture with holes - its window panes painted in the
			// texture, cut out so the glass the game puts there is what is seen, and the room behind it - drawn alpha-cut)
			std::string cutMap;
			if (Geometry->materialProperties.haveColorMap)
			{
				const std::string &cm = Geometry->materialProperties.colorMap;
				const size_t dot = cm.find_last_of('.');
				if (dot != std::string::npos)
					if (FILE* f = fopen((cm.substr(0, dot) + "_cut.png").c_str(), "rb")) { fclose(f); cutMap = cm.substr(0, dot) + "_cut.png"; options = options | ShaderUsage::AlphaTest; }
			}
			GenericShaderMaterial* genMat = new GenericShaderMaterial(options | requestedOptions);
			Texture::CompressedLoads compressMaps;       // (a model's own maps: as blocks - Texture.h)

			// Material Properties
			if (Geometry->materialProperties.Twosided) genMat->SetCullFace(CullFace::DoubleSided);
			if (Geometry->materialProperties.haveColor) genMat->SetColor(Geometry->materialProperties.Color);
			if (Geometry->materialProperties.haveSpecular) genMat->SetSpecular(Geometry->materialProperties.Specular);
			// Always apply - `if (Opacity)` skipped 0 (intentional fade) and
			// relied on IMaterial's default, which used to be uninitialised.
			// (a cut-out - its _cut map - is solid where it is drawn: 1, so the renderer keeps it with the opaque things,
			// depth-written; the file's BLEND marking put trees in the unsorted see-through pass - far ones over near)
			genMat->SetOpacity(cutMap.empty() ? Geometry->materialProperties.Opacity : 1.f);
			// A material imported as less than solid is drawn that way. The
			// opacity was read from the file and handed to the shader, but
			// the material stayed in the opaque pass with blending off, so
			// glass came out as a painted panel.
			if (Geometry->materialProperties.Opacity < 0.999f && cutMap.empty())     // (a cut-out map: cut, not blended)
			{
				genMat->EnableBlending();
				genMat->BlendingEquation(BlendEq::Add);
				genMat->BlendingFunction(BlendFunc::Src_Alpha, BlendFunc::One_Minus_Src_Alpha);
				genMat->SetTransparencyFlag(true);
				// (and writes no depth: a blended surface's own triangles hid what is behind its neighbours - a see-through
				// fence drew darker triangles over the bank behind it, in the order they were drawn)
				genMat->DisableDepthWrite();
			}
			if (Geometry->materialProperties.haveColorMap)
			{
				// Shared, not a fresh decode per submesh - see
				// Texture::LoadShared(). Every model in a level referencing
				// the same wall tile used to pay for its own copy.
				std::shared_ptr<Texture> colorMap = Texture::LoadShared(
					cutMap.empty() ? Geometry->materialProperties.colorMap : cutMap, TextureType::Texture);
				if (!cutMap.empty()) genMat->SetAlphaCutoff(0.5f);
				if (colorMap)
				{
					colorMap->SetMinMagFilter(TextureFilter::Linear, TextureFilter::Linear);
					genMat->SetColorMap(colorMap);
					// (beside it, <name>_height.png: its relief - parallax, white the deepest: a wall's brick joints sunk
					// between the bricks, cheap depth with no geometry)
					const std::string &cm = Geometry->materialProperties.colorMap;
					const size_t dot = cm.find_last_of('.');
					if (dot != std::string::npos)
					{
						const std::string hp = cm.substr(0, dot) + "_height.png";
						if (FILE* f = fopen(hp.c_str(), "rb"))
						{
							fclose(f);
							if (std::shared_ptr<Texture> height = Texture::LoadShared(hp, TextureType::Texture))
							{
								height->SetMinMagFilter(TextureFilter::Linear, TextureFilter::Linear);
								genMat->SetDisplacementMap(height);
								genMat->SetDisplacementHeight(0.004f);     // (texcoord units: a few texels of a 1024 atlas)
							}
						}
						// (and <name>_normal.png, where the model came with no normal map of its own: its relief lit)
						const std::string np = cm.substr(0, dot) + "_normal.png";
						if (!Geometry->materialProperties.haveNormalMap)
							if (FILE* f = fopen(np.c_str(), "rb"))
							{
								fclose(f);
								if (std::shared_ptr<Texture> normal = Texture::LoadShared(np, TextureType::Texture))
								{
									normal->SetMinMagFilter(TextureFilter::Linear, TextureFilter::Linear);
									genMat->SetNormalMap(normal);
								}
							}
					}
				}
			}
			if (Geometry->materialProperties.haveSpecularMap)
			{
				// Shared, not a fresh decode per submesh - see
				// Texture::LoadShared(). Every model in a level referencing
				// the same wall tile used to pay for its own copy.
				std::shared_ptr<Texture> specularMap = Texture::LoadShared(
					Geometry->materialProperties.specularMap, TextureType::Texture);
				if (specularMap)
				{
					specularMap->SetMinMagFilter(TextureFilter::Linear, TextureFilter::Linear);
					genMat->SetSpecularMap(specularMap);
				}
			}
			if (Geometry->materialProperties.haveNormalMap)
			{
				// Shared, not a fresh decode per submesh - see
				// Texture::LoadShared(). Every model in a level referencing
				// the same wall tile used to pay for its own copy.
				std::shared_ptr<Texture> normalMap = Texture::LoadShared(
					Geometry->materialProperties.normalMap, TextureType::Texture);
				if (normalMap)
				{
					normalMap->SetMinMagFilter(TextureFilter::Linear, TextureFilter::Linear);
					genMat->SetNormalMap(normalMap);
				}
			}
			if (Geometry->materialProperties.havePBR)
			{
				genMat->SetMetallic(Geometry->materialProperties.Metallic);
				genMat->SetRoughness(Geometry->materialProperties.Roughness);
				if (Geometry->materialProperties.haveMetallicRoughnessMap)
				{
					std::shared_ptr<Texture> mr = Texture::LoadShared(Geometry->materialProperties.metallicRoughnessMap, TextureType::Texture);
					if (mr)
					{
						mr->SetMinMagFilter(TextureFilter::Linear, TextureFilter::Linear);
						genMat->SetMetallicRoughnessMap(mr);
					}
				}
			}
			// (only from a file that keeps the emissive map with it - see MaterialProperties::emissiveKept)
			if (emits)
			{
				genMat->SetEmission(Vec3(emissive.x, emissive.y, emissive.z), 1.f);
				if (Geometry->materialProperties.haveEmissiveMap)
				{
					std::shared_ptr<Texture> em = Texture::LoadShared(Geometry->materialProperties.emissiveMap, TextureType::Texture);
					if (em) { em->SetMinMagFilter(TextureFilter::Linear, TextureFilter::Linear); genMat->SetEmissionMap(em); }
				}
			}
			Material.reset(genMat);
		}
	};

	class PYROS3D_API RenderingComponent : public IComponent {

	public:

		RenderingComponent(const std::shared_ptr<Renderable> &renderable, const std::shared_ptr<IMaterial> &Material, const f32 Distance = 0.0f);
		RenderingComponent(const std::shared_ptr<Renderable> &renderable, const ShaderOptions MaterialOptions = 0, const f32 Distance = 0.0f);
		// How far level 0 reaches. AddLOD() appends the NEXT level's
		// distance and assumes this one is already there - which only the
		// constructors' Distance argument set, and the instanced
		// constructors have none. Call before the first AddLOD().
		void SetFirstLODDistance(const f32 Distance)
		{
			if (LODDistances.empty()) LODDistances.push_back(Distance);
			else LODDistances[0] = Distance;
			LOD = true;
		}
		void AddLOD(const std::shared_ptr<Renderable> &renderable, const f32 Distance, const std::shared_ptr<IMaterial> &Material);
		void AddLOD(const std::shared_ptr<Renderable> &renderable, const f32 Distance, const ShaderOptions MaterialOptions = 0);
		// A further level drawn with the materials of the nearest one, sub-mesh
		// for sub-mesh: for a level made from the same model (SimplifiedModel),
		// whose sub-meshes are the model's in the same order.
		void AddLODOwnMaterials(const std::shared_ptr<Renderable> &renderable, const f32 Distance);
		// The usual further level: the component's own model with this share
		// of its triangles (SimplifiedModel), in its own materials, drawn out
		// to `reach` metres. Only where the nearest level is a Model read from
		// a file; returns whether it took.
		bool AddSimplifiedLOD(const f32 ratio, const f32 reach = 1e9f);
		// Bones that bend its shape after it was made - a body dented, crushed, buckled - for a model made without a
		// skeleton. SetDeformBones binds every vertex of its meshes (every level of detail, and its shadow's) to the nearest
		// four of `points` (in their own space) within `radius`, once - a geometry shared with another component that bound
		// the same is bound once. SetDeformBoneMoves then places each bone: moved by `move` and turned by `turn` (an axis
		// times an angle, radians) about its own point; the GPU skins the meshes as it does a skeleton's, their normals
		// turned with them. A mesh none of whose bones moved is drawn as it was made, at no cost. ClearDeformBoneMoves puts
		// them all back.
		void SetDeformBones(const std::vector<Vec3> &points, const f32 radius);
		void SetDeformBoneMoves(const std::vector<Vec3> &move, const std::vector<Vec3> &turn);
		// A blow on its bones: those within `radius` across `direction` (unit, into the shape) of `centre` pushed along it
		// by `depth` - all of it at the centre and in front of it, less and less to `reach` behind (a crumple zone);
		// pushed out sideways and up by `buckle` (a share of depth) where the push runs out, and each turned as the push
		// bends the shape round it plus `crumple` radians a metre pushed about an axis of its own (folds). Added to what
		// it had; the GPU's skin then follows. Returns how many bones moved.
		uint32 PushDeformBones(const Vec3 &centre, const Vec3 &direction, const f32 depth, const f32 radius, const f32 reach, const f32 buckle, const f32 crumple);
		// How far each bone gives, 0 (rigid) .. 1 (soft) - what is built to hold among what is built to crush: a car's cabin
		// between its two ends. CrushDeformBones' alone; none given: all soft
		void SetDeformBoneStrength(const std::vector<f32> &gives) { deformGives = gives; }
		// A crash, as sheet metal takes it: what is within `radius` across `direction` of `centre` pushed along it by
		// `depth` - flat over the middle of it, as against a wall, eased at the edges - and less and less to `reach`
		// behind; there folded, in creases `fold` metres apart that run right across it, out and in by turns, `height`
		// (a share of the depth) high. Nothing random: neighbours move together, a panel stays a panel. Each bone by how
		// much it gives, no further than `most` in all however often it is struck. Returns how many moved.
		uint32 CrushDeformBones(const Vec3 &centre, const Vec3 &direction, const f32 depth, const f32 radius, const f32 reach, const f32 fold, const f32 height, const f32 most);
		// What does not crush among it - a car's wheels: boxes (centre, half size) that CrushDeformBones' blows push whole, by
		// `give` of the push and no further than `most`, that the shape folds against and does not go through, and that what
		// is close round them goes with. DeformSolidMove: how far one has been pushed. ClearDeformBoneMoves puts them back
		struct DeformSolid { Vec3 centre, half; f32 give = 0.4f, most = 0.16f; Vec3 move; };
		void SetDeformSolids(const std::vector<DeformSolid> &solids) { deformSolids = solids; }
		Vec3 DeformSolidMove(const uint32 i) const { return i < deformSolids.size() ? deformSolids[i].move : Vec3(); }
		// Where a point of its meshes' own space is now - the bones' moves at it, as its vertices there are (a lamp, an
		// exhaust's flame on a bent body)
		Vec3 DeformPoint(const Vec3 &p) const;
		void ClearDeformBoneMoves();
		uint32 GetDeformBoneCount() const { return (uint32)deformBones.size(); }
		// Levels of detail nobody had to ask for. A model of some weight (not
		// one that is skinned) gets simplified levels by itself, taking over at
		// distances that go by how big it is in the world: half its triangles
		// from 12 radii off, a quarter from 28, a tenth from 60 - and its
		// shadow drawn with a quarter. With levels already given (a tree that
		// becomes a card far off) one simplified level is put in before them,
		// where there is room. False if the model is too light, or cannot be.
		// `worldRadius`: the model's radius as it stands in the scene; `given`:
		// where the first level it already has takes over (0: it has none).
		bool AddAutomaticLODs(const f32 worldRadius, const f32 given = 0.f);
		// The automatic levels' distances made again for this size (world units) - for a skinned
		// model, whose size is only known once it is posed: they were made from its unskinned
		// vertices', a hundred times too big for a rig in centimetres, and never switched.
		void RescaleAutomaticLODs(const f32 worldRadius);
		bool HasAutomaticLODs() const { return autoLevels != 0; }
		// (its last level an impostor ImpostorBank made - by the engine, from a cache file: not the scene's, never saved)
		bool IsAutomaticImpostorLevel(const uint32 level) const { return autoImpostorLevel >= 0 && (int32)level == autoImpostorLevel; }
		// The same, asked once for a component (by whoever lists what a scene
		// draws): the radius is the owner's own scale times the model's.
		void TryAutomaticLODs();
		// Every component whose automatic levels were still being made: given them where they are done
		// now (a renderer calls it once a frame - a kept draw list asks a component only as it comes).
		static void PollAutomaticLODs();
		// An octahedral impostor as its last level (ImpostorBank: baked by the engine, cached on disk) - any model of a
		// file, its levels made or given; past where its last mesh would have reached a few hundred metres, one quad
		void TryAutomaticImpostor();
		// The level of detail for a view that wants `level`, with the frame's other views in mind: the
		// finest any view has asked for this frame or the last. A level is one for every view - a second
		// view (an inventory's picture of the player, from under the world) chose the coarse level for
		// everything round the player, and the main view put it back: the world drawn wrong behind the
		// inventory, and every thing's meshes swapped twice a frame. `frame` tells one frame from the next
		// (the scene's update time).
		uint32 LevelForViews(const uint32 level, const f64 frame)
		{
			if (frame != lodViewsFrame) { lodWantBefore = lodWantNow; lodWantNow = level; lodViewsFrame = frame; }
			else if (level < lodWantNow) lodWantNow = level;
			return lodWantNow < lodWantBefore ? lodWantNow : lodWantBefore;
		}
		// Whether automatic levels are made at all (on unless said: read when a
		// scene is loaded), and whether those made are used (to compare).
		static void SetAutoLOD(const bool on);
		static bool GetAutoLOD();
		static void SetAutoLODInUse(const bool on);
		// Static batching: `parent`'s plain children - each a shape (a Primitive's geometry: a box, a card...) with one
		// rendering component and nothing else, no children, levels, bones or instances - baked into one mesh per material
		// in the parent's space, on one child "Merged", and the children taken away. What a renderer walks each frame is
		// its components: a window's frame of eight boxes was eight (an island's windows, 6600 of the 16700 there were).
		// Returns how many children it merged. Not for children that move on their own or are reached by name later.
		static uint32 MergeChildMeshes(GameObject* parent);
		// The same over many objects' children into one mesh a material on `target` - each placed by where it is in the
		// world: what is repeated across a town (its lamps) one object and a draw or two. Drawn whenever any of it is in
		// view, so a town's, not an island's. Not for children that move, or are reached by name later.
		// keep: the sources' children left where they are - sources kept out of the scene, the merged mesh made again from
		// them when one goes (a window's frame, gone with its glass: its square's frames merged again without it)
		static uint32 MergeMeshesInto(GameObject* target, const std::vector<GameObject*> &sources, const bool keep = false);
		// The same by squares of the ground (cellSize metres, 128 if not said): `sources` sorted by where they stand, one
		// merged object a square under `parent` - repeated props a draw or two an area, a square out of view not drawn.
		static uint32 MergeMeshesByCell(GameObject* parent, const std::vector<GameObject*> &sources, const f32 cellSize);
		static void SetLODDistanceScale(const f32 scale);
		// Seconds a change of level takes: both levels drawn meanwhile, the one dissolving into the
		// other (0: they switch at once, as before). 0.25 s by default.
		static void SetLODCrossfade(const f32 seconds);
		static f32 GetLODCrossfade();
		// Whether a change of level is being drawn, and moving it on (by the renderer, every frame).
		bool IsLODFading() const { return lodFadeFrom >= 0; }
		void StepLODFade();
		static f32 GetLODDistanceScale();
		static bool GetAutoLODInUse();
		// A last level with nothing in it: beyond the reach of the level
		// before, the component is not drawn (and casts nothing). For the
		// many small things of a scene that nobody can see from far off.
		void AddHiddenLOD();
		// Whether level `lod` (1 and up) was added that way.
		bool LODUsesOwnMaterials(const uint32 lod) const { return lod < lodOwnMaterials.size() && lodOwnMaterials[lod]; }
		// Back to the nearest level alone (an editor rebuilding the list).
		void ClearLODs();

		virtual ~RenderingComponent();
		virtual bool ChangesWhatIsDrawn() const { return true; }
		virtual void SayDrawnChanged();
		void SayLevelsChanged();

		// What is drawn into shadow maps in place of this component's own
		// meshes while its nearest level of detail is the one in use: a
		// shadow shows an outline, and the outline of a tree is not four
		// thousand triangles. Its sub-meshes are drawn with the materials of
		// the component's own, in order (so a cut-out still cuts out). Not for
		// skinned meshes. An empty pointer goes back to casting itself.
		// Within three times the component's size it casts itself after all
		// (up close the outline shows); `from` (metres, >= 0) says from where
		// instead - 0 for a component whose size is not one thing's, like a
		// block of instanced plants tens of metres across.
		void SetShadowRenderable(const std::shared_ptr<Renderable> &renderable, const f32 from = -1.f);
		const std::shared_ptr<Renderable> &GetShadowRenderable() const { return shadowRenderable; }
		const std::vector<RenderingMesh*> &GetShadowMeshes() const { return shadowMeshes; }
		// Whether the eye is too near for the shadow's own mesh to stand in:
		// a model with a quarter of the triangles does not lie where the
		// model does, and close to, where it lies outside, it throws shadow
		// onto the model itself - dark triangles beside a nose under a spot
		// light. Within three times the model's size the model casts its own
		// shadow. Only where the distance is known (a component with levels
		// of detail, which is every one the engine gave a shadow mesh to by
		// itself); one without is as it was.
		bool ShadowMeshTooNear() const { return LOD && LastLodDistance < shadowMeshFromSQR; }
		// Past this many metres from the camera it casts no shadow (0: always casts). For small
		// things in their dozens - people, props - whose shadows nobody sees from down the street
		// and whose casting is most of the shadow pass. Known where the distance is: a component
		// with levels of detail (the engine gives every model those); one without always casts.
		void SetShadowDistance(const f32 metres) { shadowDistanceSQR = metres > 0.f ? metres * metres : 0.f; }
		f32 GetShadowDistance() const { return shadowDistanceSQR > 0.f ? std::sqrt(shadowDistanceSQR) : 0.f; }
		bool ShadowTooFar() const { return shadowDistanceSQR > 0.f && LOD && LastLodDistance > shadowDistanceSQR; }
		// The usual way to ask for one: the component's own model with this
		// share of its triangles (SimplifiedModel), 0.25 for a quarter. 0 or 1
		// goes back to casting itself. Only where the nearest level is a Model
		// read from a file; returns whether it took.
		bool SetShadowDetail(const f32 ratio);
		f32 GetShadowDetail() const { return shadowDetail; }

		virtual void Register(SceneGraph* Scene);
		virtual void Init() {}
		// Advances the active texture animation and puts its current frame on
		// the material. Both halves were missing: TextureAnimation::Update()
		// existed but nothing called it, and nothing applied the resulting
		// frame anywhere - so a sprite animation held correct playback state
		// and never actually animated. The timer is absolute (the scene's,
		// not a delta), which is what TextureAnimation::Update() expects and
		// is what makes calling it from several components idempotent.
		virtual void Update(const f64 time = 0);
		// (only while an animation is bound to it: see Update())
		// (one posed only while it is seen - SetAnimateWhenUnseen(false) - and switched off: neither posed nor walked)
		virtual bool NeedsUpdate() const { return (activeSkeletonAnimation != NULL || activeTextureAnimation != NULL) && (active || animateWhenUnseen); }
		virtual void Destroy() {}
		virtual void Unregister(SceneGraph* Scene);

		virtual uint32 GetComponentType() const { return ComponentType::RenderingComponent; }

		// See RenderLayer above. World unless something moves it.
		void SetRenderLayer(const uint32 layer) { if (renderLayer != layer) RenderState::Touch(); renderLayer = layer; }
		uint32 GetRenderLayer() const { return renderLayer; }

		// Draw order among see-through meshes: a higher one is drawn over
		// every lower one, whatever their depths. Zero unless something says
		// otherwise, and among equals depth decides as it always did. This is
		// how a 2D scene says "the marker is over the player is over the
		// level" without parking things at invented z values. Opaque meshes
		// write depth and do not need it.
		void SetSortOrder(const int32 order) { sortOrder = order; }
		int32 GetSortOrder() const { return sortOrder; }
		// (its automatic levels or impostor still to be tried this frame - TryAutomaticLODs/TryAutomaticImpostor: what a
		// renderer does on one thread; once both are settled, the rest of its level's choice reads only)
		bool NeedsAutomaticTry() const { return (!HasLOD() && !(autoLodTried && !autoLodWaiting)) || !autoImpostorTried; }
		// Not drawn inside the screen's lens (RenderGlobals::ScreenLens) while there is one: a gun held up to a scope
		// looked through with the view zoomed - its tube round the glass, and nothing of it seen through the glass
		void SetScreenLensCut(const bool on) { screenLensCut = on; }
		bool GetScreenLensCut() const { return screenLensCut; }
		bool screenLensCut = false;
		// Its own turning left out of its move on screen (motion blur, the temporal resolve): it moves as its object's place
		// does. For what turns fast and has its blur in its own look - a wheel, a propeller: a turn of tens of degrees a frame,
		// blurred along straight lines, is a halo round it, and what passes behind takes its colour.
		void SetSpinBlur(const bool on) { spinBlur = on; }
		bool GetSpinBlur() const { return spinBlur; }
		bool spinBlur = true;
	protected:
		bool lightsPerGeometry = false;
	public:

		// Which lights reach it is asked of each of its geometries, by that
		// geometry's own bounds, where it is otherwise asked once of the
		// whole object. For one object that is many places at once - a tile
		// map's chunks, a batch of sprites cut into cells: a level a hundred
		// units long, asked as one thing, is lit by the four lights nearest
		// its middle and by none of the others.
		void SetLightsPerGeometry(const bool on) { lightsPerGeometry = on; }
		bool LightsPerGeometry() const { return lightsPerGeometry; }

		void SetCullingGeometry(const uint32 Geometry);
		void EnableCullTest() { const bool was = cullTest; cullTest = true; if (!was) SayDrawnChanged(); }
		void DisableCullTest() { const bool was = cullTest; cullTest = false; if (was) SayDrawnChanged(); }
		bool IsCullTesting() { return cullTest; }

		// A skinned mesh nobody is drawing need not be posed. Off by default
		// (SetAnimateWhenUnseen(false) asks for it): the clips keep their
		// time - they are read off the clock - but the bones stay where they
		// were until a renderer draws the mesh again, in any pass, shadows
		// included. What reads the bones meanwhile reads that pose; the frame
		// it comes back into view is drawn in it too, and the next is right.
		void SetAnimateWhenUnseen(const bool animate) { animateWhenUnseen = animate; }
		bool IsAnimatingWhenUnseen() const { return animateWhenUnseen; }
		// Drawn in one of the last few frames (a renderer says so: MarkSeen).
		bool WasSeenRecently() const { return (uint32)(SeenEpoch.load(std::memory_order_relaxed) - lastSeenEpoch.load(std::memory_order_relaxed)) <= 8u; }
		// (said by whoever draws it - which may be two threads at once: a pass recorded beside the frame)
		void MarkSeen() { lastSeenEpoch.store(SeenEpoch.load(std::memory_order_relaxed), std::memory_order_relaxed); }
		// Counted up once for every scene update.
		static std::atomic<uint32> SeenEpoch;

		void EnableCastShadows();
		void DisableCastShadows();
		bool IsCastingShadows();

		Renderable* GetRenderable() { return renderable.get(); }
		// (whether that is terrain: asked of every mesh in every shadow pass, so known once, where it is set)
		bool IsHeightfield() const { return isHeightfield; }
		// The owning handle, for callers that need to build another
		// component over the same geometry (the editor's selection
		// highlight draws a second RenderingComponent on the same
		// Renderable) - GetRenderable() alone can't do that any more now
		// that the constructors take a shared_ptr.
		const std::shared_ptr<Renderable> &GetRenderableShared() const { return renderable; }

		// Attribute buffers belonging to this component rather than to the
		// geometry it draws - the per-instance transform stream, particle
		// streams, whatever AddBuffer() is handed. Deliberately not stored
		// on Renderable's IGeometry::Attributes: a Renderable is shared, so
		// two instanced components drawing the same mesh (a grass field cut
		// into one component per chunk, say) would each append their own
		// buffer to that one shared list, and every component would then
		// bind all of them to the same attribute location - last write
		// wins, and every chunk ends up drawing the last chunk's instances.
		// BindMesh() walks the geometry's attributes and then these.
		std::vector<AttributeBuffer*> ownAttributeBuffers;
		// Bumped whenever ownAttributeBuffers gains or loses a buffer. A
		// cached VAO bakes in these buffers exactly as it does the
		// geometry's, so BindMesh() folds this into the same staleness
		// check as IGeometry::buffersRevision. Without it, an emitter
		// switched to GPU simulation after it had first been drawn kept
		// drawing from the attribute buffer it had just deleted - live
		// particles, and nothing on screen.
		uint32 ownBuffersRevision = 0;
		// Geometries this component was given copies of, its own (Dent(): a dent is this object's, not
		// every one drawn from the same model file)
		std::vector<std::unique_ptr<ModelGeometry> > ownGeometries;
		std::vector<std::pair<RenderingMesh*, IGeometry*> > ownOriginals;   // (each mesh given its own, and what it had)
		std::vector<std::unique_ptr<ModelGeometry> > retiredGeometries;
		std::map<std::string, f32> morphWeights;
		void ApplyMorphs(RenderingMesh* m);

		// Get Model Skeleton
		const std::map<StringID, Bone> &GetSkeleton() const { return skeleton; }

		// Builds a skeleton on this component directly, instead of inheriting
		// one from the Renderable at construction. That was the only way a rig
		// could exist, so a skeleton required an imported rigged model - which
		// makes authoring a 2D rig in the editor impossible, since there is no
		// model to import. Everything downstream reads
		// SkeletonAnimationInstance's copy of this map, so poses, clips,
		// layers, blending and the IK solver all work from an authored
		// skeleton exactly as from a loaded one. Bones with no vertex weights
		// simply skin nothing, which is what a cutout 2D rig wants.
		//
		// `bones` must be in id order (bones[i].self == i), matching what the
		// instance assumes when it indexes by Bone::self.
		void SetSkeleton(const std::vector<Bone> &bones);

		// A clip to start when the game starts. Stored here rather than acted
		// on at load, because a scene being *authored* must not have its rig
		// driven out from under the pose you are editing - the editor starts
		// it at play, the player at startup, and both go through
		// StartAutoPlayInScene() below.
		const std::string &GetAutoPlayClip() const { return autoPlayClip; }
		void SetAutoPlayClip(const std::string &c) { autoPlayClip = c; }

		// ---- cutout parts (see SpriteRig2D.h) ----------------------------
		// The sprites that make up a 2D character. Part i is mesh i, and each
		// mesh's Pivot is driven from its bone every frame - which is what
		// makes a whole character ONE object instead of a GameObject per limb.
		const std::vector<SpritePart2D> &GetSpriteParts2D() const { return spriteParts2D; }
		void SetSpriteParts2D(const std::vector<SpritePart2D> &p) { spriteParts2D = p; }
		bool HasSpriteParts2D() const { return !spriteParts2D.empty(); }
		// Writes each part's bone transform into its mesh's Pivot. Called from
		// Update(); exposed so the editor can refresh after posing without
		// waiting for the next scene update.
		void RefreshSpriteParts2D();
		// Bounds of the parts as actually DRAWN - each quad placed by its
		// bone - on the XY plane, in the component's own space.
		//
		// Framing a character on its bones is not the same thing and looks
		// wrong: the artwork routinely reaches well past the skeleton (a head
		// sits above the topmost joint, a cape past the spine), so a viewport
		// framed on joints shows a close-up of somebody's chest. Returns false
		// when there are no parts to measure.
		bool GetSpriteParts2DBounds(Vec2 &outMin, Vec2 &outMax) const;
		// Replaces this component's geometry with one quad per part, each with
		// its own texture, and remembers the parts. Rebuilds in place so a rig
		// can be re-authored (a part added, a texture swapped) without
		// destroying and recreating the component - which would drop the
		// skeleton, the clips and every reference to it.
		void SetSpriteRig2D(const std::vector<SpritePart2D> &parts,
			const std::function<std::string(const std::string&)> &resolve);

		// Replaces this component's geometry wholesale with a renderable built
		// at run time, one material per geometry (short lists leave the rest
		// materialless). The shared half of SetSpriteRig2D, extracted when
		// TileMap2D became the second generator of run-time geometry: the
		// unregister/rebuild/re-register dance below is subtle enough that
		// two copies of it would drift.
		//
		// Safe on a registered component - the scene's render list holds raw
		// RenderingMesh* and nothing else removes them, so this takes the
		// component off the list before deleting any mesh and puts it back
		// after.
		void AdoptGeneratedRenderable(const std::shared_ptr<Renderable> &built,
			const std::vector<std::shared_ptr<IMaterial> > &materials);

		// Project-relative path of the .p3d2d this character was built from,
		// or empty for a component that is not a 2D character.
		//
		// This is the ONLY thing a scene stores about a character. Its bones,
		// its artwork and its clips are the asset's, not the scene's: two
		// scenes using the same character get the same character, and there is
		// no second copy in a scene file to drift out of step with the file
		// everyone else reads.
		const std::string &GetCharacter2DPath() const { return character2DPath; }
		void SetCharacter2DPath(const std::string &p) { character2DPath = p; }
		bool IsCharacter2D() const { return !character2DPath.empty(); }

		// Keeps the SkeletonAnimation that owns this component's animation
		// instance alive for as long as the component is.
		//
		// The instance is what Update() poses the sprite parts from, and it is
		// owned by its SkeletonAnimation - so whoever built the character has
		// to hold that shared_ptr. Leaving it to the caller meant a scene
		// loaded through the Lua binding (which passes no LoadedSceneAssets)
		// dropped the last reference at the end of the load and then
		// dereferenced the freed instance on every frame after.
		//
		// void because SkeletonAnimation.h includes this header; the
		// shared_ptr carries its own deleter, so the type is only needed to
		// destroy it, not to hold it. Same reason GetActiveSkeletonAnimation()
		// returns void*.
		void KeepCharacter2DAnimation(const std::shared_ptr<void> &a) { character2DAnimation = a; }

		bool IsAutoPlayLooping() const { return autoPlayLoop; }
		void SetAutoPlayLooping(const bool l) { autoPlayLoop = l; }

		// Plays every autoplay clip in `scene`. Walks the hierarchy, not the
		// flat list - a rig parented under a layer is a child, and the flat
		// list has no children in it.
		static void StartAutoPlayInScene(SceneGraph* scene);
		// The same for one subtree - a streamed cell arriving mid-game.
		static void StartAutoPlayIn(GameObject* root);
	private:
		static void StartAutoPlayOn(const std::vector<GameObject*> &objects);
	public:
		bool HasBones() { return hasBones; }

		// Get Model's Meshes
		std::vector<RenderingMesh*> &GetMeshes(const uint32 LODLevel = 0);
		// (a level's meshes, or nothing where it has none - read only: GetMeshes makes a missing level, and must not be
		// asked from more than one thread)
		const std::vector<RenderingMesh*>* FindMeshes(const uint32 LODLevel) const
		{ std::map<uint32, std::vector<RenderingMesh*> >::const_iterator i = Meshes.find(LODLevel); return i == Meshes.end() ? nullptr : &i->second; }
		// A dent: every vertex of the nearest level within `radius` of `worldPoint` pushed by
		// `worldPush` (all of it at the point, nothing at the edge, smoothly between), its normals
		// made again from the triangles round it and its vertices sent again. Model meshes only, not
		// skinned ones. The geometry is the model's: everything drawn from the same model file takes
		// The first dent on a mesh gives this component its own copy of it: other objects drawn from
		// the same model file are untouched. Returns the vertices moved.
		uint32 Dent(const Vec3 &worldPoint, const f32 radius, const Vec3 &worldPush);

		// Morph targets (blend shapes): the names of every one the nearest level's meshes have, and
		// a weight for one by name (0 as made, 1 the full shape; any number blends) - on every mesh
		// that has a target of that name. Applied on the CPU into this object's own copy of each mesh
		// (as Dent), so it is this object's alone, and before skinning (a face that smiles and turns).
		std::vector<std::string> GetMorphTargetNames();
		void SetMorphWeight(const std::string &name, const f32 weight);
		f32 GetMorphWeight(const std::string &name) const;

		// This object's own copy of a mesh's geometry (made the first time; after that the same one),
		// for whatever changes its vertices for this object alone - a dent, morph weights, cloth.
		// A model's mesh or a primitive's (not one with vertex colours); NULL for anything else.
		ModelGeometry* OwnGeometry(RenderingMesh* m);
		// Every mesh back on the geometry it was made with - a dent, morph weights, cloth, all
		// undone (the editor's Stop: what Play did to a mesh is not the scene's).
		void RestoreOwnGeometry();
		// What it covers, in its own space, when something has moved its vertices (cloth).
		void SetBounds(const Vec3 &lo, const Vec3 &hi)
		{
			minBounds = lo; maxBounds = hi;
			BoundingSphereCenter = (lo + hi) * 0.5f;
			BoundingSphereRadius = (hi - lo).magnitude() * 0.5f;
		}

		// Get LOD Number
		const uint32 GetLODSize() const;

		// Per-LOD switch distances, parallel to Meshes' LOD keys.
		const std::vector<f32> &GetLODDistances() const { return LODDistances; }

		// Re-reads the bounds from the renderable - after its geometry was
		// rebuilt in place (a sculpted terrain tile), so culling and LOD see
		// the new extent.
		void RefreshBounds()
		{
			if (!renderable) return;
			BoundingSphereRadius = renderable->GetBoundingSphereRadius();
			BoundingSphereCenter = renderable->GetBoundingSphereCenter();
			maxBounds = renderable->GetBoundingMaxValue();
			minBounds = renderable->GetBoundingMinValue();
		}

		uint64 gatherMark = 0;     // (SceneRenderer::Gather's: listed already in this gather)
		// (a renderer's record of which level it draws this at - SceneRenderer's LodState - found without a lookup)
		void* lodRecordOwner = nullptr; void* lodRecord = nullptr; uint32 lodRecordGeneration = 0;

		// Whether any levels beyond the first were given.
		bool HasLOD() const { return LOD; }
		// The highest level of detail it has (0 with none)
		uint32 GetHighestLOD() const { return Meshes.empty() ? 0 : Meshes.rbegin()->first; }
		// Every level's renderable, level 0 first. AddLOD() now keeps them
		// alive: it used to take only their geometry pointers, so a level
		// nothing else held (a scene loaded without LoadedSceneAssets) left
		// the component drawing freed memory.
		std::vector<std::shared_ptr<Renderable> > GetLODRenderables() const
		{
			std::vector<std::shared_ptr<Renderable> > all(1, renderable);
			all.insert(all.end(), lodRenderables.begin(), lodRenderables.end());
			return all;
		}

		// The sphere (local, unscaled) a level of detail is measured from: this part's own -
		// or, when its object has other parts with levels, one round all of them, so the
		// parts change level together. Each measured from its own centre, a tree's wood
		// (its sphere low on the stem) and its leaves (up in the crown) switched at
		// different distances, and for a band of them the leaves of one level hung where
		// the other level's branches were not.
		void GetLODSphere(Vec3 &centre, f32 &radius);
		// Returns LOD level based on distance
		uint32 GetLODByDistance(const f32 Distance);
		// The level a distance (squared) asks for, worked out afresh and remembering nothing
		// (GetLODByDistance keeps the last answer: this is to hold that against).
		uint32 LevelAtDistanceSQR(const f32 Distance) const;
		// The same, and how far through its hand-over to the next level it is: 0 until the last part of the way to the
		// distance the next takes over, then up to 1 at it (a crossfade: the two drawn dithered, one out, one in)
		f32 LevelFadeAtDistanceSQR(const f32 Distance, uint32 &level) const;
		// Squared distance from a point to its level-of-detail sphere (scaled; 0 inside it) - what a level is chosen by.
		// To its centre or its origin, a camera standing on a terrain tile (its origin a corner) got a coarse level
		f32 LODDistanceSQR(const Vec3 &from, const Vec3 &ownerPosition, const Vec3 &ownerScale);
		const std::vector<RenderingMesh*>* MeshesOfLevel(const uint32 level) const { std::map<uint32, std::vector<RenderingMesh*> >::const_iterator i = Meshes.find(level); return i != Meshes.end() ? &i->second : NULL; }
		size_t MeshesAtLevel(const uint32 level) const { std::map<uint32, std::vector<RenderingMesh*> >::const_iterator i = Meshes.find(level); return i != Meshes.end() ? i->second.size() : 0; }
		// The level whose meshes the scene lists now.
		uint32 GetLODInUse() const { return LodInUse; }

		// Update Rendering Meshes Based on LOD
		void UpdateLOD(const uint32 lod, const bool instant = false);

		// Get Rendering Components
		static std::vector<IComponent*> &GetComponents();

		// Get Global Meshes
		static std::vector<RenderingMesh*> &GetRenderingMeshes(SceneGraph* scene);

		// Get Sorted Global Meshes
		static std::vector<RenderingMesh*> &GetRenderingMeshesSorted(SceneGraph* scene);

		// Get Global Meshes
		static std::vector<RenderingComponent*> &GetRenderingComponents(SceneGraph* scene);

		bool IsInstanced() { return isInstanced;  }

		// Real back-reference to whichever SkeletonAnimationInstance is
		// currently driving this component's skeleton - didn't exist
		// before (SkeletonAnimationInstance's constructor reads a
		// RenderingComponent's skeleton/meshes but never wrote anything
		// back), so nothing could ever ask "what animation is this mesh
		// playing" starting from the component itself; every example
		// instead keeps the instance as a sibling variable in user code.
		// Set automatically by SkeletonAnimationInstance's constructor
		// (SkeletonAnimation.cpp) - real, minimal, automatic association,
		// not a serializer-side shadow map. NULL if no skeleton animation
		// has ever been created against this component.
		void SetActiveSkeletonAnimation(void* instance);

		// Skeletons posed on every core. A scene, before it walks its objects,
		// poses at once - one job each - every component of its own that the
		// last walk reached and found animated; the walk then passes those
		// over and poses by itself only what is new to it. The poses are the
		// same ones (a clip is sampled at the scene's time, whoever asks). What
		// differs: they are made before the walk, where each was made when the
		// walk came to its object - a script component that starts a clip on
		// ANOTHER object during the walk sees it take hold a frame later than
		// it might have. One whose pose is finished by code of its own
		// (SkeletonAnimationInstance::AddPoseModifier: IK) is left to the walk.
		static void AnimateAhead(SceneGraph* scene, const f64 time);
		static void SetParallelAnimation(const bool on);
		static bool GetParallelAnimation();
		void* GetActiveSkeletonAnimation() const { return activeSkeletonAnimation; }

		// Opt-in equivalent for texture animation - unlike skeleton
		// animation there is no constructor-time link anywhere in the
		// engine between a TextureAnimationInstance and any component/
		// material (every example manually pushes the current frame into
		// a material each Update()), so this is deliberately NOT set
		// automatically - a caller calls this once after creating the
		// instance if they want its playback state (not behavior -
		// nothing here auto-drives a material) to be capturable.
		void SetActiveTextureAnimation(void* instance) { activeTextureAnimation = instance; WakeOwner(); }
		void* GetActiveTextureAnimation() const { return activeTextureAnimation; }

	protected:

		// void* to avoid a circular #include (AnimationManager headers
		// already include this one) - callers cast back to
		// SkeletonAnimationInstance*/TextureAnimationInstance*.
		void* activeSkeletonAnimation = NULL;
		int32 animatedSlot = -1;                 // its place among the components that have a skeleton animation
		bool animatedReached = false;           // the last walk came to it and posed it (or found it posed)
		bool animatedAhead = false;             // posed ahead of this walk
		void* activeTextureAnimation = NULL;

		// Last frame index pushed onto the material, so the colormap is only
		// swapped when the frame actually changes rather than every tick.
		int32 lastAppliedTextureFrame = -1;

		std::string autoPlayClip;
		std::string character2DPath;
		std::shared_ptr<void> character2DAnimation;
		std::vector<SpritePart2D> spriteParts2D;
		std::vector<Vec2> spritePartHalfExtents;
		// What the parts' materials show now, so a clip's property tracks
		// ("sprite", "color", "visible" - see Character2DAsset.h) are only
		// pushed to a material when they change. The resolver turns a stored
		// texture path into a loadable one, as for the rig's own textures.
		std::function<std::string(const std::string&)> spriteResolve2D;
		std::vector<std::string> spritePartShownTexture;
		std::vector<Vec4> spritePartShownColor;
		bool autoPlayLoop = true;

		// Save Renderable Pointer
		std::shared_ptr<Renderable> renderable;
		bool isHeightfield = false;
		std::vector<std::shared_ptr<Renderable> > lodRenderables;
		std::vector<bool> lodOwnMaterials;      // by level; level 0 is false
		uint32 autoLevels = 0;                  // how many levels AddAutomaticLODs made (they are the first after level 0)
		f32 autoLodRadius = 0.f;                // the size (world) those levels' distances were made for
		bool autoLodTried = false;
		f64 lodViewsFrame = -1.0;
		uint32 lodWantNow = 0xFFFFFFFFu, lodWantBefore = 0xFFFFFFFFu;
		bool autoLodWaiting = false;            // (its levels being made: asked again each frame - PollAutomaticLODs)
		int32 autoImpostorLevel = -1;     // (the level ImpostorBank's impostor was given, -1 none)
		bool autoImpostorTried = false, autoImpostorWaiting = false;     // (its impostor: asked for, being baked)
		uint32 autoLodSeen = 0;                 // the state of SetAutoLODInUse the level in use was picked under
		std::shared_ptr<Renderable> shadowRenderable;
		std::vector<RenderingMesh*> shadowMeshes;
		f32 shadowDetail = 0.f;
		f32 shadowMeshFromSQR = 0.f;
		f32 shadowDistanceSQR = 0.f;            // see SetShadowDistance()            // see ShadowMeshTooNear(): the square of the distance it stands in from

		// Casting Shadows
		bool isCastingShadows = true;

		// List of Meshes of this Model
		std::map< uint32, std::vector<RenderingMesh*> > Meshes;
		// (Deform: each geometry's positions as they were before its first push)
		// (Deform, the cage: each geometry's shape as made, what Deform added to each vertex, and its box as made)
		// (SetDeformBones: the bones, and for each geometry bound the bones its own bone numbers are)
		std::vector<Vec3> deformBones, deformMove, deformTurn, deformCrumple;
		std::vector<f32> deformGives;
		std::vector<DeformSolid> deformSolids;
		Vec3 AgainstDeformSolids(const Vec3 &P, const Vec3 &d) const;
		void TurnDeformBones(const std::vector<uint32> &pushed);
		RenderingMesh* deformPalette = NULL;     // (every bone's matrix, one palette its posed meshes share - RenderingMesh::BonesFrom)
		std::vector<std::vector<uint32> > deformNear;     // (each bone's neighbours: its turn from how they moved)
		std::vector<Matrix> deformMatrices;
		std::vector<uint8> deformMoved;
		f32 deformRadius = 0.f, deformCell = 0.f; Vec3 deformLo, deformHi; int32 deformN[3] = { 0, 0, 0 };
		std::vector<std::vector<uint32> > deformCells;
		std::map<IGeometry*, std::vector<uint32> > deformPalettes;
		void NearestDeformBones(const f32* v, uint32* best, f32* weight) const;
		void ApplyDeformBones();
		void BindDeformMeshes();     // (the meshes not bound to the bones yet: a level of detail or a shadow made since)
		void BindNewDeformMeshes();
		std::vector<RenderingMesh*> DeformedMeshes() const;

		// Skeleton
		std::map<StringID, Bone> skeleton;

		// Bones Flag
		bool hasBones;

		// Culling Geometry
		uint32 CullingGeometry;

		// Scene
		SceneGraph* Scene;

		// LOD
		bool LOD;

		// LOD Rendered
		uint32 LodInUse;
		int32 lodFadeFrom = -1;              // the level going, while it does
		f64 lodFadeStart = 0.0;
		void FinishLODFade();
		float LastLodDistance;
		Vec3 lodSphereCentre;
		f32 lodSphereRadius = -1.f;     // < 0: not worked out
		size_t lodSphereParts = 0;      // the owner's component count it was worked out for

		//LOD Distance
		std::vector<f32> LODDistances;

		// Culling
		bool cullTest = true;
		bool animateWhenUnseen = true;
		std::atomic<uint32> lastSeenEpoch{ SeenEpoch.load() };

		// INTERNAL - Components of this Type
		static std::vector<IComponent*> Components;

		// Instacing Flag
		bool isInstanced;

		// Render layer, see RenderLayer above.
		uint32 renderLayer;

		int32 sortOrder = 0;
	};

};

#endif /* RENDERINGCOMPONENT_H */
