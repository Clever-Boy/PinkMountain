#pragma once

// Skeleton.h — joints, bind pose, inverse bind matrices (Lesson 21).
//
// A skeleton is NOT a scene graph of entities. It is a compact array of
// joints in PARENT-BEFORE-CHILD order. That ordering is the whole data
// structure: evaluating a pose is one forward pass, because when joint i
// is reached its parent's model-space matrix is already final. No
// recursion, no pointer chasing, no sorting at runtime. (ozz-animation
// makes the same choice; Godot's Skeleton3D exposes the same parent-index
// idea through get_bone_parent().)
//
// THREE POSES, DO NOT CONFUSE THEM:
//   BindLocal       joint transform relative to its parent in the pose the
//                   mesh was authored in (T-pose / A-pose / our straight arm).
//   BindModel       BindLocal accumulated down the chain: joint space ->
//                   model space, in the bind pose.
//   InverseBindPose inverse(BindModel): model space -> joint space.
//                   This is what lets a bind-pose vertex follow a joint:
//                   skinningMatrix = animatedModel * InverseBindPose.
//                   In the bind pose animatedModel == BindModel, so the
//                   product is identity and the mesh is unchanged. That
//                   identity is your first unit test, always.

#include "Pink/Core/Assert.h"
#include "Pink/Core/Core.h"
#include "Pink/Math/PinkMath.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Pink {

// The vertex shaders declare uniform mat4 u_BoneMatrices[32]. A palette
// larger than the shader array is a silent truncation bug, so the cap is
// named once here and asserted at skeleton-build time.
inline constexpr uint32_t kMaxJoints = 32;

struct Joint
{
    std::string Name;
    int32_t Parent = -1;                 // -1 = root; otherwise < own index
    Transform BindLocal;                 // relative to parent, bind pose
    Mat4 BindModel = Mat4::Identity();   // accumulated bind transform
    Mat4 InverseBindPose = Mat4::Identity();
};

class PINK_API Skeleton
{
public:
    // Joints must be added parent-first. That is not bureaucracy: it is
    // what makes pose evaluation a single linear pass (see header).
    uint32_t AddJoint(const std::string& name, int32_t parent, const Transform& bindLocal)
    {
        PM_CORE_ASSERT(m_Joints.size() < kMaxJoints,
                       "Skeleton exceeds the shader bone-palette size (kMaxJoints)");
        PM_CORE_ASSERT(parent == -1 ||
                       (parent >= 0 && static_cast<size_t>(parent) < m_Joints.size()),
                       "AddJoint: parent must be -1 or an already-added joint");

        Joint joint;
        joint.Name = name;
        joint.Parent = parent;
        joint.BindLocal = bindLocal;
        const Mat4 parentModel = parent >= 0
            ? m_Joints[static_cast<size_t>(parent)].BindModel
            : Mat4::Identity();
        joint.BindModel = parentModel * bindLocal.GetMatrix();
        joint.InverseBindPose = Inverse(joint.BindModel);

        m_Joints.push_back(std::move(joint));
        return static_cast<uint32_t>(m_Joints.size() - 1);
    }

    uint32_t GetJointCount() const { return static_cast<uint32_t>(m_Joints.size()); }
    const std::vector<Joint>& GetJoints() const { return m_Joints; }

    int32_t FindJoint(const std::string& name) const
    {
        for (size_t i = 0; i < m_Joints.size(); ++i)
            if (m_Joints[i].Name == name)
                return static_cast<int32_t>(i);
        return -1;
    }

private:
    std::vector<Joint> m_Joints;
};

}
