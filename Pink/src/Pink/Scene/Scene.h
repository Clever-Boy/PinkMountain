#pragma once

// Scene.h — owns the registry; runs the systems (Lesson 16).
//
// A Scene is the unit of "a world": one Registry (every entity and
// component in the level) plus the systems that operate on them. The
// Sandbox owns exactly one Scene; a real game swaps scenes at level load.
//
// WHAT A SCENE IS NOT: it is not a SubSystem and it is not the renderer.
// The Application still owns the loop and the subsystems (Lesson 3); the
// Scene is plain data + functions, updated explicitly by the client
// (Sandbox::OnUpdate calls Update, Sandbox::OnRender calls Render).
// That is deliberate: making the Scene a subsystem would hide it inside
// the service locator, and the lesson wants the ownership visible —
// the app creates the world, the app steps it, the app draws it.
// (A multi-scene game would promote this to a SceneManager subsystem;
// that's the capstone's problem, not today's.)
//
// RENDER CONTRACT: Render() assumes the caller has already bound the
// shader and set the PER-FRAME uniforms (u_ViewProjection, lights,
// shadow maps). The Scene sets only the PER-OBJECT uniforms (u_Model,
// u_NormalMatrix) and the material, then calls Renderer::Submit. That
// split is why the same Render() serves all three passes — the depth
// passes bind a depth shader and pass depthPass = true, and the Scene
// skips the uniforms the depth shaders don't declare.

#include "Pink/Core/Core.h"
#include "Pink/Scene/Components.h"
#include "Pink/Scene/Registry.h"

#include <string>

namespace Pink {

class Shader;

class PINK_API Scene
{
public:
    // Every entity starts with a Name + a Transform. Anything else is
    // added by the caller with Registry::AddComponent.
    Entity CreateEntity(const std::string& name = "Entity");
    void DestroyEntity(Entity entity);

    // Re-parents `child` under `parent` (Entity::Null() detaches it to a
    // root). Maintains both sides of the link and asserts against cycles
    // and self-parenting — a hierarchy that can lie is worse than none.
    void SetParent(Entity child, Entity parent);

    // Runs the per-frame systems, in order: spin, then world-transform
    // propagation (which must run AFTER anything that moves a local).
    void Update(float deltaTime);

    // Submits every entity with (TransformComponent, MeshRendererComponent).
    // depthPass = true: only u_Model is set — depth shaders take nothing else.
    void Render(const Ref<Shader>& shader, bool depthPass);

    Registry& GetRegistry() { return m_Registry; }
    const Registry& GetRegistry() const { return m_Registry; }

private:
    void UpdateWorldTransforms();
    void UpdateWorldTransformRecursive(Entity entity, const Mat4& parentWorld);

    Registry m_Registry;
};

}
