// ScriptSystem.cpp — the ONLY translation unit that includes Lua headers.
//
// Everything Lua-shaped lives here: the lua_State, the stack discipline,
// the bindings, the per-entity environments. Above this file the engine
// speaks Entity handles and std::string paths (ScriptSystem.h). This is
// the same seam as miniaudio (Lesson 19) and glad (Lesson 7), and for
// the same reason: third-party headers are a liability you quarantine.
//
// THE STACK IS THE API. Lua and C++ exchange every value through one
// explicit stack inside the lua_State:
//   C++ -> Lua : push function, push args, lua_pcall
//   Lua -> C++ : a binding reads args at indices 1..n, pushes results,
//                returns HOW MANY results it pushed
// Indices are 1-based from the bottom, negative from the top (-1 is
// the last pushed). Every helper below restores the stack to the height
// it found — an unbalanced stack is the scripting equivalent of a
// memory leak: nothing crashes today, everything corrupts next week.

#include "Pink/Scripting/ScriptSystem.h"

#include "Pink/Audio/AudioSystem.h"
#include "Pink/Core/Log.h"
#include "Pink/Core/VirtualFileSystem.h"
#include "Pink/Physics/PhysicsComponents.h"
#include "Pink/Physics/PhysicsSystem.h"
#include "Pink/Platform/Input.h"
#include "Pink/Platform/KeyCodes.h"
#include "Pink/Scene/Components.h"
#include "Pink/Scene/Registry.h"
#include "Pink/Scene/Scene.h"
#include "Pink/Scripting/ScriptComponents.h"

// lua.h / lauxlib.h / lualib.h wrap themselves in extern "C" when
// compiled as C++ — no wrapper needed (or wanted) here.
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <functional>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Pink {

// Access shim so the free-function bindings below can reach the
// ScriptSystem's wired pointers without making them public.
struct ScriptBindingsAccess
{
    static Scene* SceneOf(ScriptSystem& s) { return s.m_Scene; }
    static PhysicsSystem* PhysicsOf(ScriptSystem& s) { return s.m_Physics; }
    static AudioSystem* AudioOf(ScriptSystem& s) { return s.m_Audio; }
};

namespace {

// Per-callback instruction budget. A script stuck in `while true do end`
// must not freeze the game: the count hook (below) raises a Lua error
// when a single callback burns through this many VM instructions.
// 2M is generous — a normal OnUpdate is hundreds of instructions — and
// the hook only fires every 100k, so the overhead is noise. Real
// engines tune this per game; some ship without it and trust scripts.
constexpr int kInstructionBudget = 2'000'000;
constexpr int kHookInterval = 100'000;
constexpr const char* kRegistryKey = "Pink.ScriptSystem";


} // namespace

struct ScriptSystem::Impl
{
    lua_State* L = nullptr;
    std::unordered_map<uint32_t, ScriptInstance> Instances; // by Entity id
    std::vector<ContactEvent> PendingContacts;
    float ReloadTimer = 0.0f;
};

namespace {

ScriptSystem* SystemFromRegistry(lua_State* L)
{
    lua_getfield(L, LUA_REGISTRYINDEX, kRegistryKey);
    auto* system = static_cast<ScriptSystem*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return system;
}

// Message handler for lua_pcall: turns a bare error string into a
// traceback. Without this, "attempt to index a nil value" tells the
// designer nothing about WHERE. Runs while the failing stack is intact.
int MessageHandler(lua_State* L)
{
    const char* message = lua_tostring(L, 1);
    if (message)
        luaL_traceback(L, L, message, 1);
    else if (!lua_isnoneornil(L, 1))
        lua_pushliteral(L, "(error object is not a string)");
    return 1;
}

void InstructionHook(lua_State* L, lua_Debug* /*ar*/)
{
    ScriptSystem* system = SystemFromRegistry(L);
    if (!system)
        return;
    // The counter lives in the Lua registry: the hook is a C callback
    // with no user-data pointer, and the registry is Lua's own
    // "host-only storage" — scripts cannot see or reset it.
    lua_getfield(L, LUA_REGISTRYINDEX, "Pink.InstructionBudget");
    int remaining = static_cast<int>(lua_tointeger(L, -1)) - kHookInterval;
    lua_pop(L, 1);
    lua_pushinteger(L, remaining);
    lua_setfield(L, LUA_REGISTRYINDEX, "Pink.InstructionBudget");
    if (remaining <= 0)
        luaL_error(L, "script instruction budget exceeded (%d) — infinite loop?",
                   kInstructionBudget);
}

void ResetBudget(lua_State* L)
{
    lua_pushinteger(L, kInstructionBudget);
    lua_setfield(L, LUA_REGISTRYINDEX, "Pink.InstructionBudget");
}

} // namespace

// Call an optional global function in an instance's environment.
// Returns false on Lua error (already logged with traceback).
// Stack contract: height on exit == height on entry, always.
bool ScriptSystem::CallInstanceFunction(ScriptInstance& instance,
                                        const char* name, int nargs,
                                        const std::function<void(lua_State*)>& pushArgs)
{
    lua_State* L = m_Impl->L;
    if (!L || instance.EnvRef == LUA_NOREF)
        return true; // placeholder for a failed load: nothing to call

    const int top = lua_gettop(L);
    lua_pushcfunction(L, MessageHandler);
    const int handlerIndex = lua_gettop(L);

    lua_rawgeti(L, LUA_REGISTRYINDEX, instance.EnvRef); // env table
    lua_getfield(L, -1, name);                          // env[name]
    if (!lua_isfunction(L, -1))
    {
        lua_settop(L, top); // callback is optional — absence is fine
        return true;
    }
    lua_remove(L, -2); // drop env, keep function above the handler

    ResetBudget(L);
    pushArgs(L);
    const int status = lua_pcall(L, nargs, 0, handlerIndex);
    if (status != LUA_OK)
    {
        const char* message = lua_tostring(L, -1);
        PM_CORE_ERROR("Script '{}' ({}): {}", instance.Path, name,
                      message ? message : "(unknown Lua error)");
        lua_settop(L, top);
        return false;
    }
    lua_settop(L, top);
    return true;
}

void ScriptSystem::DestroyInstance(ScriptInstance& instance, bool callOnDestroy)
{
    lua_State* L = m_Impl->L;
    if (!L)
        return;
    if (callOnDestroy && !instance.Failed)
    {
        CallInstanceFunction(instance, "OnDestroy", 1, [&](lua_State* l) {
            lua_pushinteger(l, static_cast<lua_Integer>(instance.Self.GetId()));
        });
    }
    if (instance.EnvRef != LUA_NOREF)
    {
        luaL_unref(L, LUA_REGISTRYINDEX, instance.EnvRef);
        instance.EnvRef = LUA_NOREF;
    }
}

// Load a script file into a FRESH environment and run its top level.
// On success returns the instance (OnCreate NOT yet called); on failure
// returns nullopt and the caller's old instance — if any — is untouched.
// That is the hot-reload invariant, same as Lesson 15's mesh reload:
// a broken edit never takes down the running version.
std::optional<ScriptSystem::ScriptInstance> ScriptSystem::LoadCandidate(
    Entity self, const std::string& path)
{
    lua_State* L = m_Impl->L;

    std::string source;
    if (!VirtualFileSystem::ReadFileText(path, source))
    {
        PM_CORE_ERROR("Script: cannot read '{}' through the VFS", path);
        return std::nullopt;
    }

    // Per-instance environment: an empty table whose metatable falls
    // back to the globals for READS. Writes land in the instance table,
    // so two entities running the same file get separate globals —
    // `timer = 0` at file scope is per-cube state, not shared state.
    // (This is isolation, not a security sandbox: the curated library
    // set in OnInit is what keeps os.execute out of reach.)
    lua_newtable(L);                    // env
    lua_newtable(L);                    // metatable
    lua_pushglobaltable(L);
    lua_setfield(L, -2, "__index");     // metatable.__index = _G
    lua_setmetatable(L, -2);            // setmetatable(env, metatable)
    const int envRef = luaL_ref(L, LUA_REGISTRYINDEX); // pops env, keeps it alive

    // "t" = text chunks only. Precompiled bytecode is tied to one Lua
    // version and one word size, and loading it is a known sandbox
    // escape — scripts ship as source, always.
    const std::string chunkName = "@" + path; // '@' makes errors show file:line
    if (luaL_loadbufferx(L, source.data(), source.size(), chunkName.c_str(), "t") != LUA_OK)
    {
        PM_CORE_ERROR("Script '{}': {}", path, lua_tostring(L, -1));
        lua_pop(L, 1);
        luaL_unref(L, LUA_REGISTRYINDEX, envRef);
        return std::nullopt;
    }

    // Point the chunk's _ENV upvalue at our instance table. A chunk
    // that never touches a global may have no _ENV upvalue — then
    // there is nothing to isolate and nothing to do.
    for (int i = 1;; ++i)
    {
        const char* upvalueName = lua_getupvalue(L, -1, i);
        if (!upvalueName)
            break;
        if (std::strcmp(upvalueName, "_ENV") == 0)
        {
            // Stack here: [chunk, old _ENV]. Pop the old value FIRST,
            // then push ours: [chunk, new env], so the function sits
            // at -2 for lua_setupvalue. (Pushing before popping aims
            // setupvalue at the old env TABLE instead of the chunk —
            // it silently does nothing and every instance shares the
            // globals. Stack indices are the whole game; count them.)
            lua_pop(L, 1);
            lua_rawgeti(L, LUA_REGISTRYINDEX, envRef);
            lua_setupvalue(L, -2, i); // pops the env value
            break;
        }
        lua_pop(L, 1);
    }

    // Run the top level (defines OnCreate/OnUpdate/... and file-scope
    // state) under the message handler + instruction budget.
    const int top = lua_gettop(L);
    lua_pushcfunction(L, MessageHandler);
    lua_insert(L, -2); // handler below chunk
    ResetBudget(L);
    if (lua_pcall(L, 0, 0, top) != LUA_OK) // handler sits at index `top`
    {
        PM_CORE_ERROR("Script '{}': {}", path, lua_tostring(L, -1));
        lua_settop(L, top - 1);
        luaL_unref(L, LUA_REGISTRYINDEX, envRef);
        return std::nullopt;
    }
    lua_settop(L, top - 1);

    ScriptInstance instance;
    instance.Self = self;
    instance.Path = path;
    instance.EnvRef = envRef;
    if (auto writeTime = VirtualFileSystem::LastWriteTime(path))
    {
        instance.WriteTime = *writeTime;
        instance.HasWriteTime = true;
    }
    return instance;
}

// Load + OnCreate, then swap into the map. Editing a file keeps the old
// instance alive until the new one has proven it loads AND creates —
// only then is the old OnDestroy called. A failed FIRST load leaves a
// placeholder so the hot-reload poll retries when the file is fixed.
void ScriptSystem::InstallInstance(Entity self, const std::string& path,
                                   bool keepOldOnFailure)
{
    Impl* impl = m_Impl.get();
    auto candidate = LoadCandidate(self, path);

    if (candidate)
    {
        const bool created = CallInstanceFunction(
            *candidate, "OnCreate", 1, [&](lua_State* l) {
                lua_pushinteger(l, static_cast<lua_Integer>(self.GetId()));
            });
        if (!created)
        {
            DestroyInstance(*candidate, /*callOnDestroy=*/false);
            candidate.reset();
        }
    }

    auto existing = impl->Instances.find(self.GetId());
    if (!candidate)
    {
        if (keepOldOnFailure && existing != impl->Instances.end() &&
            existing->second.EnvRef != LUA_NOREF)
        {
            // Broken edit: old version keeps running. Remember the new
            // mtime so we do not retry (and re-log) every poll — the
            // next save changes mtime again and retries then.
            if (auto writeTime = VirtualFileSystem::LastWriteTime(path))
            {
                existing->second.WriteTime = *writeTime;
                existing->second.HasWriteTime = true;
            }
            PM_CORE_WARN("Script '{}': reload failed, previous version still running", path);
            return;
        }
        if (existing != impl->Instances.end())
            DestroyInstance(existing->second, /*callOnDestroy=*/true);
        ScriptInstance placeholder;
        placeholder.Self = self;
        placeholder.Path = path;
        placeholder.Failed = true;
        if (auto writeTime = VirtualFileSystem::LastWriteTime(path))
        {
            placeholder.WriteTime = *writeTime;
            placeholder.HasWriteTime = true;
        }
        impl->Instances[self.GetId()] = placeholder;
        return;
    }

    if (existing != impl->Instances.end())
        DestroyInstance(existing->second, /*callOnDestroy=*/true);
    impl->Instances[self.GetId()] = *candidate;
    PM_CORE_INFO("Script '{}' loaded for entity {}", path, self.GetId());
}

namespace {

// ------------------------------------------------------------ bindings --
// Every binding validates before it touches the engine. A script is
// untrusted INPUT even when a teammate wrote it: wrong types, stale
// handles, and nils must become Lua errors with readable messages,
// never C++ crashes. luaL_check* raises that error for us; because
// Lua is compiled as C++ (Pink/CMakeLists.txt), the error unwinds as
// a C++ exception through our frames and lua_pcall catches it —
// destructors run, nothing leaks. (Compiled as C, Lua longjmps and
// skips destructors: the classic embedding footgun.)

Entity CheckEntity(lua_State* L, int index)
{
    ScriptSystem* system = SystemFromRegistry(L);
    Scene* scene = system ? ScriptBindingsAccess::SceneOf(*system) : nullptr;
    const lua_Integer id = luaL_checkinteger(L, index);
    Entity entity{ static_cast<uint32_t>(id) };
    if (!scene || !scene->GetRegistry().IsAlive(entity))
        luaL_error(L, "pink: entity %I is not alive (stale handle?)", id);
    return entity; // unreachable when the error above fires
}

int LuaLog(lua_State* L)
{
    // luaL_tolstring stringifies numbers/booleans/tables like print does.
    const char* text = luaL_tolstring(L, 1, nullptr);
    PM_CORE_INFO("[lua] {}", text ? text : "nil");
    lua_pop(L, 1);
    return 0;
}

int LuaWarn(lua_State* L)
{
    const char* text = luaL_tolstring(L, 1, nullptr);
    PM_CORE_WARN("[lua] {}", text ? text : "nil");
    lua_pop(L, 1);
    return 0;
}

int LuaTime(lua_State* L)
{
    ScriptSystem* system = SystemFromRegistry(L);
    lua_pushnumber(L, system ? system->GetTime() : 0.0);
    return 1;
}

int LuaIsAlive(lua_State* L)
{
    ScriptSystem* system = SystemFromRegistry(L);
    Scene* scene = system ? ScriptBindingsAccess::SceneOf(*system) : nullptr;
    const lua_Integer id = luaL_checkinteger(L, 1);
    Entity entity{ static_cast<uint32_t>(id) };
    lua_pushboolean(L, scene && scene->GetRegistry().IsAlive(entity));
    return 1;
}

int LuaFindEntity(lua_State* L)
{
    ScriptSystem* system = SystemFromRegistry(L);
    Scene* scene = system ? ScriptBindingsAccess::SceneOf(*system) : nullptr;
    const char* name = luaL_checkstring(L, 1);
    if (scene)
    {
        // Linear scan over NameComponents. Fine at Sandbox scale; a
        // name->entity map is the obvious upgrade when scenes grow.
        View<NameComponent> view(scene->GetRegistry());
        for (Entity entity : view)
        {
            if (scene->GetRegistry().GetComponent<NameComponent>(entity).Name == name)
            {
                lua_pushinteger(L, static_cast<lua_Integer>(entity.GetId()));
                return 1;
            }
        }
    }
    lua_pushnil(L);
    return 1;
}

int LuaGetName(lua_State* L)
{
    Entity entity = CheckEntity(L, 1);
    ScriptSystem* system = SystemFromRegistry(L);
    auto& registry = ScriptBindingsAccess::SceneOf(*system)->GetRegistry();
    if (registry.HasComponent<NameComponent>(entity))
        lua_pushstring(L, registry.GetComponent<NameComponent>(entity).Name.c_str());
    else
        lua_pushstring(L, "");
    return 1;
}

int LuaGetPosition(lua_State* L)
{
    Entity entity = CheckEntity(L, 1);
    ScriptSystem* system = SystemFromRegistry(L);
    auto& registry = ScriptBindingsAccess::SceneOf(*system)->GetRegistry();
    Vec3 position{ 0.0f, 0.0f, 0.0f };
    if (registry.HasComponent<TransformComponent>(entity))
        position = registry.GetComponent<TransformComponent>(entity).Local.Position;
    lua_pushnumber(L, position.x);
    lua_pushnumber(L, position.y);
    lua_pushnumber(L, position.z);
    return 3; // multiple return values: local x, y, z = pink.getPosition(self)
}

int LuaSetPosition(lua_State* L)
{
    Entity entity = CheckEntity(L, 1);
    const float x = static_cast<float>(luaL_checknumber(L, 2));
    const float y = static_cast<float>(luaL_checknumber(L, 3));
    const float z = static_cast<float>(luaL_checknumber(L, 4));
    ScriptSystem* system = SystemFromRegistry(L);
    auto& registry = ScriptBindingsAccess::SceneOf(*system)->GetRegistry();
    if (registry.HasComponent<TransformComponent>(entity))
        registry.GetComponent<TransformComponent>(entity).Local.Position = Vec3{ x, y, z };
    // WARNING for script authors (documented in the lesson): setting a
    // rigidbody's position fights the physics solver (Lesson 18's
    // two-owners rule). Teleports are fine; per-frame writes are not.
    // Prefer pink.applyImpulse for anything that should move smoothly.
    return 0;
}

int LuaGetVelocity(lua_State* L)
{
    Entity entity = CheckEntity(L, 1);
    ScriptSystem* system = SystemFromRegistry(L);
    auto& registry = ScriptBindingsAccess::SceneOf(*system)->GetRegistry();
    Vec3 velocity{ 0.0f, 0.0f, 0.0f }; // no rigidbody = at rest, by definition
    if (registry.HasComponent<RigidbodyComponent>(entity))
        velocity = registry.GetComponent<RigidbodyComponent>(entity).Velocity;
    lua_pushnumber(L, velocity.x);
    lua_pushnumber(L, velocity.y);
    lua_pushnumber(L, velocity.z);
    return 3;
}

int LuaApplyImpulse(lua_State* L)
{
    Entity entity = CheckEntity(L, 1);
    const float x = static_cast<float>(luaL_checknumber(L, 2));
    const float y = static_cast<float>(luaL_checknumber(L, 3));
    const float z = static_cast<float>(luaL_checknumber(L, 4));
    ScriptSystem* system = SystemFromRegistry(L);
    PhysicsSystem* physics = ScriptBindingsAccess::PhysicsOf(*system);
    if (!physics)
        return luaL_error(L, "pink.applyImpulse: no PhysicsSystem is wired");
    physics->ApplyImpulse(entity, Vec3{ x, y, z });
    return 0;
}

int LuaPlaySound(lua_State* L)
{
    const char* path = luaL_checkstring(L, 1);
    const float x = static_cast<float>(luaL_optnumber(L, 2, 0.0));
    const float y = static_cast<float>(luaL_optnumber(L, 3, 0.0));
    const float z = static_cast<float>(luaL_optnumber(L, 4, 0.0));
    const float volume = static_cast<float>(luaL_optnumber(L, 5, 1.0));
    ScriptSystem* system = SystemFromRegistry(L);
    AudioSystem* audio = ScriptBindingsAccess::AudioOf(*system);
    if (!audio)
        return luaL_error(L, "pink.playSound: no AudioSystem is wired");

    AudioPlayParams params;
    params.Volume = volume;
    params.Spatial = true;
    params.Position = Vec3{ x, y, z };
    params.MinDistance = 3.0f; // same choice as the impact thud (Lesson 19)
    params.Bus = AudioBus::Sfx;
    const VoiceHandle voice = audio->PlayOneShot(path, params);
    lua_pushboolean(L, voice.IsValid());
    return 1;
}

int LuaIsKeyDown(lua_State* L)
{
    const char* raw = luaL_checkstring(L, 1);
    std::string name = raw;
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    KeyCode key = KeyCode::Unknown;
    if (name.size() == 1 && name[0] >= 'a' && name[0] <= 'z')
        key = static_cast<KeyCode>(static_cast<uint16_t>(KeyCode::A) + (name[0] - 'a'));
    else if (name == "space")  key = KeyCode::Space;
    else if (name == "escape") key = KeyCode::Escape;
    else if (name == "enter")  key = KeyCode::Enter;
    else if (name == "left")   key = KeyCode::Left;
    else if (name == "right")  key = KeyCode::Right;
    else if (name == "up")     key = KeyCode::Up;
    else if (name == "down")   key = KeyCode::Down;
    else
        return luaL_error(L, "pink.isKeyDown: unknown key '%s' "
                             "(use a-z, space, escape, enter, arrows)", raw);

    lua_pushboolean(L, Input::IsKeyPressed(key));
    return 1;
}

const luaL_Reg kBindings[] = {
    { "log",          LuaLog },
    { "warn",         LuaWarn },
    { "time",         LuaTime },
    { "isAlive",      LuaIsAlive },
    { "findEntity",   LuaFindEntity },
    { "getName",      LuaGetName },
    { "getPosition",  LuaGetPosition },
    { "setPosition",  LuaSetPosition },
    { "getVelocity",  LuaGetVelocity },
    { "applyImpulse", LuaApplyImpulse },
    { "playSound",    LuaPlaySound },
    { "isKeyDown",    LuaIsKeyDown },
    { nullptr, nullptr },
};

} // namespace

// ------------------------------------------------------------- lifecycle --

ScriptSystem::ScriptSystem() : m_Impl(std::make_unique<Impl>()) {}

ScriptSystem::~ScriptSystem()
{
    // OnShutdown normally beats us here. If it did not (early exit),
    // close the VM without callbacks — the Scene may already be gone.
    if (m_Impl && m_Impl->L)
        lua_close(m_Impl->L);
}

size_t ScriptSystem::GetInstanceCount() const
{
    return m_Impl ? m_Impl->Instances.size() : 0;
}

void ScriptSystem::OnInit()
{
    lua_State* L = luaL_newstate();
    if (!L)
    {
        PM_CORE_ERROR("ScriptSystem: luaL_newstate failed (out of memory?)");
        return;
    }
    m_Impl->L = L;

    // Curated libraries — NOT luaL_openlibs. openlibs also installs
    // io, os, package and debug: os.execute, io.open and require's
    // filesystem search are exactly what a gameplay script (or a
    // downloaded mod) must never reach. We open what gameplay needs:
    // base, table, string, math, utf8, coroutine.
    const struct { const char* Name; lua_CFunction Open; } libraries[] = {
        { LUA_GNAME,       luaopen_base },
        { LUA_TABLIBNAME,  luaopen_table },
        { LUA_STRLIBNAME,  luaopen_string },
        { LUA_MATHLIBNAME, luaopen_math },
        { LUA_UTF8LIBNAME, luaopen_utf8 },
        { LUA_COLIBNAME,   luaopen_coroutine },
    };
    for (const auto& library : libraries)
    {
        luaL_requiref(L, library.Name, library.Open, 1);
        lua_pop(L, 1);
    }

    // Even the base library carries escape hatches. dofile/loadfile
    // read arbitrary paths (the VFS exists so scripts cannot), load
    // compiles strings (and bytecode), collectgarbage lets a script
    // force a full GC hitch. Remove them from the globals; the
    // per-instance environments inherit this reduced set.
    for (const char* banned : { "dofile", "loadfile", "load", "collectgarbage" })
    {
        lua_pushnil(L);
        lua_setglobal(L, banned);
    }

    // The engine API surface: one table, pink.*. Namespaced so a
    // script's own globals can never collide with engine functions,
    // and so the whole API is discoverable in one place.
    lua_newtable(L);
    luaL_setfuncs(L, kBindings, 0);
    lua_setglobal(L, "pink");

    // print() goes to the engine log, not stdout — one log stream,
    // timestamped, visible in the same place as every other system.
    lua_pushcfunction(L, LuaLog);
    lua_setglobal(L, "print");

    lua_pushlightuserdata(L, this);
    lua_setfield(L, LUA_REGISTRYINDEX, kRegistryKey);
    ResetBudget(L);
    lua_sethook(L, InstructionHook, LUA_MASKCOUNT, kHookInterval);

    m_Ready = true;
    PM_CORE_INFO("ScriptSystem: {} ready (libs: base/table/string/math/utf8/coroutine)",
                 LUA_RELEASE);
}

void ScriptSystem::OnShutdown()
{
    if (!m_Impl->L)
        return;
    // Reverse-priority shutdown (Lesson 3) means Audio (175) and
    // Physics (150) are still alive here — an OnDestroy that plays a
    // farewell sound or pops its cube one last time still works.
    for (auto& [id, instance] : m_Impl->Instances)
        DestroyInstance(instance, /*callOnDestroy=*/true);
    m_Impl->Instances.clear();
    m_Impl->PendingContacts.clear();
    lua_close(m_Impl->L);
    m_Impl->L = nullptr;
    m_Ready = false;
}

void ScriptSystem::NotifyContact(const ContactEvent& event)
{
    // Mid-solve safe: append only. Delivery in OnUpdate.
    m_Impl->PendingContacts.push_back(event);
}

bool ScriptSystem::ExecuteString(const std::string& code, const std::string& chunkName)
{
    if (!m_Ready)
        return false;
    lua_State* L = m_Impl->L;
    const int top = lua_gettop(L);
    lua_pushcfunction(L, MessageHandler);
    if (luaL_loadbufferx(L, code.data(), code.size(), chunkName.c_str(), "t") != LUA_OK)
    {
        PM_CORE_ERROR("Script console: {}", lua_tostring(L, -1));
        lua_settop(L, top);
        return false;
    }
    ResetBudget(L);
    if (lua_pcall(L, 0, 0, top + 1) != LUA_OK)
    {
        PM_CORE_ERROR("Script console: {}", lua_tostring(L, -1));
        lua_settop(L, top);
        return false;
    }
    lua_settop(L, top);
    return true;
}

void ScriptSystem::OnUpdate(float deltaTime)
{
    if (!m_Ready || !m_Scene)
        return;
    m_Time += deltaTime;
    auto& registry = m_Scene->GetRegistry();

    // --- Sync instances with ScriptComponents -------------------------
    // Snapshot first: callbacks run during install/destroy, and while
    // today's bindings cannot add or remove components, the snapshot
    // keeps this pass correct the day a binding learns how.
    struct Desired { Entity Self; std::string Path; };
    std::vector<Desired> desired;
    {
        View<ScriptComponent> view(registry);
        for (Entity entity : view)
        {
            const auto& component = registry.GetComponent<ScriptComponent>(entity);
            if (component.Enabled && !component.Path.empty())
                desired.push_back(Desired{ entity, component.Path });
        }
    }

    // Destroy instances whose component vanished, was disabled, or
    // whose entity died (generation check — Lesson 16's whole point).
    for (auto it = m_Impl->Instances.begin(); it != m_Impl->Instances.end();)
    {
        const bool stillDesired = std::any_of(
            desired.begin(), desired.end(),
            [&](const Desired& d) { return d.Self == it->second.Self; });
        if (!stillDesired || !registry.IsAlive(it->second.Self))
        {
            DestroyInstance(it->second, /*callOnDestroy=*/true);
            it = m_Impl->Instances.erase(it);
        }
        else
        {
            ++it;
        }
    }

    for (const Desired& want : desired)
    {
        auto it = m_Impl->Instances.find(want.Self.GetId());
        if (it == m_Impl->Instances.end())
            InstallInstance(want.Self, want.Path, /*keepOldOnFailure=*/false);
        else if (it->second.Path != want.Path)
            // Component now points at a different file: explicit
            // designer action, so replace outright (no keep-old).
            InstallInstance(want.Self, want.Path, /*keepOldOnFailure=*/false);
    }

    // --- Hot reload ----------------------------------------------------
    // Poll mtimes twice a second (Lesson 8's shader pattern, Lesson
    // 15's watcher logic). OS file-watch APIs are per-platform and
    // fiddly; a stat per script per half-second is nothing.
    m_Impl->ReloadTimer += deltaTime;
    if (m_Impl->ReloadTimer >= 0.5f)
    {
        m_Impl->ReloadTimer = 0.0f;
        // Collect first: InstallInstance mutates the map.
        std::vector<Entity> toReload;
        for (auto& [id, instance] : m_Impl->Instances)
        {
            auto writeTime = VirtualFileSystem::LastWriteTime(instance.Path);
            if (writeTime && (!instance.HasWriteTime || *writeTime != instance.WriteTime))
                toReload.push_back(instance.Self);
        }
        for (Entity entity : toReload)
        {
            auto it = m_Impl->Instances.find(entity.GetId());
            if (it != m_Impl->Instances.end())
            {
                PM_CORE_INFO("Script '{}' changed on disk — reloading", it->second.Path);
                InstallInstance(entity, it->second.Path, /*keepOldOnFailure=*/true);
            }
        }
    }

    // --- Deliver queued contacts ---------------------------------------
    // Both participants hear about it, each with self/other swapped.
    // Now — outside the solver — a script may safely ApplyImpulse.
    if (!m_Impl->PendingContacts.empty())
    {
        std::vector<ContactEvent> contacts;
        contacts.swap(m_Impl->PendingContacts);
        for (const ContactEvent& event : contacts)
        {
            const Entity sides[2] = { event.A, event.B };
            for (int side = 0; side < 2; ++side)
            {
                auto it = m_Impl->Instances.find(sides[side].GetId());
                if (it == m_Impl->Instances.end() || it->second.Failed)
                    continue;
                ScriptInstance& instance = it->second;
                const Entity other = sides[1 - side];
                const bool ok = CallInstanceFunction(
                    instance, "OnContact", 6, [&](lua_State* l) {
                        lua_pushinteger(l, static_cast<lua_Integer>(instance.Self.GetId()));
                        lua_pushinteger(l, static_cast<lua_Integer>(other.GetId()));
                        lua_pushnumber(l, event.ImpactSpeed);
                        lua_pushnumber(l, event.Point.x);
                        lua_pushnumber(l, event.Point.y);
                        lua_pushnumber(l, event.Point.z);
                    });
                if (!ok)
                    instance.Failed = true;
            }
        }
    }

    // --- Per-frame update ----------------------------------------------
    for (auto& [id, instance] : m_Impl->Instances)
    {
        if (instance.Failed || instance.EnvRef == LUA_NOREF)
            continue;
        const bool ok = CallInstanceFunction(
            instance, "OnUpdate", 2, [&](lua_State* l) {
                lua_pushinteger(l, static_cast<lua_Integer>(instance.Self.GetId()));
                lua_pushnumber(l, deltaTime);
            });
        if (!ok)
        {
            instance.Failed = true;
            PM_CORE_WARN("Script '{}' disabled until the file changes", instance.Path);
        }
    }
}

} // namespace Pink
