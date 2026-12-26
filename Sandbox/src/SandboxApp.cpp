// SandboxApp.cpp — the demo client (Lessons 2–22).
// The engine owns main() (see Core/EntryPoint.h); this file only describes
// the application: its window spec, its subsystems, and its per-frame hooks.
//
// Current state (Lesson 20): the gold cube is SCRIPTED — a Lua file
// (Sandbox/assets/scripts/gold_cube.lua) hops it every few seconds
// once it settles and bonus-bounces hard landings. Edit the .lua
// while the app runs; it hot-reloads. The cubes are physics bodies
// (Lesson 18)
// and now they make NOISE — every landing thuds at its contact point,
// louder the harder it hits, panned by where it lands relative to the
// camera (the listener). A streamed ambient pad loops on the Music
// bus, the gold cube hums as a positional emitter, Space pops it with
// a UI click, and M mutes. Space pops the gold cube, R resets the
// drop. The editor's Inspector shows live velocity.
// Key 1 = Blinn-Phong, key 2 = PBR. Key V toggles shadows, B toggles bloom,
// T cycles the tone-map operator, [ and ] step exposure ∓0.25 EV.
// (The keys still work — but the Post panel does the same job with sliders.
// The editor is the point: keys are a demo, sliders are a tool.)
//
// Lesson 21 adds a skinned, keyframe-animated arm behind the cubes:
// four joints (Root/Elbow/Wrist/Tip), a 2-second looping "Wave" clip
// sampled with quaternion slerp, linear-blend skinning in the vertex
// shader. Key A pauses/resumes it; select "Animated Arm" in the
// Hierarchy to scrub time and speed in the Inspector.
//
// Lesson 22 adds particles: an additive spark fountain (HDR colors, so
// it blooms) and an alpha-blended smoke emitter (sorted back-to-front),
// both CPU-simulated in fixed pools and drawn as ONE instanced call per
// emitter. Key P fires a 160-particle burst from the fountain; select
// either emitter in the Hierarchy to tune rate/lifetime/size live and
// watch the alive/dropped counters in the Inspector.
//
// Lesson 16's spinning CubeGroup is RETIRED today, on purpose: a
// rigidbody must be a root entity (physics writes world positions into
// Local.Position, and a parented entity's local position means something
// else — see PhysicsSystem.h). The hierarchy still exists — SetParent
// still works for non-physics entities — but the cubes are free bodies now.

#include "Pink/Core/EntryPoint.h" // pulls in Application + Log + main()

#include "Pink/Platform/KeyCodes.h"
#include "Pink/Platform/Input.h"
#include "Pink/Core/VirtualFileSystem.h"
#include "Pink/Asset/AssetManager.h"
#include "Pink/Renderer/Mesh.h"
#include "Pink/Renderer/Renderer.h"
#include "Pink/Renderer/Shader.h"
#include "Pink/Renderer/Texture.h"
#include "Pink/Renderer/Camera.h"
#include "Pink/Renderer/Light.h"
#include "Pink/Renderer/Material.h"
#include "Pink/Renderer/LightManager.h"
#include "Pink/Renderer/ShadowMap.h"
#include "Pink/Renderer/PostProcess.h"
#include "Pink/ImGui/ImGuiLayer.h"
#include "Pink/Scene/Scene.h"
#include "Pink/Scene/Components.h"
#include "Pink/Physics/PhysicsSystem.h"
#include "Pink/Physics/PhysicsComponents.h"
#include "Pink/Audio/AudioSystem.h"
#include "Pink/Audio/AudioComponents.h"
#include "Pink/Scripting/ScriptSystem.h"
#include "Pink/Scripting/ScriptComponents.h"
#include "Pink/Animation/AnimationComponents.h"
#include "Pink/Animation/AnimationSystem.h"
#include "Pink/Particles/ParticleComponents.h"
#include "Pink/Particles/ParticleSystem.h"
#include "Pink/Memory/MemoryService.h"

#include <imgui.h> // Lesson 17: the panels below are client code — the engine
                   // exposes imgui.h via its PUBLIC link (see Pink/CMakeLists.txt)

#include <algorithm> // std::clamp
#include <cmath>
#include <cstdio> // std::snprintf (inspector name buffer)
#include <cstring> // std::strncpy (same)
#include <filesystem>
#include <string>

class SandboxApp : public Pink::Application
{
public:
    SandboxApp()
    {
        // Lesson 15: the VFS is mounted before ANY subsystem initializes
        // — the AssetManager's watcher and every loader resolve through
        // it. "assets" is the logical root; the physical root is the
        // Sandbox asset directory (relative to the project root, i.e.
        // run the exe from the repo root, as the README instructs).
        Pink::VirtualFileSystem::Mount("assets", "Sandbox/assets");

        AddSubsystem<Pink::MemoryService>();
        m_Lights = &AddSubsystem<Pink::LightManager>();
        m_PostProcess = &AddSubsystem<Pink::PostProcess>();
        m_Assets = &AddSubsystem<Pink::AssetManager>();
        // Lesson 18: physics. SetScene hands over the world the system
        // steps — the Scene is owned by the Sandbox (Lesson 16), so the
        // pointer is valid for the app's whole lifetime. Must happen
        // before Run(): PhysicsSystem::OnInit asserts the scene is set.
        m_Physics = &AddSubsystem<Pink::PhysicsSystem>();
        m_Physics->SetScene(&m_Scene);
        // Lesson 19: audio. SetScene enables AudioSourceComponent
        // emitters (the gold cube's hum); one-shots need no scene.
        m_Audio = &AddSubsystem<Pink::AudioSystem>();
        m_Audio->SetScene(&m_Scene);
        // Lesson 20: scripting. The bindings reach physics and audio
        // through these pointers; all three outlive the app.
        m_Scripts = &AddSubsystem<Pink::ScriptSystem>();
        m_Scripts->SetScene(&m_Scene);
        m_Scripts->SetPhysics(m_Physics);
        m_Scripts->SetAudio(m_Audio);
        // Lesson 21: animation. Priority 195 (after scripting, before
        // post) — see AnimationSystem.h for the ordering contract.
        m_Animation = &AddSubsystem<Pink::AnimationSystem>();
        m_Animation->SetScene(&m_Scene);
        // Lesson 22: particles. Priority 197 (after animation, before
        // post). No GPU work at init — the system builds its shader and
        // buffers lazily on first Render(), inside the HDR pass.
        m_Particles = &AddSubsystem<Pink::ParticleSystem>();
        m_Particles->SetScene(&m_Scene);
        // Lesson 17: the UI layer. Priority 300 (last in, first out) —
        // its init is lazy anyway (see ImGuiLayer.h), so the priority only
        // orders its shutdown relative to the other subsystems.
        m_ImGuiLayer = &AddSubsystem<Pink::ImGuiLayer>();
    }

protected:
    Pink::WindowSpec GetWindowSpec() override
    {
        Pink::WindowSpec spec;
        spec.Title = "PinkMountain Sandbox";
        spec.Width = 1280;
        spec.Height = 720;
        return spec;
    }

    void OnStart() override
    {
        using namespace Pink;

        // --- Lesson 15: the cube, loaded from disk --------------------------
        // The 24-vertex procedural cube from Lessons 11–14 is now a file:
        // assets/models/cube.obj. Same CCW winding, same per-face normals,
        // same UVs — the mesh that comes back should be byte-identical in
        // spirit to the one this code used to build by hand. Load() is
        // SYNCHRONOUS here on purpose: this is level load, the one place
        // a stall is acceptable (the screen is still black). The async
        // texture below is the contrast case.
        m_CubeMesh = m_Assets->Load<Mesh>("assets/models/cube.obj");
        PM_CORE_ASSERT(m_CubeMesh, "Sandbox: failed to load assets/models/cube.obj");
        PM_CORE_ASSERT(m_CubeMesh->GetVertexCount() == 24 && m_CubeMesh->GetIndexCount() == 36,
                       "Sandbox: cube.obj should dedupe to 24 verts / 36 indices");
        {
            Vec3 mn, mx;
            m_CubeMesh->ComputeBounds(mn, mx);
            PM_INFO("Cube bounds: min ({}, {}, {}) max ({}, {}, {})", mn.x, mn.y, mn.z, mx.x, mx.y, mx.z);
        }

        // --- Lesson 15: async texture ----------------------------------------
        // The checkerboard loads on a WORKER thread (decode) and uploads
        // on the MAIN thread (AssetManager's completion queue). The frame
        // never waits for it: the gold cube renders with its flat albedo
        // until the callback fires and swaps in the map. Try it: the
        // texture appears a frame or two after startup, with no hitch.
        m_Assets->LoadTextureAsync("assets/textures/checker.ppm",
            [this](Ref<Asset> asset)
            {
                auto tex = std::dynamic_pointer_cast<TextureAsset>(asset);
                if (!tex)
                {
                    PM_CORE_ERROR("Sandbox: async texture load failed — gold cube stays flat");
                    return;
                }
                // Lesson 16: materials now live in components. The gold
                // cube's entity handle was stored at build time; the
                // callback runs on the main thread during OnUpdate, so
                // touching the component here is safe.
                if (m_GoldCube.IsValid())
                {
                    auto& gold = m_Scene.GetRegistry().GetComponent<MeshRendererComponent>(m_GoldCube);
                    gold.Surface.AlbedoMap = tex->GetTexture();
                    PM_INFO("Sandbox: checker texture arrived ({}x{}), applied to gold cube",
                            tex->GetWidth(), tex->GetHeight());
                }
            });

        // --- Lesson 16: the floor, now a real asset ------------------------
        // Same 20x20 plane at y = -0.5, now loaded from floor.obj instead
        // of hand-built in code. 4 verts / 6 indices after the loader's
        // dedup — and note the winding: the OBJ file uses the CORRECT
        // +Y-outward winding, unlike the old procedural floor (which only
        // rendered because face culling is off).
        m_FloorMesh = m_Assets->Load<Mesh>("assets/models/floor.obj");
        PM_CORE_ASSERT(m_FloorMesh, "Sandbox: failed to load assets/models/floor.obj");
        PM_CORE_ASSERT(m_FloorMesh->GetVertexCount() == 4 && m_FloorMesh->GetIndexCount() == 6,
                       "Sandbox: floor.obj should dedupe to 4 verts / 6 indices");

        // The two lighting shaders. Key 1 = Phong, key 2 = PBR.
        // Lesson 15: paths resolve through the VFS — the same logical
        // paths ("assets/shaders/...") work from any working directory
        // that has the mount; the fallback keeps the old relative path
        // if the mount is missing (defensive, logs a VFS warning).
        auto resolveOr = [](const std::string& logical) {
            return VirtualFileSystem::Resolve(logical)
                .value_or(std::filesystem::path(logical)).string();
        };
        m_PhongPath = resolveOr("assets/shaders/Lit_Phong.glsl");
        m_PBRPath = resolveOr("assets/shaders/Lit_PBR.glsl");
        m_PhongShader = Shader::Create(m_PhongPath);
        m_PBRShader = Shader::Create(m_PBRPath);
        m_PhongWriteTime = std::filesystem::last_write_time(m_PhongPath);
        m_PBRWriteTime = std::filesystem::last_write_time(m_PBRPath);
        m_ActiveShader = m_PBRShader; // start on PBR — the lesson's destination

        // Lesson 13 shadow maps: initialize GPU framebuffers only now,
        // in OnStart(), after the window/context and glad exist. Creating
        // them in member constructors segfaults through null GL pointers.
        m_DirShadow.Init(2048);
        m_PointShadow.Init(1024, 25.0f);

        // Lesson 13: the depth shaders (no hot reload needed — they rarely change).
        m_DepthShader = Shader::Create("assets/shaders/Depth.glsl");
        m_DepthCubeShader = Shader::Create("assets/shaders/DepthCube.glsl");

        // --- Lesson 12: the scene's lights --------------------------------
        DirectionalLight sun;
        sun.Direction = Normalize(Vec3{ -0.5f, -1.0f, -0.3f });
        sun.Color = Vec3{ 1.0f, 0.96f, 0.90f }; // warm noon sun
        sun.Intensity = 1.2f;
        m_Lights->SetSun(sun);
        m_DirShadow.SetLightDirection(sun.Direction);

        PointLight warm; // warm practical, stage right — THE shadow-casting point light
        warm.Position = Vec3{ 3.0f, 2.0f, 2.0f };
        warm.Color = Vec3{ 1.0f, 0.6f, 0.3f };
        warm.Intensity = 8.0f; // 1/d² eats most of it: at d=4, effective ~= 0.5
        warm.Range = 12.0f;
        m_Lights->AddPointLight(warm);
        m_PointShadow.SetLightPosition(warm.Position);
        m_WarmLightPos = warm.Position;

        PointLight cool; // cool rim, stage left — unshadowed
        cool.Position = Vec3{ -3.0f, 1.5f, -1.0f };
        cool.Color = Vec3{ 0.3f, 0.5f, 1.0f };
        cool.Intensity = 6.0f;
        cool.Range = 12.0f;
        m_Lights->AddPointLight(cool);

        // --- Lesson 12: the three materials (now owned by components) -----
        // Same values as before — they just live in MeshRendererComponents
        // now instead of a Sandbox-side vector. Fully initialized (AO and
        // AlbedoMap spelled out) so -Wmissing-field-initializers stays quiet.
        Material redPlastic{ Vec3{ 0.80f, 0.05f, 0.05f }, 0.0f, 0.35f, 1.0f, nullptr };
        Material brushedSteel{ Vec3{ 0.70f, 0.72f, 0.75f }, 1.0f, 0.40f, 1.0f, nullptr };
        Material gold{ Vec3(1.00f, 0.71f, 0.29f), 1.0f, 0.25f, 1.0f, nullptr };
        Material matteGray{ Vec3{ 0.5f, 0.5f, 0.5f }, 0.0f, 0.9f, 1.0f, nullptr }; // floor

        // --- Lesson 18: the scene becomes a physics world ------------------
        // The floor is a STATIC collider: a BoxColliderComponent with NO
        // rigidbody. No rigidbody = infinite mass = the solver never
        // moves it, and the pair loop skips static-vs-static tests.
        // The floor plane sits at y = -0.5 (floor.obj), so the box is
        // centred half a half-height BELOW it: top face exactly at
        // -0.5, flush with the visual plane, and a resting cube (half
        // height 0.5) settles with its centre at y = 0. (Centring the
        // box ON the plane would leave the cubes floating 5 cm above
        // it — the collider is a slab, the mesh is a plane, and the
        // slab's top face is what the cubes actually stand on.)
        Entity floor = m_Scene.CreateEntity("Floor");
        m_Scene.GetRegistry().AddComponent<MeshRendererComponent>(
            floor, MeshRendererComponent{ m_FloorMesh, matteGray });
        m_Scene.GetRegistry().AddComponent<BoxColliderComponent>(
            floor, BoxColliderComponent{ Vec3{ 10.0f, 0.05f, 10.0f }, Vec3{ 0.0f, -0.55f, 0.0f } });

        const Material cubeMaterials[3] = { redPlastic, brushedSteel, gold };
        const char* cubeNames[3] = { "Red Cube", "Steel Cube", "Gold Cube" };
        const float xs[3] = { -2.2f, 0.0f, 2.2f };
        const float spawnHeights[3] = { 2.0f, 3.0f, 4.0f }; // staggered: watch them land one by one
        for (int i = 0; i < 3; ++i)
        {
            Entity cube = m_Scene.CreateEntity(cubeNames[i]);
            auto& transform = m_Scene.GetRegistry().GetComponent<TransformComponent>(cube);
            transform.Local.Position = Vec3{ xs[i], spawnHeights[i], 0.0f };
            m_Scene.GetRegistry().AddComponent<MeshRendererComponent>(
                cube, MeshRendererComponent{ m_CubeMesh, cubeMaterials[i] });
            // Lesson 18: a dynamic body. Mass 1 kg, restitution 0.4
            // (a visible bounce, then settle), friction 0.5. The
            // collider is the unit cube's own half extents (0.5^3).
            // NOTE: no SpinComponent, no parent. The spin system and
            // the physics system would both write Local.Rotation, and
            // a parent would make Local.Position mean something else —
            // two owners of one transform is a bug (PhysicsSystem.h).
            RigidbodyComponent body;
            body.Restitution = 0.4f;
            body.Friction = 0.5f;
            m_Scene.GetRegistry().AddComponent<RigidbodyComponent>(cube, body);
            m_Scene.GetRegistry().AddComponent<BoxColliderComponent>(
                cube, BoxColliderComponent{ Vec3{ 0.5f, 0.5f, 0.5f }, Vec3{ 0.0f, 0.0f, 0.0f } });
            m_Cubes[i] = cube;
            m_CubeSpawns[i] = transform.Local.Position;
            if (i == 2)
                m_GoldCube = cube; // the async texture callback needs this
        }

        // --- Lesson 19: audio -------------------------------------------
        // Clips register through the VFS (logical paths, Lesson 15).
        // Registration does not decode; miniaudio reference-counts the
        // file data across voices.
        m_ImpactClip = m_Audio->RegisterClip("assets/audio/impact.wav");
        m_ClickClip  = m_Audio->RegisterClip("assets/audio/click.wav");

        // The gold cube is an EMITTER: a looping hum glued to its world
        // position by the AudioSystem. Orbit the camera and the hum
        // pans; pop the cube with Space and it dopplers. State, not
        // event — so it is a component (AudioComponents.h).
        AudioSourceComponent hum;
        hum.Clip = "assets/audio/hum.wav";
        hum.Volume = 0.5f;
        hum.Loop = true;
        hum.Spatial = true;
        hum.PlayOnStart = true;
        hum.MinDistance = 2.5f; // camera orbits ~8-10 m out: see attenuation math in the lesson
        hum.MaxDistance = 18.0f;
        hum.Priority = 50;
        m_Scene.GetRegistry().AddComponent<AudioSourceComponent>(m_GoldCube, hum);

        // Lesson 20: behaviour as data. The component is just a path;
        // the ScriptSystem discovers it on its first update pass,
        // loads the file through the VFS, and calls OnCreate. From
        // here the gold cube's hop timing lives in a text file.
        m_Scene.GetRegistry().AddComponent<ScriptComponent>(
            m_GoldCube, ScriptComponent{ "assets/scripts/gold_cube.lua", true });

        // --- Lesson 21: the animated arm ---------------------------------
        // Skeleton first: joints parent-before-child, each BindLocal one
        // metre above its parent — the bind pose is a straight vertical
        // bar, which is exactly the pose the procedural mesh is built in.
        // Inverse bind poses are computed inside AddJoint (Lesson 21's
        // new Mat4 Inverse); nobody writes them by hand.
        auto skeleton = CreateRef<Skeleton>();
        Transform rootBind;  rootBind.Position  = Vec3{ 0.0f, 0.0f, 0.0f };
        Transform jointBind; jointBind.Position = Vec3{ 0.0f, 1.0f, 0.0f };
        uint32_t rootJoint  = skeleton->AddJoint("Root",  -1, rootBind);
        uint32_t elbowJoint = skeleton->AddJoint("Elbow", static_cast<int32_t>(rootJoint), jointBind);
        uint32_t wristJoint = skeleton->AddJoint("Wrist", static_cast<int32_t>(elbowJoint), jointBind);
        uint32_t tipJoint   = skeleton->AddJoint("Tip",   static_cast<int32_t>(wristJoint), jointBind);
        (void)tipJoint; // the tip caps the chain; it carries no keys

        // The clip: 2 seconds, looping. Rotation keys only for the arm
        // joints (position/scale fall back to bind — try deleting the
        // root position track and watch nothing collapse), plus a small
        // root bob so position interpolation is visible too. Angles are
        // about Z: the arm bends in the XY plane, facing the camera.
        auto wave = CreateRef<AnimationClip>("Wave", 2.0f, skeleton->GetJointCount());
        auto zRot = [](float degrees) {
            return Quat::FromAxisAngle(Vec3{ 0.0f, 0.0f, 1.0f }, Radians(degrees));
        };
        wave->GetTrack(rootJoint).Positions = {
            { 0.0f, Vec3{ 0.0f, 0.0f, 0.0f } },
            { 1.0f, Vec3{ 0.0f, 0.08f, 0.0f } },
            { 2.0f, Vec3{ 0.0f, 0.0f, 0.0f } },
        };
        wave->GetTrack(rootJoint).Rotations = {
            { 0.0f, zRot(-8.0f) }, { 1.0f, zRot(8.0f) }, { 2.0f, zRot(-8.0f) },
        };
        wave->GetTrack(elbowJoint).Rotations = {
            { 0.0f, zRot(-38.0f) }, { 1.0f, zRot(42.0f) }, { 2.0f, zRot(-38.0f) },
        };
        wave->GetTrack(wristJoint).Rotations = {
            { 0.0f, zRot(28.0f) }, { 1.0f, zRot(-32.0f) }, { 2.0f, zRot(28.0f) },
        };
        // First key == last key on every track: that is what makes the
        // loop seamless. Break it (change a 2.0s key) and the pop at the
        // wrap is the lesson.

        Material teal{ Vec3{ 0.05f, 0.55f, 0.60f }, 0.1f, 0.35f, 1.0f, nullptr };
        Entity arm = m_Scene.CreateEntity("Animated Arm");
        auto& armTransform = m_Scene.GetRegistry().GetComponent<TransformComponent>(arm);
        armTransform.Local.Position = Vec3{ 3.6f, -0.5f, -1.8f }; // behind/right of the cubes, base on the floor
        m_Scene.GetRegistry().AddComponent<SkinnedMeshRendererComponent>(
            arm, SkinnedMeshRendererComponent{
                SkinnedMesh::CreateSegmentedArm({ 0.0f, 1.0f, 2.0f, 3.0f }, 0.18f, 0.25f),
                teal });
        AnimatorComponent animator;
        animator.SkeletonAsset = skeleton;
        animator.Clip = wave;
        animator.Playing = true;
        animator.Loop = true;
        m_Scene.GetRegistry().AddComponent<AnimatorComponent>(arm, animator);
        m_AnimatedArm = arm;
        PM_INFO("Sandbox: animated arm ready ({} joints, clip '{}', {:.1f}s)",
                skeleton->GetJointCount(), wave->GetName(), wave->GetDuration());

        // --- Lesson 22: two emitters, the two blend modes --------------
        // Spark fountain: additive + HDR start color (4.0, 2.2, 0.6) —
        // above the bloom threshold, so fresh sparks glow and cooling
        // embers stop glowing as the color lerps down. No sorting:
        // addition commutes.
        Entity fountain = m_Scene.CreateEntity("Spark Fountain");
        m_Scene.GetRegistry().GetComponent<TransformComponent>(fountain)
            .Local.Position = Vec3{ -3.4f, -0.5f, -0.6f };
        {
            ParticleEmitterComponent emitter; // defaults ARE the fountain
            emitter.Spec.MaxParticles = 2048;
            emitter.Spec.EmissionRate = 220.0f;
            m_Scene.GetRegistry().AddComponent<ParticleEmitterComponent>(
                fountain, emitter);
        }
        m_SparkFountain = fountain;

        // Smoke: alpha-blended, sorted back-to-front, growing and
        // fading. Slow rate, long life, big soft billboards — the
        // opposite corner of the parameter space from sparks, same code.
        Entity smoke = m_Scene.CreateEntity("Smoke");
        m_Scene.GetRegistry().GetComponent<TransformComponent>(smoke)
            .Local.Position = Vec3{ 3.0f, -0.5f, 1.6f };
        {
            ParticleEmitterComponent emitter;
            emitter.Spec.MaxParticles = 512;
            emitter.Spec.EmissionRate = 14.0f;
            emitter.Spec.LifetimeMin = 2.4f;
            emitter.Spec.LifetimeMax = 4.0f;
            emitter.Spec.SpreadDegrees = 10.0f;
            emitter.Spec.SpeedMin = 0.45f;
            emitter.Spec.SpeedMax = 0.75f;
            emitter.Spec.SpawnRadius = 0.22f;
            emitter.Spec.Gravity = Vec3{ 0.12f, 0.22f, 0.0f }; // buoyant + drift
            emitter.Spec.Drag = 0.55f;
            emitter.Spec.RotationSpeedMax = 0.35f;
            emitter.Spec.StartColor = Vec4{ 0.32f, 0.33f, 0.36f, 0.34f };
            emitter.Spec.EndColor = Vec4{ 0.45f, 0.46f, 0.50f, 0.0f };
            emitter.Spec.StartSize = 0.45f;
            emitter.Spec.EndSize = 1.55f;
            emitter.Spec.Blend = BlendMode::Alpha;
            m_Scene.GetRegistry().AddComponent<ParticleEmitterComponent>(
                smoke, emitter);
        }
        PM_INFO("Sandbox: particle emitters ready (fountain 2048 cap, smoke 512 cap; P = burst)");

        // Ambient pad on the Music bus: streamed (long-file path),
        // non-spatial (music has no position), Priority 100 so voice
        // stealing can never kill it.
        {
            AudioClipId ambient = m_Audio->RegisterClip("assets/audio/ambient.wav");
            AudioPlayParams music;
            music.Volume = 0.8f;
            music.Loop = true;
            music.Spatial = false;
            music.Stream = true;
            music.Bus = AudioBus::Music;
            music.Priority = 100;
            m_Audio->Play(ambient, music);
        }

        // Physics publishes impacts; the Sandbox decides they thud.
        // Loudness scales with approach speed, pitch wobbles per hit so
        // repeated landings do not sound like a sample being retriggered
        // (the "machine gun" effect), and a per-cube cooldown stops a
        // settling cube from chattering. The callback runs mid-solve:
        // play sounds, never modify the scene (PhysicsSystem.h).
        m_Physics->SetContactCallback([this](const ContactEvent& event) {
            // Lesson 20: scripts hear about every contact too — but
            // queued, delivered outside the solver (ScriptSystem.h).
            // The cooldown below is AUDIO policy; it must not filter
            // what gameplay sees, so this line comes first.
            m_Scripts->NotifyContact(event);

            int cubeIndex = -1;
            for (int i = 0; i < 3; ++i)
                if (event.A == m_Cubes[i] || event.B == m_Cubes[i])
                    cubeIndex = i;
            if (cubeIndex >= 0 &&
                m_AudioTime - m_LastImpactTime[cubeIndex] < 0.07f)
                return; // same cube, too soon: one thud per landing
            if (cubeIndex >= 0)
                m_LastImpactTime[cubeIndex] = m_AudioTime;

            static constexpr float kPitchWobble[4] = { 0.94f, 1.0f, 1.06f, 0.98f };
            AudioPlayParams thud;
            thud.Volume = std::clamp(event.ImpactSpeed / 8.0f, 0.15f, 1.0f);
            thud.Pitch = kPitchWobble[(m_ImpactCount++) % 4];
            thud.Spatial = true;
            thud.Position = event.Point;
            // MinDistance 3 m, not 1: inverse-distance gain at the
            // camera's ~9.6 m from the gold cube would be 1/9.6 = 0.10
            // (buried under the music); 3/9.6 = 0.31 thuds properly.
            thud.MinDistance = 3.0f;
            thud.MaxDistance = 30.0f;
            thud.Bus = AudioBus::Sfx;
            thud.Priority = 10;
            m_Audio->Play(m_ImpactClip, thud);
        });

        // Lesson 14: the post chain owns the HDR target from here on.
        m_PostProcess->Init(1280, 720);

        // Lesson 17: editor mode — the composite renders into the display
        // texture instead of the screen, and the viewport panel shows it.
        // The window stops being "the game" and becomes the editor.
        m_PostProcess->SetEditorMode(true);

        AimCamera();
    }

    void OnUpdate(float deltaTime) override
    {
        using namespace Pink;

        if (Input::IsKeyPressed(KeyCode::Escape))
            RequestShutdown();

        // Lesson 17: input arbitration. ImGui's capture flags describe
        // LAST frame's UI (OnUpdate runs before OnImGuiRender) — one frame
        // of lag, imperceptible for a drag. While the mouse is over a panel
        // or the keyboard is in a text field, the Sandbox's own input stays
        // silent: without this, dragging a slider would also orbit the
        // camera, and typing "V" into an entity name would toggle shadows.
        // Escape above stays ungated — quitting always wins.
        bool uiWantsKeyboard = m_ImGuiLayer->WantsKeyboardCapture();
        bool uiWantsMouse = m_ImGuiLayer->WantsMouseCapture();

        // The was-pressed flags update from the RAW key state every frame,
        // gated or not: a key held across a focus change must not fire the
        // moment focus returns. The ACTIONS below read the saved values.
        bool vWasPressed = m_VWasPressed;
        bool tWasPressed = m_TWasPressed;
        bool bWasPressed = m_BWasPressed;
        bool lbWasPressed = m_LeftBracketWasPressed;
        bool rbWasPressed = m_RightBracketWasPressed;
        bool spaceWasPressed = m_SpaceWasPressed;
        bool rWasPressed = m_RWasPressed;
        bool mWasPressed = m_MWasPressed;
        bool aWasPressed = m_AWasPressed;
        bool pWasPressed = m_PWasPressed;
        m_VWasPressed = Input::IsKeyPressed(KeyCode::V);
        m_TWasPressed = Input::IsKeyPressed(KeyCode::T);
        m_BWasPressed = Input::IsKeyPressed(KeyCode::B);
        m_LeftBracketWasPressed = Input::IsKeyPressed(KeyCode::LeftBracket);
        m_RightBracketWasPressed = Input::IsKeyPressed(KeyCode::RightBracket);
        m_SpaceWasPressed = Input::IsKeyPressed(KeyCode::Space);
        m_RWasPressed = Input::IsKeyPressed(KeyCode::R);
        m_MWasPressed = Input::IsKeyPressed(KeyCode::M);
        m_AWasPressed = Input::IsKeyPressed(KeyCode::A);
        m_PWasPressed = Input::IsKeyPressed(KeyCode::P);

        if (!uiWantsKeyboard)
        {
            // Lighting-model toggle (Lesson 12).
            if (Input::IsKeyPressed(KeyCode::D1)) m_ActiveShader = m_PhongShader;
            if (Input::IsKeyPressed(KeyCode::D2)) m_ActiveShader = m_PBRShader;

            // Lesson 13: shadow toggle, EDGE-triggered. Polling IsKeyPressed
            // every frame would flip V on/off 60x per second while held —
            // the was-pressed flag turns a hold into a single toggle.
            if (m_VWasPressed && !vWasPressed)
                m_ShadowsEnabled = !m_ShadowsEnabled;

            // Lesson 14: post controls, same edge-trigger pattern.
            // T cycles the tone-map operator, B toggles bloom, [ ] step exposure.
            if (m_TWasPressed && !tWasPressed)
            {
                int next = ((int)m_PostProcess->GetToneMapping() + 1) % 3;
                m_PostProcess->SetToneMapping(static_cast<Pink::ToneMappingOp>(next));
                PM_INFO("Tone mapping: {}", next == 0 ? "Reinhard" : (next == 1 ? "Exponential" : "ACES"));
            }

            if (m_BWasPressed && !bWasPressed)
                m_PostProcess->SetBloomEnabled(!m_PostProcess->IsBloomEnabled());

            if (m_LeftBracketWasPressed && !lbWasPressed)
                m_PostProcess->SetExposure(m_PostProcess->GetExposure() - 0.25f);

            if (m_RightBracketWasPressed && !rbWasPressed)
                m_PostProcess->SetExposure(m_PostProcess->GetExposure() + 0.25f);

            // Lesson 18: physics toys, edge-triggered like the rest.
            // Space pops the gold cube: an impulse of 5 kg·m/s on a 1 kg
            // body is Δv = 5 m/s upward — about a 1.3 m hop (v²/2g).
            // R resets the drop: positions back to spawn, velocities to
            // zero, rotation to identity (the tumble is cleared too).
            if (m_SpaceWasPressed && !spaceWasPressed && m_GoldCube.IsValid())
            {
                m_Physics->ApplyImpulse(m_GoldCube, Vec3{ 0.0f, 5.0f, 0.0f });
                // Lesson 19: a UI click — non-spatial, Ui bus. UI sounds
                // must never pan or attenuate with the camera.
                AudioPlayParams click;
                click.Volume = 0.6f;
                click.Spatial = false;
                click.Bus = AudioBus::Ui;
                m_Audio->Play(m_ClickClip, click);
            }

            // Lesson 19: M mutes (edge-triggered, like every toggle).
            if (m_MWasPressed && !mWasPressed)
            {
                m_Audio->SetMuted(!m_Audio->IsMuted());
                PM_INFO("Audio {}", m_Audio->IsMuted() ? "muted" : "unmuted");
            }

            // Lesson 21: A pauses/resumes the arm (edge-triggered).
            if (m_AWasPressed && !aWasPressed && m_AnimatedArm.IsValid())
            {
                auto& animator = m_Scene.GetRegistry()
                    .GetComponent<AnimatorComponent>(m_AnimatedArm);
                animator.Playing = !animator.Playing;
                PM_INFO("Animation {}", animator.Playing ? "playing" : "paused");
            }

            // Lesson 22: P = burst. Writing PendingBurst is the whole
            // API — the system consumes it on its next update. Note the
            // one-frame delay (subsystems update before the client):
            // input -> component -> system, never input -> system.
            if (m_PWasPressed && !pWasPressed && m_SparkFountain.IsValid())
            {
                auto& emitter = m_Scene.GetRegistry()
                    .GetComponent<ParticleEmitterComponent>(m_SparkFountain);
                emitter.PendingBurst += 160;
                PM_INFO("Sandbox: particle burst queued (160)");
            }

            if (m_RWasPressed && !rWasPressed)
            {
                for (int i = 0; i < 3; ++i)
                {
                    auto& registry = m_Scene.GetRegistry();
                    auto& transform = registry.GetComponent<TransformComponent>(m_Cubes[i]);
                    transform.Local.Position = m_CubeSpawns[i];
                    transform.Local.Rotation = Quat::Identity();
                    registry.GetComponent<RigidbodyComponent>(m_Cubes[i]).Velocity = Vec3{ 0.0f, 0.0f, 0.0f };
                    registry.GetComponent<RigidbodyComponent>(m_Cubes[i]).AngularVelocity = Vec3{ 0.0f, 0.0f, 0.0f };
                }
                PM_INFO("Sandbox: physics reset — cubes back at spawn");
            }
        }

        // Orbit controller (Lesson 11, unchanged) — gated on the mouse NOT
        // being captured by a panel (Lesson 17). Note the drag state also
        // resets when the button is released OR the UI grabs the mouse, so
        // a drag that starts on the viewport and ends on a panel doesn't
        // teleport the camera on the next click.
        auto [mx, my] = Input::GetMousePosition();
        if (Input::IsMouseButtonPressed(MouseButton::Left) && !uiWantsMouse)
        {
            if (m_Dragging)
            {
                m_Yaw   += (mx - m_LastMouseX) * 0.005f;
                m_Pitch -= (my - m_LastMouseY) * 0.005f;
            }
            m_LastMouseX = mx; m_LastMouseY = my;
            m_Dragging = true;
        }
        else
        {
            m_Dragging = false;
        }

        // TakeScrollOffset() is called EVERY frame even when gated: it
        // drains the scroll accumulator (Lesson 11). Only the APPLICATION
        // of the scroll is gated — otherwise scrolls over a panel would
        // pile up and zoom the camera when the mouse returns to the view.
        auto [scrollX, scrollY] = Input::TakeScrollOffset();
        (void)scrollX;
        if (!uiWantsMouse)
            m_Distance = std::clamp(m_Distance - scrollY * 0.5f, 1.5f, 20.0f);

        AimCamera();

        // Lesson 19: the listener IS the camera. Forward uses the same
        // yaw/pitch convention as AimCamera — if these two ever
        // disagree, sounds pan to the wrong side. m_AudioTime is the
        // impact-cooldown clock (advanced here, read in the callback).
        m_AudioTime += deltaTime;
        {
            Vec3 forward{
                std::cos(m_Yaw) * std::cos(m_Pitch),
                std::sin(m_Pitch),
                std::sin(m_Yaw) * std::cos(m_Pitch)
            };
            m_Audio->SetListener(m_Camera.GetPosition(), forward);
        }

        // Lesson 16: step the scene — the spin system rotates the cubes
        // and the group, then world matrices propagate down the hierarchy.
        // This replaces the old m_Time bookkeeping (the angle no longer
        // lives in the Sandbox at all).
        m_Scene.Update(deltaTime);

        // Hot reload: both lighting shaders (Lesson 8 pattern) + the two
        // post shaders, via the PostProcess subsystem (Lesson 14).
        m_ReloadTimer += deltaTime;
        if (m_ReloadTimer >= 0.5f)
        {
            m_ReloadTimer = 0.0f;
            ReloadIfChanged(m_PhongShader, m_PhongPath, m_PhongWriteTime);
            ReloadIfChanged(m_PBRShader, m_PBRPath, m_PBRWriteTime);
            m_PostProcess->CheckHotReload();
        }
    }

    void OnRender() override
    {
        using namespace Pink;

        // --- Pass 1: directional depth --------------------------------------
        // Render the scene from the sun's point of view, depth only.
        m_DirShadow.BeginDepthPass();
        m_DepthShader->Bind();
        m_DepthShader->SetMat4("u_LightSpaceMatrix", m_DirShadow.GetLightSpaceMatrix());
        m_Scene.Render(m_DepthShader, true);
        m_DirShadow.EndDepthPass();

        // --- Pass 2: point depth (6 cubemap faces) --------------------------
        // Same idea, six times: one render per face of the warm light's cube.
        // This is the forward-renderer cost law in action — 6 extra scene
        // renders for ONE shadow-casting point light.
        for (uint32_t face = 0; face < 6; ++face)
        {
            m_PointShadow.BeginDepthPass(face);
            m_DepthCubeShader->Bind();
            m_DepthCubeShader->SetMat4("u_LightSpaceMatrix", m_PointShadow.GetLightSpaceMatrix(face));
            m_DepthCubeShader->SetFloat3("u_LightPos", m_WarmLightPos);
            m_DepthCubeShader->SetFloat("u_FarPlane", m_PointShadow.GetFarPlane());
            m_Scene.Render(m_DepthCubeShader, true);
            m_PointShadow.EndDepthPass();
        }

        // --- Pass 3: lighting → HDR target (was: straight to the screen) ----
        // Lesson 14: the scene renders into the RGBA16F framebuffer. Nothing
        // in the lighting code changes — it just writes linear HDR now, and
        // the bright extract rides along via MRT.
        m_PostProcess->BeginScenePass();

        Ref<Shader> shader = m_ActiveShader;
        shader->Bind();
        m_Lights->UploadToShader(*shader);
        shader->SetFloat3("u_CamPos", m_Camera.GetPosition());
        shader->SetMat4("u_ViewProjection", m_Camera.GetViewProjectionMatrix());
        if (shader == m_PhongShader)
            shader->SetFloat("u_Shininess", 32.0f); // Phong-only uniform

        // Shadow maps on slots 2/3 (0 = mesh texture, 1 = material albedo map).
        // Phong ignores these uniforms (it has no shadow code) — the V toggle
        // is a PBR-path feature, which is honest: shadows are a PBR-era effect.
        if (shader == m_PBRShader)
        {
            shader->SetMat4("u_LightSpaceMatrix", m_DirShadow.GetLightSpaceMatrix());
            shader->SetInt("u_DirShadowMap", 2);
            shader->SetInt("u_PointShadowMap", 3);
            shader->SetFloat3("u_PointLightPos", m_WarmLightPos);
            shader->SetFloat("u_FarPlane", m_PointShadow.GetFarPlane());
            shader->SetInt("u_ShadowsEnabled", m_ShadowsEnabled ? 1 : 0);
            m_DirShadow.BindDepthTexture(2);
            m_PointShadow.BindDepthTexture(3);
        }

        // Lesson 16: one call draws the whole scene — floor, group, cubes.
        // The Scene sets u_Model / u_NormalMatrix / material per entity.
        m_Scene.Render(shader, false);

        // Lesson 22: particles LAST inside the HDR pass — transparent
        // things draw after opaque, and HDR values must reach the bloom
        // extract before tone mapping. Billboard basis from the same
        // yaw/pitch forward the audio listener uses (one convention):
        // right = forward x worldUp, up = right x forward.
        {
            Vec3 forward{
                std::cos(m_Yaw) * std::cos(m_Pitch),
                std::sin(m_Pitch),
                std::sin(m_Yaw) * std::cos(m_Pitch)
            };
            Vec3 right = Normalize(Cross(forward, Vec3{ 0.0f, 1.0f, 0.0f }));
            Vec3 up = Cross(right, forward);
            m_Particles->Render(m_Camera.GetViewProjectionMatrix(),
                                m_Camera.GetPosition(), right, up);
        }
        m_PostProcess->EndScenePass();

        // --- Pass 4: post — bloom + tone map + gamma, to the screen --------
        // Lesson 14: the ONLY place the display transform happens.
        m_PostProcess->Execute();
    }

    // Lesson 17: the UI pass — runs after OnRender, before SwapBuffers
    // (Application::Run). Begin/End bracket the widget code; everything
    // between them is immediate-mode: rebuilt from scratch every frame,
    // no retained widget objects anywhere.
    void OnImGuiRender() override
    {
        m_ImGuiLayer->Begin();

        DrawDockspace();
        DrawViewportPanel();
        DrawHierarchyPanel();
        DrawInspectorPanel();
        DrawPostPanel();
        DrawAudioPanel();
        DrawStatsPanel();

        m_ImGuiLayer->End();
    }

    // The dockspace host: a fullscreen, borderless, undockable window that
    // owns the docking layout. This is the official demo's pattern
    // (ImGui::ShowExampleAppDockSpace): the host window is invisible
    // chrome; the panels dock inside it. DockSpaceOverViewport() is the
    // one-line equivalent if you don't need the host window's flags.
    void DrawDockspace()
    {
        ImGuiWindowFlags windowFlags =
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoNavFocus;

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::SetNextWindowViewport(viewport->ID);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::Begin("Pink DockSpace", nullptr, windowFlags);
        ImGui::PopStyleVar(2);

        ImGuiID dockspaceID = ImGui::GetID("PinkDockSpace");
        ImGui::DockSpace(dockspaceID, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_None);

        ImGui::End();
    }

    // The game view, as a panel: the display texture (the tone-mapped LDR
    // image — Lesson 14's composite output) drawn with ImGui::Image.
    //
    // THE UV FLIP: OpenGL textures are bottom-up; ImGui's UVs assume
    // top-left origin. (0,1)-(1,0) flips the image vertically — without
    // it the scene renders upside down, the single most common first
    // ImGui::Image bug. If your viewport is ever upside down, check
    // these two vectors before anything else.
    void DrawViewportPanel()
    {
        ImGui::Begin("Viewport");

        uint64_t textureID = m_PostProcess->GetDisplayTextureID();
        ImVec2 avail = ImGui::GetContentRegionAvail();
        if (textureID != 0 && avail.x > 0.0f && avail.y > 0.0f)
        {
            ImGui::Image((ImTextureID)(intptr_t)textureID, avail,
                         ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f));
        }
        else
        {
            ImGui::Text("No display texture — editor mode is off.");
        }

        ImGui::End();
    }

    // The Lesson-16 entity tree, as a panel. Roots are the entities with
    // no parent; children recurse through TransformComponent::Children —
    // the same hierarchy Scene::Update walks. Clicking selects; the
    // Inspector edits the selection. m_SelectedEntity is a generational
    // handle: if the entity is destroyed, IsAlive() goes false and the
    // Inspector shows nothing — the generation doing visible work.
    void DrawHierarchyPanel()
    {
        ImGui::Begin("Scene Hierarchy");

        Pink::View<Pink::NameComponent, Pink::TransformComponent> all(m_Scene.GetRegistry());
        for (Pink::Entity entity : all)
        {
            const auto& transform = m_Scene.GetRegistry().GetComponent<Pink::TransformComponent>(entity);
            if (!transform.Parent.IsValid())
                DrawEntityNode(entity);
        }

        ImGui::End();
    }

    void DrawEntityNode(Pink::Entity entity)
    {
        using namespace Pink;
        auto& registry = m_Scene.GetRegistry();
        const std::string& name = registry.GetComponent<NameComponent>(entity).Name;
        const auto& transform = registry.GetComponent<TransformComponent>(entity);

        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow |
                                   ImGuiTreeNodeFlags_OpenOnDoubleClick;
        if (m_SelectedEntity == entity)
            flags |= ImGuiTreeNodeFlags_Selected;
        if (transform.Children.empty())
            flags |= ImGuiTreeNodeFlags_Leaf; // no arrow for childless nodes

        ImGui::PushID((int)entity.GetIndex());
        bool open = ImGui::TreeNodeEx(name.c_str(), flags);
        if (ImGui::IsItemClicked())
            m_SelectedEntity = entity;
        if (open)
        {
            for (Entity child : transform.Children)
                if (registry.IsAlive(child))
                    DrawEntityNode(child);
            ImGui::TreePop();
        }
        ImGui::PopID();
    }

    // The Inspector edits the SELECTED entity, live. Every widget writes
    // straight into the component: DragFloat3 on Local.Position takes
    // effect next frame because Scene::Update rebuilds world matrices
    // every frame (Lesson 16). Two ownership rules, both visible here:
    //   - Rotation is NOT editable: the Spin system owns Local.Rotation
    //     for spinners (it rewrites it every frame — your edit would last
    //     one frame). Spin SPEED is editable — the system reads it.
    //   - Material sliders write the component's Material BY VALUE; the
    //     Scene binds it per entity at render time, so the change is
    //     visible immediately. Drag Roughness on the gold cube: mirror
    //     to chalk, live, no recompile.
    void DrawInspectorPanel()
    {
        ImGui::Begin("Inspector");

        Pink::Entity selected = m_SelectedEntity;
        if (!selected.IsValid() || !m_Scene.GetRegistry().IsAlive(selected))
        {
            ImGui::Text("No entity selected.");
            ImGui::End();
            return;
        }

        auto& registry = m_Scene.GetRegistry();
        auto& name = registry.GetComponent<Pink::NameComponent>(selected);
        auto& transform = registry.GetComponent<Pink::TransformComponent>(selected);

        // InputText needs a plain char buffer — copy in, copy back on edit.
        // (The keyboard gate in OnUpdate is what stops "V" typed here from
        // toggling shadows.)
        char nameBuffer[128];
        std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", name.Name.c_str());
        if (ImGui::InputText("Name", nameBuffer, sizeof(nameBuffer)))
            name.Name = nameBuffer;

        ImGui::Separator();
        ImGui::DragFloat3("Position", &transform.Local.Position.x, 0.05f);
        ImGui::DragFloat3("Scale", &transform.Local.Scale.x, 0.05f, 0.01f, 10.0f);
        // No rotation widget: Spin owns it (see the header comment above).

        if (registry.HasComponent<Pink::SpinComponent>(selected))
        {
            auto& spin = registry.GetComponent<Pink::SpinComponent>(selected);
            ImGui::DragFloat("Spin speed (rad/s)", &spin.Speed, 0.01f, -5.0f, 5.0f);
        }

        // Lesson 18: the physics readout — this is the Lesson-17 build
        // task delivered. Velocity is READ-ONLY text, not a DragFloat3:
        // the solver owns Velocity (it rewrites it every fixed step),
        // so an editable widget would fight the simulation for one
        // frame and lose. Restitution/friction ARE editable — they are
        // parameters the solver reads, not state it writes. The pause
        // checkbox lives here because it only makes sense with a body
        // selected; it pauses the whole simulation, not one cube.
        if (registry.HasComponent<Pink::RigidbodyComponent>(selected))
        {
            auto& body = registry.GetComponent<Pink::RigidbodyComponent>(selected);
            ImGui::Separator();
            ImGui::Text("Rigidbody");
            ImGui::Text("Velocity: (%.2f, %.2f, %.2f) m/s",
                        body.Velocity.x, body.Velocity.y, body.Velocity.z);
            ImGui::Text("Mass: %.2f kg", body.Mass);
            ImGui::SliderFloat("Restitution", &body.Restitution, 0.0f, 1.0f);
            ImGui::SliderFloat("Friction", &body.Friction, 0.0f, 1.0f);
            bool paused = m_Physics->IsPaused();
            if (ImGui::Checkbox("Pause physics", &paused))
                m_Physics->SetPaused(paused);
        }

        // Lesson 19: the emitter's authored data. Volume/pitch are
        // re-read by the AudioSystem every frame, so these sliders are
        // live on the playing hum. Clip/loop/spatial are Play-time
        // decisions and stay read-only text here.
        if (registry.HasComponent<Pink::AudioSourceComponent>(selected))
        {
            auto& source = registry.GetComponent<Pink::AudioSourceComponent>(selected);
            ImGui::Separator();
            ImGui::Text("Audio Source");
            ImGui::Text("Clip: %s", source.Clip.c_str());
            ImGui::SliderFloat("Volume", &source.Volume, 0.0f, 1.5f);
            ImGui::SliderFloat("Pitch", &source.Pitch, 0.25f, 2.0f);
        }

        // Lesson 20: the script attachment. Path is read-only text
        // (editing it here would need a file picker to be honest);
        // Enabled is live — unchecking destroys the Lua instance on
        // the next sync pass, checking recreates it fresh.
        if (registry.HasComponent<Pink::ScriptComponent>(selected))
        {
            auto& script = registry.GetComponent<Pink::ScriptComponent>(selected);
            ImGui::Separator();
            ImGui::Text("Script");
            ImGui::Text("File: %s", script.Path.c_str());
            ImGui::Checkbox("Enabled", &script.Enabled);
            ImGui::TextDisabled("Edit the .lua file — it hot-reloads.");
        }

        // Lesson 21: playback controls. Scrubbing Time while paused is
        // the fastest way to SEE keyframe interpolation: drag slowly and
        // watch the elbow ease through slerp, not snap between keys.
        // The AnimationSystem re-samples every frame even when paused,
        // precisely so this slider is live.
        if (registry.HasComponent<Pink::AnimatorComponent>(selected))
        {
            auto& animator = registry.GetComponent<Pink::AnimatorComponent>(selected);
            ImGui::Separator();
            ImGui::Text("Animator");
            if (animator.Clip)
            {
                ImGui::Text("Clip: %s (%.1fs)", animator.Clip->GetName().c_str(),
                            animator.Clip->GetDuration());
                ImGui::SliderFloat("Time", &animator.Time, 0.0f,
                                   animator.Clip->GetDuration());
            }
            ImGui::Checkbox("Playing (A)", &animator.Playing);
            ImGui::Checkbox("Loop", &animator.Loop);
            ImGui::SliderFloat("Speed", &animator.Speed, -2.0f, 2.0f);
            ImGui::Text("Joints: %zu", animator.SkinningMatrices.size());
        }

        // Lesson 22: emitter tuning, live. Rate/lifetime/size write the
        // spec the system reads every frame; alive/dropped are the
        // system's outputs — dropped > 0 means the pool budget is the
        // bottleneck, not the GPU. Burst is the same PendingBurst field
        // the P key writes.
        if (registry.HasComponent<Pink::ParticleEmitterComponent>(selected))
        {
            auto& emitter = registry.GetComponent<Pink::ParticleEmitterComponent>(selected);
            ImGui::Separator();
            ImGui::Text("Particle Emitter (%s)",
                        emitter.Spec.Blend == Pink::BlendMode::Additive
                            ? "additive" : "alpha, sorted");
            ImGui::Checkbox("Emitting", &emitter.Emitting);
            ImGui::SliderFloat("Emission rate (/s)", &emitter.Spec.EmissionRate, 0.0f, 600.0f);
            ImGui::SliderFloat("Lifetime max (s)", &emitter.Spec.LifetimeMax, 0.2f, 6.0f);
            ImGui::SliderFloat("Start size (m)", &emitter.Spec.StartSize, 0.01f, 1.0f);
            ImGui::SliderFloat("Spread (deg)", &emitter.Spec.SpreadDegrees, 0.0f, 90.0f);
            if (ImGui::Button("Burst 160 (P)"))
                emitter.PendingBurst += 160;
            ImGui::Text("Alive: %u / %u   Dropped: %u",
                        emitter.AliveCount, emitter.Spec.MaxParticles,
                        emitter.DroppedCount);
        }

        if (registry.HasComponent<Pink::MeshRendererComponent>(selected) ||
            registry.HasComponent<Pink::SkinnedMeshRendererComponent>(selected))
        {
            auto& surface = registry.HasComponent<Pink::MeshRendererComponent>(selected)
                ? registry.GetComponent<Pink::MeshRendererComponent>(selected).Surface
                : registry.GetComponent<Pink::SkinnedMeshRendererComponent>(selected).Surface;
            ImGui::Separator();
            ImGui::Text("Material");
            ImGui::ColorEdit3("Albedo", &surface.Albedo.x);
            ImGui::SliderFloat("Metallic", &surface.Metallic, 0.0f, 1.0f);
            ImGui::SliderFloat("Roughness", &surface.Roughness, 0.05f, 1.0f);
        }

        ImGui::End();
    }

    // The post controls, as sliders — the same knobs the keyboard
    // shortcuts drive (1/2/V/B/T/[ ]), but visible and precise. This is
    // the "why an editor beats keys" panel: exposure in EV stops with a
    // drag, tone-map operator as a combo box, bloom strength as a slider.
    void DrawPostPanel()
    {
        ImGui::Begin("Post-Process");

        float exposure = m_PostProcess->GetExposure();
        if (ImGui::SliderFloat("Exposure (EV)", &exposure, -4.0f, 4.0f))
            m_PostProcess->SetExposure(exposure);

        int toneMap = (int)m_PostProcess->GetToneMapping();
        const char* operators[] = { "Reinhard", "Exponential", "ACES" };
        if (ImGui::Combo("Tone mapping", &toneMap, operators, 3))
            m_PostProcess->SetToneMapping(static_cast<Pink::ToneMappingOp>(toneMap));

        bool bloom = m_PostProcess->IsBloomEnabled();
        if (ImGui::Checkbox("Bloom", &bloom))
            m_PostProcess->SetBloomEnabled(bloom);
        float bloomStrength = m_PostProcess->GetBloomStrength();
        if (ImGui::SliderFloat("Bloom strength", &bloomStrength, 0.0f, 2.0f))
            m_PostProcess->SetBloomStrength(bloomStrength);

        bool shadows = m_ShadowsEnabled;
        if (ImGui::Checkbox("Shadows", &shadows))
            m_ShadowsEnabled = shadows;

        int model = (m_ActiveShader == m_PBRShader) ? 1 : 0;
        if (ImGui::RadioButton("Blinn-Phong", &model, 0) ||
            ImGui::RadioButton("PBR (Cook-Torrance)", &model, 1))
            m_ActiveShader = (model == 1) ? m_PBRShader : m_PhongShader;

        ImGui::End();
    }

    // Lesson 19: the mixer, as sliders — the same buses the options
    // screen of a shipped game exposes. Drag Music to zero and the pad
    // dies but the thuds remain: buses are gain stages, not volumes
    // baked into each sound.
    void DrawAudioPanel()
    {
        ImGui::Begin("Audio");

        if (!m_Audio->IsReady())
            ImGui::Text("Audio device unavailable — running silent.");

        float master = m_Audio->GetMasterVolume();
        if (ImGui::SliderFloat("Master", &master, 0.0f, 1.5f))
            m_Audio->SetMasterVolume(master);

        struct BusSlider { const char* Label; Pink::AudioBus Bus; };
        const BusSlider sliders[] = {
            { "Music", Pink::AudioBus::Music },
            { "SFX",   Pink::AudioBus::Sfx },
            { "UI",    Pink::AudioBus::Ui },
        };
        for (const auto& slider : sliders)
        {
            float volume = m_Audio->GetBusVolume(slider.Bus);
            if (ImGui::SliderFloat(slider.Label, &volume, 0.0f, 1.5f))
                m_Audio->SetBusVolume(slider.Bus, volume);
        }

        bool muted = m_Audio->IsMuted();
        if (ImGui::Checkbox("Mute (M)", &muted))
            m_Audio->SetMuted(muted);

        ImGui::Text("Active voices: %zu / %zu",
                    m_Audio->GetActiveVoiceCount(), Pink::AudioSystem::kMaxVoices);

        ImGui::End();
    }

    // Frame stats. FPS is computed here from ImGui's own delta time —
    // there is no Application::GetFPS() accessor in the tree (Lesson 2
    // logged FPS but never exposed it; this panel is the first consumer
    // that needs it, so it smooths io.DeltaTime itself).
    void DrawStatsPanel()
    {
        ImGui::Begin("Stats");

        ImGuiIO& io = ImGui::GetIO();
        static float fps = 60.0f;
        if (io.DeltaTime > 0.0f)
            fps = std::lerp(fps, 1.0f / io.DeltaTime, 0.05f);
        ImGui::Text("FPS: %.1f (%.2f ms)", fps, 1000.0f / fps);
        ImGui::Text("Entities: %u", m_Scene.GetRegistry().GetEntityCount());
        ImGui::Text("Script instances: %zu", m_Scripts->GetInstanceCount());
        ImGui::Text("Particles alive: %u", m_Particles->GetTotalAliveCount());
        const Pink::Vec3& camPos = m_Camera.GetPosition();
        ImGui::Text("Camera: (%.2f, %.2f, %.2f)", camPos.x, camPos.y, camPos.z);

        static bool showDemo = false;
        ImGui::Checkbox("Show ImGui demo window", &showDemo);
        if (showDemo)
            ImGui::ShowDemoWindow(&showDemo);

        ImGui::End();
    }

    void OnWindowResize(uint32_t width, uint32_t height) override
    {
        m_Camera.SetAspectRatio(static_cast<float>(width) / static_cast<float>(height));
        m_DirShadow.SetViewportSize(width, height);
        m_PointShadow.SetViewportSize(width, height);
        m_PostProcess->OnResize(width, height);
    }

private:
    void AimCamera()
    {
        using namespace Pink;
        Vec3 forward{
            std::cos(m_Yaw) * std::cos(m_Pitch),
            std::sin(m_Pitch),
            std::sin(m_Yaw) * std::cos(m_Pitch)
        };
        m_Camera.SetPosition(m_Target - forward * m_Distance);
        m_Camera.SetYawPitch(m_Yaw, m_Pitch);
    }

    static void ReloadIfChanged(Pink::Ref<Pink::Shader>& shader,
                                const std::string& path,
                                std::filesystem::file_time_type& writeTime)
    {
        auto t = std::filesystem::last_write_time(path);
        if (t != writeTime)
        {
            writeTime = t;
            shader->Reload(); // broken edit? the old program survives (Lesson 8 invariant)
        }
    }

private:
    Pink::Ref<Pink::Shader> m_PhongShader;
    Pink::Ref<Pink::Shader> m_PBRShader;
    Pink::Ref<Pink::Shader> m_ActiveShader;
    Pink::Ref<Pink::Shader> m_DepthShader;
    Pink::Ref<Pink::Shader> m_DepthCubeShader;
    Pink::Ref<Pink::Mesh> m_CubeMesh;  // Lesson 15: loaded from cube.obj
    Pink::Ref<Pink::Mesh> m_FloorMesh; // Lesson 16: loaded from floor.obj

    // Lesson 16: the world. The Scene owns every entity; the Sandbox keeps
    // only the gold cube's handle (the async texture callback needs it).
    Pink::Scene m_Scene;
    Pink::Entity m_GoldCube; // null until OnStart builds the scene

    Pink::LightManager* m_Lights = nullptr; // owned by the Application (subsystem)
    Pink::PostProcess* m_PostProcess = nullptr; // Lesson 14 (subsystem)
    Pink::AssetManager* m_Assets = nullptr; // Lesson 15 (subsystem)
    Pink::ImGuiLayer* m_ImGuiLayer = nullptr; // Lesson 17 (subsystem)
    Pink::PhysicsSystem* m_Physics = nullptr; // Lesson 18 (subsystem)
    Pink::AudioSystem* m_Audio = nullptr;     // Lesson 19 (subsystem)
    Pink::ScriptSystem* m_Scripts = nullptr;  // Lesson 20 (subsystem)
    Pink::AnimationSystem* m_Animation = nullptr; // Lesson 21 (subsystem)
    Pink::Entity m_AnimatedArm;               // Lesson 21: A-key target
    Pink::ParticleSystem* m_Particles = nullptr;  // Lesson 22 (subsystem)
    Pink::Entity m_SparkFountain;             // Lesson 22: P-key target
    Pink::AudioClipId m_ImpactClip = Pink::kInvalidAudioClip;
    Pink::AudioClipId m_ClickClip = Pink::kInvalidAudioClip;
    float m_AudioTime = 0.0f;                 // impact-cooldown clock
    float m_LastImpactTime[3] = { -1.0f, -1.0f, -1.0f };
    uint32_t m_ImpactCount = 0;               // pitch-wobble cycle

    // Lesson 18: the cubes, kept for the R reset and the Space impulse.
    // Spawn positions are stored so R can put them back exactly.
    Pink::Entity m_Cubes[3];
    Pink::Vec3 m_CubeSpawns[3];

    // Lesson 17: the Inspector's selection. A generational handle, so a
    // destroyed entity invalidates the selection instead of dangling.
    Pink::Entity m_SelectedEntity; // null = nothing selected

    // Lesson 13: the shadow maps.
    Pink::DirectionalShadowMap m_DirShadow; // Init() in OnStart (GPU resource)
    Pink::PointShadowMap m_PointShadow;     // Init() in OnStart (GPU resource)
    Pink::Vec3 m_WarmLightPos{ 0.0f, 0.0f, 0.0f };
    bool m_ShadowsEnabled = true;
    bool m_VWasPressed = false;
    // Lesson 14: edge-trigger flags for the post controls.
    bool m_TWasPressed = false, m_BWasPressed = false;
    bool m_LeftBracketWasPressed = false, m_RightBracketWasPressed = false;
    // Lesson 18: edge-trigger flags for the physics toys.
    bool m_SpaceWasPressed = false, m_RWasPressed = false;
    bool m_MWasPressed = false; // Lesson 19: mute toggle
    bool m_AWasPressed = false; // Lesson 21: animation play/pause
    bool m_PWasPressed = false; // Lesson 22: particle burst

    Pink::PerspectiveCamera m_Camera{ 45.0f, 1280.0f / 720.0f, 0.1f, 100.0f };
    Pink::Vec3 m_Target{ 0.0f, 0.0f, 0.0f };
    float m_Yaw = Pink::Radians(45.0f);
    float m_Pitch = Pink::Radians(-20.0f);
    float m_Distance = 8.0f; // widened: the floor is 20 units across

    bool m_Dragging = false;
    float m_LastMouseX = 0.0f, m_LastMouseY = 0.0f;

    // Hot-reload bookkeeping (Lesson 8), one set per lighting shader.
    std::string m_PhongPath, m_PBRPath;
    std::filesystem::file_time_type m_PhongWriteTime, m_PBRWriteTime;
    float m_ReloadTimer = 0.0f;
};

Pink::Application* Pink::CreateApplication()
{
    PM_INFO("Renderer backend id: {} (1 = OpenGL)", (int)Pink::Renderer::GetAPI());
    return new SandboxApp();
}
