#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace QuestAstcCache
{
constexpr const char *FileName = "texture-cache-astc.bin";
constexpr size_t HeaderSize = 20;
constexpr size_t EntrySizeV1 = 78;
constexpr size_t EntrySizeV2 = 82;
constexpr size_t EntrySize = EntrySizeV1; // backward-compatible alias
constexpr size_t MaxLevels = 13;
constexpr int MaxDimension = 4096;
constexpr uint8_t FlagAlphaWeightedMips = 1u << 0;
constexpr uint8_t FlagAlphaRangeValid = 1u << 1;

inline uint64_t ReadLE(const uint8_t *data, size_t bytes)
{
	uint64_t value = 0;
	for(size_t i = 0; i < bytes; i++)
		value |= uint64_t(data[i]) << (i * 8);
	return value;
}

struct Entry
{
	uint64_t offset;
	uint16_t width, height;
	uint8_t levels, alpha;
	uint8_t flags = 0;
	uint8_t minAlpha = 0;
	uint8_t maxAlpha = 255;
	uint8_t blockDim = 6;
	std::array<uint32_t, MaxLevels> levelSizes = {};
	uint32_t size = 0;

	bool HasAlphaWeightedMips() const { return (flags & FlagAlphaWeightedMips) != 0; }
	bool HasAlphaRange() const { return (flags & FlagAlphaRangeValid) != 0; }

	bool CalculateSizes()
	{
		if(width == 0 || height == 0 || width > MaxDimension || height > MaxDimension ||
		   levels == 0 || levels > MaxLevels || alpha > 1 ||
		   (blockDim != 4 && blockDim != 6 && blockDim != 8) ||
		   (HasAlphaRange() && minAlpha > maxAlpha))
			return false;
		size = 0;
		uint32_t w = width, h = height;
		const uint32_t bd = blockDim;
		for(size_t level = 0; level < levels; level++){
			levelSizes[level] = ((w + bd - 1u) / bd) * ((h + bd - 1u) / bd) * 16u;
			size += levelSizes[level];
			if(w == 1 && h == 1 && level + 1 < levels)
				return false;
			w = std::max(1u, w / 2);
			h = std::max(1u, h / 2);
		}
		return true;
	}
};

class Index
{
	using File = std::unique_ptr<FILE, decltype(&fclose)>;
	File payload{nullptr, fclose};
	mutable std::mutex fileMutex;
	std::unordered_map<std::string, Entry> entries;
	uint8_t formatVersion = 0;

public:
	uint8_t FormatVersion() const { return formatVersion; }

	bool Open(const std::string &source)
	{
		File file(fopen(source.c_str(), "rb"), fclose);
		if(!file || fseek(file.get(), 0, SEEK_END) != 0)
			return false;
		const long fileSize = ftell(file.get());
		if(fileSize < long(HeaderSize) || fseek(file.get(), 0, SEEK_SET) != 0)
			return false;
		uint8_t header[HeaderSize];
		if(fread(header, 1, sizeof(header), file.get()) != sizeof(header))
			return false;
		uint8_t version = 0;
		size_t recordSize = 0;
		if(memcmp(header, "LCVASTC1", 8) == 0){
			version = 1;
			recordSize = EntrySizeV1;
		}else if(memcmp(header, "LCVASTC2", 8) == 0){
			version = 2;
			recordSize = EntrySizeV2;
		}else{
			return false;
		}
		const uint64_t indexOffset = ReadLE(header + 8, 8);
		const uint64_t count = ReadLE(header + 16, 4);
		if(count == 0 || count > 65536 || indexOffset < HeaderSize ||
		   indexOffset > uint64_t(fileSize) || count * recordSize != uint64_t(fileSize) - indexOffset ||
		   fseek(file.get(), long(indexOffset), SEEK_SET) != 0)
			return false;

		std::unordered_map<std::string, Entry> loaded;
		loaded.reserve(size_t(count));
		uint64_t expectedOffset = HeaderSize;
		for(uint64_t i = 0; i < count; i++){
			uint8_t record[EntrySizeV2];
			if(fread(record, 1, recordSize, file.get()) != recordSize)
				return false;
			const std::string key(reinterpret_cast<const char *>(record), 64);
			Entry entry = {};
			entry.offset = ReadLE(record + 64, 8);
			entry.width = uint16_t(ReadLE(record + 72, 2));
			entry.height = uint16_t(ReadLE(record + 74, 2));
			entry.levels = record[76];
			entry.alpha = record[77];
			if(version >= 2){
				entry.flags = record[78];
				entry.minAlpha = record[79];
				entry.maxAlpha = record[80];
				entry.blockDim = record[81];
			}else{
				entry.flags = 0;
				entry.minAlpha = 0;
				entry.maxAlpha = 255;
				entry.blockDim = 6;
			}
			if(key.find_first_not_of("0123456789ABCDEF") != std::string::npos ||
			   entry.offset != expectedOffset || !entry.CalculateSizes() ||
			   entry.size > indexOffset - expectedOffset || !loaded.emplace(key, entry).second)
				return false;
			expectedOffset += entry.size;
		}
		if(expectedOffset != indexOffset)
			return false;
		payload = std::move(file);
		entries = std::move(loaded);
		formatVersion = version;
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
		if(!payload || fseek(payload.get(), long(entry.offset), SEEK_SET) != 0)
			return false;
		blocks.resize(entry.size);
		return fread(blocks.data(), 1, blocks.size(), payload.get()) == blocks.size();
	}
};

inline bool AnalyzeD3d8AlphaRange(const uint8_t *source, size_t sourceSize, uint8_t &outMin, uint8_t &outMax)
{
	if(!source || sourceSize < 88)
		return false;
	const uint32_t format = uint32_t(ReadLE(source + 72, 4));
	const uint16_t width = uint16_t(ReadLE(source + 80, 2));
	const uint16_t height = uint16_t(ReadLE(source + 82, 2));
	const int levels = source[85];
	const int compression = source[87];
	const uint32_t layout = format & 0xf00u;
	const bool paletted = (format & 0x6000u) != 0;
	const bool formatAlpha = (layout == 0x100u || layout == 0x300u || layout == 0x500u);
	const size_t palBytes = (format & 0x4000u) != 0 ? 128u : (paletted ? 1024u : 0u);
	size_t offset = 88u + palBytes;
	if(width < 1 || width > MaxDimension || height < 1 || height > MaxDimension ||
	   levels < 1 || levels > int(MaxLevels) || offset > sourceSize)
		return false;
	if(compression != 0 && compression != 1 && compression != 3 && compression != 5)
		return false;
	if(!paletted && compression == 0 &&
	   layout != 0x100u && layout != 0x200u && layout != 0x300u &&
	   layout != 0x400u && layout != 0x500u && layout != 0x600u)
		return false;

	uint8_t minA = 255;
	uint8_t maxA = 0;
	auto observe = [&](uint8_t a){
		if(a < minA) minA = a;
		if(a > maxA) maxA = a;
	};

	for(int level = 0; level < levels; level++){
		if(sourceSize - offset < 4)
			return false;
		const uint32_t levelSize = uint32_t(ReadLE(source + offset, 4));
		offset += 4;
		const int w = std::max(1, int(width) >> level);
		const int h = std::max(1, int(height) >> level);
		const size_t bpp = (paletted || layout == 0x400u) ? 1u :
			(layout == 0x500u || layout == 0x600u) ? 4u : 2u;
		const size_t expected = compression == 0
			? size_t(w) * size_t(h) * bpp
			: ((size_t(w) + 3u) / 4u) * ((size_t(h) + 3u) / 4u) * (compression == 1 ? 8u : 16u);
		if(levelSize < expected || size_t(levelSize) > sourceSize - offset)
			return false;

		if(!(minA == 0 && maxA == 255)){
			const uint8_t *lvl = source + offset;
			if(compression == 0){
				if(!formatAlpha){
					observe(255);
				}else if(paletted){
					const size_t count = size_t(w) * size_t(h);
					for(size_t i = 0; i < count && !(minA == 0 && maxA == 255); ++i){
						const size_t entryOffset = size_t(lvl[i]) * 4u;
						if(entryOffset + 4u > palBytes)
							return false;
						observe(source[88u + entryOffset + 3u]);
					}
				}else if(bpp == 4u){
					const size_t count = size_t(w) * size_t(h);
					for(size_t i = 0; i < count && !(minA == 0 && maxA == 255); ++i)
						observe(lvl[i * 4u + 3u]);
				}else{
					const size_t count = size_t(w) * size_t(h);
					for(size_t i = 0; i < count && !(minA == 0 && maxA == 255); ++i){
						const uint16_t c = uint16_t(ReadLE(lvl + i * 2u, 2));
						if(layout == 0x100u)
							observe((c >> 15) ? 255 : 0);
						else
							observe(uint8_t(((c >> 12) & 15u) * 17u));
					}
				}
			}else{
				const size_t stride = compression == 1 ? 8u : 16u;
				const uint8_t *p = lvl;
				for(int y = 0; y < h && !(minA == 0 && maxA == 255); y += 4){
					const int rows = std::min(4, h - y);
					for(int x = 0; x < w && !(minA == 0 && maxA == 255); x += 4, p += stride){
						const int cols = std::min(4, w - x);
						if(compression == 1){
							const uint16_t c0 = uint16_t(ReadLE(p, 2));
							const uint16_t c1 = uint16_t(ReadLE(p + 2, 2));
							if(c0 > c1){
								observe(255);
							}else{
								const uint32_t sel = uint32_t(ReadLE(p + 4, 4));
								for(int row = 0; row < rows; ++row){
									for(int col = 0; col < cols; ++col){
										const uint32_t idx = (sel >> ((row * 4 + col) * 2)) & 3u;
										observe(idx == 3u ? 0 : 255);
									}
								}
							}
						}else if(compression == 3){
							const uint64_t aBits = ReadLE(p, 8);
							for(int row = 0; row < rows; ++row){
								for(int col = 0; col < cols; ++col){
									const uint32_t idx = (row * 4 + col) * 4;
									observe(uint8_t(((aBits >> idx) & 15u) * 17u));
								}
							}
						}else{
							int alphas[8];
							alphas[0] = p[0];
							alphas[1] = p[1];
							const int count = alphas[0] > alphas[1] ? 8 : 6;
							for(int i = 2; i < count; ++i)
								alphas[i] = ((count - i) * alphas[0] + (i - 1) * alphas[1]) / (count - 1);
							if(count == 6){ alphas[6] = 0; alphas[7] = 255; }
							const uint64_t aSel = ReadLE(p, 8) >> 16;
							for(int row = 0; row < rows; ++row){
								for(int col = 0; col < cols; ++col){
									const uint32_t idx = (row * 4 + col) * 3;
									observe(uint8_t(alphas[(aSel >> idx) & 7u]));
								}
							}
						}
					}
				}
			}
		}
		offset += levelSize;
	}
	outMin = minA;
	outMax = maxA;
	return true;
}
}
