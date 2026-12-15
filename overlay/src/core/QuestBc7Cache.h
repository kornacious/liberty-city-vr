#pragma once
#ifndef LIBERTYVR_QUEST_BC7_CACHE_H
#define LIBERTYVR_QUEST_BC7_CACHE_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace QuestBc7Cache {

constexpr const char *FileName = "texture-cache-bc7.bin";
constexpr size_t HeaderSize = 20;
constexpr size_t EntrySize = 81; // 64 key + 8 offset + 2 w + 2 h + 1 levels + 1 alpha + 1 flags + 1 minA + 1 maxA
constexpr size_t MaxLevels = 13;
constexpr int MaxDimension = 4096;
constexpr uint8_t FlagAlphaWeightedMips = 1u << 0;
constexpr uint8_t FlagAlphaRangeValid = 1u << 1;

inline uint64_t ReadLE(const uint8_t *data, size_t bytes)
{
	uint64_t value = 0;
	for(size_t i = 0; i < bytes; ++i)
		value |= uint64_t(data[i]) << (i * 8u);
	return value;
}

inline uint32_t Bc7LevelBytes(uint32_t width, uint32_t height)
{
	return ((width + 3u) / 4u) * ((height + 3u) / 4u) * 16u;
}

struct Entry {
	uint64_t offset = 0;
	uint16_t width = 0, height = 0;
	uint8_t levels = 0, alpha = 0;
	uint8_t flags = 0;
	uint8_t minAlpha = 0;
	uint8_t maxAlpha = 255;
	std::array<uint32_t, MaxLevels> levelSizes = {};
	uint32_t size = 0;

	bool HasAlphaWeightedMips() const { return (flags & FlagAlphaWeightedMips) != 0; }
	bool HasAlphaRange() const { return (flags & FlagAlphaRangeValid) != 0; }

	bool CalculateSizes()
	{
		if(width == 0 || height == 0 || width > MaxDimension || height > MaxDimension ||
		   levels == 0 || levels > MaxLevels || alpha > 1 ||
		   (HasAlphaRange() && minAlpha > maxAlpha))
			return false;
		size = 0;
		uint32_t w = width, h = height;
		for(size_t level = 0; level < levels; ++level){
			levelSizes[level] = Bc7LevelBytes(w, h);
			size += levelSizes[level];
			if(w == 1 && h == 1 && level + 1 < levels)
				return false;
			w = std::max(1u, w / 2u);
			h = std::max(1u, h / 2u);
		}
		return true;
	}
};

// Standalone DDS (DX10 DXGI_FORMAT_BC7_UNORM / BC7_UNORM_SRGB) parser for loose
// PCVR mod BC7 textures or offline cache builders.
struct DdsBc7Image {
	uint16_t width = 0, height = 0;
	uint8_t levels = 0;
	std::array<uint32_t, MaxLevels> levelSizes = {};
	std::vector<uint8_t> blocks;
};

inline bool ParseDdsBc7(const uint8_t *data, size_t size, DdsBc7Image &out)
{
	out = DdsBc7Image{};
	// 4 ("DDS ") + 124 (DDS_HEADER) + 20 (DDS_HEADER_DXT10) = 148 bytes.
	if(!data || size < 148)
		return false;
	if(std::memcmp(data, "DDS ", 4) != 0)
		return false;
	if(ReadLE(data + 4, 4) != 124)
		return false;
	const uint32_t height = uint32_t(ReadLE(data + 12, 4));
	const uint32_t width = uint32_t(ReadLE(data + 16, 4));
	uint32_t mipCount = uint32_t(ReadLE(data + 28, 4));
	if(mipCount == 0)
		mipCount = 1;
	// DDS_PIXELFORMAT at offset 76: dwFourCC at offset 84 must be "DX10".
	if(std::memcmp(data + 84, "DX10", 4) != 0)
		return false;
	// DXGI_FORMAT_BC7_UNORM = 98, DXGI_FORMAT_BC7_UNORM_SRGB = 99.
	const uint32_t dxgiFormat = uint32_t(ReadLE(data + 128, 4));
	const uint32_t resourceDim = uint32_t(ReadLE(data + 132, 4)); // 3 = TEXTURE2D
	if((dxgiFormat != 98u && dxgiFormat != 99u) || resourceDim != 3u)
		return false;
	if(width == 0 || height == 0 || width > MaxDimension || height > MaxDimension ||
	   mipCount > MaxLevels)
		return false;

	Entry calc{};
	calc.width = uint16_t(width);
	calc.height = uint16_t(height);
	calc.levels = uint8_t(mipCount);
	calc.alpha = 1;
	if(!calc.CalculateSizes())
		return false;
	if(size - 148u < calc.size)
		return false;

	out.width = calc.width;
	out.height = calc.height;
	out.levels = calc.levels;
	out.levelSizes = calc.levelSizes;
	out.blocks.assign(data + 148, data + 148 + calc.size);
	return true;
}

class Index {
	using File = std::unique_ptr<FILE, decltype(&fclose)>;
	File payload{nullptr, fclose};
	mutable std::mutex fileMutex;
	std::unordered_map<std::string, Entry> entries;
	bool valid = false;

public:
	bool IsOpen() const { return valid; }
	size_t Count() const { return entries.size(); }

	bool ParseFromBuffer(const uint8_t *buf, size_t fileSize,
	                     std::unordered_map<std::string, Entry> &loadedOut) const
	{
		loadedOut.clear();
		if(!buf || fileSize < HeaderSize)
			return false;
		if(std::memcmp(buf, "LCVBC7_1", 8) != 0)
			return false;
		const uint64_t indexOffset = ReadLE(buf + 8, 8);
		const uint64_t count = ReadLE(buf + 16, 4);
		if(count == 0 || count > 65536 || indexOffset < HeaderSize ||
		   indexOffset > uint64_t(fileSize) ||
		   count * EntrySize != uint64_t(fileSize) - indexOffset)
			return false;

		loadedOut.reserve(size_t(count));
		uint64_t expectedOffset = HeaderSize;
		for(uint64_t i = 0; i < count; ++i){
			const uint8_t *record = buf + size_t(indexOffset) + size_t(i) * EntrySize;
			const std::string key(reinterpret_cast<const char *>(record), 64);
			Entry entry{};
			entry.offset = ReadLE(record + 64, 8);
			entry.width = uint16_t(ReadLE(record + 72, 2));
			entry.height = uint16_t(ReadLE(record + 74, 2));
			entry.levels = record[76];
			entry.alpha = record[77];
			entry.flags = record[78];
			entry.minAlpha = record[79];
			entry.maxAlpha = record[80];
			if(key.find_first_not_of("0123456789ABCDEF") != std::string::npos ||
			   entry.offset != expectedOffset || !entry.CalculateSizes() ||
			   entry.size > indexOffset - expectedOffset ||
			   !loadedOut.emplace(key, entry).second)
				return false;
			expectedOffset += entry.size;
		}
		return expectedOffset == indexOffset;
	}

	bool Open(const std::string &source)
	{
		File file(std::fopen(source.c_str(), "rb"), fclose);
		if(!file || std::fseek(file.get(), 0, SEEK_END) != 0)
			return false;
		const long fileSize = std::ftell(file.get());
		if(fileSize < long(HeaderSize) || std::fseek(file.get(), 0, SEEK_SET) != 0)
			return false;
		uint8_t header[HeaderSize];
		if(std::fread(header, 1, sizeof(header), file.get()) != sizeof(header))
			return false;
		if(std::memcmp(header, "LCVBC7_1", 8) != 0)
			return false;
		const uint64_t indexOffset = ReadLE(header + 8, 8);
		const uint64_t count = ReadLE(header + 16, 4);
		if(count == 0 || count > 65536 || indexOffset < HeaderSize ||
		   indexOffset > uint64_t(fileSize) ||
		   count * EntrySize != uint64_t(fileSize) - indexOffset ||
		   std::fseek(file.get(), long(indexOffset), SEEK_SET) != 0)
			return false;

		std::unordered_map<std::string, Entry> loaded;
		loaded.reserve(size_t(count));
		uint64_t expectedOffset = HeaderSize;
		for(uint64_t i = 0; i < count; ++i){
			uint8_t record[EntrySize];
			if(std::fread(record, 1, EntrySize, file.get()) != EntrySize)
				return false;
			const std::string key(reinterpret_cast<const char *>(record), 64);
			Entry entry{};
			entry.offset = ReadLE(record + 64, 8);
			entry.width = uint16_t(ReadLE(record + 72, 2));
			entry.height = uint16_t(ReadLE(record + 74, 2));
			entry.levels = record[76];
			entry.alpha = record[77];
			entry.flags = record[78];
			entry.minAlpha = record[79];
			entry.maxAlpha = record[80];
			if(key.find_first_not_of("0123456789ABCDEF") != std::string::npos ||
			   entry.offset != expectedOffset || !entry.CalculateSizes() ||
			   entry.size > indexOffset - expectedOffset ||
			   !loaded.emplace(key, entry).second)
				return false;
			expectedOffset += entry.size;
		}
		if(expectedOffset != indexOffset)
			return false;
		payload = std::move(file);
		entries = std::move(loaded);
		valid = true;
		return true;
	}

	const Entry *Find(const std::string &key) const
	{
		auto it = entries.find(key);
		return it == entries.end() ? nullptr : &it->second;
	}

	bool Read(const Entry &entry, std::vector<uint8_t> &blocks) const
	{
		std::lock_guard<std::mutex> lock(fileMutex);
		if(!payload || std::fseek(payload.get(), long(entry.offset), SEEK_SET) != 0)
			return false;
		blocks.resize(entry.size);
		return std::fread(blocks.data(), 1, blocks.size(), payload.get()) == blocks.size();
	}
};

} // namespace QuestBc7Cache

#endif // LIBERTYVR_QUEST_BC7_CACHE_H
