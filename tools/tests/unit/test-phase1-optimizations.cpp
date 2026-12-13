#include "OpaqueMeshBatch.h"
#include "UniformAlphaPolicy.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

void Expect(bool ok, const char *msg)
{
	if(!ok){
		std::fprintf(stderr, "FAIL: %s\n", msg);
		std::exit(1);
	}
}

void TestBlockLayerBytes()
{
	using StaticArrayBatch::BlockLayerBytes;
	using StaticArrayBatch::LayerBytes;

	// ASTC 6x6 matches legacy LayerBytes(..., true)
	Expect(BlockLayerBytes(64, 64, 6, 6, 16) == LayerBytes(64, 64, true),
	       "ASTC 6x6 64x64 matches LayerBytes");
	Expect(BlockLayerBytes(128, 128, 6, 6, 16) == LayerBytes(128, 128, true),
	       "ASTC 6x6 128x128 matches LayerBytes");

	// BC1 (4 bpp = 8 bytes per 4x4 block) and BC2/BC3 (8 bpp = 16 bytes per 4x4 block)
	Expect(BlockLayerBytes(64, 64, 4, 4, 8) == 2048u, "BC1 64x64 = 2048 B");
	Expect(BlockLayerBytes(128, 128, 4, 4, 8) == 8192u, "BC1 128x128 = 8192 B");
	Expect(BlockLayerBytes(64, 64, 4, 4, 16) == 4096u, "BC2/BC3 64x64 = 4096 B");
	Expect(BlockLayerBytes(128, 128, 4, 4, 16) == 16384u, "BC2/BC3 128x128 = 16384 B");
	Expect(BlockLayerBytes(10, 10, 4, 4, 8) == 72u, "BC1 10x10 rounds up to 3x3 blocks");
	Expect(BlockLayerBytes(10, 10, 6, 6, 16) == 64u, "ASTC 6x6 10x10 rounds up to 2x2 blocks");
}

void TestBcAlphaScan()
{
	using namespace rw::vulkan::UniformAlphaPolicy;

	// 1. DXT1 opaque (c0 > c1)
	{
		uint8_t blk[8] = { 0xFF, 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF };
		uint8_t minA = 255, maxA = 0;
		Expect(ScanBcAlphaRange(blk, sizeof(blk), 1, minA, maxA), "DXT1 opaque scan succeeds");
		Expect(minA == 255 && maxA == 255, "DXT1 c0 > c1 is strictly [255, 255]");
		UploadedRange r{ 1u, minA, maxA };
		Expect(FromUploadedRange(r, 1, 1.0f, 0.5f) == Solid,
		       "DXT1 opaque skips faint pass");
	}

	// 2. DXT1 3-color mode (c0 <= c1) with punch-through index 3
	{
		uint8_t blk[8] = { 0x00, 0x00, 0xFF, 0xFF, 0x03, 0x00, 0x00, 0x00 };
		uint8_t minA = 255, maxA = 0;
		Expect(ScanBcAlphaRange(blk, sizeof(blk), 1, minA, maxA), "DXT1 cutout scan succeeds");
		Expect(minA == 0 && maxA == 255, "DXT1 cutout yields [0, 255]");
		UploadedRange r{ 1u, minA, maxA };
		Expect(FromUploadedRange(r, 1, 1.0f, 0.5f) == Both,
		       "DXT1 cutout keeps both passes");
	}

	// 3. DXT1 3-color mode (c0 <= c1) with NO index 3 used
	{
		uint8_t blk[8] = { 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00 };
		uint8_t minA = 255, maxA = 0;
		Expect(ScanBcAlphaRange(blk, sizeof(blk), 1, minA, maxA), "DXT1 3-color opaque scan succeeds");
		Expect(minA == 255 && maxA == 255, "DXT1 without index 3 is strictly [255, 255]");
	}

	// 4. DXT3 explicit 4-bit alpha: uniform mid-alpha 0x44 -> 0x44 (68)
	{
		uint8_t blk[16] = {};
		std::memset(blk, 0x44, 8);
		uint8_t minA = 255, maxA = 0;
		Expect(ScanBcAlphaRange(blk, sizeof(blk), 3, minA, maxA), "DXT3 uniform scan succeeds");
		Expect(minA == 0x44 && maxA == 0x44, "DXT3 0x44 nibbles expand to 68");
		UploadedRange r{ 1u, minA, maxA };
		Expect(FromUploadedRange(r, 1, 1.0f, 0.5f) == Faint,
		       "DXT3 low alpha skips solid pass");
	}

	// 5. DXT5 interpolated alpha: uniform opaque (a0=255, a1=255)
	{
		uint8_t blk[16] = {};
		blk[0] = 255;
		blk[1] = 255;
		uint8_t minA = 255, maxA = 0;
		Expect(ScanBcAlphaRange(blk, sizeof(blk), 5, minA, maxA), "DXT5 opaque scan succeeds");
		Expect(minA == 255 && maxA == 255, "DXT5 a0=a1=255 with index 0 yields [255, 255]");
	}

	// 6. DXT5 6-step mode (a0=200 > a1=60), indices select palette 0 (200) and 1 (60)
	{
		uint8_t blk[16] = {};
		blk[0] = 200;
		blk[1] = 60;
		blk[2] = 0x08; // pixel 0 = idx 0 (200), pixel 1 = idx 1 (60), rest = idx 0 (200)
		uint8_t minA = 255, maxA = 0;
		Expect(ScanBcAlphaRange(blk, sizeof(blk), 5, minA, maxA), "DXT5 6-step scan succeeds");
		Expect(minA == 60 && maxA == 200, "DXT5 6-step finds exact [60, 200]");
		UploadedRange r{ 1u, minA, maxA };
		Expect(FromUploadedRange(r, 1, 1.0f, 0.9f) == Faint,
		       "DXT5 max=200 below 0.9 reference skips solid pass");
		Expect(FromUploadedRange(r, 1, 1.0f, 0.1f) == Solid,
		       "DXT5 min=60 above 0.1 reference skips faint pass");
	}

	// 7. DXT5 4-step mode (a0=100 <= a1=200), index 6 maps to 0
	{
		uint8_t blk[16] = {};
		blk[0] = 100;
		blk[1] = 200;
		blk[2] = 0x06; // pixel 0 = idx 6 (0), rest = idx 0 (100)
		uint8_t minA = 255, maxA = 0;
		Expect(ScanBcAlphaRange(blk, sizeof(blk), 5, minA, maxA), "DXT5 4-step scan succeeds");
		Expect(minA == 0 && maxA == 100, "DXT5 4-step index 6 maps to 0");
	}

	// 8. Invalid inputs fail safely
	{
		uint8_t minA = 255, maxA = 0;
		uint8_t dummy[8] = {};
		Expect(!ScanBcAlphaRange(nullptr, 8, 1, minA, maxA), "null pointer rejected");
		Expect(!ScanBcAlphaRange(dummy, 4, 1, minA, maxA), "short DXT1 buffer rejected");
		Expect(!ScanBcAlphaRange(dummy, 8, 5, minA, maxA), "short DXT5 buffer rejected");
		Expect(!ScanBcAlphaRange(dummy, 8, 9, minA, maxA), "unknown DXT format rejected");
	}
}

} // namespace

int main()
{
	TestBlockLayerBytes();
	TestBcAlphaScan();
	std::printf("PASS test-phase1-optimizations\n");
	return 0;
}
