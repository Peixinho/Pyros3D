//============================================================================
// Name        : IComponent
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : Component Interface
//============================================================================

#ifndef ICOMPONENT_H
#define	ICOMPONENT_H

#include <vector>
#include <Pyros3D/Rendering/RenderState.h>
#include <Pyros3D/GameObjects/GameObject.h>
#include <Pyros3D/SceneGraph/SceneGraph.h>
#include <Pyros3D/Other/Export.h>

namespace p3d {

	// Circular Dependency
	class GameObject;
	class SceneGraph;

	// Real component-type discriminator - IComponent otherwise has zero
	// RTTI, so generic code (the scene serializer) can't tell what
	// concrete type a GameObject::GetComponents() entry is without this.
	// Deliberately a non-pure virtual defaulting to Unknown (not "= 0"),
	// so no existing or future third-party IComponent subclass is forced
	// to implement it - an unrecognized component type just can't be
	// generically serialized, which is the correct, honest behavior.
	namespace ComponentType {
		enum {
			Unknown = 0,
			RenderingComponent,
			RenderingInstancedComponent,
			ParticleSystem,
			DirectionalLight,
			PointLight,
			SpotLight,
			Physics,
			Vehicle,
			LuaComponent,
			AudioSource,
			IK,
			// Screen-space UI. UIRect is the layout half (anchors, pivot,
			// offsets); UIImage/UIText are RenderingComponents, so they
			// reach the GPU through the machinery that already exists and
			// are kept out of the 3D pass by RenderLayer::UI rather than by
			// anything the world renderer has to know about.
			UICanvas,
			UIRect,
			UIImage,
			UIText,
			UIButton,
			// The rest of the widget set. All of them are UIWidgets (see
			// UIWidget.h) and reach input through the canvas the same way a
			// button does; what differs is what they do with it and which
			// child elements they drive.
			UIToggle,
			UISlider,
			UIInput,
			UIList,
			UIDropdown,
			// A menu is a tree of items rather than one control: UIMenu owns
			// the chain that is currently open, UIMenuItem is an entry in it
			// and may point at a submenu element of its own.
			UIMenu,
			UIMenuItem,
			// A dialog: shown over everything and, while it is, the only
			// thing that can be interacted with.
			UIPopup,
			// A 2D scene layer: draw order (its root's z, which is what the
			// orthographic camera a 2D scene uses sorts by anyway) and how
			// fast it scrolls relative to the camera. See Layer2D.h for why
			// it carries so little - membership, filtering and ordering all
			// already existed.
			Layer2D,
			// A Box2D rigid body. Not a Physics (Box3D) component behind
			// IPhysics: that interface is 3D throughout, and driving a 2D
			// solver through it would project every call in and back out
			// again. See Physics2D.h.
			Physics2D,
			// Blocks 2D light. Separate from Physics2D because casting a
			// shadow and being solid are different questions - see
			// Occluder2D.h.
			Occluder2D,
			// A grid of cells from one tileset, drawn as a few batched meshes
			// rather than one GameObject per cell. Holds the grid only; the
			// geometry lives on a sibling RenderingComponent. See TileMap2D.h.
			TileMap2D,
			// A terrain: one object that streams its own tiles in around
			// the viewers and draws the rest from a baked overview. See
			// TerrainComponent.h.
			Terrain,
			// A sprite: one frame of a sprite sheet, with a tint, a flip and
			// clips to play. Holds the description; the quads live on a
			// sibling RenderingComponent or in a batch. See Sprite2D.h.
			Sprite2D,
			// Merges the sprites beneath its object into one draw call per
			// run of sprites sharing a texture. See SpriteBatch2D.h.
			SpriteBatch2D,
			// Ties this object's 2D body to another's, or to the world: a
			// hinge, a rope, a rail. See Joint2D.h.
			Joint2D,
			// A shape that sprites are shown only inside (or only outside)
			// of: a window, a porthole, a health bar's fill. See SpriteMask2D.h.
			SpriteMask2D,
			// A line with width, drawn through a list of points - or laid
			// down behind a moving object as a trail. See Line2D.h.
			Line2D,
			// Words in the world, an object's own. See Text2D.h.
			Text2D,
			// An outline in the plane of the screen given depth: 2.5D ground,
			// with its collider. See Extrusion2D.h.
			Extrusion2D,
			// An animation state machine on this object's skeleton. See
			// AnimatorComponent.h.
			Animator,
			// The mesh this object renders, simulated as cloth. See ClothComponent.h.
			Cloth,
			// Walks its object to a destination on the scene's navigation mesh. See NavAgentComponent.h.
			NavAgent,
			// A kinematic capsule walking through the physics world. See CharacterController.h.
			CharacterController,
			// What its box looks like from inside, for what shines there. See ReflectionProbes.h.
			ReflectionProbe,
			// One property of its object eased to a value with the game. See TweenComponent.h.
			Tween
		};
	}

	// Exported like the components made from it: MSVC wants every base of an exported class
	// exported too (C4275), and without it the DLL came to export three of these inline members
	// that the editor also compiled itself - LNK2005 on Windows only, from the Cloth commit on.
	class PYROS3D_API IComponent {

		friend class GameObject;

	public:

		// Bounds start at a degenerate box on the origin, NOT uninitialised.
		//
		// Only RenderingComponent ever assigns them (from its renderable).
		// Every other component type - lights, physics, particles, audio, UI,
		// the 2D components - keeps whatever they start as, and
		// GameObject::Add()/RefreshComponentBounds() merge EVERY component's
		// bounds into the owner's, which is the box CullingBoxTest then tests.
		// So a component carrying no geometry of its own (Layer2D, Physics2D,
		// Occluder2D, TileMap2D) was merging whatever happened to be in that
		// memory into the box its object gets culled by. Worse for the
		// radius: the first component in the list is copied verbatim rather
		// than max'd, so one unset value becomes the object's bounding sphere
		// outright, and a NaN there reaches frustum culling through
		// BoundingSphereRadiusWorldSpace.
		//
		// The symptom is an object that draws or vanishes depending on where
		// the camera is, with no pattern to it, and that moves when anything
		// else in the program changes - which is why this is worth stating
		// rather than leaving to look like ordinary field initialisation.
		//
		// Zero is conservative in the safe direction: it can only pull an
		// object's box towards the origin, which culls less, never more.
		IComponent() { Owner = NULL; Registered = false; active = true; BoundingSphereRadius = 0.f; }
		virtual ~IComponent() {}

		virtual void Register(SceneGraph* Scene) = 0;
		virtual void Init() = 0;
		virtual void Update(const f64 time = 0) = 0;
		// Whether Update() has anything to do just now. An object none of
		// whose components do, and which is not moving, is left out of the
		// scene's walk until something changes it (GameObject::Wake): a
		// scene is mostly things that stand still. True unless a component
		// says otherwise - a class whose Update() is empty, or does nothing
		// in some state, overrides this, and anything that would make it
		// true again wakes the owner.
		virtual bool NeedsUpdate() const { return true; }
		// The owner back into the scene's walk: call when NeedsUpdate() turns true.
		void WakeOwner();
		virtual void Destroy() = 0;
		virtual void Unregister(SceneGraph* Scene) = 0;

		GameObject* GetOwner() { return Owner; }

		virtual uint32 GetComponentType() const { return ComponentType::Unknown; }

		bool IsActive() { return active; }
		void Disable() { const bool was = active; active = false; if (was && ChangesWhatIsDrawn()) SayDrawnChanged(); }
		void Enable() { const bool was = active; active = true; if (!was) { WakeOwner(); if (ChangesWhatIsDrawn()) SayDrawnChanged(); } }
		// Whether switching it on or off changes what is drawn - what a sprite
		// batch over it keeps (RenderState): a component that draws meshes, yes.
		virtual bool ChangesWhatIsDrawn() const { return false; }
		// How it is said (RenderState::Touch; RenderingComponent: only once it is in a scene).
		virtual void SayDrawnChanged() { RenderState::Touch(); }

		virtual const f32 &GetBoundingSphereRadius() const { return BoundingSphereRadius; }
		virtual const Vec3 &GetBoundingSphereCenter() const { return BoundingSphereCenter; }
		virtual const Vec3 &GetBoundingMinValue() const { return minBounds; }
		virtual const Vec3 &GetBoundingMaxValue() const { return maxBounds; }
		// The box it takes up in its owner's space, set from outside - an animated body's posed
		// box (SkeletonAnimationInstance): the sphere follows. Its owner's box is not refreshed here.
		void SetBounds(const Vec3 &min, const Vec3 &max)
		{
			minBounds = min; maxBounds = max;
			BoundingSphereCenter = (min + max) * 0.5f;
			BoundingSphereRadius = max.distance(BoundingSphereCenter);
		}

	protected:

		GameObject* Owner;

		bool Registered;

		bool active;

		// Bounds of the Component
		f32 BoundingSphereRadius;
		Vec3 BoundingSphereCenter;
		Vec3 maxBounds, minBounds;


	};

};

#endif /* ICOMPONENT_H */
