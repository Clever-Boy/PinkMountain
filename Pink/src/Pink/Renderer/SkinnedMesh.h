#pragma once

// SkinnedMesh.h — geometry that knows its joints (Lesson 21).
//
// A regular Mesh vertex (Lesson 15) is position/normal/uv. A SKINNED
// vertex adds the skinning data: up to FOUR joint influences — joint
// indices + weights, weights summing to 1. Four is the industry-standard
// cap (glTF, FBX pipelines, Unity, Unreal): enough for smooth elbows and
// shoulders, bounded vertex-shader cost. A fifth influence is almost
// always an authoring accident; importers prune the smallest weights and
// renormalize.
//
// Joint indices are INTEGERS, and that matters at the GL seam: they must
// reach the shader as ivec4 via glVertexAttribIPointer. Sending them
// through the float path (glVertexAttribPointer) converts them to floats
// and the shader's ivec4 attribute reads garbage — Lesson 9 left integer
// attributes as an assert; this lesson wires them for real
// (OpenGLVertexArray.cpp).
//
// This lesson's mesh is PROCEDURAL (a segmented square-section arm)
// because our OBJ loader (Lesson 15) carries no skinning data and writing
// an FBX/glTF importer is the Assimp decision, not today's. The vertex
// format and shader path are exactly what an imported skinned mesh will
// use later — only the source of the arrays changes.

#include "Pink/Core/Core.h"
#include "Pink/Math/PinkMath.h"
#include "Pink/Renderer/VertexArray.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Pink {

struct SkinnedVertex
{
    Vec3 Position;
    Vec3 Normal;
    Vec2 TexCoord;
    std::array<int32_t, 4> JointIndices{ 0, 0, 0, 0 };
    std::array<float, 4> JointWeights{ 1.0f, 0.0f, 0.0f, 0.0f };
};

class PINK_API SkinnedMesh
{
public:
    // Builds a square-section bar along +Y from y=0 to the last joint
    // height, with rings every `ringSpacing`. Each ring's weights blend
    // linearly between the two joints bracketing its height — the simplest
    // possible skin weights, and enough to SEE linear-blend skinning work
    // (and to see its volume-loss artifact at big bend angles).
    // jointHeights must be ascending, starting at 0.
    static Ref<SkinnedMesh> CreateSegmentedArm(const std::vector<float>& jointHeights,
                                               float halfWidth, float ringSpacing);

    const Ref<VertexArray>& GetVertexArray() const { return m_VertexArray; }
    uint32_t GetVertexCount() const { return static_cast<uint32_t>(m_Vertices.size()); }
    uint32_t GetIndexCount() const { return static_cast<uint32_t>(m_Indices.size()); }
    const std::vector<SkinnedVertex>& GetVertices() const { return m_Vertices; }

private:
    void UploadToGPU();

    std::vector<SkinnedVertex> m_Vertices;
    std::vector<uint32_t> m_Indices;
    Ref<VertexArray> m_VertexArray;
    Ref<VertexBuffer> m_VertexBuffer;
    Ref<IndexBuffer> m_IndexBuffer;
};

}
