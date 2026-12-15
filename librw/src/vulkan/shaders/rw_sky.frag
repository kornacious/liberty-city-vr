#version 450
#extension GL_EXT_multiview : require

// 360-degree VR horizon sky dome gradient replacing flat solid clearColour.
// Interpolates projective near/far world points from rw_sky.vert (automatically
// tracking late-latched SceneData::viewProj with zero per-fragment matrix inverse).
#define RW_STATIC_ARRAY_CROSS 1
#include "rw_common.glsl"

layout(location = 0) in vec4 fragNear;
layout(location = 1) in vec4 fragFar;

layout(location = 0) out mediump vec4 outColour;
layout(location = 1) out mediump vec2 outDynamicMotion;

mediump vec3 UnpackSunColour(float packed)
{
	uint bits = floatBitsToUint(packed);
	return vec3(
		float(bits & 0xFFu),
		float((bits >> 8u) & 0xFFu),
		float((bits >> 16u) & 0xFFu)
	) / 255.0;
}

void main()
{
	vec3 nearPos = fragNear.xyz / (abs(fragNear.w) > 1e-5 ? fragNear.w : 1.0);
	vec3 farPos  = fragFar.xyz  / (abs(fragFar.w)  > 1e-5 ? fragFar.w  : 1.0);
	mediump vec3 dir = normalize(farPos - nearPos);

	mediump vec3 zenith  = scene.skyColour.rgb;
	mediump vec3 horizon = scene.fogColour.rgb;
	mediump vec3 nadir   = mix(horizon * 0.45, zenith * 0.25, 0.5);

	mediump float y = clamp(dir.y, -1.0, 1.0);
	mediump vec3 sky = (y >= 0.0)
		? mix(horizon, zenith, pow(y, 0.55))
		: mix(horizon, nadir,  pow(-y, 0.65));

	mediump float sunLenSq = dot(scene.waterSun.xyz, scene.waterSun.xyz);
	if(sunLenSq > 0.01 && y > -0.1){
		mediump vec3 sunDir = scene.waterSun.xyz * inversesqrt(sunLenSq);
		mediump float align = max(dot(dir, sunDir), 0.0);
		mediump float halo = pow(align, 48.0) * 0.35 + pow(align, 8.0) * 0.08;
		mediump float horizonMask = smoothstep(-0.1, 0.15, y);
		sky += UnpackSunColour(scene.waterSun.w) * (halo * horizonMask);
	}

	outColour = vec4(sky, 1.0);
	outDynamicMotion = vec2(0.0);
}
