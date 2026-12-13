#version 450
#extension GL_EXT_multiview : require
#extension GL_EXT_nonuniform_qualifier : require

#define RW_STATIC_ARRAY_CROSS 1
#include "rw_common.glsl"

// Guaranteed opaque static world path: no discard -> hardware Early-Z / Adreno LRZ.
layout(early_fragment_tests) in;

layout(set = 1, binding = 0) uniform sampler2D bindlessTextures[];

layout(location = 0) in mediump vec4 fragColour;
layout(location = 1) in vec2 fragTexCoord;
layout(location = 2) in mediump vec2 fragFog;
layout(location = 3) flat in uvec2 fragTexSlots;
layout(location = 4) in vec2 fragTexCoord1;

layout(location = 0) out mediump vec4 outColour;
layout(location = 1) out mediump vec2 outDynamicMotion;

void main()
{
	mediump vec4 texColour = texture(bindlessTextures[nonuniformEXT(fragTexSlots.x)], fragTexCoord);
	mediump vec4 colour = fragColour * texColour;

	// Optional Original Xbox MatFX::DUAL lightmap (slot 0 = unused).
	if(fragTexSlots.y != 0u){
		mediump vec3 lightmap = texture(bindlessTextures[nonuniformEXT(fragTexSlots.y)], fragTexCoord1).rgb;
		colour.rgb *= 1.0 + scene.neoParams.x * (2.0 * lightmap - 1.0);
	}

	mediump vec3 fogTarget = mix(scene.fogColour.rgb, scene.skyColour.rgb, fragFog.y);
	colour.rgb = mix(fogTarget, colour.rgb, fragFog.x);
	outColour = colour;
	outDynamicMotion = vec2(0.0);
}
