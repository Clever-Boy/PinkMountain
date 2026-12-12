#pragma once

// ScriptComponents.h — the scripting data (Lesson 20).
//
// THE RULE FROM LESSON 16, AGAIN: components are PLAIN DATA. A
// ScriptComponent says "this entity is driven by that .lua file" and
// nothing more. The live Lua instance — its environment table, its
// upvalues, its error state — is owned by the ScriptSystem, keyed by
// the entity's generational handle.
//
// WHY NOT STORE THE LUA STATE IN THE COMPONENT?
//   * Components get copied and swap-removed by the sparse set
//     (Lesson 16). A Lua registry reference copied twice would be
//     unref'd twice; a swap-remove would move a live instance under
//     a different entity. Identity belongs in the system, not the pool.
//   * Hot reload replaces the instance while the component (the
//     designer's intent: "run gold_cube.lua") stays untouched.
//   * Serialization (a future lesson) writes the PATH. A lua_State
//     is not serializable; a string is.
//
// The script file defines any of these global functions (all optional):
//   function OnCreate(self) end                    -- once, at load
//   function OnUpdate(self, dt) end                -- every frame
//   function OnContact(self, other, speed, x, y, z) end
//   function OnDestroy(self) end                   -- unload / shutdown
// `self` and `other` are entity handles as integers (Lesson 16's packed
// index+generation). Pass them to the pink.* bindings; never do
// arithmetic on them — the generation bits are not yours to touch.

#include <string>

namespace Pink {

struct ScriptComponent
{
    // Logical VFS path (Lesson 15), e.g. "assets/scripts/gold_cube.lua".
    // Resolved through the VFS at load and at every hot-reload check,
    // so a mod mount can override a shipped script without code changes.
    std::string Path;

    // Disabled scripts are not loaded and receive no callbacks. The
    // Inspector can flip this live; the ScriptSystem notices on its
    // next sync pass and creates/destroys the instance accordingly.
    bool Enabled = true;
};

}
