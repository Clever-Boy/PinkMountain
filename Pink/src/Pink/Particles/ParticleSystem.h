#pragma once

// ParticleSystem.h — CPU simulation, GPU instancing (Lesson 22).
//
// THE ARCHITECTURE IN ONE PARAGRAPH: particles are simulated on the CPU
// in a fixed-capacity pool (spawn / integrate / kill, swap-remove), then
// the alive prefix is packed into a compact per-instance array and
// uploaded to a dynamic VBO. One instanced draw renders the whole
// emitter as camera-facing billboards. CPU sim costs an upload per frame
// (~36 bytes/particle) but buys everything gameplay wants: collisions,
// forces, events, debugging. The GPU alternative — stateless vertex-
// shader particles, transform feedback, compute — is the lesson's
// contrast case; our GL 3.3 core context has no compute shaders (4.3),
// and macOS OpenGL stops at 4.1, so "just use compute" is not portable
// advice on this engine's target machines.
//
// Priority 197: after Animation (195), before PostProcess (200). The
// ordering that matters is not init — it is that OnUpdate simulates
// before the client's OnRender draws, and Render() is called by the
// client INSIDE the HDR scene pass so sparks bloom and tone-map with
// the rest of the world (Lesson 14). Particles do not cast shadows:
// they are absent from the depth passes, deliberately.
//
// GL LAZINESS RULE: OnInit runs before Renderer::Init (Application::Run
// inits subsystems, then the renderer), so this system creates NO GPU
// resource in OnInit or any constructor. Shader/VAO/VBO appear on the
// first Render() call, when a context provably exists.

#include "Pink/Core/SubSystem.h"
#include "Pink/Math/PinkMath.h"
#include "Pink/Renderer/Buffer.h"
#include "Pink/Renderer/Shader.h"
#include "Pink/Renderer/VertexArray.h"
#include "Pink/Scene/Entity.h"

#include <cstdint>
#include <random>
#include <unordered_map>
#include <vector>

namespace Pink {

class Scene;
struct ParticleEmitterComponent;
struct ParticleEmitterSpec;

class PINK_API ParticleSystem : public SubSystem
{
public:
    void SetScene(Scene* scene) { m_Scene = scene; }

    void OnInit() override;
    void OnUpdate(float deltaTime) override;
    void OnShutdown() override;

    int GetInitPriority() const override { return 197; }

    // Draw every emitter. Call inside the HDR scene pass, after the
    // opaque scene: transparent things render last, back-to-front where
    // blending is order-dependent (Alpha), unsorted where it is not
    // (Additive — addition commutes, sorting it is wasted work).
    // cameraRight/cameraUp are the billboard basis; the caller owns the
    // camera convention, the system just spans quads with them.
    void Render(const Mat4& viewProjection, const Vec3& cameraPosition,
                const Vec3& cameraRight, const Vec3& cameraUp);

    uint32_t GetTotalAliveCount() const { return m_TotalAlive; }

private:
    // One simulated particle. AoS (array of structs) for teaching
    // clarity; a production system at 100k+ particles goes SoA so the
    // integrate loop streams only the fields it touches. The pool is
    // preallocated to capacity; [0, Alive) is the live prefix and the
    // rest is scratch — death is swap-remove, so order is NOT stable
    // and nothing may hold a pointer/index across an update.
    struct Particle
    {
        Vec3 Position;
        Vec3 Velocity;
        Vec4 StartColor;
        Vec4 EndColor;
        float StartSize = 0.1f;
        float EndSize = 0.1f;
        float Age = 0.0f;
        float Lifetime = 1.0f;
        float Rotation = 0.0f;
        float AngularVelocity = 0.0f;
    };

    // What crosses to the GPU, per particle per frame: 9 floats, 36 B.
    // Position+size pack into one vec4 attribute; color is HDR RGBA;
    // rotation spins the billboard in screen space. This struct IS the
    // instance-buffer layout — keep the BufferLayout in Render() in sync.
    struct ParticleInstance
    {
        Vec4 PositionSize; // xyz = world centre, w = edge length (m)
        Vec4 Color;        // HDR linear RGBA, already faded
        float Rotation = 0.0f;
    };
    static_assert(sizeof(ParticleInstance) == 36, "instance layout drifted");

    struct EmitterRuntime
    {
        std::vector<Particle> Pool;          // size == capacity, always
        uint32_t Alive = 0;
        double EmissionAccumulator = 0.0;    // fractional particles owed (double:
                                             // float drift loses ~1 particle/sec at 144 Hz)
        std::mt19937 Rng{ 0x50494E4Bu };     // "PINK"; reseeded per entity
        // GPU side, created lazily in Render() (context exists there).
        Ref<VertexArray> VertexArrayObject;
        Ref<VertexBuffer> InstanceBuffer;
        uint32_t InstanceCapacity = 0;
        std::vector<ParticleInstance> Instances; // CPU staging, reused
        std::vector<uint32_t> SortIndices;       // alpha sort scratch
    };

    EmitterRuntime& GetOrCreateRuntime(Entity entity,
                                       const ParticleEmitterSpec& spec);
    void Spawn(EmitterRuntime& runtime, const ParticleEmitterSpec& spec,
               const Vec3& emitterPosition, ParticleEmitterComponent& out);
    void EnsureGraphics(EmitterRuntime& runtime, uint32_t capacity);

    Scene* m_Scene = nullptr; // owned by the Sandbox (Lesson 16 pattern)
    std::unordered_map<uint32_t, EmitterRuntime> m_Runtimes; // by Entity id
    Ref<Shader> m_Shader;                 // lazy (first Render)
    Ref<VertexBuffer> m_QuadBuffer;       // shared billboard quad, lazy
    Ref<IndexBuffer> m_QuadIndexBuffer;   // shared, lazy
    uint32_t m_TotalAlive = 0;
};

}
