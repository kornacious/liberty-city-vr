#version 450
#extension GL_EXT_multiview : require

#define RW_STATIC_ARRAY_CROSS 1
#include "rw_common.glsl"

// Bindless Multi-Draw Indirect static world vertex shader.
// Stream 0 (binding 0): Position-only (12 B) for Adreno hardware binning.
// Stream 1 (binding 1): Packed attributes (20 B: SNORM8 normal, UNORM8 color,
//                       FP32 UV0, FP16 UV1).
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inColour;
layout(location = 3) in vec2 inTexCoord;
layout(location = 8) in vec2 inTexCoord1;

struct BindlessDrawData {
	mat4 model;
	vec4 materialColour;
	vec4 ambientLight;
	vec4 lightDirColour;
	vec2 surfaceProps;
	uint baseTexSlot;
	uint dualTexSlot;
};

layout(set = 2, binding = 0, std430) readonly buffer BindlessDrawTable {
	BindlessDrawData draws[];
} drawTable;

layout(location = 0) out mediump vec4 fragColour;
layout(location = 1) out vec2 fragTexCoord;
layout(location = 2) out mediump vec2 fragFog;
layout(location = 3) flat out uvec2 fragTexSlots;
layout(location = 4) out vec2 fragTexCoord1;

void main()
{
	BindlessDrawData d = drawTable.draws[uint(gl_InstanceIndex)];
	mat4 model = d.model;
	model[0].w = 0.0;
	model[1].w = 0.0;
	model[2].w = 0.0;
	model[3].w = 1.0;

	vec4 world = model * vec4(inPosition, 1.0);
	gl_Position = scene.viewProj[gl_ViewIndex] * world;

	mediump vec3 normal = normalize(mat3(model) * inNormal);
	mediump vec3 colour = inColour.rgb + d.ambientLight.rgb * d.surfaceProps.x;
	mediump vec4 dirColour = unpackUnorm4x8(floatBitsToUint(d.lightDirColour.w));
	colour += dirColour.rgb *
	          max(dot(normal, -d.lightDirColour.xyz), 0.0) *
	          d.surfaceProps.y;

	fragColour = vec4(clamp(colour, 0.0, 1.0), inColour.a) * d.materialColour;
	fragTexCoord = inTexCoord;
	fragTexCoord1 = inTexCoord1;
	fragTexSlots = uvec2(d.baseTexSlot, d.dualTexSlot);

	vec3 viewOffset = world.xyz - scene.im2dParams.yzw;
	float fogDistance = length(viewOffset);
	float fogFactor = (scene.fogParams.w * float(int(d.ambientLight.w) & 1)) > 0.5 ?
		clamp((scene.fogParams.y - fogDistance) * scene.fogParams.z, 0.0, 1.0) :
		1.0;
	float elevation = fogDistance > 1e-4 ? (viewOffset.y / fogDistance) : 0.0;
	float skyBlend = clamp(elevation * 4.0 + 0.1, 0.0, 1.0);
	fragFog = vec2(fogFactor, skyBlend);
}
