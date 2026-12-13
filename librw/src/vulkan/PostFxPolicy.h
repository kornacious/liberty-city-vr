#ifndef RW_VULKAN_POSTFX_POLICY_H
#define RW_VULKAN_POSTFX_POLICY_H

#include <stdint.h>
#include <cmath>

namespace rw { namespace vulkan {

enum class NativePostFxVariant { General, Filtered, Integer };
inline NativePostFxVariant selectNativePostFxVariant(bool integerRequested,bool integerAvailable,bool filteredAvailable)
{
	if(integerRequested&&integerAvailable)return NativePostFxVariant::Integer;
	return filteredAvailable?NativePostFxVariant::Filtered:NativePostFxVariant::General;
}

// With normalized source RGB and coefficients, the five colour-filter steps
// stay in [0,1]. Their clamps are redundant and a uniform gain can be factored
// out of the per-pixel work. Unbounded intensity/unknown inputs keep the general
// shader and its original recurrence/clamps.
inline bool canFactorPostFxColour(const float colour[4])
{
	for(unsigned i=0;i<4;++i)
		if(!std::isfinite(colour[i]) || colour[i]<0.0f || colour[i]>1.0f)
			return false;
	return true;
}

inline float factorPostFxChannelGain(float colour, float alpha)
{
	float gain = 1.0f;
	for(int i = 0; i < 5; ++i)
		gain = (1.0f - alpha) + gain * (colour * alpha);
	return gain;
}

struct LocalPostFxParams {
	float mulRgb[3];
	float addRgb[3];
	float vignetteStrength;
	bool needMul;
	bool needAdd;
};

// Collapse pixel-local PostFX (GTA III colour filter gain, comfort vignette,
// and screen fade) into in-pass GMEM blend terms:
//   out = dst * (gain * vig * (1 - fadeA)) + (fadeRgb * fadeA)
inline LocalPostFxParams
computeLocalPostFxParams(uint32_t colourMode, const float blurColour[4],
                         const float screenFade[4], float comfortVignette,
                         bool firstPersonActive, bool meshDebug)
{
	LocalPostFxParams out = { {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f}, 0.0f, false, false };
	float gain[3] = { 1.0f, 1.0f, 1.0f };
	if(colourMode == 2u){
		gain[0] = gain[1] = gain[2] = 0.0f;
	}else if(colourMode == 1u && !meshDebug && canFactorPostFxColour(blurColour)){
		const float alpha = blurColour[3];
		if(alpha > 0.0f){
			gain[0] = factorPostFxChannelGain(blurColour[0], alpha);
			gain[1] = factorPostFxChannelGain(blurColour[1], alpha);
			gain[2] = factorPostFxChannelGain(blurColour[2], alpha);
		}
	}
	float fadeA = (std::isfinite(screenFade[3]) && screenFade[3] > 0.0f) ?
		(screenFade[3] < 1.0f ? screenFade[3] : 1.0f) : 0.0f;
	const float invFade = 1.0f - fadeA;
	for(int i = 0; i < 3; ++i){
		out.mulRgb[i] = gain[i] * invFade;
		const float fc = (std::isfinite(screenFade[i]) && screenFade[i] > 0.0f) ?
			(screenFade[i] < 1.0f ? screenFade[i] : 1.0f) : 0.0f;
		out.addRgb[i] = fc * fadeA;
	}
	out.vignetteStrength = (firstPersonActive && std::isfinite(comfortVignette) &&
	                        comfortVignette > 0.001f) ?
		(comfortVignette < 1.0f ? comfortVignette : 1.0f) : 0.0f;
	out.needMul = out.vignetteStrength > 0.001f ||
		out.mulRgb[0] < 0.9995f || out.mulRgb[1] < 0.9995f || out.mulRgb[2] < 0.9995f;
	out.needAdd = fadeA > 0.0005f &&
		(out.addRgb[0] > 0.0005f || out.addRgb[1] > 0.0005f || out.addRgb[2] > 0.0005f);
	return out;
}

// The small shader implements only native-size copy/FXAA/colour/fade modes.
// Check the actual draw constants as well as the configured mode so stale or
// diagnostic constants always retain the general shader.
inline bool
useNativePostFx(uint32_t width, uint32_t height,
               uint32_t sceneWidth, uint32_t sceneHeight,
               const uint32_t mode[4], const uint32_t upscale[4],
               uint32_t sgsrMode, bool pipelineAvailable, const float colour[4])
{
	return pipelineAvailable && width != 0 && height != 0 &&
		width == sceneWidth && height == sceneHeight &&
		mode[0] <= 2 && mode[1] <= 1 &&
		mode[2] == sceneWidth && mode[3] == sceneHeight &&
		upscale[0] == width && upscale[1] == height &&
		upscale[2] == 0 && sgsrMode == 0 &&
		(mode[0] != 1 || canFactorPostFxColour(colour));
}

} }
#endif
