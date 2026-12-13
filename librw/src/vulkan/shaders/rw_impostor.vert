#version 450
#extension GL_EXT_multiview : enable
#extension GL_GOOGLE_include_directive : enable

#include "rw_common.glsl"

// Instanced octahedral foliage impostor vertex shader (2 triangles / tree).
// Each instance supplies play-space billboard center, half-extents, tint,
// and atlas grid dimension; the shader computes the hemisphere octahedral
// cell UV from the viewer-to-impostor direction in stereo multiview.
layout(location = 0) in vec4 inCenterAndHalfW;   // xyz = play-space center, w = halfWidth
layout(location = 1) in vec4 inHalfHAndParams;   // x = halfHeight, y = gridDim, z = atlasLayer, w = unused
layout(location = 2) in vec4 inTint;             // rgba vertex/ambient lighting tint

layout(location = 0) out mediump vec2 fragUV;
layout(location = 1) out mediump vec4 fragColor;
layout(location = 2) out mediump float fragFog;

const vec2 kQuadCorners[6] = vec2[6](
	vec2(-1.0, -1.0),
	vec2( 1.0, -1.0),
	vec2( 1.0,  1.0),
	vec2(-1.0, -1.0),
	vec2( 1.0,  1.0),
	vec2(-1.0,  1.0)
);

vec2 encodeHemiOctahedron(vec3 dir)
{
	vec3 d = normalize(dir);
	// Play space is Y-up; map upper hemisphere Y >= 0 onto [0, 1]^2
	float y = max(d.y, 0.0);
	float l1 = abs(d.x) + abs(d.z) + y;
	vec2 p = l1 > 1e-5 ? (vec2(d.x, d.z) / l1) : vec2(0.0);
	vec2 oct = vec2(p.x + p.y, p.x - p.y);
	return clamp(oct * 0.5 + 0.5, 0.0, 1.0);
}

void main()
{
	vec2 corner = kQuadCorners[gl_VertexIndex % 6];
	vec3 center = inCenterAndHalfW.xyz;
	float halfW = inCenterAndHalfW.w;
	float halfH = inHalfHAndParams.x;
	float gridDim = max(inHalfHAndParams.y, 1.0);

	vec3 toEye = scene.im2dParams.yzw - center;
	float dist = length(toEye);
	vec3 viewDir = dist > 1e-4 ? (toEye / dist) : vec3(0.0, 0.0, 1.0);

	// Cylindrical upright billboard basis in Y-up play space
	vec3 up = vec3(0.0, 1.0, 0.0);
	vec3 right = normalize(cross(up, viewDir));
	if(dot(right, right) < 1e-5)
		right = vec3(1.0, 0.0, 0.0);
	vec3 billUp = cross(viewDir, right);

	vec3 playPos = center + right * (corner.x * halfW) + billUp * (corner.y * halfH);
	gl_Position = scene.viewProj[gl_ViewIndex] * vec4(playPos, 1.0);

	vec2 octUV = encodeHemiOctahedron(viewDir);
	vec2 cell = floor(octUV * (gridDim - 1.0) + 0.5);
	float cellScale = 1.0 / gridDim;
	vec2 localUV = vec2(corner.x * 0.5 + 0.5, 0.5 - corner.y * 0.5);
	fragUV = (cell + clamp(localUV, 0.002, 0.998)) * cellScale;
	fragColor = inTint;

	float fogFactor = 0.0;
	if(scene.fogParams.w > 0.5)
		fogFactor = clamp((dist - scene.fogParams.x) * scene.fogParams.z, 0.0, 1.0);
	fragFog = fogFactor;
}
