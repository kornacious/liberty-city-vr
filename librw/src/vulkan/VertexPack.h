#ifndef RW_VULKAN_VERTEX_PACK_H
#define RW_VULKAN_VERTEX_PACK_H

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace rw {
namespace vulkan {

// Split world vertex layout:
// - Stream 0 (binding 0): Position-only (12 B) so Adreno's hardware binning
//   pass and the depth-only shadow pass fetch 12 B/vert instead of 44 B/vert.
// - Stream 1 (binding 1): Packed shading attributes (20 B) keeping FP32 UV0
//   for long tiled roads/walls while packing normals to SNORM8 and [0,1]
//   lightmap UV1 to IEEE FP16.
struct WorldPos
{
	float position[3];
};
static_assert(sizeof(WorldPos) == 12, "WorldPos must remain tightly packed 12 bytes");

struct WorldAttrib
{
	int8_t normal[4];
	uint8_t colour[4];
	float texCoord[2];
	uint16_t texCoord1[2];
};
static_assert(sizeof(WorldAttrib) == 20, "WorldAttrib must remain tightly packed 20 bytes");

inline size_t alignUp16(size_t bytes)
{
	return (bytes + 15u) & ~size_t(15u);
}

inline int8_t packSnorm8(float value)
{
	if(!std::isfinite(value))
		return 0;
	if(value >= 1.0f) return 127;
	if(value <= -1.0f) return -127;
	const float scaled = value * 127.0f;
	return static_cast<int8_t>(scaled >= 0.0f ? (scaled + 0.5f) : (scaled - 0.5f));
}

inline uint16_t packHalf(float value)
{
	uint32_t bits = 0;
	std::memcpy(&bits, &value, sizeof(bits));
	const uint32_t sign = (bits >> 16) & 0x8000u;
	const int32_t exp = static_cast<int32_t>((bits >> 23) & 0xFFu) - 127;
	const uint32_t mant = bits & 0x007FFFFFu;
	if(exp == 128){
		// Clamp NaN/Inf to 0 or max finite half to avoid shader NaN propagation.
		return mant ? static_cast<uint16_t>(sign) : static_cast<uint16_t>(sign | 0x7BFFu);
	}
	if(exp > 15){
		return static_cast<uint16_t>(sign | 0x7BFFu);
	}
	if(exp < -14){
		if(exp < -24)
			return static_cast<uint16_t>(sign);
		const uint32_t fullMant = mant | 0x00800000u;
		const uint32_t shift = static_cast<uint32_t>(-14 - exp + 13);
		const uint32_t sub = (fullMant + (1u << (shift - 1u))) >> shift;
		return static_cast<uint16_t>(sign | sub);
	}
	const uint32_t hExp = static_cast<uint32_t>(exp + 15) << 10;
	const uint32_t rounded = mant + 0x00001000u;
	if(rounded & 0x00800000u){
		const uint32_t nextExp = static_cast<uint32_t>(exp + 16);
		if(nextExp >= 31u)
			return static_cast<uint16_t>(sign | 0x7BFFu);
		return static_cast<uint16_t>(sign | (nextExp << 10));
	}
	return static_cast<uint16_t>(sign | hExp | (rounded >> 13));
}

inline float unpackHalf(uint16_t h)
{
	const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16;
	const uint32_t exp = (h >> 10) & 0x1Fu;
	const uint32_t mant = h & 0x03FFu;
	uint32_t bits = 0;
	if(exp == 0){
		if(mant == 0){
			bits = sign;
		}else{
			int32_t e = -14;
			uint32_t m = mant;
			while((m & 0x0400u) == 0){
				m <<= 1;
				--e;
			}
			m &= 0x03FFu;
			bits = sign | (static_cast<uint32_t>(e + 127) << 23) | (m << 13);
		}
	}else if(exp == 31){
		bits = sign | 0x7F800000u | (mant << 13);
	}else{
		bits = sign | ((exp + 112u) << 23) | (mant << 13);
	}
	float out = 0.0f;
	std::memcpy(&out, &bits, sizeof(out));
	return out;
}

inline void packWorldVertexToStreams(const float pos[3], const float nrm[3],
                                     const uint8_t col[4], const float uv0[2],
                                     const float uv1[2], WorldPos &outPos,
                                     WorldAttrib &outAttrib)
{
	outPos.position[0] = pos[0];
	outPos.position[1] = pos[1];
	outPos.position[2] = pos[2];

	float nx = nrm[0], ny = nrm[1], nz = nrm[2];
	const float lenSq = nx*nx + ny*ny + nz*nz;
	if(std::isfinite(lenSq) && lenSq > 1e-12f){
		const float invLen = 1.0f / std::sqrt(lenSq);
		nx *= invLen; ny *= invLen; nz *= invLen;
	}else{
		nx = 0.0f; ny = 0.0f; nz = 1.0f;
	}
	outAttrib.normal[0] = packSnorm8(nx);
	outAttrib.normal[1] = packSnorm8(ny);
	outAttrib.normal[2] = packSnorm8(nz);
	outAttrib.normal[3] = 0;

	outAttrib.colour[0] = col[0];
	outAttrib.colour[1] = col[1];
	outAttrib.colour[2] = col[2];
	outAttrib.colour[3] = col[3];

	outAttrib.texCoord[0] = uv0[0];
	outAttrib.texCoord[1] = uv0[1];

	outAttrib.texCoord1[0] = packHalf(uv1[0]);
	outAttrib.texCoord1[1] = packHalf(uv1[1]);
}

} // namespace vulkan
} // namespace rw

#endif
