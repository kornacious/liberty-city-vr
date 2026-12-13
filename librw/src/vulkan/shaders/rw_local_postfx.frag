#version 450
#extension GL_EXT_multiview : require
precision mediump float;

// In-pass GMEM pixel-local PostFX blend overlay (colour filter gain, comfort
// vignette, and screen fade) used when rendering directly to the OpenXR
// swapchain (1x/2x/4x MSAA) without a separate PostFX render pass or DRAM
// round-trip.
layout(push_constant) uniform LocalPostFxPush {
	highp vec4 colour;  // rgb = mul gain or additive fade, a = comfort vignette strength
	highp vec4 sizeInv; // xy = 1.0 / sceneSize
} localFx;

layout(location = 0) out mediump vec4 outColour;

void main()
{
	mediump vec3 rgb = localFx.colour.rgb;
	if(localFx.colour.a > 0.001){
		highp vec2 uv = gl_FragCoord.xy * localFx.sizeInv.xy;
		mediump vec2 d = (uv - vec2(0.5)) * 2.0;
		mediump float r = length(d);
		mediump float s = clamp(localFx.colour.a, 0.0, 1.0);
		mediump float inner = mix(1.02, 0.36, s);
		mediump float outer = mix(1.40, 0.72, s);
		mediump float vig = 1.0 - smoothstep(inner, outer, r) * mix(0.0, 0.96, s);
		rgb *= vig;
	}
	outColour = vec4(rgb, 1.0);
}
