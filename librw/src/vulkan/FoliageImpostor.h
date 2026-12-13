#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace FoliageImpostor
{

// ---------------------------------------------------------------------------
// Hemisphere octahedral mapping (GTA Z-up world coordinates)
// ---------------------------------------------------------------------------

inline void EncodeHemiOctahedron(float dx, float dy, float dz, float &u, float &v)
{
	const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
	if(len <= 1e-6f){
		u = 0.5f;
		v = 0.5f;
		return;
	}
	float x = dx / len;
	float y = dy / len;
	float z = std::max(0.0f, dz / len);
	const float l1 = std::fabs(x) + std::fabs(y) + z;
	if(l1 <= 1e-6f){
		u = 0.5f;
		v = 0.5f;
		return;
	}
	x /= l1;
	y /= l1;
	// Rotate diamond by 45 degrees so it fills [-1, 1]^2, then map to [0, 1]^2
	const float ox = x + y;
	const float oy = x - y;
	u = std::clamp(ox * 0.5f + 0.5f, 0.0f, 1.0f);
	v = std::clamp(oy * 0.5f + 0.5f, 0.0f, 1.0f);
}

inline void DecodeHemiOctahedron(float u, float v, float &dx, float &dy, float &dz)
{
	const float ox = std::clamp(u, 0.0f, 1.0f) * 2.0f - 1.0f;
	const float oy = std::clamp(v, 0.0f, 1.0f) * 2.0f - 1.0f;
	const float x = 0.5f * (ox + oy);
	const float y = 0.5f * (ox - oy);
	const float z = std::max(0.0f, 1.0f - std::fabs(x) - std::fabs(y));
	const float len = std::sqrt(x * x + y * y + z * z);
	if(len <= 1e-6f){
		dx = 0.0f; dy = 0.0f; dz = 1.0f;
		return;
	}
	dx = x / len;
	dy = y / len;
	dz = z / len;
}

inline void SelectAtlasCell(float viewX, float viewY, float viewZ,
                            uint32_t gridDim,
                            uint32_t &outCellX, uint32_t &outCellY,
                            float &outU0, float &outV0, float &outCellScale)
{
	if(gridDim == 0) gridDim = 1;
	float u = 0.5f, v = 0.5f;
	EncodeHemiOctahedron(viewX, viewY, viewZ, u, v);
	const float maxIdx = float(gridDim - 1u);
	outCellX = std::min(gridDim - 1u, uint32_t(std::floor(u * maxIdx + 0.5f)));
	outCellY = std::min(gridDim - 1u, uint32_t(std::floor(v * maxIdx + 0.5f)));
	outCellScale = 1.0f / float(gridDim);
	outU0 = float(outCellX) * outCellScale;
	outV0 = float(outCellY) * outCellScale;
}

// ---------------------------------------------------------------------------
// Local offline octahedral impostor atlas cache (LCVIMP01)
// ---------------------------------------------------------------------------

constexpr const char *CacheFileName = "foliage-impostor-cache.bin";
constexpr size_t HeaderSize = 20;
constexpr size_t EntrySize = 56;
constexpr uint32_t MaxEntries = 4096;
constexpr uint32_t MaxAtlasDimension = 4096;

inline uint64_t ReadLE(const uint8_t *data, size_t bytes)
{
	uint64_t value = 0;
	for(size_t i = 0; i < bytes; ++i)
		value |= uint64_t(data[i]) << (i * 8);
	return value;
}

inline std::string NormalizeModelName(const char *name)
{
	std::string out;
	if(!name) return out;
	for(size_t i = 0; i < 32 && name[i] != '\0'; ++i)
		out.push_back(char(std::tolower(static_cast<unsigned char>(name[i]))));
	return out;
}

struct AtlasEntry
{
	uint64_t offset = 0;
	uint16_t atlasWidth = 0;
	uint16_t atlasHeight = 0;
	uint8_t gridDim = 0;
	uint8_t blockDim = 0; // 0 = RGBA8, 4/6/8 = ASTC
	float halfWidth = 0.0f;
	float halfHeight = 0.0f;
	float centerZ = 0.0f;
	uint8_t flags = 0;
	uint32_t dataBytes = 0;

	bool Validate() const
	{
		if(atlasWidth == 0 || atlasHeight == 0 ||
		   atlasWidth > MaxAtlasDimension || atlasHeight > MaxAtlasDimension ||
		   gridDim < 2 || gridDim > 16 || halfWidth <= 0.0f || halfHeight <= 0.0f)
			return false;
		uint64_t expected = 0;
		if(blockDim == 0){
			expected = uint64_t(atlasWidth) * uint64_t(atlasHeight) * 4u;
		}else if(blockDim == 4 || blockDim == 6 || blockDim == 8){
			const uint64_t bw = (uint64_t(atlasWidth) + blockDim - 1u) / blockDim;
			const uint64_t bh = (uint64_t(atlasHeight) + blockDim - 1u) / blockDim;
			expected = bw * bh * 16u;
		}else{
			return false;
		}
		return expected > 0 && expected <= UINT32_MAX && dataBytes == uint32_t(expected);
	}
};

class AtlasIndex
{
	using File = std::unique_ptr<FILE, decltype(&fclose)>;
	File payload{nullptr, fclose};
	mutable std::mutex fileMutex;
	std::unordered_map<std::string, AtlasEntry> entries;

public:
	bool Open(const std::string &path)
	{
		File file(std::fopen(path.c_str(), "rb"), std::fclose);
		if(!file || std::fseek(file.get(), 0, SEEK_END) != 0)
			return false;
		const long fileSize = std::ftell(file.get());
		if(fileSize < long(HeaderSize) || std::fseek(file.get(), 0, SEEK_SET) != 0)
			return false;
		uint8_t header[HeaderSize];
		if(std::fread(header, 1, sizeof(header), file.get()) != sizeof(header) ||
		   std::memcmp(header, "LCVIMP01", 8) != 0)
			return false;
		const uint64_t indexOffset = ReadLE(header + 8, 8);
		const uint64_t count = ReadLE(header + 16, 4);
		if(count == 0 || count > MaxEntries || indexOffset < HeaderSize ||
		   indexOffset > uint64_t(fileSize) ||
		   count * EntrySize != uint64_t(fileSize) - indexOffset ||
		   std::fseek(file.get(), long(indexOffset), SEEK_SET) != 0)
			return false;

		std::unordered_map<std::string, AtlasEntry> loaded;
		loaded.reserve(size_t(count));
		uint64_t expectedOffset = HeaderSize;
		for(uint64_t i = 0; i < count; ++i){
			uint8_t rec[EntrySize];
			if(std::fread(rec, 1, sizeof(rec), file.get()) != sizeof(rec))
				return false;
			char rawName[33] = {};
			std::memcpy(rawName, rec, 32);
			const std::string key = NormalizeModelName(rawName);
			if(key.empty())
				return false;
			AtlasEntry e;
			e.offset = ReadLE(rec + 32, 8);
			e.atlasWidth = uint16_t(ReadLE(rec + 40, 2));
			e.atlasHeight = uint16_t(ReadLE(rec + 42, 2));
			e.gridDim = rec[44];
			e.blockDim = rec[45];
			e.halfWidth = float(ReadLE(rec + 46, 2)) * 0.01f;
			e.halfHeight = float(ReadLE(rec + 48, 2)) * 0.01f;
			const int16_t zCm = int16_t(uint16_t(ReadLE(rec + 50, 2)));
			e.centerZ = float(zCm) * 0.01f;
			e.flags = rec[52];
			e.dataBytes = uint32_t(ReadLE(rec + 54, 2)) * 16u;
			// If dataBytes exceeds 16-bit*16 (1 MiB), infer exact byte count from Validate
			if(e.dataBytes == 0){
				if(e.blockDim == 0)
					e.dataBytes = uint32_t(e.atlasWidth) * uint32_t(e.atlasHeight) * 4u;
				else if(e.blockDim == 4 || e.blockDim == 6 || e.blockDim == 8)
					e.dataBytes = ((uint32_t(e.atlasWidth) + e.blockDim - 1u) / e.blockDim) *
					              ((uint32_t(e.atlasHeight) + e.blockDim - 1u) / e.blockDim) * 16u;
			}
			if(e.offset != expectedOffset || !e.Validate() ||
			   e.dataBytes > indexOffset - expectedOffset ||
			   !loaded.emplace(key, e).second)
				return false;
			expectedOffset += e.dataBytes;
		}
		if(expectedOffset != indexOffset)
			return false;
		payload = std::move(file);
		entries = std::move(loaded);
		return true;
	}

	const AtlasEntry *Find(const char *modelName) const
	{
		const std::string key = NormalizeModelName(modelName);
		auto it = entries.find(key);
		return it == entries.end() ? nullptr : &it->second;
	}

	bool Read(const AtlasEntry &entry, std::vector<uint8_t> &out) const
	{
		std::lock_guard<std::mutex> lock(fileMutex);
		if(!payload || std::fseek(payload.get(), long(entry.offset), SEEK_SET) != 0)
			return false;
		out.resize(entry.dataBytes);
		return std::fread(out.data(), 1, out.size(), payload.get()) == out.size();
	}

	size_t Count() const { return entries.size(); }
};

// ---------------------------------------------------------------------------
// Runtime distant foliage card reduction (cuts 6-24 crossed cards -> 2-3
// largest orthogonal cards beyond 65 m, slashing alpha overdraw by 50-75%)
// ---------------------------------------------------------------------------

constexpr float kFoliageDistanceLodMeters = 65.0f;
constexpr uint32_t kMinFoliageDecimateIndices = 24; // >= 8 triangles

inline bool ShouldUseFoliageDistanceLod(float distanceSq, float boundRadius)
{
	if(!std::isfinite(distanceSq) || distanceSq <= 0.0f)
		return false;
	const float radius = (std::isfinite(boundRadius) && boundRadius > 0.0f) ? boundRadius : 0.0f;
	return (std::sqrt(distanceSq) - radius) >= kFoliageDistanceLodMeters;
}

inline bool BuildDistantFoliageIndices(const float *positions, uint32_t posStrideFloats,
                                       const uint16_t *indices, uint32_t indexCount,
                                       uint32_t vertexCount,
                                       std::vector<uint16_t> &outIndices)
{
	outIndices.clear();
	if(!positions || posStrideFloats < 3 || !indices ||
	   indexCount < kMinFoliageDecimateIndices || (indexCount % 3) != 0 || vertexCount == 0)
		return false;

	const uint32_t numTris = indexCount / 3;
	struct CardCluster
	{
		float nx = 0, ny = 0, nz = 0; // canonicalized normal (first non-zero component positive)
		float totalArea = 0;
		std::vector<uint32_t> tris;
	};
	std::vector<CardCluster> clusters;

	for(uint32_t t = 0; t < numTris; ++t){
		const uint16_t i0 = indices[t * 3 + 0];
		const uint16_t i1 = indices[t * 3 + 1];
		const uint16_t i2 = indices[t * 3 + 2];
		if(i0 >= vertexCount || i1 >= vertexCount || i2 >= vertexCount)
			return false;
		if(i0 == i1 || i1 == i2 || i0 == i2)
			continue;
		const float *p0 = positions + size_t(i0) * posStrideFloats;
		const float *p1 = positions + size_t(i1) * posStrideFloats;
		const float *p2 = positions + size_t(i2) * posStrideFloats;
		const float ex1 = p1[0] - p0[0], ey1 = p1[1] - p0[1], ez1 = p1[2] - p0[2];
		const float ex2 = p2[0] - p0[0], ey2 = p2[1] - p0[1], ez2 = p2[2] - p0[2];
		const float cx = ey1 * ez2 - ez1 * ey2;
		const float cy = ez1 * ex2 - ex1 * ez2;
		const float cz = ex1 * ey2 - ey1 * ex2;
		const float len = std::sqrt(cx * cx + cy * cy + cz * cz);
		if(!std::isfinite(len) || len <= 1e-6f)
			continue;
		float nx = cx / len, ny = cy / len, nz = cz / len;
		// Canonicalize sign so front/back faces of the same foliage card group together
		if(nx < -1e-4f || (std::fabs(nx) <= 1e-4f && (ny < -1e-4f || (std::fabs(ny) <= 1e-4f && nz < 0.0f)))){
			nx = -nx; ny = -ny; nz = -nz;
		}
		const float area = 0.5f * len;
		int matched = -1;
		for(size_t c = 0; c < clusters.size(); ++c){
			const float d = std::fabs(clusters[c].nx * nx + clusters[c].ny * ny + clusters[c].nz * nz);
			if(d > 0.96f){
				matched = int(c);
				break;
			}
		}
		if(matched >= 0){
			clusters[matched].totalArea += area;
			clusters[matched].tris.push_back(t);
		}else{
			CardCluster cl;
			cl.nx = nx; cl.ny = ny; cl.nz = nz;
			cl.totalArea = area;
			cl.tris.push_back(t);
			clusters.push_back(std::move(cl));
		}
	}

	if(clusters.size() <= 3)
		return false;

	std::sort(clusters.begin(), clusters.end(),
		[](const CardCluster &a, const CardCluster &b){ return a.totalArea > b.totalArea; });

	// Select up to 3 visually dominant, roughly orthogonal canopy planes (e.g. X, Y, and top/horizontal)
	std::vector<size_t> selected;
	selected.push_back(0);
	for(size_t c = 1; c < clusters.size() && selected.size() < 3; ++c){
		bool distinctAngle = true;
		for(size_t s : selected){
			const float d = std::fabs(clusters[c].nx * clusters[s].nx +
			                          clusters[c].ny * clusters[s].ny +
			                          clusters[c].nz * clusters[s].nz);
			if(d > 0.78f){
				distinctAngle = false;
				break;
			}
		}
		if(distinctAngle)
			selected.push_back(c);
	}
	if(selected.size() < 2 && clusters.size() >= 2)
		selected.push_back(1);

	for(size_t s : selected){
		for(uint32_t t : clusters[s].tris){
			outIndices.push_back(indices[t * 3 + 0]);
			outIndices.push_back(indices[t * 3 + 1]);
			outIndices.push_back(indices[t * 3 + 2]);
		}
	}

	// Only accept if we meaningfully reduced overdraw (<= 65% of original indices)
	if(outIndices.size() < 6 || outIndices.size() > size_t(indexCount) * 65u / 100u){
		outIndices.clear();
		return false;
	}
	return true;
}

} // namespace FoliageImpostor
