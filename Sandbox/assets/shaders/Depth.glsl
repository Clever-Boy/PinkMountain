// Depth.glsl — directional shadow depth pass (Lesson 13).
// The depth-only pass: the vertex shader projects into LIGHT space, and
// the fragment shader writes NOTHING — the depth buffer itself is the
// output. (An empty main() is legal GLSL.)

#type vertex
#version 330 core

layout(location = 0) in vec3 a_Position;

uniform mat4 u_LightSpaceMatrix;
uniform mat4 u_Model;

// Lesson 21: linear-blend skinning. u_Skinned=0 (every regular mesh)
// returns identity, so one shader serves both paths. The palette holds
// animatedModel * inverseBindPose per joint (AnimationSystem); blending
// the four influence matrices by weight and applying the result to the
// bind-pose vertex is the whole algorithm. Normals take the same blend
// (mat3 drops translation); exact inverse-transpose per joint is the
// refinement real engines skip until non-uniform joint scale shows up.
layout(location = 3) in ivec4 a_JointIndices;
layout(location = 4) in vec4 a_JointWeights;
uniform int u_Skinned;
uniform mat4 u_BoneMatrices[32]; // kMaxJoints (Skeleton.h) — keep in sync

mat4 SkinMatrix()
{
    if (u_Skinned == 0)
        return mat4(1.0);
    return a_JointWeights.x * u_BoneMatrices[a_JointIndices.x]
         + a_JointWeights.y * u_BoneMatrices[a_JointIndices.y]
         + a_JointWeights.z * u_BoneMatrices[a_JointIndices.z]
         + a_JointWeights.w * u_BoneMatrices[a_JointIndices.w];
}

void main()
{
    gl_Position = u_LightSpaceMatrix * u_Model * SkinMatrix() * vec4(a_Position, 1.0);
}

#type fragment
#version 330 core

void main()
{
    // Intentionally empty: depth-only pass. The framebuffer has no color
    // attachment (glDrawBuffer(GL_NONE)) — there is nowhere to write color.
}
