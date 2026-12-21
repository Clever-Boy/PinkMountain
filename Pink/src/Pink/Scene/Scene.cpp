// Scene.cpp — the systems (Lesson 16).
//
// A "system" here is just a function over components. There is no System
// base class, no registration, no scheduling — yet. That is a deliberate
// teaching order: first feel what a system IS (a loop over a view), then
// Lesson: Multithreading will want to schedule them, and the capstone will
// want to order them. The shape survives both upgrades unchanged.

#include "Pink/Scene/Scene.h"

#include "Pink/Animation/AnimationComponents.h"
#include "Pink/Renderer/Renderer.h"
#include "Pink/Renderer/Shader.h"

#include <algorithm> // std::remove

namespace Pink {

namespace {

// Normal matrix, Lesson-12 shortcut: translation-zeroed model matrix.
// Correct for rotation-only and uniform-scale models — for uniform scale s
// the true inverse-transpose equals the 3x3 block divided by s*s (derived
// in Lesson 12). Non-uniform scale needs the REAL inverse-transpose: still
// the build task, via Lesson-5's Mat4::Inverse. (Moved here from the
// Sandbox in Lesson 16 — the Sandbox no longer builds model matrices.)
Mat4 MakeNormalMatrix(const Mat4& model)
{
    Mat4 n = model;
    n(0, 3) = n(1, 3) = n(2, 3) = 0.0f;
    return n;
}

} // namespace

Entity Scene::CreateEntity(const std::string& name)
{
    Entity entity = m_Registry.CreateEntity();
    m_Registry.AddComponent<NameComponent>(entity, NameComponent{ name });
    m_Registry.AddComponent<TransformComponent>(entity);
    return entity;
}

void Scene::DestroyEntity(Entity entity)
{
    // Registry::DestroyEntity already strips every component; nothing
    // scene-specific to undo (children are destroyed with the parent's
    // TransformComponent — their Parent handles dangle, so a real engine
    // would re-parent or destroy the subtree here; noted in the lesson).
    m_Registry.DestroyEntity(entity);
}

void Scene::SetParent(Entity child, Entity parent)
{
    PM_CORE_ASSERT(m_Registry.IsAlive(child), "SetParent on a dead or stale child");
    PM_CORE_ASSERT(!parent.IsValid() || m_Registry.IsAlive(parent),
                   "SetParent on a dead or stale parent");
    PM_CORE_ASSERT(child != parent, "An entity cannot parent itself");

    // Cycle guard: walk up from the new parent. If the child appears on
    // the way up, the re-parent would close a loop and the transform
    // recursion would never terminate. Cheap (depth is small), decisive.
    for (Entity ancestor = parent; ancestor.IsValid();)
    {
        PM_CORE_ASSERT(ancestor != child, "SetParent would create a hierarchy cycle");
        ancestor = m_Registry.GetComponent<TransformComponent>(ancestor).Parent;
    }

    TransformComponent& childTransform = m_Registry.GetComponent<TransformComponent>(child);

    // Unlink from the old parent's child list, if any.
    if (childTransform.Parent.IsValid())
    {
        auto& oldParent = m_Registry.GetComponent<TransformComponent>(childTransform.Parent);
        auto& siblings = oldParent.Children;
        siblings.erase(std::remove(siblings.begin(), siblings.end(), child), siblings.end());
    }

    childTransform.Parent = parent;
    if (parent.IsValid())
        m_Registry.GetComponent<TransformComponent>(parent).Children.push_back(child);
}

void Scene::Update(float deltaTime)
{
    // System 1 — spin. Every entity with (Spin, Transform) rotates its
    // LOCAL rotation by speed*dt about its axis.
    //
    // Quat order (Lesson 5): a * b applies b FIRST, then a. So
    // delta * current applies the existing rotation first, then the delta
    // in the PARENT's frame — the spin axis is read in parent space. For
    // the demo both spins are about Y and the group is the only parent,
    // so local-vs-parent is indistinguishable; in general, pick the frame
    // deliberately and comment it, or the rotation will read "backwards".
    View<SpinComponent, TransformComponent> spinners(m_Registry);
    for (Entity entity : spinners)
    {
        auto& spin = m_Registry.GetComponent<SpinComponent>(entity);
        auto& transform = m_Registry.GetComponent<TransformComponent>(entity);
        transform.Local.Rotation =
            Quat::FromAxisAngle(spin.Axis, spin.Speed * deltaTime) * transform.Local.Rotation;
    }

    // System 2 — world transforms. Must run AFTER every system that moves
    // a local transform, or the renderer sees last frame's matrices.
    UpdateWorldTransforms();
}

void Scene::UpdateWorldTransforms()
{
    // Roots first: every entity with no parent starts a recursion down its
    // subtree. Every entity is visited exactly once — the hierarchy is a
    // forest, and roots partition it.
    //
    // RECURSION DEPTH = hierarchy depth. A scene graph a handful deep is
    // fine; a 10,000-deep chain would blow the stack. Real engines sort
    // entities topologically (parents before children) and iterate flat.
    // That is a real optimization with a real cost in complexity — the
    // build task's stretch goal, not today's code.
    View<TransformComponent> all(m_Registry);
    for (Entity entity : all)
    {
        const auto& transform = m_Registry.GetComponent<TransformComponent>(entity);
        if (!transform.Parent.IsValid())
            UpdateWorldTransformRecursive(entity, Mat4::Identity());
    }
}

void Scene::UpdateWorldTransformRecursive(Entity entity, const Mat4& parentWorld)
{
    auto& transform = m_Registry.GetComponent<TransformComponent>(entity);
    transform.WorldMatrix = parentWorld * transform.Local.GetMatrix();
    for (Entity child : transform.Children)
        UpdateWorldTransformRecursive(child, transform.WorldMatrix);
}

void Scene::Render(const Ref<Shader>& shader, bool depthPass)
{
    View<TransformComponent, MeshRendererComponent> drawables(m_Registry);
    for (Entity entity : drawables)
    {
        const auto& transform = m_Registry.GetComponent<TransformComponent>(entity);
        const auto& renderer = m_Registry.GetComponent<MeshRendererComponent>(entity);

        // The mesh may still be loading (async): skip the entity this
        // frame rather than crashing on a null VAO. It appears when the
        // load completes — the same grace the Lesson-15 texture had.
        if (!renderer.MeshAsset || !renderer.MeshAsset->GetVertexArray())
            continue;

        shader->SetMat4("u_Model", transform.WorldMatrix);
        // Lesson 21: regular meshes are never skinned. The flag must be
        // set explicitly every draw — uniform state persists across draws,
        // so a skinned entity drawn before this one would otherwise leak
        // its palette into this mesh.
        shader->SetInt("u_Skinned", 0);
        if (!depthPass)
        {
            shader->SetMat4("u_NormalMatrix", MakeNormalMatrix(transform.WorldMatrix));
            renderer.Surface.Bind(*shader);
        }
        Renderer::Submit(shader, renderer.MeshAsset->GetVertexArray());
    }

    // Lesson 21: skinned drawables. Same per-object contract, plus the
    // bone palette. Depth passes get the palette too — a shadow cast by
    // the bind pose while the lit mesh bends is a classic giveaway bug.
    View<TransformComponent, SkinnedMeshRendererComponent> skinned(m_Registry);
    for (Entity entity : skinned)
    {
        const auto& transform = m_Registry.GetComponent<TransformComponent>(entity);
        const auto& renderer = m_Registry.GetComponent<SkinnedMeshRendererComponent>(entity);
        if (!renderer.MeshAsset || !renderer.MeshAsset->GetVertexArray())
            continue;

        shader->SetMat4("u_Model", transform.WorldMatrix);
        const bool hasPalette = m_Registry.HasComponent<AnimatorComponent>(entity) &&
            !m_Registry.GetComponent<AnimatorComponent>(entity).SkinningMatrices.empty();
        shader->SetInt("u_Skinned", hasPalette ? 1 : 0);
        if (hasPalette)
            shader->SetMat4Array("u_BoneMatrices",
                m_Registry.GetComponent<AnimatorComponent>(entity).SkinningMatrices);
        if (!depthPass)
        {
            shader->SetMat4("u_NormalMatrix", MakeNormalMatrix(transform.WorldMatrix));
            renderer.Surface.Bind(*shader);
        }
        Renderer::Submit(shader, renderer.MeshAsset->GetVertexArray());
    }
}

}
