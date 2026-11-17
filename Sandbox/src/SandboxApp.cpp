// SandboxApp.cpp — the demo client (Lessons 2–16).
// The engine owns main() (see Core/EntryPoint.h); this file only describes
// the application: its window spec, its subsystems, and its per-frame hooks.
//
// Current state (Lesson 16): three lit cubes on a floor, with shadows,
// rendered in HDR and post-processed — bloom, exposure, tone mapping
// (Reinhard / Exponential / ACES), gamma. Key 1 = Blinn-Phong, key 2 = PBR.
// Key V toggles shadows, B toggles bloom, T cycles the tone-map operator,
// [ and ] step exposure ∓0.25 EV.
//
// Lesson 16: the floor and the three cubes are no longer hand-rolled draw
// calls — they are ENTITIES in a Scene (name + transform + mesh renderer),
// parented under a slowly rotating "CubeGroup". The three render passes
// just ask the Scene to draw itself. Edit cube.obj or floor.obj while the
// app runs: the watcher hot-reloads the mesh.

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
#include "Pink/Scene/Scene.h"
#include "Pink/Scene/Components.h"
#include "Pink/Memory/MemoryService.h"

#include <algorithm> // std::clamp
#include <cmath>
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

        // --- Lesson 16: the scene -------------------------------------------
        // The floor and the three cubes become ENTITIES. The group entity
        // has no mesh — it is pure structure: it exists only to parent the
        // cubes, and its slow spin carries them around the origin. That is
        // the hierarchy doing visible work: one rotation, three cubes move.
        Entity cubeGroup = m_Scene.CreateEntity("CubeGroup");
        m_Scene.GetRegistry().AddComponent<SpinComponent>(
            cubeGroup, SpinComponent{ Vec3{ 0.0f, 1.0f, 0.0f }, 0.15f });

        Entity floor = m_Scene.CreateEntity("Floor");
        m_Scene.GetRegistry().AddComponent<MeshRendererComponent>(
            floor, MeshRendererComponent{ m_FloorMesh, matteGray });

        const Material cubeMaterials[3] = { redPlastic, brushedSteel, gold };
        const char* cubeNames[3] = { "Red Cube", "Steel Cube", "Gold Cube" };
        const float xs[3] = { -2.2f, 0.0f, 2.2f };
        for (int i = 0; i < 3; ++i)
        {
            Entity cube = m_Scene.CreateEntity(cubeNames[i]);
            auto& transform = m_Scene.GetRegistry().GetComponent<TransformComponent>(cube);
            transform.Local.Position = Vec3{ xs[i], 0.0f, 0.0f };
            m_Scene.GetRegistry().AddComponent<MeshRendererComponent>(
                cube, MeshRendererComponent{ m_CubeMesh, cubeMaterials[i] });
            // Each cube also spins on its own axis (local rotation) while
            // the group carries it around — two systems, one hierarchy.
            m_Scene.GetRegistry().AddComponent<SpinComponent>(
                cube, SpinComponent{ Vec3{ 0.0f, 1.0f, 0.0f }, 0.5f });
            m_Scene.SetParent(cube, cubeGroup);
            if (i == 2)
                m_GoldCube = cube; // the async texture callback needs this
        }

        // Lesson 14: the post chain owns the HDR target from here on.
        m_PostProcess->Init(1280, 720);

        AimCamera();
    }

    void OnUpdate(float deltaTime) override
    {
        using namespace Pink;

        if (Input::IsKeyPressed(KeyCode::Escape))
            RequestShutdown();

        // Lighting-model toggle (Lesson 12).
        if (Input::IsKeyPressed(KeyCode::D1)) m_ActiveShader = m_PhongShader;
        if (Input::IsKeyPressed(KeyCode::D2)) m_ActiveShader = m_PBRShader;

        // Lesson 13: shadow toggle, EDGE-triggered. Polling IsKeyPressed every
        // frame would flip V on/off 60x per second while held — the
        // was-pressed flag turns a hold into a single toggle.
        bool vPressed = Input::IsKeyPressed(KeyCode::V);
        if (vPressed && !m_VWasPressed)
            m_ShadowsEnabled = !m_ShadowsEnabled;
        m_VWasPressed = vPressed;

        // Lesson 14: post controls, same edge-trigger pattern.
        // T cycles the tone-map operator, B toggles bloom, [ ] step exposure.
        bool tPressed = Input::IsKeyPressed(KeyCode::T);
        if (tPressed && !m_TWasPressed)
        {
            int next = ((int)m_PostProcess->GetToneMapping() + 1) % 3;
            m_PostProcess->SetToneMapping(static_cast<Pink::ToneMappingOp>(next));
            PM_INFO("Tone mapping: {}", next == 0 ? "Reinhard" : (next == 1 ? "Exponential" : "ACES"));
        }
        m_TWasPressed = tPressed;

        bool bPressed = Input::IsKeyPressed(KeyCode::B);
        if (bPressed && !m_BWasPressed)
            m_PostProcess->SetBloomEnabled(!m_PostProcess->IsBloomEnabled());
        m_BWasPressed = bPressed;

        bool lbPressed = Input::IsKeyPressed(KeyCode::LeftBracket);
        if (lbPressed && !m_LeftBracketWasPressed)
            m_PostProcess->SetExposure(m_PostProcess->GetExposure() - 0.25f);
        m_LeftBracketWasPressed = lbPressed;

        bool rbPressed = Input::IsKeyPressed(KeyCode::RightBracket);
        if (rbPressed && !m_RightBracketWasPressed)
            m_PostProcess->SetExposure(m_PostProcess->GetExposure() + 0.25f);
        m_RightBracketWasPressed = rbPressed;

        // Orbit controller (Lesson 11, unchanged).
        auto [mx, my] = Input::GetMousePosition();
        if (Input::IsMouseButtonPressed(MouseButton::Left))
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

        auto [scrollX, scrollY] = Input::TakeScrollOffset();
        (void)scrollX;
        m_Distance = std::clamp(m_Distance - scrollY * 0.5f, 1.5f, 20.0f);

        AimCamera();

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
        m_PostProcess->EndScenePass();

        // --- Pass 4: post — bloom + tone map + gamma, to the screen --------
        // Lesson 14: the ONLY place the display transform happens.
        m_PostProcess->Execute();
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

    // Lesson 13: the shadow maps.
    Pink::DirectionalShadowMap m_DirShadow{ 2048 };
    Pink::PointShadowMap m_PointShadow{ 1024, 25.0f };
    Pink::Vec3 m_WarmLightPos{ 0.0f, 0.0f, 0.0f };
    bool m_ShadowsEnabled = true;
    bool m_VWasPressed = false;
    // Lesson 14: edge-trigger flags for the post controls.
    bool m_TWasPressed = false, m_BWasPressed = false;
    bool m_LeftBracketWasPressed = false, m_RightBracketWasPressed = false;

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
