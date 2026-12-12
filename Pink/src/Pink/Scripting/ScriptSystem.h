#pragma once

// ScriptSystem.h — embedded Lua 5.4 (Lesson 20).
//
// WHY SCRIPT AT ALL? Everything before this lesson is compiled C++:
// change the gold cube's hop height and you rebuild, relink, restart,
// and lose the scene state you were looking at. Gameplay is the part
// of a game that changes hourly, and it is mostly DECISIONS — when to
// hop, how hard, what sound — not heavy computation. A scripting VM
// moves those decisions into text files a designer (or you, at 1 a.m.)
// can edit while the game runs. The engine keeps the expensive,
// invariant-heavy work (rendering, physics, audio mixing); scripts
// orchestrate it through a narrow, checked API.
//
// WHY LUA? It was designed for exactly this: a small register VM in
// clean C, no global state (each lua_State is independent), a C API
// built around one explicit value stack, and tables as the single
// composite type. It is the scripting language of World of Warcraft,
// Roblox (a fork), Factorio's modding, and a long line of engines
// before them. The alternatives are real and we name them in the
// lesson: C# (Unity — needs a runtime + GC interop), GDScript
// (Godot — a whole language to maintain), Python (heavy, GIL), and
// "just recompile C++" (Hazel's answer — fine until a designer arrives).
//
// THE SEAM RULE, AGAIN: no lua.h above this header. The lua_State
// lives in the PIMPL in ScriptSystem.cpp, exactly like miniaudio in
// AudioSystem.cpp (Lesson 19) and glad in Renderer/OpenGL (Lesson 7).
// If we ever swap Lua for something else, this header does not change.
//
// ORDERING CONTRACT: priority 190 — after Physics (150) and Audio
// (175), before PostProcess (200), in init order, and crucially the subsystem OnUpdate pass runs
// BEFORE the client's OnUpdate (Application::Run), which is where the
// Sandbox calls Scene::Update. So a script that moves a transform in
// OnUpdate sees world matrices propagated the SAME frame. Contacts
// are the exception that proves the rule: physics fires its callback
// MID-SOLVE (Lesson 19), when mutating the scene is forbidden, so
// NotifyContact only QUEUES the event; scripts hear about it in the
// next OnUpdate pass, where ApplyImpulse is safe again.

#include "Pink/Core/Core.h"
#include "Pink/Core/SubSystem.h"
#include "Pink/Scene/Entity.h"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

struct lua_State; // Lua C API — full header only in ScriptSystem.cpp

namespace Pink {

class Scene;
class PhysicsSystem;
class AudioSystem;
struct ContactEvent; // Physics/PhysicsSystem.h — full type only in the .cpp

class PINK_API ScriptSystem : public SubSystem
{
public:
    ScriptSystem();
    ~ScriptSystem() override;

    ScriptSystem(const ScriptSystem&) = delete;
    ScriptSystem& operator=(const ScriptSystem&) = delete;

    int GetInitPriority() const override { return 190; }

    // Wiring, same shape as Physics/Audio (Lessons 18/19): the Sandbox
    // owns the Scene and the other subsystems; these pointers are
    // valid for the app's whole lifetime. Physics/Audio may be null —
    // the corresponding pink.* bindings then report an error to the
    // script instead of dereferencing nothing.
    void SetScene(Scene* scene) { m_Scene = scene; }
    void SetPhysics(PhysicsSystem* physics) { m_Physics = physics; }
    void SetAudio(AudioSystem* audio) { m_Audio = audio; }

    bool IsReady() const { return m_Ready; }
    size_t GetInstanceCount() const;
    double GetTime() const { return m_Time; } // seconds since OnInit

    // Queue a physics contact for script delivery. Safe to call from
    // the physics contact callback (mid-solve): this only appends to a
    // vector. Delivery happens in OnUpdate — see the header comment.
    void NotifyContact(const ContactEvent& event);

    // Run a chunk of Lua in the global environment (no entity). This
    // is the future developer console's entry point, and the fastest
    // way to prove the VM is alive from C++. Returns false and logs
    // the Lua error (with traceback) on failure; never throws.
    bool ExecuteString(const std::string& code, const std::string& chunkName = "console");

    void OnInit() override;
    void OnUpdate(float deltaTime) override;
    void OnShutdown() override;

private:
    // One live script instance. Defined here (no Lua types) so the
    // private helpers below can name it; the lua_State and the maps
    // that hold these live in the PIMPL in the .cpp.
    struct ScriptInstance
    {
        Entity Self;
        std::string Path;
        int EnvRef = -2; // LUA_NOREF: registry ref to the _ENV table
        std::filesystem::file_time_type WriteTime{};
        bool HasWriteTime = false;
        bool Failed = false; // runtime error: disabled until file changes
    };

    struct Impl; // lua_State + instances + contact queue (ScriptSystem.cpp)
    std::unique_ptr<Impl> m_Impl;
    double m_Time = 0.0;

    // Implementation helpers (ScriptSystem.cpp). Member functions, not
    // free functions, so they can reach m_Impl without friendship soup.
    bool CallInstanceFunction(ScriptInstance& instance, const char* name, int nargs,
                              const std::function<void(lua_State*)>& pushArgs);
    void DestroyInstance(ScriptInstance& instance, bool callOnDestroy);
    std::optional<ScriptInstance> LoadCandidate(Entity self, const std::string& path);
    void InstallInstance(Entity self, const std::string& path, bool keepOldOnFailure);

    Scene* m_Scene = nullptr;
    PhysicsSystem* m_Physics = nullptr;
    AudioSystem* m_Audio = nullptr;
    bool m_Ready = false;

    // The bindings are free functions in the .cpp; they reach the
    // system through the Lua registry and need these three pointers.
    friend struct ScriptBindingsAccess;
};

}
