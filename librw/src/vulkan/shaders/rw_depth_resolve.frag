#version 450
#extension GL_EXT_multiview : require

#ifndef RW_SW_MSAA
#define RW_SW_MSAA 0
#endif

// Resolves full-res 1x or MSAA depth buffer into half-res R32_SFLOAT stereo array
// for both half-res GTAO and next-frame depth-raymarched SSR.
#if RW_SW_MSAA
layout(set = 0, binding = 0) uniform sampler2DMSArray sceneDepth;
#else
layout(set = 0, binding = 0) uniform sampler2DArray sceneDepth;
#endif

layout(push_constant) uniform DepthResolvePush {
	vec4 params; // xy = invDstSize, zw = srcSize
} push;

layout(location = 0) out float outDepth;

void main()
{
	ivec2 srcMax = ivec2(push.params.zw) - ivec2(1);
	ivec2 base = clamp(ivec2(gl_FragCoord.xy) * 2, ivec2(0), srcMax);
	ivec2 p1 = min(base + ivec2(1, 0), srcMax);
	ivec2 p2 = min(base + ivec2(0, 1), srcMax);
	ivec2 p3 = min(base + ivec2(1, 1), srcMax);
#if RW_SW_MSAA
	float d0 = texelFetch(sceneDepth, ivec3(base, int(gl_ViewIndex)), 0).r;
	float d1 = texelFetch(sceneDepth, ivec3(p1,   int(gl_ViewIndex)), 0).r;
	float d2 = texelFetch(sceneDepth, ivec3(p2,   int(gl_ViewIndex)), 0).r;
	float d3 = texelFetch(sceneDepth, ivec3(p3,   int(gl_ViewIndex)), 0).r;
#else
	float d0 = texelFetch(sceneDepth, ivec3(base, int(gl_ViewIndex)), 0).r;
	float d1 = texelFetch(sceneDepth, ivec3(p1,   int(gl_ViewIndex)), 0).r;
	float d2 = texelFetch(sceneDepth, ivec3(p2,   int(gl_ViewIndex)), 0).r;
	float d3 = texelFetch(sceneDepth, ivec3(p3,   int(gl_ViewIndex)), 0).r;
#endif
	// Nearest depth preserves sharp silhouettes for GTAO & SSR thickness checks.
	outDepth = min(min(d0, d1), min(d2, d3));
}
