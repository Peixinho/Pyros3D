//============================================================================
// Name        : Box3DPhysics.cpp
// Author      : Duarte Peixinho
// Version     :
// Copyright   : ;)
// Description : Box3D Physics Wrapper
//============================================================================

#include <Pyros3D/Physics/PhysicsEngines/Box3D/Box3DPhysics.h>
#include <Pyros3D/Physics/PhysicsEngines/Box3D/DebugDraw/PhysicsDebugDraw.h>
#include <Pyros3D/Utils/Profiler/FrameProfiler.h>
#include <Pyros3D/Utils/Jobs/JobSystem.h>
#include <Pyros3D/Physics/PhysicsStepping.h>
#include <Pyros3D/Physics/Components/Box/PhysicsBox.h>
#include <Pyros3D/Physics/Components/Sphere/PhysicsSphere.h>
#include <Pyros3D/Physics/Components/MultipleSphere/PhysicsMultipleSphere.h>
#include <Pyros3D/Physics/Components/Capsule/PhysicsCapsule.h>
#include <Pyros3D/Physics/Components/Cone/PhysicsCone.h>
#include <Pyros3D/Physics/Components/Cylinder/PhysicsCylinder.h>
#include <Pyros3D/Physics/Components/StaticPlane/PhysicsStaticPlane.h>
#include <Pyros3D/Physics/Components/TriangleMesh/PhysicsTriangleMesh.h>
#include <Pyros3D/Physics/Components/HeightField/PhysicsHeightField.h>
#include <Pyros3D/Physics/Components/ConvexTriangleMesh/PhysicsConvexTriangleMesh.h>
#include <Pyros3D/Physics/Components/ConvexHull/PhysicsConvexHull.h>
#include <Pyros3D/Physics/Components/Vehicle/PhysicsVehicle.h>
#include <algorithm>
#include <cmath>

namespace p3d {

	namespace {

		// Box3D's task hooks, backed by the engine's JobSystem so physics
		// shares one pool with everything else instead of spinning up its own
		// threads. b3World_Step runs on the main thread, not inside a job,
		// and FinishTask's Wait() runs other queued jobs while it blocks -
		// the two conditions Box3D's header gives for this not deadlocking.
		void* EnqueuePhysicsTask(b3TaskCallback* task, void* taskContext, void*, const char*)
		{
			JobSystem &jobs = JobSystem::Instance();
			if (jobs.WorkerCount() == 0)
			{
				task(taskContext);
				return NULL; // ran inline: Box3D will not call FinishTask
			}
			JobCounter* counter = new JobCounter();
			jobs.Run(task, taskContext, *counter);
			return counter;
		}

		void FinishPhysicsTask(void* userTask, void*)
		{
			JobCounter* counter = static_cast<JobCounter*>(userTask);
			JobSystem::Instance().Wait(*counter);
			delete counter;
		}

		b3Vec3 ToB3(const Vec3 &v)
		{
			b3Vec3 r = { v.x, v.y, v.z };
			return r;
		}

		b3Pos ToB3Pos(const Vec3 &v)
		{
			b3Pos r = { v.x, v.y, v.z };
			return r;
		}

		Vec3 FromB3(b3Vec3 v)
		{
			return Vec3(v.x, v.y, v.z);
		}

		Vec3 FromB3Pos(b3Pos p)
		{
			return Vec3((f32)p.x, (f32)p.y, (f32)p.z);
		}

		b3Quat ToB3Quat(const Quaternion &q)
		{
			b3Quat r;
			r.v.x = q.x;
			r.v.y = q.y;
			r.v.z = q.z;
			r.s = q.w;
			return r;
		}

		Quaternion FromB3Quat(b3Quat q)
		{
			return Quaternion(q.s, q.v.x, q.v.y, q.v.z);
		}

		b3Quat EulerToB3Quat(const Vec3 &euler)
		{
			Quaternion q;
			q.SetRotationFromEuler(euler);
			return ToB3Quat(q);
		}

		// The owner's pose in world space, composed up its parent chain from
		// each object's LOCAL values. Bodies used to be created at the local
		// position, which only equals the world one for a root - every
		// collider inside a streamed cell (a child of the cell's root) sat
		// at the origin. Composed by hand rather than read from
		// GetWorldTransformation(): a body is created when its object joins
		// the scene, before the transform pass that fills that matrix in.
		void WorldPose(GameObject* go, Vec3 &pos, b3Quat &rot)
		{
			b3Vec3 p = ToB3(go->GetPosition());
			b3Quat q = EulerToB3Quat(go->GetRotation());
			for (GameObject* parent = go->GetParent(); parent; parent = parent->GetParent())
			{
				const Vec3 &s = parent->GetScale();
				const b3Quat pq = EulerToB3Quat(parent->GetRotation());
				const b3Vec3 scaled = { p.x * s.x, p.y * s.y, p.z * s.z };
				p = b3Add(ToB3(parent->GetPosition()), b3RotateVector(pq, scaled));
				q = b3MulQuat(pq, q);
			}
			pos = FromB3(p);
			rot = q;
		}

		// WorldPose's inverse: a simulated body's world pose as the local
		// values its owner stores.
		void LocalFromWorld(GameObject* go, const Vec3 &worldPos, const b3Quat &worldRot, Vec3 &localPos, Vec3 &localEuler)
		{
			GameObject* parent = go->GetParent();
			if (!parent)
			{
				localPos = worldPos;
				localEuler = FromB3Quat(worldRot).GetEulerFromQuaternion();
				return;
			}
			Vec3 pp;
			b3Quat pq;
			WorldPose(parent, pp, pq);
			Vec3 s(1.f, 1.f, 1.f);
			for (GameObject* a = parent; a; a = a->GetParent())
			{
				const Vec3 &as = a->GetScale();
				s = Vec3(s.x * as.x, s.y * as.y, s.z * as.z);
			}
			const b3Vec3 d = b3InvRotateVector(pq, ToB3(worldPos - pp));
			localPos = Vec3(s.x != 0.f ? d.x / s.x : 0.f, s.y != 0.f ? d.y / s.y : 0.f, s.z != 0.f ? d.z / s.z : 0.f);
			localEuler = FromB3Quat(b3InvMulQuat(pq, worldRot)).GetEulerFromQuaternion();
		}

		Matrix BodyToMatrix(b3BodyId body)
		{
			b3Pos p = b3Body_GetPosition(body);
			b3Quat q = b3Body_GetRotation(body);
			Matrix m = FromB3Quat(q).ConvertToMatrix();
			m.m[12] = (f32)p.x;
			m.m[13] = (f32)p.y;
			m.m[14] = (f32)p.z;
			return m;
		}

		float EstimateVolume(IPhysicsComponent* pcomp)
		{
			if (!pcomp) return 1.f;
			switch (pcomp->GetShape())
			{
			case CollisionShapes::Box:
			{
				PhysicsBox* box = static_cast<PhysicsBox*>(pcomp);
				// width/height/depth are half-extents (same as Cube primitive)
				return 8.f * box->GetWidth() * box->GetHeight() * box->GetDepth();
			}
			case CollisionShapes::Sphere:
			{
				PhysicsSphere* sphere = static_cast<PhysicsSphere*>(pcomp);
				const f32 r = sphere->GetRadius();
				return (4.f / 3.f) * 3.14159265358979323846f * r * r * r;
			}
			case CollisionShapes::Capsule:
			{
				PhysicsCapsule* capsule = static_cast<PhysicsCapsule*>(pcomp);
				const f32 r = capsule->GetRadius();
				const f32 h = capsule->GetHeight();
				return 3.14159265358979323846f * r * r * h + (4.f / 3.f) * 3.14159265358979323846f * r * r * r;
			}
			case CollisionShapes::Cylinder:
			{
				PhysicsCylinder* cylinder = static_cast<PhysicsCylinder*>(pcomp);
				const f32 r = cylinder->GetRadius();
				return 3.14159265358979323846f * r * r * (2.f * cylinder->GetHeight());
			}
			case CollisionShapes::Cone:
			{
				PhysicsCone* cone = static_cast<PhysicsCone*>(pcomp);
				const f32 r = cone->GetRadius();
				return (1.f / 3.f) * 3.14159265358979323846f * r * r * cone->GetHeight();
			}
			default:
				return 1.f;
			}
		}

		// density so that density * volume ~= authored mass (was wrongly using mass as density)
		float ShapeDensity(IPhysicsComponent* pcomp)
		{
			const f32 mass = pcomp->GetMass();
			if (mass <= 0.f) return 0.f;
			const float vol = EstimateVolume(pcomp);
			if (vol < 1e-8f) return mass > 0.001f ? mass : 0.001f;
			const float density = mass / vol;
			return density > 1e-6f ? density : 1e-6f;
		}

		void FillMeshBuffers(const std::vector<Vec3> &vertex, const std::vector<unsigned> &index,
			std::vector<b3Vec3> &outVerts, std::vector<int32_t> &outIndices)
		{
			outVerts.clear();
			outIndices.clear();
			outVerts.reserve(vertex.size());
			for (size_t i = 0; i < vertex.size(); ++i)
				outVerts.push_back(ToB3(vertex[i]));

			if (!index.empty())
			{
				outIndices.reserve(index.size());
				for (size_t i = 0; i < index.size(); ++i)
					outIndices.push_back((int32_t)index[i]);
			}
			else
			{
				outIndices.reserve(vertex.size());
				for (size_t i = 0; i < vertex.size(); ++i)
					outIndices.push_back((int32_t)i);
			}
		}

		b3HullData* CreateHullFromVertices(const std::vector<Vec3> &vertex)
		{
			if (vertex.empty()) return NULL;
			std::vector<b3Vec3> points;
			points.reserve(vertex.size());
			for (size_t i = 0; i < vertex.size(); ++i)
				points.push_back(ToB3(vertex[i]));
			// The last argument is how many vertices the hull may keep, and
			// Box3D clamps it up to 4: passed 0, every hull in the engine came
			// back a tetrahedron through four of its points.
			return b3CreateHull(points.data(), (int)points.size(), 64);
		}

	}

	Box3DPhysics::Box3DPhysics() : m_world(b3_nullWorldId), m_nextJoint(1), m_simulationEnabled(false)
	{
		m_draw = b3DefaultDebugDraw();
	}

	Box3DPhysics::~Box3DPhysics()
	{
		EndPhysics();
	}

	// ---- Joints ------------------------------------------------------
	//
	// Box3D has had a full joint set all along - spherical, revolute,
	// prismatic, weld, distance, motor - and none of it was reachable from
	// the engine, let alone from Lua. Every rigid body was an island, so a
	// ragdoll, a hinged door and a rope bridge were all equally impossible.
	// These two cover the cases a game actually asks for first.
	//
	// Both take a WORLD-space anchor and convert it into each body's local
	// frame, because that is what a caller has: "pin these two at the hip",
	// not "at (0, -0.31, 0) in the pelvis' local space and (0, 0.22, 0) in
	// the thigh's".
	namespace {
		// The joint frame's own basis. Box3D centres a spherical joint's cone
		// limit on frameA's z-axis and a revolute joint's hinge on its
		// z-axis, so the frame has to be built to point z along the axis the
		// caller asked for - an identity frame would hinge about world +Z
		// whatever `worldAxis` said.
		b3Quat RotationFromZTo(const Vec3 &axis)
		{
			Vec3 a = axis;
			const f32 len = a.magnitude();
			if (len < 1e-6f) return b3Quat_identity;
			a = a * (1.f / len);
			return b3ComputeQuatBetweenUnitVectors(b3Vec3_axisZ, ToB3(a));
		}

		// worldFrame expressed in the body's local space.
		b3Transform LocalFrame(b3BodyId body, const Vec3 &worldAnchor, const b3Quat &worldRot)
		{
			const b3WorldTransform wt = b3Body_GetTransform(body);
			b3Transform bodyT;
			bodyT.p = b3Vec3{ (float)wt.p.x, (float)wt.p.y, (float)wt.p.z };
			bodyT.q = wt.q;
			b3Transform frame;
			frame.p = b3InvTransformPoint(bodyT, ToB3(worldAnchor));
			frame.q = b3InvMulQuat(bodyT.q, worldRot);
			return frame;
		}
	}

	uint32 Box3DPhysics::CreateSphericalJoint(IPhysicsComponent* bodyA, IPhysicsComponent* bodyB,
		const Vec3 &worldAnchor, const f32 coneAngle, const Vec3 &worldAxis,
		const f32 twistLower, const f32 twistUpper)
	{
		// A body only exists in the solver once IPhysicsComponent::Register()
		// has run, which the scene graph does when it next picks the component
		// up - NOT when addComponent() returns. A joint asked for before that
		// names two bodies Box3D has never heard of; report nothing rather
		// than build a joint against invalid ids.
		if (!bodyA || !bodyB || m_world.index1 == 0) return 0;
		Box3DBodyHandles* ha = GetHandles(bodyA);
		Box3DBodyHandles* hb = GetHandles(bodyB);
		if (!ha || !hb || !b3Body_IsValid(ha->body) || !b3Body_IsValid(hb->body)) return 0;

		b3SphericalJointDef def = b3DefaultSphericalJointDef();
		def.base.bodyIdA = ha->body;
		def.base.bodyIdB = hb->body;
		// Bodies that share a joint must not also collide at it, or the
		// solver fights itself and the limb jitters apart.
		def.base.collideConnected = false;
		// b3 centres the cone on frame A's z-axis and measures twist about
		// frame B's, so the axis the caller names has to BE z in both frames.
		// A zero axis keeps the old world-aligned behaviour.
		const b3Quat frameRot = RotationFromZTo(worldAxis);
		def.base.localFrameA = LocalFrame(ha->body, worldAnchor, frameRot);
		def.base.localFrameB = LocalFrame(hb->body, worldAnchor, frameRot);
		if (coneAngle > 0.f)
		{
			def.enableConeLimit = true;
			def.coneAngle = coneAngle;
		}
		// Equal bounds mean "free", the same convention CreateRevoluteJoint
		// uses for lower >= upper.
		if (twistLower < twistUpper)
		{
			def.enableTwistLimit = true;
			def.lowerTwistAngle = twistLower;
			def.upperTwistAngle = twistUpper;
		}
		b3JointId id = b3CreateSphericalJoint(m_world, &def);
		if (id.index1 == 0) return 0;
		const uint32 handle = m_nextJoint++;
		m_joints[handle] = id;
		return handle;
	}

	uint32 Box3DPhysics::CreateRevoluteJoint(IPhysicsComponent* bodyA, IPhysicsComponent* bodyB,
		const Vec3 &worldAnchor, const Vec3 &worldAxis, const f32 lower, const f32 upper)
	{
		if (!bodyA || !bodyB || m_world.index1 == 0) return 0;
		Box3DBodyHandles* ha = GetHandles(bodyA);
		Box3DBodyHandles* hb = GetHandles(bodyB);
		if (!ha || !hb || !b3Body_IsValid(ha->body) || !b3Body_IsValid(hb->body)) return 0;

		const b3Quat hingeRot = RotationFromZTo(worldAxis);
		b3RevoluteJointDef def = b3DefaultRevoluteJointDef();
		def.base.bodyIdA = ha->body;
		def.base.bodyIdB = hb->body;
		def.base.collideConnected = false;
		def.base.localFrameA = LocalFrame(ha->body, worldAnchor, hingeRot);
		def.base.localFrameB = LocalFrame(hb->body, worldAnchor, hingeRot);
		// lower >= upper is the caller saying "free hinge" - the same
		// convention the limits themselves use, so there is no separate flag.
		if (lower < upper)
		{
			def.enableLimit = true;
			def.lowerAngle = lower;
			def.upperAngle = upper;
		}
		b3JointId id = b3CreateRevoluteJoint(m_world, &def);
		if (id.index1 == 0) return 0;
		const uint32 handle = m_nextJoint++;
		m_joints[handle] = id;
		return handle;
	}

	void Box3DPhysics::SetLinearDamping(IPhysicsComponent* pcomp, const f32 damping)
	{
		Box3DBodyHandles* h = pcomp ? GetHandles(pcomp) : NULL;
		if (h && b3Body_IsValid(h->body)) b3Body_SetLinearDamping(h->body, damping);
	}
	void Box3DPhysics::SetAngularDamping(IPhysicsComponent* pcomp, const f32 damping)
	{
		Box3DBodyHandles* h = pcomp ? GetHandles(pcomp) : NULL;
		if (h && b3Body_IsValid(h->body)) b3Body_SetAngularDamping(h->body, damping);
	}
	void Box3DPhysics::SetGravityScale(IPhysicsComponent* pcomp, const f32 scale)
	{
		Box3DBodyHandles* h = pcomp ? GetHandles(pcomp) : NULL;
		if (h && b3Body_IsValid(h->body)) b3Body_SetGravityScale(h->body, scale);
	}

	static void DrawnPose(const b3BodyId body, const f64 owed, b3Pos &pos, b3Quat &rot);

	// Where the body is drawn, not where its last whole step left it: the
	// same pose UpdateTransformations() gives the object. Whatever asks is
	// about to place something by it - a camera behind a car, a rider in a
	// seat - and placed by the stepped pose it stood still on a frame that
	// took no step and jumped on one that took two, while the car itself,
	// drawn carried forward, moved every frame: the car shook in its own
	// camera.
	Vec3 Box3DPhysics::GetBodyPosition(IPhysicsComponent *pcomp)
	{
		if (!pcomp) return Vec3();
		Box3DBodyHandles* h = GetHandles(pcomp);
		if (!h || !b3Body_IsValid(h->body)) return Vec3();
		b3Pos p;
		b3Quat q;
		DrawnPose(h->body, m_simulationEnabled ? timeInterval : 0.0, p, q);
		return Vec3((f32)p.x, (f32)p.y, (f32)p.z);
	}

	Quaternion Box3DPhysics::GetBodyRotation(IPhysicsComponent *pcomp)
	{
		if (!pcomp) return Quaternion();
		Box3DBodyHandles* h = GetHandles(pcomp);
		if (!h || !b3Body_IsValid(h->body)) return Quaternion();
		b3Pos p;
		b3Quat q;
		DrawnPose(h->body, m_simulationEnabled ? timeInterval : 0.0, p, q);
		return Quaternion((f32)q.s, (f32)q.v.x, (f32)q.v.y, (f32)q.v.z);
	}

	void Box3DPhysics::SetJointSpring(const uint32 joint, const f32 hertz, const f32 damping)
	{
		std::map<uint32, b3JointId>::iterator it = m_joints.find(joint);
		if (it == m_joints.end() || !b3Joint_IsValid(it->second)) return;
		// Only the spherical joints carry a rotational spring; a revolute one
		// has its own and a caller asking for tone on a knee means the cone
		// fallback fired, so both are worth handling.
		const b3JointType type = b3Joint_GetType(it->second);
		const bool on = hertz > 0.f;
		if (type == b3_sphericalJoint)
		{
			b3SphericalJoint_EnableSpring(it->second, on);
			if (on)
			{
				b3SphericalJoint_SetSpringHertz(it->second, hertz);
				b3SphericalJoint_SetSpringDampingRatio(it->second, damping);
				// Target is joint frame B relative to A. Both frames are built
				// from the same world rotation when the joint is created, so
				// identity means "pull back to the pose it died in".
				b3SphericalJoint_SetTargetRotation(it->second, b3Quat_identity);
			}
		}
		else if (type == b3_revoluteJoint)
		{
			b3RevoluteJoint_EnableSpring(it->second, on);
			if (on)
			{
				b3RevoluteJoint_SetSpringHertz(it->second, hertz);
				b3RevoluteJoint_SetSpringDampingRatio(it->second, damping);
				b3RevoluteJoint_SetTargetAngle(it->second, 0.f);
			}
		}
	}

	void Box3DPhysics::DestroyJoint(const uint32 joint)
	{
		std::map<uint32, b3JointId>::iterator it = m_joints.find(joint);
		if (it == m_joints.end()) return;
		if (b3Joint_IsValid(it->second))
			b3DestroyJoint(it->second, true);
		m_joints.erase(it);
	}

	// NULL until CreatePhysicsComponent() has actually built a body for this
	// component, which happens when the scene graph registers it and not when
	// addComponent() returns. Every caller below tests the result, so this is
	// what makes "called too early" a silent no-op rather than a crash.
	//
	// Asking RigidBodyRegistered() rather than just returning the pointer is
	// deliberate: the two are set and cleared together, so today they agree,
	// but the flag is the one that states the intent. A handle that is only
	// valid while registered should be gated on registration, not on a
	// pointer value that happens to track it.
	Box3DBodyHandles* Box3DPhysics::GetHandles(IPhysicsComponent* pcomp)
	{
		if (pcomp == NULL || !pcomp->RigidBodyRegistered()) return NULL;
		return static_cast<Box3DBodyHandles*>(pcomp->GetRigidBodyPTR());
	}

	IPhysicsComponent* Box3DPhysics::ComponentFromShape(b3ShapeId shapeId)
	{
		if (!b3Shape_IsValid(shapeId)) return NULL;
		b3BodyId body = b3Shape_GetBody(shapeId);
		return static_cast<IPhysicsComponent*>(b3Body_GetUserData(body));
	}

	void Box3DPhysics::DestroyHandles(Box3DBodyHandles* handles)
	{
		if (!handles) return;

		for (size_t i = 0; i < handles->wheelJoints.size(); ++i)
		{
			if (handles->wheelJoints[i].index1 != 0)
				b3DestroyJoint(handles->wheelJoints[i], true);
		}
		handles->wheelJoints.clear();

		for (size_t i = 0; i < handles->wheelBodies.size(); ++i)
		{
			if (handles->wheelBodies[i].index1 != 0)
				b3DestroyBody(handles->wheelBodies[i]);
		}
		handles->wheelBodies.clear();

		if (handles->body.index1 != 0)
			b3DestroyBody(handles->body);
		handles->body = b3_nullBodyId;

		if (handles->ownedHull)
		{
			b3DestroyHull(handles->ownedHull);
			handles->ownedHull = NULL;
		}
		if (handles->ownedMesh)
		{
			b3DestroyMesh(handles->ownedMesh);
			handles->ownedMesh = NULL;
		}
		if (handles->ownedHeightField)
		{
			b3DestroyHeightField(handles->ownedHeightField);
			handles->ownedHeightField = NULL;
		}
		handles->meshVerts.clear();
		handles->meshIndices.clear();

		delete handles;
	}

	void Box3DPhysics::InitPhysics()
	{
		b3WorldDef def = b3DefaultWorldDef();
		// Stress piles easily hit the default 400 m/s cap and tunnel through walls.
		def.maximumLinearSpeed = m_maxLinearSpeed;
		def.contactHertz = 60.f;
		def.contactDampingRatio = 10.f;
		def.createDebugShape = PhysicsDebugDraw::CreateDebugShapeCallback;
		def.destroyDebugShape = PhysicsDebugDraw::DestroyDebugShapeCallback;
		def.workerCount = JobSystem::Instance().WorkerCount() + 1; // + the stepping thread
		def.enqueueTask = EnqueuePhysicsTask;
		def.finishTask = FinishPhysicsTask;
		def.userTaskContext = NULL;
		m_world = b3CreateWorld(&def);
		b3World_SetGravity(m_world, ToB3(Vec3(0.f, -9.8f, 0.f)));
		physicsInitialized = true;
		lastTime = 0;
		timeInterval = 0;
		// Runtime (demos, games) simulates by default. The editor disables
		// this in edit mode and re-enables only during Play.
		m_simulationEnabled = true;
	}

	namespace {

		// A wheel's own axes in chassis space: up its suspension, and along
		// its axle at right angles to that.
		void WheelAxes(const VehicleWheel &wheel, b3Vec3 &up, b3Vec3 &axle)
		{
			up = b3Neg(ToB3(wheel.Direction));
			up = (b3LengthSquared(up) < 1e-6f) ? b3Vec3_axisY : b3Normalize(up);
			axle = ToB3(wheel.Axle);
			axle = b3Sub(axle, b3MulSV(b3Dot(axle, up), up));
			axle = (b3LengthSquared(axle) < 1e-6f) ? b3Vec3_axisX : b3Normalize(axle);
		}

		b3Pos OffsetPos(const b3Pos &p, const b3Vec3 &v)
		{
			b3Pos r = { p.x + v.x, p.y + v.y, p.z + v.z };
			return r;
		}

		b3Vec3 PosDelta(const b3Pos &a, const b3Pos &b)
		{
			b3Vec3 r = { (float)(a.x - b.x), (float)(a.y - b.y), (float)(a.z - b.z) };
			return r;
		}

		struct WheelRay
		{
			b3BodyId self;
			float fraction;
			b3Vec3 normal;
			bool hit;
		};

		// The closest thing under a wheel that is not the vehicle itself.
		float WheelRayFcn(b3ShapeId shapeId, b3Pos point, b3Vec3 normal, float fraction, uint64_t userMaterialId,
			int triangleIndex, int childIndex, void* context)
		{
			(void)point; (void)userMaterialId; (void)triangleIndex; (void)childIndex;
			WheelRay* ray = (WheelRay*)context;
			if (b3Shape_IsSensor(shapeId)) return -1.f;
			const b3BodyId other = b3Shape_GetBody(shapeId);
			if (B3_ID_EQUALS(other, ray->self)) return -1.f;
			ray->hit = true;
			ray->fraction = fraction;
			ray->normal = normal;
			return fraction;
		}

		// Where a tyre meets the ground, for the friction pass.
		struct WheelContact
		{
			size_t wheel;
			b3Pos point;        // where the tyre pushes along its heading
			b3Pos sidePoint;    // where it pushes sideways: raised toward the weight
			b3Vec3 forward;
			b3Vec3 side;
			float grip;         // the most the tyre can give this step, as an impulse
			float hold;         // the most the brake may give
			float sideScale;
			float longitudinal; // given so far
			float lateral;
		};

		// What an impulse along `axis` at `point` has to move.
		float EffectiveMass(const float invMass, const b3Matrix3 &invInertia, const b3Pos &com, const b3Pos &point, const b3Vec3 &axis)
		{
			const b3Vec3 arm = b3Cross(PosDelta(point, com), axis);
			const float k = invMass + b3Dot(arm, b3MulMV(invInertia, arm));
			return k > 1e-9f ? 1.f / k : 0.f;
		}

	}

	// One step of a vehicle's wheels, run before the solver's.
	//
	// The wheels are rays, not bodies. A wheel that is a body on a joint is a
	// second thing for the solver to hold together with the first: it met
	// every lip in the ground as a wall, it was pulled off its hub in a hard
	// corner, and it needed a mass of its own that the suspension then had to
	// be tuned around. A ray has none of that - it only measures how far the
	// ground is, and everything the wheel does is a force on the chassis.
	void Box3DPhysics::StepVehicle(IPhysicsComponent* pcomp, const f32 dt)
	{
		if (!pcomp || pcomp->GetShape() != CollisionShapes::Vehicle) return;
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		const b3BodyId body = handles->body;
		if (b3Body_GetType(body) != b3_dynamicBody) return;

		PhysicsVehicle* vcomp = static_cast<PhysicsVehicle*>(pcomp);
		std::vector<VehicleWheel> &wheels = vcomp->GetWheels();
		const float mass = b3Body_GetMass(body);
		if (wheels.empty() || mass <= 0.f) return;

		const b3Pos origin = b3Body_GetPosition(body);
		const b3Quat rot = b3Body_GetRotation(body);
		const b3Pos com = b3Body_GetWorldCenterOfMass(body);
		const b3Matrix3 invInertia = b3Body_GetWorldInverseRotationalInertia(body);
		const b3Vec3 gravity = b3World_GetGravity(m_world);
		const float invMass = 1.f / mass;

		// Each wheel carries its share of the vehicle. At its Position the
		// spring gives exactly that share, so the vehicle rests where it was
		// drawn, whatever it weighs and however stiff it is sprung.
		const float share = mass / (float)wheels.size();
		const float load = share * b3Length(gravity);
		float hertz = vcomp->GetSuspensionStiffness();
		if (hertz > 12.f || hertz < 0.5f) hertz = 2.f;
		float ratio = vcomp->GetSuspensionDamping();
		if (ratio > 1.5f || ratio < 0.05f) ratio = 0.6f;
		const float omega = 2.f * 3.14159265358979323846f * hertz;
		const float stiffness = share * omega * omega;
		const float damping = 2.f * ratio * share * omega;
		const float lower = std::min(vcomp->GetSuspensionLowerLimit(), 0.f);
		const float upper = std::max(vcomp->GetSuspensionUpperLimit(), 0.f);

		const float engine = vcomp->GetEngineForce();
		const float brake = std::max(vcomp->GetBreakingForce(), 0.f);
		const float handBrake = std::max(vcomp->GetHandBrakeForce(), 0.f);
		const uint32 drive = vcomp->GetDriveWheels();
		const float steerClamp = vcomp->GetSteeringClamp() > 0.05f ? vcomp->GetSteeringClamp() : 0.45f;
		const float steer = std::max(-steerClamp, std::min(steerClamp, vcomp->GetVehicleSteering()));

		std::vector<WheelContact> contacts;
		contacts.reserve(wheels.size());

		for (size_t i = 0; i < wheels.size(); ++i)
		{
			VehicleWheel &wheel = wheels[i];
			const bool front = wheel.IsFrontWheel;
			const float radius = wheel.Radius > 0.05f ? wheel.Radius : 0.35f;
			wheel.Steer = front ? steer : 0.f;
			if (wheel.Disabled)
			{
				// no ray, no spring, no grip: hanging at the bottom of its travel
				wheel.InContact = false;
				wheel.Travel = lower;
				wheel.SpinSpeed = 0.f;
				continue;
			}

			b3Vec3 up, axle;
			WheelAxes(wheel, up, axle);
			up = b3RotateVector(rot, up);
			axle = b3RotateVector(rot, axle);
			b3Vec3 forward = b3Cross(axle, up);
			if (wheel.Steer != 0.f)
				forward = b3Add(b3MulSV(cosf(wheel.Steer), forward), b3MulSV(sinf(wheel.Steer), b3Cross(up, forward)));

			// From the top of the travel, down to where the tyre would hang.
			const b3Pos top = OffsetPos(origin, b3Add(b3RotateVector(rot, ToB3(wheel.Position)), b3MulSV(upper, up)));
			const float reach = (upper - lower) + radius;
			WheelRay ray;
			ray.self = body;
			ray.hit = false;
			ray.fraction = 1.f;
			ray.normal = up;
			b3World_CastRay(m_world, top, b3MulSV(-reach, up), b3DefaultQueryFilter(), WheelRayFcn, &ray);

			const bool driven = (drive == VehicleDrive::All) || ((drive == VehicleDrive::Front) == front);
			const float hold = brake + (front ? 0.f : handBrake);
			const bool locked = !front && handBrake > 0.f;

			float push = 0.f;
			float travel = lower;
			b3Pos point = top;
			if (ray.hit && b3Dot(ray.normal, up) > 0.3f)
			{
				const float distance = ray.fraction * reach;
				travel = upper - (distance - radius);
				point = OffsetPos(top, b3MulSV(-distance, up));
				const b3Vec3 velocity = b3Body_GetWorldPointVelocity(body, point);
				push = load + stiffness * travel - damping * b3Dot(velocity, up);
				// past the end of its travel: the bump stop
				if (travel > upper) push += 6.f * stiffness * (travel - upper);
				push = std::max(0.f, std::min(push, 6.f * load));
			}

			wheel.InContact = push > 0.f;
			if (wheel.InContact)
			{
				wheel.Travel = std::min(travel, upper + 0.03f);
				b3Body_ApplyForce(body, b3MulSV(push, ray.normal), point, true);

				WheelContact contact;
				contact.wheel = i;
				contact.point = point;
				// On the ground: the heading without its climb, and across it.
				b3Vec3 heading = b3Sub(forward, b3MulSV(b3Dot(forward, ray.normal), ray.normal));
				if (b3LengthSquared(heading) < 1e-6f) continue;
				contact.forward = b3Normalize(heading);
				contact.side = b3Cross(ray.normal, contact.forward);
				// A sideways push at the ground rolls the body about its
				// weight. RollInfluence is how much of that is let through.
				const float roll = std::max(0.f, std::min(1.f, wheel.RollInfluence));
				const float rise = b3Dot(PosDelta(com, point), up) * (1.f - roll);
				contact.sidePoint = OffsetPos(point, b3MulSV(std::max(rise, 0.f), up));
				contact.grip = (wheel.Friction > 0.f ? wheel.Friction : 1.f) * push * dt;
				contact.hold = std::min(hold * dt, contact.grip);
				// a wheel that is not turning has no say in where it slides
				contact.sideScale = locked ? 0.7f : 1.f;
				contact.longitudinal = 0.f;
				contact.lateral = 0.f;
				if (hold <= 0.f && driven && engine != 0.f)
				{
					contact.longitudinal = std::max(-contact.grip, std::min(contact.grip, engine * dt));
					b3Body_ApplyLinearImpulse(body, b3MulSV(contact.longitudinal, contact.forward), point, true);
				}
				contacts.push_back(contact);

				const float along = b3Dot(b3Body_GetWorldPointVelocity(body, point), contact.forward);
				wheel.SpinSpeed = locked ? 0.f : along / radius;
			}
			else
			{
				// hanging: the hub drops to the end of its travel
				wheel.Travel = std::max(lower, wheel.Travel - 1.5f * dt);
				if (hold > 0.f) wheel.SpinSpeed = 0.f;
				else if (driven && engine != 0.f) wheel.SpinSpeed += (engine > 0.f ? 1.f : -1.f) * 40.f * dt;
				else wheel.SpinSpeed *= std::max(0.f, 1.f - 0.6f * dt);
				wheel.SpinSpeed = std::max(-90.f, std::min(90.f, wheel.SpinSpeed));
			}
			wheel.Spin = fmodf(wheel.Spin + wheel.SpinSpeed * dt, 2.f * 3.14159265358979323846f);
		}

		// Tyres hold the ground: sideways always, along their heading when
		// braked. Each takes out the slip it sees - and what gravity is about
		// to add this step, or a car parked across a hill creeps down it - as
		// far as its grip allows. A few rounds, one wheel after another, so
		// that four tyres on one body agree instead of each doing the whole
		// job and the body being thrown back the other way.
		for (int round = 0; round < 4; ++round)
		{
			for (size_t c = 0; c < contacts.size(); ++c)
			{
				WheelContact &contact = contacts[c];
				if (contact.hold > 0.f)
				{
					const b3Vec3 velocity = b3Body_GetWorldPointVelocity(body, contact.point);
					const float slip = b3Dot(velocity, contact.forward) + b3Dot(gravity, contact.forward) * dt;
					const float wanted = contact.longitudinal
						- EffectiveMass(invMass, invInertia, com, contact.point, contact.forward) * slip;
					const float given = std::max(-contact.hold, std::min(contact.hold, wanted));
					b3Body_ApplyLinearImpulse(body, b3MulSV(given - contact.longitudinal, contact.forward), contact.point, true);
					contact.longitudinal = given;
				}

				const float room = contact.grip * contact.grip - contact.longitudinal * contact.longitudinal;
				const float limit = (room > 0.f ? sqrtf(room) : 0.f) * contact.sideScale;
				const b3Vec3 velocity = b3Body_GetWorldPointVelocity(body, contact.sidePoint);
				const float slip = b3Dot(velocity, contact.side) + b3Dot(gravity, contact.side) * dt;
				const float wanted = contact.lateral
					- EffectiveMass(invMass, invInertia, com, contact.sidePoint, contact.side) * slip;
				const float given = std::max(-limit, std::min(limit, wanted));
				b3Body_ApplyLinearImpulse(body, b3MulSV(given - contact.lateral, contact.side), contact.sidePoint, true);
				contact.lateral = given;
			}
		}
	}

	void Box3DPhysics::Update(const f64 &time, const uint32 steps)
	{
		PYROS_PROFILE_SCOPE("Physics.Update");

		if (m_world.index1 == 0) return;
		m_hits.clear();     // (GetHits: this update's)

		// Fixed-step accumulator: variable frame dt (especially under load)
		// was detonating contact islands so containment looked like walls crumbled.
		timeInterval += time;
		const float fixed = m_fixedStep;
		int maxSteps = (int)steps;
		if (maxSteps < 1) maxSteps = 1;
		if (maxSteps > (int)MaxPhysicsCatchUpSteps()) maxSteps = (int)MaxPhysicsCatchUpSteps(); // see PhysicsStepping.h
		// (the cap is in 60 Hz steps' worth of time: a faster step rate runs more of them)
		if (fixed < 1.f / 60.f) maxSteps = (int)std::ceil((f64)maxSteps * (1.0 / 60.0) / (f64)fixed);

		int willRun = (int)(timeInterval / (f64)fixed);
		if (willRun > maxSteps) willRun = maxSteps;

		// Forces asked for this frame, shared over the steps it runs (see m_held).
		{
			f64 span = time;
			if (span < 0.0) span = 0.0;
			// (a frame longer than the steps it gets - a stall - pushes for the time that is simulated)
			if (span > (willRun + 1) * (f64)fixed) span = (willRun + 1) * (f64)fixed;
			for (size_t i = 0; i < m_held.size();)
			{
				HeldForce &h = m_held[i];
				if (!b3Body_IsValid(h.body)) { m_held.erase(m_held.begin() + (std::ptrdiff_t)i); continue; }
				h.owed = b3Add(h.owed, b3MulSV((float)span, h.force));
				h.owedAngular = b3Add(h.owedAngular, b3MulSV((float)span, h.torque));
				if (willRun > 0)
				{
					const float over = 1.f / ((float)willRun * fixed);
					h.force = b3MulSV(over, h.owed);
					h.torque = b3MulSV(over, h.owedAngular);
					h.owed = h.owedAngular = b3Vec3_zero;
					++i;
				}
				else
				{
					h.force = h.torque = b3Vec3_zero;
					const bool nothing = h.owed.x == 0.f && h.owed.y == 0.f && h.owed.z == 0.f
						&& h.owedAngular.x == 0.f && h.owedAngular.y == 0.f && h.owedAngular.z == 0.f;
					if (nothing) m_held.erase(m_held.begin() + (std::ptrdiff_t)i); else ++i;
				}
			}
		}

		int taken = 0;
		while (taken < willRun)
		{
			// (Box3D forgets a force once it has stepped: each step is given its own)
			for (size_t i = 0; i < m_held.size(); i++)
			{
				const HeldForce &h = m_held[i];
				if (!b3Body_IsValid(h.body)) continue;
				if (h.force.x != 0.f || h.force.y != 0.f || h.force.z != 0.f) b3Body_ApplyForceToCenter(h.body, h.force, true);
				if (h.torque.x != 0.f || h.torque.y != 0.f || h.torque.z != 0.f) b3Body_ApplyTorque(h.body, h.torque, true);
			}

			// Motors must be set before the solver step (DemoLauncher steps
			// physics before Scene/Lua UpdateTransformations).
			for (size_t i = 0; i < m_vehicles.size(); ++i)
				StepVehicle(m_vehicles[i], fixed);

			// (what they look up in the world first, all at once: AddStepPrepare)
			if (!m_stepPrepares.empty())
				JobSystem::Instance().ParallelFor((uint32)m_stepPrepares.size(), 1, [this](uint32 begin, uint32 end) {
					for (uint32 i = begin; i < end; i++) if (m_stepPrepares[i].fn) m_stepPrepares[i].fn(); });

			// Per-step callbacks (a car's tyres and springs): their forces act on this step.
			if (!m_stepCallbacks.empty())
			{
				m_inStep = true;
				// (a callback may add or remove callbacks: walk a copy of the ids)
				const std::vector<StepCallback> calls = m_stepCallbacks;
				for (size_t i = 0; i < calls.size(); ++i)
					if (calls[i].fn) calls[i].fn(fixed);
				m_inStep = false;
			}

			b3World_Step(m_world, fixed, 4);
			if (!m_hitListeners.empty()) CollectHits();
			timeInterval -= (f64)fixed;
			++taken;
		}
		if (timeInterval > (f64)fixed * 2.0)
			timeInterval = 0.0;
		// (what the steps were given is done with)
		if (willRun > 0) m_held.clear();

		FrameProfiler::Instance().Counter("Physics.Bodies", (f64)b3World_GetCounters(m_world).bodyCount);
		FrameProfiler::Instance().Counter("Physics.Steps", (f64)taken);

		ProcessCollisionEvents();
	}

	void Box3DPhysics::ProcessCollisionEvents()
	{
		b3ContactEvents contacts = b3World_GetContactEvents(m_world);
		// PYROS_CONTACT_TRACE=1: the contacts begun each step, and whose
		static const bool contactTrace = getenv("PYROS_CONTACT_TRACE") != NULL;
		if (contactTrace && (contacts.beginCount > 0 || contacts.endCount > 0))
		{
			fprintf(stderr, "[contact] %d begun, %d ended\n", contacts.beginCount, contacts.endCount);
			for (int i = 0; i < contacts.beginCount && i < 4; ++i)
			{
				IPhysicsComponent* a = ComponentFromShape(contacts.beginEvents[i].shapeIdA);
				IPhysicsComponent* b = ComponentFromShape(contacts.beginEvents[i].shapeIdB);
				fprintf(stderr, "[contact]   %s / %s\n", a && a->GetOwner() ? a->GetOwner()->GetName().c_str() : "?", b && b->GetOwner() ? b->GetOwner()->GetName().c_str() : "?");
			}
		}
		for (int i = 0; i < contacts.beginCount; ++i)
		{
			IPhysicsComponent* a = ComponentFromShape(contacts.beginEvents[i].shapeIdA);
			IPhysicsComponent* b = ComponentFromShape(contacts.beginEvents[i].shapeIdB);
			if (!a || !b || a == b) continue;
			std::pair<IPhysicsComponent*, IPhysicsComponent*> pair = (a < b) ? std::make_pair(a, b) : std::make_pair(b, a);
			if (m_touchingPairs.insert(pair).second)
			{
				if (pair.first->OnCollisionEnter) pair.first->OnCollisionEnter(pair.second);
				if (pair.second->OnCollisionEnter) pair.second->OnCollisionEnter(pair.first);
			}
		}
		for (int i = 0; i < contacts.endCount; ++i)
		{
			IPhysicsComponent* a = ComponentFromShape(contacts.endEvents[i].shapeIdA);
			IPhysicsComponent* b = ComponentFromShape(contacts.endEvents[i].shapeIdB);
			if (!a || !b || a == b) continue;
			std::pair<IPhysicsComponent*, IPhysicsComponent*> pair = (a < b) ? std::make_pair(a, b) : std::make_pair(b, a);
			if (m_touchingPairs.erase(pair) > 0)
			{
				if (pair.first->OnCollisionExit) pair.first->OnCollisionExit(pair.second);
				if (pair.second->OnCollisionExit) pair.second->OnCollisionExit(pair.first);
			}
		}

		b3SensorEvents sensors = b3World_GetSensorEvents(m_world);
		for (int i = 0; i < sensors.beginCount; ++i)
		{
			IPhysicsComponent* a = ComponentFromShape(sensors.beginEvents[i].sensorShapeId);
			IPhysicsComponent* b = ComponentFromShape(sensors.beginEvents[i].visitorShapeId);
			if (!a || !b || a == b) continue;
			std::pair<IPhysicsComponent*, IPhysicsComponent*> pair = (a < b) ? std::make_pair(a, b) : std::make_pair(b, a);
			if (m_touchingPairs.insert(pair).second)
			{
				if (pair.first->OnCollisionEnter) pair.first->OnCollisionEnter(pair.second);
				if (pair.second->OnCollisionEnter) pair.second->OnCollisionEnter(pair.first);
			}
		}
		for (int i = 0; i < sensors.endCount; ++i)
		{
			IPhysicsComponent* a = ComponentFromShape(sensors.endEvents[i].sensorShapeId);
			IPhysicsComponent* b = ComponentFromShape(sensors.endEvents[i].visitorShapeId);
			if (!a || !b || a == b) continue;
			std::pair<IPhysicsComponent*, IPhysicsComponent*> pair = (a < b) ? std::make_pair(a, b) : std::make_pair(b, a);
			if (m_touchingPairs.erase(pair) > 0)
			{
				if (pair.first->OnCollisionExit) pair.first->OnCollisionExit(pair.second);
				if (pair.second->OnCollisionExit) pair.second->OnCollisionExit(pair.first);
			}
		}
	}

	void Box3DPhysics::EnableDebugDraw()
	{
		m_debugDraw.reset(new PhysicsDebugDraw());
		m_draw = m_debugDraw->CreateDraw();
	}

	void Box3DPhysics::SetDebugRenderer(DebugRenderer* renderer)
	{
		if (m_debugDraw)
			m_debugDraw->SetDebugRenderer(renderer);
	}

	void Box3DPhysics::RenderDebugDraw(Projection projection, GameObject* Camera)
	{
		if (!m_debugDraw || m_world.index1 == 0 || !Camera) return;

		// Examples/lua never call SetDebugRenderer - lazily own one.
		// SceneEditor installs a shared renderer first, so this is a no-op.
		m_debugDraw->EnsureDebugRenderer();

		// Broad-phase cull uses drawingBounds. Box3D asserts b3IsValidAABB
		// (finite, lower <= upper) - a NaN/Inf camera world position from a
		// broken orbit/zoom/scene-cam transform must not reach b3World_Draw.
		Vec3 camPos = Camera->GetWorldPosition();
		if (!std::isfinite(camPos.x) || !std::isfinite(camPos.y) || !std::isfinite(camPos.z))
			camPos = Vec3(0.f, 0.f, 0.f);
		const f32 extent = 500.f;
		m_draw.drawingBounds.lowerBound = { camPos.x - extent, camPos.y - extent, camPos.z - extent };
		m_draw.drawingBounds.upperBound = { camPos.x + extent, camPos.y + extent, camPos.z + extent };

		// Owned renderer (a game, a demo): this frame's shapes alone, for the host to take. Shared (SceneEditor): only
		// appended - a clear would wipe the gizmos and bounds already in it.
		if (m_debugDraw->OwnsDebugRenderer()) m_debugDraw->ClearBuffers();
		b3World_Draw(m_world, &m_draw, B3_DEFAULT_MASK_BITS);
		(void)projection;
	}

	DebugRenderer* Box3DPhysics::GetDebugRenderer()
	{
		return m_debugDraw ? m_debugDraw->GetDebugRenderer() : nullptr;
	}

	void Box3DPhysics::DisableDebugDraw()
	{
		m_debugDraw.reset();
		m_draw = b3DefaultDebugDraw();
	}

	void Box3DPhysics::EndPhysics()
	{
		DisableDebugDraw();
		if (m_world.index1 != 0)
		{
			b3DestroyWorld(m_world);
			m_world = b3_nullWorldId;
		}
		m_touchingPairs.clear();
		m_vehicles.clear();
		physicsInitialized = false;
	}

	b3ShapeDef Box3DPhysics::MakeShapeDef(IPhysicsComponent* pcomp) const
	{
		b3ShapeDef def = b3DefaultShapeDef();
		def.density = ShapeDensity(pcomp);
		// Contact events on every stress-test sphere dominate CPU past a few
		// thousand bodies and feed the same frame-time spiral. Opt in via
		// callbacks if a demo needs OnCollisionEnter (main.lua etc. can set
		// enableContactEvents after creation later if required).
		// (asked for by a body with a collision callback - see ListenForCollisions)
		def.enableContactEvents = pcomp->WantsContactEvents();
		def.baseMaterial.restitution = 0.f;
		def.baseMaterial.friction = 0.5f;
		if (pcomp->IsGhost())
		{
			def.isSensor = true;
			def.enableSensorEvents = true;
			def.density = 0.f;
		}
		def.userData = pcomp;
		return def;
	}

	b3BodyDef Box3DPhysics::MakeBodyDef(IPhysicsComponent* pcomp) const
	{
		b3BodyDef def = b3DefaultBodyDef();
		const f32 mass = pcomp->GetMass();
		def.type = (mass == 0.f || pcomp->IsGhost()) ? b3_staticBody : b3_dynamicBody;
		if (def.type == b3_staticBody)
		{
			def.motionLocks.linearX = true;
			def.motionLocks.linearY = true;
			def.motionLocks.linearZ = true;
			def.motionLocks.angularX = true;
			def.motionLocks.angularY = true;
			def.motionLocks.angularZ = true;
		}
		if (pcomp->GetOwner())
		{
			Vec3 p;
			WorldPose(pcomp->GetOwner(), p, def.rotation);
			def.position = ToB3Pos(p);
		}
		def.userData = pcomp;
		return def;
	}

	void Box3DPhysics::AttachShapes(IPhysicsComponent* pcomp, Box3DBodyHandles* handles, b3BodyId body, const b3ShapeDef &shapeDef)
	{
		switch (pcomp->GetShape())
		{
		case CollisionShapes::Box:
		{
			PhysicsBox* box = static_cast<PhysicsBox*>(pcomp);
			b3BoxHull hull = b3MakeBoxHull(box->GetWidth(), box->GetHeight(), box->GetDepth());
			b3CreateHullShape(body, &shapeDef, &hull.base);
		}
		break;
		case CollisionShapes::Sphere:
		{
			PhysicsSphere* sphere = static_cast<PhysicsSphere*>(pcomp);
			b3Sphere s;
			s.center = b3Vec3_zero;
			s.radius = sphere->GetRadius();
			b3CreateSphereShape(body, &shapeDef, &s);
		}
		break;
		case CollisionShapes::Capsule:
		{
			PhysicsCapsule* capsule = static_cast<PhysicsCapsule*>(pcomp);
			const f32 half = capsule->GetHeight() * 0.5f;
			b3Capsule c;
			c.center1 = ToB3(Vec3(0.f, -half, 0.f));
			c.center2 = ToB3(Vec3(0.f, half, 0.f));
			c.radius = capsule->GetRadius();
			b3CreateCapsuleShape(body, &shapeDef, &c);
		}
		break;
		case CollisionShapes::Cone:
		{
			PhysicsCone* cone = static_cast<PhysicsCone*>(pcomp);
			handles->ownedHull = b3CreateCone(cone->GetHeight(), cone->GetRadius(), 0.f, 16);
			if (handles->ownedHull)
				b3CreateHullShape(body, &shapeDef, handles->ownedHull);
		}
		break;
		case CollisionShapes::Cylinder:
		{
			PhysicsCylinder* cylinder = static_cast<PhysicsCylinder*>(pcomp);
			handles->ownedHull = b3CreateCylinder(cylinder->GetHeight(), cylinder->GetRadius(), 0.f, 16);
			if (handles->ownedHull)
				b3CreateHullShape(body, &shapeDef, handles->ownedHull);
		}
		break;
		case CollisionShapes::StaticPlane:
		{
			PhysicsStaticPlane* plane = static_cast<PhysicsStaticPlane*>(pcomp);
			Vec3 n = plane->GetNormal();
			const f32 len = n.magnitude();
			if (len > 1e-6f) n = n * (1.f / len);
			else n = Vec3(0.f, 1.f, 0.f);

			b3BoxHull hull = b3MakeBoxHull(1000.f, 0.05f, 1000.f);
			b3CreateHullShape(body, &shapeDef, &hull.base);

			b3Quat rot = b3ComputeQuatBetweenUnitVectors(b3Vec3_axisY, ToB3(n));
			b3Pos pos = ToB3Pos(n * plane->GetConstant());
			b3Body_SetTransform(body, pos, rot);
		}
		break;
		case CollisionShapes::ConvexHull:
		{
			PhysicsConvexHull* hullComp = static_cast<PhysicsConvexHull*>(pcomp);
			handles->ownedHull = CreateHullFromVertices(hullComp->GetPoints());
			if (handles->ownedHull)
				b3CreateHullShape(body, &shapeDef, handles->ownedHull);
		}
		break;
		case CollisionShapes::ConvexTriangleMesh:
		{
			PhysicsConvexTriangleMesh* mesh = static_cast<PhysicsConvexTriangleMesh*>(pcomp);
			handles->ownedHull = CreateHullFromVertices(mesh->GetVertexData());
			if (handles->ownedHull)
				b3CreateHullShape(body, &shapeDef, handles->ownedHull);
		}
		break;
		case CollisionShapes::TriangleMesh:
		{
			PhysicsTriangleMesh* mesh = static_cast<PhysicsTriangleMesh*>(pcomp);
			FillMeshBuffers(mesh->GetVertexData(), mesh->GetIndexData(), handles->meshVerts, handles->meshIndices);

			const int triCount = (int)handles->meshIndices.size() / 3;
			if (triCount > 0 && !handles->meshVerts.empty())
			{
				b3MeshDef def = {};
				def.vertices = handles->meshVerts.data();
				def.indices = handles->meshIndices.data();
				def.vertexCount = (int)handles->meshVerts.size();
				def.triangleCount = triCount;
				// (the triangles' shared edges found - and the vertices at one point made one, so that they are found - for
				// Box3D to take a contact on an edge between two of them as the surface's, not as a wall: without it a car's
				// floor sliding over a smooth hairpin's road met the seam between two triangles head on and stopped dead in
				// one step - 56 to 9 km/h - Catalunya's turn 10, cars wrecked there lap after lap. PYROS_MESH_EDGES=0: as before)
				static const bool edges = !(getenv("PYROS_MESH_EDGES") && getenv("PYROS_MESH_EDGES")[0] == '0');
				def.weldVertices = edges; def.weldTolerance = 0.001f;     // (1 mm: vertices a model split for its own UVs or normals)
				def.identifyEdges = edges;
				handles->ownedMesh = b3CreateMesh(&def, NULL, 0);
				// (a big mesh's tree height: Box3D walks it with a 256-deep stack and drops what is past it)
				if (triCount > 200000)
					fprintf(stderr, "[physics] mesh %d triangles, tree height %d%s\n", triCount,
						handles->ownedMesh ? b3GetHeight(handles->ownedMesh) : -1, handles->ownedMesh ? "" : " (NOT CREATED)");
				// The vertices are the model's own: a model placed at a
				// scale (an import in centimetres at 0.01) collides at
				// that scale, not at the size of the file.
				b3Vec3 meshScale = b3Vec3_one;
				if (pcomp->GetOwner())
				{
					const Vec3 &s = pcomp->GetOwner()->GetScale();
					if (s.x != 0.f && s.y != 0.f && s.z != 0.f) meshScale = { s.x, s.y, s.z };
				}
				if (handles->ownedMesh)
					b3CreateMeshShape(body, &shapeDef, handles->ownedMesh, meshScale);
			}
			// The mesh has its own copy (b3CreateMesh clones them): these were only read to make it.
			std::vector<b3Vec3>().swap(handles->meshVerts);
			std::vector<int32_t>().swap(handles->meshIndices);
		}
		break;
		case CollisionShapes::HeightFieldTerrain:
		{
			PhysicsHeightField* hfComp = static_cast<PhysicsHeightField*>(pcomp);
			const std::shared_ptr<const HeightfieldData> &data = hfComp->GetData();
			if (data && data->samples >= 2)
			{
				b3HeightFieldDef def = {};
				// Only read during creation - the shape keeps its own copy.
				def.heights = const_cast<float*>(&data->heights[0]);
				def.scale = { data->Spacing(), 1.f, data->Spacing() };
				def.countX = (int)data->samples;
				def.countZ = (int)data->samples;
				// The range every tile of this terrain shares, so heights on
				// a border between two tiles quantize to the same value.
				def.globalMinimumHeight = data->rangeMin;
				def.globalMaximumHeight = std::max(data->rangeMax, data->rangeMin + 0.001f);
				// Holes: cells nothing stands on. Read at creation only.
				std::vector<uint8_t> cellMaterials;
				if (data->holes.size() == data->heights.size())
				{
					const uint32 cells = data->samples - 1;
					cellMaterials.resize((size_t)cells * cells);
					for (uint32 r = 0; r < cells; r++)
						for (uint32 c = 0; c < cells; c++)
							cellMaterials[(size_t)r * cells + c] = data->IsHoleCell(c, r) ? B3_HEIGHT_FIELD_HOLE : 0;
					def.materialIndices = &cellMaterials[0];
				}
				handles->ownedHeightField = b3CreateHeightField(&def);
				if (handles->ownedHeightField)
					b3CreateHeightFieldShape(body, &shapeDef, handles->ownedHeightField);
			}
		}
		break;
		case CollisionShapes::MultipleSphere:
		{
			PhysicsMultipleSphere* multi = static_cast<PhysicsMultipleSphere*>(pcomp);
			const std::vector<Vec3> &positions = multi->GetPositions();
			const std::vector<f32> &radii = multi->GetRadius();
			const size_t count = std::min(positions.size(), radii.size());
			for (size_t i = 0; i < count; ++i)
			{
				b3Sphere s;
				s.center = ToB3(positions[i]);
				s.radius = radii[i];
				b3CreateSphereShape(body, &shapeDef, &s);
			}
		}
		break;
		default:
			break;
		};

		if (!pcomp->IsGhost() && pcomp->GetMass() > 0.f)
			b3Body_ApplyMassFromShapes(body);
	}

	void Box3DPhysics::AttachChassisShapes(IPhysicsComponent* chassis, Box3DBodyHandles* handles, b3BodyId body, const b3ShapeDef &shapeDef)
	{
		if (!chassis) return;
		AttachShapes(chassis, handles, body, shapeDef);
	}

	void Box3DPhysics::CreateBody(IPhysicsComponent* pcomp)
	{
		Box3DBodyHandles* handles = new Box3DBodyHandles();
		b3BodyDef bodyDef = MakeBodyDef(pcomp);

		// Dynamic triangle meshes become convex hulls; static meshes stay meshes.
		if (pcomp->GetShape() == CollisionShapes::TriangleMesh && pcomp->GetMass() > 0.f && !pcomp->IsGhost())
		{
			bodyDef.type = b3_dynamicBody;
		}

		handles->body = b3CreateBody(m_world, &bodyDef);
		b3Body_SetUserData(handles->body, pcomp);

		b3ShapeDef shapeDef = MakeShapeDef(pcomp);

		if (pcomp->GetShape() == CollisionShapes::TriangleMesh && pcomp->GetMass() > 0.f && !pcomp->IsGhost())
		{
			// Contacts on triangle meshes are static-only — use a hull for dynamics.
			PhysicsTriangleMesh* mesh = static_cast<PhysicsTriangleMesh*>(pcomp);
			handles->ownedHull = CreateHullFromVertices(mesh->GetVertexData());
			if (handles->ownedHull)
				b3CreateHullShape(handles->body, &shapeDef, handles->ownedHull);
			b3Body_ApplyMassFromShapes(handles->body);
		}
		else
		{
			AttachShapes(pcomp, handles, handles->body, shapeDef);
		}

		pcomp->SaveRigidBodyPTR(handles);
	}

	void Box3DPhysics::CreatePhysicsComponent(IPhysicsComponent* pcomp)
	{
		if (pcomp->GetShape() == CollisionShapes::Vehicle)
		{
			PhysicsVehicle* vehicle = static_cast<PhysicsVehicle*>(pcomp);
			IPhysicsComponent* chassis = vehicle->GetChassis();

			Box3DBodyHandles* handles = new Box3DBodyHandles();
			b3BodyDef bodyDef = b3DefaultBodyDef();
			const f32 chassisMass = chassis ? chassis->GetMass() : 0.f;
			bodyDef.type = (chassisMass == 0.f) ? b3_staticBody : b3_dynamicBody;
			if (pcomp->GetOwner())
			{
				Vec3 p;
				WorldPose(pcomp->GetOwner(), p, bodyDef.rotation);
				bodyDef.position = ToB3Pos(p);
			}
			bodyDef.userData = pcomp;
			bodyDef.enableSleep = false;

			handles->body = b3CreateBody(m_world, &bodyDef);
			b3Body_SetUserData(handles->body, pcomp);

			b3ShapeDef shapeDef = b3DefaultShapeDef();
			shapeDef.density = chassis ? ShapeDensity(chassis) : 0.f;
			shapeDef.enableContactEvents = pcomp->WantsContactEvents() || (chassis && chassis->WantsContactEvents());
			shapeDef.baseMaterial.restitution = 0.f;
			if (pcomp->IsGhost())
			{
				shapeDef.isSensor = true;
				shapeDef.enableSensorEvents = true;
				shapeDef.density = 0.f;
			}
			shapeDef.userData = pcomp;

			if (chassis)
				AttachChassisShapes(chassis, handles, handles->body, shapeDef);

			if (bodyDef.type == b3_dynamicBody)
			{
				// The chassis weighs what it was given. Density is worked out
				// from an estimate of the shape's volume, and for a hull that
				// estimate is 1: without this a car of 1300 kg came out at
				// several tonnes.
				b3MassData md = b3Body_GetMassData(handles->body);
				if (md.mass > 1e-6f)
				{
					const float scale = chassisMass / md.mass;
					md.mass = chassisMass;
					md.inertia.cx = b3MulSV(scale, md.inertia.cx);
					md.inertia.cy = b3MulSV(scale, md.inertia.cy);
					md.inertia.cz = b3MulSV(scale, md.inertia.cz);
				}
				if (vehicle->HasCenterOfMass())
					md.center = ToB3(vehicle->GetCenterOfMass());
				b3Body_SetMassData(handles->body, md);
			}

			pcomp->SaveRigidBodyPTR(handles);
			m_vehicles.push_back(pcomp);

		}
		else
		{
			CreateBody(pcomp);
		}
	}

	void Box3DPhysics::AddWheel(IPhysicsComponent *pcomp, const Vec3 &WheelDirection, const Vec3 &WheelAxle, const f32 WheelRadius, const f32 WheelWidth, const f32 WheelFriction, const f32 WheelRollInfluence, const Vec3 &Position, bool isFrontWheel)
	{
		// Nothing to build: a wheel is a ray cast from the chassis each step,
		// and all there is to it is already in the vehicle's list. See
		// StepVehicle().
		(void)pcomp; (void)WheelDirection; (void)WheelAxle; (void)WheelRadius; (void)WheelWidth;
		(void)WheelFriction; (void)WheelRollInfluence; (void)Position; (void)isFrontWheel;
	}

	// Where a moving body is NOW, for drawing. The world advances in whole
	// 1/60 s steps, and a frame hardly ever lands on one: it takes none, one
	// or two, so a body drawn at its last step stood still one frame and
	// jumped two steps the next - everything simulated juddered against a
	// camera that moves every frame. The part of a step still owed is
	// carried forward along the body's own velocity; the simulation itself
	// is untouched.
	static void DrawnPose(const b3BodyId body, const f64 owed, b3Pos &pos, b3Quat &rot)
	{
		pos = b3Body_GetPosition(body);
		rot = b3Body_GetRotation(body);
		f32 dt = (f32)owed;
		if (dt <= 0.f || !b3Body_IsAwake(body)) return;
		if (dt > 1.f / 60.f) dt = 1.f / 60.f;
		const b3Vec3 v = b3Body_GetLinearVelocity(body);
		const b3Vec3 w = b3Body_GetAngularVelocity(body);
		pos = OffsetPos(pos, b3MulSV(dt, v));
		const f32 speed = b3Length(w);
		if (speed > 1e-4f)
			rot = b3NormalizeQuat(b3MulQuat(b3MakeQuatFromAxisAngle(b3MulSV(1.f / speed, w), speed * dt), rot));
	}

	void Box3DPhysics::UpdateTransformations(IPhysicsComponent* pcomp)
	{
		if (!pcomp->RigidBodyRegistered()) return;
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		if (!b3Body_IsValid(handles->body)) return;

		GameObject* owner = pcomp->GetOwner();
		if (!owner) return;

		// Vehicles report mass 0 on the component (mass lives on the chassis
		// orphan) but are dynamic bodies — must not hit the static path below
		// or the chassis is glued to the GameObject and never simulates.
		if (pcomp->GetShape() == CollisionShapes::Vehicle)
		{
			PhysicsVehicle* vcomp = static_cast<PhysicsVehicle*>(pcomp);
			std::vector<VehicleWheel> &wheels = vcomp->GetWheels();

			// Drive motors are applied in Update() before b3World_Step.
			b3Pos origin;
			b3Quat rot;
			DrawnPose(handles->body, m_simulationEnabled ? timeInterval : 0.0, origin, rot);
			Vec3 lp, le;
			LocalFromWorld(owner, FromB3Pos(origin), rot, lp, le);
			owner->SetPosition(lp);
			owner->SetRotation(le);

			// Each wheel where its suspension, steering and rolling have it.
			for (size_t i = 0; i < wheels.size(); ++i)
			{
				b3Vec3 up, axle;
				WheelAxes(wheels[i], up, axle);
				const b3Quat turned = b3MulQuat(b3MakeQuatFromAxisAngle(up, wheels[i].Steer), b3MakeQuatFromAxisAngle(axle, wheels[i].Spin));
				const b3Vec3 hub = b3Add(ToB3(wheels[i].Position), b3MulSV(wheels[i].Travel, up));
				const b3Pos at = OffsetPos(origin, b3RotateVector(rot, hub));
				Matrix m = FromB3Quat(b3MulQuat(rot, turned)).ConvertToMatrix();
				m.m[12] = (f32)at.x;
				m.m[13] = (f32)at.y;
				m.m[14] = (f32)at.z;
				wheels[i].Transformation = m;
			}
			return;
		}

		// Outside play mode the GameObject is authoritative — push its pose
		// into the body so gizmo/properties edits are not overwritten. Static /
		// sensor bodies always use this path (solver noise must not move walls).
		if (!m_simulationEnabled || pcomp->GetMass() <= 0.f || pcomp->IsGhost())
		{
			Vec3 wp;
			b3Quat wq;
			WorldPose(owner, wp, wq);
			b3Body_SetTransform(handles->body, ToB3Pos(wp), wq);
			return;
		}

		b3Pos drawnAt;
		b3Quat drawnRot;
		DrawnPose(handles->body, timeInterval, drawnAt, drawnRot);
		Vec3 lp, le;
		LocalFromWorld(owner, FromB3Pos(drawnAt), drawnRot, lp, le);
		owner->SetPosition(lp);
		owner->SetRotation(le);
	}

	void Box3DPhysics::EnableContactEvents(IPhysicsComponent* pcomp)
	{
		Box3DBodyHandles* handles = pcomp ? GetHandles(pcomp) : NULL;
		if (getenv("PYROS_CONTACT_TRACE")) fprintf(stderr, "[contact] events asked for by %s (body %s)\n", pcomp && pcomp->GetOwner() ? pcomp->GetOwner()->GetName().c_str() : "?", handles && handles->body.index1 != 0 ? "made" : "not made yet");
		if (!handles || handles->body.index1 == 0 || !b3Body_IsValid(handles->body)) return;      // (not made yet: MakeShapeDef asks)
		const int count = b3Body_GetShapeCount(handles->body);
		if (count <= 0) return;
		std::vector<b3ShapeId> shapes((size_t)count);
		const int got = b3Body_GetShapes(handles->body, &shapes[0], count);
		for (int i = 0; i < got; i++) b3Shape_EnableContactEvents(shapes[i], true);
	}

	void Box3DPhysics::RemovePhysicsComponent(IPhysicsComponent* pcomp)
	{
		if (!pcomp->RigidBodyRegistered()) return;
		m_hitListeners.erase(pcomp); m_hits.erase(pcomp);

		for (size_t i = 0; i < m_vehicles.size(); ++i)
		{
			if (m_vehicles[i] == pcomp)
			{
				m_vehicles.erase(m_vehicles.begin() + (std::ptrdiff_t)i);
				break;
			}
		}

		Box3DBodyHandles* handles = GetHandles(pcomp);
		DestroyHandles(handles);
		pcomp->ClearRigidBodyPTR();

		for (std::set<std::pair<IPhysicsComponent*, IPhysicsComponent*> >::iterator it = m_touchingPairs.begin(); it != m_touchingPairs.end(); )
		{
			if (it->first == pcomp || it->second == pcomp)
				it = m_touchingPairs.erase(it);
			else
				++it;
		}
	}

	RayCastHit Box3DPhysics::RayCast(const Vec3 &from, const Vec3 &to)
	{
		RayCastHit hit;
		if (m_world.index1 == 0) return hit;

		const Vec3 delta = to - from;
		b3RayResult result = b3World_CastRayClosest(m_world, ToB3Pos(from), ToB3(delta), b3DefaultQueryFilter());
		if (result.hit)
		{
			hit.hasHit = true;
			hit.point = FromB3Pos(result.point);
			hit.normal = FromB3(result.normal);
			hit.distance = delta.magnitude() * result.fraction;
			hit.component = ComponentFromShape(result.shapeId);
		}
		return hit;
	}

	void Box3DPhysics::UpdatePosition(IPhysicsComponent *pcomp, const Vec3 &position)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		b3Pos oldPos = b3Body_GetPosition(handles->body);
		b3Quat q = b3Body_GetRotation(handles->body);
		b3Pos newPos = ToB3Pos(position);
		const b3Vec3 delta = { newPos.x - oldPos.x, newPos.y - oldPos.y, newPos.z - oldPos.z };
		b3Body_SetTransform(handles->body, newPos, q);
		b3Body_SetLinearVelocity(handles->body, b3Vec3_zero);
		b3Body_SetAngularVelocity(handles->body, b3Vec3_zero);
		// Teleporting a body has to wake it. b3Body_SetTransform does not,
		// and a sleeping body is not simulated at all - so the new position
		// is where it silently stays. This is what made the editor's second
		// Play do nothing: SceneEditor::SyncPhysicsFromScene() pushes the
		// authored transforms back in on both Stop and Play, but any body
		// that had come to rest during the first run (a stack of boxes that
		// settled, say) was asleep by then, and it stayed asleep through
		// every later Play. Zeroing the velocities above does not wake it
		// either - it is the sleep flag, not the velocity, that gates the
		// solver.
		b3Body_SetAwake(handles->body, true);
		for (size_t i = 0; i < handles->wheelBodies.size(); ++i)
		{
			if (handles->wheelBodies[i].index1 == 0) continue;
			b3Pos wp = b3Body_GetPosition(handles->wheelBodies[i]);
			wp.x += delta.x; wp.y += delta.y; wp.z += delta.z;
			b3Quat wq = b3Body_GetRotation(handles->wheelBodies[i]);
			b3Body_SetTransform(handles->wheelBodies[i], wp, wq);
			b3Body_SetLinearVelocity(handles->wheelBodies[i], b3Vec3_zero);
			b3Body_SetAngularVelocity(handles->wheelBodies[i], b3Vec3_zero);
			b3Body_SetAwake(handles->wheelBodies[i], true);
		}
	}

	void Box3DPhysics::UpdateRotationQuat(IPhysicsComponent *pcomp, const Quaternion &rotation)
	{
		Quaternion n = rotation;
		n.Normalize();
		SetBodyRotation(pcomp, ToB3Quat(n));
	}

	void Box3DPhysics::UpdateRotation(IPhysicsComponent *pcomp, const Vec3 &rotation)
	{
		SetBodyRotation(pcomp, EulerToB3Quat(rotation));
	}

	void Box3DPhysics::SetBodyRotation(IPhysicsComponent *pcomp, const b3Quat &q)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		b3Pos p = b3Body_GetPosition(handles->body);
		b3Body_SetTransform(handles->body, p, q);
		b3Body_SetLinearVelocity(handles->body, b3Vec3_zero);
		b3Body_SetAngularVelocity(handles->body, b3Vec3_zero);
		// See UpdatePosition() - a re-oriented body that is asleep never gets
		// simulated from its new orientation.
		b3Body_SetAwake(handles->body, true);

		if (pcomp->GetShape() == CollisionShapes::Vehicle)
		{
			PhysicsVehicle* vehicle = static_cast<PhysicsVehicle*>(pcomp);
			std::vector<VehicleWheel> &wheels = vehicle->GetWheels();
			const size_t count = std::min(wheels.size(), handles->wheelBodies.size());
			for (size_t i = 0; i < count; ++i)
			{
				if (handles->wheelBodies[i].index1 == 0) continue;
				b3Vec3 worldOffset = b3RotateVector(q, ToB3(wheels[i].Position));
				b3Pos wp = { p.x + worldOffset.x, p.y + worldOffset.y, p.z + worldOffset.z };
				// Same orientation as chassis — spin axis lives in the joint frame.
				b3Body_SetTransform(handles->wheelBodies[i], wp, q);
				b3Body_SetLinearVelocity(handles->wheelBodies[i], b3Vec3_zero);
				b3Body_SetAngularVelocity(handles->wheelBodies[i], b3Vec3_zero);
				b3Body_SetAwake(handles->wheelBodies[i], true);
			}
		}
	}

	void Box3DPhysics::CleanForces(IPhysicsComponent *pcomp)
	{
		// Box3D does not accumulate forces across steps the way Bullet did.
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		b3Body_SetLinearVelocity(handles->body, b3Vec3_zero);
		b3Body_SetAngularVelocity(handles->body, b3Vec3_zero);
		for (size_t i = 0; i < handles->wheelBodies.size(); ++i)
		{
			if (handles->wheelBodies[i].index1 == 0) continue;
			b3Body_SetLinearVelocity(handles->wheelBodies[i], b3Vec3_zero);
			b3Body_SetAngularVelocity(handles->wheelBodies[i], b3Vec3_zero);
		}
	}

	void Box3DPhysics::SetAngularVelocity(IPhysicsComponent *pcomp, const Vec3 &velocity)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		b3Body_SetAngularVelocity(handles->body, ToB3(velocity));
	}

	void Box3DPhysics::SetLinearVelocity(IPhysicsComponent *pcomp, const Vec3 &velocity)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		b3Body_SetLinearVelocity(handles->body, ToB3(velocity));
	}

	void Box3DPhysics::Activate(IPhysicsComponent *pcomp)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		b3Body_SetAwake(handles->body, true);
	}

	// (each step's hits - a step's events are gone after the next - kept for the bodies listened to)
	void Box3DPhysics::CollectHits()
	{
		const b3ContactEvents ev = b3World_GetContactEvents(m_world);
		for (int i = 0; i < ev.hitCount; ++i)
		{
			const b3ContactHitEvent &h = ev.hitEvents[i];
			IPhysicsComponent* a = ComponentFromShape(h.shapeIdA);
			IPhysicsComponent* b = ComponentFromShape(h.shapeIdB);
			for (int side = 0; side < 2; ++side)
			{
				IPhysicsComponent* me = side == 0 ? a : b;
				if (!me || !m_hitListeners.count(me)) continue;
				std::vector<Contact> &list = m_hits[me];
				if (list.size() >= 64) continue;
				Contact c;
				c.point = FromB3Pos(h.point);
				c.normal = side == 0 ? FromB3(h.normal) : FromB3(h.normal) * -1.f;     // (from it to what struck it)
				c.speed = h.approachSpeed;
				c.other = side == 0 ? b : a;
				list.push_back(c);
			}
		}
	}

	void Box3DPhysics::GetHits(IPhysicsComponent *pcomp, std::vector<Contact> &out)
	{
		out.clear();
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		if (m_hitListeners.insert(pcomp).second) b3Body_EnableHitEvents(handles->body, true);
		std::map<IPhysicsComponent*, std::vector<Contact> >::iterator f = m_hits.find(pcomp);
		if (f != m_hits.end()) out.swap(f->second);
	}

	void Box3DPhysics::GetContacts(IPhysicsComponent *pcomp, std::vector<Contact> &out)
	{
		out.clear();
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		const int capacity = b3Body_GetContactCapacity(handles->body);
		if (capacity <= 0) return;
		std::vector<b3ContactData> data((size_t)capacity);
		const int n = b3Body_GetContactData(handles->body, data.data(), capacity);
		for (int i = 0; i < n; ++i)
		{
			const b3ContactData &c = data[i];
			const b3BodyId a = b3Shape_GetBody(c.shapeIdA);
			const bool weAreA = B3_ID_EQUALS(a, handles->body);
			const b3Pos centreA = b3Body_GetWorldCenterOfMass(a);
			IPhysicsComponent* other = ComponentFromShape(weAreA ? c.shapeIdB : c.shapeIdA);
			for (int m = 0; m < c.manifoldCount; ++m)
			{
				const b3Manifold &mf = c.manifolds[m];
				// (the manifold's normal runs from A to B: from this body to the other, whichever it is)
				const Vec3 nrm = weAreA ? FromB3(mf.normal) : FromB3(mf.normal) * -1.f;
				for (int k = 0; k < mf.pointCount; ++k)
				{
					const b3ManifoldPoint &mp = mf.points[k];
					if (mp.separation > 0.02f) continue;     // (speculative: not touching yet)
					Contact ct;
					ct.point = FromB3Pos(centreA) + FromB3(mp.anchorA);
					ct.normal = nrm;
					ct.impulse = mp.totalNormalImpulse;
					ct.speed = mp.normalVelocity < 0.f ? -mp.normalVelocity : 0.f;
					ct.other = other;
					out.push_back(ct);
				}
			}
		}
	}

	Vec3 Box3DPhysics::GetLinearVelocity(IPhysicsComponent *pcomp)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return Vec3();
		return FromB3(b3Body_GetLinearVelocity(handles->body));
	}

	Vec3 Box3DPhysics::GetAngularVelocity(IPhysicsComponent *pcomp)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return Vec3();
		return FromB3(b3Body_GetAngularVelocity(handles->body));
	}

	void Box3DPhysics::ApplyCentralForce(IPhysicsComponent *pcomp, const Vec3 &force)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		if (m_inStep) { b3Body_ApplyForceToCenter(handles->body, ToB3(force), true); return; }
		// (kept for Update to hand to its steps - see m_held)
		HeldForce &h = HeldFor(handles->body);
		h.force = b3Add(h.force, ToB3(force));
	}

	Box3DPhysics::HeldForce& Box3DPhysics::HeldFor(const b3BodyId body)
	{
		for (size_t i = 0; i < m_held.size(); i++)
			if (m_held[i].body.index1 == body.index1 && m_held[i].body.world0 == body.world0 && m_held[i].body.generation == body.generation)
				return m_held[i];
		HeldForce h;
		h.body = body;
		h.force = h.torque = h.owed = h.owedAngular = b3Vec3_zero;
		m_held.push_back(h);
		return m_held.back();
	}

	void Box3DPhysics::ApplyCentralImpulse(IPhysicsComponent *pcomp, const Vec3 &impulse)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		b3Body_ApplyLinearImpulseToCenter(handles->body, ToB3(impulse), true);
	}

	void Box3DPhysics::ApplyImpulseAtPoint(IPhysicsComponent *pcomp, const Vec3 &impulse, const Vec3 &worldPoint)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		b3Body_ApplyLinearImpulse(handles->body, ToB3(impulse), ToB3Pos(worldPoint), true);
	}

	void Box3DPhysics::ApplyForceAtPoint(IPhysicsComponent *pcomp, const Vec3 &force, const Vec3 &worldPoint)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		if (m_inStep) { b3Body_ApplyForce(handles->body, ToB3(force), ToB3Pos(worldPoint), true); return; }
		// (off the centre of mass, it also turns the body)
		const b3Pos c = b3Body_GetWorldCenterOfMass(handles->body);
		const b3Vec3 f = ToB3(force);
		b3Vec3 r;
		r.x = (float)(worldPoint.x - c.x); r.y = (float)(worldPoint.y - c.y); r.z = (float)(worldPoint.z - c.z);
		HeldForce &h = HeldFor(handles->body);
		h.force = b3Add(h.force, f);
		h.torque = b3Add(h.torque, b3Cross(r, f));
	}

	void Box3DPhysics::SetMass(IPhysicsComponent *pcomp, const f32 mass)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;

		if (mass <= 0.f)
		{
			b3Body_SetType(handles->body, b3_staticBody);
			const b3MotionLocks locks = { true, true, true, true, true, true };
			b3Body_SetMotionLocks(handles->body, locks);
			b3Body_SetLinearVelocity(handles->body, b3Vec3_zero);
			b3Body_SetAngularVelocity(handles->body, b3Vec3_zero);
			return;
		}

		b3Body_SetType(handles->body, b3_dynamicBody);
		const b3MotionLocks unlock = {};
		b3Body_SetMotionLocks(handles->body, unlock);

		// Static bodies are created with zero density; refresh from the
		// authored mass before applying so static->dynamic actually simulates.
		const float density = ShapeDensity(pcomp);
		const int shapeCount = b3Body_GetShapeCount(handles->body);
		if (shapeCount > 0)
		{
			std::vector<b3ShapeId> shapes((size_t)shapeCount);
			b3Body_GetShapes(handles->body, shapes.data(), shapeCount);
			for (int i = 0; i < shapeCount; ++i)
				b3Shape_SetDensity(shapes[i], density, false);
			b3Body_ApplyMassFromShapes(handles->body);
			return;
		}

		b3MassData md = b3Body_GetMassData(handles->body);
		const float oldMass = md.mass > 1e-6f ? md.mass : 1.f;
		const float scale = mass / oldMass;
		md.mass = mass;
		md.inertia.cx.x *= scale; md.inertia.cx.y *= scale; md.inertia.cx.z *= scale;
		md.inertia.cy.x *= scale; md.inertia.cy.y *= scale; md.inertia.cy.z *= scale;
		md.inertia.cz.x *= scale; md.inertia.cz.y *= scale; md.inertia.cz.z *= scale;
		b3Body_SetMassData(handles->body, md);
	}

	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateBox(const f32 width, const f32 height, const f32 depth, const f32 mass, bool ghost)
	{
		return std::make_shared<PhysicsBox>(this, width, height, depth, mass, ghost);
	}
	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateCapsule(const f32 radius, const f32 height, const f32 mass, bool ghost)
	{
		return std::make_shared<PhysicsCapsule>(this, radius, height, mass, ghost);
	}
	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateCone(const f32 radius, const f32 height, const f32 mass, bool ghost)
	{
		return std::make_shared<PhysicsCone>(this, radius, height, mass, ghost);
	}
	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateConvexHull(const std::vector<Vec3> &points, const f32 mass, bool ghost)
	{
		return std::make_shared<PhysicsConvexHull>(this, points, mass, ghost);
	}
	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateConvexTriangleMesh(RenderingComponent* rcomp, const f32 mass, bool ghost)
	{
		return std::make_shared<PhysicsConvexTriangleMesh>(this, rcomp, mass, ghost);
	}
	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateConvexTriangleMesh(const std::vector<uint32> &index, const std::vector<Vec3> &vertex, const f32 mass, bool ghost)
	{
		return std::make_shared<PhysicsConvexTriangleMesh>(this, index, vertex, mass, ghost);
	}
	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateCylinder(const f32 radius, const f32 height, const f32 mass, bool ghost)
	{
		return std::make_shared<PhysicsCylinder>(this, radius, height, mass, ghost);
	}
	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateMultipleSphere(const std::vector<Vec3> &positions, const std::vector<f32> &radius, const f32 mass, bool ghost)
	{
		return std::make_shared<PhysicsMultipleSphere>(this, positions, radius, mass, ghost);
	}
	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateSphere(const f32 radius, const f32 mass, bool ghost)
	{
		return std::make_shared<PhysicsSphere>(this, radius, mass, ghost);
	}
	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateStaticPlane(const Vec3 &Normal, const f32 Constant, const f32 mass, bool ghost)
	{
		return std::make_shared<PhysicsStaticPlane>(this, Normal, Constant, mass, ghost);
	}
	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateTriangleMesh(RenderingComponent* rcomp, const f32 mass, bool ghost)
	{
		return std::make_shared<PhysicsTriangleMesh>(this, rcomp, mass, ghost);
	}
	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateTriangleMesh(const std::vector<uint32> &index, const std::vector<Vec3> &vertex, const f32 mass, bool ghost)
	{
		return std::make_shared<PhysicsTriangleMesh>(this, index, vertex, mass, ghost);
	}
	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateHeightField(const std::shared_ptr<const HeightfieldData> &data)
	{
		return std::make_shared<PhysicsHeightField>(this, data);
	}
	std::shared_ptr<IPhysicsComponent> Box3DPhysics::CreateVehicle(const std::shared_ptr<IPhysicsComponent> &ChassisShape, bool ghost)
	{
		return std::make_shared<PhysicsVehicle>(this, ChassisShape, ghost);
	}

}


namespace p3d {

	// ---- Step rate, per-step callbacks, filtered rays, mass properties (see IPhysics) ----

	void Box3DPhysics::SetStepRate(const f32 hz)
	{
		const f32 h = hz < 30.f ? 30.f : (hz > 2000.f ? 2000.f : hz);
		m_fixedStep = 1.f / h;
	}

	void Box3DPhysics::SetMaximumLinearSpeed(const f32 metresPerSecond)
	{
		m_maxLinearSpeed = metresPerSecond < 1.f ? 1.f : metresPerSecond;
		if (m_world.index1 != 0) b3World_SetMaximumLinearSpeed(m_world, m_maxLinearSpeed);
	}

	uint32 Box3DPhysics::AddStepCallback(const std::function<void(f32)> &fn)
	{
		StepCallback c;
		c.id = m_nextStepCallback++;
		c.fn = fn;
		m_stepCallbacks.push_back(c);
		return c.id;
	}

	void Box3DPhysics::RemoveStepCallback(const uint32 id)
	{
		for (size_t i = 0; i < m_stepCallbacks.size(); ++i)
			if (m_stepCallbacks[i].id == id) { m_stepCallbacks.erase(m_stepCallbacks.begin() + (std::ptrdiff_t)i); return; }
	}

	uint32 Box3DPhysics::AddStepPrepare(const std::function<void()> &fn)
	{
		StepPrepare c; c.id = m_nextStepCallback++; c.fn = fn;
		m_stepPrepares.push_back(c);
		return c.id;
	}

	void Box3DPhysics::RemoveStepPrepare(const uint32 id)
	{
		for (size_t i = 0; i < m_stepPrepares.size(); ++i)
			if (m_stepPrepares[i].id == id) { m_stepPrepares.erase(m_stepPrepares.begin() + (std::ptrdiff_t)i); return; }
	}

	namespace {
		struct IgnoringRay {
			b3BodyId ignore;
			bool hit;
			b3ShapeId shape;
			b3Pos point;
			b3Vec3 normal;
			float fraction;
		};
		float IgnoringRayHit(b3ShapeId shapeId, b3Pos point, b3Vec3 normal, float fraction, uint64_t, int, int, void* context)
		{
			IgnoringRay* r = (IgnoringRay*)context;
			const b3BodyId body = b3Shape_GetBody(shapeId);
			if (r->ignore.index1 != 0 && body.index1 == r->ignore.index1 && body.world0 == r->ignore.world0 && body.generation == r->ignore.generation)
				return -1.f; // pass through: keep looking
			if (b3Shape_IsSensor(shapeId)) return -1.f;
			r->hit = true;
			r->shape = shapeId;
			r->point = point;
			r->normal = normal;
			r->fraction = fraction;
			return fraction; // clip the ray here: only something closer can win now
		}
	}

	RayCastHit Box3DPhysics::RayCastIgnoring(const Vec3 &from, const Vec3 &to, IPhysicsComponent* ignore)
	{
		RayCastHit hit;
		if (m_world.index1 == 0) return hit;
		IgnoringRay r;
		Box3DBodyHandles* handles = ignore ? GetHandles(ignore) : NULL;
		r.ignore = handles ? handles->body : b3_nullBodyId;
		r.hit = false;
		r.fraction = 1.f;
		const Vec3 delta = to - from;
		b3World_CastRay(m_world, ToB3Pos(from), ToB3(delta), b3DefaultQueryFilter(), IgnoringRayHit, &r);
		if (r.hit)
		{
			hit.hasHit = true;
			hit.point = FromB3Pos(r.point);
			hit.normal = FromB3(r.normal);
			hit.distance = delta.magnitude() * r.fraction;
			hit.component = ComponentFromShape(r.shape);
		}
		return hit;
	}

	namespace {
		struct FilteredRay {
			const std::function<bool(IPhysicsComponent*)>* accept;
			IPhysicsComponent* (*component)(b3ShapeId);
			bool hit;
			b3ShapeId shape;
			b3Pos point;
			b3Vec3 normal;
			float fraction;
		};
	}

	RayCastHit Box3DPhysics::RayCastFiltered(const Vec3 &from, const Vec3 &to, const std::function<bool(IPhysicsComponent*)> &accept)
	{
		RayCastHit hit;
		if (m_world.index1 == 0) return hit;
		FilteredRay r;
		r.accept = &accept;
		r.component = &Box3DPhysics::ComponentFromShape;
		r.hit = false;
		r.fraction = 1.f;
		const Vec3 delta = to - from;
		b3World_CastRay(m_world, ToB3Pos(from), ToB3(delta), b3DefaultQueryFilter(),
			[](b3ShapeId shapeId, b3Pos point, b3Vec3 normal, float fraction, uint64_t, int, int, void* context) -> float {
				FilteredRay* fr = (FilteredRay*)context;
				if (b3Shape_IsSensor(shapeId)) return -1.f;
				IPhysicsComponent* c = fr->component(shapeId);
				if (!(*fr->accept)(c)) return -1.f;
				fr->hit = true; fr->shape = shapeId; fr->point = point; fr->normal = normal; fr->fraction = fraction;
				return fraction;
			}, &r);
		if (r.hit)
		{
			hit.hasHit = true;
			hit.point = FromB3Pos(r.point);
			hit.normal = FromB3(r.normal);
			hit.distance = delta.magnitude() * r.fraction;
			hit.component = ComponentFromShape(r.shape);
		}
		return hit;
	}

	void Box3DPhysics::SetMassProperties(IPhysicsComponent* pcomp, const f32 mass, const Vec3 &localCenter, const Vec3 &inertia)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0 || mass <= 0.f) return;
		b3MassData md;
		md.mass = mass;
		md.center = ToB3(localCenter);
		md.inertia.cx = b3Vec3{ inertia.x, 0.f, 0.f };
		md.inertia.cy = b3Vec3{ 0.f, inertia.y, 0.f };
		md.inertia.cz = b3Vec3{ 0.f, 0.f, inertia.z };
		b3Body_SetMassData(handles->body, md);
	}

	void Box3DPhysics::ApplyTorque(IPhysicsComponent* pcomp, const Vec3 &torque)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		if (m_inStep) { b3Body_ApplyTorque(handles->body, ToB3(torque), true); return; }
		HeldForce &h = HeldFor(handles->body);
		h.torque = b3Add(h.torque, ToB3(torque));
	}

	IPhysics::BodyState Box3DPhysics::GetBodyState(IPhysicsComponent* pcomp)
	{
		BodyState st;
		Box3DBodyHandles* handles = pcomp ? GetHandles(pcomp) : NULL;
		if (!handles || !b3Body_IsValid(handles->body)) return st;
		st.position = FromB3Pos(b3Body_GetPosition(handles->body));
		st.rotation = FromB3Quat(b3Body_GetRotation(handles->body));
		st.linearVelocity = FromB3(b3Body_GetLinearVelocity(handles->body));
		st.angularVelocity = FromB3(b3Body_GetAngularVelocity(handles->body));
		st.com = FromB3Pos(b3Body_GetWorldCenterOfMass(handles->body));
		st.valid = true;
		return st;
	}

	void Box3DPhysics::SetFriction(IPhysicsComponent* pcomp, const f32 friction)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		b3ShapeId shapes[64];
		const int n = b3Body_GetShapes(handles->body, shapes, 64);
		for (int i = 0; i < n; i++) b3Shape_SetFriction(shapes[i], friction);
	}

	void Box3DPhysics::SetCollisionBits(IPhysicsComponent* pcomp, const uint32 category, const uint32 mask)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		b3ShapeId shapes[64];
		const int n = b3Body_GetShapes(handles->body, shapes, 64);
		for (int i = 0; i < n; i++) { b3Filter f = b3Shape_GetFilter(shapes[i]); f.categoryBits = category; f.maskBits = 0xFFFFFFFF00000000ull | mask; b3Shape_SetFilter(shapes[i], f, true); }
	}

	void Box3DPhysics::SetRestitution(IPhysicsComponent* pcomp, const f32 restitution)
	{
		Box3DBodyHandles* handles = GetHandles(pcomp);
		if (!handles || handles->body.index1 == 0) return;
		b3ShapeId shapes[64];
		const int n = b3Body_GetShapes(handles->body, shapes, 64);
		for (int i = 0; i < n; i++) b3Shape_SetRestitution(shapes[i], restitution);
	}

}
