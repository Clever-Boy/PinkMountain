// DepthCube.glsl — point-light shadow depth pass (Lesson 13).
// Unlike the directional pass, the cubemap pass must store LINEAR depth:
// the hardware depth buffer is non-linear (1/z), which is useless for a
// distance comparison. So the fragment shader writes its own linear depth
// to gl_FragDepth: distance from the light, normalized by the far plane.
//
// Cost note: writing gl_FragDepth disables early-z optimization — the GPU
// can't reject fragments before running the shader. Acceptable for a
// shadow pass; noted, not hidden.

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

out vec3 v_FragPos;

void main()
{
    vec4 worldPos = u_Model * SkinMatrix() * vec4(a_Position, 1.0);
    v_FragPos = worldPos.xyz;
    gl_Position = u_LightSpaceMatrix * worldPos;
}

#type fragment
#version 330 core

in vec3 v_FragPos;

uniform vec3 u_LightPos;
uniform float u_FarPlane;

void main()
{
    gl_FragDepth = length(v_FragPos - u_LightPos) / u_FarPlane;
}
