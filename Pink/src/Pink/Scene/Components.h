#pragma once

// Components.h — the engine's first component types (Lesson 16).
//
// THE RULE THAT MAKES ECS WORK: components are PLAIN DATA. No virtuals,
// no logic, no pointers to other entities' components — just the fields a
// system needs, laid out so a whole pool of them sits in contiguous memory.
// If a component starts growing methods, that logic belongs in a system.
//
// Every entity the Scene creates gets a NameComponent and a
// TransformComponent (see Scene::CreateEntity). Everything else is opt-in:
// an entity is a mesh renderer only if it HAS a MeshRendererComponent,
// it spins only if it HAS a SpinComponent. Behavior is composition,
// not inheritance — the whole point of the lesson.

#include "Pink/Math/PinkMath.h"
#include "Pink/Renderer/Material.h"
#include "Pink/Renderer/Mesh.h"
#include "Pink/Scene/Entity.h"

#include <string>
#include <vector>

namespace Pink {

struct NameComponent
{
    std::string Name = "Entity";
};

// Local transform + cached world matrix + hierarchy links.
//   Local       : position/rotation/scale RELATIVE to the parent (Lesson-5
//                 Transform; GetMatrix() builds T * R * S).
//   WorldMatrix : parentWorld * Local, recomputed every frame by the Scene
//                 (roots first, then children — see Scene::Update).
//                 The renderer reads ONLY this; nothing else in the engine
//                 should ever multiply a local matrix by hand again.
//   Parent      : null for a root. Children: maintained by Scene::SetParent
//                 — never edit these two fields directly, or the lists
//                 drift out of sync and the hierarchy silently lies.
struct TransformComponent
{
    Transform Local;
    Mat4 WorldMatrix = Mat4::Identity();
    Entity Parent = Entity::Null();
    std::vector<Entity> Children;
};

// "Draw this mesh with this material." The mesh is a Ref because meshes
// are shared assets (Lesson 15: the same cube.obj serves three cubes);
// the material is BY VALUE — a Material is small, and the Ref<Texture2D>
// inside it is already shared. Copying a MeshRendererComponent is cheap.
//
// NOTE the member names: NOT `Mesh` and `Material`. A data member may not
// share its type's name — `Ref<Mesh> Mesh;` is a compile error (the member
// hides the type inside the struct). So the fields are MeshAsset/Surface.
struct MeshRendererComponent
{
    Ref<Mesh> MeshAsset;
    Material Surface;
};

// "Rotate this entity's LOCAL rotation at Speed radians/second about Axis."
// A one-field component + a 10-line system (Scene::Update) replaces the
// per-object angle bookkeeping the Sandbox used to do by hand — and any
// future entity gets spinning for free by adding this component.
struct SpinComponent
{
    Vec3 Axis{ 0.0f, 1.0f, 0.0f };
    float Speed = 0.5f; // radians per second
};

}
