#version 450
#extension GL_EXT_multiview : require

// Dual-filter 13-tap Karis-averaged HDR bloom downsample (PCVR 5-mip pyramid).
layout(set = 0, binding = 0) uniform sampler2DArray srcTex;

layout(push_constant) uniform BloomDownPush {
	vec4 params; // xy = invSrcSize, z = threshold, w = isFirstPass (>0.5)
} push;

layout(location = 0) out vec4 outColour;

float KarisWeight(vec3 c)
{
	float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
	return 1.0 / (1.0 + luma);
}

vec3 SoftThreshold(vec3 c, float threshold)
{
	// Tight soft knee above SDR diffuse white so normal world geometry, menus,
	// and the LovePad screen stay clean while HDR lights/coronas/emissives glow.
	float knee = 0.15;
	float br = max(c.r, max(c.g, c.b));
	float rq = clamp(br - threshold + knee, 0.0, 2.0 * knee);
	rq = (rq * rq) / (4.0 * knee + 1e-4);
	float weight = max(rq, br - threshold) / max(br, 1e-4);
	return clamp(c * weight, vec3(0.0), vec3(6.0));
}

vec3 SampleSrc(vec2 uv)
{
	vec3 c = textureLod(srcTex, vec3(clamp(uv, vec2(0.001), vec2(0.999)), float(gl_ViewIndex)), 0.0).rgb;
	if(push.params.w > 0.5)
		c = SoftThreshold(c, push.params.z);
	return c;
}

void main()
{
	vec2 srcTexSize = max(vec2(textureSize(srcTex, 0).xy), vec2(1.0));
	vec2 uv = (gl_FragCoord.xy * 2.0) / srcTexSize;
	vec2 d = 1.0 / srcTexSize;

	vec3 a = SampleSrc(uv + vec2(-2.0 * d.x, -2.0 * d.y));
	vec3 b = SampleSrc(uv + vec2( 0.0,       -2.0 * d.y));
	vec3 c = SampleSrc(uv + vec2( 2.0 * d.x, -2.0 * d.y));
	vec3 d1 = SampleSrc(uv + vec2(-2.0 * d.x, 0.0));
	vec3 e = SampleSrc(uv);
	vec3 f = SampleSrc(uv + vec2( 2.0 * d.x,  0.0));
	vec3 g = SampleSrc(uv + vec2(-2.0 * d.x,  2.0 * d.y));
	vec3 h = SampleSrc(uv + vec2( 0.0,        2.0 * d.y));
	vec3 i = SampleSrc(uv + vec2( 2.0 * d.x,  2.0 * d.y));
	vec3 j = SampleSrc(uv + vec2(-d.x, -d.y));
	vec3 k = SampleSrc(uv + vec2( d.x, -d.y));
	vec3 l = SampleSrc(uv + vec2(-d.x,  d.y));
	vec3 m = SampleSrc(uv + vec2( d.x,  d.y));

	if(push.params.w > 0.5){
		// Karis average prevents single-pixel specular fireflies from shimmering in stereo VR.
		vec3 g0 = (a + b + d1 + e) * 0.25;
		vec3 g1 = (b + c + e + f) * 0.25;
		vec3 g2 = (d1 + e + g + h) * 0.25;
		vec3 g3 = (e + f + h + i) * 0.25;
		vec3 g4 = (j + k + l + m) * 0.25;
		float w0 = KarisWeight(g0) * 0.125;
		float w1 = KarisWeight(g1) * 0.125;
		float w2 = KarisWeight(g2) * 0.125;
		float w3 = KarisWeight(g3) * 0.125;
		float w4 = KarisWeight(g4) * 0.5;
		vec3 sum = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) / max(w0 + w1 + w2 + w3 + w4, 1e-4);
		outColour = vec4(sum, 1.0);
	}else{
		vec3 sum = e * 0.125
			+ (a + c + g + i) * 0.03125
			+ (b + d1 + f + h) * 0.0625
			+ (j + k + l + m) * 0.125;
		outColour = vec4(sum, 1.0);
	}
}
