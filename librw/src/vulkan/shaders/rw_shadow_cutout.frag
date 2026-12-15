#version 450

layout(push_constant) uniform ShadowCutoutPush {
	mat4 lightMvp;
	vec4 alphaParams; // x = alphaRef
} shadowPush;

layout(set = 0, binding = 0) uniform sampler2D diffuseTex;

layout(location = 0) in vec2 fragTexCoord;

void main()
{
	float a = texture(diffuseTex, fragTexCoord).a;
	if(a < shadowPush.alphaParams.x)
		discard;
}
