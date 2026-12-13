#version 450
#extension GL_EXT_multiview : require

#include "rw_common.glsl"

// Skinned geometry: peds, and anything else driven by an HAnim hierarchy.
//
// Identical to rw_world.vert once the vertex has been posed, so it shares
// rw_world.frag. The bone matrices arrive in their own descriptor set rather
// than push constants -- 64 mat4 is 4 KB, far past the 128 byte push budget --
// and the set is a dynamic uniform buffer so a draw only costs an offset.

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inColour;
layout(location = 3) in vec2 inTexCoord;
layout(location = 4) in vec4 inWeights;
layout(location = 5) in uvec4 inBoneIndices;

layout(location = 0) out mediump vec4 fragColour;
layout(location = 1) out vec2 fragTexCoord;
layout(location = 2) out mediump vec2 fragFog;
layout(location = 3) flat out mediump vec2 fragDynamicMotion;
layout(location = 4) out vec3 fragWorldPos;
layout(location = 5) out mediump vec3 fragNormal;
layout(location = 6) out vec2 fragTexCoord1;

layout(set = 2, binding = 0) uniform BoneData {
	vec4 row[RW_MAX_BONES * 3];
} bones;

void main()
{
	// RenderWare normalises the four weights, and unused slots carry weight 0,
	// so accumulating all four unconditionally is correct and branch free.
	uint b0 = inBoneIndices.x * 3u;
	uint b1 = inBoneIndices.y * 3u;
	uint b2 = inBoneIndices.z * 3u;
	uint b3 = inBoneIndices.w * 3u;
	vec4 r0 = bones.row[b0]      * inWeights.x + bones.row[b1]      * inWeights.y +
	          bones.row[b2]      * inWeights.z + bones.row[b3]      * inWeights.w;
	vec4 r1 = bones.row[b0 + 1u] * inWeights.x + bones.row[b1 + 1u] * inWeights.y +
	          bones.row[b2 + 1u] * inWeights.z + bones.row[b3 + 1u] * inWeights.w;
	vec4 r2 = bones.row[b0 + 2u] * inWeights.x + bones.row[b1 + 2u] * inWeights.y +
	          bones.row[b2 + 2u] * inWeights.z + bones.row[b3 + 2u] * inWeights.w;

	vec4 pos4 = vec4(inPosition, 1.0);
	vec4 skinned = vec4(dot(r0, pos4), dot(r1, pos4), dot(r2, pos4), 1.0);
	mat4 model = RwModelMatrix();
	vec4 world = model * skinned;
	gl_Position = scene.viewProj[gl_ViewIndex] * world;
	vec4 rootMotion = RwRootScreenMotion();
	fragDynamicMotion = gl_ViewIndex == 0 ? rootMotion.xy : rootMotion.zw;

	// Same additive fixed-function sum as rw_world.vert; see the comment there.
	vec3 posedNormal = vec3(dot(r0.xyz, inNormal), dot(r1.xyz, inNormal), dot(r2.xyz, inNormal));
	mediump vec3 normal = normalize(mat3(model) * posedNormal);
	mediump vec3 colour = inColour.rgb + push.ambientLight.rgb * push.surfaceProps.x;
	mediump vec4 dirColour = unpackUnorm4x8(floatBitsToUint(push.lightDirColour.w));
	if(scene.neoControl.x>0.5 && (int(push.ambientLight.w)&8)!=0) dirColour.rgb=scene.neoDiffuse.rgb*scene.neoSpec.a;
	colour += dirColour.rgb *
	          max(dot(normal, -push.lightDirColour.xyz), 0.0) *
	          push.surfaceProps.y;

	if(scene.neoControl.x > 0.5 && (int(push.ambientLight.w) & 16) != 0){
		colour+=RwNeoRimLight(normal);
	}
	fragColour = vec4(clamp(colour, 0.0, 1.0), inColour.a) * push.materialColour;
    if(RW_VISUALIZATION != 0 && scene.debugVisualization.x==4.0) fragColour.rgb=inColour.rgb;
    if(RW_VISUALIZATION != 0 && scene.debugVisualization.x==6.0) fragColour.rgb=clamp(colour,0.0,1.0);
	fragTexCoord = inTexCoord;
	fragTexCoord1 = vec2(0.0);
	// For per-pixel dynamic lights and Neo fragment specular/gloss (bits 2-3).
	if(RW_WORLD_EFFECTS != 0 || (scene.neoControl.x > 0.5 && (int(push.ambientLight.w) & 12) != 0) || RW_VISUALIZATION != 0){
		fragWorldPos = world.xyz;
		fragNormal = normal;
	}

	// Fog by distance from the eye rather than by depth along the view axis.
	// Planar depth makes the fog a wall perpendicular to the gaze, and in a
	// headset that wall turns with the head: the mist appears to follow the
	// player instead of sitting still in the world.
	vec3 viewOffset = world.xyz - scene.im2dParams.yzw;
	float fogDistance = length(viewOffset);
	float fogFactor = (scene.fogParams.w * float(int(push.ambientLight.w) & 1)) > 0.5 ?
		clamp((scene.fogParams.y - fogDistance) * scene.fogParams.z, 0.0, 1.0) :
		1.0;
	float elevation = fogDistance > 1e-4 ? (viewOffset.y / fogDistance) : 0.0;
	float skyBlend = clamp(elevation * 4.0 + 0.1, 0.0, 1.0);
	fragFog = vec2(fogFactor, skyBlend);
}
