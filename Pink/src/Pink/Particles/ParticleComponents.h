#pragma once

// ParticleComponents.h — emitter authoring data (Lesson 22).
//
// Same rule as every component since Lesson 16: plain data, logic in the
// system. What is NOT here is just as deliberate: the particle pool, the
// RNG, and the GPU buffers live in ParticleSystem's runtime table, keyed
// by entity. Two reasons:
//   1. A component is copied/moved by the sparse set (swap-remove); a
//      4,096-particle pool should never ride along with that.
//   2. GPU buffers must not be created in a constructor — subsystems and
//      components exist before the GL context does (the Dec 21 Mac
//      segfault). The system creates them lazily on first Render().

#include "Pink/Math/PinkMath.h"
#include "Pink/Renderer/RendererAPI.h" // BlendMode

#include <cstdint>

namespace Pink {

// Everything an artist tunes. Defaults = a gentle upward fountain, so a
// bare ParticleEmitterComponent already does something visible.
struct ParticleEmitterSpec
{
    // Capacity is a BUDGET, decided up front: the pool is preallocated
    // once and never grows mid-frame. Spawning past capacity drops the
    // particle (and counts the drop) instead of allocating.
    uint32_t MaxParticles = 1024;

    float EmissionRate = 60.0f;      // particles per second (continuous)
    float LifetimeMin = 0.8f;        // seconds
    float LifetimeMax = 1.6f;

    Vec3  Direction{ 0.0f, 1.0f, 0.0f }; // cone axis (normalized by system)
    float SpreadDegrees = 18.0f;         // cone half-angle
    float SpeedMin = 1.6f;               // m/s along the sampled direction
    float SpeedMax = 2.8f;
    float SpawnRadius = 0.05f;           // random offset in a sphere, metres

    Vec3  Gravity{ 0.0f, -2.2f, 0.0f };  // NOT -9.8: sparks float, rocks fall
    float Drag = 0.35f;                  // 1/s; v *= exp(-Drag*dt) approx
    float RotationSpeedMax = 2.0f;       // rad/s, sign randomized per particle

    // Colors are HDR linear (Lesson 14): values > 1 are legal and are
    // exactly what the bloom bright-extract looks for. Alpha in the end
    // color is the fade-out — no separate envelope curve today.
    Vec4 StartColor{ 4.0f, 2.2f, 0.6f, 1.0f };  // hot spark orange
    Vec4 EndColor{ 1.2f, 0.25f, 0.05f, 0.0f };  // cooling ember, faded
    float StartSize = 0.09f;                     // billboard edge, metres
    float EndSize = 0.02f;

    BlendMode Blend = BlendMode::Additive;
};

struct ParticleEmitterComponent
{
    ParticleEmitterSpec Spec;
    bool Emitting = true;

    // One-shot burst request: set to N (key press, Inspector button,
    // script, physics contact) and the system consumes it next update.
    // A field, not a method call, so anything that can see the component
    // can ask for a burst without knowing the system exists.
    uint32_t PendingBurst = 0;

    // System outputs (ParticleSystem rewrites these; Inspector reads).
    uint32_t AliveCount = 0;
    uint32_t DroppedCount = 0; // cumulative: pool-full drops. Non-zero =
                               // raise MaxParticles or lower the rate.
};

}
