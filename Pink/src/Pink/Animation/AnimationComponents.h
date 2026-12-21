#pragma once

// AnimationComponents.h — animator state as plain data (Lesson 21).
//
// Same rule as every component since Lesson 16: data only, logic in the
// system. The component holds the authored inputs (skeleton, clip,
// playback controls) AND the system's outputs (local pose, model pose,
// skinning palette) so the renderer and the Inspector can read the result
// without asking the system. Skeleton/clip are Ref<> because they are
// shared assets — fifty soldiers share one skeleton and one walk cycle;
// only Time differs per entity.
//
// SkinningMatrices is THE handoff to the GPU: one Mat4 per joint,
// animatedModel * inverseBindPose, uploaded as u_BoneMatrices[] by
// Scene::Render. If it is empty (no clip yet, first frame), the renderer
// draws the mesh unskinned in bind pose rather than crashing.

#include "Pink/Animation/AnimationClip.h"
#include "Pink/Animation/Skeleton.h"
#include "Pink/Core/Core.h"
#include "Pink/Math/PinkMath.h"
#include "Pink/Renderer/Material.h"
#include "Pink/Renderer/SkinnedMesh.h"

#include <vector>

namespace Pink {

struct AnimatorComponent
{
    Ref<Skeleton> SkeletonAsset;
    Ref<AnimationClip> Clip;
    float Time = 0.0f;      // seconds into the clip
    float Speed = 1.0f;     // playback rate multiplier (negative = reverse)
    bool Playing = true;
    bool Loop = true;

    // System outputs (AnimationSystem rewrites these every frame).
    std::vector<Transform> LocalPose;      // sampled locals, per joint
    std::vector<Mat4> ModelPose;           // locals accumulated to model space
    std::vector<Mat4> SkinningMatrices;    // ModelPose * InverseBindPose
};

// The skinned counterpart of MeshRendererComponent. Separate component,
// separate mesh type: a regular Mesh has no joint data and must never be
// drawn through the skinning path by accident.
struct SkinnedMeshRendererComponent
{
    Ref<SkinnedMesh> MeshAsset;
    Material Surface;
};

}
