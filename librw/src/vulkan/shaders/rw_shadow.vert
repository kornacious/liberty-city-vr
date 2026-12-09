#version 450

// Depth-only directional sun shadow caster pass for optional PCVR sun shadows.
// Binds the standard WorldVertex VBO at location 0 (position only) and pushes
// the pre-multiplied light-space MVP matrix (64 bytes).

layout(push_constant) uniform ShadowPush {
	mat4 lightMvp;
} shadowPush;

layout(location = 0) in vec3 inPosition;

void main()
{
	gl_Position = shadowPush.lightMvp * vec4(inPosition, 1.0);
}
