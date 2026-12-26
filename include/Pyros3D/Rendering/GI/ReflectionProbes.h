//============================================================================
// Name        : ReflectionProbes.h
// Description : What a place looks like from inside it, for what shines there.
//============================================================================

#ifndef REFLECTIONPROBES_H
#define REFLECTIONPROBES_H

#include <Pyros3D/Components/IComponent.h>
#include <Pyros3D/Core/Math/Math.h>
#include <Pyros3D/Other/Export.h>
#include <vector>

namespace p3d {

	class SceneGraph;
	class GameObject;

	// A reflection probe: the scene seen from this object's position, in every direction, kept
	// blurred for each roughness - what a metal or a polished floor inside its box reflects, where
	// the sky's reflection (EnvironmentMap) would show the sky through the ceiling. The box is the
	// room, world-aligned and centred on the object: reflections are looked up where the reflected
	// ray leaves it (box projection), so a wall is reflected where the wall is and not at infinity,
	// and a surface takes the probe in full inside the box, fading out over `blend` metres at its
	// faces. Several probes may overlap; a pixel takes the smallest box it is inside.
	//
	// Captured, not live: when the scene has loaded and whenever Capture() is asked for (a door
	// opened, a light switched) - the renderer sees it, a probe at a time, into its probe atlas
	// (SceneRenderer::SetReflectionProbes).
	class PYROS3D_API ReflectionProbe : public IComponent {
	public:
		ReflectionProbe();
		virtual ~ReflectionProbe();

		virtual void Register(SceneGraph* Scene);
		virtual void Init() {}
		virtual void Update(const f64 time = 0) {}
		virtual void Destroy() {}
		virtual void Unregister(SceneGraph* Scene);
		virtual uint32 GetComponentType() const { return ComponentType::ReflectionProbe; }

		// Half the box's size on each axis, metres.
		void SetExtents(const Vec3 &halfExtents);
		const Vec3 &GetExtents() const { return extents; }
		// The box's middle from the object, metres (0: on it): where it is seen from need not be the middle of what it
		// stands for - a probe carried over a car sees from above its roof, its box's floor the road under it, so what
		// lies on the road is reflected where it lies
		void SetBoxOffset(const Vec3 &offset) { boxOffset = offset; }
		const Vec3 &GetBoxOffset() const { return boxOffset; }
		// Only for what mirrors - lacquer, glass, metal - and in full down to the box's floor: a probe carried along with
		// a car, for the cars on the road and not the road, which rises and falls through the box
		void SetMirrorsOnly(const bool on) { mirrorsOnly = on; }
		bool GetMirrorsOnly() const { return mirrorsOnly; }
		void SetBlend(const f32 metres) { blend = metres > 0.f ? metres : 0.f; }
		f32 GetBlend() const { return blend; }

		// Live: seen again as soon as it has been seen, a view a frame - a probe carried along (a car's surroundings for
		// its paint, six frames old at most), not a room's, seen once. And how near it starts to see: what stands
		// within this of it is not in its picture - the car that carries it, with the probe a little above its roof
		void SetLive(const bool on) { live = on; }
		bool IsLive() const { return live; }
		void SetNear(const f32 metres) { nearZ = metres > 0.01f ? metres : 0.01f; }
		f32 GetNear() const { return nearZ; }
		// Not in its picture: this object and all it carries - the car a live probe rides with, which would lie across its
		// own reflection of the road, and slide over it as the car leaves the place it was seen from. (Kept as who they
		// are, never looked into: one destroyed since is nobody)
		void LeaveOut(const GameObject* object) { if (object) leftOut.push_back(object); }
		void LeaveNothingOut() { leftOut.clear(); }
		const std::vector<const GameObject*> &GetLeftOut() const { return leftOut; }

		// See it again
		void Capture() { captureRevision++; }
		// (the renderer sees it again whenever this changes - Capture() asked for it)
		uint32 GetCaptureRevision() const { return captureRevision; }
		SceneGraph* GetScene() const { return scene; }

	private:
		friend class ReflectionProbes;
		SceneGraph* scene;
		Vec3 extents, boxOffset = Vec3(0.f, 0.f, 0.f);
		f32 blend;
		uint32 captureRevision = 1;
		bool mirrorsOnly = false;
		bool live = false; f32 nearZ = 0.05f;
		std::vector<const GameObject*> leftOut;
	};

	// Every probe of the process
	class PYROS3D_API ReflectionProbes {
	public:
		// Every probe of this scene seen again (NULL: of every scene).
		static void CaptureAll(SceneGraph* scene);
		// The probes registered in this scene (NULL: in every scene)
		static uint32 Count(SceneGraph* scene = NULL);
		// Every probe registered in a scene (the renderer sees them, into an atlas of its own)
		static const std::vector<ReflectionProbe*>& All();

	private:
		friend class ReflectionProbe;
		static void Add(ReflectionProbe* p);
		static void Remove(ReflectionProbe* p);
	};
}

#endif /* REFLECTIONPROBES_H */
