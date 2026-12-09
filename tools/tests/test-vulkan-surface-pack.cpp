#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>

// Verifies exact 32-bit bit-casting of packed Vulkan surfaceProps[2] flags
// (matching vkpipe.cpp / vkim.cpp memcpy + rw_world.frag floatBitsToUint).
static float PackBits(uint32_t bits)
{
	float out = 0.0f;
	static_assert(sizeof(out) == sizeof(bits), "float and uint32_t must both be 32-bit");
	std::memcpy(&out, &bits, sizeof(bits));
	return out;
}

static uint32_t UnpackBits(float value)
{
	uint32_t out = 0u;
	std::memcpy(&out, &value, sizeof(out));
	return out;
}

int main()
{
	// Regression check: naive float conversion drops bit 0 once bit 24 (waterBit) is set.
	constexpr uint32_t kWaterBit = 0x1000000u;
	constexpr uint32_t kLight0 = 0x0000001u;
	constexpr uint32_t kWaterAndLight0 = kWaterBit | kLight0;

	const float naiveFloat = static_cast<float>(kWaterAndLight0);
	assert(static_cast<uint32_t>(naiveFloat) != kWaterAndLight0);

	// Exact bit-casting preserves every bit including waterBit + light 0 + envBits + ownVehicleBit.
	const float packed = PackBits(kWaterAndLight0);
	const uint32_t unpacked = UnpackBits(packed);
	assert(unpacked == kWaterAndLight0);
	assert((unpacked & 0xFFu) == kLight0);
	assert((unpacked & kWaterBit) != 0u);

	constexpr uint32_t kAllFields =
		0xFFu | (0xFFu << 8u) | 0x10000u | (0x3Fu << 17u) | 0x800000u | 0x1000000u;
	assert(UnpackBits(PackBits(kAllFields)) == kAllFields);

	// Debug tint indices 0..4 also round-trip cleanly.
	for(uint32_t tint = 0u; tint <= 4u; ++tint)
		assert(UnpackBits(PackBits(tint)) == tint);

	std::printf("PASS test-vulkan-surface-pack\n");
	return 0;
}
