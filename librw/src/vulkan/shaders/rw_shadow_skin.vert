#version 450

// Skinned ped shadow depth caster pass (uses Set 0 dynamic bone UBO for compact layout).
#define RW_MAX_BONES 64

layout(push_constant) uniform ShadowPush {
	mat4 lightMvp;
} shadowPush;

layout(set = 0, binding = 0) uniform BoneData {
	vec4 row[RW_MAX_BONES * 3];
} bones;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec4 inWeights;
layout(location = 2) in uvec4 inBoneIndices;

void main()
{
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
	gl_Position = shadowPush.lightMvp * skinned;
}
