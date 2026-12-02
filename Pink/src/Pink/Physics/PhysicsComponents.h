#pragma once

// PhysicsComponents.h — the physics data (Lesson 18).
//
// THE RULE FROM LESSON 16, AGAIN: components are PLAIN DATA. The
// RigidbodyComponent below holds no physics code — it is the state the
// PhysicsSystem integrates every fixed step. If you find yourself adding
// a method that *does* something, that method belongs in PhysicsSystem.
//
// WHY THESE FIELDS, AND NOT A "PhysicsObject" CLASS?
// The Lesson-16 argument applies verbatim: behavior is composition.
// A floor is a collider with no rigidbody (static). A falling cube is a
// rigidbody + a collider. A trigger volume is a collider with neither
// mass nor resolution (not implemented today — see the build task).
// Nothing inherits from anything; the PhysicsSystem just reads which
// components an entity HAS and treats it accordingly.

#include "Pink/Core/Assert.h"
#include "Pink/Math/PinkMath.h"

namespace Pink {

// "This entity moves under forces." One rigidbody per entity, at most.
// The fields are the minimal set a real integrator needs; everything
// else (joints, constraints, sleeping) is a later lesson's problem.
struct RigidbodyComponent
{
    // Linear velocity, metres per second, in WORLD space. The system
    // writes this every fixed step; the Inspector READS it (Lesson 17's
    // velocity panel, finally delivered). Never write it from gameplay
    // code directly — use ApplyImpulse / SetVelocity on the system so
    // the write goes through one sanctioned path.
    Vec3 Velocity{ 0.0f, 0.0f, 0.0f };

    // Angular velocity, radians per second about each WORLD axis. Today
    // it is only integrated into the rotation for fun (a cube tumbling
    // off another cube); full torque / inertia-tensor dynamics are out
    // of scope — see the "why not" note in the lesson text.
    Vec3 AngularVelocity{ 0.0f, 0.0f, 0.0f };

    // Mass in kilograms. The system stores the INVERSE (1/mass) and uses
    // it everywhere, because the impulse math divides by mass — and an
    // INFINITE mass (a static body) becomes inverse mass 0, which the
    // math handles for free: 0 means "cannot be moved by collisions".
    // SetMass() keeps the two in sync; never assign Mass directly.
    float Mass = 1.0f;
    float InverseMass = 1.0f;

    // 0 = no gravity (a floating platform), 1 = full gravity, 2 = a
    // heavy-feeling arcade drop. A per-body scale is cheaper than a
    // per-body force and covers 90% of game feel tuning.
    float GravityScale = 1.0f;

    // Bounciness, 0 (dead drop — a sandbag) to 1 (perfectly elastic —
    // a superball; physically impossible, useful in a demo). Restitution
    // above ~0.8 with our naive solver starts to look jittery: energy
    // is ADDED by numerical error faster than friction removes it.
    float Restitution = 0.4f;

    // Coulomb friction coefficient, 0 (ice) to ~1 (rubber on concrete).
    // Today it only damps the TANGENTIAL velocity at a contact (see
    // PhysicsSystem::ResolveCollision); static vs dynamic friction and
    // friction cones are a library's job.
    float Friction = 0.5f;

    // Kinematic bodies are moved by GAMEPLAY (an elevator, a moving
    // platform), not by forces: the integrator skips them, but they
    // still PUSH dynamic bodies out of the way. A kinematic body with
    // a scripted velocity is how real games do moving platforms.
    // (Lesson 16's SpinComponent is the cautionary tale: a spinner
    // parented under a moving group is fine, but a rigidbody under a
    // spinning parent is a fight over the same transform — physics
    // bodies must be ROOT entities. See PhysicsSystem.h.)
    bool IsKinematic = false;

    // A body that ignores gravity entirely (a ghost, a UI element).
    bool UseGravity = true;

    void SetMass(float mass)
    {
        // Mass 0 would divide by zero in the impulse solver. The
        // engine's convention: mass <= 0 means "static", represented
        // as inverse mass 0. A designer who writes Mass = 0 gets a
        // floor, not a crash — but the assert catches the typo in
        // debug builds so it is never a silent surprise.
        PM_CORE_ASSERT(mass >= 0.0f, "Rigidbody mass must be >= 0 (0 = static)");
        Mass = mass;
        InverseMass = (mass > 0.0f) ? (1.0f / mass) : 0.0f;
    }
};

// "This entity occupies this box." An AXIS-ALIGNED bounding box, in the
// entity's LOCAL space: the box's faces stay parallel to the world axes
// only while the entity is unrotated. The moment a cube tumbles, its
// AABB is wrong — it either shrinks (missing corners) or, if you recompute
// it from the rotated corners, grows (phantom collisions). That is the
// AABB's fundamental limit, and it is WHY the lesson ends at OBBs:
// a rotated box needs a Separating Axis Test, not a min/max test.
// For today the Sandbox cubes rotate only around Y (the spin axis is
// vertical and the box is symmetric about it), so the AABB stays exact.
struct BoxColliderComponent
{
    // Half the box's size on each axis, in LOCAL units. For cube.obj
    // (a unit cube, ±0.5) the half extents are (0.5, 0.5, 0.5) BEFORE
    // the entity's scale is applied — the system multiplies by the
    // world scale at query time (see Collision::GetWorldAABB).
    Vec3 HalfExtents{ 0.5f, 0.5f, 0.5f };

    // Offset of the box centre from the entity origin, in local units.
    // A character whose origin is at its feet wants (0, 1, 0) with
    // half extents (0.4, 1.0, 0.4). Zero for the cubes.
    Vec3 Offset{ 0.0f, 0.0f, 0.0f };
};

// "This entity occupies this sphere." A sphere is rotation-invariant —
// the one shape for which rotation genuinely does not matter — which is
// why every physics engine's broadphase and every game's "is the player
// near this?" check starts with a sphere test. Cheap, robust, and the
// reason the narrowphase below tests sphere-vs-AABB by closest point.
struct SphereColliderComponent
{
    float Radius = 0.5f; // local units, scaled by world scale at query time
    Vec3 Offset{ 0.0f, 0.0f, 0.0f };
};

}
