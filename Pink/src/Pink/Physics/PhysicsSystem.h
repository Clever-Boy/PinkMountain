#pragma once

// PhysicsSystem.h — the physics step, as a Lesson-3 SubSystem (Lesson 18).
//
// WHERE IT RUNS: OnFixedUpdate, at the Lesson-2 fixed tick (1/60 s).
// Physics MUST run on the fixed clock, not the variable frame clock:
// a variable dt makes the same jump land differently at 30 fps and at
// 144 fps, which makes replays non-deterministic, makes stacked bodies
// settle differently every run, and makes "the cube bounced twice on
// my machine, three times on yours" a real bug report. The fixed step
// is what makes the simulation a FUNCTION of its inputs, not of the
// frame rate. (Application.cpp calls OnFixedUpdate inside the accumulator
// loop, BEFORE the variable-rate OnUpdate that calls Scene::Update — so
// the physics writes land in Local.Position first, and the world
// matrices are propagated fresh afterwards. The ordering is load-bearing.)
//
// OWNERSHIP RULE — THE ONE THAT BITES: a rigidbody must be a ROOT
// entity. Physics writes TransformComponent::Local.Position in WORLD
// space (there is no "parent space" in a rigidbody — gravity is a world
// vector). An entity parented under a spinning group has a LOCAL
// position that means "relative to the group"; writing a world position
// into it would teleport the cube every step. Lesson 16's hierarchy and
// Lesson 18's physics both own Local.Position, and two owners is a bug.
// So: Sandbox detaches the cubes from CubeGroup today. (A real engine
// solves this by simulating in world space and converting back through
// the parent's inverse world matrix — a capstone problem, not today's.)
//
// WHAT THIS SYSTEM IS NOT (yet): no joints, no constraints, no CCD, no
// sleeping, no broadphase beyond the naive pair loop, no torque/inertia
// tensor (AngularVelocity is integrated naively, see the .cpp). Every
// one of those is named in the lesson as the exact point where you stop
// extending this file and reach for Jolt instead.

#include "Pink/Core/SubSystem.h"
#include "Pink/Physics/Collision.h"
#include "Pink/Physics/PhysicsComponents.h"
#include "Pink/Scene/Scene.h"

#include <functional>
#include <unordered_set>

namespace Pink {

// One resolved impact, reported to gameplay (Lesson 19). Physics does
// not know what a sound is — it publishes the FACT of the contact and
// the Sandbox decides it should thud. That decoupling is the point:
// the same event can drive particles, camera shake or damage later
// without the solver growing dependencies on any of them.
struct ContactEvent
{
    Entity A;
    Entity B;
    Vec3   Point;       // world-space contact point (where to emit sound)
    Vec3   Normal;      // unit, pointing from A to B
    float  ImpactSpeed; // approach speed along the normal, m/s, BEFORE
                        // the impulse — this is what loudness scales with
};

class PINK_API PhysicsSystem : public SubSystem
{
public:
    // Priority 150: after LightManager (100), before PostProcess (200).
    // The number itself is arbitrary — what matters is that physics
    // initializes after the services it reads (none, today) and shuts
    // down before the Scene is destroyed... which it doesn't own, so
    // the priority is really just documentation of intent. (Lesson 3's
    // rule: priority is a dependency statement, not a performance knob.)
    int GetInitPriority() const override { return 150; }

    // The system needs the world to step. The Scene is owned by the
    // Sandbox (Lesson 16: ownership stays visible), so the app hands
    // over a pointer at startup — before OnInit, so the assert in
    // OnFixedUpdate can never fire on a real run.
    void SetScene(Scene* scene) { m_Scene = scene; }

    // Gravity, metres per second squared, in world -Y. Tunable at
    // runtime (the Inspector could expose it; the build task does).
    void SetGravity(Vec3 gravity) { m_Gravity = gravity; }
    Vec3 GetGravity() const { return m_Gravity; }

    // Pause the simulation without pausing the game (the editor's
    // "pause physics" button, or a cutscene). Rendering, input and
    // the spin system keep running; only integration stops.
    void SetPaused(bool paused) { m_Paused = paused; }
    bool IsPaused() const { return m_Paused; }

    // The sanctioned way for gameplay code to move a body: an
    // instantaneous velocity change (a jump, an explosion, the
    // Sandbox's Space-key pop). Directly writing Velocity from
    // gameplay code bypasses nothing today — but the day the solver
    // adds sleeping bodies, a direct write must wake the body, and
    // every caller will have to change. One entry point, one place
    // to add the wake-up.
    void ApplyImpulse(Entity entity, Vec3 impulse);

    // Lesson 19: observe impacts. The callback runs on the main thread
    // inside the fixed step, once per contact whose approach speed is
    // at least 0.5 m/s (the same threshold that zeroes restitution —
    // resting contacts stay silent instead of chattering every step).
    // CONTRACT: the callback must not destroy entities or modify the
    // scene; it is called mid-solve, with references into the registry
    // live on the stack. Playing a sound, spawning a queued effect or
    // recording damage numbers are all fine.
    using ContactCallback = std::function<void(const ContactEvent&)>;
    void SetContactCallback(ContactCallback callback)
    {
        m_ContactCallback = std::move(callback);
    }

protected:
    void OnInit() override;
    void OnFixedUpdate(float fixedDeltaTime) override;

private:
    // One fixed step, in order:
    //   1. IntegrateForces — gravity into velocity (dynamic bodies only).
    //   2. IntegrateVelocities — velocity into position (semi-implicit
    //      Euler: update velocity FIRST, then use the NEW velocity to
    //      move — the one-line difference that keeps energy bounded).
    //   3. DetectAndResolveCollisions — naive O(n^2) pairs, positional
    //      correction + impulse per contact.
    // The order is the lesson: forces, then motion, then contact. A
    // solver that resolves collisions BEFORE integrating would resolve
    // last frame's overlap and let this frame's motion re-penetrate.
    void IntegrateForces(float dt);
    void IntegrateVelocities(float dt);
    void DetectAndResolveCollisions();

    // One contact, fully resolved: positional correction first (split
    // by inverse mass, with slop), then the velocity impulse
    // (restitution along the normal, friction along the tangent).
    void ResolveCollision(Entity a, Entity b, const ContactManifold& manifold);

    // AABB rotation guard: the narrowphase is only valid for unrotated
    // boxes. A cube spinning about Y is symmetric about Y, so its AABB
    // is exact — but a cube tipped about X is not. This returns true
    // only when the entity's world rotation is (near-)identity, and
    // the system logs a warning and SKIPS collision for anything else
    // rather than silently testing a wrong box.
    bool IsAABBValid(Entity entity) const;

    Scene* m_Scene = nullptr;
    ContactCallback m_ContactCallback; // Lesson 19, may be empty
    Vec3 m_Gravity{ 0.0f, -9.81f, 0.0f };
    bool m_Paused = false;

    // Entity ids already warned about an unrepresentable rotation
    // (IsAABBValid throttles its warning through this set). Mutable:
    // IsAABBValid is const (it answers a question), and the cache is
    // bookkeeping, not observable state.
    mutable std::unordered_set<uint32_t> m_WarnedEntities;

    // Baumgarte-style positional correction, tuned by hand:
    //   kCorrectionPercent = 0.8 — fix 80% of the penetration per step,
    //     not 100%: full correction over-corrects floating-point noise
    //     and makes resting bodies jitter. The remaining 20% is fixed
    //     next step. A resting cube converges in a handful of steps.
    //   kSlop = 0.01 — penetrations smaller than 1 cm are ignored:
    //     a resting cube sinks 1 cm and stops, instead of the solver
    //     fighting float error forever. 1 cm at this scene's scale
    //     (a 1-metre cube) is invisible; at a 1-mm scale it would not be.
    static constexpr float kCorrectionPercent = 0.8f;
    static constexpr float kSlop = 0.01f;
};

}
