#pragma once
#include "RadioBoardLayout.h"
#include "RadioTitleMarquee.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace RadioBoardUi {

constexpr int Width = 1024;
constexpr int Height = 512;
constexpr int Scale = 2;

enum class DashboardStyle : int {
	LoveSonicVfd = 0,
	MaibatsuOem = 1
};

struct Color {
	uint8_t r, g, b;
};

struct RenderState {
	DashboardStyle style = DashboardStyle::LoveSonicVfd;
	int stationIndex = 0;
	const char *stationName = "HEAD RADIO";
	const char *trackTitle = "LIBERTY CITY RADIO";
	int volumePercent = 75;
	const char *libraryStatus = "NO MUSIC";
	const char *notice = "TOUCH BUTTONS OR HOLD X + TRIGGER";
	int hoverButton = -1;
	bool isCustomStation = false;
	bool isPaused = false;
	bool isPoliceRadio = false;
	bool isRadioOff = false;
	bool isPlacementPreview = false;
	double animTimeSec = 0.0;
	double marqueeElapsedSec = 0.0;
};

// Splits Liberty City vehicles between Concept 1 (LoveSonic CDX-2001 aftermarket VFD)
// and Concept 2 (Maibatsu OEM factory double-DIN). Vanilla GTA III IDs match
// ModelIndices.h (MI_FIRST_VEHICLE = 90 .. MI_GHOST = 150); non-vanilla/Upstate IDs
// fall back to CCarCtrl::eCarClass values.
inline DashboardStyle StyleForVehicle(int modelId, int vehicleClass = -1, bool isBoat = false) {
	switch(modelId) {
	case 92:  // MI_STINGER
	case 95:  // MI_SENTINEL
	case 96:  // MI_PATRIOT
	case 99:  // MI_STRETCH
	case 101: // MI_INFERNUS
	case 105: // MI_CHEETAH
	case 114: // MI_BFINJECT
	case 119: // MI_BANSHEE
	case 120: // MI_PREDATOR
	case 134: // MI_MAFIA
	case 135: // MI_YARDIE
	case 136: // MI_YAKUZA
	case 137: // MI_DIABLOS
	case 138: // MI_COLUMB
	case 139: // MI_HOODS
	case 142: // MI_SPEEDER
	case 149: // MI_TOYZ
	case 150: // MI_GHOST
		return DashboardStyle::LoveSonicVfd;
	default:
		break;
	}
	if(modelId >= 90 && modelId <= 150) {
		return DashboardStyle::MaibatsuOem;
	}
	// Fallback for custom or Upstate Liberty vehicle IDs using CCarCtrl::eCarClass:
	// RICH(1), EXEC(2), MAFIA(8), DIABLO(10), YAKUZA(11), YARDIE(12), COLOMB(13), NINES(14), GANG8(15), GANG9(16)
	switch(vehicleClass) {
	case 1:
	case 2:
	case 8:
	case 10:
	case 11:
	case 12:
	case 13:
	case 14:
	case 15:
	case 16:
		return DashboardStyle::LoveSonicVfd;
	default:
		break;
	}
	(void)isBoat;
	return DashboardStyle::MaibatsuOem;
}

inline const char *StationFrequency(int stationIndex) {
	static constexpr const char *kBands[12] = {
		"98.7 FM",  // HEAD RADIO
		"91.5 FM",  // DOUBLE CLEF
		"94.3 FM",  // K-JAH
		"102.9 FM", // RISE FM
		"106.0 FM", // LIPS 106
		"99.1 FM",  // GAME FM
		"101.1 FM", // MSX FM
		"95.6 FM",  // FLASHBACK
		"109 AM",   // CHATTERBOX
		"MP3 DECK", // CUSTOM SOUNDTRACKS
		"460.15",   // POLICE RADIO
		"---.-"     // RADIO OFF
	};
	return (stationIndex >= 0 && stationIndex < 12) ? kBands[stationIndex] : "---.-";
}

namespace detail {

inline Color Blend(Color a, Color b, float t) {
	t = std::clamp(t, 0.0f, 1.0f);
	return {
		(uint8_t)std::clamp((int)(a.r + (b.r - a.r) * t), 0, 255),
		(uint8_t)std::clamp((int)(a.g + (b.g - a.g) * t), 0, 255),
		(uint8_t)std::clamp((int)(a.b + (b.b - a.b) * t), 0, 255)
	};
}

inline const uint8_t *Glyph5x7(char raw) {
	const char c = (char)std::toupper((unsigned char)raw);
	static const uint8_t kSpace[7] = { 0,0,0,0,0,0,0 };
	static const uint8_t kQuest[7] = { 0x0E,0x11,0x02,0x04,0x04,0x00,0x04 };
	struct Entry { char ch; uint8_t rows[7]; };
	static const Entry kTable[] = {
		{'A',{0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}},
		{'B',{0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}},
		{'C',{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}},
		{'D',{0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}},
		{'E',{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}},
		{'F',{0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}},
		{'G',{0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}},
		{'H',{0x11,0x11,0x11,0x1F,0x11,0x11,0x11}},
		{'I',{0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}},
		{'J',{0x07,0x02,0x02,0x02,0x02,0x12,0x0C}},
		{'K',{0x11,0x12,0x14,0x18,0x14,0x12,0x11}},
		{'L',{0x10,0x10,0x10,0x10,0x10,0x10,0x1F}},
		{'M',{0x11,0x1B,0x15,0x15,0x11,0x11,0x11}},
		{'N',{0x11,0x19,0x15,0x13,0x11,0x11,0x11}},
		{'O',{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}},
		{'P',{0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}},
		{'Q',{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}},
		{'R',{0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}},
		{'S',{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}},
		{'T',{0x1F,0x04,0x04,0x04,0x04,0x04,0x04}},
		{'U',{0x11,0x11,0x11,0x11,0x11,0x11,0x0E}},
		{'V',{0x11,0x11,0x11,0x11,0x11,0x0A,0x04}},
		{'W',{0x11,0x11,0x11,0x15,0x15,0x1B,0x11}},
		{'X',{0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}},
		{'Y',{0x11,0x11,0x0A,0x04,0x04,0x04,0x04}},
		{'Z',{0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}},
		{'0',{0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}},
		{'1',{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}},
		{'2',{0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}},
		{'3',{0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}},
		{'4',{0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}},
		{'5',{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}},
		{'6',{0x0E,0x10,0x1E,0x11,0x11,0x11,0x0E}},
		{'7',{0x1F,0x01,0x02,0x04,0x08,0x08,0x08}},
		{'8',{0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}},
		{'9',{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}},
		{'-',{0x00,0x00,0x00,0x1F,0x00,0x00,0x00}},
		{'+',{0x00,0x04,0x04,0x1F,0x04,0x04,0x00}},
		{'.',{0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}},
		{',',{0x00,0x00,0x00,0x00,0x04,0x04,0x08}},
		{':',{0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}},
		{';',{0x00,0x0C,0x0C,0x00,0x0C,0x04,0x08}},
		{'/',{0x01,0x02,0x02,0x04,0x08,0x08,0x10}},
		{'%',{0x19,0x1A,0x02,0x04,0x08,0x0B,0x13}},
		{'<',{0x02,0x04,0x08,0x10,0x08,0x04,0x02}},
		{'>',{0x08,0x04,0x02,0x01,0x02,0x04,0x08}},
		{'(',{0x02,0x04,0x08,0x08,0x08,0x04,0x02}},
		{')',{0x08,0x04,0x02,0x02,0x02,0x04,0x08}},
		{'[',{0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}},
		{']',{0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}},
		{'!',{0x04,0x04,0x04,0x04,0x04,0x00,0x04}},
		{'?',{0x0E,0x11,0x02,0x04,0x04,0x00,0x04}},
		{'_',{0x00,0x00,0x00,0x00,0x00,0x00,0x1F}},
		{'|',{0x04,0x04,0x04,0x04,0x04,0x04,0x04}},
		{'*',{0x00,0x15,0x0E,0x1F,0x0E,0x15,0x00}},
		{'\'',{0x04,0x04,0x08,0x00,0x00,0x00,0x00}},
		{'"',{0x0A,0x0A,0x00,0x00,0x00,0x00,0x00}},
		{'#',{0x0A,0x1F,0x0A,0x0A,0x1F,0x0A,0x00}},
		{'&',{0x0C,0x12,0x14,0x08,0x15,0x12,0x0D}},
		{'=',{0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}},
		{'^',{0x04,0x0A,0x11,0x00,0x00,0x00,0x00}},
		{'$',{0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04}},
	};
	if(c == ' ') return kSpace;
	for(const auto &e : kTable) {
		if(e.ch == c) return e.rows;
	}
	return kQuest;
}

inline uint32_t Hash2D(int x, int y) {
	uint32_t h = (uint32_t)(x * 374761393u + y * 668265263u);
	h = (h ^ (h >> 13)) * 1274126177u;
	return h ^ (h >> 16);
}

struct Canvas {
	uint8_t *rgba;
	int w, h;

	void Put(int x, int y, Color c, uint8_t a = 255) {
		if(x < 0 || x >= w || y < 0 || y >= h) return;
		uint8_t *px = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4u;
		px[0] = c.r; px[1] = c.g; px[2] = c.b; px[3] = a;
	}

	void Fill(int x0, int y0, int x1, int y1, Color c, uint8_t a = 255) {
		x0 = std::max(0, x0); y0 = std::max(0, y0);
		x1 = std::min(w, x1); y1 = std::min(h, y1);
		for(int y = y0; y < y1; ++y) {
			uint8_t *row = rgba + ((size_t)y * (size_t)w + (size_t)x0) * 4u;
			for(int x = x0; x < x1; ++x) {
				row[0] = c.r; row[1] = c.g; row[2] = c.b; row[3] = a;
				row += 4;
			}
		}
	}

	void BlendRect(int x0, int y0, int x1, int y1, Color c, uint8_t a) {
		x0 = std::max(0, x0); y0 = std::max(0, y0);
		x1 = std::min(w, x1); y1 = std::min(h, y1);
		const int alpha = a;
		const int inv = 255 - alpha;
		for(int y = y0; y < y1; ++y) {
			uint8_t *row = rgba + ((size_t)y * (size_t)w + (size_t)x0) * 4u;
			for(int x = x0; x < x1; ++x) {
				row[0] = (uint8_t)((row[0] * inv + c.r * alpha) / 255);
				row[1] = (uint8_t)((row[1] * inv + c.g * alpha) / 255);
				row[2] = (uint8_t)((row[2] * inv + c.b * alpha) / 255);
				row[3] = 255;
				row += 4;
			}
		}
	}

	void VGradient(int x0, int y0, int x1, int y1, Color top, Color bottom) {
		x0 = std::max(0, x0); y0 = std::max(0, y0);
		x1 = std::min(w, x1); y1 = std::min(h, y1);
		const int span = std::max(1, y1 - y0 - 1);
		for(int y = y0; y < y1; ++y) {
			const float t = (float)(y - y0) / (float)span;
			const Color c = Blend(top, bottom, t);
			uint8_t *row = rgba + ((size_t)y * (size_t)w + (size_t)x0) * 4u;
			for(int x = x0; x < x1; ++x) {
				row[0] = c.r; row[1] = c.g; row[2] = c.b; row[3] = 255;
				row += 4;
			}
		}
	}

	void Frame(int x0, int y0, int x1, int y1, Color c, int thickness = 1) {
		Fill(x0, y0, x1, y0 + thickness, c);
		Fill(x0, y1 - thickness, x1, y1, c);
		Fill(x0, y0, x0 + thickness, y1, c);
		Fill(x1 - thickness, y0, x1, y1, c);
	}

	static int CornerInset(int dy, int r) {
		if(dy >= r) return 0;
		const float fy = (float)r - 0.5f - (float)dy;
		const float dx = std::sqrt(std::max(0.0f, (float)(r * r) - fy * fy));
		return std::max(0, r - (int)std::ceil(dx));
	}

	void RoundedFillGradient(int x0, int y0, int x1, int y1, int radius, Color top, Color bottom) {
		const int ch = std::max(1, y1 - y0);
		const int r = std::clamp(radius, 0, std::min((x1 - x0) / 2, ch / 2));
		for(int y = y0; y < y1; ++y) {
			const int dyTop = y - y0;
			const int dyBot = (y1 - 1) - y;
			const int inset = CornerInset(std::min(dyTop, dyBot), r);
			const float t = (float)dyTop / (float)std::max(1, ch - 1);
			Fill(x0 + inset, y, x1 - inset, y + 1, Blend(top, bottom, t));
		}
	}

	void RoundedFill(int x0, int y0, int x1, int y1, int radius, Color c) {
		RoundedFillGradient(x0, y0, x1, y1, radius, c, c);
	}

	void RoundedFrame(int x0, int y0, int x1, int y1, int radius, Color c, int thickness = 2) {
		const int ch = std::max(1, y1 - y0);
		const int r = std::clamp(radius, 0, std::min((x1 - x0) / 2, ch / 2));
		for(int y = y0; y < y1; ++y) {
			const int dyTop = y - y0;
			const int dyBot = (y1 - 1) - y;
			const int inset = CornerInset(std::min(dyTop, dyBot), r);
			const int lx = x0 + inset;
			const int rx = x1 - inset;
			if(dyTop < thickness || dyBot < thickness) {
				Fill(lx, y, rx, y + 1, c);
			} else {
				const int innerInset = (std::min(dyTop, dyBot) < r + thickness)
					? CornerInset(std::min(dyTop, dyBot) - thickness, std::max(0, r - thickness))
					: 0;
				const int ilx = x0 + thickness + innerInset;
				const int irx = x1 - thickness - innerInset;
				Fill(lx, y, std::max(lx + thickness, ilx), y + 1, c);
				Fill(std::min(rx - thickness, irx), y, rx, y + 1, c);
			}
		}
	}

	void DrawText(const char *text, int x, int y, int scale, Color c, int maxChars = 64, bool dotMatrix = false) {
		if(!text) return;
		const int len = std::min(maxChars, (int)std::strlen(text));
		const int pitch = (dotMatrix && scale >= 3) ? scale - 1 : scale;
		for(int i = 0; i < len; ++i) {
			const uint8_t *rows = Glyph5x7(text[i]);
			for(int r = 0; r < 7; ++r) {
				for(int col = 0; col < 5; ++col) {
					if(rows[r] & (1u << (4 - col))) {
						Fill(x + col * scale, y + r * scale,
						     x + col * scale + pitch, y + r * scale + pitch, c);
					}
				}
			}
			x += 6 * scale;
		}
	}

	void DrawTextCentered(const char *text, int cx, int y, int scale, Color c, int maxChars = 48, bool dotMatrix = false) {
		if(!text) return;
		const int len = std::min(maxChars, (int)std::strlen(text));
		const int totalW = len > 0 ? len * 6 * scale - scale : 0;
		DrawText(text, cx - totalW / 2, y, scale, c, len, dotMatrix);
	}

	void DrawTextClipped(const char *text, int x, int y, int scale, Color c,
	                     int clipLeft, int clipRight, bool dotMatrix = false) {
		if(!text) return;
		const int pitch = (dotMatrix && scale >= 3) ? scale - 1 : scale;
		for(const char *p = text; *p; ++p, x += 6 * scale) {
			if(x + 5 * scale <= clipLeft) continue;
			if(x >= clipRight) break;
			const uint8_t *rows = Glyph5x7(*p);
			for(int r = 0; r < 7; ++r) {
				for(int col = 0; col < 5; ++col) {
					if(rows[r] & (1u << (4 - col))) {
						const int px0 = std::max(clipLeft, x + col * scale);
						const int px1 = std::min(clipRight, x + col * scale + pitch);
						if(px1 > px0) {
							Fill(px0, y + r * scale, px1, y + r * scale + pitch, c);
						}
					}
				}
			}
		}
	}
};

inline void BakeLoveSonicFaceplate(Canvas &c) {
	// Brushed dark gunmetal aluminum faceplate with subtle horizontal grain
	for(int y = 0; y < c.h; ++y) {
		const float t = (float)y / (float)(c.h - 1);
		Color base = Blend({ 64, 70, 79 }, { 26, 29, 35 }, t);
		const int grain = (int)(Hash2D(17, y) % 9u) - 4;
		uint8_t *row = c.rgba + (size_t)y * (size_t)c.w * 4u;
		for(int x = 0; x < c.w; ++x) {
			const int fine = (int)(Hash2D(x >> 2, y) % 5u) - 2;
			const int d = grain + fine;
			row[0] = (uint8_t)std::clamp((int)base.r + d, 0, 255);
			row[1] = (uint8_t)std::clamp((int)base.g + d, 0, 255);
			row[2] = (uint8_t)std::clamp((int)base.b + d, 0, 255);
			row[3] = 255;
			row += 4;
		}
	}

	// Metallic outer chamfer & inner bezel trim
	c.Frame(0, 0, c.w, c.h, { 112, 120, 132 }, 3);
	c.Frame(3, 3, c.w - 3, c.h - 3, { 24, 26, 30 }, 2);
	c.Fill(6, 5, c.w - 6, 7, { 142, 150, 162 });

	// Corner screw rivets
	for(int sx : { 14, c.w - 22 }) {
		for(int sy : { 12, c.h - 20 }) {
			c.RoundedFill(sx, sy, sx + 8, sy + 8, 3, { 34, 38, 44 });
			c.Fill(sx + 2, sy + 3, sx + 6, sy + 5, { 72, 78, 88 });
		}
	}

	// Top CD slot & LoveSonic branding
	c.DrawText("LOVESONIC CDX-2001", 32, 12, 2, { 205, 214, 224 });
	c.RoundedFill(290, 11, 734, 25, 4, { 8, 9, 12 });
	c.RoundedFrame(289, 10, 735, 26, 4, { 98, 106, 118 }, 1);
	c.Fill(296, 16, 728, 19, { 3, 4, 5 });
	c.DrawText("MOS-FET 50W X 4", 812, 12, 2, { 235, 178, 68 });

	// Recessed obsidian VFD glass window
	c.RoundedFill(20, 32, 1004, 144, 8, { 48, 54, 62 });
	c.RoundedFill(24, 35, 1000, 141, 6, { 5, 11, 16 });
	c.RoundedFrame(24, 35, 1000, 141, 6, { 76, 108, 122 }, 2);
	// Subtle VFD glass scan reflection & phosphor grid
	c.BlendRect(28, 38, 996, 62, { 24, 96, 116 }, 24);
	for(int y = 40; y < 138; y += 4) {
		c.BlendRect(28, y, 996, y + 1, { 0, 220, 255 }, 10);
	}
	c.Fill(728, 42, 730, 134, { 20, 68, 82 });

	// Recessed lower-left telemetry window
	c.RoundedFill(24, 400, 716, 490, 8, { 11, 14, 18 });
	c.RoundedFrame(24, 400, 716, 490, 8, { 58, 66, 78 }, 2);
}

inline void BakeMaibatsuFaceplate(Canvas &c) {
	// Pebbled matte dark-charcoal ABS automotive plastic
	for(int y = 0; y < c.h; ++y) {
		const float t = (float)y / (float)(c.h - 1);
		Color base = Blend({ 42, 44, 48 }, { 24, 25, 28 }, t);
		uint8_t *row = c.rgba + (size_t)y * (size_t)c.w * 4u;
		for(int x = 0; x < c.w; ++x) {
			const int pebble = (int)(Hash2D(x >> 1, y >> 1) % 7u) - 3;
			row[0] = (uint8_t)std::clamp((int)base.r + pebble, 0, 255);
			row[1] = (uint8_t)std::clamp((int)base.g + pebble, 0, 255);
			row[2] = (uint8_t)std::clamp((int)base.b + pebble, 0, 255);
			row[3] = 255;
			row += 4;
		}
	}

	// Double-DIN factory dash perimeter seam
	c.Frame(0, 0, c.w, c.h, { 18, 19, 22 }, 4);
	c.RoundedFrame(10, 8, c.w - 10, c.h - 8, 10, { 62, 65, 70 }, 2);
	c.RoundedFrame(12, 10, c.w - 12, c.h - 10, 9, { 16, 17, 20 }, 2);

	// Top factory emblem & CD bezel slit
	c.DrawText("MAIBATSU AUDIO", 28, 15, 2, { 172, 176, 182 });
	c.RoundedFill(296, 14, 728, 26, 3, { 12, 12, 14 });
	c.RoundedFrame(295, 13, 729, 27, 3, { 56, 58, 62 }, 1);
	c.DrawText("OEM DOUBLE-DIN", 812, 15, 2, { 128, 132, 138 });

	// Recessed dark-espresso amber LCD housing
	c.RoundedFill(20, 34, 1004, 144, 8, { 15, 15, 17 });
	c.RoundedFill(24, 37, 1000, 141, 6, { 26, 13, 6 });
	c.RoundedFrame(24, 37, 1000, 141, 6, { 68, 42, 22 }, 2);
	c.Fill(706, 44, 708, 134, { 66, 36, 16 });

	// Lower-left OEM status tray
	c.RoundedFill(24, 400, 716, 490, 8, { 18, 17, 16 });
	c.RoundedFrame(24, 400, 716, 490, 8, { 54, 52, 50 }, 2);
}

inline void DrawButtonLoveSonic(Canvas &c, int idx, const char *label, bool hovered, bool disabled) {
	const auto &b = RadioBoard::Buttons[idx];
	const int x0 = (int)b.left * Scale;
	const int y0 = (int)b.top * Scale;
	const int x1 = (int)b.right * Scale;
	const int y1 = (int)b.bottom * Scale;

	const Color cyanRim = { 34, 211, 238 };
	const Color amberRim = { 245, 158, 11 };
	const Color rimBase = (idx <= 1 || idx == 4) ? cyanRim : amberRim;
	const Color rim = disabled ? Color{ 44, 48, 56 }
		: (hovered ? Blend(rimBase, { 255, 255, 255 }, 0.35f) : rimBase);

	const Color topFill = disabled ? Color{ 28, 31, 36 }
		: (hovered ? Blend({ 46, 54, 66 }, rimBase, 0.28f) : Color{ 46, 52, 62 });
	const Color botFill = disabled ? Color{ 18, 20, 24 }
		: (hovered ? Blend({ 24, 30, 38 }, rimBase, 0.18f) : Color{ 21, 24, 30 });

	c.RoundedFillGradient(x0, y0, x1, y1, 10, topFill, botFill);
	c.RoundedFrame(x0, y0, x1, y1, 10, rim, hovered ? 3 : 2);

	// Glowing top LED accent bar
	const int barPad = 24;
	c.Fill(x0 + barPad, y0 + 10, x1 - barPad, y0 + 14,
	       disabled ? Color{ 38, 42, 48 } : rim);

	const int textScale = (std::strlen(label) <= 9) ? 3 : 2;
	const int textY = y0 + (y1 - y0 - 7 * textScale) / 2 + 5;
	const Color textColor = disabled ? Color{ 82, 88, 98 }
		: (hovered ? Color{ 255, 255, 255 } : Color{ 230, 242, 252 });
	c.DrawTextCentered(label, (x0 + x1) / 2, textY, textScale, textColor, 16);
}

inline void DrawButtonMaibatsu(Canvas &c, int idx, const char *label, bool hovered, bool disabled) {
	const auto &b = RadioBoard::Buttons[idx];
	const int x0 = (int)b.left * Scale;
	const int y0 = (int)b.top * Scale;
	const int x1 = (int)b.right * Scale;
	const int y1 = (int)b.bottom * Scale;

	const Color amber = { 251, 146, 60 };
	const Color topFill = disabled ? Color{ 32, 33, 36 }
		: (hovered ? Color{ 66, 54, 42 } : Color{ 50, 52, 57 });
	const Color botFill = disabled ? Color{ 20, 21, 23 }
		: (hovered ? Color{ 38, 30, 24 } : Color{ 24, 26, 29 });

	c.RoundedFillGradient(x0, y0, x1, y1, 14, topFill, botFill);
	c.RoundedFrame(x0, y0, x1, y1, 14,
	               disabled ? Color{ 38, 40, 44 } : (hovered ? amber : Color{ 74, 78, 84 }),
	               hovered ? 3 : 2);

	// Top dome highlight
	if(!disabled) {
		c.Fill(x0 + 18, y0 + 5, x1 - 18, y0 + 8, hovered ? Color{ 255, 200, 140 } : Color{ 96, 100, 108 });
	}

	const int textScale = (std::strlen(label) <= 9) ? 3 : 2;
	const int textY = y0 + (y1 - y0 - 7 * textScale) / 2 - 4;
	const Color textColor = disabled ? Color{ 86, 88, 94 }
		: (hovered ? Color{ 255, 245, 230 } : Color{ 238, 240, 244 });
	c.DrawTextCentered(label, (x0 + x1) / 2, textY, textScale, textColor, 16);

	// Warm amber bottom LED strip
	const int barPad = 34;
	const Color ledColor = disabled ? Color{ 54, 34, 20 }
		: (hovered ? Color{ 255, 190, 100 } : amber);
	c.Fill(x0 + barPad, y1 - 14, x1 - barPad, y1 - 9, ledColor);
}

inline float EqBandLevel(int band, int count, const RenderState &state) {
	if(state.isRadioOff || (state.isCustomStation && state.isPaused)) return 0.0f;
	const double t = state.animTimeSec;
	const double seed = (double)(state.stationIndex + 1) * 0.73;
	const double f1 = std::sin(t * (3.6 + 0.35 * band) + band * 0.85 + seed);
	const double f2 = std::cos(t * (6.1 - 0.18 * band) - band * 1.17 + seed * 1.4);
	const double bassBoost = 1.0 - 0.35 * ((float)band / (float)std::max(1, count - 1));
	const float raw = (float)(0.42 + 0.32 * f1 + 0.22 * f2) * (float)bassBoost;
	return std::clamp(raw, 0.12f, 1.0f);
}

inline void RenderLoveSonicDisplay(Canvas &c, const RenderState &state) {
	const Color cyan = state.isRadioOff ? Color{ 38, 66, 78 }
		: (state.isPoliceRadio ? Color{ 251, 113, 133 } : Color{ 34, 211, 238 });
	const Color amber = state.isRadioOff ? Color{ 68, 52, 24 } : Color{ 251, 191, 36 };

	// Station name (large dot-matrix)
	c.DrawTextClipped(state.stationName ? state.stationName : "RADIO OFF",
	                  40, 46, 4, cyan, 40, 504, true);

	// Frequency & mode tag
	const char *freq = StationFrequency(state.stationIndex);
	c.DrawText(freq, 518, 46, 2, state.isRadioOff ? Color{ 44, 72, 84 } : Color{ 165, 243, 252 });
	const char *modeTag = state.isRadioOff ? "STANDBY"
		: (state.isPoliceRadio ? "LCPD" : (state.isCustomStation ? (state.isPaused ? "PAUSED" : "MP3") : "STEREO"));
	c.RoundedFill(518, 66, 616, 86, 4, state.isRadioOff ? Color{ 14, 24, 30 } : Color{ 14, 52, 66 });
	c.DrawTextCentered(modeTag, 567, 69, 2, amber, 8);

	// Scrolling track marquee (computed in 512-space and scaled 2x to keep 40px/s)
	const std::string glyphs = RadioTitle::Glyphs(state.trackTitle ? state.trackTitle : "");
	const float logicalWidth = (float)(glyphs.size() * 9);
	const float logicalX = RadioTitle::LeftToRight(state.marqueeElapsedSec, logicalWidth, 20.0f, 358.0f);
	c.DrawTextClipped(glyphs.c_str(), (int)std::round(logicalX * 2.0f), 98, 3, amber, 40, 716, true);

	// 12-band x 6-segment VFD spectrum analyzer
	constexpr int kBands = 12;
	constexpr int kRows = 6;
	const int eqX0 = 742;
	const int eqBaseY = 130;
	for(int b = 0; b < kBands; ++b) {
		const float lvl = EqBandLevel(b, kBands, state);
		const int lit = (lvl <= 0.01f) ? 0 : std::clamp((int)std::round(lvl * kRows), 1, kRows);
		const int bx = eqX0 + b * 20;
		for(int r = 0; r < kRows; ++r) {
			const int by1 = eqBaseY - r * 14;
			const int by0 = by1 - 10;
			const bool on = r < lit;
			Color segCol = { 12, 34, 42 };
			if(on) {
				if(r >= 5) segCol = { 245, 158, 11 };
				else if(r >= 3) segCol = { 52, 211, 153 };
				else segCol = { 34, 211, 238 };
			}
			c.Fill(bx, by0, bx + 16, by1, segCol);
		}
	}

	// Lower-left telemetry tray: volume status + 10-segment VFD bar + notice
	char volText[80];
	std::snprintf(volText, sizeof(volText), "VOL %d%% / %s",
	              std::clamp(state.volumePercent, 0, 100),
	              state.libraryStatus ? state.libraryStatus : "");
	c.DrawTextClipped(volText, 40, 412, 2, { 110, 232, 245 }, 40, 486);

	const int filledVol = state.isRadioOff ? 0 : (std::clamp(state.volumePercent, 0, 100) + 5) / 10;
	for(int i = 0; i < 10; ++i) {
		const int sx = 500 + i * 20;
		const Color col = (i < filledVol)
			? (i >= 8 ? Color{ 245, 158, 11 } : Color{ 34, 211, 238 })
			: Color{ 26, 36, 44 };
		c.Fill(sx, 412, sx + 15, 430, col);
	}

	const char *footer = state.isPlacementPreview
		? "PLACEMENT PREVIEW - SAVE OR CANCEL"
		: (state.notice ? state.notice : "");
	c.DrawTextClipped(footer, 40, 452, 2,
	                  state.isPlacementPreview ? Color{ 255, 224, 130 } : Color{ 225, 198, 138 },
	                  40, 704);
}

inline void RenderMaibatsuDisplay(Canvas &c, const RenderState &state) {
	const Color amber = state.isRadioOff ? Color{ 96, 48, 18 }
		: (state.isPoliceRadio ? Color{ 255, 120, 72 } : Color{ 251, 146, 60 });
	const Color amberDim = { 74, 36, 14 };

	// Station name in bold amber dot-matrix
	c.DrawTextClipped(state.stationName ? state.stationName : "RADIO OFF",
	                  40, 48, 4, amber, 40, 694, true);

	// Track marquee on lower LCD line
	const std::string glyphs = RadioTitle::Glyphs(state.trackTitle ? state.trackTitle : "");
	const float logicalWidth = (float)(glyphs.size() * 9);
	const float logicalX = RadioTitle::LeftToRight(state.marqueeElapsedSec, logicalWidth, 20.0f, 346.0f);
	c.DrawTextClipped(glyphs.c_str(), (int)std::round(logicalX * 2.0f), 98, 3, amber, 40, 694, true);

	// Right LCD column: frequency + volume percentage + bracketed block meter
	c.DrawText(StationFrequency(state.stationIndex), 724, 48, 2, amber);
	char volHdr[24];
	std::snprintf(volHdr, sizeof(volHdr), "VOL %d%%", std::clamp(state.volumePercent, 0, 100));
	c.DrawText(volHdr, 858, 48, 2, amber);

	c.Frame(722, 88, 982, 124, amber, 2);
	const int blocks = state.isRadioOff ? 0 : (std::clamp(state.volumePercent, 0, 100) + 5) / 10;
	for(int i = 0; i < 10; ++i) {
		const int bx = 730 + i * 24;
		c.Fill(bx, 94, bx + 19, 118, i < blocks ? amber : amberDim);
	}

	// Lower-left OEM status tray
	char volText[80];
	std::snprintf(volText, sizeof(volText), "VOLUME %d%% / %s",
	              std::clamp(state.volumePercent, 0, 100),
	              state.libraryStatus ? state.libraryStatus : "");
	c.DrawTextClipped(volText, 40, 412, 2, { 251, 146, 60 }, 40, 704);

	const char *footer = state.isPlacementPreview
		? "PLACEMENT PREVIEW - SAVE OR CANCEL"
		: (state.notice ? state.notice : "");
	c.DrawTextClipped(footer, 40, 452, 2,
	                  state.isPlacementPreview ? Color{ 255, 224, 150 } : Color{ 216, 218, 222 },
	                  40, 704);
}

} // namespace detail

inline void Render(const RenderState &state, uint8_t *outRgba) {
	if(!outRgba) return;
	static uint8_t sFaceplateCache[Width * Height * 4];
	static int sCachedStyle = -1;

	const int styleInt = (int)state.style;
	if(sCachedStyle != styleInt) {
		detail::Canvas bake{ sFaceplateCache, Width, Height };
		if(state.style == DashboardStyle::MaibatsuOem) {
			detail::BakeMaibatsuFaceplate(bake);
		} else {
			detail::BakeLoveSonicFaceplate(bake);
		}
		sCachedStyle = styleInt;
	}
	std::memcpy(outRgba, sFaceplateCache, sizeof(sFaceplateCache));

	detail::Canvas c{ outRgba, Width, Height };
	if(state.style == DashboardStyle::MaibatsuOem) {
		detail::RenderMaibatsuDisplay(c, state);
	} else {
		detail::RenderLoveSonicDisplay(c, state);
	}

	for(int i = 0; i < 8; ++i) {
		const bool disabled = (i >= 4 && i <= 6 && !state.isCustomStation);
		const char *label = (i == 5 && state.isCustomStation && state.isPaused)
			? "PLAY"
			: RadioBoard::Buttons[i].text;
		const bool hovered = (state.hoverButton == i);
		if(state.style == DashboardStyle::MaibatsuOem) {
			detail::DrawButtonMaibatsu(c, i, label, hovered, disabled);
		} else {
			detail::DrawButtonLoveSonic(c, i, label, hovered, disabled);
		}
	}
}

} // namespace RadioBoardUi
