#include "Pink/Renderer/SkinnedMesh.h"

#include "Pink/Core/Assert.h"
#include "Pink/Renderer/Buffer.h"

#include <algorithm>
#include <cmath>

namespace Pink {

namespace {

// Weights for a ring at height y: find the joint segment [h[j], h[j+1]]
// containing y and blend linearly. At/above the last joint: fully that
// joint. The two weights always sum to 1 — the invariant the shader's
// linear blend relies on (weights summing to 0.8 would shrink the mesh
// toward the model origin; summing to 1.2 would inflate it).
void WeightsForHeight(const std::vector<float>& jointHeights, float y,
                      std::array<int32_t, 4>& outIndices,
                      std::array<float, 4>& outWeights)
{
    outIndices = { 0, 0, 0, 0 };
    outWeights = { 1.0f, 0.0f, 0.0f, 0.0f };
    if (jointHeights.size() < 2 || y <= jointHeights.front())
        return;
    if (y >= jointHeights.back())
    {
        outIndices[0] = static_cast<int32_t>(jointHeights.size() - 1);
        return;
    }
    for (size_t j = 0; j + 1 < jointHeights.size(); ++j)
    {
        if (y >= jointHeights[j] && y <= jointHeights[j + 1])
        {
            float span = jointHeights[j + 1] - jointHeights[j];
            float t = span > 0.0f ? (y - jointHeights[j]) / span : 0.0f;
            outIndices = { static_cast<int32_t>(j), static_cast<int32_t>(j + 1), 0, 0 };
            outWeights = { 1.0f - t, t, 0.0f, 0.0f };
            return;
        }
    }
}

} // namespace

Ref<SkinnedMesh> SkinnedMesh::CreateSegmentedArm(const std::vector<float>& jointHeights,
                                                 float halfWidth, float ringSpacing)
{
    PM_CORE_ASSERT(jointHeights.size() >= 2, "Segmented arm needs at least two joints");
    PM_CORE_ASSERT(halfWidth > 0.0f && ringSpacing > 0.0f, "Arm dimensions must be positive");
    for (size_t i = 1; i < jointHeights.size(); ++i)
        PM_CORE_ASSERT(jointHeights[i] > jointHeights[i - 1],
                       "Joint heights must be strictly ascending");

    auto mesh = CreateRef<SkinnedMesh>();
    const float top = jointHeights.back();
    const int ringCount = static_cast<int>(std::round(top / ringSpacing)) + 1;
    PM_CORE_ASSERT(ringCount >= 2, "Ring spacing larger than the arm");

    // Four sides, each with its own duplicated ring vertices so normals
    // stay flat per face (the Lesson-12 cube trick). Corners are ordered
    // so (bottomLeft, bottomRight, topRight) winds CCW seen from outside.
    struct Side { Vec3 Normal; Vec3 CornerA; Vec3 CornerB; }; // A/B at y=0, x/z only
    const float h = halfWidth;
    const Side sides[4] = {
        { { 0, 0, 1 },  { -h, 0,  h }, {  h, 0,  h } }, // +Z
        { { 1, 0, 0 },  {  h, 0,  h }, {  h, 0, -h } }, // +X
        { { 0, 0, -1 }, {  h, 0, -h }, { -h, 0, -h } }, // -Z
        { { -1, 0, 0 }, { -h, 0, -h }, { -h, 0,  h } }, // -X
    };

    for (const Side& side : sides)
    {
        const uint32_t base = static_cast<uint32_t>(mesh->m_Vertices.size());
        for (int ring = 0; ring < ringCount; ++ring)
        {
            float y = std::min(ring * ringSpacing, top);
            std::array<int32_t, 4> indices;
            std::array<float, 4> weights;
            WeightsForHeight(jointHeights, y, indices, weights);
            for (int corner = 0; corner < 2; ++corner)
            {
                SkinnedVertex v;
                Vec3 c = corner == 0 ? side.CornerA : side.CornerB;
                v.Position = { c.x, y, c.z };
                v.Normal = side.Normal;
                v.TexCoord = { static_cast<float>(corner), top > 0.0f ? y / top : 0.0f };
                v.JointIndices = indices;
                v.JointWeights = weights;
                mesh->m_Vertices.push_back(v);
            }
        }
        for (int ring = 0; ring + 1 < ringCount; ++ring)
        {
            uint32_t a = base + static_cast<uint32_t>(ring * 2);
            uint32_t b = a + 1, c = a + 3, d = a + 2;
            mesh->m_Indices.insert(mesh->m_Indices.end(), { a, b, c, a, c, d });
        }
    }

    // End caps. Bottom cap winds for a -Y normal, top cap for +Y.
    auto addCap = [&](float y, const Vec3& normal, bool flip) {
        std::array<int32_t, 4> indices;
        std::array<float, 4> weights;
        WeightsForHeight(jointHeights, y, indices, weights);
        const uint32_t base = static_cast<uint32_t>(mesh->m_Vertices.size());
        const Vec3 corners[4] = { { -h, y, -h }, { h, y, -h }, { h, y, h }, { -h, y, h } };
        for (const Vec3& corner : corners)
        {
            SkinnedVertex v;
            v.Position = corner;
            v.Normal = normal;
            v.TexCoord = { corner.x > 0 ? 1.0f : 0.0f, corner.z > 0 ? 1.0f : 0.0f };
            v.JointIndices = indices;
            v.JointWeights = weights;
            mesh->m_Vertices.push_back(v);
        }
        if (flip)
            mesh->m_Indices.insert(mesh->m_Indices.end(),
                                   { base, base + 2, base + 1, base, base + 3, base + 2 });
        else
            mesh->m_Indices.insert(mesh->m_Indices.end(),
                                   { base, base + 1, base + 2, base, base + 2, base + 3 });
    };
    addCap(0.0f, { 0, -1, 0 }, false); // viewed from below: CCW
    addCap(top,  { 0,  1, 0 }, true);  // viewed from above: CCW

    mesh->UploadToGPU();
    return mesh;
}

void SkinnedMesh::UploadToGPU()
{
    // The layout MUST match SkinnedVertex field-for-field and the shader's
    // attribute locations 0..4. BufferLayout computes offsets from the
    // declared types (Lesson 9) — if a field is added to the struct, add
    // it here in the same order or every attribute after it reads garbage.
    m_VertexBuffer = VertexBuffer::Create(
        reinterpret_cast<float*>(m_Vertices.data()),
        static_cast<uint32_t>(m_Vertices.size() * sizeof(SkinnedVertex)));
    m_VertexBuffer->SetLayout({
        { ShaderDataType::Float3, "a_Position" },
        { ShaderDataType::Float3, "a_Normal" },
        { ShaderDataType::Float2, "a_TexCoord" },
        { ShaderDataType::Int4,   "a_JointIndices" },
        { ShaderDataType::Float4, "a_JointWeights" },
    });
    m_IndexBuffer = IndexBuffer::Create(m_Indices.data(),
                                        static_cast<uint32_t>(m_Indices.size()));
    m_VertexArray = VertexArray::Create();
    m_VertexArray->AddVertexBuffer(m_VertexBuffer);
    m_VertexArray->SetIndexBuffer(m_IndexBuffer);
}

}
