#pragma once
#ifndef LIBERTYVR_VR_DYNAMIC_RESOLUTION_H
#define LIBERTYVR_VR_DYNAMIC_RESOLUTION_H

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace VrDynamicResolution {

struct Config
{
	float minScale = 0.65f;
	float maxScale = 1.00f;
	float stepDown = 0.05f;
	float stepUp = 0.03f;
	float highWaterRatio = 0.90f; // GPU ms / frameBudgetMs triggers step down
	float lowWaterRatio = 0.72f;  // GPU ms / frameBudgetMs allows step up
	int downFramesRequired = 3;
	int upFramesRequired = 18;
	uint32_t alignment = 16u;
	uint32_t minExtent = 256u;
};

struct State
{
	float currentScale = 1.0f;
	float smoothedGpuMs = 0.0f;
	int overBudgetStreak = 0;
	int underBudgetStreak = 0;
	uint32_t activeWidth = 0;
	uint32_t activeHeight = 0;
};

inline void Reset(State &s, uint32_t fullWidth = 0, uint32_t fullHeight = 0)
{
	s.currentScale = 1.0f;
	s.smoothedGpuMs = 0.0f;
	s.overBudgetStreak = 0;
	s.underBudgetStreak = 0;
	s.activeWidth = fullWidth;
	s.activeHeight = fullHeight;
}

inline uint32_t QuantizeExtent(uint32_t fullDim, float scale,
                               uint32_t alignment, uint32_t minExtent)
{
	if(fullDim == 0)
		return 0;
	const float clamped = std::clamp(scale, 0.25f, 1.0f);
	uint32_t raw = static_cast<uint32_t>(std::lround(static_cast<double>(fullDim) * clamped));
	const uint32_t align = alignment > 0 ? alignment : 1u;
	raw = (raw / align) * align;
	const uint32_t floorDim = (std::min)(fullDim, minExtent);
	if(raw < floorDim)
		raw = floorDim;
	if(raw > fullDim)
		raw = fullDim;
	return raw;
}

inline void ComputeActiveExtent(uint32_t fullWidth, uint32_t fullHeight,
                                float scale, const Config &cfg,
                                uint32_t &outWidth, uint32_t &outHeight)
{
	outWidth = QuantizeExtent(fullWidth, scale, cfg.alignment, cfg.minExtent);
	outHeight = QuantizeExtent(fullHeight, scale, cfg.alignment, cfg.minExtent);
}

// Updates DRS scale from a fresh GPU frame time sample (milliseconds) and
// display refresh rate (Hz). Returns the new quantized scale in [minScale, maxScale].
inline float Update(State &s, bool enabled, float gpuMs, float refreshRateHz,
                    uint32_t fullWidth, uint32_t fullHeight,
                    const Config &cfg = Config())
{
	if(!enabled || fullWidth == 0 || fullHeight == 0){
		Reset(s, fullWidth, fullHeight);
		return 1.0f;
	}
	const float hz = (refreshRateHz >= 45.0f && refreshRateHz <= 240.0f)
		? refreshRateHz : 72.0f;
	const float frameBudgetMs = 1000.0f / hz;

	if(gpuMs > 0.05f && gpuMs < 250.0f){
		if(s.smoothedGpuMs <= 0.0f)
			s.smoothedGpuMs = gpuMs;
		else
			s.smoothedGpuMs = s.smoothedGpuMs * 0.70f + gpuMs * 0.30f;

		const float ratio = s.smoothedGpuMs / frameBudgetMs;
		if(ratio >= cfg.highWaterRatio){
			s.overBudgetStreak++;
			s.underBudgetStreak = 0;
			if(s.overBudgetStreak >= cfg.downFramesRequired){
				s.currentScale = std::clamp(s.currentScale - cfg.stepDown,
				                            cfg.minScale, cfg.maxScale);
				s.overBudgetStreak = 0;
			}
		}else if(ratio <= cfg.lowWaterRatio){
			s.underBudgetStreak++;
			s.overBudgetStreak = 0;
			if(s.underBudgetStreak >= cfg.upFramesRequired){
				s.currentScale = std::clamp(s.currentScale + cfg.stepUp,
				                            cfg.minScale, cfg.maxScale);
				s.underBudgetStreak = 0;
			}
		}else{
			s.overBudgetStreak = 0;
			s.underBudgetStreak = 0;
		}
	}

	ComputeActiveExtent(fullWidth, fullHeight, s.currentScale, cfg,
	                    s.activeWidth, s.activeHeight);
	return s.currentScale;
}

} // namespace VrDynamicResolution
#endif // LIBERTYVR_VR_DYNAMIC_RESOLUTION_H
