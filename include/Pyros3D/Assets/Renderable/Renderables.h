//============================================================================
// Name        : Renderables.h
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : Renderables
//============================================================================

#ifndef RENDERABLES_H
#define RENDERABLES_H

#include <atomic>
#include <Pyros3D/Ext/StringIDs/StringID.hpp>
#include <Pyros3D/Core/Math/Math.h>
#include <Pyros3D/Core/Buffers/GeometryBuffer.h>
#include <Pyros3D/Materials/GenericShaderMaterials/GenericShaderMaterial.h>
#include <Pyros3D/Utils/ModelLoaders/IModelLoader.h>
#include <Pyros3D/Other/Export.h>
#include <map>
#include <vector>
#include <list>
#include <Pyros3D/Other/Global.h>

namespace p3d {

	// Store Each Submesh Material Properties
	// .p3dm: a version 2 file and later begins with this mark and then its version (a version 1
	// file begins with its material count, which is never negative). See ModelLoader.
	static const int32 kP3DMMark = -0x50334D;       // "P3M"
	// (3: each submesh ends with its morph targets - see SubMesh::morphTargets)
	static const int32 kP3DMVersion = 4;           // (4: a material's emissive map, and so its emissive colour is to be trusted)

	struct PYROS3D_API MaterialProperties
	{
		// Material ID
		uint32 id;
		// Material Name
		std::string Name;
		// Properties
		Vec4 Color;
		Vec4 Specular;
		Vec4 Ambient;
		Vec4 Emissive;
		bool WireFrame;
		bool Twosided;
		f32 Opacity;
		f32 Shininess;
		f32 ShininessStrength;
		// textures        
		std::string colorMap;
		std::string specularMap;
		std::string normalMap;
		// PBR (glTF's metallic/roughness): .p3dm version 2 and later. A material without it keeps
		// the old diffuse/specular look; with it, it is drawn as PBR, its metal in the map's blue
		// and its roughness in the green (glTF's packing, which the shader reads as is).
		std::string metallicRoughnessMap;
		f32 Metallic = 0.f;
		f32 Roughness = 1.f;
		bool havePBR = false;
		bool haveMetallicRoughnessMap = false;
		// glTF's emissive map (version 4 and later). emissiveKept: the file is of a version that keeps it,
		// so its emissive colour means what it says - an older one's colour came without its map, and a
		// van whose white colour stood for a mostly black picture glowed white all over.
		std::string emissiveMap;
		bool haveEmissiveMap = false;
		bool emissiveKept = false;
		// flags
		bool haveColor;
		bool haveSpecular;
		bool haveAmbient;
		bool haveEmissive;
		bool haveColorMap;
		bool haveSpecularMap;
		bool haveNormalMap;
		bool haveBones;

		MaterialProperties() : haveColor(false), haveSpecular(false), haveAmbient(false), haveColorMap(false), haveEmissive(false), haveNormalMap(false), haveSpecularMap(false), Opacity(1.0f), Shininess(0.0f), ShininessStrength(0.0f), WireFrame(false), Twosided(false), haveBones(false), id(0) {}
	};

	// Vertex Attribute Struct
	struct PYROS3D_API VertexAttribute {
		// Attribute Name
		std::string Name;
		// Attribute Type
		uint32 Type;
		// Attribute Offset
		uint32 Offset;
		// Type Offset
		uint32 byteSize;
		// Attribute Data
		std::vector<uchar> Data;
		// Data Length
		uint32 DataLength;
		// Vertex Divisor
		uint32 VertexDivisor;

		VertexAttribute() {};
		// ID = -2 because 0 is the first and -1 is "not found"         
		VertexAttribute(const std::string &name, uint32 type, void* data, const uint32 &length, const uint32 vertexDivisor = 0) : Name(name), Type(type), DataLength(length), VertexDivisor(vertexDivisor)
		{
			// Copy Data
			switch (Type)
			{
			case Buffer::Attribute::Type::Float:
				byteSize = sizeof(f32);
				break;
			case Buffer::Attribute::Type::Int:
				byteSize = sizeof(int32);
				break;
			case Buffer::Attribute::Type::Short:
				byteSize = sizeof(short);
				break;
			case Buffer::Attribute::Type::Matrix:
				byteSize = sizeof(Matrix);
				break;
			case Buffer::Attribute::Type::Vec2:
				byteSize = sizeof(Vec2);
				break;
			case Buffer::Attribute::Type::Vec3:
				byteSize = sizeof(Vec3);
				break;
			case Buffer::Attribute::Type::Vec4:
				byteSize = sizeof(Vec4);
				break;
			};
			if (data != NULL)
			{
				Data.resize(DataLength*byteSize);
				memcpy(&Data[0], data, DataLength*byteSize);
			}
			else {
				Data.resize(0);
			}
		}
	};

	struct PYROS3D_API Bone;

	class PYROS3D_API AttributeArray
	{

	public:
		// Attributes List
		std::vector<VertexAttribute*> Attributes;

		// Virtual so deleting through an AttributeArray* (IGeometry::Dispose()
		// stores AttributeBuffer instances as AttributeArray*) properly runs
		// the derived destructor instead of invoking undefined behavior. Also
		// frees Attributes directly as a safety net for objects destroyed
		// without Dispose() ever being called; harmless no-op if Dispose()
		// already cleared the list.
		virtual ~AttributeArray()
		{
			for (std::vector<VertexAttribute*>::iterator k = Attributes.begin(); k != Attributes.end(); k++)
				delete *k;
		}

		void AddAttribute(const std::string &name, const uint32 &type, void* data, const uint32 &length, const uint32 vertexDivisor = 0)
		{
			VertexAttribute* v(new VertexAttribute(name, type, data, length, vertexDivisor));
			Attributes.push_back(v);
		}

		virtual void SendBuffer() {}
		// Its buffer, where its vertices are packed in one (AttributeBuffer) - its bytes and their revision
		virtual GeometryBuffer* PackedBuffer() const { return nullptr; }

		virtual void Dispose()
		{
			// Loop Through each Vertex Attribute and Delete Them
			for (std::vector<VertexAttribute*>::iterator k = Attributes.begin(); k != Attributes.end(); k++)
			{
				// Delete Vertex Attribute
				delete *k;
			}
			// Clear so a repeat Dispose(), or the destructor running after
			// Dispose() already freed these, can't double-delete them.
			Attributes.clear();
		}
	};

	// Attributes Buffer
	class PYROS3D_API AttributeBuffer : public AttributeArray {
	public:
		virtual GeometryBuffer* PackedBuffer() const { return Buffer; }
		// Buffer
		GeometryBuffer* Buffer;
		uint32 bufferType;
		uint32 bufferDraw;
		// Data
		std::vector<uchar> Data;
		// Offset
		uint32 BufferOffset;
		// Attributes Size
		uint32 attributeSize;

		// The vertices already laid out one after another as SendBuffer() would lay them (each
		// attribute in the order added, `count` of them): SendBuffer() then sends that as it is.
		// For a mesh made on a loader thread - its attributes are added with no data of their own.
		uint32 packedCount = 0;
		// Once sent, the attributes' own copies are let go: the laid-out buffer has every byte of them (a model's - each vertex was
		// kept three times: its arrays, these, the buffer). For who makes it, where nobody reads an attribute's Data after.
		bool sentOnce = false;
		// Its buffer keeps no bytes: who made it has them, and is who is asked (GeometryBuffer::KeepNoBytes)
		bool bytesElsewhere = false;
		void SetPacked(std::vector<uchar> &&packed, const uint32 count) { Data = std::move(packed); packedCount = count; }

		AttributeBuffer() : attributeSize(0), Buffer(NULL) {}
		AttributeBuffer(const uint32 &type, const uint32 &draw) : attributeSize(0), Buffer(NULL) { bufferDraw = draw; bufferType = type; }

		// Safety net for objects deleted without Dispose() ever being called
		// (e.g. RenderingInstancedComponent deletes its transform_buffer
		// directly); harmless no-op if Dispose() already freed and NULLed
		// Buffer.
		virtual ~AttributeBuffer()
		{
			delete Buffer;
		}

		virtual void SendBuffer()
		{
			uint32 offset = 0;
			uint32 count = 0;
			for (std::vector<VertexAttribute*>::iterator k = Attributes.begin(); k != Attributes.end(); k++)
			{
				(*k)->Offset = offset;
				offset += (*k)->byteSize;
				count = (*k)->DataLength;
			}
			BufferOffset = offset;

			// Nothing will draw it (see GeometryBuffer::SetHeadless): the layout is known, and neither the
			// attributes' own copies nor a laid-out one are kept.
			if (GeometryBuffer::IsHeadless())
			{
				for (std::vector<VertexAttribute*>::iterator k = Attributes.begin(); k != Attributes.end(); k++)
					std::vector<uchar>().swap((*k)->Data);
				std::vector<uchar>().swap(Data);
				packedCount = 0;
				delete Buffer;
				Buffer = new GeometryBuffer(bufferType, bufferDraw);
				Buffer->Init(NULL, BufferOffset * count);
				return;
			}

			// Already laid out (SetPacked: by whoever made the mesh, on its own thread)?
			if (!(packedCount == count && Data.size() == (size_t)BufferOffset * count))
			{
				// (sent again, the copies let go the first time: what was laid out is what there is)
				if (sentOnce && Buffer && count && Buffer->CpuData.size() == (size_t)BufferOffset * count)
				{
					bool gone = false; for (VertexAttribute* a : Attributes) gone = gone || a->Data.empty();
					if (gone) { packedCount = 0; return; }
				}
				// Resize Data
				Data.resize(BufferOffset*count);
				// Run through attributes data            
				for (uint32 l = 0; l < count; l++)
				{
					offset = BufferOffset*l;
					// Run through all attributes
					for (std::vector<VertexAttribute*>::iterator k = Attributes.begin(); k != Attributes.end(); k++)
					{
						memcpy(&Data[offset + (*k)->Offset], &(*k)->Data[(l*(*k)->byteSize)], (*k)->byteSize);
					}
				}
			}
			packedCount = 0;
			// Create Buffer
			delete Buffer;
			Buffer = new GeometryBuffer(bufferType, bufferDraw);
			// Send Buffer: handed over, not copied again (and not kept here: it was only ever read to be sent)
			Buffer->InitOwned(std::move(Data));
			Data.clear();
			if (bytesElsewhere) Buffer->KeepNoBytes();
			if (sentOnce) for (VertexAttribute* a : Attributes) std::vector<uchar>().swap(a->Data);
		}

		virtual void Dispose()
		{
			// Delete Vertex Attributes and clear the list (AttributeArray::Dispose()
			// does both). Must clear, not just delete: IGeometry::Dispose()
			// always calls Dispose() immediately followed by `delete` on this
			// object, which runs ~AttributeArray() - if Attributes still held
			// the now-deleted pointers, that would double-free them.
			AttributeArray::Dispose();
			// Delete GPU Buffer (created in SendBuffer(); NULL if never sent)
			delete Buffer;
			Buffer = NULL;
		}
	};

	// Geometry Interface Keeps Index and Attributes Buffer
	// Creates a Simple Material Properties
	class PYROS3D_API IGeometry {

	public:

		// Index Data
		std::vector<__INDEX_C_TYPE__> index;

		// Index Buffer - if is used
		GeometryBuffer* IndexBuffer;

		// Attributes Buffer
		std::vector<AttributeArray*> Attributes;

		// Bumped every time SendBuffers() hands a fresh set of GPU buffers to
		// this geometry. Anything that caches state derived from those
		// buffers' handles - the renderer's GPU copy of a mesh (SceneRenderer::MeshFor)
		// above all - has to compare this against the revision it cached at
		// and rebuild when they differ. Without it, a geometry that is
		// disposed and rebuilt in place (Text::UpdateText() is the one that
		// does this today) keeps being drawn through a VAO still pointing at
		// the freed buffers: the index count updates, because it is read
		// from CPU-side data, while the vertex data does not. The visible
		// symptom is new text drawn with the previous string's glyphs.
		uint32 buffersRevision;

		IGeometry() : IndexBuffer(NULL), buffersRevision(0) {

			// Internal ID
			ID = _InternalID++;
		}

		virtual ~IGeometry() {}

		// Never the same for two geometries, while the process lives: what a cache keyed by a geometry's address checks
		// (a new one can be made where a freed one was - the renderer's GPU meshes)
		uint32 GetInstanceID() const { return ID; }

		// Material Properties
		MaterialProperties materialProperties;

		// Virtual Methods
		virtual const std::vector<__INDEX_C_TYPE__> &GetIndexData() const = 0;
		virtual const std::vector<Vec3> &GetVertexData() const = 0;
		virtual const std::vector<Vec3> &GetNormalData() const = 0;
		virtual const f32 &GetBoundingSphereRadius() const { return BoundingSphereRadius; }
		virtual const Vec3 &GetBoundingSphereCenter() const { return BoundingSphereCenter; }
		virtual const Vec3 &GetBoundingMinValue() const { return minBounds; }
		virtual const Vec3 &GetBoundingMaxValue() const { return maxBounds; }

		virtual void CalculateBounding() = 0;

		virtual void SendBuffers()
		{
			// create and send index buffer
			IndexBuffer = new GeometryBuffer(Buffer::Type::Index, Buffer::Draw::Static);
			IndexBuffer->KeepNoBytes();     // (`index` has them: the renderer reads that)
			IndexBuffer->Init(&index[0], sizeof(__INDEX_C_TYPE__)*index.size());

			// send attribute buffers
			for (std::vector<AttributeArray*>::iterator i = Attributes.begin(); i != Attributes.end(); i++)
			{
				AttributeBuffer* bf = (AttributeBuffer*)(*i);
				bf->SendBuffer();
			}

			// New buffer handles - see buffersRevision's declaration.
			buffersRevision++;
		}

		virtual void Dispose()
		{
			// Delete Index Buffer
			delete IndexBuffer;
			IndexBuffer = NULL;
			// Loop Through Attributes Buffer and Delete Each One
			for (std::vector<AttributeArray*>::iterator i = Attributes.begin(); i != Attributes.end(); i++)
			{
				if ((*i)!=NULL) 
				{
					// Dipose Vertex Attributes
					(*i)->Dispose();
					// Delete Pointer
					delete *i;
				}
			}
			Attributes.clear();
		}

		uint32 GetInternalID() { return ID; }

		// Map Bone ID's
		std::map<int32, int32> MapBoneIDs;
		// Bone Offset Matrix
		std::map<int32, Matrix> BoneOffsetMatrix;

		// Bounds the vertices do not tell: where its vertex stage puts it is elsewhere and bigger than its vertices (an
		// ImpostorQuad - a +-1 square at the origin, drawn turned to the eye about its tree's middle, the tree's radius
		// wide). The renderer then culls it by SetStatedBounds' box and sphere, not by its vertices - by those, the GPU's
		// instance culling tested a 1.4 m sphere at each tree's foot, and a tree whose foot was below the screen went:
		// Laguna Seca's oaks "front culled"
		void SetStatedBounds(const Vec3 &lo, const Vec3 &hi, const Vec3 &centre, const f32 radius)
		{ minBounds = lo; maxBounds = hi; BoundingSphereCenter = centre; BoundingSphereRadius = radius; statedBounds = true; }
		bool HasStatedBounds() const { return statedBounds; }

	protected:

		f32 BoundingSphereRadius;
		Vec3 BoundingSphereCenter;
		Vec3 maxBounds;
		Vec3 minBounds;
		bool statedBounds = false;

		// Internal ID
		static std::atomic<uint32> _InternalID;   // (atomic: geometry is made on other threads too - automatic levels of detail)
		uint32 ID;
	};

	// Keeps the Geometry List
	class PYROS3D_API Renderable {

	public:
		
		Renderable() {}
		virtual ~Renderable()
		{
			for (std::vector<IGeometry*>::iterator i = Geometries.begin(); i != Geometries.end(); i++)
			{
				// Dispose Buffer
				(*i)->Dispose();
				// Delete Pointer
				delete (*i);
			}
		}

		// Vector of Buffers
		std::vector<IGeometry*> Geometries;

		virtual void CalculateBounding()
		{
			// Get Bounding Boxes
			for (std::vector<IGeometry*>::iterator i = Geometries.begin(); i != Geometries.end(); i++)
			{
				if (i == Geometries.begin())
				{
					maxBounds = (*i)->GetBoundingMaxValue();
					minBounds = (*i)->GetBoundingMinValue();
				}
				else {
					if ((*i)->GetBoundingMaxValue().x > maxBounds.x) maxBounds.x = (*i)->GetBoundingMaxValue().x;
					if ((*i)->GetBoundingMaxValue().y > maxBounds.y) maxBounds.y = (*i)->GetBoundingMaxValue().y;
					if ((*i)->GetBoundingMaxValue().z > maxBounds.z) maxBounds.z = (*i)->GetBoundingMaxValue().z;

					if ((*i)->GetBoundingMinValue().x < minBounds.x) minBounds.x = (*i)->GetBoundingMinValue().x;
					if ((*i)->GetBoundingMinValue().y < minBounds.y) minBounds.y = (*i)->GetBoundingMinValue().y;
					if ((*i)->GetBoundingMinValue().z < minBounds.z) minBounds.z = (*i)->GetBoundingMinValue().z;
				}
			}
			// Set Sphere Radius and Bounds — center on AABB, not origin.
			BoundingSphereCenter = (minBounds + maxBounds) * 0.5f;
			BoundingSphereRadius = maxBounds.distance(BoundingSphereCenter);
		}

		// Bounds of the Whole Model
		virtual f32 &GetBoundingSphereRadius() { return BoundingSphereRadius; }
		virtual Vec3 &GetBoundingSphereCenter() { return BoundingSphereCenter; }
		virtual Vec3 &GetBoundingMinValue() { return minBounds; }
		virtual Vec3 &GetBoundingMaxValue() { return maxBounds; }

		// Get Skeleton
		const std::map<StringID, Bone> &GetSkeleton() const { return skeleton; }

	protected:

		// Bounds of the Whole Model
		f32 BoundingSphereRadius;
		Vec3 BoundingSphereCenter;
		Vec3 maxBounds;
		Vec3 minBounds;

		// Skeleton
		std::map<StringID, Bone> skeleton;

	};
};

#endif /* RENDERABLES_H */
