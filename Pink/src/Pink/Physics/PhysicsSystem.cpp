// PhysicsSystem.cpp — the fixed-step simulation (Lesson 18).
//
// THE PIPELINE, ONE MORE TIME, BECAUSE THE ORDER IS THE LESSON:
//   forces -> velocities -> positions -> contacts.
// Gravity changes velocity; velocity changes position; position
// creates overlap; overlap is resolved into a new velocity and a
// corrected position. Every frame. If you swap the last two steps,
// bodies sink one step deeper per frame and the solver is always
// chasing last frame's penetration.

#include "Pink/Physics/PhysicsSystem.h"

#include "Pink/Core/Log.h"
#include "Pink/Scene/Components.h"

#include <algorithm> // std::min / std::max / std::clamp
#include <cmath>     // std::abs / std::sqrt

namespace Pink {

void PhysicsSystem::OnInit()
{
    PM_CORE_ASSERT(m_Scene, "PhysicsSystem: SetScene() must be called before Run()");
    PM_CORE_INFO("PhysicsSystem initialized (gravity {}, {}, {})",
                 m_Gravity.x, m_Gravity.y, m_Gravity.z);
}

void PhysicsSystem::ApplyImpulse(Entity entity, Vec3 impulse)
{
    PM_CORE_ASSERT(m_Scene, "PhysicsSystem: no scene");
    auto& registry = m_Scene->GetRegistry();
    if (!registry.HasComponent<RigidbodyComponent>(entity))
        return; // no rigidbody, no impulse — a static floor ignores a push
    auto& body = registry.GetComponent<RigidbodyComponent>(entity);
    if (body.InverseMass == 0.0f)
        return; // infinite mass: the impulse does nothing, by design
    body.Velocity += impulse * body.InverseMass;
}

void PhysicsSystem::OnFixedUpdate(float dt)
{
    if (m_Paused || !m_Scene)
        return;

    IntegrateForces(dt);
    IntegrateVelocities(dt);
    DetectAndResolveCollisions();
}

void PhysicsSystem::IntegrateForces(float dt)
{
    auto& registry = m_Scene->GetRegistry();
    View<RigidbodyComponent, TransformComponent> bodies(registry);
    for (Entity entity : bodies)
    {
        auto& body = registry.GetComponent<RigidbodyComponent>(entity);
        // Kinematic bodies are moved by gameplay, not by forces — and
        // static bodies (inverse mass 0) have no velocity to change.
        // The guard is one line; forgetting it makes the floor fall.
        if (body.IsKinematic || body.InverseMass == 0.0f)
            continue;
        if (body.UseGravity)
            body.Velocity += m_Gravity * (body.GravityScale * dt);
    }
}

void PhysicsSystem::IntegrateVelocities(float dt)
{
    auto& registry = m_Scene->GetRegistry();
    View<RigidbodyComponent, TransformComponent> bodies(registry);
    for (Entity entity : bodies)
    {
        auto& body = registry.GetComponent<RigidbodyComponent>(entity);
        auto& transform = registry.GetComponent<TransformComponent>(entity);
        if (body.IsKinematic || body.InverseMass == 0.0f)
            continue;

        // SEMI-IMPLICIT (symplectic) Euler: the velocity was already
        // updated by IntegrateForces, so the position moves with the
        // NEW velocity. Explicit Euler (move with the OLD velocity,
        // then update it) adds energy every step — a bouncing ball
        // gains height, a pendulum swings wider, and the simulation
        // slowly explodes. The fix is literally the order of two lines.
        transform.Local.Position += body.Velocity * dt;

        // Rotation: naive, and the comment admits it. A real rigid body
        // rotates by torque / inertia tensor; here the angular velocity
        // is just integrated into the local rotation about the world
        // axes, which is wrong the moment two axes are involved
        // (rotations don't commute). It is enough to make a cube tumble
        // visibly when it bounces off another cube — and the lesson
        // text names the exact point where you stop and use a library.
        if (LengthSq(body.AngularVelocity) > 1e-8f)
        {
            Quat spin = Quat::FromAxisAngle(Normalize(body.AngularVelocity),
                                            Length(body.AngularVelocity) * dt);
            transform.Local.Rotation = spin * transform.Local.Rotation;
        }
    }
}

void PhysicsSystem::DetectAndResolveCollisions()
{
    auto& registry = m_Scene->GetRegistry();

    // The naive broadphase: every pair, O(n^2). For the Sandbox's four
    // colliders that is 6 pairs — nothing. For 1,000 bodies it is
    // ~500,000 pairs per fixed step, and the frame dies. The honest
    // scaling story is in the lesson text (sweep-and-prune, spatial
    // hash); the code says what it is and does not pretend otherwise.
    //
    // The pair loop skips (a) an entity paired with itself, (b) two
    // static bodies (neither can move, so no contact can ever resolve
    // — the floor and a static wall never need a test), and (c) any
    // pair where either entity lacks a collider.
    View<BoxColliderComponent, TransformComponent> boxes(registry);
    View<SphereColliderComponent, TransformComponent> spheres(registry);

    // Box vs box.
    for (Entity a : boxes)
    {
        for (Entity b : boxes)
        {
            if (a == b) continue;
            // Visit each unordered pair once: entity indices are unique,
            // so "a before b" is a stable ordering.
            if (a.GetIndex() >= b.GetIndex()) continue;

            bool aStatic = !registry.HasComponent<RigidbodyComponent>(a) ||
                           registry.GetComponent<RigidbodyComponent>(a).InverseMass == 0.0f;
            bool bStatic = !registry.HasComponent<RigidbodyComponent>(b) ||
                           registry.GetComponent<RigidbodyComponent>(b).InverseMass == 0.0f;
            if (aStatic && bStatic) continue;
            if (!IsAABBValid(a) || !IsAABBValid(b)) continue;

            auto& transformA = registry.GetComponent<TransformComponent>(a);
            auto& transformB = registry.GetComponent<TransformComponent>(b);
            AABB boxA = Collision::GetWorldAABB(
                transformA.Local.Position, transformA.Local.Scale,
                registry.GetComponent<BoxColliderComponent>(a).HalfExtents,
                registry.GetComponent<BoxColliderComponent>(a).Offset);
            AABB boxB = Collision::GetWorldAABB(
                transformB.Local.Position, transformB.Local.Scale,
                registry.GetComponent<BoxColliderComponent>(b).HalfExtents,
                registry.GetComponent<BoxColliderComponent>(b).Offset);

            auto manifold = Collision::TestAABBAABB(boxA, boxB);
            if (manifold)
                ResolveCollision(a, b, *manifold);
        }
    }

    // Sphere vs box. (Sphere vs sphere is a three-line extension of the
    // same loop — left as the build task, since the Sandbox has no
    // spheres yet.)
    for (Entity s : spheres)
    {
        for (Entity b : boxes)
        {
            if (s == b) continue;
            if (!IsAABBValid(b)) continue;
            auto& transformS = registry.GetComponent<TransformComponent>(s);
            auto& transformB = registry.GetComponent<TransformComponent>(b);
            const auto& sphere = registry.GetComponent<SphereColliderComponent>(s);
            // Uniform scale assumed: a sphere scaled non-uniformly is an
            // ellipsoid, and the closest-point test no longer applies.
            // Non-uniform scale on a sphere collider is a design error —
            // the build task adds an assert for it.
            float radius = sphere.Radius * transformS.Local.Scale.x;
            Vec3 center = transformS.Local.Position + sphere.Offset * transformS.Local.Scale.x;
            AABB boxB = Collision::GetWorldAABB(
                transformB.Local.Position, transformB.Local.Scale,
                registry.GetComponent<BoxColliderComponent>(b).HalfExtents,
                registry.GetComponent<BoxColliderComponent>(b).Offset);
            auto manifold = Collision::TestSphereAABB(center, radius, boxB);
            if (manifold)
                ResolveCollision(s, b, *manifold);
        }
    }
}

void PhysicsSystem::ResolveCollision(Entity a, Entity b, const ContactManifold& manifold)
{
    auto& registry = m_Scene->GetRegistry();

    // Either side may be a pure collider (no rigidbody = static, infinite
    // mass). A missing rigidbody is treated as inverse mass 0 — the same
    // representation as a zero-mass body, which is why the solver never
    // branches on "has rigidbody" below.
    bool aHasBody = registry.HasComponent<RigidbodyComponent>(a);
    bool bHasBody = registry.HasComponent<RigidbodyComponent>(b);
    float invMassA = aHasBody ? registry.GetComponent<RigidbodyComponent>(a).InverseMass : 0.0f;
    float invMassB = bHasBody ? registry.GetComponent<RigidbodyComponent>(b).InverseMass : 0.0f;
    float invMassSum = invMassA + invMassB;
    if (invMassSum == 0.0f)
        return; // two static bodies: nothing can move, nothing to do

    // --- 1. Positional correction (Baumgarte) ---------------------------
    // Push the bodies apart along the normal, split by inverse mass:
    // the lighter body moves more; a static body (invMass 0) doesn't
    // move at all. Slop first: shallow overlaps are float noise, not
    // real penetration, and correcting them makes resting bodies jitter.
    float correctionMagnitude = std::max(manifold.Penetration - kSlop, 0.0f) *
                                kCorrectionPercent / invMassSum;
    Vec3 correction = manifold.Normal * correctionMagnitude;
    if (aHasBody)
        registry.GetComponent<TransformComponent>(a).Local.Position -= correction * invMassA;
    if (bHasBody)
        registry.GetComponent<TransformComponent>(b).Local.Position += correction * invMassB;

    // --- 2. Velocity impulse --------------------------------------------
    // Relative velocity along the normal. Positive means separating —
    // no impulse needed (the bodies are already moving apart; the
    // positional correction above is enough).
    Vec3 velA = aHasBody ? registry.GetComponent<RigidbodyComponent>(a).Velocity : Vec3{ 0.0f, 0.0f, 0.0f };
    Vec3 velB = bHasBody ? registry.GetComponent<RigidbodyComponent>(b).Velocity : Vec3{ 0.0f, 0.0f, 0.0f };
    Vec3 relativeVelocity = velB - velA;
    float velocityAlongNormal = Dot(relativeVelocity, manifold.Normal);
    if (velocityAlongNormal > 0.0f)
        return;

    // Lesson 19: publish the impact BEFORE the impulse changes the
    // velocities — ImpactSpeed must be the approach speed, not the
    // rebound. The 0.5 m/s floor matches the restitution sleep
    // threshold below: a resting cube's gravity drip (~0.16 m/s per
    // step) never fires, a real landing always does.
    if (m_ContactCallback && -velocityAlongNormal >= 0.5f)
    {
        m_ContactCallback(ContactEvent{ a, b, manifold.ContactPoint,
                                        manifold.Normal, -velocityAlongNormal });
    }

    // Restitution: the bouncier of the two materials wins (a superball
    // on concrete bounces like a superball; a sandbag on a superball
    // bounces like a sandbag — the MAX is the fun choice and the one
    // real engines use; the min would be the physically honest one).
    // This lesson uses the max, and says so.
    float restitution = 0.0f;
    if (aHasBody) restitution = std::max(restitution, registry.GetComponent<RigidbodyComponent>(a).Restitution);
    if (bHasBody) restitution = std::max(restitution, registry.GetComponent<RigidbodyComponent>(b).Restitution);
    // Sleeping bodies don't bounce: a cube resting on the floor has a
    // tiny negative velocityAlongNormal from gravity's last step; without
    // this threshold it would bounce microscopically forever. The
    // threshold (0.5 m/s) is a poor man's sleep: below it, restitution
    // is zero and the contact is inelastic.
    if (std::abs(velocityAlongNormal) < 0.5f)
        restitution = 0.0f;

    float impulseMagnitude = -(1.0f + restitution) * velocityAlongNormal / invMassSum;
    Vec3 impulse = manifold.Normal * impulseMagnitude;
    if (aHasBody) registry.GetComponent<RigidbodyComponent>(a).Velocity -= impulse * invMassA;
    if (bHasBody) registry.GetComponent<RigidbodyComponent>(b).Velocity += impulse * invMassB;

    // --- 3. Friction (Coulomb, tangential only) --------------------------
    // Recompute the relative velocity AFTER the normal impulse, take
    // its tangential component, and oppose it. The impulse is capped
    // at mu * normalImpulse: friction can never push harder than the
    // contact itself — without the cap, a fast-sliding cube would get
    // yanked backwards instead of slowing down.
    if (aHasBody || bHasBody)
    {
        Vec3 velA2 = aHasBody ? registry.GetComponent<RigidbodyComponent>(a).Velocity : Vec3{ 0.0f, 0.0f, 0.0f };
        Vec3 velB2 = bHasBody ? registry.GetComponent<RigidbodyComponent>(b).Velocity : Vec3{ 0.0f, 0.0f, 0.0f };
        Vec3 relVel = velB2 - velA2;
        Vec3 tangent = relVel - manifold.Normal * Dot(relVel, manifold.Normal);
        float tangentSpeedSq = Dot(tangent, tangent);
        if (tangentSpeedSq > 1e-8f)
        {
            Vec3 tangentDir = tangent / std::sqrt(tangentSpeedSq);
            float friction = 0.0f;
            if (aHasBody) friction = std::max(friction, registry.GetComponent<RigidbodyComponent>(a).Friction);
            if (bHasBody) friction = std::max(friction, registry.GetComponent<RigidbodyComponent>(b).Friction);
            float frictionImpulse = -Dot(relVel, tangentDir) / invMassSum;
            float maxFriction = friction * impulseMagnitude;
            frictionImpulse = std::clamp(frictionImpulse, -maxFriction, maxFriction);
            Vec3 frictionVec = tangentDir * frictionImpulse;
            if (aHasBody) registry.GetComponent<RigidbodyComponent>(a).Velocity -= frictionVec * invMassA;
            if (bHasBody) registry.GetComponent<RigidbodyComponent>(b).Velocity += frictionVec * invMassB;
        }
    }
}

bool PhysicsSystem::IsAABBValid(Entity entity) const
{
    // The AABB test is only exact when the entity is unrotated (or
    // rotated about Y with a Y-symmetric box, like our cubes). The
    // check below is the strict version — identity rotation only — and
    // the Sandbox keeps its cubes Y-spinning, which IS a rotation...
    // so the strict check would reject every cube. The honest rule:
    // compare against the identity quaternion with a tolerance, and
    // ALSO accept any rotation about Y when the collider's X and Z half
    // extents are equal (a square footprint spinning about Y is the
    // same box). Anything else logs once per entity and skips the test.
    auto& registry = m_Scene->GetRegistry();
    const auto& transform = registry.GetComponent<TransformComponent>(entity);
    Quat q = transform.Local.Rotation;
    // Identity (within float noise).
    if (std::abs(q.x) < 1e-4f && std::abs(q.y) < 1e-4f && std::abs(q.z) < 1e-4f)
        return true;
    // Pure Y rotation: x and z components ~0, and the collider is
    // square in X/Z so the spin changes nothing.
    if (std::abs(q.x) < 1e-4f && std::abs(q.z) < 1e-4f &&
        registry.HasComponent<BoxColliderComponent>(entity))
    {
        Vec3 he = registry.GetComponent<BoxColliderComponent>(entity).HalfExtents;
        if (std::abs(he.x - he.z) < 1e-4f)
            return true;
    }
    // Warn ONCE per entity id: this runs inside the pair loop at 60 Hz,
    // and an unthrottled warning would drown the log. (A recycled entity
    // id reuses the slot, so a NEW entity with the same id would not
    // re-warn — a known, accepted wart; generations exist in the id,
    // and GetId() includes them, so in practice the id differs.)
    if (m_WarnedEntities.insert(entity.GetId()).second)
    {
        PM_CORE_WARN("PhysicsSystem: entity '{}' has a rotation the AABB test cannot represent — collision skipped (use an OBB / SAT)",
                     registry.GetComponent<NameComponent>(entity).Name);
    }
    return false;
}

}
