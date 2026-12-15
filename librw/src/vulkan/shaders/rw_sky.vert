#version 450
#extension GL_EXT_multiview : require

// Fullscreen triangle at far depth (z = 1.0) for the 360-degree VR horizon sky
// dome gradient. Computes inverse(scene.viewProj[gl_ViewIndex]) once per vertex
// (3 vertices per eye) so skybox automatically follows late-latched HMD poses!
#define RW_STATIC_ARRAY_CROSS 1
#include "rw_common.glsl"

layout(location = 0) out vec4 fragNear;
layout(location = 1) out vec4 fragFar;

void main()
{
	vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
	vec2 ndc = uv * 2.0 - 1.0;
	mat4 invVp = inverse(scene.viewProj[gl_ViewIndex]);
	fragNear = invVp * vec4(ndc, 0.0, 1.0);
	fragFar  = invVp * vec4(ndc, 0.5, 1.0);
	gl_Position = vec4(ndc, 1.0, 1.0);
}
