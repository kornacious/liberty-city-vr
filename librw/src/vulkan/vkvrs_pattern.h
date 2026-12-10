#pragma once
#include <cmath>
#include <cstdint>
#include <vector>

namespace rw {
namespace vulkan {
namespace vrs {

// Vulkan VK_KHR_fragment_shading_rate R8_UINT attachment encoding:
//   bits [3:2] = log2(fragmentWidth), bits [1:0] = log2(fragmentHeight).
inline constexpr uint8_t kRate1x1 = (0u << 2) | 0u; // 0x00
inline constexpr uint8_t kRate1x2 = (0u << 2) | 1u; // 0x01
inline constexpr uint8_t kRate2x1 = (1u << 2) | 0u; // 0x04
inline constexpr uint8_t kRate2x2 = (1u << 2) | 1u; // 0x05

inline uint32_t
attachmentDimension(uint32_t renderExtent, uint32_t texelSize)
{
	if(texelSize == 0)
		texelSize = 16;
	return (renderExtent + texelSize - 1u) / texelSize;
}

// Clamp a preferred 16x16 texel size into the device's legal [min, max] range,
// preserving power-of-two sizing.
inline void
chooseTexelSize(uint32_t minW, uint32_t minH, uint32_t maxW, uint32_t maxH,
                uint32_t *outW, uint32_t *outH)
{
	auto clampPow2 = [](uint32_t pref, uint32_t lo, uint32_t hi) -> uint32_t {
		if(lo == 0) lo = 1;
		if(hi < lo) hi = lo;
		uint32_t v = pref;
		if(v < lo) v = lo;
		if(v > hi) v = hi;
		// Snap down to highest power-of-two >= lo.
		uint32_t p = 1;
		while((p << 1) <= v)
			p <<= 1;
		if(p < lo) p = lo;
		return p;
	};
	*outW = clampPow2(16u, minW, maxW);
	*outH = clampPow2(16u, minH, maxH);
}

// Fill a 2-layer (stereo left/right) radial foveated shading-rate image.
// level: 0 = OFF (all 1x1), 1 = LOW, 2 = MEDIUM, 3 = HIGH, 4 = DYNAMIC (HIGH).
// centerNorm[eye][0..1] are normalized UV gaze centres in [0, 1] (default 0.5, 0.5).
inline void
buildStereoRadialPattern(uint32_t width, uint32_t height, int level,
                         const float centerNorm[2][2],
                         std::vector<uint8_t> &outTexels)
{
	const size_t layerCount = 2;
	const size_t layerSize = (size_t)width * (size_t)height;
	outTexels.assign(layerCount * layerSize, kRate1x1);
	if(width == 0 || height == 0 || level <= 0)
		return;

	// Inner radius (full 1x1) and mid radius (2x1 / 1x2 anisotropic); outside mid is 2x2.
	// Radii are in normalized [-1, +1] half-screen units (1.0 = edge of eye viewport).
	float innerR = 0.72f;
	float midR   = 0.92f;
	if(level == 1){        // LOW
		innerR = 0.68f;
		midR   = 0.90f;
	}else if(level == 2){  // MEDIUM
		innerR = 0.54f;
		midR   = 0.78f;
	}else{                 // HIGH / DYNAMIC
		innerR = 0.40f;
		midR   = 0.64f;
	}

	const float invW = 1.0f / (float)width;
	const float invH = 1.0f / (float)height;
	for(uint32_t eye = 0; eye < 2; ++eye){
		const float cx = centerNorm ? centerNorm[eye][0] : 0.5f;
		const float cy = centerNorm ? centerNorm[eye][1] : 0.5f;
		uint8_t *dst = outTexels.data() + (size_t)eye * layerSize;
		for(uint32_t y = 0; y < height; ++y){
			const float ny = (((float)y + 0.5f) * invH - cy) * 2.0f;
			for(uint32_t x = 0; x < width; ++x){
				const float nx = (((float)x + 0.5f) * invW - cx) * 2.0f;
				const float r = std::sqrt(nx * nx + ny * ny);
				uint8_t code = kRate1x1;
				if(r > midR){
					code = kRate2x2;
				}else if(r > innerR){
					// Stretch coarse shading tangentially/radially along the dominant axis.
					code = (std::fabs(nx) >= std::fabs(ny)) ? kRate2x1 : kRate1x2;
				}
				dst[(size_t)y * width + x] = code;
			}
		}
	}
}

} // namespace vrs
} // namespace vulkan
} // namespace rw
