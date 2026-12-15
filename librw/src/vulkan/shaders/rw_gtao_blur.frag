#version 450
#extension GL_EXT_multiview : require

// Depth-aware 5-tap bilateral blur for half-res GTAO.
layout(set = 0, binding = 0) uniform sampler2DArray rawAo;
layout(set = 0, binding = 1) uniform sampler2DArray halfDepth;

layout(push_constant) uniform GtaoBlurPush {
	vec4 params; // xy = invSize, zw = unused
} push;

layout(location = 0) out float outAo;

void main()
{
	vec2 uv = gl_FragCoord.xy * push.params.xy;
	float layer = float(gl_ViewIndex);
	float cAo = textureLod(rawAo, vec3(uv, layer), 0.0).r;
	float cDepth = textureLod(halfDepth, vec3(uv, layer), 0.0).r;
	if(cDepth >= 0.9995){
		outAo = 1.0;
		return;
	}

	const vec2 offs[4] = vec2[4](
		vec2(-1.0,  0.0), vec2(1.0, 0.0),
		vec2( 0.0, -1.0), vec2(0.0, 1.0)
	);
	float sum = cAo * 2.0;
	float wSum = 2.0;
	for(int i = 0; i < 4; ++i){
		vec2 suv = clamp(uv + offs[i] * push.params.xy * 1.25, vec2(0.001), vec2(0.999));
		float sDepth = textureLod(halfDepth, vec3(suv, layer), 0.0).r;
		float sAo = textureLod(rawAo, vec3(suv, layer), 0.0).r;
		float w = exp(-abs(sDepth - cDepth) * 600.0);
		sum += sAo * w;
		wSum += w;
	}
	outAo = sum / max(wSum, 1e-4);
}
