// Collision.cpp — the narrowphase implementations (Lesson 18).
//
// All three tests are pure functions of their inputs: no engine state,
// no allocations, no globals. That is deliberate — they are unit-testable
// in isolation (the build task asks for exactly that), and a pure
// narrowphase is the part of a physics engine you can lift verbatim
// into any later project.

#include "Pink/Physics/Collision.h"

#include <algorithm> // std::min / std::max / std::clamp
#include <cmath>     // std::sqrt

namespace Pink {
namespace Collision {

AABB GetWorldAABB(Vec3 worldPosition, Vec3 worldScale,
                  Vec3 localHalfExtents, Vec3 localOffset)
{
    // Offset first (it is in local space, so it scales too), then the
    // extents. The min/max guard is the negative-scale case: a scale
    // of -1 on X would put Min.x above Max.x, and every test below
    // assumes Min <= Max. std::min/max makes the function total.
    Vec3 center = worldPosition + Vec3{ localOffset.x * worldScale.x,
                                        localOffset.y * worldScale.y,
                                        localOffset.z * worldScale.z };
    Vec3 extents{ std::abs(localHalfExtents.x * worldScale.x),
                  std::abs(localHalfExtents.y * worldScale.y),
                  std::abs(localHalfExtents.z * worldScale.z) };
    return AABB{ Vec3{ std::min(center.x - extents.x, center.x + extents.x),
                       std::min(center.y - extents.y, center.y + extents.y),
                       std::min(center.z - extents.z, center.z + extents.z) },
                 Vec3{ std::max(center.x - extents.x, center.x + extents.x),
                       std::max(center.y - extents.y, center.y + extents.y),
                       std::max(center.z - extents.z, center.z + extents.z) } };
}

std::optional<ContactManifold> TestAABBAABB(const AABB& a, const AABB& b)
{
    // Overlap on one axis = min of the maxes minus max of the mins.
    // If ANY axis has non-positive overlap, a separating axis exists
    // and the boxes do not touch. (Touching exactly — overlap 0 — is
    // treated as no collision: a resting contact is re-detected next
    // step, and treating exact-touch as a collision makes resting
    // bodies jitter as the solver fires on zero penetration.)
    float overlapX = std::min(a.Max.x, b.Max.x) - std::max(a.Min.x, b.Min.x);
    if (overlapX <= 0.0f) return std::nullopt;
    float overlapY = std::min(a.Max.y, b.Max.y) - std::max(a.Min.y, b.Min.y);
    if (overlapY <= 0.0f) return std::nullopt;
    float overlapZ = std::min(a.Max.z, b.Max.z) - std::max(a.Min.z, b.Min.z);
    if (overlapZ <= 0.0f) return std::nullopt;

    // The MTV is the SHALLOWEST axis: the smallest push that separates.
    // The sign points from A to B — compare the centres on that axis.
    ContactManifold m;
    Vec3 centerA = a.Center();
    Vec3 centerB = b.Center();
    if (overlapX <= overlapY && overlapX <= overlapZ)
    {
        m.Penetration = overlapX;
        m.Normal = Vec3{ (centerB.x >= centerA.x) ? 1.0f : -1.0f, 0.0f, 0.0f };
    }
    else if (overlapY <= overlapZ)
    {
        m.Penetration = overlapY;
        m.Normal = Vec3{ 0.0f, (centerB.y >= centerA.y) ? 1.0f : -1.0f, 0.0f };
    }
    else
    {
        m.Penetration = overlapZ;
        m.Normal = Vec3{ 0.0f, 0.0f, (centerB.z >= centerA.z) ? 1.0f : -1.0f };
    }
    // Contact point: the centre of the overlap volume. It is an
    // approximation (a real engine keeps up to 4 contact points per
    // pair for stability), but one point is enough to make a cube
    // rest on a floor without tipping — the lesson's bar.
    m.ContactPoint = Vec3{ (std::max(a.Min.x, b.Min.x) + std::min(a.Max.x, b.Max.x)) * 0.5f,
                           (std::max(a.Min.y, b.Min.y) + std::min(a.Max.y, b.Max.y)) * 0.5f,
                           (std::max(a.Min.z, b.Min.z) + std::min(a.Max.z, b.Max.z)) * 0.5f };
    return m;
}

std::optional<ContactManifold> TestSphereAABB(Vec3 sphereCenter, float radius,
                                              const AABB& box)
{
    // Closest point on the box to the centre, per axis. Clamping is the
    // whole test: if the centre is inside the box on an axis, that axis
    // contributes the centre itself.
    Vec3 closest{ std::clamp(sphereCenter.x, box.Min.x, box.Max.x),
                  std::clamp(sphereCenter.y, box.Min.y, box.Max.y),
                  std::clamp(sphereCenter.z, box.Min.z, box.Max.z) };
    Vec3 delta = sphereCenter - closest;
    float distSq = Dot(delta, delta);

    if (distSq > radius * radius)
        return std::nullopt;

    ContactManifold m;
    if (distSq > 1e-8f)
    {
        // Centre outside the box: delta points from the box surface
        // toward the sphere centre. The manifold normal must point from
        // A (the sphere) to B (the box) — the opposite direction — so
        // it is negated here. The solver pushes A along -Normal, which
        // is then +delta: away from the box. Correct.
        float dist = std::sqrt(distSq);
        m.Normal = -(delta / dist);
        m.Penetration = radius - dist;
        m.ContactPoint = closest;
    }
    else
    {
        // Centre INSIDE the box: the closest point is the centre, the
        // direction is undefined. Fall back to the shallowest axis —
        // the sphere escapes through the nearest face. The penetration
        // is radius + distance-to-that-face: the centre must travel
        // that far to be fully outside.
        //
        // Normal direction, checked carefully: the solver pushes A
        // (the sphere) along -Normal, so -Normal must be the ESCAPE
        // direction. Nearest face MinX means escape is -X, therefore
        // Normal is +X. Get this backwards and the sphere is pushed
        // deeper into the box instead of out of it.
        float toMinX = sphereCenter.x - box.Min.x;
        float toMaxX = box.Max.x - sphereCenter.x;
        float toMinY = sphereCenter.y - box.Min.y;
        float toMaxY = box.Max.y - sphereCenter.y;
        float toMinZ = sphereCenter.z - box.Min.z;
        float toMaxZ = box.Max.z - sphereCenter.z;
        float minDist = std::min({ toMinX, toMaxX, toMinY, toMaxY, toMinZ, toMaxZ });
        if (minDist == toMinX)      { m.Normal = Vec3{  1.0f, 0.0f, 0.0f }; m.ContactPoint = Vec3{ box.Min.x, sphereCenter.y, sphereCenter.z }; }
        else if (minDist == toMaxX) { m.Normal = Vec3{ -1.0f, 0.0f, 0.0f }; m.ContactPoint = Vec3{ box.Max.x, sphereCenter.y, sphereCenter.z }; }
        else if (minDist == toMinY) { m.Normal = Vec3{ 0.0f,  1.0f, 0.0f }; m.ContactPoint = Vec3{ sphereCenter.x, box.Min.y, sphereCenter.z }; }
        else if (minDist == toMaxY) { m.Normal = Vec3{ 0.0f, -1.0f, 0.0f }; m.ContactPoint = Vec3{ sphereCenter.x, box.Max.y, sphereCenter.z }; }
        else if (minDist == toMinZ) { m.Normal = Vec3{ 0.0f, 0.0f,  1.0f }; m.ContactPoint = Vec3{ sphereCenter.x, sphereCenter.y, box.Min.z }; }
        else                        { m.Normal = Vec3{ 0.0f, 0.0f, -1.0f }; m.ContactPoint = Vec3{ sphereCenter.x, sphereCenter.y, box.Max.z }; }
        m.Penetration = radius + minDist;
    }
    return m;
}

std::optional<ContactManifold> TestSphereSphere(Vec3 centerA, float radiusA,
                                                Vec3 centerB, float radiusB)
{
    Vec3 delta = centerB - centerA; // A -> B, by the manifold convention
    float distSq = Dot(delta, delta);
    float radiusSum = radiusA + radiusB;
    if (distSq >= radiusSum * radiusSum)
        return std::nullopt;

    ContactManifold m;
    float dist = std::sqrt(distSq);
    m.Normal = (dist > 1e-8f) ? (delta / dist) : Vec3{ 0.0f, 1.0f, 0.0f };
    m.Penetration = radiusSum - dist;
    m.ContactPoint = centerA + m.Normal * (radiusA - m.Penetration * 0.5f);
    return m;
}

bool TestOBBOBB(const Mat4& transformA, Vec3 halfExtentsA,
                const Mat4& transformB, Vec3 halfExtentsB,
                ContactManifold& outManifold)
{
    // STRETCH TASK (see Collision.h for the 15-axis list). Deliberately
    // unimplemented rather than half-implemented: a wrong SAT is worse
    // than no SAT, because it reports separations that don't exist and
    // bodies fall through each other silently.
    (void)transformA; (void)halfExtentsA;
    (void)transformB; (void)halfExtentsB;
    (void)outManifold;
    return false;
}

}
}
