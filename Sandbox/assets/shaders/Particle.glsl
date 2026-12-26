// Particle.glsl — instanced camera-facing billboards (Lesson 22).
//
// One quad, drawn N times. Per-vertex attributes (locations 0-1) describe
// the quad; per-instance attributes (2-4, divisor 1) describe the
// particle. The vertex shader builds the billboard in WORLD space:
//
//   world = centre + (right * corner.x + up * corner.y) * size
//
// right/up are the camera's basis vectors, so the quad always faces the
// camera — that is the entire billboard trick. No model matrix, no
// normal, no lighting: a particle is emissive (sparks) or unlit
// translucent (smoke), and faking either with a lit mesh costs more
// than it returns at this scale.
//
// Output is linear HDR into the Lesson-14 target, WITH the MRT bright
// extract on location 1. Forgetting location 1 here would leave the
// bloom buffer undefined wherever a particle draws — every shader that
// renders into the HDR pass owes both outputs.

#type vertex
#version 330 core

layout(location = 0) in vec2 a_Corner;    // [-0.5, 0.5] quad corner
layout(location = 1) in vec2 a_TexCoord;
layout(location = 2) in vec4 a_InstancePositionSize; // xyz centre, w size
layout(location = 3) in vec4 a_InstanceColor;        // HDR RGBA
layout(location = 4) in float a_InstanceRotation;    // radians, screen-space

uniform mat4 u_ViewProjection;
uniform vec3 u_CameraRight;
uniform vec3 u_CameraUp;

out vec2 v_TexCoord;
out vec4 v_Color;

void main()
{
    // Spin the corner in the billboard plane before spanning it with
    // the camera basis — rotation about the view axis, free of charge.
    float c = cos(a_InstanceRotation);
    float s = sin(a_InstanceRotation);
    vec2 corner = vec2(a_Corner.x * c - a_Corner.y * s,
                       a_Corner.x * s + a_Corner.y * c);

    vec3 worldPos = a_InstancePositionSize.xyz
                  + (u_CameraRight * corner.x + u_CameraUp * corner.y)
                        * a_InstancePositionSize.w;

    v_TexCoord = a_TexCoord;
    v_Color = a_InstanceColor;
    gl_Position = u_ViewProjection * vec4(worldPos, 1.0);
}

#type fragment
#version 330 core

layout(location = 0) out vec4 color;
layout(location = 1) out vec4 BrightColor; // Lesson 14 MRT bright extract

in vec2 v_TexCoord;
in vec4 v_Color;

void main()
{
    // Soft disc, no texture needed: radial falloff from the quad centre.
    // A hard-edged quad reads as "sprite"; a falloff reads as "glow" or
    // "puff" depending on blend mode. Squaring the smoothstep keeps the
    // core bright and the rim truly gone.
    float d = length(v_TexCoord - vec2(0.5)) * 2.0; // 0 centre, 1 rim
    float falloff = smoothstep(1.0, 0.0, d);
    falloff *= falloff;

    vec4 result = vec4(v_Color.rgb, v_Color.a * falloff);
    if (result.a < 0.003)
        discard; // rim pixels: don't pay blend/fill for invisibility

    color = result;

    // Same soft-knee bright extract as Lit_PBR (threshold 1.0), scaled
    // by alpha so a faded ember stops feeding the bloom chain.
    float luma = dot(result.rgb, vec3(0.2126, 0.7152, 0.0722));
    float rq = clamp(luma - 0.5, 0.0, 1.0);
    rq = rq * rq / 2.0001;
    float contribution = max(rq, luma - 1.0) / max(luma, 0.0001);
    BrightColor = vec4(result.rgb * contribution * result.a, 1.0);
}
