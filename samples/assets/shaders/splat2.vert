#version 460

#extension GL_ARB_separate_shader_objects : enable
#extension GL_ARB_shading_language_420pack : enable
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_float16 : require

#include "splat.h"

// Buffer Bindings
layout (binding = 0) uniform FrameConstants
{
    mat4 view;
    mat4 proj;
    vec4 cameraPos;
    vec4 viewport;
} fc;

layout (std430, binding = 1) readonly buffer SplatBuffer
{
  SplatInstance splats[];
} splatBuffer;

layout (std430, binding = 2) readonly buffer ProjBuffer
{
  SplatProjection projections[];
} projBuffer;

// Vertex Bindings
layout(location = 0) in vec2 inVertPos;
layout(location = 1) in uint inSplatIndex;

layout (location = 0) out vec2 outCoord;
layout (location = 1) out vec3 outColor;
layout (location = 2) out float outOpacity;

void main()
{
    SplatInstance s = splatBuffer.splats[inSplatIndex];
  
    vec3 pos = floatToVec3(s.position);
    vec4 centreClip = fc.proj * fc.view * vec4(pos, 1.0);
    vec3 ndc = centreClip.xyz / centreClip.w;

    outCoord = inVertPos;

    if (centreClip.w <= 0.0 ||
        fc.viewport.x <= 0.0 || fc.viewport.y <= 0.0)
    {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        outColor = vec3(0.0);
        outOpacity = 0.0;
        return;
    }

	SplatProjection p = projBuffer.projections[inSplatIndex];

    vec2 pixelOffset = inVertPos.x * p.axis1 + inVertPos.y * p.axis2;
    vec2 ndcOffset = pixelOffset / (fc.viewport.xy * 0.5);
	outColor = p.color;
	outOpacity = p.opacity;

    gl_Position = vec4(ndc.xy + ndcOffset, ndc.z, 1.0);
}
