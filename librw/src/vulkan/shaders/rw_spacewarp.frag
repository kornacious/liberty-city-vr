#version 450
#extension GL_EXT_multiview : require

// Quarter-resolution multiview pass for OpenXR XR_FB_space_warp.
// Samples the completed Scene depth buffer, writes gl_FragDepth into the
// AppSW depth swapchain, and reconstructs per-pixel NDC motion vectors into
// the RGBA16F AppSW motion-vector swapchain.
//
// Pixels within params.x meters (player body/hands/weapon on foot, or the
// driven vehicle cabin/hood while driving) use play-space reprojection so they
// move smoothly with the player instead of smearing against the moving world.

#ifndef RW_SW_MSAA
#define RW_SW_MSAA 0
#endif

#if RW_SW_MSAA
layout(set = 0, binding = 0) uniform sampler2DMSArray sceneDepth;
#else
layout(set = 0, binding = 0) uniform sampler2DArray sceneDepth;
#endif

layout(set = 0, binding = 1) uniform SpaceWarpUniform {
	mat4 clipToPrevClip[2];
	mat4 clipToPrevPlayClip[2];
	ivec4 dims;   // xy = sceneWidth/Height, zw = swWidth/Height
	ivec4 flags;  // x = historyValid, y = hasDynamicMotion
	vec4 params;  // x = playSpaceRadius (m), y = nearZ (m)
} sw;

layout(set = 0, binding = 2) uniform sampler2DArray sceneMotion;

layout(location = 0) out mediump vec4 outMotion;

void main()
{
	vec2 swSize = max(vec2(sw.dims.zw), vec2(1.0));
	vec2 uv = gl_FragCoord.xy / swSize;
#if RW_SW_MSAA
	ivec2 px = clamp(ivec2(uv * vec2(sw.dims.xy)), ivec2(0), max(sw.dims.xy - ivec2(1), ivec2(0)));
	float depth = texelFetch(sceneDepth, ivec3(px, int(gl_ViewIndex)), 0).r;
#else
	float depth = texture(sceneDepth, vec3(uv, float(gl_ViewIndex))).r;
#endif
	gl_FragDepth = depth;

	if(sw.flags.x == 0){
		outMotion = vec4(0.0);
		return;
	}

	vec3 currNdc = vec3(uv * 2.0 - 1.0, depth);
	// Sky/horizon pixels (depth >= 0.99999) lie at infinity; reproject through
	// clipToPrevClip (w=0 after inv(P_inf) cancels translation while preserving
	// both head rotation and smooth stick/car turning) so fast turns never tear.
	const bool isSky = depth >= 0.99999;
	float zView = isSky ? 1e6 : (sw.params.y / max(1.0 - depth, 1e-6));
	vec4 sampleNdc = isSky ? vec4(currNdc.xy, 1.0, 1.0) : vec4(currNdc, 1.0);
	mat4 reproject = (!isSky && zView < sw.params.x) ?
		sw.clipToPrevPlayClip[gl_ViewIndex] :
		sw.clipToPrevClip[gl_ViewIndex];
	vec4 prevClip = reproject * sampleNdc;
	if(abs(prevClip.w) < 1e-5){
		outMotion = vec4(0.0);
		return;
	}
	vec3 prevNdc = prevClip.xyz / prevClip.w;
	vec3 motion = currNdc - prevNdc;
	if(isSky)
		motion.z = 0.0;
	// Meta OpenXR XR_FB_space_warp expects Y-up NDC motion vectors even on
	// Vulkan (whose clip-space Y grows downward).
	motion.y = -motion.y;
	// Override XY with per-object dynamic motion vectors (vehicles/peds) when
	// the scene pass rendered them into the compact 8x-scaled motion attachment.
	if(!isSky && sw.flags.y != 0 && zView >= sw.params.x){
		mediump vec2 dynNdc = texture(sceneMotion, vec3(uv, float(gl_ViewIndex))).rg * 0.125;
		if(dot(dynNdc, dynNdc) > 1e-8)
			motion.xy = vec2(dynNdc.x, -dynNdc.y);
	}
	if(any(isnan(motion)) || any(isinf(motion)))
		motion = vec3(0.0);
	outMotion = vec4(clamp(motion, vec3(-2.0), vec3(2.0)), 0.0);
}
