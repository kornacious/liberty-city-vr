#version 450
#extension GL_GOOGLE_include_directive : enable

#include "rw_common.glsl"

layout(set = 1, binding = 0) uniform sampler2D impostorAtlas;

layout(location = 0) in mediump vec2 fragUV;
layout(location = 1) in mediump vec4 fragColor;
layout(location = 2) in mediump float fragFog;

layout(location = 0) out mediump vec4 outColor;

void main()
{
	mediump vec4 tex = texture(impostorAtlas, fragUV);
	if(tex.a < 0.35)
		discard;
	mediump vec3 lit = tex.rgb * fragColor.rgb;
	mediump vec3 fogCol = scene.fogColour.rgb;
	mediump vec3 finalRgb = mix(lit, fogCol, fragFog);
	outColor = vec4(finalRgb, 1.0);
}
