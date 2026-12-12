//============================================================================
// Name        : GameObject.cpp
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : GameObject
//============================================================================

#include <Pyros3D/GameObjects/GameObject.h>
#include <Pyros3D/Rendering/Components/Rendering/RenderingComponent.h>
#include <Pyros3D/Rendering/RenderState.h>
#include <Pyros3D/Ext/StringIDs/StringID.hpp>
#include <cstring>
#include <cmath>
#include <memory>
#include <atomic>
#include <vector>
#include <cstdlib>
#include <mutex>
#include <typeinfo>

namespace p3d {

	// The sphere round two: an object's is the one round all its components'. (It was the
	// largest component's own, so an object whose parts are in different places - a palm,
	// its stem below and its fronds above - was culled by the larger part's sphere alone,
	// and went from the picture when that part left the view with the rest still in it.)
	static bool MergeBoundingSphere(Vec3 &centre, f32 &radius, const Vec3 &c2, const f32 r2)
	{
		if (r2 <= 0.f) return false;
		if (radius <= 0.f) { centre = c2; radius = r2; return true; }
		const f32 d = centre.distance(c2);
		if (d + r2 <= radius) return false;                         // already inside
		if (d + radius <= r2) { centre = c2; radius = r2; return true; }
		const f32 merged = (d + radius + r2) * 0.5f;
		centre = centre + (c2 - centre) * ((merged - radius) / d);
		radius = merged;
		return true;
	}


	GameObject::GameObject(bool isStatic)
	{
		// Static
		this->isStatic = isStatic;

		// Set Default Flags
		_IsLookingAtGameObject = false;
		_IsLookingAtPosition = false;
		_IsDirty = false;
		_IsUsingCustomMatrix = false;
		_Scale = Vec3(1.f, 1.f, 1.f);
		_HaveOwner = false;
		_ComponentsChanged = false;
		Scene = NULL;
		// The two pointers those flags describe. Only the flags were being
		// set, which left both pointers holding whatever the allocator had
		// in that memory, and every reader that consults the pointer rather
		// than its flag walked straight into it.
		//
		// FindScene() is one such reader: it follows _Owner upwards without
		// ever asking _HaveOwner, so an object that was never parented and
		// never added to a scene - Scene NULL, _Owner garbage - sent it into
		// that garbage on the first step.
		_Owner = NULL;
		_IsLookingAtGameObjectPTR = NULL;
	}

	// Destructor
	namespace {
		std::mutex g_forDrawMutex;
		std::vector<GameObject*> g_forDraw;
		void ForgetForDraw(GameObject* go, const int32 slot)
		{
			if (slot < 0) return;
			std::lock_guard<std::mutex> lock(g_forDrawMutex);
			if ((size_t)slot < g_forDraw.size() && g_forDraw[slot] == go) g_forDraw[slot] = NULL;
		}
	}
	static std::atomic<uint64> g_treeVersion(1);
	uint64 GameObject::TreeVersion() { return g_treeVersion.load(); }
	void GameObject::TreeChanged() { g_treeVersion.fetch_add(1); }

	GameObject::~GameObject()
	{
		// (only one that was in a tree: a scratch object made on the stack to draw with - every frame, by
		// the renderer - is in no list, and made every kept list stale each frame)
		if (_HaveOwner || !_Childs.empty() || Scene != NULL) TreeChanged();
		ForgetForDraw(this, _DrawSlot);
		if (_WatchScene) _WatchScene->_NoteLeft(this);
		// Orphan the children before they are released.
		//
		// _Owner is a raw back-pointer, and a child can outlive its parent:
		// _Childs holds shared_ptrs, but so do the editor's SceneObject
		// registry and any handle a script is still holding, so dropping
		// this object's references does not necessarily destroy them.
		// FindScene() walks _Owner upwards from whatever node it is given,
		// so one child left pointing at a freed parent turns the next
		// component teardown into a walk through whatever the allocator has
		// since put in that memory.
		//
		// That is not hypothetical: it crashed Stop Play on Windows, inside
		// GameObject::Remove() -> FindScene(), reading `Scene` at +0x200
		// from a recycled parent block whose _Owner field had become
		// 0x2ddc00002ddc. macOS survived it only because the freed page
		// happened to stay mapped and readable.
		//
		// Done here rather than left to the caller because destruction is
		// the one path with no caller to do it - Remove(GameObject*) already
		// clears both fields on an explicit detach.
		for (size_t i = 0; i < _Childs.size(); i++)
			if (_Childs[i])
			{
				_Childs[i]->_Owner = NULL;
				_Childs[i]->_HaveOwner = false;
			}

		// And the components, for exactly the same reason and from exactly
		// the same kind of holder. IComponent::Owner is the other raw
		// back-pointer in this object, set by Add() and cleared by
		// Remove(IComponent*), with destruction again the one path that
		// cleared nothing.
		//
		// This is the one the editor actually walks into.
		// SceneObjects::DestroySceneObject() does:
		//
		//     if (component != NULL && component->GetOwner() != NULL)
		//         component->GetOwner()->Remove(component);
		//
		// so a component still holding a dead owner does not merely carry a
		// stale pointer, it is *called through*. Remove() then runs
		// FindScene() on freed memory - reading `Scene` at +0x200 and, when
		// that is null, `_Owner` at +0x1d0 - which is the Stop Play crash on
		// Windows. Cleared here, GetOwner() answers NULL and that whole
		// branch is skipped.
		for (size_t i = 0; i < Components.size(); i++)
			if (Components[i]) Components[i]->Owner = NULL;

		// The look-at link, from both directions. Anyone aimed at this object
		// is about to be holding a dead pointer that UpdateTransformation()
		// dereferences every frame, and this object may itself be named in
		// someone else's watcher list.
		for (size_t i = 0; i < _LookedAtBy.size(); i++)
			if (_LookedAtBy[i] != NULL)
			{
				_LookedAtBy[i]->_IsLookingAtGameObject = false;
				_LookedAtBy[i]->_IsLookingAtGameObjectPTR = NULL;
			}
		_LookedAtBy.clear();
		StopLookingAtGameObject();
	}

	// Virtual Function on Initialization
	void GameObject::Init() {}
	// Virtual Function To Update
	void GameObject::Update(const f64 time) {}
	bool GameObject::WantsUpdate() const { return typeid(*this) != typeid(GameObject); }
	void GameObject::Wake()
	{
		// (this one counts as busy again; those above it only need to be walked)
		_IdleFrames = 0;
		for (GameObject* g = this; g != NULL; g = g->_Owner)
		{
			if (g->_SubtreeAwake && g != this) break;
			g->_SubtreeAwake = true;
		}
	}
	void IComponent::WakeOwner() { if (Owner != NULL) Owner->Wake(); }
	namespace {
		std::mutex g_keptMutex;
		std::vector<std::shared_ptr<void> > g_kept;
		std::atomic<bool> g_keeping(false);
	}
	void GameObject::SetKeeping(const bool on) { g_keeping.store(on, std::memory_order_release); }
	void GameObject::KeepUntilDrawn(const std::shared_ptr<void> &what)
	{
		if (!what || !g_keeping.load(std::memory_order_acquire)) return;
		std::lock_guard<std::mutex> lock(g_keptMutex);
		g_kept.push_back(what);
	}
	void GameObject::ReleaseKept()
	{
		std::vector<std::shared_ptr<void> > gone;
		{
			std::lock_guard<std::mutex> lock(g_keptMutex);
			gone.swap(g_kept);
		}
		// (destroyed here, outside the lock: a thing let go of may let go of others)
	}
	uint32 GameObject::s_drawEpoch = 0;
	void GameObject::SetDrawCopies(const bool on)
	{
		static uint32 turns = 0;
		if (on == (s_drawEpoch != 0)) return;
		s_drawEpoch = on ? ++turns : 0;
	}
	void GameObject::NoteForDraw(GameObject* go)
	{
		if (!DrawCopies() || go == NULL) return;
		std::lock_guard<std::mutex> lock(g_forDrawMutex);
		if (go->_DrawSlot >= 0) return;
		go->_DrawSlot = (int32)g_forDraw.size();
		g_forDraw.push_back(go);
	}
	void GameObject::TakeDrawTransforms()
	{
		if (!DrawCopies()) return;
		std::lock_guard<std::mutex> lock(g_forDrawMutex);
		for (size_t i = 0; i < g_forDraw.size(); i++)
		{
			GameObject* go = g_forDraw[i];
			if (go == NULL) continue;
			go->_DrawWorld = go->_WorldMatrix;
			go->_DrawPrvWorld = go->_PrvWorldMatrix;
			go->_DrawScale = go->_Scale;
			go->_DrawRadius = go->BoundingSphereRadiusWorldSpace;
			go->_DrawTakenAt = s_drawEpoch;
			go->_DrawSlot = -1;
		}
		g_forDraw.clear();
		RenderingMesh::TakeDrawBones();
	}
	bool GameObject::RefreshTransformationIfChanged()
	{
		const Matrix was = _WorldMatrix;
		UpdateTransformation();
		if (std::memcmp(was.m, _WorldMatrix.m, sizeof(was.m)) == 0) return false;
		_RefreshedLate = true;
		Wake();
		return true;
	}
	// Virtual Function on Destroy
	void GameObject::Destroy() {}

	// Internal Update for Transformation
	bool GameObject::InternalUpdate()
	{
		// Update Transformation - the traversal has just updated the parent
		bool r = UpdateTransformation(0, false);

		UpdateWorldBounds();

		return r;
	}

	void GameObject::UpdateWorldBounds()
	{
		// The eight corners of the LOCAL box, each transformed once.
		//
		// This used to pre-transform min/max and then transform the corners
		// built from them again, applying the world matrix twice: the box
		// came out at T + S*T with extents scaled by S*S. Harmless at the
		// origin and at scale 1, which is why it survived - but the error
		// grows with distance, and these bounds are what the renderers'
		// frustum culling tests. A 0.6-scaled sprite at x=-14 got a box
		// centred on x=-22.4, eight units from where it actually was, so it
		// was culled and simply did not draw in the editor.
		const Matrix &W = GetWorldTransformation();
		const Vec3 &_min = minBounds;
		const Vec3 &_max = maxBounds;

		// Asked for every frame, for every object - and most of a scene has
		// not moved since the last one. The same matrix and the same local box
		// give the same answer.
		if (_BoundsKnown && std::memcmp(W.m, _BoundsFromWorld.m, sizeof(W.m)) == 0
			&& _min.x == _BoundsFromMin.x && _min.y == _BoundsFromMin.y && _min.z == _BoundsFromMin.z
			&& _max.x == _BoundsFromMax.x && _max.y == _BoundsFromMax.y && _max.z == _BoundsFromMax.z)
			return;
		_BoundsFromWorld = W; _BoundsFromMin = _min; _BoundsFromMax = _max; _BoundsKnown = true;

		Vec3 v[8];
		v[0] = W * _min;
		v[1] = W * Vec3(_min.x, _min.y, _max.z);
		v[2] = W * Vec3(_min.x, _max.y, _max.z);
		v[3] = W * _max;
		v[4] = W * Vec3(_min.x, _max.y, _min.z);
		v[5] = W * Vec3(_max.x, _min.y, _min.z);
		v[6] = W * Vec3(_max.x, _max.y, _min.z);
		v[7] = W * Vec3(_max.x, _min.y, _max.z);

		// Get new Min and Max
		Vec3 min = v[0];
		Vec3 max = v[0];
		for (uint32 i = 1; i < 8; i++)
		{
			if (v[i].x < min.x) min.x = v[i].x;
			if (v[i].y < min.y) min.y = v[i].y;
			if (v[i].z < min.z) min.z = v[i].z;
			if (v[i].x > max.x) max.x = v[i].x;
			if (v[i].y > max.y) max.y = v[i].y;
			if (v[i].z > max.z) max.z = v[i].z;
		}

		minBoundsWorldSpace = min;
		maxBoundsWorldSpace = max;
	}

	bool GameObject::SettleTransformation(const bool parentMoved)
	{
		const bool wasDirty = _IsDirty;
		// Moved and refreshed by hand - a body put under a parachute, a
		// camera put behind a car - is already where it should be, but what
		// hangs from it is not: a harness on that body was drawn where the
		// body had been a frame earlier, a metre behind in a fall.
		const bool late = _RefreshedLate;
		_RefreshedLate = false;
		if (!wasDirty && !parentMoved) return late;
		if (wasDirty)
		{
			// the local matrix is rebuilt; what it was a frame ago stays what it was
			const Matrix prv = _PrvLocalMatrix;
			UpdateLocalTransformation(0);
			_PrvLocalMatrix = prv;
		}
		_WorldMatrix = _HaveOwner ? (_Owner->_WorldMatrix * _LocalMatrix) : _LocalMatrix;
		NoteMovedOnce();
		{ const f32 worldRadius = BoundingSphereRadius * Max(_Scale.x, Max(_Scale.y, _Scale.z)); if (worldRadius != BoundingSphereRadiusWorldSpace) BoundingSphereRadiusWorldSpace = worldRadius; }
		UpdateWorldBounds();
		return true;
	}

	// Updates the Transformation Matrix
	bool GameObject::UpdateTransformation(const uint32 order, const bool walkAncestors)
	{
		bool wasDirty = UpdateLocalTransformation(order);

		_PrvWorldMatrix = _WorldMatrix;

		if (_HaveOwner)
		{
			// This used to call _Owner->UpdateTransformation() for every
			// object, from inside the traversal that had just updated that
			// owner. Besides redoing each ancestor's matrices once per
			// descendant, it rolled the owner's previous-world matrix a
			// second time in the same frame, so every object with children
			// had previous == current and motion vectors saw it as still.
			bool refresh = walkAncestors;
			for (GameObject* a = _Owner; !refresh && a != NULL; a = a->_Owner)
				if (a->_IsDirty) refresh = true; // moved after its own update this frame
			if (refresh)
				_Owner->RefreshWorldChain();
			_WorldMatrix = _Owner->_WorldMatrix * _LocalMatrix;
			NoteMovedOnce();
			wasDirty = true;
		}
		else {
			_WorldMatrix = _LocalMatrix;
			NoteMovedOnce();
		}

		// Set Bounding Sphere Scale
		{ const f32 worldRadius = BoundingSphereRadius * Max(_Scale.x, Max(_Scale.y, _Scale.z)); if (worldRadius != BoundingSphereRadiusWorldSpace) BoundingSphereRadiusWorldSpace = worldRadius; }

		return wasDirty;
	}

	void GameObject::RefreshWorldChain()
	{
		if (_HaveOwner) _Owner->RefreshWorldChain();
		UpdateLocalTransformation(0);
		_WorldMatrix = _HaveOwner ? _Owner->_WorldMatrix * _LocalMatrix : _LocalMatrix;
		NoteMovedOnce();
		{ const f32 worldRadius = BoundingSphereRadius * Max(_Scale.x, Max(_Scale.y, _Scale.z)); if (worldRadius != BoundingSphereRadiusWorldSpace) BoundingSphereRadiusWorldSpace = worldRadius; }
	}

	// (a matrix's scale: the length of each of its axes - Matrix::GetScale is the diagonal, which for anything turned is a
	// cosine and not its scale: a car placed by its matrix turned 60 degrees came back drawn at half its size, squashed,
	// once it was moved again by its position and rotation)
	static Vec3 AxisScale(const Matrix &t)
	{
		const f32* m = t.m;
		Vec3 s(std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]), std::sqrt(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]), std::sqrt(m[8] * m[8] + m[9] * m[9] + m[10] * m[10]));
		// (mirrored: one axis negative, as the determinant says)
		const f32 det = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[4] * (m[1] * m[10] - m[2] * m[9]) + m[8] * (m[1] * m[6] - m[2] * m[5]);
		if (det < 0.f) s.x = -s.x;
		if (s.x == 0.f) s.x = 1e-6f;
		if (s.y == 0.f) s.y = 1e-6f;
		if (s.z == 0.f) s.z = 1e-6f;
		return s;
	}

	bool GameObject::UpdateLocalTransformation(const uint32 order)
	{
		bool wasDirty = false;

		if (_IsDirty)
		{
			wasDirty = true;

			_PrvLocalMatrix = _LocalMatrix;

			if (_IsUsingCustomMatrix) {

				_LocalMatrix = _LocalMatrixUserEntered;
				_IsUsingCustomMatrix = false;

				// Set Properties
				_Position = _LocalMatrix.GetTranslation();
				_Scale = AxisScale(_LocalMatrix);
				_Rotation = _LocalMatrix.GetRotation(_Scale).GetEulerFromRotationMatrix();

			}
			else {

				// Set Local Matrix Identity
				_LocalMatrix.identity();

				// apply translation
				_LocalMatrix.Translate(_Position.x, _Position.y, _Position.z);

				// apply rotation
				Quaternion q;
				q.SetRotationFromEuler(_Rotation, order);
				_LocalMatrix *= q.ConvertToMatrix();

				// apply scale
				Matrix scaleMatrix;
				scaleMatrix.Scale(_Scale.x, _Scale.y, _Scale.z);
				_LocalMatrix *= scaleMatrix;

			}
		}

		// Apply this ONLY if is Looking At
		if (_IsLookingAtGameObject || _IsLookingAtPosition)
		{
			wasDirty = true;

			Vec3 target;
			if (_IsLookingAtGameObject == true && _IsLookingAtGameObjectPTR != NULL)
				target = _IsLookingAtGameObjectPTR->GetWorldPosition();
			else if (_IsLookingAtPosition == true) {
				target = _IsLookingAtPositionVec;
			}
			else {
				target = Vec3::ZERO;
			}

			// Transformation    
			Matrix TransfMatrix = _LocalMatrix;

			// Translation value
			Vec3 Translation = TransfMatrix.GetTranslation();

			// Look at Position (Right Handed)
			TransfMatrix.LookAt(Translation, target, Vec3::UP);

			TransfMatrix = TransfMatrix.Inverse();

			TransfMatrix.Translate(Translation);

			_LocalMatrix = TransfMatrix;

			// apply scale
			Matrix scaleMatrix;
			scaleMatrix.Scale(_Scale.x, _Scale.y, _Scale.z);
			_LocalMatrix *= scaleMatrix;

			// Save Rotation After LookAt
			_Rotation = _LocalMatrix.GetRotation(_Scale).GetEulerFromRotationMatrix();

		}
		_IsDirty = false;

		return wasDirty;
	}
	// Gets Transformation Matrix
	const Matrix &GameObject::GetWorldTransformation() const
	{
		return _WorldMatrix;
	}
	const Matrix &GameObject::GetLocalTransformation() const
	{
		return _LocalMatrix;
	}
	const Matrix &GameObject::GetPrvWorldTransformation() const
	{
		return _PrvWorldMatrix;
	}
	const Matrix &GameObject::GetPrvLocalTransformation() const
	{
		return _PrvLocalMatrix;
	}
	const Vec3 GameObject::GetDirection() const
	{
		return Vec3(_WorldMatrix.m[8], _WorldMatrix.m[9], _WorldMatrix.m[10]);
	}
	void GameObject::SetTransformationMatrix(const Matrix& transformation)
	{
		_LocalMatrixUserEntered = transformation;
		_Position = transformation.GetTranslation();
		_Scale = AxisScale(transformation);
		_Rotation = transformation.GetRotation(_Scale).GetEulerFromRotationMatrix();
		_IsDirty = true;
		_IsUsingCustomMatrix = true;
		if (!_SubtreeAwake || _IdleFrames) Wake();
	}
	// Properties Getters and Setters
	void GameObject::SetPosition(const Vec3 &position)
	{
		// (put where it already is: nothing has moved, and nothing is woken or worked
		// out again - a script that places a thing every frame costs nothing for the
		// frames it has not moved in)
		if (!_IsUsingCustomMatrix && position.x == _Position.x && position.y == _Position.y && position.z == _Position.z) return;
		_IsDirty = true;
		_Position = position;
		if (!_SubtreeAwake || _IdleFrames) Wake();
	}
	// Sets Rotation
	void GameObject::SetRotation(const Vec3 &rotation)
	{
		if (!_IsUsingCustomMatrix && rotation.x == _Rotation.x && rotation.y == _Rotation.y && rotation.z == _Rotation.z) return;
		_IsDirty = true;
		_Rotation = rotation;
		if (!_SubtreeAwake || _IdleFrames) Wake();
	}
	// Sets Scale
	void GameObject::SetScale(const Vec3 &scale)
	{
		if (!_IsUsingCustomMatrix && scale.x == _Scale.x && scale.y == _Scale.y && scale.z == _Scale.z) return;
		_IsDirty = true;
		_Scale = scale;
		if (!_SubtreeAwake || _IdleFrames) Wake();
	}
	// Gets Position
	const Vec3 &GameObject::GetPosition() const
	{
		return _Position;
	}
	// Gets Rotation
	const Vec3 &GameObject::GetRotation() const
	{
		return _Rotation;
	}
	// Gets Scale
	const Vec3 &GameObject::GetScale() const
	{
		return _Scale;
	}
	// Gets Position
	const Vec3 GameObject::GetWorldPosition() const
	{
		return _WorldMatrix.GetTranslation();
	}
	// Gets Rotation
	const Vec3 GameObject::GetWorldRotation() const
	{
		return _WorldMatrix.GetRotation(_Scale).GetEulerFromRotationMatrix();
	}
	// Drops the current look-at target, both ends of it. Every place that
	// stops this object looking at another goes through here, so the target's
	// _LookedAtBy cannot end up naming a watcher that no longer watches - a
	// stale entry there would have the target's destructor write into a
	// pointer it no longer owns.
	void GameObject::StopLookingAtGameObject()
	{
		if (_IsLookingAtGameObjectPTR != NULL)
		{
			std::vector<GameObject*> &watchers = _IsLookingAtGameObjectPTR->_LookedAtBy;
			for (std::vector<GameObject*>::iterator i = watchers.begin(); i != watchers.end(); ++i)
				if (*i == this) { watchers.erase(i); break; }
		}
		_IsLookingAtGameObject = false;
		_IsLookingAtGameObjectPTR = NULL;
	}

	// Look At a Given Game Object
	void GameObject::LookAt(GameObject* GO)
	{
		StopLookingAtGameObject();
		_IsLookingAtPosition = false;
		_IsLookingAtPositionVec = Vec3::ZERO;
		if (GO == NULL || GO == this) return;
		_IsLookingAtGameObject = true;
		_IsLookingAtGameObjectPTR = GO;
		GO->_LookedAtBy.push_back(this);
	}
	// Look At a Given Position
	void GameObject::LookAt(const Vec3 &Position)
	{
		StopLookingAtGameObject();
		// (told to look somewhere else, it has something to do: an object standing still is not
		// looked at by the scene's update - and one that only turned, as a camera does under a
		// mouse, went on looking where it had looked until something else woke it)
		if (!_IsLookingAtPosition || !(_IsLookingAtPositionVec == Position)) Wake();
		_IsLookingAtPosition = true;
		_IsLookingAtPositionVec = Position;
	}

	void GameObject::Add(const std::shared_ptr<IComponent> &Component)
	{
		if (!Component)
		{
			echo("ERROR: Null Component");
			return;
		}
		if (Component->GetOwner() != NULL)
		{
			echo("ERROR: Component Is Already in Another GameObject");
		}
		else {
			bool found = false;
			for (std::vector<std::shared_ptr<IComponent>>::iterator i = Components.begin(); i != Components.end(); i++)
			{
				if ((*i).get() == Component.get())
				{
					found = true;
					break;
				}
			}
			if (!found)
			{
				// Add Component to List
				Components.push_back(Component);
				TreeChanged();      // (what a kept list of a scene's lights, cameras... reads: TreeVersion)
				// Own this Shit!
				Component->Owner = this;
				// Change Flag
				_ComponentsChanged = true;
				RenderState::Structure++;
				Wake();

				if (Components.size() == 1)
				{
					minBounds = Component->minBounds;
					maxBounds = Component->maxBounds;
					BoundingSphereRadius = Component->BoundingSphereRadius;
					BoundingSphereCenter = Component->BoundingSphereCenter;
					NoteMovedOnce();
				}
				else {
					if (minBounds.x > Component->minBounds.x) minBounds.x = Component->minBounds.x;
					if (minBounds.y > Component->minBounds.y) minBounds.y = Component->minBounds.y;
					if (minBounds.z > Component->minBounds.z) minBounds.z = Component->minBounds.z;
					if (maxBounds.x < Component->maxBounds.x) maxBounds.x = Component->maxBounds.x;
					if (maxBounds.y < Component->maxBounds.y) maxBounds.y = Component->maxBounds.y;
					if (maxBounds.z < Component->maxBounds.z) maxBounds.z = Component->maxBounds.z;
					if (MergeBoundingSphere(BoundingSphereCenter, BoundingSphereRadius, Component->BoundingSphereCenter, Component->BoundingSphereRadius)) NoteMovedOnce();
				}
				echo("TRACE: Component Added to GameObject");
			}
			else {
				echo("ERROR: Component Already in GameObject");
			}
		}
	}
	void GameObject::Remove(const std::shared_ptr<IComponent> &Component)
	{
		if (Component) Remove(Component.get());
	}
	void GameObject::Remove(IComponent* Component)
	{
		if (!Component)
		{
			echo("ERROR: Null Component");
			return;
		}
		bool found = false;
		for (std::vector<std::shared_ptr<IComponent>>::iterator i = Components.begin(); i != Components.end(); i++)
		{
			if ((*i).get() == Component)
			{
				// Fire the Mothafucka!
				Component->Owner = NULL;

				// Unregister Component. FindScene(), not this object's own
				// Scene member: only roots carry that, so on a child it is
				// NULL - and a child's components are registered now, so
				// Unregister() would reach a real `if (Registered)` branch
				// and dereference the null scene (RenderingComponent's
				// Scene->GetRenderingMeshes(), straight to a segfault).
				// Still NULL for an object genuinely outside any scene,
				// where Registered is false and nothing dereferences it.
				Component->Unregister(FindScene());

				// Erase it!
				KeepUntilDrawn(*i);
				Components.erase(i);
				TreeChanged();
				// Change Flag
				_ComponentsChanged = true;
				RenderState::Structure++;
				Wake();

				found = true;

				// Recheck Bounding
				minBounds = maxBounds = BoundingSphereCenter = Vec3();
				BoundingSphereRadius = 0;
				NoteMovedOnce();

				for (std::vector<std::shared_ptr<IComponent>>::iterator i = Components.begin(); i != Components.end(); i++)
				{
					IComponent* Component = (*i).get();
					if (MergeBoundingSphere(BoundingSphereCenter, BoundingSphereRadius, Component->BoundingSphereCenter, Component->BoundingSphereRadius)) NoteMovedOnce();
					if (minBounds.x > Component->minBounds.x) minBounds.x = Component->minBounds.x;
					if (minBounds.y > Component->minBounds.y) minBounds.y = Component->minBounds.y;
					if (minBounds.z > Component->minBounds.z) minBounds.z = Component->minBounds.z;
					if (maxBounds.x < Component->maxBounds.x) maxBounds.x = Component->maxBounds.x;
					if (maxBounds.y < Component->maxBounds.y) maxBounds.y = Component->maxBounds.y;
					if (maxBounds.z < Component->maxBounds.z) maxBounds.z = Component->maxBounds.z;
				}

				break;
			}
		}
		if (found)
		{
			echo("TRACE: Component Removed from GameObject");
		}
		else {
			echo("ERROR: Component Not Found in GameObject");
		}
	}
	void GameObject::UpdateComponents(const f64 time)
	{
		// By index, and holding the component: a script's update may add a
		// component to its own object, or take one off, and either moves the
		// vector under an iterator.
		for (size_t i = 0; i < Components.size(); i++)
		{
			std::shared_ptr<IComponent> component = Components[i];
			component->Update(time);
		}
	}

	bool GameObject::MoveChild(GameObject* Child, const size_t index)
	{
		for (size_t i = 0; i < _Childs.size(); i++)
		{
			if (_Childs[i].get() != Child) continue;
			const size_t to = index < _Childs.size() - 1 ? index : _Childs.size() - 1;
			if (to == i) return true;
			std::shared_ptr<GameObject> held = _Childs[i];
			_Childs.erase(_Childs.begin() + (std::ptrdiff_t)i);
			_Childs.insert(_Childs.begin() + (std::ptrdiff_t)to, held);
			TreeChanged();
			RenderState::Structure++;
			return true;
		}
		return false;
	}

	void GameObject::Add(const std::shared_ptr<GameObject> &Child)
	{
		if (!Child)
		{
			echo("ERROR: Null GameObject");
			return;
		}
		if (!Child->_HaveOwner)
		{
			// A child must not also be a scene root. It used to stay in the
			// scene's root lists after being re-parented, so the traversal
			// reached it twice (once directly, once through its new parent)
			// and SaveScene - which writes every entry in that list as a
			// root - wrote the whole subtree a second time at top level.
			// Reloading such a scene produced duplicates of everything that
			// had ever been dragged onto a parent.
			if (SceneGraph* wasRoot = Child->Scene)
			{
				// Where the subtree ends up: the same scene if this object
				// is in one, in which case nothing needs unregistering - it
				// is still in the scene, just reached through us now.
				SceneGraph* nowIn = FindScene();
				wasRoot->DetachRoot(Child.get());
				if (nowIn != wasRoot) Child->UnregisterComponentsTree(wasRoot);
			}

			Child->_Owner = this;
			Child->_HaveOwner = true;

			bool found = false;
			for (std::vector<std::shared_ptr<GameObject>>::iterator i = _Childs.begin(); i != _Childs.end(); i++)
			{
				if ((*i).get() == Child.get())
				{
					found = true;
					break;
				}
			}
			if (found) echo("ERROR: GameObject Already Added");
			else {
				_Childs.push_back(Child);
				TreeChanged();
				RenderState::Structure++;
				Child->Wake();
				Wake();
				// The scene registers components lazily, only when this flag
				// is set (see RegisterComponents). An object that was already
				// registered somewhere else has it cleared, so without this a
				// re-parented subtree would never re-register and would stop
				// rendering. Costs nothing for the common case of a child
				// that has just been built.
				Child->_ComponentsChanged = true;
				Child->Wake();
				echo("TRACE: GameObject added as a Child");
			}
		}
		else {
			echo("ERROR: GameObject Already have a Father");
		}
	}
	void GameObject::Remove(const std::shared_ptr<GameObject> &Child)
	{
		if (Child) Remove(Child.get());
	}
	void GameObject::Remove(GameObject* Child)
	{
		if (!Child)
		{
			echo("ERROR: Null GameObject");
			return;
		}
		if (Child->_HaveOwner)
		{
			// Before the parent link goes: FindScene() walks upwards, so
			// once _Owner is cleared there is no way left to reach the scene
			// this subtree was registered with.
			if (SceneGraph* owningScene = FindScene())
				Child->UnregisterComponentsTree(owningScene);

			Child->_Owner = NULL;
			Child->_HaveOwner = false;

			bool found = false;
			for (std::vector<std::shared_ptr<GameObject>>::iterator i = _Childs.begin(); i != _Childs.end(); i++)
			{
				if ((*i).get() == Child)
				{
					KeepUntilDrawn(*i);
					_Childs.erase(i);
					TreeChanged();
					found = true;
					RenderState::Structure++;
					Wake();
					echo("TRACE: GameObject Removed as a Child");
					break;
				}
			}
			if (!found) echo("ERROR: GameObject Not Found");
		}
		else {
			echo("ERROR: GameObject Don't have a Father");
		}
	}

	void GameObject::RefreshComponentBounds()
	{
		Wake();
		bool first = true;
		for (std::vector<std::shared_ptr<IComponent> >::iterator i = Components.begin(); i != Components.end(); i++)
		{
			if (!(*i)) continue;
			IComponent* c = (*i).get();
			if (first)
			{
				minBounds = c->minBounds;
				maxBounds = c->maxBounds;
				BoundingSphereRadius = c->BoundingSphereRadius;
				BoundingSphereCenter = c->BoundingSphereCenter;
				NoteMovedOnce();
				first = false;
				continue;
			}
			if (minBounds.x > c->minBounds.x) minBounds.x = c->minBounds.x;
			if (minBounds.y > c->minBounds.y) minBounds.y = c->minBounds.y;
			if (minBounds.z > c->minBounds.z) minBounds.z = c->minBounds.z;
			if (maxBounds.x < c->maxBounds.x) maxBounds.x = c->maxBounds.x;
			if (maxBounds.y < c->maxBounds.y) maxBounds.y = c->maxBounds.y;
			if (maxBounds.z < c->maxBounds.z) maxBounds.z = c->maxBounds.z;
			if (MergeBoundingSphere(BoundingSphereCenter, BoundingSphereRadius, c->BoundingSphereCenter, c->BoundingSphereRadius)) NoteMovedOnce();
		}
		if (first)
		{
			minBounds = maxBounds = BoundingSphereCenter = Vec3();
			BoundingSphereRadius = 0.f;
			NoteMovedOnce();
		}
		// The world-space box is derived from these in InternalUpdate(),
		// which runs every frame - nothing more to do here.
	}

	void GameObject::RegisterComponents(SceneGraph* Scene)
	{
		if (_ComponentsChanged)
		{
			for (std::vector<std::shared_ptr<IComponent>>::iterator i = Components.begin(); i != Components.end(); i++)
			{
				(*i)->Register(Scene);
			}
			_ComponentsChanged = false;
			if (Scene) Scene->_NoteEntered(this);
		}
	}
	void GameObject::UnregisterComponents(SceneGraph* Scene)
	{
		_ComponentsChanged = true;
		Wake();
		for (std::vector<std::shared_ptr<IComponent>>::iterator i = Components.begin(); i != Components.end(); i++)
		{
			(*i)->Unregister(Scene);
		}
		if (Scene) Scene->_NoteLeft(this);
	}

	void GameObject::UnregisterComponentsTree(SceneGraph* Scene)
	{
		UnregisterComponents(Scene);
		for (std::vector<std::shared_ptr<GameObject>>::iterator i = _Childs.begin(); i != _Childs.end(); i++)
			if (*i) (*i)->UnregisterComponentsTree(Scene);
	}

	SceneGraph* GameObject::FindScene()
	{
		for (GameObject* go = this; go != NULL; go = go->_Owner)
			if (go->Scene != NULL) return go->Scene;
		return NULL;
	}

	void GameObject::AddTag(const std::string &tag)
	{
		RenderState::Touch();
		uint32 tagID = MakeStringID(tag);
		TagsList[tagID] = tag;
	}
	void GameObject::RemoveTag(const std::string &tag)
	{
		RenderState::Touch();
		uint32 tagID = MakeStringID(tag);
		TagsList.erase(tagID);
	}
	bool GameObject::HaveTag(const std::string &tag)
	{
		return HaveTag(MakeStringID(tag));
	}
	bool GameObject::HaveTag(const uint32 tag)
	{
		return (TagsList.find(tag) != TagsList.end());
	}

	// Helpers
	void GameObject::AddComponent(const std::shared_ptr<IComponent> &Component) { Add(Component); }
	void GameObject::AddGameObject(const std::shared_ptr<GameObject> &GO) { Add(GO); }
	void GameObject::RemoveComponent(const std::shared_ptr<IComponent> &Component) { Remove(Component); }
	void GameObject::RemoveComponent(IComponent* Component) { Remove(Component); }
	void GameObject::RemoveGameObject(const std::shared_ptr<GameObject> &GO) { Remove(GO); }
	void GameObject::RemoveGameObject(GameObject* GO) { Remove(GO); }
	void GameObject::LookAtGameObject(GameObject* GO) { LookAt(GO); }
	void GameObject::LookAtVec(const Vec3 &center) { LookAt(center); }
};
