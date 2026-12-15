#version 450
#extension GL_EXT_multiview : require

// 9-tap tent filter additive HDR bloom upsample (PCVR 5-mip pyramid).
layout(set = 0, binding = 0) uniform sampler2DArray srcTex;

layout(push_constant) uniform BloomUpPush {
	vec4 params; // xy = invDstSize, z = filterRadius, w = mipWeight
} push;

layout(location = 0) out vec4 outColour;

vec3 SampleSrc(vec2 uv)
{
	return textureLod(srcTex, vec3(clamp(uv, vec2(0.001), vec2(0.999)), float(gl_ViewIndex)), 0.0).rgb;
}

void main()
{
	vec2 uv = gl_FragCoord.xy * push.params.xy;
	vec2 d = push.params.xy * push.params.z;

	vec3 c = SampleSrc(uv) * 4.0;
	c += (SampleSrc(uv + vec2(-d.x, 0.0)) + SampleSrc(uv + vec2(d.x, 0.0)) +
	      SampleSrc(uv + vec2(0.0, -d.y)) + SampleSrc(uv + vec2(0.0, d.y))) * 2.0;
	c += SampleSrc(uv + vec2(-d.x, -d.y)) + SampleSrc(uv + vec2(d.x, -d.y)) +
	     SampleSrc(uv + vec2(-d.x,  d.y)) + SampleSrc(uv + vec2(d.x,  d.y));
	float weight = push.params.w > 0.0 ? push.params.w : 0.55;
	outColour = vec4(c * (weight / 16.0), 1.0);
}
