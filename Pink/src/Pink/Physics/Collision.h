#pragma once

// Collision.h — the narrowphase: "are these two shapes overlapping, and
// by how much?" (Lesson 18.)
//
// THE CONTRACT: every test returns a Manifold — normal + penetration
// depth + contact point — or nothing (std::nullopt). The solver never
// sees raw booleans; it sees the minimum translation vector (MTV), the
// smallest push that separates the shapes. "Smallest push" matters:
// pushing along the SHALLOWEST axis is what makes a cube resting on a
// floor slide instead of popping sideways.
//
// WHAT LIVES HERE (and what does not):
//   - AABB vs AABB: overlap on all three axes, MTV = shallowest axis.
//   - Sphere vs AABB: closest-point test — the workhorse.
//   - Sphere vs sphere: distance test, for completeness.
//   - OBB vs OBB: DECLARED, not implemented. The Separating Axis Test
//     needs 15 axes (3 face normals per box + 9 edge cross products)
//     and is the stretch task — the header documents the axis list so
//     the implementer cannot get it wrong.
// Broadphase (WHICH pairs to test) is NOT here — it lives in
// PhysicsSystem, which today does the naive O(n^2) loop and says so.

#include "Pink/Math/PinkMath.h"

#include <optional>

namespace Pink {

// A world-space axis-aligned box: min/max corners. Built from a
// collider + a transform (GetWorldAABB), never stored on the component —
// a stored copy would go stale the moment the entity moves.
struct AABB
{
    Vec3 Min;
    Vec3 Max;

    Vec3 Center() const { return (Min + Max) * 0.5f; }
    Vec3 HalfExtents() const { return (Max - Min) * 0.5f; }
};

// One contact between two shapes: everything the impulse solver needs
// and nothing it doesn't.
//   Normal     : unit vector pointing FROM A TO B. The solver pushes A
//                along -Normal and B along +Normal. Get this backwards
//                and bodies get sucked INTO each other — the single most
//                common narrowphase bug, and the first thing to check
//                when cubes merge instead of bouncing.
//   Penetration: how far along Normal the shapes overlap (the MTV length).
//   ContactPoint: a point on the contact surface, used for friction and
//                (later) torque. Today it is the midpoint of the overlap.
struct ContactManifold
{
    Vec3 Normal{ 0.0f, 1.0f, 0.0f };
    float Penetration = 0.0f;
    Vec3 ContactPoint{ 0.0f, 0.0f, 0.0f };
};

namespace Collision {

// Build a world-space AABB from a BoxCollider's local half extents, the
// entity's world POSITION and world SCALE. Rotation is deliberately NOT
// a parameter: an AABB cannot represent a rotated box. The caller is
// responsible for only calling this on unrotated (or Y-symmetric)
// entities — PhysicsSystem asserts that invariant before it tests.
// (Scale: non-uniform scale is handled — the extents scale per axis —
// but a NEGATIVE scale flips min/max; the std::min/max below guards it.)
AABB GetWorldAABB(Vec3 worldPosition, Vec3 worldScale,
                  Vec3 localHalfExtents, Vec3 localOffset);

// AABB vs AABB. Overlap on x AND y AND z, or no collision. The MTV is
// the shallowest of the three axis overlaps, with its sign chosen so
// the normal points from A to B.
std::optional<ContactManifold> TestAABBAABB(const AABB& a, const AABB& b);

// Sphere vs AABB. The closest point on the box to the sphere centre:
// clamp the centre into the box per axis. If the distance from the
// centre to that point is less than the radius, they overlap — and the
// normal is (centre - closestPoint) normalized. Edge case, documented
// in the .cpp: if the centre is INSIDE the box, the closest point IS
// the centre, the direction is undefined, and we fall back to the
// shallowest axis.
std::optional<ContactManifold> TestSphereAABB(Vec3 sphereCenter, float radius,
                                              const AABB& box);

// Sphere vs sphere: |cA - cB| < rA + rB. The normal is the centre
// difference normalized; coincident centres fall back to +Y.
std::optional<ContactManifold> TestSphereSphere(Vec3 centerA, float radiusA,
                                                Vec3 centerB, float radiusB);

// OBB vs OBB — the Separating Axis Test (STRETCH TASK, not implemented).
// The 15 axes to test, in order:
//   1-3 : A's three face normals (A's local X, Y, Z in world space)
//   4-6 : B's three face normals
//   7-15: the nine cross products Ai x Bj (skip any that is near-zero —
//         parallel edges produce a degenerate axis).
// For each axis: project both boxes' 8 corners (or, equivalently, project
// the centre and add the projected half extents), compare intervals. If
// ANY axis separates, the boxes do not collide. If none separates, the
// MTV is the smallest overlap among the 15 axes.
// Why 15 and not 3: an AABB test only needs the world axes because both
// boxes share them. Two rotated boxes can be separated by an axis that
// is a face normal of one and an edge cross product of the other —
// the classic counterexample is two long thin boxes crossing like an X:
// no face normal separates them, but the cross of their long edges does.
bool TestOBBOBB(const Mat4& transformA, Vec3 halfExtentsA,
                const Mat4& transformB, Vec3 halfExtentsB,
                ContactManifold& outManifold);

}
}
