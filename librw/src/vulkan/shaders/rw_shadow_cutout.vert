#version 450

// Alpha-cutout shadow depth caster pass (foliage, fences, grates).
layout(push_constant) uniform ShadowCutoutPush {
	mat4 lightMvp;
	vec4 alphaParams; // x = alphaRef
} shadowPush;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inTexCoord;

layout(location = 0) out vec2 fragTexCoord;

void main()
{
	fragTexCoord = inTexCoord;
	gl_Position = shadowPush.lightMvp * vec4(inPosition, 1.0);
}
