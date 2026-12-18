#version 450
precision highp int;
precision highp float;

#include "rw_common.glsl"
#ifdef RW_WORLD_EARLY_DEPTH
layout(early_fragment_tests) in;
#endif
#ifndef RW_NEO_RESOURCES
#define RW_NEO_RESOURCES 0
#endif
#if RW_NEO_RESOURCES
layout(set=4,binding=0) uniform sampler2D neoLightmap;
layout(set=5,binding=0) uniform sampler2D neoGlossTexture;
layout(location=6) in vec2 fragTexCoord1;
#elif defined(RW_STATIC_ARRAY_DUAL)
layout(set=4,binding=0) uniform sampler2D neoLightmap;
layout(location=6) in vec2 fragTexCoord1;
#endif

// Alpha test is a specialisation constant rather than a uniform branch. On a
// tiler a discard in the shader disables early-Z for the whole draw, so the
// opaque world pass must compile to a variant that contains no discard at all.
layout(constant_id = 0) const int RW_ALPHA_TEST = 0;

#ifdef RW_STATIC_ARRAY
layout(set = 1, binding = 0) uniform sampler2DArray diffuseTexture;
layout(location = 7) flat in uint fragTextureLayer;
#else
layout(set = 1, binding = 0) uniform sampler2D diffuseTexture;
#endif
#ifndef RW_WORLD_EFFECTS_RESOURCES
#define RW_WORLD_EFFECTS_RESOURCES 1
#endif
// The baseline module has no set 3 interface, even before specialization.
// Capture tools otherwise report these declarations as unbound when effects
// are OFF, despite specialization removing every access to them.
#if RW_WORLD_EFFECTS_RESOURCES
// The shared vehicle env-map art -- the streak texture the DFF materials
// reference -- bound once per frame; white when no vehicle has drawn yet.
layout(set = 3, binding = 0) uniform sampler2D envTexture;
// The previous frame's scene colour. The reflection block reprojects the
// reflected ray into it, so a car body shows the buildings, lamps and neon
// that actually stand around it -- the part of "looks like metal" a canned
// texture cannot provide.
layout(set = 3, binding = 1) uniform sampler2DArray envScene;
// The generated water wave normal map; see createWaterNormalTexture.
layout(set = 3, binding = 2) uniform sampler2D waterNormals;
// Optional directional sun shadow map (2D array: 1 layer mobile, 3 layers PCVR CSM).
layout(set = 3, binding = 3) uniform sampler2DArrayShadow sunShadowMap;
// Previous frame's half-res resolved depth for PCVR depth-raymarched SSR.
layout(set = 3, binding = 4) uniform sampler2DArray envDepth;
#endif

layout(location = 0) in mediump vec4 fragColour;
layout(location = 1) in vec2 fragTexCoord;
layout(location = 2) in mediump vec2 fragFog;
layout(location = 3) flat in mediump vec2 fragDynamicMotion;
layout(location = 4) in vec3 fragWorldPos;
layout(location = 5) in mediump vec3 fragNormal;

layout(location = 0) out mediump vec4 outColour;
layout(location = 1) out mediump vec2 outDynamicMotion;

#if RW_WORLD_EFFECTS_RESOURCES
// How much of the previous-frame lookup at this clip position survives:
// nothing behind or hugging the camera, and a soft ramp toward the frame
// edge so a turning head sweeps a fade instead of a hard border.
float ReflectionFade(vec4 clip)
{
	if(clip.w <= 0.1)
		return 0.0;
	vec2 ndc = clip.xy/clip.w;
	return clamp((1.0 - max(abs(ndc.x), abs(ndc.y)))*3.0, 0.0, 1.0)*
	       clamp(clip.w*0.5, 0.0, 1.0);
}

// True when the interface drew into this cell of the sampled frame. A help
// box is head-locked; mirrored, it would slide across the body with every
// head turn and read as the reflection wobbling.
bool CoveredByInterface(vec2 uv, int eye)
{
	ivec2 cell = ivec2(clamp(uv*16.0, vec2(0.0), vec2(15.99)));
	int bit = cell.y*16 + cell.x;
	int word = (eye == 0 ? 0 : 8) + (bit >> 5);
	return (scene.im2dCoverage[word >> 2][word & 3] &
	        (1u << (bit & 31))) != 0u;
}
#endif

void main()
{
	// Untextured materials bind a 1x1 white texture, so there is no separate
	// untextured variant to compile or select.
#ifdef RW_STATIC_ARRAY
	mediump vec4 texColour = texture(diffuseTexture, vec3(fragTexCoord, float(fragTextureLayer)));
#else
	mediump vec4 texColour = texture(diffuseTexture, fragTexCoord);
#endif
	mediump vec4 colour = fragColour * texColour;
#if RW_NEO_RESOURCES
	const int neoFlags=int(push.ambientLight.w);
	if((neoFlags & 2)!=0){
		mediump vec3 lightmap=texture(neoLightmap,fragTexCoord1).rgb;
		colour.rgb*=1.0+scene.neoParams.x*(2.0*lightmap-1.0);
	}
#elif defined(RW_STATIC_ARRAY_DUAL)
	mediump vec3 lightmap=texture(neoLightmap,fragTexCoord1).rgb;
	colour.rgb*=1.0+scene.neoParams.x*(2.0*lightmap-1.0);
#endif

#ifndef RW_STATIC_ARRAY_CROSS
#ifndef RW_WORLD_EARLY_DEPTH
	if(RW_ALPHA_TEST == 1){
		// The PS2 rule splits a blended mesh in two: the solid half is
		// drawn with depth writes, the faint half without. A negative
		// reference selects that second half, so both come out of one
		// shader without a pipeline variant of their own.
		const float reference = push.surfaceProps.w;
		if(reference >= 0.0){
			if(colour.a < reference)
				discard;
		}else if(colour.a >= -reference)
			discard;
	}
#endif

    // Preserve alpha coverage, then bypass effects and fog for diagnostics.
    int view=RW_VISUALIZATION != 0 ? int(scene.debugVisualization.x) : 0;
    if(RW_VISUALIZATION != 0 && push.surfaceProps.x == -999.0){
        outColour=vec4(0.05,1.0,0.15,1.0);
        outDynamicMotion=vec2(0.0); return;
    }
    if(view != 0){
        vec3 rgb=colour.rgb;
        if(view==1) rgb=texColour.rgb*push.materialColour.rgb;
        if(view==2) rgb=vec3(0.65);
        if(view==3){
            vec3 n=cross(dFdx(fragWorldPos),dFdy(fragWorldPos));
            float len=length(n);
            rgb=(len>0.000001?n/len:vec3(0.0))*0.5+0.5;
        }
        if(view==4) rgb=fragColour.rgb;
        if(view==5){
            vec2 cell=floor(fragTexCoord*16.0);
            rgb=mix(vec3(0.15),vec3(0.85),mod(cell.x+cell.y,2.0));
        }
        if(view==6) rgb=fragColour.rgb;
        if(view==7) rgb=vec3(clamp(length(fragWorldPos-scene.im2dParams.yzw)/max(scene.debugVisualization.y,1.0),0.0,1.0));
        if(view==8 || view==9) rgb=vec3(0.04,0.015,0.005);
        outColour=vec4(rgb,colour.a);
        outDynamicMotion=vec2(0.0); return;
    }
#endif

	// The game's dynamic lights, per pixel. The original fixed function turned
	// these into extra directionals and only for peds and vehicles; evaluating
	// them here means the road lights up under the headlights and a muzzle
	// flash reaches the walls. Which lights can touch this draw was decided on
	// the CPU: surfaceProps.z packs the surface mask in bits 0-7, the air-glow
	// mask in bits 8-15 and a real-normals flag in bit 16, so the draws away
	// from every light -- most of a frame -- skip everything here.
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	const bool vizActive = scene.vizParams.x > 0.5;
#endif
#if RW_WORLD_EFFECTS_RESOURCES
	if(RW_WORLD_EFFECTS != 0){
	const uint lightBits = floatBitsToUint(push.surfaceProps.z);
	const uint surfaceMask = lightBits & 0xFFu;
	const uint glowMask = (lightBits >> 8u) & 0xFFu;
	const bool hasExtLights = (lightBits & 0x2000000u) != 0u;
	const int lightTotal = int(scene.lightCount.x);
	const bool runExtLights = hasExtLights && lightTotal > 8;
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS
	if(!vizActive && ((surfaceMask | glowMask) != 0u || runExtLights) &&
#else
	if(((surfaceMask | glowMask) != 0u || runExtLights) &&
#endif
	   push.surfaceProps.y > 0.0){
		const vec3 eye = scene.im2dParams.yzw;
		vec3 normal = vec3(0.0);
		if(surfaceMask != 0u || runExtLights){
			if((lightBits & 0x10000u) != 0u){
				normal = normalize(fragNormal);
			}else{
				// Vice City's prelit world ships no normals -- the instancer
				// fills a dummy in -- so those draws take a facet normal
				// from the position derivatives instead.
				normal = cross(dFdx(fragWorldPos), dFdy(fragWorldPos));
				float len = length(normal);
				normal = len > 0.0 ? normal/len : vec3(0.0);
				// The winding is not trustworthy either way -- the fold
				// mirrors X -- so face the facet toward the viewer instead.
				if(dot(normal, eye - fragWorldPos) < 0.0)
					normal = -normal;
			}
		}
		vec3 rayDir = vec3(0.0);
		float rayLen = 0.0;
		const bool wantGlow = glowMask != 0u || (runExtLights && scene.lightCount.y > 0.0);
		if(wantGlow){
			rayDir = fragWorldPos - eye;
			rayLen = length(rayDir);
			rayDir = rayLen > 0.0 ? rayDir/rayLen : vec3(0.0);
		}
		mediump vec3 lit = vec3(0.0);
		mediump vec3 airGlow = vec3(0.0);
		const int loopEnd = runExtLights ? min(lightTotal, RW_MAX_LIGHTS) : min(lightTotal, 8);
		for(int i = 0; i < loopEnd; i++){
			bool doSurface = false;
			bool doGlow = false;
			if(i < 8){
				const uint bit = 1u << uint(i);
				doSurface = (surfaceMask & bit) != 0u;
				doGlow = (glowMask & bit) != 0u;
				if(!doSurface && !doGlow)
					continue;
			}else{
				doSurface = true;
				doGlow = scene.lightCount.y > 0.0;
			}
			const float radius = scene.lightPosRad[i].w;
			if(doSurface){
				vec3 toLight = scene.lightPosRad[i].xyz - fragWorldPos;
				float distSq = dot(toLight, toLight);
				if(distSq < radius*radius && distSq > 0.0){
					float dist = sqrt(distSq);
					// CPointLights' own falloff: full strength inside half
					// the radius, linear to nothing at the edge.
					float intensity =
						clamp((1.0 - dist/radius)*2.0, 0.0, 1.0);
					vec3 dir = toLight/dist;
					if(scene.lightDir[i].w > 0.5)
						// And its cone rule for headlights: cos 60 degrees
						// wide, fading from the axis.
						intensity *= max(
							(dot(-dir, scene.lightDir[i].xyz)-0.5)*2.0,
							0.0);
					// Wrapped rather than clamped: a headlight grazes the
					// road at nearly ninety degrees, and a hard N.L erases
					// exactly the pool the light exists to draw.
					intensity *= clamp((dot(normal, dir)+0.5)/1.5,
					                   0.0, 1.0);
					lit += scene.lightColour[i].rgb*intensity;
				}
			}
			if(doGlow){
				// Light in the air: how close the view ray passes to the
				// source. A lamp then reads as a soft glow against whatever
				// stands behind it, not only as its pool on the ground, and
				// geometry still occludes it correctly because the term only
				// exists on pixels whose ray gets near the light.
				vec3 toLight = scene.lightPosRad[i].xyz - eye;
				float along = clamp(dot(toLight, rayDir), 0.0, rayLen);
				vec3 offAxis = toLight - rayDir*along;
				float glowRadius = radius*0.4;
				float glow = 1.0 -
					dot(offAxis, offAxis)/(glowRadius*glowRadius);
				if(glow > 0.0){
					if(scene.lightDir[i].w > 0.5){
						// Shape a headlight's glow to its beam instead of a
						// ball around the bumper.
						vec3 fromLight = normalize(eye + rayDir*along -
							scene.lightPosRad[i].xyz);
						glow *= max(
							(dot(fromLight, scene.lightDir[i].xyz)-0.5)*2.0,
							0.0);
					}
					airGlow += scene.lightColour[i].rgb*
						(glow*glow*scene.lightCount.y);
				}
			}
		}
		// Same modulation chain as the vertex sum for the surface term; the
		// glow is light in the air and lands on top untinted.
		colour.rgb += lit*push.surfaceProps.y*push.materialColour.rgb*
		              texColour.rgb;
		colour.rgb += airGlow;
	}

	// Reflections for the MatFX env-map materials -- vehicle bodywork and
	// chrome. The original drew those as a second textured pass this backend
	// never picked up; here the same streak art the DFF references is
	// wrapped as a panorama around the reflected ray, so structure slides
	// across the body as the car or the head turns -- which is what reads as
	// a reflection where a plain gradient only reads as brighter paint. The
	// timecycle tints it (fog at the horizon, sky above) and the sun adds a
	// glint.
	const uint envBits = (lightBits >> 17u) & 0x3Fu;
	// From the driver's seat the car's own body and glass wrap the entire
	// view, so without the distance gate the reflection block became a
	// full-screen pass the moment the player sat down -- the cockpit frame
	// drops -- and what it drew there was mostly smears of the car itself.
	// Fading in between 1.1m and 1.9m from the eye turns the dashboard and
	// windscreen off outright, keeps the bonnet, and leaves every other car
	// untouched.
	// The water mask atomic carries MatFX; the water block below is its
	// reflection, so it must not run this one too.
	if(envBits != 0u && scene.reflectionParams.x > 0.0 &&
	   (lightBits & 0x1000000u) == 0u){
		vec3 fromEye = fragWorldPos - scene.im2dParams.yzw;
		const float eyeDistSq = dot(fromEye, fromEye);
		if(eyeDistSq > 1.21){
		const float eyeDist = sqrt(eyeDistSq);
		const float envFade = clamp(eyeDist*1.25 - 1.375, 0.0, 1.0);
		vec3 reflNormal = normalize(fragNormal);
		vec3 viewDir = fromEye/eyeDist;
		vec3 reflected = reflect(viewDir, reflNormal);

		// Fallback layer: the DFF's streak art wrapped as a panorama around
		// the reflected ray, tinted by the timecycle. The epsilon keeps
		// atan defined when the ray points straight up.
		vec2 envUV = vec2(atan(reflected.x, reflected.z + 1e-5)*0.159155
		                  + 0.5,
		                  0.5 - reflected.y*0.5);
		// An explicit level, not the derivative of that coordinate. The
		// block sits inside a branch only part of a quad takes, where
		// derivatives are not defined to begin with, and the atan above
		// wraps once per turn around the car, so the implicit level swung
		// from pixel to pixel across a curved panel. The art is a small
		// streak sheet; its base level costs nothing to keep resident.
		mediump vec3 streaks = textureLod(envTexture, envUV, 0.0).rgb;
		mediump float up = clamp(reflected.y*0.5 + 0.5, 0.0, 1.0);
		mediump vec3 tint = mix(scene.fogColour.rgb, scene.skyColour.rgb, up*up);
		mediump vec3 env = streaks*(tint*1.6);

		// The real surroundings: walk a short way along the reflected ray
		// and look that point up in the previous frame's image, through the
		// reprojection that already carries the camera-fold delta -- without
		// it the reflection swims by one frame of motion and snaps back.
		// Wrong by one frame of content and by the fixed march distance,
		// but it puts the actual lamp post, wall and neon onto the body,
		// and that movement is what reads as metal.
		// The march distance is a guess at how far the reflected thing
		// stands. Downward rays hit the road right under the car and
		// upward ones leave for buildings and sky; one fixed middle value
		// made both swim against head movement, since the parallax error
		// grows with the gap between the guess and the truth.
		// The player's own vehicle stays on the panorama: from the driver's
		// seat the screen-space lookup mostly finds the car itself, and the
		// cockpit magnifies every artefact of the technique. Bit 23 comes
		// from the CPU, which knows which car is occupied.
		if((lightBits & 0x800000u) == 0u && scene.reflectionParams.y > 0.0){
		bool depthHit = false;
		vec2 hitUv = vec2(0.5);
		float fade = 0.0;
		if(scene.ssrDepthParams.x > 0.5 && eyeDist < scene.reflectionParams.z){
			// Bounded 8-step depth raymarch + 2-step binary refinement in previous frame's left-eye depth.
			float stepLen = 0.75;
			float rayT = 0.6;
			float prevT = 0.0;
			for(int i = 0; i < 8; ++i){
				vec4 c = scene.reflectionReproject[0] * vec4(fragWorldPos + reflected * rayT, 1.0);
				float f = ReflectionFade(c);
				if(f <= 0.0) break;
				vec2 u = c.xy / c.w * 0.5 + 0.5;
				float rayZ = c.z / c.w;
				float sceneZ = textureLod(envDepth, vec3(u, 0.0), 0.0).r;
				if(sceneZ < 0.999 && rayZ >= sceneZ && (rayZ - sceneZ) < 0.045){
					// 2-step binary refinement for crisp specular contact edges.
					float lo = prevT, hi = rayT;
					for(int r = 0; r < 2; ++r){
						float mid = 0.5 * (lo + hi);
						vec4 cm = scene.reflectionReproject[0] * vec4(fragWorldPos + reflected * mid, 1.0);
						if(cm.w > 1e-4){
							vec2 um = cm.xy / cm.w * 0.5 + 0.5;
							float zm = cm.z / cm.w;
							float sm = textureLod(envDepth, vec3(um, 0.0), 0.0).r;
							if(zm >= sm) hi = mid; else lo = mid;
						}
					}
					vec4 cf = scene.reflectionReproject[0] * vec4(fragWorldPos + reflected * hi, 1.0);
					fade = ReflectionFade(cf) * clamp((scene.reflectionParams.z - eyeDist) * 0.25, 0.0, 1.0);
					hitUv = cf.xy / cf.w * 0.5 + 0.5;
					depthHit = (fade > 0.0);
					break;
				}
				prevT = rayT;
				rayT += stepLen;
				stepLen *= 1.45;
			}
		}
		if(!depthHit){
			float march = 10.0 + reflected.y*(reflected.y > 0.0 ? 18.0 : 7.0);
			vec4 probe = vec4(fragWorldPos + reflected*march, 1.0);
			vec4 clip = scene.reflectionReproject[0]*probe;
			fade = ReflectionFade(clip) * clamp((scene.reflectionParams.z - eyeDist)*0.25, 0.0, 1.0);
			if(fade > 0.0)
				hitUv = clip.xy/clip.w*0.5 + 0.5;
		}
		if(fade > 0.0){
			if(CoveredByInterface(hitUv, 0))
				fade = 0.0;
			else{
				vec3 seen =
					textureLod(envScene, vec3(hitUv, 0.0), 0.0).rgb;
				env = mix(env, seen*1.2,
					clamp(fade*scene.reflectionParams.y, 0.0, 1.0));
			}
		}

		}
		vec4 sun = unpackUnorm4x8(floatBitsToUint(push.lightDirColour.w));
		float glint = max(dot(reflected, -push.lightDirColour.xyz), 0.0);
		env += sun.rgb*pow(glint, 24.0);
#if RW_NEO_RESOURCES
		if((neoFlags & 8)!=0){
			env*=textureLod(neoGlossTexture,envUV,0.0).rgb;
			float b=1.0-clamp(dot(-viewDir,reflNormal),0.0,1.0);
			float reflectivity=mix(pow(b,5.0),1.0,clamp(scene.neoVehicle.x,0.0,1.0))*scene.neoVehicle.z*(float((neoFlags>>5)&63)/63.0);
			colour.rgb=mix(colour.rgb,env,clamp(reflectivity*envFade*scene.reflectionParams.x,0.0,1.0));
		}else
#endif
		colour.rgb += env*(envFade*scene.reflectionParams.x*
		                   float(envBits)*(1.0/63.0));
		}
	}

	// MODERN WATER, on the draws the game marks as water -- both the far
	// immediate-mode sectors and the near wavy/mask atomics. The wave
	// shape comes from the generated normal map, scrolled as two layers in
	// different directions -- the Half-Life recipe, wired to the previous
	// frame instead of a second render pass: at grazing angles the water
	// becomes a Fresnel-weighted mirror of what stood on screen, looking
	// down it stays Rockstar's water art. Only the flat sky fallback is
	// kept additive and small -- mixing that one in washed the authored
	// texture out once already. One integer test when off.
	if((lightBits & 0x1000000u) != 0u){
		const float t = scene.reflectionParams.w*scene.waterParams1.y;
		// True world coordinates: play space moves with the camera and
		// waves built from it would race across the sea.
		const vec2 wp =
			(scene.playToWorld*vec4(fragWorldPos, 1.0)).xy;
		// Two layers at different scale, heading and speed; their
		// disagreement hides the tiling.
		vec3 layerA = texture(waterNormals,
			wp*0.061 + t*vec2(0.023, 0.012)).rgb*2.0 - 1.0;
		vec3 layerB = texture(waterNormals,
			wp*0.017 - t*vec2(0.008, 0.015)).rgb*2.0 - 1.0;
		vec2 slope = (layerA.xy + layerB.xy*0.7)*scene.waterParams1.x;
		// Play space is Y up; the horizontal swap only turns the wave
		// anisotropy, which the noise hides.
		vec3 normal = normalize(vec3(slope.x*0.38, 1.0, slope.y*0.38));

		vec3 fromEye = fragWorldPos - scene.im2dParams.yzw;
		float eyeDist = max(length(fromEye), 0.001);
		vec3 viewDir = fromEye/eyeDist;
		vec3 reflected = reflect(viewDir, normal);
		// A ripple can fold the ray under the surface; a mirror cannot.
		reflected.y = abs(reflected.y);
		// The lookup ray leaves the FLAT plane and the waves distort the
		// fetched picture instead of steering the ray: a building in the
		// water stays a building with a wobble, where a wave-bent ray
		// smeared it across whatever stood near the horizon.
		vec3 mirror = vec3(viewDir.x, max(-viewDir.y, 0.02), viewDir.z);

		float facing = clamp(dot(normal, -viewDir), 0.0, 1.0);
		float fresnel = pow(1.0 - facing, 5.0);

		// The probe rises a fixed eight metres off the plane whatever
		// the ray's pitch. A march that grew with distance kept the
		// probe ON the water across a bay, and the previous frame's
		// water there holds this block's own output -- the feedback
		// loop read as marching stripes. Above the waterline it lands
		// on buildings and sky, which cannot feed back. The lookup
		// stays MONO -- left matrix, left layer -- like the car block
		// above, so the eyes cannot disagree.
		float seenWeight = 0.0;
		if(scene.waterParams1.w > 0.0){
		float march = clamp(8.0/max(mirror.y, 0.04), 12.0, 260.0);
		vec4 clip = scene.reflectionReproject[0]*
			vec4(fragWorldPos + mirror*march, 1.0);
		float fade = ReflectionFade(clip);
		if(fade > 0.0){
			vec2 uv = clip.xy/clip.w*0.5 + 0.5 +
				slope*(0.015*scene.waterParams1.z);
			if(!CoveredByInterface(uv, 0)){
				// One-texel tent: the reduced copy comes from a
				// single blit and aliases, and a flat mirror
				// shows that moire as shimmering stripes.
				vec2 px = 0.6/vec2(textureSize(envScene, 0).xy);
				vec3 seen = (textureLod(envScene,
					vec3(uv + px, 0.0), 0.0).rgb +
					textureLod(envScene,
					vec3(uv - px, 0.0), 0.0).rgb +
					textureLod(envScene, vec3(
					uv + vec2(px.x, -px.y), 0.0), 0.0).rgb +
					textureLod(envScene, vec3(
					uv - vec2(px.x, -px.y), 0.0), 0.0).rgb)*
					0.25;
				seenWeight = fade*clamp((fresnel*1.5 + 0.12)*
					scene.waterParams1.w, 0.0, 1.0);
				colour.rgb = mix(colour.rgb, seen, seenWeight);
			}
		}
		}
		// Where the lookup has no answer -- screen edges, cells the
		// interface drew over -- a little sky lands additively instead,
		// so the mirror does not cut off at the frame border.
		mediump vec3 sheen = mix(scene.fogColour.rgb, scene.skyColour.rgb,
		                         clamp(mirror.y*2.0, 0.0, 1.0));
		colour.rgb += sheen*((1.0 - seenWeight)*(fresnel*0.30 + 0.03)*
		                     scene.waterParams2.x);

		if(scene.waterParams2.y > 0.0){
		mediump vec4 sunColour =
			unpackUnorm4x8(floatBitsToUint(scene.waterSun.w));
		mediump float glint = pow(max(dot(reflected, scene.waterSun.xyz), 0.0),
		                          96.0);
		colour.rgb += sunColour.rgb*(glint*1.4*scene.waterParams2.y);
		}

		// The dynamic lights lay their sparks across the waves: a street
		// lamp or a headlight beside the seafront is what carries the
		// water at night, when the sky has nothing to offer. Skipped
		// outright at zero: the slider only scaled the sum, so turning
		// it off still walked every light on every water pixel.
		const int waterLights = scene.waterParams2.z > 0.0 ?
			int(scene.lightCount.x) : 0;
		mediump vec3 sparks = vec3(0.0);
		for(int i = 0; i < waterLights; i++){
			vec3 toLight = scene.lightPosRad[i].xyz - fragWorldPos;
			float lightDist = length(toLight);
			float reach = scene.lightPosRad[i].w*2.0;
			if(lightDist >= reach || lightDist <= 0.0)
				continue;
			float spark = pow(max(dot(reflected, toLight/lightDist), 0.0),
			                  64.0);
			sparks += scene.lightColour[i].rgb*
				(spark*(1.0 - lightDist/reach)*1.5);
		}
		colour.rgb += sparks*scene.waterParams2.z;
	}

	// Optional wet-road puddle reflections (driven by scene.waterParams2.w).
	// Strictly gated by bit 26 (opaque road/pavement meshes only -- never
	// Im3D light/shadow quads, grass/rocks, buildings, or metro undersides).
	if((lightBits & 0x4000000u) != 0u && scene.waterParams2.w > 0.001 &&
	   envBits == 0u && (lightBits & 0x1000000u) == 0u){
		// Normalize screen-space tangents before crossing so the facet normal
		// stays scale-invariant at close range and high PCVR render resolutions
		// (raw cross(dFdx, dFdy) squared shrinks as d^6 / res^4 and drops below
		// fixed epsilons near the player, creating a view-dependent cutoff).
		vec3 dPosX = dFdx(fragWorldPos);
		vec3 dPosY = dFdy(fragWorldPos);
		float dPosXLenSq = dot(dPosX, dPosX);
		float dPosYLenSq = dot(dPosY, dPosY);
		if(dPosXLenSq > 1e-12 && dPosYLenSq > 1e-12){
			vec3 fNorm = cross(dPosX * inversesqrt(dPosXLenSq),
				dPosY * inversesqrt(dPosYLenSq));
			float fLenSq = dot(fNorm, fNorm);
			if(fLenSq > 1e-6){
			vec3 fromEye = fragWorldPos - scene.im2dParams.yzw;
			float eyeDistSq = dot(fromEye, fromEye);
			if(eyeDistSq > 0.0225 && eyeDistSq < 5625.0){
				vec3 upN = fNorm * inversesqrt(fLenSq);
				// Face the facet toward the viewer so upward road decks keep +Z
				// in world space while overhead bridge/overpass undersides face -Z.
				if(dot(upN, -fromEye) < 0.0) upN = -upN;
				// Smooth slope mask in gravity-aligned world space (+Z up) so sloped
				// hills stay seamlessly wet with no hard triangle cutoffs, while
				// vertical walls and overhead undersides stay strictly dry.
				float worldUp = (mat3(scene.playToWorld) * upN).z;
				float slopeMask = smoothstep(0.62, 0.84, worldUp);
				if(slopeMask > 0.001){
					// Exclude green grass verges attached to road/ground meshes.
					float greenExcess = texColour.g - max(texColour.r, texColour.b);
					float roadMask = 1.0 - smoothstep(0.03, 0.10, greenExcess);
					float eyeDist = sqrt(eyeDistSq);
					float distFade = smoothstep(0.15, 0.85, eyeDist) *
						(1.0 - smoothstep(45.0, 75.0, eyeDist));
					vec3 worldPos = (scene.playToWorld * vec4(fragWorldPos, 1.0)).xyz;
					// Dual-scale organic puddles (~5-12m pools) plus continuous damp road sheen.
					float hA = textureLod(waterNormals, worldPos.xy * 0.055, 1.0).a;
					float hB = textureLod(waterNormals, worldPos.xy * 0.135 + vec2(0.37, 0.61), 1.0).a;
					float pool = smoothstep(0.44, 0.58, hA * 0.62 + hB * 0.38);
					float puddle = (0.24 + 0.76 * pool) *
						scene.waterParams2.w * roadMask * slopeMask * distFade;
					if(puddle > 0.01){
						vec2 ripple = (textureLod(waterNormals, worldPos.xy * 0.28 +
							vec2(scene.reflectionParams.w * 0.11, -scene.reflectionParams.w * 0.08), 0.0).rg - 0.5) * 0.045;
						vec3 viewDir = fromEye / eyeDist;
						vec3 reflN = normalize(upN + vec3(ripple.x, 0.0, ripple.y));
						vec3 mirror = reflect(viewDir, reflN);
						mirror = normalize(vec3(mirror.x, max(mirror.y, 0.03), mirror.z));
						float ndotv = clamp(dot(-viewDir, reflN), 0.0, 1.0);
						float fresnel = 0.14 + 0.78 * pow(1.0 - ndotv, 2.2);
						mediump vec3 puddleRefl = mix(scene.fogColour.rgb, scene.skyColour.rgb,
							clamp(mirror.y * 1.4 + 0.15, 0.0, 1.0));
						if(scene.reflectionParams.y > 0.0){
							// Scale probe rise smoothly with distance so near puddles (1-6m)
							// reflect nearby storefronts/lights inside the view frustum while
							// distant roads rise ~8m off the deck without feedback bands.
							float targetRise = mix(2.4, 8.0, smoothstep(1.5, 14.0, eyeDist));
							float march = clamp(targetRise / max(mirror.y, 0.06), 3.0, 120.0);
							vec4 prevClip = scene.reflectionReproject[0] *
								vec4(fragWorldPos + mirror * march, 1.0);
							float ssrFade = ReflectionFade(prevClip);
							if(ssrFade > 0.0){
								vec2 prevUv = prevClip.xy / prevClip.w * 0.5 + 0.5 + ripple * 0.45;
								if(!CoveredByInterface(prevUv, 0)){
									vec2 px = 0.6 / vec2(textureSize(envScene, 0).xy);
									mediump vec3 ssr = (
										textureLod(envScene, vec3(prevUv + px, 0.0), 0.0).rgb +
										textureLod(envScene, vec3(prevUv - px, 0.0), 0.0).rgb +
										textureLod(envScene, vec3(prevUv + vec2(px.x, -px.y), 0.0), 0.0).rgb +
										textureLod(envScene, vec3(prevUv - vec2(px.x, -px.y), 0.0), 0.0).rgb) * 0.25;
									puddleRefl = mix(puddleRefl, ssr,
										clamp(ssrFade * 0.76 * scene.reflectionParams.y, 0.0, 0.85));
								}
							}
						}
						// Subtle wet-asphalt darkening plus Fresnel puddle reflection.
						colour.rgb = mix(colour.rgb * (1.0 - 0.18 * puddle), puddleRefl,
							clamp(fresnel * puddle * 0.65, 0.0, 0.65));
					}
				}
			}
			}
		}
	}

	// Optional directional sun shadow map (1-cascade 4-tap PCF mobile, 3-cascade 9-tap rotated Poisson PCF PCVR).
	// Skip modern water (bit 24) and unshadowed Im3D scope/UI overlays (bit 27).
	if(scene.sunShadowParams.x > 0.001 && (lightBits & 0x9000000u) == 0u){
		int cascadeCount = int(scene.sunShadowParams.z + 0.5);
		int cascadeIdx = -1;
		vec3 shadowCoord = vec3(0.0);
		for(int c = 0; c < 3; ++c){
			if(c >= cascadeCount) break;
			vec4 lightClip = scene.sunShadowViewProj[c] * vec4(fragWorldPos, 1.0);
			vec3 sc = vec3(lightClip.xy * 0.5 + 0.5, lightClip.z);
			if(sc.x > 0.02 && sc.x < 0.98 && sc.y > 0.02 && sc.y < 0.98 && sc.z > 0.0 && sc.z < 1.0){
				cascadeIdx = c;
				shadowCoord = sc;
				break;
			}
		}
		if(cascadeIdx >= 0){
			float t = scene.sunShadowParams.y;
			float zRef = shadowCoord.z - scene.sunShadowParams.w * (1.0 + float(cascadeIdx) * 0.75);
			float layer = float(cascadeIdx);
			float pcf = 1.0;
			if(cascadeCount > 1 && cascadeIdx == 0){
				// 9-tap rotated Poisson disk PCF for crisp close-proximity PCVR penumbras (<= 10m).
				const vec2 kPoisson[9] = vec2[9](
					vec2( 0.0000,  0.0000),
					vec2(-0.6134,  0.6175), vec2( 0.1700, -0.0402),
					vec2(-0.2994,  0.7919), vec2( 0.6457,  0.5285),
					vec2(-0.8189, -0.1307), vec2(-0.0492, -0.8226),
					vec2( 0.7796, -0.4910), vec2(-0.4712, -0.5782)
				);
				float angle = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) * 6.2831853;
				float ca = cos(angle), sa = sin(angle);
				float radius = t * 1.25;
				float sum = 0.0;
				for(int i = 0; i < 9; ++i){
					vec2 r = vec2(kPoisson[i].x * ca - kPoisson[i].y * sa,
					              kPoisson[i].x * sa + kPoisson[i].y * ca) * radius;
					sum += texture(sunShadowMap, vec4(shadowCoord.xy + r, layer, zRef));
				}
				pcf = sum * (1.0 / 9.0);
			}else{
				float r = t * (cascadeIdx > 0 ? 2.1 : 1.0);
				pcf = 0.25 * (
					texture(sunShadowMap, vec4(shadowCoord.xy + vec2(-r, -r), layer, zRef)) +
					texture(sunShadowMap, vec4(shadowCoord.xy + vec2( r, -r), layer, zRef)) +
					texture(sunShadowMap, vec4(shadowCoord.xy + vec2(-r,  r), layer, zRef)) +
					texture(sunShadowMap, vec4(shadowCoord.xy + vec2( r,  r), layer, zRef)));
			}
			vec3 fromEye = fragWorldPos - scene.im2dParams.yzw;
			float dist = length(fromEye);
			float maxFade = max(scene.sunShadowSplits.w, 16.0);
			float edge = min(min(shadowCoord.x, 1.0 - shadowCoord.x),
			                 min(shadowCoord.y, 1.0 - shadowCoord.y));
			float edgeFade = (cascadeIdx == cascadeCount - 1)
				? smoothstep(0.02, 0.10, edge) : 1.0;
			float fade = edgeFade *
			             (1.0 - smoothstep(maxFade * 0.78, maxFade, dist));
			colour.rgb *= mix(1.0, 0.58, (1.0 - pcf) * scene.sunShadowParams.x * fade);
		}
	}

	}
#endif
#if defined(LIBERTYVR_DEV_TOOLS) && LIBERTYVR_DEV_TOOLS && !defined(RW_STATIC_ARRAY_CROSS)
	// Culling visualizer: paint the draw its debug colour. The index is the
	// whole of surfaceProps.z here (the pack was suppressed on the CPU), so
	// the texture still reads through underneath at 40 percent.
	if(vizActive){
		const vec3 pal[5] = vec3[5](vec3(0.0),
			vec3(0.20, 0.45, 1.00),   // visible
			vec3(1.00, 0.14, 0.10),   // frustum-culled
			vec3(1.00, 0.55, 0.10),   // occluder-culled
			vec3(1.00, 0.90, 0.15));  // distance / LOD
		int idx = clamp(int(floatBitsToUint(push.surfaceProps.z)), 0, 4);
		if(idx != 0)
			colour.rgb = mix(colour.rgb, pal[idx], 0.6);
	}
#endif

#if RW_NEO_RESOURCES
	if((neoFlags & 12)!=0){
		vec3 toEye=normalize(scene.im2dParams.yzw-fragWorldPos);
		vec3 halfLight=normalize(toEye-push.lightDirColour.xyz);
		if((neoFlags & 4)!=0){
			float highlight=pow(max(halfLight.y,0.0),10.0);
			float grazing=pow(1.0-clamp(abs(toEye.y),0.0,1.0),3.0);
			vec3 glossTex=texture(neoGlossTexture,fragTexCoord).rgb;
			colour.rgb+=glossTex*(highlight+grazing*0.18*scene.skyColour.rgb);
		}
		if((neoFlags & 8)!=0){
			float spec=pow(max(dot(normalize(fragNormal),halfLight),0.0),max(scene.neoVehicle.y,1.0));
			colour.rgb+=scene.neoSpec.rgb*scene.neoSpec.a*spec*float(((neoFlags>>5)&63)>0);
		}
	}
#endif
	mediump vec3 fogTarget = mix(scene.fogColour.rgb, scene.skyColour.rgb, fragFog.y);
	colour.rgb = mix(fogTarget, colour.rgb, fragFog.x);
	outColour = colour;
	// Compact dynamic-vector transport. The post pass divides by the same gain.
	outDynamicMotion = clamp(fragDynamicMotion*8.0, vec2(-1.0), vec2(1.0));
}
