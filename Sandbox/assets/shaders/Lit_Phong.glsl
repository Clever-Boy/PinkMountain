// Lit_Phong.glsl — Blinn-Phong forward lighting (Lesson 12).
//
// Blinn-Phong, not classic Phong: the HALFWAY vector H = normalize(L + V)
// replaces reflect(). It's cheaper AND more correct at grazing angles —
// classic Phong's specular highlight breaks shape when the eye gets low.
//
// Toggle to this shader with key 1. Compare against key 2 (PBR): same scene,
// same lights — the difference you see is the lighting model, nothing else.

#type vertex
#version 330 core

layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_TexCoord;

uniform mat4 u_ViewProjection;
uniform mat4 u_Model;
uniform mat4 u_NormalMatrix; // translation-zeroed inverse-transpose (see lesson)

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

out vec3 v_WorldPos;
out vec3 v_Normal;
out vec2 v_TexCoord;

void main()
{
    mat4 skin = SkinMatrix();
    vec4 worldPos = u_Model * skin * vec4(a_Position, 1.0);
    v_WorldPos = worldPos.xyz;
    // mat3() drops the translation column; the matrix itself was built
    // translation-free on the CPU.
    v_Normal = mat3(u_NormalMatrix) * mat3(skin) * a_Normal;
    v_TexCoord = a_TexCoord;
    gl_Position = u_ViewProjection * worldPos;
}

#type fragment
#version 330 core

layout(location = 0) out vec4 color;
layout(location = 1) out vec4 BrightColor; // Lesson 14: MRT bright extract (bloom chain)

in vec3 v_WorldPos;
in vec3 v_Normal;
in vec2 v_TexCoord;

struct DirectionalLight { vec3 Direction; vec3 Color; float Intensity; };
struct PointLight { vec3 Position; vec3 Color; float Intensity; float Range; };
struct SpotLight
{
    vec3 Position; vec3 Direction; vec3 Color;
    float Intensity; float Range; float InnerCos; float OuterCos;
};

#define MAX_POINT_LIGHTS 8
#define MAX_SPOT_LIGHTS 4

uniform DirectionalLight u_DirLight;
uniform PointLight u_PointLights[MAX_POINT_LIGHTS];
uniform int u_NumPointLights;
uniform SpotLight u_SpotLights[MAX_SPOT_LIGHTS];
uniform int u_NumSpotLights;

uniform vec3 u_CamPos;
uniform vec3 u_Albedo;
uniform sampler2D u_AlbedoMap; // Lesson 15: slot 1 (Material::Bind)
uniform int u_HasAlbedoMap;    // 0 = flat Albedo, 1 = map * Albedo
uniform float u_Shininess; // Phong exponent. PBR uses roughness instead.

vec3 CalcPointLight(PointLight light, vec3 N, vec3 V, vec3 albedo)
{
    vec3 L = light.Position - v_WorldPos;
    float d = length(L);
    L /= d;

    // 1/d² physical falloff. max(d², 0.01) is the firefly guard: a fragment
    // arbitrarily close to the light would otherwise explode to infinity.
    float atten = 1.0 / max(d * d, 0.01);
    // Soft range window instead of a hard cutoff pop at light.Range:
    atten *= 1.0 - smoothstep(light.Range * 0.7, light.Range, d);

    vec3 H = normalize(L + V);
    float diff = max(dot(N, L), 0.0);
    float spec = pow(max(dot(N, H), 0.0), u_Shininess);
    // NOTE: spec is not tinted by albedo — classic Phong's energy leak.
    // Watch the white highlight on the red plastic cube: that's the bug
    // PBR fixes (key 2).
    return (diff * albedo + spec * vec3(1.0)) * light.Color * light.Intensity * atten;
}

// --- Lesson 14: Unreal-style soft-knee bright extract ----------------------
// Same function as Lit_PBR.glsl (see the comment there). Threshold 1.0 only
// makes sense with HDR — which is why the gamma stub below had to go first:
// you can't have values above 1.0 AND clamp them to 1.0 in the same shader.
vec3 BrightExtract(vec3 color)
{
    const float threshold = 1.0;
    const float knee = threshold * 0.5;
    float luma = dot(color, vec3(0.2126, 0.7152, 0.0722));
    float rq = clamp(luma - threshold + knee, 0.0, 2.0 * knee);
    rq = rq * rq / (4.0 * knee + 0.0001);
    float contribution = max(rq, luma - threshold) / max(luma, 0.0001);
    return color * contribution;
}

void main()
{
    vec3 N = normalize(v_Normal);
    vec3 V = normalize(u_CamPos - v_WorldPos);
    // Lesson 15: same albedo-map rule as the PBR shader (see its comment).
    vec3 albedo = u_HasAlbedoMap == 1 ? texture(u_AlbedoMap, v_TexCoord).rgb * u_Albedo : u_Albedo;
    vec3 result = vec3(0.0);

    // Sun: no attenuation — directional lights are infinitely far away.
    {
        vec3 L = normalize(-u_DirLight.Direction);
        vec3 H = normalize(L + V);
        float diff = max(dot(N, L), 0.0);
        float spec = pow(max(dot(N, H), 0.0), u_Shininess);
        result += (diff * albedo + spec * vec3(1.0)) * u_DirLight.Color * u_DirLight.Intensity;
    }

    for (int i = 0; i < u_NumPointLights; i++)
        result += CalcPointLight(u_PointLights[i], N, V, albedo);

    // Spotlights are DECLARED but not uploaded yet — that's the build task.

    // Ambient: a flat hack, named as one. Real ambient comes from the
    // environment (IBL, Lesson 12's stretch goal); this constant just keeps
    // shadowed faces from going pitch black.
    result += albedo * 0.05;

    // Lesson 14: the gamma stub is GONE — and the build task proves the
    // final picture is unchanged. This shader now outputs linear HDR like
    // the PBR one; Composite.glsl owns the single display transform.
    color = vec4(result, 1.0);
    BrightColor = vec4(BrightExtract(result), 1.0);
}
