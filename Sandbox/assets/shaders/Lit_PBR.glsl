// Lit_PBR.glsl — Cook-Torrance metallic/roughness PBR (Lesson 12).
//
// Reference formulas: https://learnopengl.com/PBR/Theory
// The microfacet intuition: a "rough" surface is a field of microscopic
// mirrors pointing in scrambled directions. Roughness = how scrambled.
//   - NDF (Trowbridge-Reitz GGX): what fraction of micro-mirrors reflect
//     light from L into V — the size/shape of the highlight.
//   - Geometry (Schlick-GGX Smith): how many micro-mirrors shadow each
//     other at grazing angles — the highlight's fade at the edges.
//   - Fresnel (Schlick): reflectivity rises at grazing angles. F0 = 0.04
//     for dielectrics (plastic, wood — ~4% straight-on), = albedo for metals
//     (gold's reflection IS gold-colored).
//
// Toggle with key 2. Same scene and lights as key 1 (Phong): the difference
// you see is the lighting model, nothing else.

#type vertex
#version 330 core

layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec2 a_TexCoord;

uniform mat4 u_ViewProjection;
uniform mat4 u_Model;
uniform mat4 u_NormalMatrix;
uniform mat4 u_LightSpaceMatrix; // Lesson 13: directional light's clip space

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
out vec4 v_FragPosLightSpace; // Lesson 13: world pos in light clip space (vec4 — the divide needs w)

void main()
{
    mat4 skin = SkinMatrix();
    vec4 worldPos = u_Model * skin * vec4(a_Position, 1.0);
    v_WorldPos = worldPos.xyz;
    v_Normal = mat3(u_NormalMatrix) * mat3(skin) * a_Normal;
    v_TexCoord = a_TexCoord;
    v_FragPosLightSpace = u_LightSpaceMatrix * worldPos;
    gl_Position = u_ViewProjection * worldPos;
}

#type fragment
#version 330 core

layout(location = 0) out vec4 color;
layout(location = 1) out vec4 BrightColor; // Lesson 14: MRT bright extract (bloom chain)

in vec3 v_WorldPos;
in vec3 v_Normal;
in vec2 v_TexCoord;
in vec4 v_FragPosLightSpace; // Lesson 13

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
uniform float u_Metallic;
uniform float u_Roughness; // already clamped to [0.05, 1] by Material::Bind
uniform float u_AO;

// Lesson 13: shadow uniforms. Slots 2/3 are the shadow-map convention in the
// demo (0 = mesh texture, 1 = material albedo map).
uniform sampler2D u_DirShadowMap;
uniform samplerCube u_PointShadowMap;
uniform vec3 u_PointLightPos; // the ONE shadow-casting point light (index 0)
uniform float u_FarPlane;     // point cubemap far plane (linear-depth scale)
uniform int u_ShadowsEnabled; // key V: 1 = shadows, 0 = A/B comparison off

const float PI = 3.14159265359;

float DistributionGGX(vec3 N, vec3 H, float roughness)
{
    float a = roughness * roughness; // Disney remapping: perceptual -> physical
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;
    float denom = NdotH2 * (a2 - 1.0) + 1.0;
    // +0.0001: the NDF denominator hits zero at NdotH=1, roughness->0.
    // Material::Bind clamps roughness, this guards the math anyway.
    return a2 / (PI * denom * denom + 0.0001);
}

float GeometrySchlickGGX(float NdotV, float roughness)
{
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / (NdotV * (1.0 - k) + k + 0.0001);
}

float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughness)
{
    return GeometrySchlickGGX(max(dot(N, V), 0.0), roughness)
         * GeometrySchlickGGX(max(dot(N, L), 0.0), roughness);
}

vec3 FresnelSchlick(float cosTheta, vec3 F0)
{
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// One light's Cook-Torrance contribution. Returns outgoing radiance.
vec3 CalcLight(vec3 L, vec3 radiance, vec3 N, vec3 V, vec3 albedo, float metallic, float roughness)
{
    vec3 H = normalize(V + L);
    float NDF = DistributionGGX(N, H, roughness);
    float G = GeometrySmith(N, V, L, roughness);
    // F0: dielectrics reflect ~4% straight-on; metals reflect their albedo.
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    vec3 F = FresnelSchlick(max(dot(H, V), 0.0), F0);

    // Energy conservation, the whole point of PBR: reflected (kS) + diffuse
    // (kD) can never exceed incoming light. Metals have no diffuse.
    vec3 kS = F;
    vec3 kD = (vec3(1.0) - kS) * (1.0 - metallic);

    vec3 numerator = NDF * G * F;
    float denominator = 4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0) + 0.0001;
    vec3 specular = numerator / denominator;

    float NdotL = max(dot(N, L), 0.0);
    return (kD * albedo / PI + specular) * radiance * NdotL;
}

float PointAttenuation(vec3 lightPos, float range)
{
    float d = length(lightPos - v_WorldPos);
    float atten = 1.0 / max(d * d, 0.01); // firefly guard, same as Phong
    atten *= 1.0 - smoothstep(range * 0.7, range, d);
    return atten;
}

// --- Lesson 13: shadow tests ----------------------------------------------
// Both return 0.0 (lit) .. 1.0 (fully shadowed). The caller multiplies the
// DIRECT term only — ambient stays untouched, so shadowed areas are dim,
// not pitch black.

float ShadowCalculation(vec4 fragPosLightSpace, vec3 N, vec3 L)
{
    // Perspective divide + [-1,1] -> [0,1] remap into texture space.
    vec3 projCoords = fragPosLightSpace.xyz / fragPosLightSpace.w;
    projCoords = projCoords * 0.5 + 0.5;
    // Outside the light's frustum? Not covered by the map = lit.
    if (projCoords.z > 1.0)
        return 0.0;

    float currentDepth = projCoords.z;
    // Slope-scaled bias: acne lives on surfaces angled away from the light
    // (their depth slope across a texel is steep), so bias grows there.
    // The floor value stops flat surfaces from detaching (peter-panning).
    float bias = max(0.05 * (1.0 - dot(N, L)), 0.005);

    // 3x3 PCF: average 9 taps instead of one hard comparison. The blocky
    // shadow edge becomes a soft 1-texel gradient — the cheapest antialiasing
    // in graphics.
    float shadow = 0.0;
    vec2 texelSize = 1.0 / textureSize(u_DirShadowMap, 0);
    for (int x = -1; x <= 1; x++)
    {
        for (int y = -1; y <= 1; y++)
        {
            float closestDepth = texture(u_DirShadowMap, projCoords.xy + vec2(x, y) * texelSize).r;
            shadow += currentDepth - bias > closestDepth ? 1.0 : 0.0;
        }
    }
    return shadow / 9.0;
}

// 20-tap disk PCF for the point cubemap. The sample direction is the
// fragment-to-light vector plus a disk offset; the radius grows with view
// distance so distant shadows soften (mimicking a larger penumbra).
vec3 sampleOffsetDirections[20] = vec3[]
(
    vec3( 1,  1,  1), vec3( 1, -1,  1), vec3(-1, -1,  1), vec3(-1,  1,  1),
    vec3( 1,  1, -1), vec3( 1, -1, -1), vec3(-1, -1, -1), vec3(-1,  1, -1),
    vec3( 1,  1,  0), vec3( 1, -1,  0), vec3(-1, -1,  0), vec3(-1,  1,  0),
    vec3( 1,  0,  1), vec3(-1,  0,  1), vec3( 1,  0, -1), vec3(-1,  0, -1),
    vec3( 0,  1,  1), vec3( 0, -1,  1), vec3( 0, -1, -1), vec3( 0,  1, -1)
);

float PointShadowCalculation(vec3 fragPos, vec3 lightPos)
{
    vec3 fragToLight = fragPos - lightPos;
    float currentDepth = length(fragToLight);
    float viewDistance = length(u_CamPos - fragPos);
    float diskRadius = (1.0 + (viewDistance / u_FarPlane)) / 25.0;

    float shadow = 0.0;
    for (int i = 0; i < 20; i++)
    {
        // Stored depth is normalized (dist/far) — scale it back to world units.
        float closestDepth = texture(u_PointShadowMap, fragToLight + sampleOffsetDirections[i] * diskRadius).r;
        closestDepth *= u_FarPlane;
        shadow += currentDepth - 0.05 > closestDepth ? 1.0 : 0.0;
    }
    return shadow / 20.0;
}

// --- Lesson 14: Unreal-style soft-knee bright extract ----------------------
// Threshold 1.0 is only meaningful WITH HDR: in LDR nothing exceeds 1.0, so
// a threshold pass would be empty. The knee softens the cutoff — without it,
// pixels crossing 1.0 would pop in and out of the bloom as lights flicker.
//   rq = clamp(luma - threshold + knee, 0, 2*knee); rq² / (4*knee);
//   contribution = max(rq, luma - threshold) / luma
// (Declared before main — GLSL has no forward declarations.)
vec3 BrightExtract(vec3 color)
{
    const float threshold = 1.0;
    const float knee = threshold * 0.5;
    float luma = dot(color, vec3(0.2126, 0.7152, 0.0722)); // Rec.709 luminance
    float rq = clamp(luma - threshold + knee, 0.0, 2.0 * knee);
    rq = rq * rq / (4.0 * knee + 0.0001);
    float contribution = max(rq, luma - threshold) / max(luma, 0.0001);
    return color * contribution;
}

void main()
{
    vec3 N = normalize(v_Normal);
    vec3 V = normalize(u_CamPos - v_WorldPos);
    // Lesson 15: the albedo map (async-loaded checker on the gold cube)
    // multiplies the flat albedo. The checker is black/white, so treating
    // its texels as linear is exact; a colored sRGB texture would want a
    // proper sRGB decode (a later texture lesson).
    vec3 albedo = u_HasAlbedoMap == 1 ? texture(u_AlbedoMap, v_TexCoord).rgb * u_Albedo : u_Albedo;

    vec3 Lo = vec3(0.0);

    // Shadow factors (V toggle): 0 when disabled, so (1.0 - shadow) = 1.
    float dirShadow = 0.0, pointShadow = 0.0;
    if (u_ShadowsEnabled == 1)
    {
        dirShadow = ShadowCalculation(v_FragPosLightSpace, N, normalize(-u_DirLight.Direction));
        pointShadow = PointShadowCalculation(v_WorldPos, u_PointLightPos);
    }

    // Sun — shadowed by the directional map.
    {
        vec3 L = normalize(-u_DirLight.Direction);
        vec3 radiance = u_DirLight.Color * u_DirLight.Intensity;
        Lo += CalcLight(L, radiance, N, V, albedo, u_Metallic, u_Roughness) * (1.0 - dirShadow);
    }
    // Points — only light 0 casts (the warm practical); the rest are unshadowed.
    for (int i = 0; i < u_NumPointLights; i++)
    {
        PointLight light = u_PointLights[i];
        vec3 L = normalize(light.Position - v_WorldPos);
        vec3 radiance = light.Color * light.Intensity * PointAttenuation(light.Position, light.Range);
        float shadow = (i == 0) ? pointShadow : 0.0;
        Lo += CalcLight(L, radiance, N, V, albedo, u_Metallic, u_Roughness) * (1.0 - shadow);
    }
    // Spots: declared, not uploaded — the build task.

    // Ambient: gradient-sky stand-in keyed off the normal's Y — sky above,
    // ground below. Explicitly marked "replace with IBL": real ambient comes
    // from an irradiance map (the stretch goal). Metals look dark without
    // environment light — that is CORRECT physics, not a bug.
    vec3 skyColor = vec3(0.25, 0.32, 0.42);
    vec3 groundColor = vec3(0.08, 0.06, 0.05);
    vec3 ambient = mix(groundColor, skyColor, N.y * 0.5 + 0.5) * albedo * u_AO;

    vec3 result = ambient + Lo;

    // Lesson 14: NO gamma here anymore. This shader outputs LINEAR HDR —
    // values above 1.0 are legal and expected (that's the point of the
    // RGBA16F target). Tone mapping + gamma happen exactly once, in
    // Composite.glsl. (The build task proves the final picture is unchanged.)
    color = vec4(result, 1.0);
    BrightColor = vec4(BrightExtract(result), 1.0); // MRT: the bloom chain's input, free
}
