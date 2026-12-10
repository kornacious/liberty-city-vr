#version 450
#extension GL_EXT_multiview : require

#ifndef RW_SW_MSAA
#define RW_SW_MSAA 0
#endif

#if RW_SW_MSAA
layout(set = 0, binding = 0) uniform sampler2DMSArray sceneDepth;
#else
layout(set = 0, binding = 0) uniform sampler2DArray sceneDepth;
#endif

layout(push_constant) uniform DepthCopyPush {
	ivec4 dims; // xy = sceneWidth/Height, zw = targetWidth/Height
} pc;

void main()
{
	vec2 dstSize = max(vec2(pc.dims.zw), vec2(1.0));
	vec2 uv = gl_FragCoord.xy / dstSize;
#if RW_SW_MSAA
	ivec2 px = clamp(ivec2(uv * vec2(pc.dims.xy)), ivec2(0), max(pc.dims.xy - ivec2(1), ivec2(0)));
	gl_FragDepth = texelFetch(sceneDepth, ivec3(px, int(gl_ViewIndex)), 0).r;
#else
	gl_FragDepth = texture(sceneDepth, vec3(uv, float(gl_ViewIndex))).r;
#endif
}
