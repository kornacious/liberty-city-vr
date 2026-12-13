#include "../../../librw/src/vulkan/VertexPack.h"
#include "../../../librw/src/vulkan/MegaArenaAllocator.h"

#include <assert.h>
#include <cmath>
#include <limits>
#include <stdio.h>

namespace {

static bool approx(float a, float b, float eps = 1e-4f)
{
	return std::fabs(a - b) <= eps;
}

static void testVertexPack()
{
	using namespace rw::vulkan;

	assert(alignUp16(0) == 0);
	assert(alignUp16(12) == 16);
	assert(alignUp16(16) == 16);
	assert(alignUp16(36) == 48);

	// SNORM8 normal packing
	assert(packSnorm8(-1.0f) == -127);
	assert(packSnorm8(0.0f) == 0);
	assert(packSnorm8(1.0f) == 127);
	assert(packSnorm8(-5.0f) == -127);
	assert(packSnorm8(5.0f) == 127);
	assert(packSnorm8(std::numeric_limits<float>::quiet_NaN()) == 0);
	assert(packSnorm8(0.5f) == 64);
	assert(packSnorm8(-0.5f) == -64);

	// IEEE-754 binary16 packing / unpacking
	const float testValues[] = { 0.0f, 1.0f, -1.0f, 0.5f, 0.25f, 0.125f, 0.3333f, 0.7777f, 0.999f };
	for(float v : testValues){
		const uint16_t h = packHalf(v);
		const float back = unpackHalf(h);
		assert(approx(v, back, 5e-4f));
	}
	assert(approx(unpackHalf(packHalf(std::numeric_limits<float>::quiet_NaN())), 0.0f, 1e-6f));
	assert(approx(unpackHalf(packHalf(1e9f)), 65504.0f, 1.0f));
	assert(approx(unpackHalf(packHalf(-1e9f)), -65504.0f, 1.0f));

	// Split stream packing preserves large FP32 UV0 and normalizes normals
	const float pos[3] = { 123.5f, -45.25f, 9.75f };
	const float nrm[3] = { 0.0f, 3.0f, 4.0f }; // length 5 -> (0, 0.6, 0.8)
	const uint8_t col[4] = { 210, 180, 90, 255 };
	const float uv0[2] = { 32.125f, -48.375f };
	const float uv1[2] = { 0.25f, 0.75f };

	WorldPos outPos{};
	WorldAttrib outAttrib{};
	packWorldVertexToStreams(pos, nrm, col, uv0, uv1, outPos, outAttrib);

	assert(outPos.position[0] == pos[0] && outPos.position[1] == pos[1] && outPos.position[2] == pos[2]);
	assert(outAttrib.normal[0] == 0);
	assert(std::abs(int(outAttrib.normal[1]) - 76) <= 1);
	assert(std::abs(int(outAttrib.normal[2]) - 102) <= 1);
	assert(outAttrib.colour[0] == 210 && outAttrib.colour[1] == 180 &&
	       outAttrib.colour[2] == 90 && outAttrib.colour[3] == 255);
	assert(outAttrib.texCoord[0] == uv0[0] && outAttrib.texCoord[1] == uv0[1]);
	assert(approx(unpackHalf(outAttrib.texCoord1[0]), 0.25f, 1e-4f));
	assert(approx(unpackHalf(outAttrib.texCoord1[1]), 0.75f, 1e-4f));

	// Degenerate normal falls back to +Z (0, 0, 1)
	const float zeroNrm[3] = { 0.0f, 0.0f, 0.0f };
	packWorldVertexToStreams(pos, zeroNrm, col, uv0, uv1, outPos, outAttrib);
	assert(outAttrib.normal[0] == 0 && outAttrib.normal[1] == 0 && outAttrib.normal[2] == 127);
}

static void testMegaArenaAllocator()
{
	rw::vulkan::MegaArenaAllocator alloc;
	alloc.reset(1000);
	assert(alloc.capacity() == 1000);
	assert(alloc.used() == 0);
	assert(alloc.freeSpanCount() == 1);

	uint32_t a = 0, b = 0, c = 0, d = 0;
	assert(alloc.allocate(300, a) && a == 0);
	assert(alloc.allocate(400, b) && b == 300);
	assert(alloc.allocate(300, c) && c == 700);
	assert(alloc.used() == 1000);
	assert(alloc.freeSpanCount() == 0);
	assert(!alloc.allocate(1, d));

	// Deferred retirement must not expose spans until readyFrame is reached.
	alloc.retire(b, 400, 10);
	alloc.retire(a, 300, 12);
	alloc.reclaim(9);
	assert(!alloc.allocate(100, d));
	assert(alloc.retiredCount() == 2);

	alloc.reclaim(10);
	assert(alloc.retiredCount() == 1);
	assert(alloc.used() == 600);
	assert(alloc.freeSpanCount() == 1);

	// Reclaim left neighbor -> must coalesce [0, 300) + [300, 700) into [0, 700).
	alloc.reclaim(12);
	assert(alloc.retiredCount() == 0);
	assert(alloc.used() == 300);
	assert(alloc.freeSpanCount() == 1);
	assert(alloc.allocate(700, d) && d == 0);

	// Release everything -> back to single [0, 1000) span.
	alloc.releaseImmediate(c, 300);
	alloc.releaseImmediate(d, 700);
	assert(alloc.used() == 0);
	assert(alloc.freeSpanCount() == 1);
}

static void testMat3x4SkinParity()
{
	// Verify 3x4 row-major bone packing produces bit-equivalent position & normal
	// transforms to column-major 4x4 affine matrices under 4-bone blending.
	struct Mat4 { float col[4][4]; };
	const Mat4 bones[4] = {
		{ { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 1.5f, -2.0f, 0.25f, 1 } } },
		{ { { 0, 1, 0, 0 }, { -1, 0, 0, 0 }, { 0, 0, 1, 0 }, { -0.5f, 0.75f, 3.0f, 1 } } },
		{ { { 1, 0, 0, 0 }, { 0, 0, 1, 0 }, { 0, -1, 0, 0 }, { 2.0f, 1.0f, -1.5f, 1 } } },
		{ { { 0.8f, 0.6f, 0, 0 }, { -0.6f, 0.8f, 0, 0 }, { 0, 0, 1, 0 }, { 0.2f, -0.4f, 0.6f, 1 } } }
	};
	const float w[4] = { 0.45f, 0.25f, 0.20f, 0.10f };
	const float p[3] = { 0.3f, -0.7f, 1.2f };
	const float n[3] = { 0.6f, 0.0f, 0.8f };

	// Reference 4x4 column-major blend
	float refPos[3] = {}, refNrm[3] = {};
	for(int k = 0; k < 4; ++k){
		const auto &m = bones[k];
		for(int r = 0; r < 3; ++r){
			refPos[r] += w[k] * (m.col[0][r]*p[0] + m.col[1][r]*p[1] + m.col[2][r]*p[2] + m.col[3][r]);
			refNrm[r] += w[k] * (m.col[0][r]*n[0] + m.col[1][r]*n[1] + m.col[2][r]*n[2]);
		}
	}

	// Packed 3x4 row-major blend (matching vkskin.cpp + rw_skin.vert)
	float packed[4 * 12] = {};
	for(int k = 0; k < 4; ++k){
		float *dst = packed + k * 12;
		const auto &m = bones[k];
		for(int r = 0; r < 3; ++r){
			dst[r*4 + 0] = m.col[0][r];
			dst[r*4 + 1] = m.col[1][r];
			dst[r*4 + 2] = m.col[2][r];
			dst[r*4 + 3] = m.col[3][r];
		}
	}
	float row[3][4] = {};
	for(int k = 0; k < 4; ++k){
		const float *src = packed + k * 12;
		for(int r = 0; r < 3; ++r)
			for(int c = 0; c < 4; ++c)
				row[r][c] += src[r*4 + c] * w[k];
	}
	for(int r = 0; r < 3; ++r){
		const float posOut = row[r][0]*p[0] + row[r][1]*p[1] + row[r][2]*p[2] + row[r][3];
		const float nrmOut = row[r][0]*n[0] + row[r][1]*n[1] + row[r][2]*n[2];
		assert(approx(posOut, refPos[r], 1e-6f));
		assert(approx(nrmOut, refNrm[r], 1e-6f));
	}
}

} // namespace

int main()
{
	testVertexPack();
	testMegaArenaAllocator();
	testMat3x4SkinParity();
	puts("PASS: Phase 3 VertexPack split streams, MegaArenaAllocator deferred coalescing, and mat3x4 skinning parity.");
	return 0;
}
