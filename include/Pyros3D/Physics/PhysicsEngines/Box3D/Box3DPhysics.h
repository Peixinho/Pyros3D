//============================================================================
// Name        : Box3DPhysics.h
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : Box3D Physics Wrapper
//============================================================================

#ifndef BOX3DPHYSICS_H
#define BOX3DPHYSICS_H

#include <box3d/box3d.h>
#include <Pyros3D/Physics/PhysicsEngines/IPhysics.h>
#include <Pyros3D/Core/Math/Math.h>
#include <Pyros3D/Physics/PhysicsEngines/Box3D/DebugDraw/PhysicsDebugDraw.h>
#include <Pyros3D/Other/Export.h>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <functional>
#include <vector>
#include <cstdint>

namespace p3d {

	class PYROS3D_API PhysicsDebugDraw;

	// Backend handles stored via IPhysicsComponent::SaveRigidBodyPTR
	struct Box3DBodyHandles {
		b3BodyId body;
		std::vector<b3BodyId> wheelBodies;
		std::vector<b3JointId> wheelJoints;
		b3HullData* ownedHull;
		b3MeshData* ownedMesh;
		// Box3D keeps a pointer to it for the shape's lifetime.
		b3HeightFieldData* ownedHeightField;
		std::vector<b3Vec3> meshVerts;
		std::vector<int32_t> meshIndices;

		Box3DBodyHandles() : body(b3_nullBodyId), ownedHull(NULL), ownedMesh(NULL), ownedHeightField(NULL) {}
	};

	class PYROS3D_API Box3DPhysics : public IPhysics
	{

		friend class IPhysicsComponent;

	public:

		Box3DPhysics();
		virtual ~Box3DPhysics();

		virtual void InitPhysics();
		virtual void Update(const f64 &time, const uint32 steps = 10);
		virtual void EnableDebugDraw();
		void SetDebugRenderer(DebugRenderer* renderer);
		virtual void RenderDebugDraw(Projection projection, GameObject* Camera);
		virtual DebugRenderer* GetDebugRenderer();
		virtual void DisableDebugDraw();
		virtual void EndPhysics();

		virtual void RemovePhysicsComponent(IPhysicsComponent* pcomp);
		virtual void EnableContactEvents(IPhysicsComponent* pcomp);

		virtual RayCastHit RayCast(const Vec3 &from, const Vec3 &to);

		virtual void UpdateTransformations(IPhysicsComponent* pcomp);

		b3WorldId GetWorld() const { return m_world; }

		// See IPhysics' comments. Box3D has a full joint set; none of it was
		// reachable, so the engine could not build a ragdoll, a hinged door
		// or a chain.
		virtual uint32 CreateSphericalJoint(IPhysicsComponent* bodyA, IPhysicsComponent* bodyB,
			const Vec3 &worldAnchor, const f32 coneAngle = -1.f,
			const Vec3 &worldAxis = Vec3(0.f, 0.f, 0.f),
			const f32 twistLower = 0.f, const f32 twistUpper = 0.f);
		virtual uint32 CreateRevoluteJoint(IPhysicsComponent* bodyA, IPhysicsComponent* bodyB,
			const Vec3 &worldAnchor, const Vec3 &worldAxis,
			const f32 lower = 1.f, const f32 upper = 0.f);
		virtual void SetJointSpring(const uint32 joint, const f32 hertz, const f32 damping);
		virtual void DestroyJoint(const uint32 joint);
		virtual void SetLinearDamping(IPhysicsComponent* pcomp, const f32 damping);
		virtual void SetAngularDamping(IPhysicsComponent* pcomp, const f32 damping);
		virtual void SetGravityScale(IPhysicsComponent* pcomp, const f32 scale);
		virtual Vec3 GetBodyPosition(IPhysicsComponent *pcomp);
		virtual Quaternion GetBodyRotation(IPhysicsComponent *pcomp);

		virtual void UpdatePosition(IPhysicsComponent *pcomp, const Vec3 &position);
		virtual void UpdateRotation(IPhysicsComponent *pcomp, const Vec3 &rotation);
		virtual void UpdateRotationQuat(IPhysicsComponent *pcomp, const Quaternion &rotation);
		virtual void CleanForces(IPhysicsComponent *pcomp);
		virtual void SetAngularVelocity(IPhysicsComponent *pcomp, const Vec3 &velocity);
		virtual void SetLinearVelocity(IPhysicsComponent *pcomp, const Vec3 &velocity);
		virtual void Activate(IPhysicsComponent *pcomp);
		virtual void GetContacts(IPhysicsComponent *pcomp, std::vector<Contact> &out);
		virtual void GetHits(IPhysicsComponent *pcomp, std::vector<Contact> &out);
		virtual Vec3 GetLinearVelocity(IPhysicsComponent *pcomp);
		virtual Vec3 GetAngularVelocity(IPhysicsComponent *pcomp);
		virtual void ApplyCentralForce(IPhysicsComponent *pcomp, const Vec3 &force);
		virtual void ApplyCentralImpulse(IPhysicsComponent *pcomp, const Vec3 &impulse);
		virtual void ApplyImpulseAtPoint(IPhysicsComponent *pcomp, const Vec3 &impulse, const Vec3 &worldPoint);
		virtual void ApplyForceAtPoint(IPhysicsComponent *pcomp, const Vec3 &force, const Vec3 &worldPoint);
		virtual void SetMass(IPhysicsComponent *pcomp, const f32 mass);

		// See IPhysics: step rate, per-step callbacks, filtered rays, mass properties.
		virtual void SetStepRate(const f32 hz);
		virtual void SetMaximumLinearSpeed(const f32 metresPerSecond);
		virtual f32 GetMaximumLinearSpeed() const { return m_maxLinearSpeed; }
		virtual f32 GetStepRate() const { return 1.f / m_fixedStep; }
		virtual uint32 AddStepCallback(const std::function<void(f32)> &fn);
		virtual void RemoveStepCallback(const uint32 id);
		virtual uint32 AddStepPrepare(const std::function<void()> &fn);
		virtual void RemoveStepPrepare(const uint32 id);
		virtual RayCastHit RayCastIgnoring(const Vec3 &from, const Vec3 &to, IPhysicsComponent* ignore);
		virtual RayCastHit RayCastFiltered(const Vec3 &from, const Vec3 &to, const std::function<bool(IPhysicsComponent*)> &accept);
		virtual void SetMassProperties(IPhysicsComponent* pcomp, const f32 mass, const Vec3 &localCenter, const Vec3 &inertia);
		virtual void ApplyTorque(IPhysicsComponent* pcomp, const Vec3 &torque);
		virtual BodyState GetBodyState(IPhysicsComponent* pcomp);
		virtual void SetFriction(IPhysicsComponent* pcomp, const f32 friction);
		virtual void SetCollisionBits(IPhysicsComponent* pcomp, const uint32 category, const uint32 mask);
		virtual void SetRestitution(IPhysicsComponent* pcomp, const f32 restitution);

		virtual std::shared_ptr<IPhysicsComponent> CreateBox(const f32 width, const f32 height, const f32 depth, const f32 mass, bool ghost = false);
		virtual std::shared_ptr<IPhysicsComponent> CreateCapsule(const f32 radius, const f32 height, const f32 mass, bool ghost = false);
		virtual std::shared_ptr<IPhysicsComponent> CreateCone(const f32 radius, const f32 height, const f32 mass, bool ghost = false);
		virtual std::shared_ptr<IPhysicsComponent> CreateConvexHull(const std::vector<Vec3> &points, const f32 mass, bool ghost = false);
		virtual std::shared_ptr<IPhysicsComponent> CreateConvexTriangleMesh(RenderingComponent* rcomp, const f32 mass, bool ghost = false);
		virtual std::shared_ptr<IPhysicsComponent> CreateConvexTriangleMesh(const std::vector<uint32> &index, const std::vector<Vec3> &vertex, const f32 mass, bool ghost = false);
		virtual std::shared_ptr<IPhysicsComponent> CreateCylinder(const f32 radius, const f32 height, const f32 mass, bool ghost = false);
		virtual std::shared_ptr<IPhysicsComponent> CreateMultipleSphere(const std::vector<Vec3> &positions, const std::vector<f32> &radius, const f32 mass, bool ghost = false);
		virtual std::shared_ptr<IPhysicsComponent> CreateSphere(const f32 radius, const f32 mass, bool ghost = false);
		virtual std::shared_ptr<IPhysicsComponent> CreateStaticPlane(const Vec3 &Normal, const f32 Constant, const f32 mass, bool ghost = false);
		virtual std::shared_ptr<IPhysicsComponent> CreateTriangleMesh(RenderingComponent* rcomp, const f32 mass, bool ghost = false);
		virtual std::shared_ptr<IPhysicsComponent> CreateTriangleMesh(const std::vector<uint32> &index, const std::vector<Vec3> &vertex, const f32 mass, bool ghost = false);
		virtual std::shared_ptr<IPhysicsComponent> CreateVehicle(const std::shared_ptr<IPhysicsComponent> &ChassisShape, bool ghost = false);
		virtual std::shared_ptr<IPhysicsComponent> CreateHeightField(const std::shared_ptr<const HeightfieldData> &data);

		virtual void AddWheel(IPhysicsComponent *pcomp, const Vec3 &WheelDirection, const Vec3 &WheelAxle, const f32 WheelRadius, const f32 WheelWidth, const f32 WheelFriction, const f32 WheelRollInfluence, const Vec3 &Position, bool isFrontWheel);

		// When false (editor idle), dynamic bodies follow the GameObject.
		// When true (play mode), the solver drives the GameObject.
		void SetSimulationEnabled(bool enabled) { m_simulationEnabled = enabled; }
		bool IsSimulationEnabled() const { return m_simulationEnabled; }

	private:

		bool m_simulationEnabled;

		b3WorldId m_world;

		// Handle -> b3JointId. Handles are dense and never reused, so a stale
		// one is reported rather than silently addressing someone else's
		// joint.
		std::map<uint32, b3JointId> m_joints;
		uint32 m_nextJoint;
		std::unique_ptr<PhysicsDebugDraw> m_debugDraw;
		b3DebugDraw m_draw;

		void CreateBody(IPhysicsComponent* pcomp);
		void AttachShapes(IPhysicsComponent* pcomp, Box3DBodyHandles* handles, b3BodyId body, const b3ShapeDef &shapeDef);
		void AttachChassisShapes(IPhysicsComponent* chassis, Box3DBodyHandles* handles, b3BodyId body, const b3ShapeDef &shapeDef);
		b3ShapeDef MakeShapeDef(IPhysicsComponent* pcomp) const;
		b3BodyDef MakeBodyDef(IPhysicsComponent* pcomp) const;
		void StepVehicle(IPhysicsComponent* pcomp, const f32 dt);

		void ProcessCollisionEvents();
		std::set<std::pair<IPhysicsComponent*, IPhysicsComponent*> > m_touchingPairs;
		// (GetHits: the bodies listened to, and what struck each in this update's steps)
		std::set<IPhysicsComponent*> m_hitListeners;
		std::map<IPhysicsComponent*, std::vector<Contact> > m_hits;
		void CollectHits();
		std::vector<IPhysicsComponent*> m_vehicles;

		// Forces asked for since the last Update, and what is owed from
		// frames that took no step. A force is asked for a frame at a time
		// and the solver steps on its own clock: Update gives each step its
		// share, so a body pushed every frame gains the same speed at any
		// frame rate (handed straight to Box3D it was summed until the next
		// step - four times the push at 240 frames a second).
		struct HeldForce { b3BodyId body; b3Vec3 force, torque, owed, owedAngular; };
		std::vector<HeldForce> m_held;

		// Fixed step (SetStepRate) and what runs before each step.
		f32 m_fixedStep = 1.f / 60.f;
		f32 m_maxLinearSpeed = 40.f;
		struct StepCallback { uint32 id; std::function<void(f32)> fn; };
		std::vector<StepCallback> m_stepCallbacks;
		uint32 m_nextStepCallback = 1;
		struct StepPrepare { uint32 id; std::function<void()> fn; };
		std::vector<StepPrepare> m_stepPrepares;
		// True while the step callbacks run: forces then go straight to the step.
		bool m_inStep = false;
		HeldForce& HeldFor(const b3BodyId body);

		// Shared tail of UpdateRotation/UpdateRotationQuat: set the
		// orientation, drop the momentum, wake the body, carry any wheels.
		void SetBodyRotation(IPhysicsComponent *pcomp, const b3Quat &q);

		static Box3DBodyHandles* GetHandles(IPhysicsComponent* pcomp);
		static IPhysicsComponent* ComponentFromShape(b3ShapeId shapeId);
		static void DestroyHandles(Box3DBodyHandles* handles);

	protected:

		virtual void CreatePhysicsComponent(IPhysicsComponent* pcomp);
	};

}

#endif /* BOX3DPHYSICS_H */
