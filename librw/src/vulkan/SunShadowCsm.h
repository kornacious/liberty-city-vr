#pragma once
#ifndef LIBERTYVR_SUN_SHADOW_CSM_H
#define LIBERTYVR_SUN_SHADOW_CSM_H

#include <cmath>
#include <cstdint>
#include <cstring>

namespace rw {
namespace vulkan {
namespace SunShadowCsm {

inline constexpr uint32_t kMaxCascades = 3u;

struct CascadeConfig
{
	uint32_t cascadeCount = 1u;
	uint32_t mapSize = 1024u;
	float halfExtents[kMaxCascades] = { 48.0f, 60.0f, 160.0f };
	float depthHalf = 110.0f;
};

inline CascadeConfig DesktopConfig(bool buildingShadows = false)
{
	CascadeConfig c;
	c.cascadeCount = buildingShadows ? 3u : 2u;
	c.mapSize = 2048u;
	c.halfExtents[0] = 10.0f;
	c.halfExtents[1] = 26.0f;
	c.halfExtents[2] = 96.0f;
	c.depthHalf = buildingShadows ? 140.0f : 70.0f;
	return c;
}

inline float ActiveFadeDistance(const CascadeConfig &cfg)
{
	const uint32_t count = (cfg.cascadeCount >= 1u && cfg.cascadeCount <= kMaxCascades)
		? cfg.cascadeCount : 1u;
	const float outer = cfg.halfExtents[count - 1u];
	return outer > 4.0f ? (outer - 4.0f) : outer;
}

inline CascadeConfig MobileConfig()
{
	CascadeConfig c;
	c.cascadeCount = 1u;
	c.mapSize = 1024u;
	c.halfExtents[0] = 48.0f;
	c.halfExtents[1] = 48.0f;
	c.halfExtents[2] = 48.0f;
	c.depthHalf = 110.0f;
	return c;
}

// Builds a texel-snapped orthographic column-major view-projection matrix for one
// directional sun shadow cascade covering [-halfExtent, +halfExtent]^2 around focusPlay.
inline bool BuildCascadeViewProj(float outVp[16],
                                 const float sunDirPlay[3],
                                 const float focusPlay[3],
                                 float halfExtent,
                                 float depthHalf,
                                 uint32_t mapSize)
{
	if(!outVp || !sunDirPlay || !focusPlay || halfExtent <= 0.1f ||
	   depthHalf <= 0.1f || mapSize == 0)
		return false;

	const float sx = sunDirPlay[0], sy = sunDirPlay[1], sz = sunDirPlay[2];
	const float sLenSq = sx * sx + sy * sy + sz * sz;
	if(sLenSq < 1e-4f)
		return false;
	const float invLen = 1.0f / std::sqrt(sLenSq);
	const float lx = sx * invLen;
	const float ly = sy * invLen;
	const float lz = sz * invLen;
	if(ly < 0.08f)
		return false;

	float refX = 0.0f, refY = 1.0f, refZ = 0.0f;
	if(std::fabs(ly) > 0.96f){
		refX = 0.0f; refY = 0.0f; refZ = 1.0f;
	}
	float rx = refY * lz - refZ * ly;
	float ry = refZ * lx - refX * lz;
	float rz = refX * ly - refY * lx;
	const float rLen = std::sqrt(rx * rx + ry * ry + rz * rz);
	if(rLen < 1e-5f)
		return false;
	rx /= rLen; ry /= rLen; rz /= rLen;

	const float ux = ly * rz - lz * ry;
	const float uy = lz * rx - lx * rz;
	const float uz = lx * ry - ly * rx;

	float cx = rx * focusPlay[0] + ry * focusPlay[1] + rz * focusPlay[2];
	float cy = ux * focusPlay[0] + uy * focusPlay[1] + uz * focusPlay[2];
	const float cz = lx * focusPlay[0] + ly * focusPlay[1] + lz * focusPlay[2];
	const float texelWorld = (2.0f * halfExtent) / static_cast<float>(mapSize);
	cx = std::floor(cx / texelWorld) * texelWorld;
	cy = std::floor(cy / texelWorld) * texelWorld;

	const float invH = 1.0f / halfExtent;
	const float inv2D = 1.0f / (2.0f * depthHalf);

	std::memset(outVp, 0, sizeof(float) * 16);
	outVp[0]  = rx * invH;
	outVp[4]  = ry * invH;
	outVp[8]  = rz * invH;
	outVp[12] = -cx * invH;

	outVp[1]  = ux * invH;
	outVp[5]  = uy * invH;
	outVp[9]  = uz * invH;
	outVp[13] = -cy * invH;

	outVp[2]  = -lx * inv2D;
	outVp[6]  = -ly * inv2D;
	outVp[10] = -lz * inv2D;
	outVp[14] = (cz + depthHalf) * inv2D;

	outVp[15] = 1.0f;
	return true;
}

inline bool BuildCascades(float outVp[kMaxCascades][16],
                          const float sunDirPlay[3],
                          const float focusPlay[3],
                          const CascadeConfig &cfg)
{
	const uint32_t count = (cfg.cascadeCount >= 1u && cfg.cascadeCount <= kMaxCascades)
		? cfg.cascadeCount : 1u;
	for(uint32_t i = 0; i < count; ++i){
		if(!BuildCascadeViewProj(outVp[i], sunDirPlay, focusPlay,
		                         cfg.halfExtents[i], cfg.depthHalf, cfg.mapSize))
			return false;
	}
	for(uint32_t i = count; i < kMaxCascades; ++i)
		std::memcpy(outVp[i], outVp[count - 1], sizeof(float) * 16);
	return true;
}

// Restores the constant affine W row [0, 0, 0, 1] on a column-major model
// matrix whose W row may carry packed per-draw root screen motion.
inline void SanitizeAffineModel(float out[16], const float in[16])
{
	std::memcpy(out, in, sizeof(float) * 16);
	out[3]  = 0.0f;
	out[7]  = 0.0f;
	out[11] = 0.0f;
	out[15] = 1.0f;
}

// Selects the finest cascade covering a world-space offset from focusPos.
inline uint32_t SelectCascadeByDistance(float distFromFocus, const CascadeConfig &cfg)
{
	const uint32_t count = (cfg.cascadeCount >= 1u && cfg.cascadeCount <= kMaxCascades)
		? cfg.cascadeCount : 1u;
	for(uint32_t i = 0; i + 1u < count; ++i){
		if(distFromFocus <= cfg.halfExtents[i] * 0.92f)
			return i;
	}
	return count - 1u;
}

} // namespace SunShadowCsm
} // namespace vulkan
} // namespace rw
#endif // LIBERTYVR_SUN_SHADOW_CSM_H
