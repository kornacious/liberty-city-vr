#version 450
#extension GL_EXT_multiview : require

layout(location = 0) in vec2 inPos;
layout(location = 1) in float inEye;

// Per-eye projection scale/offset mapping view-space z=-1 tangent coords (x, y)
// into Vulkan clip space:
//   xy = (2 / (tanR - tanL), 2 / (tanB - tanT))
//   zw = (-(tanR + tanL) / (tanR - tanL), -(tanT + tanB) / (tanB - tanT))
layout(push_constant) uniform VisMaskPush {
	vec4 scaleOffset[2];
} pc;

void main()
{
	if(int(inEye + 0.5) != gl_ViewIndex){
		// Collapse other eye's hidden-area triangles outside the clip volume.
		gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
		return;
	}
	vec4 so = pc.scaleOffset[gl_ViewIndex];
	gl_Position = vec4(inPos.x * so.x + so.z, inPos.y * so.y + so.w, 0.0, 1.0);
}
