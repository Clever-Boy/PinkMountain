// PinkHellApp.cpp — M1+M2: FPS shell + ASCII level (2026-12-21).
//
// Mouse-look/WASD/sprint player with AABB wall sliding in an arena built
// from PinkHell/assets/maps/arena.txt. Edit the map, restart, level changes.
// Markers: S spawn, E enemy placeholder, H health, A ammo, K key, X exit,
// P pillar, # wall. Combat/enemy AI/game loop arrive in later milestones.

#include "Pink/Core/EntryPoint.h"

#include "Pink/Asset/AssetManager.h"
#include "Pink/Core/VirtualFileSystem.h"
#include "Pink/Memory/MemoryService.h"
#include "Pink/Platform/Input.h"
#include "Pink/Platform/KeyCodes.h"
#include "Pink/Renderer/Camera.h"
#include "Pink/Renderer/Light.h"
#include "Pink/Renderer/LightManager.h"
#include "Pink/Renderer/Material.h"
#include "Pink/Renderer/Mesh.h"
#include "Pink/Renderer/Shader.h"
#include "Pink/Scene/Components.h"
#include "Pink/Scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct Aabb
{
    Pink::Vec3 Min;
    Pink::Vec3 Max;
};

bool Overlaps(const Aabb& a, const Aabb& b)
{
    return a.Min.x < b.Max.x && a.Max.x > b.Min.x &&
           a.Min.z < b.Max.z && a.Max.z > b.Min.z;
}

} // namespace

class PinkHellApp : public Pink::Application
{
public:
    PinkHellApp()
    {
        // Game assets first, engine demo assets second. VFS resolves in
        // reverse mount order and falls through on missing files, so
        // assets/maps/arena.txt comes from PinkHell while shaders/models
        // come from Sandbox until PinkHell grows its own.
        Pink::VirtualFileSystem::Mount("assets", "PinkHell/assets");
        Pink::VirtualFileSystem::Mount("assets", "Sandbox/assets");

        AddSubsystem<Pink::MemoryService>();
        m_Assets = &AddSubsystem<Pink::AssetManager>();
        m_Lights = &AddSubsystem<Pink::LightManager>();
    }

protected:
    Pink::WindowSpec GetWindowSpec() override
    {
        Pink::WindowSpec spec;
        spec.Title = "Pink Hell — M1+M2";
        spec.Width = 1280;
        spec.Height = 720;
        return spec;
    }

    void OnStart() override
    {
        using namespace Pink;

        m_CubeMesh = m_Assets->Load<Mesh>("assets/models/cube.obj");
        PM_CORE_ASSERT(m_CubeMesh, "PinkHell: cube.obj failed to load");
        m_Shader = Shader::Create("assets/shaders/Lit_Phong.glsl");

        DirectionalLight sun;
        sun.Direction = Normalize(Vec3{ -0.4f, -1.0f, -0.25f });
        sun.Color = Vec3{ 1.0f, 0.85f, 0.75f };
        sun.Intensity = 0.55f;
        m_Lights->SetSun(sun);

        BuildLevel();

        m_Camera.SetPosition(EyePosition());
        m_Camera.SetYawPitch(m_Yaw, m_Pitch);
        Input::SetMousePosition(640.0f, 360.0f);
        PM_INFO("Pink Hell M1+M2: W/S move, A/D turn, Q/E strafe, Shift sprint, mouse left/right turn, Esc release mouse, click resume");
    }

    void OnUpdate(float deltaTime) override
    {
        using namespace Pink;
        const float dt = std::min(deltaTime, 0.05f);

        if (Input::IsKeyPressed(KeyCode::Escape))
            m_MouseLook = false;
        if (!m_MouseLook && Input::IsMouseButtonPressed(MouseButton::Left))
        {
            m_MouseLook = true;
            Input::SetMousePosition(640.0f, 360.0f);
        }

        // Mouse turn by recentering: every frame, how far the cursor
        // moved from window center becomes yaw, then the cursor snaps
        // back to center. No capture mode involved — GLFW cursor
        // capture was not engaging on macOS, so the mouse did nothing.
        (void)Input::TakeMouseDelta(); // drain callback accumulator
        if (m_MouseLook)
        {
            const auto pos = Input::GetMousePosition();
            const float dx = pos.first - 640.0f;
            constexpr float sensitivity = 0.0022f;
            m_Yaw += dx * sensitivity;
            m_Pitch = 0.0f; // Doom-style: horizon locked, no pitch
            Input::SetMousePosition(640.0f, 360.0f);
        }
        // Keyboard turn: A/D rotate the view in place (Doom controls).
        constexpr float turnSpeed = 1.6f; // rad/s
        if (Input::IsKeyPressed(KeyCode::A) || Input::IsKeyPressed(KeyCode::Left))
            m_Yaw -= turnSpeed * dt;
        if (Input::IsKeyPressed(KeyCode::D) || Input::IsKeyPressed(KeyCode::Right))
            m_Yaw += turnSpeed * dt;
        Vec3 wish{ 0.0f, 0.0f, 0.0f };
        const Vec3 forward{ std::cos(m_Yaw), 0.0f, std::sin(m_Yaw) };
        const Vec3 right{ -std::sin(m_Yaw), 0.0f, std::cos(m_Yaw) };
        if (Input::IsKeyPressed(KeyCode::W)) wish += forward;
        if (Input::IsKeyPressed(KeyCode::S)) wish -= forward;
        if (Input::IsKeyPressed(KeyCode::E)) wish += right; // strafe
        if (Input::IsKeyPressed(KeyCode::Q)) wish -= right;

        const bool moving = LengthSq(wish) > 0.0f;
        if (moving)
        {
            const float speed = Input::IsKeyPressed(KeyCode::LeftShift) ? 4.5f : 2.6f;
            const Vec3 step = Normalize(wish) * (speed * dt);
            MoveAxis(step.x, 0.0f);
            MoveAxis(0.0f, step.z);
            m_BobTime += dt * (speed > 3.0f ? 9.0f : 6.5f);
        }

        m_Camera.SetPosition(EyePosition());
        m_Camera.SetYawPitch(m_Yaw, m_Pitch);
        m_Scene.Update(dt);
    }

    void OnRender() override
    {
        m_Shader->Bind();
        m_Lights->UploadToShader(*m_Shader);
        m_Shader->SetFloat3("u_CamPos", m_Camera.GetPosition());
        m_Shader->SetMat4("u_ViewProjection", m_Camera.GetViewProjectionMatrix());
        m_Shader->SetFloat("u_Shininess", 24.0f);
        m_Scene.Render(m_Shader, false);
    }

    void OnWindowResize(uint32_t width, uint32_t height) override
    {
        m_Camera.SetAspectRatio(static_cast<float>(width) / static_cast<float>(height));
    }

private:
    Pink::Vec3 EyePosition() const
    {
        const float bob = std::sin(m_BobTime) * 0.045f;
        return { m_Player.x, 1.62f + bob, m_Player.z };
    }

    void MoveAxis(float dx, float dz)
    {
        m_Player.x += dx;
        m_Player.z += dz;
        constexpr float radius = 0.35f;
        for (const Aabb& wall : m_Colliders)
        {
            const Aabb player{ { m_Player.x - radius, 0.0f, m_Player.z - radius },
                               { m_Player.x + radius, 2.0f, m_Player.z + radius } };
            if (!Overlaps(player, wall))
                continue;
            if (dx > 0.0f) m_Player.x = wall.Min.x - radius;
            if (dx < 0.0f) m_Player.x = wall.Max.x + radius;
            if (dz > 0.0f) m_Player.z = wall.Min.z - radius;
            if (dz < 0.0f) m_Player.z = wall.Max.z + radius;
        }
    }

    void AddBox(const std::string& name, Pink::Vec3 pos, Pink::Vec3 scale,
                Pink::Vec3 color, bool collider)
    {
        using namespace Pink;
        Entity e = m_Scene.CreateEntity(name);
        auto& transform = m_Scene.GetRegistry().GetComponent<TransformComponent>(e);
        transform.Local.Position = pos;
        transform.Local.Scale = scale;
        Material material{ color, 0.0f, 0.85f, 1.0f, nullptr };
        m_Scene.GetRegistry().AddComponent<MeshRendererComponent>(
            e, MeshRendererComponent{ m_CubeMesh, material });
        if (collider)
        {
            m_Colliders.push_back({
                { pos.x - scale.x * 0.5f, 0.0f, pos.z - scale.z * 0.5f },
                { pos.x + scale.x * 0.5f, scale.y, pos.z + scale.z * 0.5f } });
        }
    }

    void BuildLevel()
    {
        using namespace Pink;
        std::string text;
        PM_CORE_ASSERT(VirtualFileSystem::ReadFileText("assets/maps/arena.txt", text),
                       "PinkHell: assets/maps/arena.txt not found");

        std::vector<std::string> rows;
        std::istringstream input(text);
        for (std::string line; std::getline(input, line);)
            if (!line.empty())
                rows.push_back(line);
        PM_CORE_ASSERT(!rows.empty(), "PinkHell: arena map is empty");

        constexpr float cell = 2.0f;
        constexpr float wallHeight = 3.2f;
        const float width = static_cast<float>(rows[0].size()) * cell;
        const float depth = static_cast<float>(rows.size()) * cell;
        const float originX = -width * 0.5f;
        const float originZ = -depth * 0.5f;

        AddBox("Floor", { 0.0f, -0.1f, 0.0f }, { width, 0.2f, depth },
               { 0.23f, 0.20f, 0.22f }, false);
        AddBox("Ceiling", { 0.0f, wallHeight + 0.1f, 0.0f }, { width, 0.2f, depth },
               { 0.16f, 0.14f, 0.18f }, false);

        for (size_t row = 0; row < rows.size(); ++row)
        {
            for (size_t col = 0; col < rows[row].size(); ++col)
            {
                const char tile = rows[row][col];
                const float x = originX + (static_cast<float>(col) + 0.5f) * cell;
                const float z = originZ + (static_cast<float>(row) + 0.5f) * cell;
                switch (tile)
                {
                    case '#':
                        AddBox("Wall", { x, wallHeight * 0.5f, z },
                               { cell, wallHeight, cell },
                               { 0.45f, 0.18f, 0.22f }, true);
                        break;
                    case 'P':
                        AddBox("Pillar", { x, wallHeight * 0.5f, z },
                               { 1.0f, wallHeight, 1.0f },
                               { 0.55f, 0.35f, 0.30f }, true);
                        break;
                    case 'S':
                        m_Player = { x, 0.0f, z };
                        break;
                    case 'E':
                        AddBox("EnemyMarker", { x, 0.9f, z }, { 0.8f, 1.8f, 0.8f },
                               { 0.85f, 0.10f, 0.10f }, true);
                        break;
                    case 'H':
                        AddBox("HealthMarker", { x, 0.35f, z }, { 0.55f, 0.55f, 0.55f },
                               { 0.15f, 0.85f, 0.30f }, false);
                        break;
                    case 'A':
                        AddBox("AmmoMarker", { x, 0.35f, z }, { 0.55f, 0.55f, 0.55f },
                               { 0.95f, 0.65f, 0.15f }, false);
                        break;
                    case 'K':
                        AddBox("KeyMarker", { x, 0.8f, z }, { 0.35f, 0.8f, 0.35f },
                               { 1.0f, 0.85f, 0.20f }, false);
                        break;
                    case 'X':
                        AddBox("ExitMarker", { x, 1.1f, z }, { 1.4f, 2.2f, 0.25f },
                               { 0.20f, 0.75f, 0.95f }, true);
                        break;
                    default:
                        break;
                }
            }
        }

        const Vec3 lightPositions[] = {
            { -10.0f, 2.7f, -8.0f }, { 10.0f, 2.7f, -8.0f },
            { -10.0f, 2.7f, 8.0f },  { 10.0f, 2.7f, 8.0f },
            { 0.0f, 2.7f, 0.0f }
        };
        for (const Vec3& pos : lightPositions)
        {
            PointLight light;
            light.Position = pos;
            light.Color = Vec3{ 1.0f, 0.55f, 0.45f };
            light.Intensity = 14.0f;
            light.Range = 16.0f;
            m_Lights->AddPointLight(light);
        }

        PM_INFO("Pink Hell arena built: {}x{} cells, {} colliders",
                rows[0].size(), rows.size(), m_Colliders.size());
    }

    Pink::AssetManager* m_Assets = nullptr;
    Pink::LightManager* m_Lights = nullptr;
    Pink::Scene m_Scene;
    Pink::Ref<Pink::Mesh> m_CubeMesh;
    Pink::Ref<Pink::Shader> m_Shader;
    Pink::PerspectiveCamera m_Camera{ 75.0f, 1280.0f / 720.0f, 0.05f, 100.0f };
    std::vector<Aabb> m_Colliders;
    Pink::Vec3 m_Player{ 0.0f, 0.0f, 0.0f };
    bool m_MouseLook = true;
    float m_Yaw = -1.5707963f; // face -Z (north into the arena)
    float m_Pitch = 0.0f;
    float m_BobTime = 0.0f;
};

Pink::Application* Pink::CreateApplication()
{
    return new PinkHellApp();
}
