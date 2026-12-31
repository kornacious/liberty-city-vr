// Build-time wireframe map generator for Liberty City VR Dedicated Server.
// Extracts compact vector coastlines (islands, bridges, piers, dams) and road
// centerlines for Stock Liberty City (from re3 gamefiles/models/menu.txd) and
// optionally Upstate Liberty (from ul.dir / ul.img), emitting a C++ header so
// libertyvr-server runs with zero game-data access at runtime.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <queue>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

struct ImageRGBA {
	int w = 0;
	int h = 0;
	std::vector<uint8_t> px; // RGBA, size = w * h * 4

	bool Empty() const { return w <= 0 || h <= 0 || px.size() < size_t(w) * size_t(h) * 4u; }
	uint8_t *At(int x, int y) { return &px[(size_t(y) * size_t(w) + size_t(x)) * 4u]; }
	const uint8_t *At(int x, int y) const { return &px[(size_t(y) * size_t(w) + size_t(x)) * 4u]; }
};

struct PtF {
	float x = 0.0f;
	float y = 0.0f;
};

struct PtI {
	int x = 0;
	int y = 0;
	bool operator==(const PtI &o) const { return x == o.x && y == o.y; }
	bool operator!=(const PtI &o) const { return !(*this == o); }
	bool operator<(const PtI &o) const { return x != o.x ? x < o.x : y < o.y; }
};

struct PolylineOut {
	std::vector<std::pair<int16_t, int16_t>> pts;
	bool closed = false;
};

struct WireframeDataset {
	bool valid = false;
	std::vector<PolylineOut> coastlines;
	std::vector<PolylineOut> roads;
};

inline uint16_t ReadU16(const uint8_t *p)
{
	return static_cast<uint16_t>(p[0] | (uint16_t(p[1]) << 8));
}

inline uint32_t ReadU32(const uint8_t *p)
{
	return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

inline void DecodeRgb565(uint16_t c, uint8_t &r, uint8_t &g, uint8_t &b)
{
	r = static_cast<uint8_t>(((c >> 11) & 0x1Fu) * 255u / 31u);
	g = static_cast<uint8_t>(((c >> 5) & 0x3Fu) * 255u / 63u);
	b = static_cast<uint8_t>((c & 0x1Fu) * 255u / 31u);
}

ImageRGBA DecodeDxt(const uint8_t *data, size_t dataSize, int w, int h, int dxtType)
{
	ImageRGBA img;
	if(w <= 0 || h <= 0) return img;
	const int bx = (w + 3) / 4;
	const int by = (h + 3) / 4;
	const size_t blockSize = (dxtType == 1) ? 8u : 16u;
	if(dataSize < size_t(bx) * size_t(by) * blockSize) return img;

	img.w = w;
	img.h = h;
	img.px.assign(size_t(w) * size_t(h) * 4u, 0u);

	for(int blockY = 0; blockY < by; ++blockY){
		for(int blockX = 0; blockX < bx; ++blockX){
			const uint8_t *blk = data + (size_t(blockY) * size_t(bx) + size_t(blockX)) * blockSize;
			const uint8_t *colBlk = blk + (dxtType == 1 ? 0 : 8);
			const uint16_t c0 = ReadU16(colBlk);
			const uint16_t c1 = ReadU16(colBlk + 2);
			const uint32_t bits = ReadU32(colBlk + 4);

			uint8_t pal[4][4]{};
			DecodeRgb565(c0, pal[0][0], pal[0][1], pal[0][2]);
			pal[0][3] = 255;
			DecodeRgb565(c1, pal[1][0], pal[1][1], pal[1][2]);
			pal[1][3] = 255;
			const bool gt = (dxtType != 1) || (c0 > c1);
			for(int ch = 0; ch < 3; ++ch){
				const int v0 = pal[0][ch];
				const int v1 = pal[1][ch];
				pal[2][ch] = static_cast<uint8_t>(gt ? (2 * v0 + v1) / 3 : (v0 + v1) / 2);
				pal[3][ch] = static_cast<uint8_t>(gt ? (v0 + 2 * v1) / 3 : 0);
			}
			pal[2][3] = 255;
			pal[3][3] = gt ? 255 : 0;

			uint8_t aPal[8]{};
			uint64_t aBits = 0;
			if(dxtType == 5){
				const int a0 = blk[0];
				const int a1 = blk[1];
				aPal[0] = static_cast<uint8_t>(a0);
				aPal[1] = static_cast<uint8_t>(a1);
				const bool agt = a0 > a1;
				for(int k = 2; k < 8; ++k){
					if(k <= 5)
						aPal[k] = static_cast<uint8_t>(agt ? ((7 - k) * a0 + (k - 1) * a1) / 7 : ((5 - k) * a0 + (k - 1) * a1) / 5);
					else if(k == 6)
						aPal[k] = static_cast<uint8_t>(agt ? (a0 + 6 * a1) / 7 : 0);
					else
						aPal[k] = static_cast<uint8_t>(agt ? (6 * a0 + a1) / 7 : 255);
				}
				for(int i = 0; i < 6; ++i)
					aBits |= uint64_t(blk[2 + i]) << (8 * i);
			}

			for(int py = 0; py < 4; ++py){
				const int iy = blockY * 4 + py;
				if(iy >= h) continue;
				for(int px = 0; px < 4; ++px){
					const int ix = blockX * 4 + px;
					if(ix >= w) continue;
					const int pidx = py * 4 + px;
					const uint32_t cidx = (bits >> (2 * pidx)) & 0x3u;
					uint8_t *dst = img.At(ix, iy);
					dst[0] = pal[cidx][0];
					dst[1] = pal[cidx][1];
					dst[2] = pal[cidx][2];
					dst[3] = pal[cidx][3];
					if(dxtType == 3){
						const uint8_t bval = blk[pidx / 2];
						const uint8_t nib = (bval >> (4 * (pidx % 2))) & 0xFu;
						dst[3] = static_cast<uint8_t>(nib * 17u);
					}else if(dxtType == 5){
						const uint32_t aidx = static_cast<uint32_t>((aBits >> (3 * pidx)) & 0x7u);
						dst[3] = aPal[aidx];
					}
				}
			}
		}
	}
	return img;
}

std::string ToLowerAscii(std::string s)
{
	for(char &c : s){
		if(c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
	}
	return s;
}

std::map<std::string, ImageRGBA> ParseTxd(const uint8_t *data, size_t size)
{
	std::map<std::string, ImageRGBA> out;
	if(size < 24) return out;
	size_t pos = 12;
	if(pos + 12 > size) return out;
	const uint32_t structSz = ReadU32(data + pos + 4);
	pos += 12 + size_t(structSz);

	while(pos + 12 <= size){
		const uint32_t t = ReadU32(data + pos);
		const uint32_t sz = ReadU32(data + pos + 4);
		if(pos + 12 + size_t(sz) > size) break;

		if(t == 0x15u && size_t(sz) >= 100u){
			const size_t spos = pos + 24;
			if(spos + 88 <= size){
				char nameBuf[33]{};
				std::memcpy(nameBuf, data + spos + 8, 32);
				nameBuf[32] = '\0';
				const std::string name = ToLowerAscii(std::string(nameBuf));

				const uint32_t rfmt = ReadU32(data + spos + 72);
				const uint16_t w = ReadU16(data + spos + 80);
				const uint16_t h = ReadU16(data + spos + 82);
				const uint8_t depth = data[spos + 84];
				uint8_t comp = data[spos + 87];
				const uint8_t *fourcc = data + spos + 76;
				if(std::memcmp(fourcc, "DXT1", 4) == 0) comp = 1;
				else if(std::memcmp(fourcc, "DXT3", 4) == 0) comp = 3;
				else if(std::memcmp(fourcc, "DXT5", 4) == 0) comp = 5;

				size_t dpos = spos + 88;
				if((rfmt & 0x2000u) && depth == 8){
					if(dpos + 1024 + 4 + size_t(w) * size_t(h) <= size){
						const uint8_t *pal = data + dpos;
						dpos += 1024 + 4;
						ImageRGBA img;
						img.w = w;
						img.h = h;
						img.px.resize(size_t(w) * size_t(h) * 4u);
						for(size_t i = 0; i < size_t(w) * size_t(h); ++i){
							const uint8_t idx = data[dpos + i];
							img.px[i * 4 + 0] = pal[idx * 4 + 0];
							img.px[i * 4 + 1] = pal[idx * 4 + 1];
							img.px[i * 4 + 2] = pal[idx * 4 + 2];
							img.px[i * 4 + 3] = pal[idx * 4 + 3];
						}
						out[name] = std::move(img);
					}
				}else if(comp == 1 || comp == 3 || comp == 5){
					if(dpos + 4 <= size){
						const uint32_t mipSz = ReadU32(data + dpos);
						dpos += 4;
						if(dpos + size_t(mipSz) <= size){
							ImageRGBA img = DecodeDxt(data + dpos, mipSz, w, h, comp);
							if(!img.Empty()) out[name] = std::move(img);
						}
					}
				}else if(depth == 32){
					dpos += 4;
					if(dpos + size_t(w) * size_t(h) * 4u <= size){
						ImageRGBA img;
						img.w = w;
						img.h = h;
						img.px.resize(size_t(w) * size_t(h) * 4u);
						const bool opaque = (rfmt & 0x0F00u) == 0x0600u;
						for(size_t i = 0; i < size_t(w) * size_t(h); ++i){
							img.px[i * 4 + 0] = data[dpos + i * 4 + 2];
							img.px[i * 4 + 1] = data[dpos + i * 4 + 1];
							img.px[i * 4 + 2] = data[dpos + i * 4 + 0];
							img.px[i * 4 + 3] = opaque ? 255u : data[dpos + i * 4 + 3];
						}
						out[name] = std::move(img);
					}
				}
			}
		}
		pos += 12 + size_t(sz);
	}
	return out;
}

bool ReadFileBytes(const std::filesystem::path &path, std::vector<uint8_t> &out)
{
	std::ifstream f(path, std::ios::binary | std::ios::ate);
	if(!f) return false;
	const std::streamoff sz = f.tellg();
	if(sz <= 0) return false;
	out.resize(static_cast<size_t>(sz));
	f.seekg(0, std::ios::beg);
	return static_cast<bool>(f.read(reinterpret_cast<char *>(out.data()), sz));
}

ImageRGBA ResizeArea(const ImageRGBA &src, int dstW, int dstH)
{
	ImageRGBA dst;
	if(src.Empty() || dstW <= 0 || dstH <= 0) return dst;
	if(src.w == dstW && src.h == dstH) return src;
	dst.w = dstW;
	dst.h = dstH;
	dst.px.assign(size_t(dstW) * size_t(dstH) * 4u, 0u);

	const float sx = float(src.w) / float(dstW);
	const float sy = float(src.h) / float(dstH);
	for(int y = 0; y < dstH; ++y){
		const float fy0 = float(y) * sy;
		const float fy1 = std::min(float(src.h), float(y + 1) * sy);
		const int iy0 = std::max(0, static_cast<int>(std::floor(fy0)));
		const int iy1 = std::min(src.h - 1, static_cast<int>(std::ceil(fy1)) - 1);
		for(int x = 0; x < dstW; ++x){
			const float fx0 = float(x) * sx;
			const float fx1 = std::min(float(src.w), float(x + 1) * sx);
			const int ix0 = std::max(0, static_cast<int>(std::floor(fx0)));
			const int ix1 = std::min(src.w - 1, static_cast<int>(std::ceil(fx1)) - 1);
			double acc[4] = { 0, 0, 0, 0 };
			double wsum = 0.0;
			for(int yy = iy0; yy <= iy1; ++yy){
				const double wy = std::max(0.0, double(std::min(fy1, float(yy + 1)) - std::max(fy0, float(yy))));
				for(int xx = ix0; xx <= ix1; ++xx){
					const double wx = std::max(0.0, double(std::min(fx1, float(xx + 1)) - std::max(fx0, float(xx))));
					const double w = wx * wy;
					if(w <= 0.0) continue;
					const uint8_t *p = src.At(xx, yy);
					for(int c = 0; c < 4; ++c) acc[c] += double(p[c]) * w;
					wsum += w;
				}
			}
			uint8_t *d = dst.At(x, y);
			if(wsum > 0.0){
				for(int c = 0; c < 4; ++c)
					d[c] = static_cast<uint8_t>(std::clamp(std::lround(acc[c] / wsum), 0L, 255L));
			}
		}
	}
	return dst;
}

ImageRGBA LoadStockMenuMap(const std::filesystem::path &menuTxd)
{
	std::vector<uint8_t> bytes;
	if(!ReadFileBytes(menuTxd, bytes)) return {};
	const auto texs = ParseTxd(bytes.data(), bytes.size());
	static const struct { const char *name; int col; int row; } kGrid[9] = {
		{ "maptop01", 0, 0 }, { "maptop02", 1, 0 }, { "maptop03", 2, 0 },
		{ "mapmid01", 0, 1 }, { "mapmid02", 1, 1 }, { "mapmid03", 2, 1 },
		{ "mapbot01", 0, 2 }, { "mapbot02", 1, 2 }, { "mapbot03", 2, 2 },
	};
	auto it0 = texs.find("maptop01");
	if(it0 == texs.end() || it0->second.Empty()) return {};
	const int tw = it0->second.w;
	const int th = it0->second.h;
	ImageRGBA canvas;
	canvas.w = tw * 3;
	canvas.h = th * 3;
	canvas.px.assign(size_t(canvas.w) * size_t(canvas.h) * 4u, 0u);
	for(const auto &g : kGrid){
		auto it = texs.find(g.name);
		if(it == texs.end() || it->second.Empty()) return {};
		const ImageRGBA &tile = it->second;
		for(int y = 0; y < std::min(th, tile.h); ++y){
			std::memcpy(
				canvas.At(g.col * tw, g.row * th + y),
				tile.At(0, y),
				size_t(std::min(tw, tile.w)) * 4u);
		}
	}
	return canvas;
}

std::array<uint8_t, 3> SampleStockRoadRgb(const ImageRGBA &stock)
{
	const int y0 = stock.h * 750 / 1536;
	const int y1 = stock.h * 1350 / 1536;
	const int x0 = stock.w * 600 / 1536;
	const int x1 = stock.w * 1350 / 1536;
	std::vector<uint8_t> rs, gs, bs;
	for(int y = y0; y < y1; ++y){
		for(int x = x0; x < x1; ++x){
			const uint8_t *p = stock.At(x, y);
			if(p[3] <= 240) continue;
			const float lum = (float(p[0]) + float(p[1]) + float(p[2])) / 3.0f;
			if(lum > 55.0f && lum < 95.0f){
				rs.push_back(p[0]);
				gs.push_back(p[1]);
				bs.push_back(p[2]);
			}
		}
	}
	if(rs.empty()) return { 106, 74, 38 };
	auto median = [](std::vector<uint8_t> &v) -> uint8_t {
		std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
		return v[v.size() / 2];
	};
	return { median(rs), median(gs), median(bs) };
}

std::vector<uint8_t> MorphFilter(const std::vector<uint8_t> &src, int w, int h, int radius, bool isMax)
{
	std::vector<uint8_t> tmp(size_t(w) * size_t(h), 0u);
	std::vector<uint8_t> dst(size_t(w) * size_t(h), 0u);
	// Separable horizontal then vertical pass
	for(int y = 0; y < h; ++y){
		for(int x = 0; x < w; ++x){
			uint8_t v = isMax ? 0u : 1u;
			const int x0 = std::max(0, x - radius);
			const int x1 = std::min(w - 1, x + radius);
			for(int xx = x0; xx <= x1; ++xx){
				const uint8_t s = src[size_t(y) * size_t(w) + size_t(xx)];
				v = isMax ? std::max(v, s) : std::min(v, s);
			}
			tmp[size_t(y) * size_t(w) + size_t(x)] = v;
		}
	}
	for(int y = 0; y < h; ++y){
		const int y0 = std::max(0, y - radius);
		const int y1 = std::min(h - 1, y + radius);
		for(int x = 0; x < w; ++x){
			uint8_t v = isMax ? 0u : 1u;
			for(int yy = y0; yy <= y1; ++yy){
				const uint8_t s = tmp[size_t(yy) * size_t(w) + size_t(x)];
				v = isMax ? std::max(v, s) : std::min(v, s);
			}
			dst[size_t(y) * size_t(w) + size_t(x)] = v;
		}
	}
	return dst;
}

ImageRGBA LoadAndStyleUpstate(const ImageRGBA &stock1024, const std::array<uint8_t, 3> &roadRgb,
                              const std::filesystem::path &ulDir, const std::filesystem::path &ulImg)
{
	std::vector<uint8_t> dirBytes;
	if(!ReadFileBytes(ulDir, dirBytes)) return {};
	std::ifstream imgFile(ulImg, std::ios::binary);
	if(!imgFile) return {};

	ImageRGBA rcanvas;
	rcanvas.w = 1024;
	rcanvas.h = 1024;
	rcanvas.px.assign(1024u * 1024u * 4u, 0u);
	int tilesFound = 0;

	for(size_t off = 0; off + 32 <= dirBytes.size(); off += 32){
		const uint32_t sectorOff = ReadU32(dirBytes.data() + off);
		const uint32_t sectorSz = ReadU32(dirBytes.data() + off + 4);
		char nameBuf[25]{};
		std::memcpy(nameBuf, dirBytes.data() + off + 8, 24);
		nameBuf[24] = '\0';
		const std::string nm = ToLowerAscii(std::string(nameBuf));
		if(nm.size() > 9 && nm.rfind("radar", 0) == 0 && nm.substr(nm.size() - 4) == ".txd"){
			const std::string numStr = nm.substr(5, nm.size() - 9);
			bool allDigits = !numStr.empty();
			for(char c : numStr) if(c < '0' || c > '9') allDigits = false;
			if(!allDigits) continue;
			const int idx = std::stoi(numStr);
			if(idx < 0 || idx >= 64) continue;
			std::vector<uint8_t> txdBytes(size_t(sectorSz) * 2048u);
			imgFile.seekg(static_cast<std::streamoff>(uint64_t(sectorOff) * 2048ull), std::ios::beg);
			if(!imgFile.read(reinterpret_cast<char *>(txdBytes.data()), static_cast<std::streamsize>(txdBytes.size())))
				continue;
			const auto texs = ParseTxd(txdBytes.data(), txdBytes.size());
			if(texs.empty()) continue;
			ImageRGBA tile = texs.begin()->second;
			if(tile.w != 128 || tile.h != 128)
				tile = ResizeArea(tile, 128, 128);
			const int r = idx / 8;
			const int c = idx % 8;
			for(int y = 0; y < 128; ++y)
				std::memcpy(rcanvas.At(c * 128, r * 128 + y), tile.At(0, y), 128u * 4u);
			++tilesFound;
		}
	}
	if(tilesFound == 0) return {};

	const int w = 1024;
	const int h = 1024;
	std::vector<uint8_t> ulCov(size_t(w) * size_t(h), 0u);
	for(int y = 0; y < 384; ++y)
		for(int x = 0; x < 1024; ++x) ulCov[size_t(y) * w + x] = 1u;
	for(int y = 384; y < 512; ++y)
		for(int x = 0; x < 512; ++x) ulCov[size_t(y) * w + x] = 1u;
	for(int y = 430; y < 512; ++y)
		for(int x = 440; x < 512; ++x) ulCov[size_t(y) * w + x] = 0u; // Keep stock north Staunton tip

	std::vector<uint8_t> isTrans(size_t(w) * size_t(h), 0u);
	for(int y = 0; y < h; ++y){
		for(int x = 0; x < w; ++x){
			const size_t i = size_t(y) * w + x;
			if(ulCov[i] && rcanvas.At(x, y)[3] < 128u) isTrans[i] = 1u;
		}
	}
	const std::vector<uint8_t> eroded = MorphFilter(isTrans, w, h, 2, false);
	std::vector<uint8_t> openWater(size_t(w) * size_t(h), 0u);
	std::queue<std::pair<int, int>> q;
	auto seed = [&](int y, int x) {
		if(y < 0 || y >= h || x < 0 || x >= w) return;
		const size_t i = size_t(y) * w + x;
		if(eroded[i] && !openWater[i]){
			openWater[i] = 1u;
			q.push({ y, x });
		}
	};
	for(int x = 512; x < w; ++x) seed(381, x);
	for(int y = 200; y < 512; ++y) seed(y, 2);
	for(int y = 0; y < 384; ++y) seed(y, w - 3);
	for(int x = 0; x < 512; ++x){
		if(stock1024.At(x, 512)[3] < 128u) seed(509, x);
	}
	static const int kSeeds[][2] = { { 310, 220 }, { 330, 215 }, { 365, 225 }, { 415, 235 }, { 465, 295 } };
	for(const auto &s : kSeeds) seed(s[0], s[1]);

	while(!q.empty()){
		const auto [cy, cx] = q.front();
		q.pop();
		static const int kDir[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
		for(const auto &d : kDir){
			const int ny = cy + d[0];
			const int nx = cx + d[1];
			if(ny >= 0 && ny < h && nx >= 0 && nx < w){
				const size_t ni = size_t(ny) * w + nx;
				if(eroded[ni] && !openWater[ni]){
					openWater[ni] = 1u;
					q.push({ ny, nx });
				}
			}
		}
	}

	std::vector<uint8_t> water = MorphFilter(openWater, w, h, 2, true);
	for(size_t i = 0; i < water.size(); ++i) water[i] = water[i] && isTrans[i] ? 1u : 0u;
	for(int y = 200; y < 512; ++y) for(int x = 0; x < 3; ++x) water[size_t(y) * w + x] |= isTrans[size_t(y) * w + x];
	for(int y = 0; y < 384; ++y) for(int x = w - 3; x < w; ++x) water[size_t(y) * w + x] |= isTrans[size_t(y) * w + x];
	for(int y = 381; y < 384; ++y) for(int x = 512; x < w; ++x) water[size_t(y) * w + x] |= isTrans[size_t(y) * w + x];

	ImageRGBA out = stock1024;
	for(int y = 0; y < h; ++y){
		for(int x = 0; x < w; ++x){
			const size_t i = size_t(y) * w + x;
			if(!ulCov[i]) continue;
			uint8_t *dst = out.At(x, y);
			const uint8_t *src = rcanvas.At(x, y);
			if(isTrans[i]){
				if(water[i]){
					dst[0] = dst[1] = dst[2] = dst[3] = 0u;
				}else{
					dst[0] = roadRgb[0];
					dst[1] = roadRgb[1];
					dst[2] = roadRgb[2];
					dst[3] = 255u;
				}
			}else{
				dst[0] = src[0];
				dst[1] = src[1];
				dst[2] = src[2];
				dst[3] = 255u;
			}
		}
	}
	return out;
}

void FilterTopTextComponents(std::vector<uint8_t> &roadMask, int w, int h, int maxY, int minSpan)
{
	std::vector<uint8_t> visited(size_t(w) * size_t(h), 0u);
	std::vector<std::pair<int, int>> comp;
	std::queue<std::pair<int, int>> q;

	for(int sy = 0; sy < std::min(maxY, h); ++sy){
		for(int sx = 0; sx < w; ++sx){
			const size_t si = size_t(sy) * w + sx;
			if(!roadMask[si] || visited[si]) continue;
			visited[si] = 1u;
			comp.clear();
			comp.push_back({ sy, sx });
			q.push({ sy, sx });
			int y0 = sy, y1 = sy, x0 = sx, x1 = sx;
			while(!q.empty()){
				const auto [cy, cx] = q.front();
				q.pop();
				static const int kDir[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
				for(const auto &d : kDir){
					const int ny = cy + d[0];
					const int nx = cx + d[1];
					if(ny >= 0 && ny < h && nx >= 0 && nx < w){
						const size_t ni = size_t(ny) * w + nx;
						if(roadMask[ni] && !visited[ni]){
							visited[ni] = 1u;
							q.push({ ny, nx });
							comp.push_back({ ny, nx });
							if(ny < y0) y0 = ny;
							if(ny > y1) y1 = ny;
							if(nx < x0) x0 = nx;
							if(nx > x1) x1 = nx;
						}
					}
				}
			}
			if(y1 < maxY && std::max(y1 - y0, x1 - x0) < minSpan){
				for(const auto &[cy, cx] : comp) roadMask[size_t(cy) * w + cx] = 0u;
			}
		}
	}
}

std::vector<uint8_t> ZhangSuenThin(const std::vector<uint8_t> &binary, int w, int h)
{
	std::vector<uint8_t> img = binary;
	std::vector<size_t> toClear;
	toClear.reserve(4096);

	for(;;){
		bool changed = false;
		for(int step = 0; step < 2; ++step){
			toClear.clear();
			for(int y = 1; y < h - 1; ++y){
				const size_t row = size_t(y) * w;
				for(int x = 1; x < w - 1; ++x){
					if(!img[row + x]) continue;
					const uint8_t p2 = img[row - w + x];
					const uint8_t p3 = img[row - w + x + 1];
					const uint8_t p4 = img[row + x + 1];
					const uint8_t p5 = img[row + w + x + 1];
					const uint8_t p6 = img[row + w + x];
					const uint8_t p7 = img[row + w + x - 1];
					const uint8_t p8 = img[row + x - 1];
					const uint8_t p9 = img[row - w + x - 1];
					const int nb = p2 + p3 + p4 + p5 + p6 + p7 + p8 + p9;
					if(nb < 2 || nb > 6) continue;
					const int tr =
						((!p2 && p3) ? 1 : 0) + ((!p3 && p4) ? 1 : 0) +
						((!p4 && p5) ? 1 : 0) + ((!p5 && p6) ? 1 : 0) +
						((!p6 && p7) ? 1 : 0) + ((!p7 && p8) ? 1 : 0) +
						((!p8 && p9) ? 1 : 0) + ((!p9 && p2) ? 1 : 0);
					if(tr != 1) continue;
					const bool ok = (step == 0)
						? ((p2 * p4 * p6 == 0) && (p4 * p6 * p8 == 0))
						: ((p2 * p4 * p8 == 0) && (p2 * p6 * p8 == 0));
					if(ok) toClear.push_back(row + x);
				}
			}
			if(!toClear.empty()){
				for(size_t idx : toClear) img[idx] = 0u;
				changed = true;
			}
		}
		if(!changed) break;
	}
	return img;
}

std::vector<PtF> SimplifyRdp(const std::vector<PtF> &pts, float eps)
{
	if(pts.size() <= 2) return pts;
	std::vector<uint8_t> keep(pts.size(), 0u);
	keep.front() = 1u;
	keep.back() = 1u;
	std::vector<std::pair<size_t, size_t>> stack;
	stack.push_back({ 0, pts.size() - 1 });
	const float eps2 = eps * eps;

	while(!stack.empty()){
		const auto [a, b] = stack.back();
		stack.pop_back();
		const float ax = pts[a].x, ay = pts[a].y;
		const float bx = pts[b].x, by = pts[b].y;
		const float dx = bx - ax, dy = by - ay;
		const float l2 = dx * dx + dy * dy;
		float maxD2 = -1.0f;
		size_t maxI = a;
		for(size_t i = a + 1; i < b; ++i){
			const float px = pts[i].x, py = pts[i].y;
			float d2 = 0.0f;
			if(l2 <= 1e-12f){
				d2 = (px - ax) * (px - ax) + (py - ay) * (py - ay);
			}else{
				const float t = std::clamp(((px - ax) * dx + (py - ay) * dy) / l2, 0.0f, 1.0f);
				const float qx = ax + t * dx;
				const float qy = ay + t * dy;
				d2 = (px - qx) * (px - qx) + (py - qy) * (py - qy);
			}
			if(d2 > maxD2){
				maxD2 = d2;
				maxI = i;
			}
		}
		if(maxD2 > eps2 && maxI > a && maxI < b){
			keep[maxI] = 1u;
			stack.push_back({ a, maxI });
			stack.push_back({ maxI, b });
		}
	}
	std::vector<PtF> out;
	out.reserve(pts.size());
	for(size_t i = 0; i < pts.size(); ++i){
		if(keep[i]) out.push_back(pts[i]);
	}
	return out;
}

std::pair<int16_t, int16_t> PixelToWorld(PtF p, int w, int h)
{
	const int wx = static_cast<int>(std::lround((p.x / float(w)) * 4000.0f - 2000.0f));
	const int wy = static_cast<int>(std::lround(2000.0f - (p.y / float(h)) * 4000.0f));
	return {
		static_cast<int16_t>(std::clamp(wx, -2000, 2000)),
		static_cast<int16_t>(std::clamp(wy, -2000, 2000))
	};
}

std::vector<PolylineOut> TraceCoastlines(const std::vector<uint8_t> &land, int w, int h, float rdpEps)
{
	const int pw = w + 2;
	const int ph = h + 2;
	std::vector<uint8_t> m(size_t(pw) * size_t(ph), 0u);
	for(int y = 0; y < h; ++y)
		std::memcpy(&m[size_t(y + 1) * pw + 1], &land[size_t(y) * w], size_t(w));

	std::map<PtI, std::vector<PtI>> adj;
	for(int y = 1; y < ph - 1; ++y){
		for(int x = 1; x < pw - 1; ++x){
			if(!m[size_t(y) * pw + x]) continue;
			if(!m[size_t(y - 1) * pw + x]) adj[{ x, y }].push_back({ x + 1, y });
			if(!m[size_t(y + 1) * pw + x]) adj[{ x + 1, y + 1 }].push_back({ x, y + 1 });
			if(!m[size_t(y) * pw + x - 1]) adj[{ x, y + 1 }].push_back({ x, y });
			if(!m[size_t(y) * pw + x + 1]) adj[{ x + 1, y }].push_back({ x + 1, y + 1 });
		}
	}

	auto onFrame = [&](PtI a, PtI b) -> bool {
		const int x0 = a.x - 1, y0 = a.y - 1;
		const int x1 = b.x - 1, y1 = b.y - 1;
		return (x0 <= 1 && x1 <= 1) || (x0 >= w - 1 && x1 >= w - 1) ||
		       (y0 <= 1 && y1 <= 1) || (y0 >= h - 1 && y1 >= h - 1);
	};

	std::vector<PolylineOut> out;
	while(!adj.empty()){
		auto it = adj.begin();
		const PtI start = it->first;
		if(it->second.empty()){
			adj.erase(it);
			continue;
		}
		PtI nxt = it->second.back();
		it->second.pop_back();
		if(it->second.empty()) adj.erase(it);

		std::vector<PtI> loop;
		loop.push_back(start);
		loop.push_back(nxt);
		PtI prev = start;
		PtI cur = nxt;
		while(cur != start){
			auto cit = adj.find(cur);
			if(cit == adj.end() || cit->second.empty()) break;
			size_t bestIdx = cit->second.size() - 1;
			if(cit->second.size() > 1){
				const int dx = cur.x - prev.x;
				const int dy = cur.y - prev.y;
				for(size_t i = 0; i < cit->second.size(); ++i){
					if(cit->second[i].x - cur.x == -dy && cit->second[i].y - cur.y == dx){
						bestIdx = i;
						break;
					}
				}
			}
			const PtI nv = cit->second[bestIdx];
			cit->second.erase(cit->second.begin() + static_cast<std::ptrdiff_t>(bestIdx));
			if(cit->second.empty()) adj.erase(cit);
			prev = cur;
			cur = nv;
			loop.push_back(cur);
		}
		if(loop.size() < 12) continue;

		std::vector<uint8_t> isBorder(loop.size() - 1, 0u);
		bool hasBorder = false;
		for(size_t i = 0; i + 1 < loop.size(); ++i){
			if(onFrame(loop[i], loop[i + 1])){
				isBorder[i] = 1u;
				hasBorder = true;
			}
		}

		auto emit = [&](const std::vector<PtF> &raw, bool closed) {
			const auto simp = SimplifyRdp(raw, rdpEps);
			if(simp.size() < 2) return;
			PolylineOut poly;
			poly.closed = closed;
			poly.pts.reserve(simp.size());
			for(const PtF &p : simp){
				const auto wp = PixelToWorld(p, w, h);
				if(poly.pts.empty() || poly.pts.back() != wp) poly.pts.push_back(wp);
			}
			if(closed && poly.pts.size() >= 2 && poly.pts.front() == poly.pts.back())
				poly.pts.pop_back();
			if(poly.pts.size() >= (closed ? 3u : 2u))
				out.push_back(std::move(poly));
		};

		if(!hasBorder){
			std::vector<PtF> raw;
			raw.reserve(loop.size());
			for(const PtI &p : loop) raw.push_back({ float(p.x - 1), float(p.y - 1) });
			emit(raw, true);
		}else{
			size_t firstB = 0;
			while(firstB < isBorder.size() && !isBorder[firstB]) ++firstB;
			const size_t n = loop.size() - 1;
			std::vector<PtF> seg;
			for(size_t k = 0; k < n; ++k){
				const size_t idx = (firstB + k) % n;
				const size_t idxNxt = (idx + 1) % n;
				if(!isBorder[idx]){
					if(seg.empty()) seg.push_back({ float(loop[idx].x - 1), float(loop[idx].y - 1) });
					seg.push_back({ float(loop[idxNxt].x - 1), float(loop[idxNxt].y - 1) });
				}else{
					if(seg.size() >= 8) emit(seg, false);
					seg.clear();
				}
			}
			if(seg.size() >= 8) emit(seg, false);
		}
	}
	return out;
}

std::vector<PolylineOut> TraceSkeletonRoads(const std::vector<uint8_t> &skel, int w, int h, float rdpEps)
{
	std::set<std::pair<PtI, PtI>> edges;
	for(int y = 0; y < h; ++y){
		for(int x = 0; x < w; ++x){
			if(!skel[size_t(y) * w + x]) continue;
			const PtI p{ x, y };
			for(int dy = -1; dy <= 1; ++dy){
				for(int dx = -1; dx <= 1; ++dx){
					if(dx == 0 && dy == 0) continue;
					const int nx = x + dx;
					const int ny = y + dy;
					if(nx < 0 || nx >= w || ny < 0 || ny >= h) continue;
					if(!skel[size_t(ny) * w + nx]) continue;
					const PtI q{ nx, ny };
					if(!(p < q)) continue;
					if(dx != 0 && dy != 0){
						if(skel[size_t(y) * w + (x + dx)] || skel[size_t(y + dy) * w + x])
							continue;
					}
					edges.insert({ p, q });
				}
			}
		}
	}

	std::map<PtI, std::vector<PtI>> adj;
	for(const auto &[u, v] : edges){
		adj[u].push_back(v);
		adj[v].push_back(u);
	}

	auto edgeKey = [](PtI a, PtI b) -> std::pair<PtI, PtI> { return (a < b) ? std::make_pair(a, b) : std::make_pair(b, a); };
	std::set<std::pair<PtI, PtI>> visited;
	std::vector<PolylineOut> out;

	auto emitLine = [&](const std::vector<PtI> &line, bool closed) {
		std::vector<PtF> raw;
		raw.reserve(line.size());
		for(const PtI &p : line) raw.push_back({ float(p.x) + 0.5f, float(p.y) + 0.5f });
		const auto simp = SimplifyRdp(raw, rdpEps);
		if(simp.size() < 2) return;
		PolylineOut poly;
		poly.closed = closed;
		poly.pts.reserve(simp.size());
		for(const PtF &p : simp){
			const auto wp = PixelToWorld(p, w, h);
			if(poly.pts.empty() || poly.pts.back() != wp) poly.pts.push_back(wp);
		}
		if(closed && poly.pts.size() >= 2 && poly.pts.front() == poly.pts.back())
			poly.pts.pop_back();
		if(poly.pts.size() >= (closed ? 3u : 2u))
			out.push_back(std::move(poly));
	};

	for(const auto &[s, nbrs] : adj){
		if(nbrs.size() == 2) continue;
		for(const PtI &nxt : nbrs){
			const auto ek = edgeKey(s, nxt);
			if(visited.count(ek)) continue;
			visited.insert(ek);
			std::vector<PtI> line;
			line.push_back(s);
			line.push_back(nxt);
			PtI cur = nxt;
			while(adj[cur].size() == 2){
				const PtI n0 = adj[cur][0];
				const PtI n1 = adj[cur][1];
				const PtI cand = (n0 == line[line.size() - 2]) ? n1 : n0;
				const auto ek2 = edgeKey(cur, cand);
				if(visited.count(ek2)) break;
				visited.insert(ek2);
				line.push_back(cand);
				cur = cand;
				if(cur == s) break;
			}
			const bool isSpur = (adj[s].size() == 1 || adj[cur].size() == 1) && line.size() < 7;
			if(line.size() >= 3 && !isSpur)
				emitLine(line, cur == s && line.size() >= 4);
		}
	}

	for(const auto &[u, v] : edges){
		const auto ek = edgeKey(u, v);
		if(visited.count(ek)) continue;
		visited.insert(ek);
		std::vector<PtI> line;
		line.push_back(u);
		line.push_back(v);
		PtI cur = v;
		for(;;){
			bool advanced = false;
			for(const PtI &n : adj[cur]){
				const auto ek2 = edgeKey(cur, n);
				if(!visited.count(ek2)){
					visited.insert(ek2);
					line.push_back(n);
					cur = n;
					advanced = true;
					break;
				}
			}
			if(!advanced) break;
		}
		if(line.size() >= 3)
			emitLine(line, line.front() == line.back() && line.size() >= 4);
	}
	return out;
}

WireframeDataset ExtractWireframe(const ImageRGBA &img1024, const std::array<uint8_t, 3> &roadRgb, bool filterTopLabels)
{
	WireframeDataset ds;
	if(img1024.Empty()) return ds;
	const int w = img1024.w;
	const int h = img1024.h;
	std::vector<uint8_t> land(size_t(w) * size_t(h), 0u);
	std::vector<uint8_t> road(size_t(w) * size_t(h), 0u);

	const float rr = float(roadRgb[0]);
	const float rg = float(roadRgb[1]);
	const float rb = float(roadRgb[2]);
	for(int y = 0; y < h; ++y){
		for(int x = 0; x < w; ++x){
			const uint8_t *p = img1024.At(x, y);
			const size_t i = size_t(y) * w + x;
			if(p[3] >= 128u){
				land[i] = 1u;
				const float dr = float(p[0]) - rr;
				const float dg = float(p[1]) - rg;
				const float db = float(p[2]) - rb;
				if(dr * dr + dg * dg + db * db < 38.0f * 38.0f)
					road[i] = 1u;
			}
		}
	}

	if(filterTopLabels)
		FilterTopTextComponents(road, w, h, 120 * h / 1024, 120 * w / 1024);

	// 3x3 morphological close on road mask to bridge 1px anti-aliasing seams
	const std::vector<uint8_t> roadClosed = MorphFilter(MorphFilter(road, w, h, 1, true), w, h, 1, false);
	const std::vector<uint8_t> skel = ZhangSuenThin(roadClosed, w, h);

	ds.coastlines = TraceCoastlines(land, w, h, 1.2f);
	ds.roads = TraceSkeletonRoads(skel, w, h, 1.3f);
	ds.valid = !ds.coastlines.empty();
	return ds;
}

void EmitDatasetCpp(std::ostream &os, const char *prefix, const WireframeDataset &ds)
{
	std::vector<std::pair<int16_t, int16_t>> allPts;
	struct PolyRec { uint32_t offset; uint16_t count; uint8_t closed; };
	std::vector<PolyRec> coastRecs;
	std::vector<PolyRec> roadRecs;

	auto appendPolys = [&](const std::vector<PolylineOut> &src, std::vector<PolyRec> &dst) {
		for(const auto &pl : src){
			if(pl.pts.size() < 2 || pl.pts.size() > 65535u) continue;
			dst.push_back({ static_cast<uint32_t>(allPts.size()), static_cast<uint16_t>(pl.pts.size()), static_cast<uint8_t>(pl.closed ? 1 : 0) });
			allPts.insert(allPts.end(), pl.pts.begin(), pl.pts.end());
		}
	};
	if(ds.valid){
		appendPolys(ds.coastlines, coastRecs);
		appendPolys(ds.roads, roadRecs);
	}

	const bool hasData = ds.valid && !allPts.empty() && !coastRecs.empty();
	os << "inline constexpr bool kHas" << prefix << "Wireframe = " << (hasData ? "true" : "false") << ";\n";
	if(!hasData){
		os << "inline constexpr MapDataset k" << prefix << "Wireframe{ nullptr, 0u, nullptr, 0u, nullptr, 0u };\n\n";
		return;
	}

	os << "inline constexpr MapPoint k" << prefix << "Points[" << allPts.size() << "] = {\n";
	for(size_t i = 0; i < allPts.size(); ++i){
		if(i % 10 == 0) os << "\t";
		os << "{" << allPts[i].first << "," << allPts[i].second << "}";
		if(i + 1 < allPts.size()) os << ",";
		if((i + 1) % 10 == 0 || i + 1 == allPts.size()) os << "\n";
	}
	os << "};\n";

	os << "inline constexpr MapPolyline k" << prefix << "Coastlines[" << coastRecs.size() << "] = {\n";
	for(size_t i = 0; i < coastRecs.size(); ++i){
		if(i % 6 == 0) os << "\t";
		os << "{" << coastRecs[i].offset << "u," << coastRecs[i].count << "u," << unsigned(coastRecs[i].closed) << "u}";
		if(i + 1 < coastRecs.size()) os << ",";
		if((i + 1) % 6 == 0 || i + 1 == coastRecs.size()) os << "\n";
	}
	os << "};\n";

	if(!roadRecs.empty()){
		os << "inline constexpr MapPolyline k" << prefix << "Roads[" << roadRecs.size() << "] = {\n";
		for(size_t i = 0; i < roadRecs.size(); ++i){
			if(i % 6 == 0) os << "\t";
			os << "{" << roadRecs[i].offset << "u," << roadRecs[i].count << "u," << unsigned(roadRecs[i].closed) << "u}";
			if(i + 1 < roadRecs.size()) os << ",";
			if((i + 1) % 6 == 0 || i + 1 == roadRecs.size()) os << "\n";
		}
		os << "};\n";
		os << "inline constexpr MapDataset k" << prefix << "Wireframe{ k" << prefix << "Points, " << allPts.size()
		   << "u, k" << prefix << "Coastlines, " << coastRecs.size()
		   << "u, k" << prefix << "Roads, " << roadRecs.size() << "u };\n\n";
	}else{
		os << "inline constexpr MapDataset k" << prefix << "Wireframe{ k" << prefix << "Points, " << allPts.size()
		   << "u, k" << prefix << "Coastlines, " << coastRecs.size()
		   << "u, nullptr, 0u };\n\n";
	}
}

bool WriteHeader(const std::filesystem::path &outputPath, const WireframeDataset &stock, const WireframeDataset &upstate)
{
	if(outputPath.has_parent_path())
		std::filesystem::create_directories(outputPath.parent_path());

	std::ofstream os(outputPath, std::ios::binary | std::ios::trunc);
	if(!os) return false;
	os << "// Auto-generated at build time by gen_server_wireframe_map. Do not commit.\n"
	   << "#pragma once\n"
	   << "#include <cstdint>\n\n"
	   << "namespace ServerWireframeMap {\n\n"
	   << "struct MapPoint { int16_t x; int16_t y; };\n"
	   << "struct MapPolyline { uint32_t offset; uint16_t count; uint8_t closed; };\n"
	   << "struct MapDataset {\n"
	   << "\tconst MapPoint *points;\n"
	   << "\tuint32_t pointCount;\n"
	   << "\tconst MapPolyline *coastlines;\n"
	   << "\tuint32_t coastlineCount;\n"
	   << "\tconst MapPolyline *roads;\n"
	   << "\tuint32_t roadCount;\n"
	   << "};\n\n";
	EmitDatasetCpp(os, "Stock", stock);
	EmitDatasetCpp(os, "Upstate", upstate);
	os << "} // namespace ServerWireframeMap\n";
	return static_cast<bool>(os);
}

int RunSelfTest()
{
	// Synthesize a 256x256 map with two islands linked by a bridge and a road cross.
	ImageRGBA synth;
	synth.w = 256;
	synth.h = 256;
	synth.px.assign(256u * 256u * 4u, 0u);
	const std::array<uint8_t, 3> landRgb{ 184, 136, 72 };
	const std::array<uint8_t, 3> roadRgb{ 106, 74, 38 };

	auto fillRect = [&](int x0, int y0, int x1, int y1, const std::array<uint8_t, 3> &c) {
		for(int y = y0; y < y1; ++y){
			for(int x = x0; x < x1; ++x){
				uint8_t *p = synth.At(x, y);
				p[0] = c[0]; p[1] = c[1]; p[2] = c[2]; p[3] = 255u;
			}
		}
	};
	// Left island, right island, bridge between them
	fillRect(32, 64, 108, 192, landRgb);
	fillRect(148, 64, 224, 192, landRgb);
	fillRect(104, 122, 152, 134, landRgb);
	// Horizontal road across both islands + bridge, plus vertical roads on each island
	fillRect(42, 125, 214, 131, roadRgb);
	fillRect(68, 76, 74, 180, roadRgb);
	fillRect(184, 76, 190, 180, roadRgb);

	const WireframeDataset ds = ExtractWireframe(synth, roadRgb, false);
	if(!ds.valid || ds.coastlines.empty() || ds.roads.empty()){
		std::fprintf(stderr, "gen-server-wireframe-map self-test FAIL: empty extraction\n");
		return 1;
	}
	if(!ds.coastlines[0].closed || ds.coastlines[0].pts.size() < 4){
		std::fprintf(stderr, "gen-server-wireframe-map self-test FAIL: expected closed island+bridge contour\n");
		return 1;
	}
	bool hasBridgeRoad = false;
	for(const auto &r : ds.roads){
		for(size_t i = 0; i + 1 < r.pts.size(); ++i){
			const auto [x0, y0] = r.pts[i];
			const auto [x1, y1] = r.pts[i + 1];
			if(((x0 <= 0 && x1 >= 0) || (x1 <= 0 && x0 >= 0)) && std::abs(y0) < 200 && std::abs(y1) < 200)
				hasBridgeRoad = true;
		}
	}
	if(!hasBridgeRoad){
		std::fprintf(stderr, "gen-server-wireframe-map self-test FAIL: bridge road centerline missing\n");
		return 1;
	}
	std::printf("gen-server-wireframe-map self-test PASS (coastlines=%zu, roads=%zu)\n",
		ds.coastlines.size(), ds.roads.size());
	return 0;
}

} // namespace

int main(int argc, char **argv)
{
	std::filesystem::path menuTxd;
	std::filesystem::path ulDir;
	std::filesystem::path ulImg;
	std::filesystem::path outputPath;
	bool selfTest = false;

	for(int i = 1; i < argc; ++i){
		const std::string arg = argv[i];
		if(arg == "--self-test"){
			selfTest = true;
		}else if(arg == "--menu-txd" && i + 1 < argc){
			menuTxd = argv[++i];
		}else if(arg == "--ul-dir" && i + 1 < argc){
			ulDir = argv[++i];
		}else if(arg == "--ul-img" && i + 1 < argc){
			ulImg = argv[++i];
		}else if(arg == "--output" && i + 1 < argc){
			outputPath = argv[++i];
		}else{
			std::fprintf(stderr, "Unknown argument: %s\n", arg.c_str());
			return 2;
		}
	}

	if(selfTest)
		return RunSelfTest();
	if(outputPath.empty()){
		std::fprintf(stderr, "Usage: gen-server-wireframe-map [--menu-txd PATH] [--ul-dir PATH --ul-img PATH] --output PATH\n");
		return 2;
	}

	WireframeDataset stock;
	WireframeDataset upstate;

	if(!menuTxd.empty() && std::filesystem::is_regular_file(menuTxd)){
		const ImageRGBA stockFull = LoadStockMenuMap(menuTxd);
		if(!stockFull.Empty()){
			const auto roadRgb = SampleStockRoadRgb(stockFull);
			const ImageRGBA stock1024 = ResizeArea(stockFull, 1024, 1024);
			stock = ExtractWireframe(stock1024, roadRgb, true);

			if(!ulDir.empty() && !ulImg.empty() &&
			   std::filesystem::is_regular_file(ulDir) && std::filesystem::is_regular_file(ulImg)){
				const ImageRGBA upstate1024 = LoadAndStyleUpstate(stock1024, roadRgb, ulDir, ulImg);
				if(!upstate1024.Empty())
					upstate = ExtractWireframe(upstate1024, roadRgb, false);
			}
		}else{
			std::fprintf(stderr, "gen-server-wireframe-map: warning: could not decode %s; emitting empty wireframe\n",
				menuTxd.string().c_str());
		}
	}

	if(!WriteHeader(outputPath, stock, upstate)){
		std::fprintf(stderr, "gen-server-wireframe-map: failed to write %s\n", outputPath.string().c_str());
		return 1;
	}

	auto countPts = [](const std::vector<PolylineOut> &v) {
		size_t n = 0;
		for(const auto &p : v) n += p.pts.size();
		return n;
	};
	std::printf("Server wireframe map generated -> %s (stock=%s [%zu coasts/%zu pts, %zu roads/%zu pts], upstate=%s [%zu coasts/%zu pts, %zu roads/%zu pts])\n",
		outputPath.string().c_str(),
		stock.valid ? "yes" : "no", stock.coastlines.size(), countPts(stock.coastlines), stock.roads.size(), countPts(stock.roads),
		upstate.valid ? "yes" : "no", upstate.coastlines.size(), countPts(upstate.coastlines), upstate.roads.size(), countPts(upstate.roads));
	return 0;
}
