#include "QuestAstcCache.h"
#include "MeshOptimize.h"
#include "FoliageImpostor.h"
#include "OpaqueMeshBatch.h"
#include "VertexPack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace
{

void Expect(bool cond, const char *msg)
{
	if(!cond){
		std::cerr << "FAIL: " << msg << "\n";
		std::exit(1);
	}
}

void WriteLE(std::vector<uint8_t> &buf, uint64_t val, size_t bytes)
{
	for(size_t i = 0; i < bytes; ++i)
		buf.push_back(uint8_t((val >> (i * 8)) & 0xFFu));
}

void TestQuestAstcCacheV1AndV2()
{
	namespace fs = std::filesystem;
	const fs::path tmpDir = fs::temp_directory_path() / "lcvr_phase4_tests";
	fs::create_directories(tmpDir);

	// 1. Legacy LCVASTC1 backward compatibility
	{
		const fs::path v1Path = tmpDir / "astc_v1.bin";
		const std::string key(64, 'A');
		const uint32_t lvl0 = ((12 + 5) / 6) * ((12 + 5) / 6) * 16; // 64 B
		std::vector<uint8_t> payload(lvl0, 0x5Au);
		const uint64_t indexOffset = QuestAstcCache::HeaderSize + payload.size();

		std::vector<uint8_t> file;
		const char magic[8] = {'L','C','V','A','S','T','C','1'};
		file.insert(file.end(), magic, magic + 8);
		WriteLE(file, indexOffset, 8);
		WriteLE(file, 1, 4);
		file.insert(file.end(), payload.begin(), payload.end());
		file.insert(file.end(), key.begin(), key.end());
		WriteLE(file, QuestAstcCache::HeaderSize, 8);
		WriteLE(file, 12, 2);
		WriteLE(file, 12, 2);
		file.push_back(1); // levels
		file.push_back(1); // alpha

		std::ofstream out(v1Path, std::ios::binary);
		out.write(reinterpret_cast<const char *>(file.data()), std::streamsize(file.size()));
		out.close();

		QuestAstcCache::Index idx;
		Expect(idx.Open(v1Path.string()), "LCVASTC1 cache opens");
		Expect(idx.FormatVersion() == 1, "LCVASTC1 reports version 1");
		const auto *e = idx.Find(key);
		Expect(e != nullptr, "LCVASTC1 entry found");
		Expect(e->blockDim == 6, "LCVASTC1 defaults blockDim to 6");
		Expect(!e->HasAlphaWeightedMips() && !e->HasAlphaRange(), "LCVASTC1 has zero v2 flags");
		std::vector<uint8_t> readBack;
		Expect(idx.Read(*e, readBack) && readBack == payload, "LCVASTC1 payload matches");
	}

	// 2. Upgraded LCVASTC2 with tiered 4x4, 6x6 (mipped + alpha-weighted), and 8x8 entries
	{
		const fs::path v2Path = tmpDir / "astc_v2.bin";
		const std::string key4(64, '4');
		const std::string key6(64, '6');
		const std::string key8(64, '8');

		// 4x4 UI texture 16x16, 1 level -> 4*4*16 = 256 B
		const uint32_t bytes4 = ((16 + 3) / 4) * ((16 + 3) / 4) * 16;
		// 6x6 foliage texture 16x16, 5 levels (16,8,4,2,1):
		//   16->3*3*16=144, 8->2*2*16=64, 4->16, 2->16, 1->16 => 256 B
		const uint32_t bytes6 = 144 + 64 + 16 + 16 + 16;
		// 8x8 LOD texture 32x32, 2 levels (32->4*4*16=256, 16->2*2*16=64 => 320 B)
		const uint32_t bytes8 = 256 + 64;

		std::vector<uint8_t> p4(bytes4, 0x44);
		std::vector<uint8_t> p6(bytes6, 0x66);
		std::vector<uint8_t> p8(bytes8, 0x88);

		const uint64_t off4 = QuestAstcCache::HeaderSize;
		const uint64_t off6 = off4 + p4.size();
		const uint64_t off8 = off6 + p6.size();
		const uint64_t indexOffset = off8 + p8.size();

		std::vector<uint8_t> file;
		const char magic[8] = {'L','C','V','A','S','T','C','2'};
		file.insert(file.end(), magic, magic + 8);
		WriteLE(file, indexOffset, 8);
		WriteLE(file, 3, 4);
		file.insert(file.end(), p4.begin(), p4.end());
		file.insert(file.end(), p6.begin(), p6.end());
		file.insert(file.end(), p8.begin(), p8.end());

		auto writeRec = [&](const std::string &k, uint64_t off, uint16_t w, uint16_t h,
		                    uint8_t lvls, uint8_t alpha, uint8_t flags,
		                    uint8_t minA, uint8_t maxA, uint8_t bd){
			file.insert(file.end(), k.begin(), k.end());
			WriteLE(file, off, 8);
			WriteLE(file, w, 2);
			WriteLE(file, h, 2);
			file.push_back(lvls);
			file.push_back(alpha);
			file.push_back(flags);
			file.push_back(minA);
			file.push_back(maxA);
			file.push_back(bd);
		};
		writeRec(key4, off4, 16, 16, 1, 1, QuestAstcCache::FlagAlphaRangeValid, 0, 255, 4);
		writeRec(key6, off6, 16, 16, 5, 1,
			QuestAstcCache::FlagAlphaWeightedMips | QuestAstcCache::FlagAlphaRangeValid, 12, 240, 6);
		writeRec(key8, off8, 32, 32, 2, 0,
			QuestAstcCache::FlagAlphaWeightedMips | QuestAstcCache::FlagAlphaRangeValid, 255, 255, 8);

		std::ofstream out(v2Path, std::ios::binary);
		out.write(reinterpret_cast<const char *>(file.data()), std::streamsize(file.size()));
		out.close();

		QuestAstcCache::Index idx;
		Expect(idx.Open(v2Path.string()), "LCVASTC2 cache opens");
		Expect(idx.FormatVersion() == 2, "LCVASTC2 reports version 2");

		const auto *e4 = idx.Find(key4);
		const auto *e6 = idx.Find(key6);
		const auto *e8 = idx.Find(key8);
		Expect(e4 && e6 && e8, "All three LCVASTC2 entries found");
		Expect(e4->blockDim == 4 && e4->size == bytes4 && !e4->HasAlphaWeightedMips() && e4->HasAlphaRange(),
			"4x4 entry metadata valid");
		Expect(e6->blockDim == 6 && e6->size == bytes6 && e6->levels == 5 &&
			e6->HasAlphaWeightedMips() && e6->minAlpha == 12 && e6->maxAlpha == 240,
			"6x6 mipped entry metadata valid");
		Expect(e8->blockDim == 8 && e8->size == bytes8 && e8->alpha == 0 && e8->minAlpha == 255,
			"8x8 LOD entry metadata valid");

		std::vector<uint8_t> readBack;
		Expect(idx.Read(*e6, readBack) && readBack == p6, "LCVASTC2 6x6 payload matches");
		Expect(idx.Read(*e8, readBack) && readBack == p8, "LCVASTC2 8x8 payload matches");
	}

	// 3. Reject invalid blockDim / inverted alpha range
	{
		QuestAstcCache::Entry bad = {};
		bad.width = 16; bad.height = 16; bad.levels = 1; bad.alpha = 0; bad.blockDim = 5;
		Expect(!bad.CalculateSizes(), "Reject unsupported blockDim 5");
		bad.blockDim = 6;
		bad.flags = QuestAstcCache::FlagAlphaRangeValid;
		bad.minAlpha = 200; bad.maxAlpha = 100;
		Expect(!bad.CalculateSizes(), "Reject inverted minAlpha > maxAlpha");
	}

	fs::remove_all(tmpDir);
}

void TestForsythVertexCacheOptimizer()
{
	// Build a 16x16 grid (17x17 = 289 verts, 512 tris)
	const uint32_t N = 16;
	const uint32_t V = (N + 1) * (N + 1);
	std::vector<uint16_t> grid;
	grid.reserve(N * N * 6);
	for(uint32_t y = 0; y < N; ++y){
		for(uint32_t x = 0; x < N; ++x){
			const uint16_t v0 = uint16_t(y * (N + 1) + x);
			const uint16_t v1 = uint16_t(v0 + 1);
			const uint16_t v2 = uint16_t(v0 + (N + 1));
			const uint16_t v3 = uint16_t(v2 + 1);
			grid.push_back(v0); grid.push_back(v1); grid.push_back(v3);
			grid.push_back(v0); grid.push_back(v3); grid.push_back(v2);
		}
	}

	// Deterministically scramble triangle order so ACMR is terrible
	const uint32_t numTris = uint32_t(grid.size() / 3);
	std::vector<uint16_t> scrambled(grid.size());
	for(uint32_t i = 0; i < numTris; ++i){
		const uint32_t src = (i * 173u + 29u) % numTris;
		scrambled[i * 3 + 0] = grid[src * 3 + 0];
		scrambled[i * 3 + 1] = grid[src * 3 + 1];
		scrambled[i * 3 + 2] = grid[src * 3 + 2];
	}

	auto collectTriangles = [](const std::vector<uint16_t> &idx){
		std::set<std::tuple<uint16_t, uint16_t, uint16_t>> tris;
		for(size_t i = 0; i < idx.size(); i += 3)
			tris.emplace(idx[i], idx[i + 1], idx[i + 2]);
		return tris;
	};
	const auto beforeSet = collectTriangles(scrambled);
	const double acmrBefore = MeshOptimize::ComputeAcmr(scrambled.data(), uint32_t(scrambled.size()));

	Expect(MeshOptimize::OptimizeVertexCacheForsyth(scrambled.data(), uint32_t(scrambled.size()), V),
		"Forsyth optimizer succeeds on scrambled grid");
	const auto afterSet = collectTriangles(scrambled);
	const double acmrAfter = MeshOptimize::ComputeAcmr(scrambled.data(), uint32_t(scrambled.size()));

	Expect(beforeSet == afterSet, "Forsyth preserves exact triangle set and winding order");
	Expect(acmrBefore > 1.5, "Scrambled grid has poor initial ACMR");
	Expect(acmrAfter < 0.85 && acmrAfter < acmrBefore * 0.6,
		"Forsyth drastically improves ACMR on 32-entry cache");
}

void TestQemSimplifierAndAutoLod()
{
	// 12x12 subdivided planar wall (13x13 = 169 verts, 288 tris) with open boundary
	const uint32_t N = 12;
	const uint32_t V = (N + 1) * (N + 1);
	std::vector<float> pos(V * 3);
	std::vector<float> uv(V * 2);
	for(uint32_t y = 0; y <= N; ++y){
		for(uint32_t x = 0; x <= N; ++x){
			const uint32_t v = y * (N + 1) + x;
			pos[v * 3 + 0] = float(x);
			pos[v * 3 + 1] = float(y);
			pos[v * 3 + 2] = 0.0f;
			uv[v * 2 + 0] = float(x) / float(N);
			uv[v * 2 + 1] = float(y) / float(N);
		}
	}
	std::vector<uint16_t> idx;
	for(uint32_t y = 0; y < N; ++y){
		for(uint32_t x = 0; x < N; ++x){
			const uint16_t v0 = uint16_t(y * (N + 1) + x);
			const uint16_t v1 = uint16_t(v0 + 1);
			const uint16_t v2 = uint16_t(v0 + (N + 1));
			const uint16_t v3 = uint16_t(v2 + 1);
			idx.push_back(v0); idx.push_back(v1); idx.push_back(v3);
			idx.push_back(v0); idx.push_back(v3); idx.push_back(v2);
		}
	}

	MeshOptimize::SimplifyInput input;
	input.positions = pos.data();
	input.posStrideFloats = 3;
	input.uvs = uv.data();
	input.uvStrideFloats = 2;
	input.vertexCount = V;

	std::vector<uint16_t> lod1;
	const uint32_t targetLod1 = uint32_t(idx.size()) * 45u / 100u;
	Expect(MeshOptimize::SimplifyIndexedMeshQem(input, idx.data(), uint32_t(idx.size()),
		targetLod1, 0.05f, lod1), "QEM simplifies planar grid cleanly");
	Expect(lod1.size() <= targetLod1 + 6 && lod1.size() >= 12,
		"QEM reaches LOD1 triangle target");

	// Verify all output triangles are valid, non-degenerate, and keep +Z normal
	for(size_t i = 0; i < lod1.size(); i += 3){
		const uint16_t a = lod1[i], b = lod1[i + 1], c = lod1[i + 2];
		Expect(a < V && b < V && c < V && a != b && b != c && a != c,
			"Simplified triangle indices valid");
		const float ex1 = pos[b * 3 + 0] - pos[a * 3 + 0];
		const float ey1 = pos[b * 3 + 1] - pos[a * 3 + 1];
		const float ex2 = pos[c * 3 + 0] - pos[a * 3 + 0];
		const float ey2 = pos[c * 3 + 1] - pos[a * 3 + 1];
		Expect(ex1 * ey2 - ey1 * ex2 > 1e-4f, "Simplified triangle preserves +Z winding");
	}

	// Verify open boundary vertices remain intact (boundary perimeter still spans [0,N]x[0,N])
	float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
	for(uint16_t v : lod1){
		minX = std::min(minX, pos[v * 3 + 0]);
		maxX = std::max(maxX, pos[v * 3 + 0]);
		minY = std::min(minY, pos[v * 3 + 1]);
		maxY = std::max(maxY, pos[v * 3 + 1]);
	}
	Expect(minX == 0.0f && maxX == float(N) && minY == 0.0f && maxY == float(N),
		"QEM preserves open mesh boundary extents");

	// Auto-LOD distance selection checks
	Expect(MeshOptimize::SelectAutoLodLevel(50.0f * 50.0f, 5.0f, false) == 0,
		"Close building uses LOD0");
	Expect(MeshOptimize::SelectAutoLodLevel(90.0f * 90.0f, 10.0f, false) == 1,
		"Mid-far building (80 m surface dist) uses LOD1");
	Expect(MeshOptimize::SelectAutoLodLevel(150.0f * 150.0f, 10.0f, false) == 2,
		"Far building (140 m surface dist) uses LOD2");
	Expect(MeshOptimize::SelectAutoLodLevel(100.0f * 100.0f, 40.0f, false) == 0,
		"Large radius building (60 m surface dist) stays on LOD0");
	Expect(MeshOptimize::SelectAutoLodLevel(100.0f * 100.0f, 40.0f, true) == 1,
		"Aggressive mode transitions earlier (60 m >= 55 m)");
}

void TestFoliageImpostorMathCacheAndDecimation()
{
	// 1. Hemisphere octahedral round-trip
	const float testDirs[][3] = {
		{0.0f, 0.0f, 1.0f},
		{1.0f, 0.0f, 0.0f},
		{0.0f, 1.0f, 0.0f},
		{-1.0f, 0.0f, 0.0f},
		{0.0f, -1.0f, 0.0f},
		{0.5f, 0.5f, 0.70710678f},
		{-0.6f, 0.3f, 0.7416198f}
	};
	for(const auto &d : testDirs){
		float u = 0, v = 0, rx = 0, ry = 0, rz = 0;
		FoliageImpostor::EncodeHemiOctahedron(d[0], d[1], d[2], u, v);
		Expect(u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f, "Octahedral UV in [0,1]");
		FoliageImpostor::DecodeHemiOctahedron(u, v, rx, ry, rz);
		const float dot = d[0] * rx + d[1] * ry + d[2] * rz;
		Expect(dot > 0.9999f, "Octahedral encode/decode round-trip exact");
	}

	uint32_t cx = 0, cy = 0;
	float u0 = 0, v0 = 0, scale = 0;
	FoliageImpostor::SelectAtlasCell(0.0f, 0.0f, 1.0f, 8, cx, cy, u0, v0, scale);
	Expect(cx < 8 && cy < 8 && std::fabs(scale - 0.125f) < 1e-6f, "8x8 atlas cell valid");

	// 2. Binary LCVIMP01 cache round-trip
	namespace fs = std::filesystem;
	const fs::path tmpPath = fs::temp_directory_path() / "lcvr_phase4_impostor.bin";
	{
		const uint32_t w = 64, h = 64, bd = 6;
		const uint32_t bytes = ((w + bd - 1) / bd) * ((h + bd - 1) / bd) * 16; // 11*11*16 = 1936
		std::vector<uint8_t> payload(bytes, 0xAB);
		const uint64_t indexOffset = FoliageImpostor::HeaderSize + payload.size();

		std::vector<uint8_t> file;
		const char magic[8] = {'L','C','V','I','M','P','0','1'};
		file.insert(file.end(), magic, magic + 8);
		WriteLE(file, indexOffset, 8);
		WriteLE(file, 1, 4);
		file.insert(file.end(), payload.begin(), payload.end());

		std::array<uint8_t, 32> nameBuf = {};
		std::memcpy(nameBuf.data(), "veg_tree3", 9);
		file.insert(file.end(), nameBuf.begin(), nameBuf.end());
		WriteLE(file, FoliageImpostor::HeaderSize, 8);
		WriteLE(file, w, 2);
		WriteLE(file, h, 2);
		file.push_back(6);  // gridDim
		file.push_back(6);  // blockDim = ASTC 6x6
		WriteLE(file, 320, 2); // halfWidth = 3.20 m
		WriteLE(file, 480, 2); // halfHeight = 4.80 m
		WriteLE(file, 250, 2); // centerZ = 2.50 m
		file.push_back(0); // flags
		file.push_back(0); // reserved
		WriteLE(file, bytes / 16, 2);

		std::ofstream out(tmpPath, std::ios::binary);
		out.write(reinterpret_cast<const char *>(file.data()), std::streamsize(file.size()));
		out.close();

		{
			FoliageImpostor::AtlasIndex atlas;
			Expect(atlas.Open(tmpPath.string()), "LCVIMP01 impostor atlas opens");
			Expect(atlas.Count() == 1, "LCVIMP01 entry count == 1");
			const auto *entry = atlas.Find("VEG_TREE3"); // case-insensitive lookup
			Expect(entry != nullptr, "Case-insensitive model lookup finds veg_tree3");
			Expect(entry->gridDim == 6 && entry->blockDim == 6 && entry->dataBytes == bytes,
				"LCVIMP01 metadata matches");
			std::vector<uint8_t> readBack;
			Expect(atlas.Read(*entry, readBack) && readBack == payload, "LCVIMP01 payload matches");
		}
		fs::remove(tmpPath);
	}

	// 3. Distant foliage canopy card decimation: 10 angled quads (20 tris) -> <= 3 cards (<= 6 tris)
	{
		std::vector<float> pos;
		std::vector<uint16_t> idx;
		for(int c = 0; c < 10; ++c){
			const float ang = float(c) * 3.14159265f / 10.0f;
			const float dx = std::cos(ang), dy = std::sin(ang);
			const float sz = (c < 2) ? 3.0f : 1.5f; // make first two orthogonal-ish cards largest
			const uint16_t base = uint16_t(pos.size() / 3);
			pos.insert(pos.end(), {-dx * sz, -dy * sz, 0.0f});
			pos.insert(pos.end(), { dx * sz,  dy * sz, 0.0f});
			pos.insert(pos.end(), { dx * sz,  dy * sz, sz * 2.0f});
			pos.insert(pos.end(), {-dx * sz, -dy * sz, sz * 2.0f});
			idx.push_back(base + 0); idx.push_back(base + 1); idx.push_back(base + 2);
			idx.push_back(base + 0); idx.push_back(base + 2); idx.push_back(base + 3);
		}
		std::vector<uint16_t> reduced;
		Expect(FoliageImpostor::BuildDistantFoliageIndices(
			pos.data(), 3, idx.data(), uint32_t(idx.size()), uint32_t(pos.size() / 3), reduced),
			"Foliage decimation succeeds on 10-card tree");
		Expect(reduced.size() >= 12 && reduced.size() <= 18,
			"10-card tree (60 indices) reduced to 2-3 orthogonal cards (12-18 indices)");
		Expect(!FoliageImpostor::ShouldUseFoliageDistanceLod(50.0f * 50.0f, 3.0f),
			"Tree at 47 m surface distance stays full detail");
		Expect(FoliageImpostor::ShouldUseFoliageDistanceLod(80.0f * 80.0f, 3.0f),
			"Tree at 77 m surface distance switches to distant canopy LOD");
	}
}

} // namespace

int main()
{
	TestQuestAstcCacheV1AndV2();
	TestForsythVertexCacheOptimizer();
	TestQemSimplifierAndAutoLod();
	TestFoliageImpostorMathCacheAndDecimation();

	// Xbox 512x512 block-compressed StaticArrayBatch layer byte budgets & dual UV1 half packing
	{
		const uint32_t astc6x6_512 = StaticArrayBatch::BlockLayerBytes(512, 512, 6, 6, 16);
		const uint32_t rgba_256 = StaticArrayBatch::LayerBytes(256, 256, false);
		Expect(astc6x6_512 == 86u * 86u * 16u && astc6x6_512 < rgba_256,
			"512x512 ASTC 6x6 layer (118 KB) is smaller than 256x256 RGBA8 (262 KB)");
		const uint32_t astc8x8_512 = StaticArrayBatch::BlockLayerBytes(512, 512, 8, 8, 16);
		Expect(astc8x8_512 == 64u * 64u * 16u, "512x512 ASTC 8x8 = 65536 B");
		const uint16_t u1h = rw::vulkan::packHalf(0.75f);
		const uint16_t v1h = rw::vulkan::packHalf(0.25f);
		Expect(std::fabs(rw::vulkan::unpackHalf(u1h) - 0.75f) < 1e-3f &&
			std::fabs(rw::vulkan::unpackHalf(v1h) - 0.25f) < 1e-3f,
			"Dual lightmap UV1 FP16 round-trip accurate");
	}

	std::cout << "PASS: test-phase4-optimizations\n";
	return 0;
}
