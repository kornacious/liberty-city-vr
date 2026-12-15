#version 450
precision highp int;
precision highp float;
#extension GL_EXT_multiview : require

#ifndef RW_POSTFX_NATIVE
#define RW_POSTFX_NATIVE 0
#endif
#ifndef RW_POSTFX_INTEGER_STENCIL
#define RW_POSTFX_INTEGER_STENCIL 1
#endif

// Snapdragon Game Super Resolution 1 integration.
// Copyright (c) 2025, Qualcomm Innovation Center, Inc.
// SPDX-License-Identifier: BSD-3-Clause
// Adapted from the official mobile GLSL shader for sampler2DArray multiview
// and fused into reVC's existing colour-filter resolve pass.

// A sampled array is required because FXAA follows edges into neighbouring
// texels. gl_ViewIndex selects the matching eye in the multiview image.
layout(set = 0, binding = 0) uniform sampler2DArray sceneColour;
layout(set = 0, binding = 1) uniform sampler2DArray sceneMotion;
layout(set = 0, binding = 2) uniform sampler2DArray sceneDepth;
layout(std140, set = 0, binding = 3) uniform MotionData {
	mat4 clipToPrevClip[2];
	// xy = scene size, z = history valid, w = temporal mode.
	vec4 temporalParams;
	vec4 sgsrParams;
	mat4 dropClipToHead[2];
	vec4 dropParams;
	vec4 comfortParams;
} temporal;
layout(set = 0, binding = 4) uniform sampler2DArray sceneHistory;
layout(set = 0, binding = 5) uniform sampler2D dropletMask;
layout(set = 0, binding = 6) uniform sampler2DArray bloomTexture;
layout(set = 0, binding = 7) uniform sampler2DArray gtaoTexture;

layout(push_constant) uniform PostFxConstants
{
	vec4 blurColour;
	uvec4 mode;
	uvec4 upscale;
	vec4 screenFade;
} postFx;

layout(location = 0) out mediump vec4 outColour;
// Present only in V3's two-attachment resolve pass. Older one-attachment
// pipelines discard this output and therefore retain their exact behaviour.
layout(location = 1) out mediump vec4 outResolvedHistory;

float DropHash(vec2 cell) { return fract(sin(dot(cell,vec2(127.1,311.7)))*43758.5453); }
mediump vec3 VisorDroplets(mediump vec3 colour)
{
	if(temporal.dropParams.y<=0.0) return colour;
	vec2 uv=gl_FragCoord.xy/vec2(postFx.upscale.xy);
	vec2 ndc=uv*2.0-1.0;
	mat4 unproject=temporal.dropClipToHead[gl_ViewIndex];
	vec4 a=unproject*vec4(ndc,0.0,1.0),b=unproject*vec4(ndc,0.5,1.0);
	if(abs(a.w)<1e-6 || abs(b.w)<1e-6) return colour;
	vec3 start=a.xyz/a.w,ray=b.xyz/b.w-start;
	if(abs(ray.z)<1e-6) return colour;
	vec2 visor=(start+ray*((-0.6-start.z)/ray.z)).xy;
	vec2 cell=floor(visor/0.12),local=fract(visor/0.12);
	float seed=DropHash(cell),phase=fract(temporal.dropParams.x*0.10+seed);
	if(seed>temporal.dropParams.y*0.65) return colour;
	vec2 centre=vec2(0.25+0.5*DropHash(cell+2.0),0.2+0.6*phase);
	vec2 q=(local-centre)/vec2(0.15,0.23);
	if(dot(q,q)>1.0) return colour;
	mediump float fade=smoothstep(0.0,0.1,phase)*(1.0-smoothstep(0.7,1.0,phase));
	mediump float mask=texture(dropletMask,q*0.5+0.5).r*fade;
	vec2 offset=q*mask*0.003;
	mediump vec3 original=texture(sceneColour,vec3(uv,float(gl_ViewIndex))).rgb;
	mediump vec3 warped=texture(sceneColour,vec3(clamp(uv+offset,vec2(0.001),vec2(0.999)),float(gl_ViewIndex))).rgb;
	return max(colour+(warped-original)*mask,vec3(0.0));
}

mediump vec4 DisplayColour(mediump vec4 colour)
{
	mediump float fadeA = postFx.screenFade.a;
	mediump vec3 fadeRgb = postFx.screenFade.rgb;
	const bool underlay = temporal.comfortParams.y > 0.5;
	if(underlay && colour.a < 0.01){
		// Transparent punch-hole for crisp OpenXR compositor underlay (LovePad 2001):
		// stay strictly (0,0,0,0) so the underlay shows through unmodified, except
		// during full-screen fades so transitions fade cleanly over the PDA too.
		return vec4(fadeRgb * fadeA, fadeA);
	}
	colour.rgb=VisorDroplets(colour.rgb);
	if(temporal.comfortParams.x > 0.001){
		vec2 uv = gl_FragCoord.xy / max(vec2(postFx.upscale.xy), vec2(1.0));
		mediump vec2 d = (uv - vec2(0.5)) * 2.0;
		mediump float r = length(d);
		mediump float s = clamp(temporal.comfortParams.x, 0.0, 1.0);
		mediump float inner = mix(1.02, 0.36, s);
		mediump float outer = mix(1.40, 0.72, s);
		mediump float vig = 1.0 - smoothstep(inner, outer, r) * mix(0.0, 0.96, s);
		colour.rgb *= vig;
	}
	mediump vec3 finalRgb = mix(colour.rgb, fadeRgb, fadeA);
	if(underlay){
		mediump float finalA = mix(clamp(colour.a, 0.0, 1.0), 1.0, fadeA);
		// MSAA resolve of opaque (rgb,1) over punch-hole (0,0,0,0) is already
		// premultiplied; do not multiply finalRgb by finalA a second time.
		return vec4(finalRgb, finalA);
	}
	return vec4(finalRgb, 1.0);
}

void StoreBoth(mediump vec4 colour)
{
	outColour = DisplayColour(colour);
	outResolvedHistory = colour;
}

vec2 ImageSize()
{
	return max(vec2(postFx.mode.zw), vec2(1.0));
}

vec2 OutputSize()
{
	return max(vec2(postFx.upscale.xy), vec2(1.0));
}

mediump vec4 SampleColourAlpha(vec2 uv)
{
	vec2 activeSize = ImageSize();
	vec2 texSize = max(vec2(textureSize(sceneColour, 0).xy), vec2(1.0));
	vec2 uvScale = activeSize / texSize;
	vec2 halfTexel = 0.5 / texSize;
	vec2 scaledUv = clamp(uv * uvScale, halfTexel, uvScale - halfTexel);
	return texture(sceneColour, vec3(scaledUv, float(gl_ViewIndex)));
}

mediump vec3 SampleColour(vec2 uv)
{
	return SampleColourAlpha(uv).rgb;
}

#if RW_POSTFX_NATIVE && RW_POSTFX_INTEGER_STENCIL
// CPU eligibility proves a native 1:1 viewport, no jitter/temporal upscale,
// and matching scene/output sizes. These stencil positions are texel centers;
// integer fetches avoid normalized UV/clamp/filter setup for their reads.
// Preserve edge replication explicitly and retain linear filtering for the
// fractional directional FXAA samples below.
mediump vec4 FetchNativeSceneAlpha(ivec2 pixel)
{
	ivec2 size = ivec2(postFx.mode.zw);
	return texelFetch(sceneColour,
		ivec3(clamp(pixel, ivec2(0), size-ivec2(1)), int(gl_ViewIndex)), 0);
}

mediump vec3 FetchNativeScene(ivec2 pixel)
{
	return FetchNativeSceneAlpha(pixel).rgb;
}
#endif

vec2 SampleCombinedMotion(vec2 uv)
{
	vec2 dynamicMotion = texture(sceneMotion,
		vec3(uv, float(gl_ViewIndex))).rg/8.0;
	if(length(dynamicMotion) > 1.0e-7)
		return dynamicMotion;
	if(temporal.temporalParams.z < 0.5)
		return vec2(0.0);

	vec2 size = max(temporal.temporalParams.xy, vec2(1.0));
	ivec2 pixel = clamp(ivec2(uv*size), ivec2(0), ivec2(size)-ivec2(1));
	float depth = texelFetch(sceneDepth,
		ivec3(pixel, int(gl_ViewIndex)), 0).r;
	if(depth >= 1.0-1.0e-6)
		return vec2(0.0);

	// reVC flips Y in the OpenXR projection and uses a positive-height Vulkan
	// viewport, so framebuffer UV and clip NDC Y grow in the same direction.
	vec2 currentNdc = uv*2.0-1.0;
	vec4 previousClip = temporal.clipToPrevClip[gl_ViewIndex] *
		vec4(currentNdc, depth, 1.0);
	if(abs(previousClip.w) <= 1.0e-6)
		return vec2(0.0);
	vec2 motion = currentNdc-previousClip.xy/previousClip.w;
	return any(isnan(motion)) || any(isinf(motion)) ? vec2(0.0) : motion;
}

mediump vec3 ApplyTemporalStabilizer(vec2 uv, mediump vec3 current)
{
	if(temporal.temporalParams.z < 0.5)
		return current;

	vec2 motion = SampleCombinedMotion(uv);
	if(any(greaterThanEqual(abs(motion), vec2(0.124))))
		return current;
	// Stored motion is currentNDC-previousNDC. Both clip axes have the same
	// direction as framebuffer UV in this renderer.
	vec2 previousUv = uv-motion*0.5;
	if(any(lessThanEqual(previousUv, vec2(0.0))) ||
	   any(greaterThanEqual(previousUv, vec2(1.0))) ||
	   length(motion) > 0.35)
		return current;

	// Clamp reprojected history to the current 3x3 neighbourhood. This is the
	// main disocclusion guard: a colour that no longer exists around the current
	// pixel cannot leave a long trail behind a car, hand or pedestrian.
	vec2 texel = 1.0/ImageSize();
	mediump vec3 localMin = current;
	mediump vec3 localMax = current;
	for(int y = -1; y <= 1; y++)
		for(int x = -1; x <= 1; x++){
			mediump vec3 sampleColour = SampleColour(uv+vec2(x, y)*texel);
			localMin = min(localMin, sampleColour);
			localMax = max(localMax, sampleColour);
		}
	mediump vec3 history = texture(sceneHistory,
		vec3(previousUv, gl_ViewIndex)).rgb;
	history = clamp(history, localMin-vec3(1.0/255.0),
		localMax+vec3(1.0/255.0));

	mediump float motionPixels = length(motion*0.5*OutputSize());
	mediump float lumaDifference = abs(dot(history-current,
		vec3(0.299, 0.587, 0.114)));
	// Native 100% benefits from strong temporal stability. At 125% and above
	// the current frame already contains substantially more real detail; the
	// old 90% history blend averaged that detail back down to roughly the 100%
	// appearance. Preserve the high-resolution current sample instead of
	// pretending that non-jittered history is a DLSS-style reconstruction.
	mediump float historyWeight;
	if(postFx.upscale.z == 4u){
		// Stable V3 samples the preceding already-resolved history without
		// perturbing the headset projection. This is a temporal stability test,
		// not a claim of four reconstructed spatial samples.
		historyWeight = mix(0.62, 0.08,
			clamp(motionPixels/5.0, 0.0, 1.0));
		historyWeight *= 1.0-clamp(lumaDifference*14.0, 0.0, 0.94);
	}else if(postFx.upscale.z == 3u){
		// This history is the complementary raw quarter-pixel sample, not an
		// accumulated blurry frame. A static surface receives a true two-sample
		// resolve; motion and colour disagreement quickly return ownership to the
		// current frame.
		historyWeight = mix(0.50, 0.12,
			clamp(motionPixels/6.0, 0.0, 1.0));
		historyWeight *= 1.0-clamp(lumaDifference*12.0, 0.0, 0.90);
	}else{
		mediump float renderScale = max(float(postFx.upscale.w), 100.0)/100.0;
		mediump float highResolution = clamp((renderScale-1.0)/0.25, 0.0, 1.0);
		mediump float stillWeight = mix(0.90, 0.48, highResolution);
		mediump float movingWeight = mix(0.55, 0.20, highResolution);
		historyWeight = mix(stillWeight, movingWeight,
			clamp(motionPixels/10.0, 0.0, 1.0));
		historyWeight *= 1.0-clamp(lumaDifference*8.0, 0.0, 0.80);
	}
	return mix(current, history, historyWeight);
}

mediump float Luma(mediump vec3 colour)
{
	return dot(colour, vec3(0.299, 0.587, 0.114));
}

mediump vec3 ApplyFxaa(vec2 uv, mediump vec3 middle);

// Lightweight 5-tap AMD FidelityFX RCAS contrast-adaptive sharpening.
// Runs only when temporal.dropParams.z > 0.001 (0 cost when disabled).
mediump vec3 ApplyRcas(vec2 uv, mediump vec3 centre)
{
	mediump float strength = clamp(temporal.dropParams.z, 0.0, 1.0);
	if(strength <= 0.001)
		return centre;
	vec2 texel = 1.0 / ImageSize();
#if RW_POSTFX_NATIVE && RW_POSTFX_INTEGER_STENCIL
	ivec2 px = ivec2(gl_FragCoord.xy);
	mediump vec3 n = FetchNativeScene(px + ivec2( 0, -1));
	mediump vec3 s = FetchNativeScene(px + ivec2( 0,  1));
	mediump vec3 w = FetchNativeScene(px + ivec2(-1,  0));
	mediump vec3 e = FetchNativeScene(px + ivec2( 1,  0));
#else
	mediump vec3 n = SampleColour(uv + vec2( 0.0, -texel.y));
	mediump vec3 s = SampleColour(uv + vec2( 0.0,  texel.y));
	mediump vec3 w = SampleColour(uv + vec2(-texel.x,  0.0));
	mediump vec3 e = SampleColour(uv + vec2( texel.x,  0.0));
#endif
	mediump float mn = min(Luma(centre), min(min(Luma(n), Luma(s)), min(Luma(w), Luma(e))));
	mediump float mx = max(Luma(centre), max(max(Luma(n), Luma(s)), max(Luma(w), Luma(e))));
	mediump float hitMin = mn / max(4.0 * mx, 1e-4);
	mediump float hitMax = (1.0 - mx) / max(4.0 * (1.0 - mn), 1e-4);
	mediump float lobe = clamp(-min(hitMin, hitMax), -0.1875, 0.0) * strength;
	mediump vec3 sharp = (centre + lobe * (n + s + w + e)) / (1.0 + 4.0 * lobe);
	if(temporal.dropParams.w > 0.5)
		return max(sharp, vec3(0.0));
	return clamp(sharp, vec3(0.0), vec3(1.0));
}

// Optional PCVR HDR bloom (5-mip dual-filter Kawase pyramid when comfortParams.z > 0.5,
// else compact 5-tap fallback) + soft ACES filmic tonemapping + optional half-res GTAO.
mediump vec3 ApplyHdrBloomAndTonemap(vec2 uv, mediump vec3 colour)
{
	if(temporal.comfortParams.w > 0.001){
		mediump float ao = textureLod(gtaoTexture, vec3(uv, float(gl_ViewIndex)), 0.0).r;
		colour *= mix(1.0, ao, clamp(temporal.comfortParams.w, 0.0, 0.85));
	}
	if(temporal.dropParams.w <= 0.5)
		return colour;
	mediump vec3 bloom;
	if(temporal.comfortParams.z > 0.5){
		bloom = textureLod(bloomTexture, vec3(uv, float(gl_ViewIndex)), 0.0).rgb * 0.22;
	}else{
		vec2 stepPx = 2.0 / ImageSize();
		mediump vec3 b0 = max(SampleColour(uv + vec2( stepPx.x,  stepPx.y)) - vec3(1.05), vec3(0.0));
		mediump vec3 b1 = max(SampleColour(uv + vec2(-stepPx.x,  stepPx.y)) - vec3(1.05), vec3(0.0));
		mediump vec3 b2 = max(SampleColour(uv + vec2( stepPx.x, -stepPx.y)) - vec3(1.05), vec3(0.0));
		mediump vec3 b3 = max(SampleColour(uv + vec2(-stepPx.x, -stepPx.y)) - vec3(1.05), vec3(0.0));
		mediump vec3 bc = max(colour - vec3(1.05), vec3(0.0));
		bloom = (bc * 0.4 + (b0 + b1 + b2 + b3) * 0.15) * 0.22;
	}
	mediump vec3 x = max(colour + bloom, vec3(0.0));
	// GTA III writes sRGB-encoded colours into the HDR buffer; preserve darks and
	// midtones 1:1 up to the shoulder (0.90) and smoothly compress HDR highlights
	// without lifting overall scene, menu, or PDA brightness.
	const mediump float shoulder = 0.90;
	const mediump float headroom = 1.0 - shoulder;
	mediump vec3 excess = max(x - vec3(shoulder), vec3(0.0));
	mediump vec3 rolled = vec3(shoulder) + headroom * (excess / (excess + vec3(headroom)));
	return clamp(mix(x, rolled, step(vec3(shoulder), x)), 0.0, 1.0);
}

mediump vec3 ApplyFxaa(vec2 uv, mediump vec3 middle)
{
	vec2 texel = 1.0 / ImageSize();
#if RW_POSTFX_NATIVE && RW_POSTFX_INTEGER_STENCIL
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	mediump vec3 nw = FetchNativeScene(pixel + ivec2(-1, -1));
	mediump vec3 ne = FetchNativeScene(pixel + ivec2( 1, -1));
	mediump vec3 sw = FetchNativeScene(pixel + ivec2(-1,  1));
	mediump vec3 se = FetchNativeScene(pixel + ivec2( 1,  1));
#else
	mediump vec3 nw = SampleColour(uv + vec2(-1.0, -1.0) * texel);
	mediump vec3 ne = SampleColour(uv + vec2( 1.0, -1.0) * texel);
	mediump vec3 sw = SampleColour(uv + vec2(-1.0,  1.0) * texel);
	mediump vec3 se = SampleColour(uv + vec2( 1.0,  1.0) * texel);
#endif
	mediump float lm = Luma(middle);
	mediump float lnw = Luma(nw);
	mediump float lne = Luma(ne);
	mediump float lsw = Luma(sw);
	mediump float lse = Luma(se);
	mediump float lmin = min(lm, min(min(lnw, lne), min(lsw, lse)));
	mediump float lmax = max(lm, max(max(lnw, lne), max(lsw, lse)));

	// Most of a Vice City frame is low contrast. Avoid the four directional
	// samples there, saving bandwidth on the Quest tiler.
	if(lmax - lmin < max(0.0312, lmax * 0.125))
		return middle;

	vec2 direction = vec2(-((lnw + lne) - (lsw + lse)),
	                       ((lnw + lsw) - (lne + lse)));
	float reduce = max((lnw + lne + lsw + lse) * 0.03125,
	                   0.0078125);
	direction = clamp(direction /
	                  (min(abs(direction.x), abs(direction.y)) + reduce),
	                  vec2(-8.0), vec2(8.0)) * texel;
	mediump vec3 a = 0.5 * (
		SampleColour(uv + direction * (1.0 / 3.0 - 0.5)) +
		SampleColour(uv + direction * (2.0 / 3.0 - 0.5)));
	mediump vec3 b = a * 0.5 + 0.25 * (
		SampleColour(uv + direction * -0.5) +
		SampleColour(uv + direction *  0.5));
	mediump float lb = Luma(b);
	return (lb < lmin || lb > lmax) ? a : b;
}

mediump vec3 FetchScene(ivec2 pixel)
{
	ivec2 size = ivec2(ImageSize());
	return texelFetch(sceneColour,
		ivec3(clamp(pixel, ivec2(0), size-ivec2(1)),
		      int(gl_ViewIndex)), 0).rgb;
}

mediump float Sgsr2FastLanczos(mediump float base)
{
	mediump float y = base-1.0;
	mediump float y2 = y*y;
	return (0.75*y+y2)*y2;
}

// Official Qualcomm SGSR2 two-pass fragment Upscale stage, adapted to the
// two-layer OpenXR target. Binding 1 contains the Convert pass result for this
// mode; binding 4 is the previous resolved output.
mediump vec3 ApplyOfficialSgsr2(vec2 uv)
{
	vec2 renderSize = ImageSize();
	vec2 outputSize = OutputSize();
	vec2 renderRcp = 1.0/renderSize;
	vec2 jitter = temporal.sgsrParams.xy;
	vec2 jitterUv = clamp(uv+jitter*renderRcp, vec2(0.0), vec2(1.0));
	ivec2 inputPos = ivec2(jitterUv*renderSize);
	vec4 mda = textureLod(sceneMotion,
		vec3(jitterUv, float(gl_ViewIndex)), 0.0);
	vec2 motion = mda.xy;
	vec2 previousUv = clamp(uv-0.5*motion,
	                            vec2(0.0), vec2(1.0));
	mediump vec3 history = textureLod(sceneHistory,
		vec3(previousUv, float(gl_ViewIndex)), 0.0).rgb;

	float viewportScale = outputSize.x/renderSize.x;
	float areaScale = (outputSize.x*outputSize.y)/
	                  max(renderSize.x*renderSize.y, 1.0);
	float varianceScale = min(20.0, pow(areaScale, 3.0));
	float depthFactor = mda.z;
	float biasMin = max(1.0, 0.3+0.3*viewportScale);
	float kernelBias = mix(viewportScale, biasMin, 0.25*depthFactor)*0.5;
	float kernelBias2 = kernelBias*kernelBias;
	float motionViewportLength = length(motion*outputSize);
	// SGSR2's reference rejection is deliberately very aggressive while the
	// camera moves. In VR that means normal head rotation continually falls
	// back to the low-resolution current frame, so the accumulated AA appears
	// only while the head is still. Camera-only motion is already reprojected
	// by the exact per-eye matrices; cap only its rejection pressure. Preserve
	// the stock response for pixels carrying real object/root velocity.
	float rejectionMotionLength = mix(
		min(motionViewportLength, 10.0), motionViewportLength, mda.w);
	float curveBias = mix(-2.0, -3.0,
		clamp(rejectionMotionLength*0.02, 0.0, 1.0));
	vec2 sourcePos = vec2(inputPos)+vec2(0.5)-jitter;
	vec2 sourceDelta = sourcePos-uv*renderSize;

	// Qualcomm's reference upscaler performs colour, kernel and variance work
	// at mediump on Adreno. Keep coordinates/motion highp, but do not pay FP32
	// for the five-tap colour box at every output pixel in both eyes.
	mediump vec4 upsample = vec4(0.0);
	mediump vec3 boxCenter = vec3(0.0);
	mediump vec3 boxVariance = vec3(0.0);
	mediump float boxWeight = 0.0;
	mediump vec3 boxMin = vec3(65504.0);
	mediump vec3 boxMax = vec3(-65504.0);
	const ivec2 taps[5] = ivec2[5](
		ivec2(0, 1), ivec2(1, 0), ivec2(-1, 0),
		ivec2(0, 0), ivec2(0, -1));
	for(int i = 0; i < 5; i++){
		mediump vec3 colour = FetchScene(inputPos+taps[i]);
		vec2 offset = sourceDelta+vec2(taps[i]);
		mediump float distance2 = dot(offset, offset);
		mediump float base = clamp(distance2*kernelBias2, 0.0, 1.0);
		mediump float weight = Sgsr2FastLanczos(base);
		upsample += vec4(colour*weight, weight);
		mediump float varianceWeight = exp(distance2*curveBias);
		boxMin = min(boxMin, colour);
		boxMax = max(boxMax, colour);
		mediump vec3 weighted = colour*varianceWeight;
		boxCenter += weighted;
		boxVariance += colour*weighted;
		boxWeight += varianceWeight;
	}
	boxWeight = 1.0/max(boxWeight, 1.0e-7);
	boxCenter *= boxWeight;
	boxVariance = sqrt(abs(boxVariance*boxWeight-boxCenter*boxCenter));
	upsample.rgb = clamp(upsample.rgb/max(upsample.a, 1.0e-7),
	                     boxMin-vec3(0.075), boxMax+vec3(0.075));
	upsample.a /= 3.0;

	float baseUpdate = 1.0-depthFactor;
	baseUpdate = min(baseUpdate, mix(baseUpdate, upsample.a*10.0,
		clamp(10.0*rejectionMotionLength, 0.0, 1.0)));
	baseUpdate = min(baseUpdate, mix(baseUpdate, upsample.a,
		clamp(rejectionMotionLength*0.05, 0.0, 1.0)));
	float boxScale = max(depthFactor,
		clamp(rejectionMotionLength*0.05, 0.0, 1.0));
	mediump vec3 scaledVariance =
		boxVariance*mix(varianceScale, 1.0, boxScale);
	mediump vec3 constrainedMin = max(boxMin, boxCenter-scaledVariance);
	mediump vec3 constrainedMax = min(boxMax, boxCenter+scaledVariance);
	mediump vec3 clampedHistory =
		clamp(history, constrainedMin, constrainedMax);
	float contribution =
		(any(greaterThan(constrainedMin, history)) ||
		 any(greaterThan(history, constrainedMax))) ? 0.0 : 1.0;
	history = mix(clampedHistory, history, contribution);
	// Only relax a rejected static-history sample while the HMD is genuinely
	// moving. The old unconditional floor retained stale history through tiny
	// tracking motion and could feel like temporal drag while standing still.
	float cameraMotionPressure = (1.0-mda.w)*smoothstep(
		1.5, 12.0, motionViewportLength);
	float blendContribution = mda.w > 0.5 ? contribution :
		max(contribution, 0.12*cameraMotionPressure);
	float baseAlpha = mix(
		min(baseUpdate, 0.1), baseUpdate, blendContribution);
	float alpha = clamp(upsample.a/max(1.192e-7, baseAlpha+upsample.a) +
	                    temporal.sgsrParams.w, 0.0, 1.0);
	// Bound recursive history age in VR. With synthetic jitter removed, natural
	// HMD motion supplies new sub-pixel coverage; keeping at least 38% of the
	// current frame while still and 55% during a turn prevents the world from
	// subtly lagging behind the head without switching temporal AA fully off.
	if(mda.w < 0.5)
		alpha = max(alpha, mix(0.38, 0.55, cameraMotionPressure));
	if(temporal.temporalParams.z < 0.5)
		alpha = 1.0;
	return mix(history, upsample.rgb, alpha);
}

#if RW_POSTFX_NATIVE
// The native pipeline's CPU eligibility check proves normalized input and
// coefficients. Evaluate the uniform recurrence independently of source RGB;
// the driver can move this gain into its preamble instead of repeating five
// clamped colour steps at every pixel. Keep the general path unchanged.
mediump float ColourFilterGain(mediump float colour, mediump float alpha)
{
	mediump float gain = 1.0f;
	for(int i = 0; i < 5; i++)
		gain = (1.0f-alpha) + gain*(colour*alpha);
	return gain;
}
#endif

void main()
{
	if(postFx.mode.x == 2u){
		StoreBoth(vec4(0.0, 0.0, 0.0, 1.0));
		return;
	}
	vec2 uv = gl_FragCoord.xy / OutputSize();
#if !RW_POSTFX_NATIVE
	if(postFx.upscale.z == 1u){
		vec2 motion = SampleCombinedMotion(uv);
		mediump vec3 source = SampleColour(uv);
		if(postFx.mode.y != 0u)
			source = ApplyFxaa(uv, source);
		// A normal 72 Hz head turn moves only a few hundredths of NDC per
		// frame. The old x4 display looked almost uniformly grey even when the
		// vectors were correct. Amplify magnitude for diagnosis and retain the
		// source image underneath so menus, geometry and the tested object stay
		// readable. Direction is encoded as red/cyan for X and green/magenta
		// for Y; stationary pixels keep a neutral grey tint.
		float rawMagnitude = length(motion);
		// Suppress floating-point/reprojection noise, then apply a strictly
		// linear diagnostic gain. The previous square-root curve amplified tiny
		// stationary errors into full rainbow flicker.
		mediump float magnitude = rawMagnitude > 2.0e-5 ?
			clamp((rawMagnitude-2.0e-5)*64.0, 0.0, 1.0) : 0.0;
		mediump vec2 direction = rawMagnitude > 1.0e-7 ?
			motion/rawMagnitude : vec2(0.0);
		mediump vec3 directionColour = clamp(vec3(
			0.5+0.5*direction.x,
			0.5+0.5*direction.y,
			0.5-0.25*(direction.x+direction.y)), vec3(0.0), vec3(1.0));
		mediump vec3 motionColour = mix(vec3(0.5), directionColour, magnitude);
		StoreBoth(vec4(mix(source, motionColour, 0.58), 1.0));
		return;
	}
	if(postFx.upscale.z == 5u){
		mediump float sceneAlpha = (temporal.comfortParams.y > 0.5) ? SampleColourAlpha(uv).a : 1.0;
		mediump vec4 source = (temporal.comfortParams.y > 0.5 && sceneAlpha < 0.01)
			? vec4(0.0, 0.0, 0.0, 0.0)
			: vec4(ApplyHdrBloomAndTonemap(uv, ApplyRcas(uv, ApplyOfficialSgsr2(uv))), sceneAlpha);
		if(postFx.mode.x != 1u){
			StoreBoth(source);
			return;
		}
		mediump float alpha = postFx.blurColour.a;
		mediump vec4 previous = source;
		mediump vec4 destination = source;
		for(int i = 0; i < 5; i++){
			mediump vec4 filtered = destination * (1.0 - alpha) +
			                previous * postFx.blurColour * alpha;
			previous = clamp(filtered, 0.0, 1.0);
		}
		outResolvedHistory = vec4(source.rgb, 1.0);
		outColour = DisplayColour(vec4(previous.rgb, source.a));
		return;
	}
	const bool temporalEnabled =
		postFx.upscale.z == 2u || postFx.upscale.z == 3u ||
		postFx.upscale.z == 4u;
#endif
#if RW_POSTFX_NATIVE && RW_POSTFX_INTEGER_STENCIL
	mediump vec4 rawScene = FetchNativeSceneAlpha(ivec2(gl_FragCoord.xy));
#else
	mediump vec4 rawScene = SampleColourAlpha(uv);
#endif
	mediump float outAlpha = (temporal.comfortParams.y > 0.5) ? clamp(rawScene.a, 0.0, 1.0) : 1.0;
	if(temporal.comfortParams.y > 0.5 && outAlpha < 0.01){
		StoreBoth(vec4(0.0, 0.0, 0.0, 0.0));
		return;
	}
	mediump vec4 source = vec4(rawScene.rgb, outAlpha);
	if(postFx.mode.y != 0u)
		source.rgb = ApplyFxaa(uv, source.rgb);
#if !RW_POSTFX_NATIVE
	if(temporalEnabled)
		source.rgb = ApplyTemporalStabilizer(uv, source.rgb);
#endif
	source.rgb = ApplyRcas(uv, source.rgb);
	source.rgb = ApplyHdrBloomAndTonemap(uv, source.rgb);
	if(postFx.mode.x != 1u){
		StoreBoth(vec4(source.rgb, outAlpha));
		return;
	}

	// Exact POSTFX_NORMAL colour filter used by re3 (GTA III colourfilterIII).
	mediump float alpha = postFx.blurColour.a;
#if RW_POSTFX_NATIVE
	mediump vec3 gain = vec3(ColourFilterGain(postFx.blurColour.r, alpha),
	                 ColourFilterGain(postFx.blurColour.g, alpha),
	                 ColourFilterGain(postFx.blurColour.b, alpha));
	mediump vec4 previous = vec4(source.rgb*gain, outAlpha);
#else
	mediump vec4 destination = source;
	mediump vec4 previous = destination;
	for(int i = 0; i < 5; i++){
		mediump vec4 filtered = destination * (1.0 - alpha) +
		                previous * postFx.blurColour * alpha;
		previous = clamp(filtered, 0.0, 1.0);
	}
#endif
	// History remains in linear game colour so the Liberty City colour filter is
	// never applied twice when the result comes back on the next frame.
	outResolvedHistory = vec4(source.rgb, 1.0);
	outColour = DisplayColour(vec4(previous.rgb, outAlpha));
}
