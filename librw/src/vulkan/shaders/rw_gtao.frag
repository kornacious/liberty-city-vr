#version 450
#extension GL_EXT_multiview : require

// Lightweight half-res horizon-based ambient occlusion (GTAO) for PCVR stereo grounding.
layout(set = 0, binding = 0) uniform sampler2DArray halfDepth;

layout(push_constant) uniform GtaoPush {
	// xy = invSize, z = radiusMeters, w = nearZ
	vec4 params;
	// Per-eye asymmetric perspective unprojection:
	// xy = (1/P00, 1/P11), zw = (P20/P00, P21/P11)
	vec4 projScaleOffset[2];
	// x = P22, y = P32 (so linearZ = P32 / (depth + P22) or from standard Vulkan proj)
	vec4 depthUnproj[2];
} push;

layout(location = 0) out float outAo;

float SampleDepth(vec2 uv)
{
	return textureLod(halfDepth, vec3(clamp(uv, vec2(0.001), vec2(0.999)), float(gl_ViewIndex)), 0.0).r;
}

vec3 ReconstructViewPos(vec2 uv, float depth)
{
	vec2 ndc = uv * 2.0 - 1.0;
	vec4 ps = push.projScaleOffset[gl_ViewIndex];
	vec4 du = push.depthUnproj[gl_ViewIndex];
	// Vulkan projection: z_clip = P22 * z_view + P32, w_clip = -z_view => depth = -P22 - P32 / z_view
	// Therefore z_view = -P32 / (depth + P22) (negative in front of eye).
	float denom = depth + du.x;
	float zView = (abs(denom) > 1e-6) ? (-du.y / denom) : -1000.0;
	zView = min(zView, -0.05);
	float xView = (ndc.x * ps.x + ps.z) * (-zView);
	float yView = (ndc.y * ps.y + ps.w) * (-zView);
	return vec3(xView, yView, zView);
}

void main()
{
	vec2 uv = gl_FragCoord.xy * push.params.xy;
	float depth = SampleDepth(uv);
	if(depth >= 0.9995 || depth <= 0.0001){
		outAo = 1.0;
		return;
	}

	vec3 pos = ReconstructViewPos(uv, depth);
	float dist = -pos.z;
	if(dist > 85.0){
		outAo = 1.0;
		return;
	}

	// Reconstruct view-space normal using minimum-delta neighbor to avoid edge halos.
	vec2 px = push.params.xy;
	vec3 pR = ReconstructViewPos(uv + vec2(px.x, 0.0), SampleDepth(uv + vec2(px.x, 0.0)));
	vec3 pL = ReconstructViewPos(uv - vec2(px.x, 0.0), SampleDepth(uv - vec2(px.x, 0.0)));
	vec3 pU = ReconstructViewPos(uv - vec2(0.0, px.y), SampleDepth(uv - vec2(0.0, px.y)));
	vec3 pD = ReconstructViewPos(uv + vec2(0.0, px.y), SampleDepth(uv + vec2(0.0, px.y)));
	vec3 dX = (abs(pR.z - pos.z) < abs(pL.z - pos.z)) ? (pR - pos) : (pos - pL);
	vec3 dY = (abs(pD.z - pos.z) < abs(pU.z - pos.z)) ? (pD - pos) : (pos - pU);
	vec3 n = normalize(cross(dX, dY));
	vec3 viewDir = normalize(-pos);
	if(dot(n, viewDir) < 0.0)
		n = -n;

	float radius = push.params.z;
	float screenRadius = clamp((radius / max(dist, 0.35)) * 0.45, px.x * 2.5, 0.065);
	float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
	float baseAngle = noise * 3.14159265;

	float occ = 0.0;
	const int kDirs = 4;
	const int kSteps = 3;
	for(int d = 0; d < kDirs; ++d){
		float ang = baseAngle + (float(d) * (3.14159265 / float(kDirs)));
		vec2 dir = vec2(cos(ang), sin(ang));
		float maxHPos = 0.0;
		float maxHNeg = 0.0;
		for(int s = 1; s <= kSteps; ++s){
			float frac = (float(s) - 0.35 + 0.35 * noise) / float(kSteps);
			vec2 off = dir * (screenRadius * frac);

			vec2 uvP = uv + off;
			float dP = SampleDepth(uvP);
			if(dP < 0.9995){
				vec3 vP = ReconstructViewPos(uvP, dP) - pos;
				float len2 = dot(vP, vP);
				if(len2 > 1e-4 && len2 < radius * radius * 2.25){
					float falloff = clamp(1.0 - sqrt(len2) / (radius * 1.5), 0.0, 1.0);
					float ndot = dot(n, vP * inversesqrt(len2)) - 0.12;
					maxHPos = max(maxHPos, max(ndot, 0.0) * falloff);
				}
			}

			vec2 uvN = uv - off;
			float dN = SampleDepth(uvN);
			if(dN < 0.9995){
				vec3 vN = ReconstructViewPos(uvN, dN) - pos;
				float len2 = dot(vN, vN);
				if(len2 > 1e-4 && len2 < radius * radius * 2.25){
					float falloff = clamp(1.0 - sqrt(len2) / (radius * 1.5), 0.0, 1.0);
					float ndot = dot(n, vN * inversesqrt(len2)) - 0.12;
					maxHNeg = max(maxHNeg, max(ndot, 0.0) * falloff);
				}
			}
		}
		occ += (maxHPos + maxHNeg) * 0.5;
	}
	float ao = clamp(1.0 - (occ / float(kDirs)) * 1.35, 0.25, 1.0);
	float distFade = 1.0 - smoothstep(55.0, 85.0, dist);
	outAo = mix(1.0, ao, distFade);
}
