// ParticleSystem.cpp — spawn, integrate, kill, pack, upload, draw.

#include "Pink/Particles/ParticleSystem.h"

#include "Pink/Core/Assert.h"
#include "Pink/Core/Log.h"
#include "Pink/Particles/ParticleComponents.h"
#include "Pink/Renderer/Renderer.h"
#include "Pink/Scene/Components.h"
#include "Pink/Scene/Registry.h"
#include "Pink/Scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <iterator> // std::next

namespace Pink {

namespace {

// Uniform float in [lo, hi). mt19937 + uniform_real_distribution: not the
// fastest RNG, but deterministic across runs for a given seed — which is
// what makes a particle bug reproducible instead of "sometimes it pops".
float RandomRange(std::mt19937& rng, float lo, float hi)
{
    if (hi <= lo)
        return lo;
    std::uniform_real_distribution<float> dist(lo, hi);
    return dist(rng);
}

// Random direction inside a cone of half-angle `spreadRad` around `axis`.
// cosTheta is sampled uniformly in [cos(spread), 1] — sampling the ANGLE
// uniformly instead would bunch particles toward the rim (the solid-angle
// element is sin(theta) dtheta, so uniform cos is uniform over area).
Vec3 RandomConeDirection(std::mt19937& rng, const Vec3& axis, float spreadRad)
{
    Vec3 n = LengthSq(axis) > 1e-8f ? Normalize(axis) : Vec3{ 0.0f, 1.0f, 0.0f };
    // Any basis around n. The helper-vector choice flips when n is near
    // parallel to it — cross(n, nearParallel) degenerates to noise.
    Vec3 helper = std::fabs(n.y) < 0.99f ? Vec3{ 0.0f, 1.0f, 0.0f }
                                         : Vec3{ 1.0f, 0.0f, 0.0f };
    Vec3 tangent = Normalize(Cross(helper, n));
    Vec3 bitangent = Cross(n, tangent);

    float cosTheta = RandomRange(rng, std::cos(spreadRad), 1.0f);
    float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));
    float phi = RandomRange(rng, 0.0f, 6.28318530718f);
    return tangent * (sinTheta * std::cos(phi)) +
           bitangent * (sinTheta * std::sin(phi)) +
           n * cosTheta;
}

Vec4 Lerp(const Vec4& a, const Vec4& b, float t)
{
    return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t,
             a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t };
}

} // namespace

void ParticleSystem::OnInit()
{
    PM_CORE_ASSERT(m_Scene, "ParticleSystem: SetScene must be called before Run()");
    // NO GPU work here: subsystems init before Renderer::Init loads glad.
    // First Render() creates the shader and buffers (see EnsureGraphics).
}

void ParticleSystem::OnShutdown()
{
    // Release GPU refs while the context is still current (the window
    // outlives subsystem shutdown in Application::Run).
    m_Runtimes.clear();
    m_QuadBuffer.reset();
    m_QuadIndexBuffer.reset();
    m_Shader.reset();
}

ParticleSystem::EmitterRuntime& ParticleSystem::GetOrCreateRuntime(
    Entity entity, const ParticleEmitterSpec& spec)
{
    auto [it, inserted] = m_Runtimes.try_emplace(entity.GetId());
    EmitterRuntime& runtime = it->second;
    if (inserted)
    {
        // Deterministic per-emitter seed: same scene, same fountain,
        // every run. (rand()/time seeds make VFX bugs unreproducible.)
        runtime.Rng.seed(0x50494E4Bu ^ (entity.GetId() * 2654435761u));
    }
    // Capacity follows the spec (Inspector can resize live). Growing
    // reallocates the pool once, here — never inside the spawn loop.
    if (runtime.Pool.size() != spec.MaxParticles)
    {
        runtime.Pool.resize(spec.MaxParticles);
        runtime.Alive = std::min(runtime.Alive, spec.MaxParticles);
        runtime.Instances.reserve(spec.MaxParticles);
    }
    return runtime;
}

void ParticleSystem::Spawn(EmitterRuntime& runtime,
                           const ParticleEmitterSpec& spec,
                           const Vec3& emitterPosition,
                           ParticleEmitterComponent& out)
{
    if (runtime.Alive >= runtime.Pool.size())
    {
        ++out.DroppedCount; // budget spent; drop, never allocate
        return;
    }

    Particle& p = runtime.Pool[runtime.Alive++];
    // Random point in the spawn sphere: cone-direction trick with a
    // 180-degree spread gives a uniform direction; cube-root radius
    // keeps density uniform through the volume (r^3 ~ volume).
    Vec3 offsetDir = RandomConeDirection(runtime.Rng, Vec3{ 0.0f, 1.0f, 0.0f },
                                         3.14159265359f);
    float radius = spec.SpawnRadius *
                   std::cbrt(RandomRange(runtime.Rng, 0.0f, 1.0f));
    p.Position = emitterPosition + offsetDir * radius;

    Vec3 dir = RandomConeDirection(runtime.Rng, spec.Direction,
                                   Radians(std::max(spec.SpreadDegrees, 0.0f)));
    p.Velocity = dir * RandomRange(runtime.Rng, spec.SpeedMin, spec.SpeedMax);
    p.StartColor = spec.StartColor;
    p.EndColor = spec.EndColor;
    p.StartSize = spec.StartSize;
    p.EndSize = spec.EndSize;
    p.Age = 0.0f;
    // Lifetime floor: a zero/negative lifetime would divide by zero in
    // the render pack (t = Age / Lifetime). Clamp at birth, once.
    p.Lifetime = std::max(RandomRange(runtime.Rng, spec.LifetimeMin,
                                      spec.LifetimeMax), 0.01f);
    p.Rotation = RandomRange(runtime.Rng, 0.0f, 6.28318530718f);
    p.AngularVelocity = RandomRange(runtime.Rng, -spec.RotationSpeedMax,
                                    spec.RotationSpeedMax);
}

void ParticleSystem::OnUpdate(float deltaTime)
{
    if (!m_Scene)
        return;

    // Reap runtimes of destroyed entities / removed components, or the
    // table leaks a pool (and GPU buffers) per dead emitter forever.
    for (auto it = m_Runtimes.begin(); it != m_Runtimes.end();)
    {
        Entity entity(it->first);
        bool alive = m_Scene->GetRegistry().IsAlive(entity) &&
                     m_Scene->GetRegistry().HasComponent<ParticleEmitterComponent>(entity);
        it = alive ? std::next(it) : m_Runtimes.erase(it);
    }

    m_TotalAlive = 0;
    View<TransformComponent, ParticleEmitterComponent> emitters(m_Scene->GetRegistry());
    for (Entity entity : emitters)
    {
        auto& registry = m_Scene->GetRegistry();
        auto& emitter = registry.GetComponent<ParticleEmitterComponent>(entity);
        const ParticleEmitterSpec& spec = emitter.Spec;
        EmitterRuntime& runtime = GetOrCreateRuntime(entity, spec);

        // Emitter world position = translation column of the world
        // matrix. Subsystem update runs before Scene::Update rebuilds
        // world matrices, so a MOVING emitter spawns one frame behind
        // its transform — invisible at 60 Hz, and the honest price of
        // the Lesson-3 ordering. (Particles themselves are world-space:
        // once born they ignore the emitter — "local space" particles
        // that stick to a moving emitter are a spec flag for later.)
        const Mat4& world = registry.GetComponent<TransformComponent>(entity).WorldMatrix;
        Vec3 emitterPosition{ world.m[12], world.m[13], world.m[14] };

        // --- Emission: rate * dt is fractional; the accumulator carries
        // the remainder so 60/s at 144 Hz still emits 60/s, not 0 or 144.
        if (emitter.Emitting && spec.EmissionRate > 0.0f)
        {
            runtime.EmissionAccumulator +=
                static_cast<double>(spec.EmissionRate) * deltaTime;
            // +1e-4: dt itself is a float (1/144 is not exact), so a
            // perfect accumulator still lands a hair under 60.000 after
            // a second. The epsilon is 1/10000th of a particle — it
            // cannot invent a visible extra spawn.
            uint32_t toSpawn = static_cast<uint32_t>(
                runtime.EmissionAccumulator + 1e-4);
            runtime.EmissionAccumulator -= static_cast<double>(toSpawn);
            for (uint32_t i = 0; i < toSpawn; ++i)
                Spawn(runtime, spec, emitterPosition, emitter);
        }
        // Bursts are consumed even when Emitting is off: a burst is an
        // event ("the cube landed"), not a state.
        for (uint32_t i = 0; i < emitter.PendingBurst; ++i)
            Spawn(runtime, spec, emitterPosition, emitter);
        emitter.PendingBurst = 0;

        // --- Integrate + kill. Semi-implicit Euler, same as Lesson 18
        // physics: velocity first, then position from the NEW velocity.
        // Iterate the live prefix; on death swap-remove the last alive
        // particle into the hole and re-examine this slot (do not ++i).
        float dragFactor = std::exp(-std::max(spec.Drag, 0.0f) * deltaTime);
        for (uint32_t i = 0; i < runtime.Alive;)
        {
            Particle& p = runtime.Pool[i];
            p.Age += deltaTime;
            if (p.Age >= p.Lifetime)
            {
                p = runtime.Pool[--runtime.Alive]; // swap-remove
                continue;
            }
            p.Velocity = (p.Velocity + spec.Gravity * deltaTime) * dragFactor;
            p.Position += p.Velocity * deltaTime;
            p.Rotation += p.AngularVelocity * deltaTime;
            ++i;
        }

        emitter.AliveCount = runtime.Alive;
        m_TotalAlive += runtime.Alive;
    }
}

void ParticleSystem::EnsureGraphics(EmitterRuntime& runtime, uint32_t capacity)
{
    if (!m_Shader)
    {
        // Logical VFS path; Shader::Create resolves it centrally
        // (the Dec 21 fix — every loader goes through the VFS).
        m_Shader = Shader::Create("assets/shaders/Particle.glsl");
        PM_CORE_ASSERT(m_Shader, "ParticleSystem: Particle.glsl failed to load");

        // One shared unit quad for every emitter: corners in [-0.5, 0.5]
        // (so size = edge length) + UVs for the soft-disc falloff.
        float quad[] = {
            // corner      uv
            -0.5f, -0.5f,  0.0f, 0.0f,
             0.5f, -0.5f,  1.0f, 0.0f,
             0.5f,  0.5f,  1.0f, 1.0f,
            -0.5f,  0.5f,  0.0f, 1.0f,
        };
        m_QuadBuffer = VertexBuffer::Create(quad, sizeof(quad));
        m_QuadBuffer->SetLayout({
            { ShaderDataType::Float2, "a_Corner" },
            { ShaderDataType::Float2, "a_TexCoord" },
        });
        uint32_t indices[] = { 0, 1, 2, 2, 3, 0 };
        m_QuadIndexBuffer = IndexBuffer::Create(indices, 6);
        PM_CORE_INFO("ParticleSystem: graphics ready (instanced billboards)");
    }

    if (!runtime.VertexArrayObject || runtime.InstanceCapacity != capacity)
    {
        // (Re)build this emitter's VAO: shared quad (per-vertex) +
        // instance buffer (per-instance, divisor 1). Attribute locations
        // are assigned in add order: 0,1 = quad; 2,3,4 = instance.
        // Particle.glsl declares exactly those locations.
        runtime.InstanceBuffer =
            VertexBuffer::Create(capacity * static_cast<uint32_t>(sizeof(ParticleInstance)));
        runtime.InstanceBuffer->SetLayout({
            { ShaderDataType::Float4, "a_InstancePositionSize", false, true },
            { ShaderDataType::Float4, "a_InstanceColor",        false, true },
            { ShaderDataType::Float,  "a_InstanceRotation",     false, true },
        });
        runtime.VertexArrayObject = VertexArray::Create();
        runtime.VertexArrayObject->AddVertexBuffer(m_QuadBuffer);
        runtime.VertexArrayObject->AddVertexBuffer(runtime.InstanceBuffer);
        runtime.VertexArrayObject->SetIndexBuffer(m_QuadIndexBuffer);
        runtime.InstanceCapacity = capacity;
    }
}

void ParticleSystem::Render(const Mat4& viewProjection,
                            const Vec3& cameraPosition,
                            const Vec3& cameraRight, const Vec3& cameraUp)
{
    if (!m_Scene)
        return;

    View<TransformComponent, ParticleEmitterComponent> emitters(m_Scene->GetRegistry());
    bool anyDrawn = false;
    for (Entity entity : emitters)
    {
        auto& emitter = m_Scene->GetRegistry()
                            .GetComponent<ParticleEmitterComponent>(entity);
        EmitterRuntime& runtime = GetOrCreateRuntime(entity, emitter.Spec);
        if (runtime.Alive == 0)
            continue;

        EnsureGraphics(runtime, emitter.Spec.MaxParticles);

        // --- Pack the live prefix into instance data. Alpha emitters
        // sort back-to-front (painter's algorithm: far smoke first, or
        // near smoke incorrectly tints what is behind it). Additive
        // skips the sort — a+b == b+a, order cannot matter.
        runtime.Instances.resize(runtime.Alive);
        auto packOne = [&](uint32_t dst, const Particle& p) {
            float t = std::clamp(p.Age / p.Lifetime, 0.0f, 1.0f);
            ParticleInstance& inst = runtime.Instances[dst];
            inst.PositionSize = Vec4{ p.Position,
                                      p.StartSize + (p.EndSize - p.StartSize) * t };
            inst.Color = Lerp(p.StartColor, p.EndColor, t);
            inst.Rotation = p.Rotation;
        };
        if (emitter.Spec.Blend == BlendMode::Alpha && runtime.Alive > 1)
        {
            runtime.SortIndices.resize(runtime.Alive);
            for (uint32_t i = 0; i < runtime.Alive; ++i)
                runtime.SortIndices[i] = i;
            std::sort(runtime.SortIndices.begin(), runtime.SortIndices.end(),
                      [&](uint32_t a, uint32_t b) {
                          float da = LengthSq(runtime.Pool[a].Position - cameraPosition);
                          float db = LengthSq(runtime.Pool[b].Position - cameraPosition);
                          return da > db; // farthest first
                      });
            for (uint32_t i = 0; i < runtime.Alive; ++i)
                packOne(i, runtime.Pool[runtime.SortIndices[i]]);
        }
        else
        {
            for (uint32_t i = 0; i < runtime.Alive; ++i)
                packOne(i, runtime.Pool[i]);
        }

        // Upload only the alive prefix. SetData orphans the buffer
        // first, so the CPU never waits on last frame's draw.
        runtime.InstanceBuffer->SetData(
            runtime.Instances.data(),
            runtime.Alive * static_cast<uint32_t>(sizeof(ParticleInstance)));

        // --- Draw state: depth TEST stays on (cubes occlude sparks),
        // depth WRITE off (sparks do not occlude each other), blending
        // per spec. Restored below — leaked blend/depth state is the
        // transparent-pass version of Lesson 21's u_Skinned leak.
        Renderer::SetBlendMode(emitter.Spec.Blend);
        Renderer::SetDepthWrite(false);
        m_Shader->Bind();
        m_Shader->SetMat4("u_ViewProjection", viewProjection);
        m_Shader->SetFloat3("u_CameraRight", cameraRight);
        m_Shader->SetFloat3("u_CameraUp", cameraUp);
        Renderer::SubmitInstanced(m_Shader, runtime.VertexArrayObject,
                                  runtime.Alive);
        anyDrawn = true;
    }

    if (anyDrawn)
    {
        Renderer::SetDepthWrite(true);
        Renderer::SetBlendMode(BlendMode::None);
    }
}

}
