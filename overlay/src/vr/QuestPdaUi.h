#pragma once
#include "QuestPdaLayout.h"
#include "../core/QuestVrLocalization.h"
#include "../xr/VrControllerDiagram.h"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace QuestPdaUi {

struct RowView {
	std::string label;
	std::string value;
	bool selected = false;
	bool available = true;
	bool hasStepper = false;
	float sliderProgress = -1.0f;
	bool isSectionHeader = false;
};

struct RenderState {
	int theme = QuestPdaLayout::ThemeClassicGreenLcd;
	int language = QuestVrLoc::LangEnglish;
	int activeApp = QuestPdaLayout::AppHome;
	int activeTopTab = 0;
	int activeSubTab = 0;
	int scrollOffset = 0;
	int clockHours = 12;
	int clockMinutes = 0;
	bool pinned = false;
	bool locked = false;
	bool laserActive = false;
	bool hasPointer = false;
	float pointerX = 0.0f;
	float pointerY = 0.0f;
	QuestPdaLayout::HitTarget hover;
	std::string pageHeading;
	std::string statusLine;

	// Hardware bottom button hints
	bool hasPrevNextPage = false;
	std::string pageIndicator;

	// Home screen
	int homeFocus = -1;

	// Shared app sub-tab & list rows (Game, Music Radio, Logs)
	int appSubTab = 0;
	std::vector<RowView> rows;

	// Confirmation Modal
	bool modalOpen = false;
	int modalFocus = 0; // 0 = OK, 1 = CANCEL
	std::string modalTitle;
	std::string modalBody;

	// Map app
	float mapZoom = 0.0f; // 0..1 normalized
	bool mapTracking = false;
	bool mapAutoRotate = false;
	bool mapMarkMode = false;
	bool mapHasWaypoint = false;
	std::string mapInfo;

	// Music app
	bool musicPlaying = false;
	bool musicPausedByCar = false;
	bool musicShuffle = false;
	float musicVolume = 0.75f;
	int musicSelectedStation = 0;
	std::string musicNowPlaying;
	float musicTrackProgress = -1.0f;
	std::vector<std::string> musicTracks;
	int musicTrackScroll = 0;
	int musicTrackSelected = 0;
	float visualizerDots[16][10] = {};

	// Camera app
	int camAspect = QuestPdaLayout::Aspect16x9;
	bool camFront = false;
	bool camGalleryMode = false;
	int camGalleryIndex = 0;
	int camGalleryCount = 0;
	std::string camGalleryFilename;
	float camZoomNormalized = 0.0f; // 0..1 -> 1.0x..4.0x
	float camZoomFactor = 1.0f;
	float camShutterFlash = 0.0f;
	std::string camToast;

	// Logs header (e.g., Criminal Rating) & Pager unread badge
	std::string logsHeader;
	int pagerUnreadCount = 0;

	// Net app status banner (role, room code LC-XXXX, player count)
	std::string netHeader;

	// Controller diagram sub-view (AppSettings -> CTRL -> VIEW)
	bool controllerDiagram = false;
	int diagramController = 0;
	int diagramLegendMode = 0;
	bool diagramDetected = false;
	VrControllerProfiles::InputProfile diagramProfile;
};

namespace detail {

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

// 8x8 pixel icons for the 8 settings top tabs.
inline const uint8_t *TabIcon8x8(int iconId) {
	static const uint8_t kIcons[8][8] = {
		{ 0xFF, 0x81, 0xBD, 0xA5, 0x81, 0xFF, 0x18, 0x3C }, // GFX
		{ 0xFF, 0x81, 0x99, 0xA5, 0xA5, 0x99, 0x81, 0xFF }, // HUD
		{ 0x00, 0x3C, 0x42, 0xFF, 0xFF, 0xDB, 0x66, 0x00 }, // VEH
		{ 0x18, 0x18, 0xFF, 0xFF, 0xFF, 0x18, 0x18, 0x00 }, // CTRL
		{ 0x18, 0x3C, 0x5A, 0xFF, 0xFF, 0x5A, 0x3C, 0x18 }, // WPN
		{ 0x3C, 0x5A, 0x99, 0xFF, 0xFF, 0x99, 0x5A, 0x3C }, // WRLD
		{ 0x08, 0x18, 0x7A, 0x7D, 0x7D, 0x7A, 0x18, 0x08 }, // AUD
		{ 0x18, 0x18, 0xFF, 0x7E, 0x3C, 0x66, 0xC3, 0x00 }, // MOD
	};
	return kIcons[iconId & 7];
}

// 16x16 pixel icons for the 7 Home Screen app tiles.
inline const uint16_t *AppIcon16x16(int tileIndex) {
	static const uint16_t kAppIcons[7][16] = {
		// 0: GAME (3.5" Disk / Cartridge)
		{
			0x3FFE, 0x7FFF, 0x781F, 0x781F, 0x781F, 0x7FFF, 0x7FFF, 0x700F,
			0x7FF7, 0x7007, 0x7FF7, 0x7007, 0x7FF7, 0x7007, 0x7FFF, 0x3FFE
		},
		// 1: MAP (Folded map + location pin)
		{
			0x0380, 0x07C0, 0x0EE0, 0x0EE0, 0x07C0, 0x0380, 0x3C3C, 0x644E,
			0x6446, 0x67C6, 0x6446, 0x6446, 0x7C7E, 0x383C, 0x0000, 0x0000
		},
		// 2: MUSIC (Orion beamed music note)
		{
			0x007E, 0x00FE, 0x03FE, 0x0386, 0x0386, 0x0386, 0x0386, 0x0386,
			0x0386, 0x038E, 0x0F9E, 0x1F3E, 0x1F3E, 0x0E1C, 0x0000, 0x0000
		},
		// 3: CAMERA (Compact camera body + shutter + lens)
		{
			0x03C0, 0x0FF0, 0x0000, 0x7FFE, 0xFFFF, 0xF00F, 0xE3C7, 0xE7E7,
			0xE667, 0xE7E7, 0xE3C7, 0xF00F, 0xFFFF, 0x7FFE, 0x0000, 0x0000
		},
		// 4: LOGS (Orion spiral notepad)
		{
			0x1554, 0x3FFE, 0x3FFE, 0x2002, 0x2FF2, 0x2002, 0x2FF2, 0x2002,
			0x2FF2, 0x2002, 0x2FF2, 0x2002, 0x27E2, 0x2002, 0x3FFE, 0x0000
		},
		// 5: NET (Wireless broadcast tower & signal arcs)
		{
			0x0000, 0x2004, 0x4812, 0x542A, 0x524A, 0x4992, 0x2184, 0x0180,
			0x03C0, 0x0660, 0x0C30, 0x1818, 0x300C, 0x7FFE, 0x0000, 0x0000
		},
		// 6: SETTINGS (Orion 8-tooth gear)
		{
			0x0180, 0x03C0, 0x1BD8, 0x3FFC, 0x3C3C, 0x781E, 0xF81F, 0xF81F,
			0xF81F, 0x781E, 0x3C3C, 0x3FFC, 0x1BD8, 0x03C0, 0x0180, 0x0000
		},
	};
	return kAppIcons[std::clamp(tileIndex, 0, 6)];
}

inline QuestPdaLayout::Color BlendColor(QuestPdaLayout::Color a, QuestPdaLayout::Color b, float t) {
	t = std::clamp(t, 0.0f, 1.0f);
	return {
		(uint8_t)std::clamp((int)(a.r + (b.r - a.r) * t), 0, 255),
		(uint8_t)std::clamp((int)(a.g + (b.g - a.g) * t), 0, 255),
		(uint8_t)std::clamp((int)(a.b + (b.b - a.b) * t), 0, 255)
	};
}

struct Canvas {
	uint8_t *rgba;
	int w, h;

	void Put(int x, int y, QuestPdaLayout::Color c, uint8_t a = 255) {
		if(x < 0 || x >= w || y < 0 || y >= h) return;
		const size_t off = ((size_t)y * (size_t)w + (size_t)x) * 4u;
		rgba[off + 0] = c.r;
		rgba[off + 1] = c.g;
		rgba[off + 2] = c.b;
		rgba[off + 3] = a;
	}

	void Fill(int x0, int y0, int x1, int y1, QuestPdaLayout::Color c, uint8_t a = 255) {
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

	void ClearTransparent(int x0, int y0, int x1, int y1) {
		Fill(x0, y0, x1, y1, { 0, 0, 0 }, 0);
	}

	void BlendRect(int x0, int y0, int x1, int y1, QuestPdaLayout::Color c, uint8_t a) {
		x0 = std::max(0, x0); y0 = std::max(0, y0);
		x1 = std::min(w, x1); y1 = std::min(h, y1);
		const int alpha = a;
		const int inv = 255 - alpha;
		for(int y = y0; y < y1; ++y) {
			uint8_t *row = rgba + ((size_t)y * (size_t)w + (size_t)x0) * 4u;
			for(int x = x0; x < x1; ++x) {
				if(row[3] == 0) {
					row[0] = c.r; row[1] = c.g; row[2] = c.b; row[3] = a;
				} else {
					row[0] = (uint8_t)((row[0] * inv + c.r * alpha) / 255);
					row[1] = (uint8_t)((row[1] * inv + c.g * alpha) / 255);
					row[2] = (uint8_t)((row[2] * inv + c.b * alpha) / 255);
					row[3] = (uint8_t)std::max((int)row[3], alpha);
				}
				row += 4;
			}
		}
	}

	void FillDither(int x0, int y0, int x1, int y1, QuestPdaLayout::Color a, QuestPdaLayout::Color b) {
		x0 = std::max(0, x0); y0 = std::max(0, y0);
		x1 = std::min(w, x1); y1 = std::min(h, y1);
		for(int y = y0; y < y1; ++y) {
			for(int x = x0; x < x1; ++x) {
				Put(x, y, ((x + y) & 1) ? a : b);
			}
		}
	}

	void Frame(int x0, int y0, int x1, int y1, QuestPdaLayout::Color c, int thickness = 1, uint8_t a = 255) {
		Fill(x0, y0, x1, y0 + thickness, c, a);
		Fill(x0, y1 - thickness, x1, y1, c, a);
		Fill(x0, y0, x0 + thickness, y1, c, a);
		Fill(x1 - thickness, y0, x1, y1, c, a);
	}

	void RoundedFill(int x0, int y0, int x1, int y1, QuestPdaLayout::Color c, uint8_t a = 255) {
		Fill(x0 + 2, y0, x1 - 2, y1, c, a);
		Fill(x0 + 1, y0 + 1, x1 - 1, y1 - 1, c, a);
		Fill(x0, y0 + 2, x1, y1 - 2, c, a);
	}

	void DrawText(const char *text, int x, int y, int scale, QuestPdaLayout::Color c, int maxChars = 64) {
		if(!text) return;
		const int len = std::min(maxChars, (int)std::strlen(text));
		for(int i = 0; i < len; ++i) {
			const uint8_t *rows = Glyph5x7(text[i]);
			for(int r = 0; r < 7; ++r) {
				for(int col = 0; col < 5; ++col) {
					if(rows[r] & (1u << (4 - col))) {
						Fill(x + col * scale, y + r * scale,
						     x + (col + 1) * scale, y + (r + 1) * scale, c);
					}
				}
			}
			x += 6 * scale;
		}
	}

	void DrawTextCentered(const char *text, int cx, int y, int scale, QuestPdaLayout::Color c, int maxChars = 48) {
		if(!text) return;
		const int len = std::min(maxChars, (int)std::strlen(text));
		const int totalW = len > 0 ? len * 6 * scale - scale : 0;
		DrawText(text, cx - totalW / 2, y, scale, c, len);
	}

	void DrawIcon8x8(const uint8_t *bits, int x, int y, int scale, QuestPdaLayout::Color c) {
		for(int r = 0; r < 8; ++r) {
			for(int col = 0; col < 8; ++col) {
				if(bits[r] & (1u << (7 - col))) {
					Fill(x + col * scale, y + r * scale,
					     x + (col + 1) * scale, y + (r + 1) * scale, c);
				}
			}
		}
	}

	void DrawIcon16x16(const uint16_t *bits, int x, int y, int scale, QuestPdaLayout::Color c) {
		for(int r = 0; r < 16; ++r) {
			for(int col = 0; col < 16; ++col) {
				if(bits[r] & (1u << (15 - col))) {
					Fill(x + col * scale, y + r * scale,
					     x + (col + 1) * scale, y + (r + 1) * scale, c);
				}
			}
		}
	}
};

inline void DrawScrollbar(Canvas &c, const QuestPdaLayout::Palette &pal,
                          const QuestPdaLayout::Rect &upR,
                          const QuestPdaLayout::Rect &trackR,
                          const QuestPdaLayout::Rect &downR,
                          int totalItems, int visibleItems, int scrollOffset,
                          const QuestPdaLayout::HitTarget &hover) {
	using namespace QuestPdaLayout;
	auto drawBtn = [&](const Rect &r, const char *sym, bool hov) {
		c.Fill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, hov ? pal.invertBg : pal.panel);
		c.Frame((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, pal.border, 1);
		c.DrawTextCentered(sym, (int)((r.left + r.right) * 0.5f), (int)r.top + 7, 2,
		                   hov ? pal.invertInk : pal.ink, 1);
	};
	drawBtn(upR, "^", hover.kind == HitTarget::ScrollUp);
	drawBtn(downR, "V", hover.kind == HitTarget::ScrollDown);

	c.FillDither((int)trackR.left, (int)trackR.top, (int)trackR.right, (int)trackR.bottom, pal.bg, pal.panel);
	c.Frame((int)trackR.left, (int)trackR.top, (int)trackR.right, (int)trackR.bottom, pal.border, 1);

	const int maxScroll = std::max(0, totalItems - visibleItems);
	const int scroll = std::clamp(scrollOffset, 0, maxScroll);
	const float trackH = trackR.bottom - trackR.top - 4.0f;
	const float thumbFrac = totalItems > visibleItems ? (float)visibleItems / (float)totalItems : 1.0f;
	const float thumbH = std::max(24.0f, trackH * thumbFrac);
	const float thumbOffset = maxScroll > 0 ? ((float)scroll / (float)maxScroll) * (trackH - thumbH) : 0.0f;
	const int ty0 = (int)(trackR.top + 2.0f + thumbOffset);
	const int ty1 = (int)(ty0 + thumbH);
	c.Fill((int)trackR.left + 3, ty0, (int)trackR.right - 3, ty1,
	       hover.kind == HitTarget::ScrollTrack ? pal.accent : pal.invertBg);
}

inline void DrawButton(Canvas &c, const QuestPdaLayout::Palette &pal,
                       const QuestPdaLayout::Rect &r, const char *label,
                       bool active, bool hovered, uint8_t alpha = 255, int scale = 2) {
	const auto fill = active ? pal.accent : (hovered ? pal.invertBg : pal.panel);
	const auto fg = active ? pal.accentInk : (hovered ? pal.invertInk : pal.ink);
	c.Fill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, fill, alpha);
	c.Frame((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, pal.border, active ? 2 : 1, alpha);
	const int ty = (int)((r.top + r.bottom) * 0.5f) - (7 * scale) / 2;
	c.DrawTextCentered(label, (int)((r.left + r.right) * 0.5f), ty, scale, fg, 18);
}

inline void DrawSliderBar(Canvas &c, const QuestPdaLayout::Palette &pal,
                          const QuestPdaLayout::Rect &r, float progress,
                          bool hovered, uint8_t alpha = 255) {
	progress = std::clamp(progress, 0.0f, 1.0f);
	c.Fill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, pal.bgAlt, alpha);
	c.Frame((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, pal.border, 1, alpha);
	const int pad = 4;
	const int bx0 = (int)r.left + pad;
	const int bx1 = (int)r.right - pad;
	const int by0 = (int)r.top + pad;
	const int by1 = (int)r.bottom - pad;
	const int fillW = (int)((bx1 - bx0) * progress);
	if(fillW > 0) {
		c.Fill(bx0, by0, bx0 + fillW, by1, hovered ? pal.accent : pal.invertBg, alpha);
	}
	const int knobX = std::clamp(bx0 + fillW - 3, bx0, bx1 - 6);
	c.Fill(knobX, (int)r.top + 2, knobX + 6, (int)r.bottom - 2, pal.ink, alpha);
}

} // namespace detail

inline void Render(const RenderState &state, uint8_t *rgbaOut) {
	using namespace QuestPdaLayout;
	const Palette &pal = GetPalette(state.theme);
	const int lang = QuestVrLoc::ClampLang(state.language);
	const int app = ClampApp(state.activeApp);
	detail::Canvas c{ rgbaOut, Width, Height };

	// Base LCD canvas
	c.Fill(0, 0, Width, Height, pal.bg);

	// Subtle 2001 LCD scanline texture on monochrome palettes
	if(pal.monochrome && app != AppCamera) {
		for(int y = 0; y < Height; y += 3) {
			for(int x = 0; x < Width; x += 3) {
				c.Put(x, y, pal.bgAlt);
			}
		}
	}

	// Outer 2px screen frame
	c.Frame(0, 0, Width, Height, pal.border, 2);

	// --- Title Bar (y = 2..34) ---
	c.Fill(2, 2, Width - 2, 34, pal.titleBg);
	c.Fill(2, 33, Width - 2, 35, pal.border);

	c.RoundedFill(8, 5, 178, 29, pal.monochrome ? pal.bg : pal.accent);
	c.DrawText("LOVEOS 3.1", 15, 10, 2, pal.monochrome ? pal.ink : pal.accentInk, 12);

	char clockBuf[24];
	std::snprintf(clockBuf, sizeof(clockBuf), "%02d:%02d",
	              std::clamp(state.clockHours, 0, 23),
	              std::clamp(state.clockMinutes, 0, 59));
	c.DrawText(clockBuf, 190, 10, 2, pal.titleInk, 8);

	// Battery glyph
	c.Frame(262, 11, 286, 23, pal.titleInk, 1);
	c.Fill(286, 14, 289, 20, pal.titleInk);
	c.Fill(264, 13, 280, 21, pal.titleInk);

	c.DrawText("LOVEPAD 2001", 300, 13, 1, pal.titleInk, 16);

	auto drawTitleBtn = [&](const Rect &r, const char *label, bool active, bool hovered) {
		const Color fill = (active || hovered) ? pal.invertInk : pal.panel;
		const Color textCol = (active || hovered) ? pal.invertBg : pal.ink;
		c.RoundedFill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, fill);
		c.Frame((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, pal.border, 1);
		c.DrawTextCentered(label, (int)((r.left + r.right) * 0.5f), (int)r.top + 6, 2, textCol, 5);
	};
	drawTitleBtn(LockButtonRect,
	             QuestVrLoc::Translate(lang, state.locked ? "LOCK*" : "LOCK").c_str(),
	             state.locked,
	             state.hover.kind == HitTarget::Lock || state.hover.kind == HitTarget::BezelLock);
	drawTitleBtn(BackButtonRect, QuestVrLoc::Translate(lang, "<BACK").c_str(), false,
	             state.hover.kind == HitTarget::Back || state.hover.kind == HitTarget::BezelBack);
	drawTitleBtn(PinButtonRect, QuestVrLoc::Translate(lang, state.pinned ? "PIN*" : "PIN").c_str(), state.pinned,
	             state.hover.kind == HitTarget::Pin);
	drawTitleBtn(RecenterButtonRect, QuestVrLoc::Translate(lang, "CTR").c_str(), false,
	             state.hover.kind == HitTarget::Recenter);
	drawTitleBtn(CloseButtonRect, "X", false,
	             state.hover.kind == HitTarget::Close);

	// --- Active App Content ---
	if(app == AppHome) {
		static const char *kTileNames[HomeTileCount] = {
			"GAME", "MAP", "MUSIC", "CAMERA", "LOGS", "NET", "SETTINGS"
		};
		for(int i = 0; i < HomeTileCount; ++i) {
			const Rect r = HomeTileRect(i);
			const bool hovered = (state.hover.kind == HitTarget::HomeTile && state.hover.index == i) ||
			                     (state.locked && state.homeFocus == i);
			const Color tileBg = hovered ? pal.invertBg : pal.bgAlt;
			const Color tileFg = hovered ? pal.invertInk : pal.ink;
			const Color iconColor = (!pal.monochrome && (i == 2 || i == 5) && !hovered) ? pal.accent : tileFg;
			c.RoundedFill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, tileBg);
			c.Frame((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, pal.border, hovered ? 3 : 2);
			// Inner subtle Orion-style frame
			c.Frame((int)r.left + 6, (int)r.top + 6, (int)r.right - 6, (int)r.bottom - 6,
			        hovered ? pal.invertInk : pal.border, 1);
			const int cx = (int)((r.left + r.right) * 0.5f);
			c.DrawIcon16x16(detail::AppIcon16x16(i), cx - 40, (int)r.top + 22, 5, iconColor);
			const std::string lbl = QuestVrLoc::Translate(lang, kTileNames[i]);
			c.DrawTextCentered(lbl.c_str(), cx, (int)r.bottom - 34, 2, tileFg, 14);
		}
	} else if(app == AppGame || app == AppLogs || app == AppNet) {
		const int tabCount = (app == AppGame) ? GameTabCount : (app == AppNet ? NetTabCount : LogsTabCount);
		static const char *kGameTabs[GameTabCount] = { "NEW / LOAD", "SAVE", "DELETE" };
		static const char *kLogsTabs[LogsTabCount] = { "STATS", "BRIEF", "PAGER" };
		static const char *kNetTabs[NetTabCount]   = { "PLAY", "JOIN", "RULES", "CREW", "VOICE", "ARCADE" };
		for(int i = 0; i < tabCount; ++i) {
			const Rect r = AppTabRect(i, tabCount);
			const bool active = (state.appSubTab == i);
			const bool hovered = (state.hover.kind == HitTarget::AppTab && state.hover.index == i);
			const Color bg = active ? pal.accent : (hovered ? pal.panel : pal.bgAlt);
			const Color fg = active ? pal.accentInk : pal.ink;
			c.Fill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, bg);
			c.Frame((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, pal.border, active ? 2 : 1);
			const char *tabName = (app == AppGame) ? kGameTabs[i] : (app == AppNet ? kNetTabs[i] : kLogsTabs[i]);
			std::string lbl = QuestVrLoc::Translate(lang, tabName);
			if(app == AppLogs && i == 2 && state.pagerUnreadCount > 0) {
				char badge[24];
				std::snprintf(badge, sizeof(badge), " (%d)", state.pagerUnreadCount);
				lbl += badge;
			}
			c.DrawTextCentered(lbl.c_str(), (int)((r.left + r.right) * 0.5f), (int)r.top + 8, 2, fg, 18);
		}

		c.Frame(8, 74, 763, 430, pal.border, 1);
		const std::string *bannerText = nullptr;
		if(app == AppLogs && state.appSubTab == 0 && !state.logsHeader.empty())
			bannerText = &state.logsHeader;
		else if(app == AppNet && !state.netHeader.empty())
			bannerText = &state.netHeader;
		const int startVis = (bannerText != nullptr) ? 1 : 0;
		if(startVis == 1) {
			const Rect hr = AppRowRect(0);
			c.Fill((int)hr.left, (int)hr.top, (int)hr.right, (int)hr.bottom, pal.titleBg);
			c.DrawTextCentered(bannerText->c_str(), (int)((hr.left + hr.right) * 0.5f),
			                   (int)hr.top + 8, 2, pal.titleInk, 58);
		}

		const int visCap = AppRowsVisible - startVis;
		const int totalRows = (int)state.rows.size();
		const int maxScroll = std::max(0, totalRows - visCap);
		const int scroll = std::clamp(state.scrollOffset, 0, maxScroll);

		for(int vis = 0; vis < visCap; ++vis) {
			const int idx = scroll + vis;
			if(idx >= totalRows) break;
			const Rect r = AppRowRect(vis + startVis);
			const RowView &row = state.rows[idx];
			const bool hoveredRow = !row.isSectionHeader && (state.hover.kind == HitTarget::RowBody && state.hover.index == (vis + startVis));
			const bool highlight = !row.isSectionHeader && (hoveredRow || row.selected) && row.available;
			const Color rowBg = row.isSectionHeader ? pal.panel
				: (!row.available && row.label.empty() ? pal.bgAlt
				: (highlight ? pal.invertBg : ((vis & 1) ? pal.bgAlt : pal.bg)));
			const Color rowFg = row.isSectionHeader ? pal.accent
				: (!row.available ? pal.inkMuted : (highlight ? pal.invertInk : pal.ink));
			c.Fill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, rowBg);
			c.Fill((int)r.left, (int)r.bottom, (int)r.right, (int)r.bottom + 1, pal.border);
			const int labelX = (int)r.left + 8;
			const int rightEdge = (int)r.right - 8;
			int labelMaxChars = std::max(1, (rightEdge - labelX) / 12);
			if(!row.value.empty()) {
				const std::string dispVal = QuestVrLoc::Translate(lang, row.value);
				const int valMaxChars = (app == AppGame) ? 24 : 20;
				const int valLen = std::min(valMaxChars, (int)dispVal.size());
				const int valW = valLen > 0 ? valLen * 12 - 2 : 0;
				const int valX = std::max(labelX + 120, rightEdge - valW);
				c.DrawText(dispVal.c_str(), valX, (int)r.top + 8, 2, rowFg, valLen);
				labelMaxChars = std::max(1, (valX - 10 - labelX) / 12);
			}
			if(!row.label.empty()) {
				const std::string dispLabel = QuestVrLoc::Translate(lang, row.label);
				c.DrawText(dispLabel.c_str(), labelX, (int)r.top + 8, 2, rowFg, labelMaxChars);
			}
		}
		detail::DrawScrollbar(c, pal, AppScrollUpRect, AppScrollTrackRect, AppScrollDownRect,
		                      totalRows, visCap, scroll, state.hover);
	} else if(app == AppMap) {
		// Transparent cutout so the GPU-rendered GTA III map + blips show cleanly inside
		c.ClearTransparent((int)MapViewportRect.left, (int)MapViewportRect.top,
		                   (int)MapViewportRect.right, (int)MapViewportRect.bottom);
		c.Frame((int)MapViewportRect.left - 2, (int)MapViewportRect.top - 2,
		        (int)MapViewportRect.right + 2, (int)MapViewportRect.bottom + 2, pal.border, 2);

		if(!state.mapInfo.empty()) {
			c.Fill((int)MapViewportRect.left + 6, (int)MapViewportRect.top + 6,
			       (int)MapViewportRect.left + 320, (int)MapViewportRect.top + 32, pal.titleBg, 225);
			c.Frame((int)MapViewportRect.left + 6, (int)MapViewportRect.top + 6,
			        (int)MapViewportRect.left + 320, (int)MapViewportRect.top + 32, pal.border, 1, 235);
			c.DrawText(state.mapInfo.c_str(), (int)MapViewportRect.left + 14,
			           (int)MapViewportRect.top + 12, 2, pal.titleInk, 24);
		}
		if(state.mapMarkMode) {
			c.Fill((int)MapViewportRect.left + 6, (int)MapViewportRect.top + 38,
			       (int)MapViewportRect.left + 236, (int)MapViewportRect.top + 62, pal.accent, 235);
			c.Frame((int)MapViewportRect.left + 6, (int)MapViewportRect.top + 38,
			        (int)MapViewportRect.left + 236, (int)MapViewportRect.top + 62, pal.border, 1, 245);
			c.DrawText(QuestVrLoc::Translate(lang, "MARK: TAP MAP").c_str(),
			           (int)MapViewportRect.left + 14, (int)MapViewportRect.top + 43, 2, pal.accentInk, 18);
			if(state.locked) {
				const int mcx = (int)((MapViewportRect.left + MapViewportRect.right) * 0.5f);
				const int mcy = (int)((MapViewportRect.top + MapViewportRect.bottom) * 0.5f);
				c.Fill(mcx - 10, mcy - 1, mcx - 3, mcy + 2, pal.accent, 240);
				c.Fill(mcx + 3, mcy - 1, mcx + 10, mcy + 2, pal.accent, 240);
				c.Fill(mcx - 1, mcy - 10, mcx + 2, mcy - 3, pal.accent, 240);
				c.Fill(mcx - 1, mcy + 3, mcx + 2, mcy + 10, pal.accent, 240);
			}
		}

		// Upper-right map action buttons: [rotate] (autorotate), [circle+dot] (center once), and [X] (mark / clear waypoint)
		{
			const bool rotActive = state.mapAutoRotate;
			const bool rotHover = state.hover.kind == HitTarget::MapAutoRotate;
			const auto rotBg = rotActive ? pal.accent : (rotHover ? pal.invertBg : pal.panel);
			const auto rotFg = rotActive ? pal.accentInk : (rotHover ? pal.invertInk : pal.ink);
			c.Fill((int)MapAutoRotateRect.left, (int)MapAutoRotateRect.top,
			       (int)MapAutoRotateRect.right, (int)MapAutoRotateRect.bottom, rotBg, 235);
			c.Frame((int)MapAutoRotateRect.left, (int)MapAutoRotateRect.top,
			        (int)MapAutoRotateRect.right, (int)MapAutoRotateRect.bottom, pal.border, rotActive ? 2 : 1, 245);
			static const uint16_t kAutoRotateIcon[16] = {
				0x0000, 0x07C0, 0x1FF4, 0x383C,
				0x301C, 0x603C, 0x6000, 0x6000,
				0x6006, 0x6006, 0x300C, 0x381C,
				0x1FF8, 0x07E0, 0x0000, 0x0000
			};
			const int irx = (int)((MapAutoRotateRect.left + MapAutoRotateRect.right) * 0.5f) - 16;
			const int iry = (int)((MapAutoRotateRect.top + MapAutoRotateRect.bottom) * 0.5f) - 16;
			c.DrawIcon16x16(kAutoRotateIcon, irx, iry, 2, rotFg);
		}
		{
			const bool ctrHover = state.hover.kind == HitTarget::MapCenterOnce;
			const auto ctrBg = ctrHover ? pal.invertBg : pal.panel;
			const auto ctrFg = ctrHover ? pal.invertInk : pal.ink;
			c.Fill((int)MapCenterOnceRect.left, (int)MapCenterOnceRect.top,
			       (int)MapCenterOnceRect.right, (int)MapCenterOnceRect.bottom, ctrBg, 235);
			c.Frame((int)MapCenterOnceRect.left, (int)MapCenterOnceRect.top,
			        (int)MapCenterOnceRect.right, (int)MapCenterOnceRect.bottom, pal.border, 1, 245);
			static const uint16_t kCenterOnceIcon[16] = {
				0x0000, 0x0000, 0x07E0, 0x1C38,
				0x300C, 0x2004, 0x4002, 0x4182,
				0x4182, 0x4002, 0x2004, 0x300C,
				0x1C38, 0x07E0, 0x0000, 0x0000
			};
			const int icx = (int)((MapCenterOnceRect.left + MapCenterOnceRect.right) * 0.5f) - 16;
			const int icy = (int)((MapCenterOnceRect.top + MapCenterOnceRect.bottom) * 0.5f) - 16;
			c.DrawIcon16x16(kCenterOnceIcon, icx, icy, 2, ctrFg);
		}
		detail::DrawButton(c, pal, MapMarkRect, "X",
		                   state.mapMarkMode, state.hover.kind == HitTarget::MapMark, 235, 2);
		if(!state.mapMarkMode && state.mapHasWaypoint) {
			c.Frame((int)MapMarkRect.left + 2, (int)MapMarkRect.top + 2,
			        (int)MapMarkRect.right - 2, (int)MapMarkRect.bottom - 2, pal.accent, 2, 245);
		}

		detail::DrawButton(c, pal, MapZoomOutRect, "-", false, state.hover.kind == HitTarget::MapZoomOut);
		detail::DrawSliderBar(c, pal, MapZoomSliderRect, state.mapZoom,
		                      state.hover.kind == HitTarget::MapZoomSlider);
		detail::DrawButton(c, pal, MapZoomInRect, "+", false, state.hover.kind == HitTarget::MapZoomIn);
		detail::DrawButton(c, pal, MapTrackRect, QuestVrLoc::Translate(lang, "TRACK").c_str(),
		                   state.mapTracking, state.hover.kind == HitTarget::MapTrack);
	} else if(app == AppMusic) {
		const char *tabNames[2] = { "RADIO", "MP3" };
		for(int i = 0; i < 2; ++i) {
			const Rect r = AppTabRect(i, 2);
			const bool active = (state.appSubTab == i);
			const bool hovered = (state.hover.kind == HitTarget::AppTab && state.hover.index == i);
			const Color bg = active ? pal.accent : (hovered ? pal.panel : pal.bgAlt);
			const Color fg = active ? pal.accentInk : pal.ink;
			c.Fill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, bg);
			c.Frame((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, pal.border, active ? 2 : 1);
			const std::string lbl = QuestVrLoc::Translate(lang, tabNames[i]);
			c.DrawTextCentered(lbl.c_str(), (int)((r.left + r.right) * 0.5f), (int)r.top + 8, 2, fg, 16);
		}

		if(state.appSubTab == 0) {
			// Radio tab: 9 stations + bottom transport/volume bar
			c.Frame(8, 74, 763, 386, pal.border, 1);
			const int totalRows = (int)state.rows.size();
			for(int vis = 0; vis < std::min(9, totalRows); ++vis) {
				const Rect r = AppRowRect(vis);
				const RowView &row = state.rows[vis];
				const bool hoveredRow = (state.hover.kind == HitTarget::MusicRadioStation && state.hover.index == vis);
				const bool highlight = hoveredRow || row.selected;
				const Color rowBg = highlight ? pal.invertBg : ((vis & 1) ? pal.bgAlt : pal.bg);
				const Color rowFg = highlight ? pal.invertInk : pal.ink;
				c.Fill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, rowBg);
				c.Fill((int)r.left, (int)r.bottom, (int)r.right, (int)r.bottom + 1, pal.border);
				c.DrawText(row.label.c_str(), (int)r.left + 10, (int)r.top + 8, 2, rowFg, 42);
				if(!row.value.empty()) {
					const std::string val = QuestVrLoc::Translate(lang, row.value);
					c.DrawTextCentered(val.c_str(), 660, (int)r.top + 8, 2, rowFg, 18);
				}
			}
			const char *playLabel = state.musicPlaying ? "STOP" : "PLAY";
			detail::DrawButton(c, pal, RadioPlayStopRect, QuestVrLoc::Translate(lang, playLabel).c_str(),
			                   state.musicPlaying, state.hover.kind == HitTarget::MusicPlayPause);
			detail::DrawButton(c, pal, RadioVolDecRect, "-", false, state.hover.kind == HitTarget::MusicVolDec);
			detail::DrawSliderBar(c, pal, RadioVolSliderRect, state.musicVolume,
			                      state.hover.kind == HitTarget::MusicVolSlider);
			detail::DrawButton(c, pal, RadioVolIncRect, "+", false, state.hover.kind == HitTarget::MusicVolInc);
		} else {
			// MP3 tab: Left track list + Right Now Playing / 2000s LCD dot visualizer / controls
			c.Frame(8, 74, 390, 430, pal.border, 1);
			const int totalTracks = (int)state.musicTracks.size();
			const int maxScroll = std::max(0, totalTracks - Mp3RowsVisible);
			const int scroll = std::clamp(state.musicTrackScroll, 0, maxScroll);
			if(totalTracks == 0) {
				c.DrawTextCentered("NO MP3 FILES IN /MP3", 200, 236, 2, pal.inkMuted, 28);
			} else {
				for(int vis = 0; vis < Mp3RowsVisible; ++vis) {
					const int idx = scroll + vis;
					if(idx >= totalTracks) break;
					const Rect r = Mp3RowRect(vis);
					const bool hovered = (state.hover.kind == HitTarget::MusicTrack && state.hover.index == vis);
					const bool selected = (idx == state.musicTrackSelected);
					const bool highlight = hovered || selected;
					const Color rowBg = highlight ? pal.invertBg : ((vis & 1) ? pal.bgAlt : pal.bg);
					const Color rowFg = highlight ? pal.invertInk : pal.ink;
					c.Fill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, rowBg);
					c.Fill((int)r.left, (int)r.bottom, (int)r.right, (int)r.bottom + 1, pal.border);
					c.DrawText(state.musicTracks[idx].c_str(), (int)r.left + 6, (int)r.top + 8, 2, rowFg, 30);
				}
			}
			detail::DrawScrollbar(c, pal, Mp3ScrollUpRect, Mp3ScrollTrackRect, Mp3ScrollDownRect,
			                      totalTracks, Mp3RowsVisible, scroll, state.hover);

			// Right player pane
			c.Fill(424, 74, 790, 430, pal.panel);
			c.Frame(424, 74, 790, 430, pal.border, 2);

			// Now Playing title box
			c.Fill(430, 80, 784, 118, pal.titleBg);
			c.Frame(430, 80, 784, 118, pal.border, 1);
			const std::string np = state.musicPausedByCar
				? QuestVrLoc::Translate(lang, "PAUSED BY CAR RADIO")
				: (state.musicNowPlaying.empty() ? std::string("STOPPED") : state.musicNowPlaying);
			c.DrawTextCentered(np.c_str(), 607, 92, 2, pal.titleInk, 28);

			// 2000s LCD Dot-Matrix Visualizer (16 bands x 10 dot rows with persistence blur)
			c.Fill((int)Mp3VisRect.left, (int)Mp3VisRect.top, (int)Mp3VisRect.right, (int)Mp3VisRect.bottom, pal.bg);
			c.Frame((int)Mp3VisRect.left, (int)Mp3VisRect.top, (int)Mp3VisRect.right, (int)Mp3VisRect.bottom, pal.border, 1);
			const int startX = (int)Mp3VisRect.left + 10;
			const int baseY = (int)Mp3VisRect.bottom - 7;
			for(int b = 0; b < 16; ++b) {
				const int dx0 = startX + b * 21;
				for(int row = 0; row < 10; ++row) {
					const float level = std::clamp(state.visualizerDots[b][row], 0.0f, 1.0f);
					const int dy1 = baseY - row * 15;
					const int dy0 = dy1 - 12;
					if(level <= 0.05f) {
						c.Fill(dx0, dy0, dx0 + 17, dy1, pal.bgAlt);
					} else if(level < 0.30f) {
						c.FillDither(dx0, dy0, dx0 + 17, dy1, pal.bgAlt, pal.inkMuted);
					} else if(level < 0.65f) {
						c.Fill(dx0, dy0, dx0 + 17, dy1, detail::BlendColor(pal.inkMuted, pal.ink, (level - 0.30f) / 0.35f));
					} else {
						const Color hot = (!pal.monochrome && row >= 8) ? pal.accent : pal.ink;
						c.Fill(dx0, dy0, dx0 + 17, dy1, hot);
					}
				}
			}

			// Transport buttons
			detail::DrawButton(c, pal, Mp3PrevRect, "|<", false, state.hover.kind == HitTarget::MusicPrev);
			detail::DrawButton(c, pal, Mp3PlayPauseRect,
			                   QuestVrLoc::Translate(lang, state.musicPlaying ? "PAUSE" : "PLAY").c_str(),
			                   state.musicPlaying, state.hover.kind == HitTarget::MusicPlayPause);
			detail::DrawButton(c, pal, Mp3NextRect, ">|", false, state.hover.kind == HitTarget::MusicNext);
			detail::DrawButton(c, pal, Mp3ShuffleRect, QuestVrLoc::Translate(lang, "SHUF").c_str(),
			                   state.musicShuffle, state.hover.kind == HitTarget::MusicShuffle);
			detail::DrawButton(c, pal, Mp3StopRect, QuestVrLoc::Translate(lang, "STOP").c_str(),
			                   false, state.hover.kind == HitTarget::MusicStop);

			// Track progress bar
			c.Fill(430, 340, 784, 356, pal.bgAlt);
			c.Frame(430, 340, 784, 356, pal.border, 1);
			if(state.musicTrackProgress >= 0.0f) {
				const int pw = (int)(350.0f * std::clamp(state.musicTrackProgress, 0.0f, 1.0f));
				if(pw > 0) c.Fill(432, 342, 432 + pw, 354, pal.accent);
			}

			// Volume row
			char volBuf[24];
			std::snprintf(volBuf, sizeof(volBuf), "VOL %d%%", (int)(state.musicVolume * 100.0f + 0.5f));
			c.DrawTextCentered(volBuf, 607, 364, 2, pal.ink, 16);
			detail::DrawButton(c, pal, Mp3VolDecRect, "-", false, state.hover.kind == HitTarget::MusicVolDec);
			detail::DrawSliderBar(c, pal, Mp3VolSliderRect, state.musicVolume,
			                      state.hover.kind == HitTarget::MusicVolSlider);
			detail::DrawButton(c, pal, Mp3VolIncRect, "+", false, state.hover.kind == HitTarget::MusicVolInc);
		}
	} else if(app == AppCamera) {
		// Fill full camera viewport with dark bezel letterbox, then punch transparent hole for aspect sub-rect
		c.Fill((int)CamViewportRect.left, (int)CamViewportRect.top,
		       (int)CamViewportRect.right, (int)CamViewportRect.bottom, { 12, 16, 14 }, 255);
		const Rect sub = CameraSubRect(state.camGalleryMode ? Aspect16x9 : state.camAspect);
		if(!state.camGalleryMode || state.camGalleryCount > 0) {
			c.ClearTransparent((int)sub.left, (int)sub.top, (int)sub.right, (int)sub.bottom);
		}
		c.Frame((int)sub.left, (int)sub.top, (int)sub.right, (int)sub.bottom, pal.border, 2, 240);

		const int cx = (int)((sub.left + sub.right) * 0.5f);
		const int cy = (int)((sub.top + sub.bottom) * 0.5f);

		if(state.camGalleryMode) {
			detail::DrawButton(c, pal, CamGalleryToggleRect, "< CAMERA", false,
			                   state.hover.kind == HitTarget::CamGalleryToggle, 225);
			char cntBuf[32];
			if(state.camGalleryCount > 0) {
				std::snprintf(cntBuf, sizeof(cntBuf), "%d / %d",
				              state.camGalleryIndex + 1, state.camGalleryCount);
			} else {
				std::snprintf(cntBuf, sizeof(cntBuf), "0 / 0");
				c.DrawTextCentered("NO CAPTURED PHOTOS YET", cx, cy - 8, 2, pal.inkMuted, 36);
			}
			c.BlendRect((int)sub.right - 108, (int)sub.top + 8, (int)sub.right - 8, (int)sub.top + 32, pal.titleBg, 200);
			c.DrawTextCentered(cntBuf, (int)sub.right - 58, (int)sub.top + 13, 2, pal.titleInk, 12);

			detail::DrawButton(c, pal, CamGalleryPrevRect, "< PREV", false,
			                   state.hover.kind == HitTarget::CamGalleryPrev, 215);
			detail::DrawButton(c, pal, CamGalleryNextRect, "NEXT >", false,
			                   state.hover.kind == HitTarget::CamGalleryNext, 215);
			if(!state.camGalleryFilename.empty()) {
				c.BlendRect(258, 404, 652, 434, pal.titleBg, 195);
				c.DrawTextCentered(state.camGalleryFilename.c_str(), 455, 412, 2, pal.titleInk, 30);
			}
			detail::DrawButton(c, pal, CamGalleryDeleteRect, "DELETE", false,
			                   state.hover.kind == HitTarget::CamGalleryDelete, 220);
		} else {
			// Subtle corner viewfinder brackets + center focus cross
			c.Fill(cx - 12, cy - 1, cx - 4, cy + 1, { 240, 245, 240 }, 180);
			c.Fill(cx + 4, cy - 1, cx + 12, cy + 1, { 240, 245, 240 }, 180);
			c.Fill(cx - 1, cy - 12, cx + 1, cy - 4, { 240, 245, 240 }, 180);
			c.Fill(cx - 1, cy + 4, cx + 1, cy + 12, { 240, 245, 240 }, 180);

			char galLabel[32];
			if(state.camGalleryCount > 0)
				std::snprintf(galLabel, sizeof(galLabel), "GALLERY (%d)", state.camGalleryCount);
			else
				std::snprintf(galLabel, sizeof(galLabel), "GALLERY");
			detail::DrawButton(c, pal, CamGalleryToggleRect, galLabel, false,
			                   state.hover.kind == HitTarget::CamGalleryToggle, 210);

			// Translucent zoom badge top-right of viewfinder
			char zoomBuf[24];
			std::snprintf(zoomBuf, sizeof(zoomBuf), "%.1fX", state.camZoomFactor);
			c.BlendRect((int)sub.right - 88, (int)sub.top + 8, (int)sub.right - 8, (int)sub.top + 32, pal.titleBg, 190);
			c.DrawTextCentered(zoomBuf, (int)sub.right - 48, (int)sub.top + 13, 2, pal.titleInk, 8);

			// Capture toast banner
			if(!state.camToast.empty()) {
				c.BlendRect(cx - 210, (int)sub.top + 10, cx + 210, (int)sub.top + 36, pal.titleBg, 215);
				c.Frame(cx - 210, (int)sub.top + 10, cx + 210, (int)sub.top + 36, pal.border, 1, 230);
				c.DrawTextCentered(state.camToast.c_str(), cx, (int)sub.top + 16, 2, pal.titleInk, 34);
			}

			// Shutter flash overlay
			if(state.camShutterFlash > 0.02f) {
				const uint8_t flashA = (uint8_t)std::clamp((int)(state.camShutterFlash * 220.0f), 0, 220);
				c.BlendRect((int)sub.left, (int)sub.top, (int)sub.right, (int)sub.bottom, { 255, 255, 255 }, flashA);
			}

			// Unobtrusive translucent bottom control bar
			detail::DrawButton(c, pal, CamAspectRect, CameraAspectLabel(state.camAspect),
			                   false, state.hover.kind == HitTarget::CamAspect, 215);
			detail::DrawButton(c, pal, CamFlipRect, QuestVrLoc::Translate(lang, state.camFront ? "FRONT" : "BACK").c_str(),
			                   state.camFront, state.hover.kind == HitTarget::CamFlip, 215);
			detail::DrawButton(c, pal, CamZoomOutRect, "-", false, state.hover.kind == HitTarget::CamZoomOut, 215);
			detail::DrawSliderBar(c, pal, CamZoomSliderRect, state.camZoomNormalized,
			                      state.hover.kind == HitTarget::CamZoomSlider, 215);
			detail::DrawButton(c, pal, CamZoomInRect, "+", false, state.hover.kind == HitTarget::CamZoomIn, 215);
			detail::DrawButton(c, pal, CamCaptureRect, QuestVrLoc::Translate(lang, "SHOT").c_str(),
			                   true, state.hover.kind == HitTarget::CamCapture, 230);
		}
	} else {
		// AppSettings (existing 8-tab + sub-tab + 9-row layout)
		const auto &tabs = GetTopTabs();
		const int activeTop = std::clamp(state.activeTopTab, 0, TopTabCount - 1);
		for(int i = 0; i < TopTabCount; ++i) {
			const Rect r = TopTabRect(i);
			const bool active = (i == activeTop);
			const bool hovered = (state.hover.kind == HitTarget::TopTab && state.hover.index == i);
			const Color bg = active ? pal.invertBg : (hovered ? pal.panel : pal.bgAlt);
			const Color fg = active ? pal.invertInk : pal.ink;
			c.RoundedFill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, bg);
			c.Frame((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, pal.border, active ? 2 : 1);
			const int cx = (int)((r.left + r.right) * 0.5f);
			c.DrawIcon8x8(detail::TabIcon8x8(tabs[i].iconId), cx - 8, (int)r.top + 5, 2, fg);
			const std::string tabLabel = QuestVrLoc::Translate(lang, tabs[i].label);
			c.DrawTextCentered(tabLabel.c_str(), cx, (int)r.top + 25, 2, fg, 5);
		}

		const int subCount = tabs[activeTop].subTabCount;
		const int activeSub = std::clamp(state.activeSubTab, 0, std::max(0, subCount - 1));
		for(int i = 0; i < subCount; ++i) {
			const Rect r = SubTabRect(i, subCount);
			const bool active = (i == activeSub);
			const bool hovered = (state.hover.kind == HitTarget::SubTab && state.hover.index == i);
			const Color bg = active ? pal.accent : (hovered ? pal.panel : pal.bg);
			const Color fg = active ? pal.accentInk : pal.ink;
			c.Fill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, bg);
			c.Frame((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, pal.border, active ? 2 : 1);
			const std::string subLabel = QuestVrLoc::Translate(lang, tabs[activeTop].subTabs[i].label);
			c.DrawTextCentered(subLabel.c_str(),
			                   (int)((r.left + r.right) * 0.5f), (int)r.top + 7, 2, fg, 10);
		}

		c.Frame(8, 115, 763, 434, pal.border, 1);
		if(state.controllerDiagram) {
			VrControllerDiagram::RenderRequest req;
			req.controller = VrControllerProfiles::ClampControllerType(state.diagramController);
			req.profile = state.diagramProfile;
			req.legendMode = VrControllerDiagram::ClampLegendMode(state.diagramLegendMode);
			req.isDetectedController = state.diagramDetected;
			req.showHeader = true;

			const auto dpal = VrControllerDiagram::MakePdaPalette(
				pal.bg.r, pal.bg.g, pal.bg.b,
				pal.bgAlt.r, pal.bgAlt.g, pal.bgAlt.b,
				pal.panel.r, pal.panel.g, pal.panel.b,
				pal.ink.r, pal.ink.g, pal.ink.b,
				pal.inkMuted.r, pal.inkMuted.g, pal.inkMuted.b,
				pal.border.r, pal.border.g, pal.border.b,
				pal.accent.r, pal.accent.g, pal.accent.b,
				pal.accentInk.r, pal.accentInk.g, pal.accentInk.b,
				pal.titleBg.r, pal.titleBg.g, pal.titleBg.b,
				pal.titleInk.r, pal.titleInk.g, pal.titleInk.b,
				pal.monochrome);

			VrControllerDiagram::Render(rgbaOut, Width, Height, 8, 116, 784, 282, req, dpal);

			detail::DrawButton(c, pal, DiagramPrevCtrlRect, "< CTRL",
			                   false, state.hover.kind == HitTarget::DiagramPrevCtrl, 255, 2);
			detail::DrawButton(c, pal, DiagramNextCtrlRect, "CTRL >",
			                   false, state.hover.kind == HitTarget::DiagramNextCtrl, 255, 2);
			std::string profBtn = "PROFILE: " + req.profile.name;
			detail::DrawButton(c, pal, DiagramCycleProfileRect, profBtn.c_str(),
			                   false, state.hover.kind == HitTarget::DiagramCycleProfile, 255, 2);
			const std::string modeLbl = QuestVrLoc::Translate(
				lang, req.legendMode == VrControllerDiagram::LEGEND_VEHICLE ? "VEHICLE" : "ON-FOOT");
			detail::DrawButton(c, pal, DiagramToggleModeRect, modeLbl.c_str(),
			                   req.legendMode == VrControllerDiagram::LEGEND_VEHICLE,
			                   state.hover.kind == HitTarget::DiagramToggleMode, 255, 2);
		} else {
		const int totalRows = (int)state.rows.size();
		const int maxScroll = std::max(0, totalRows - RowsVisible);
		const int scroll = std::clamp(state.scrollOffset, 0, maxScroll);

		for(int vis = 0; vis < RowsVisible; ++vis) {
			const int idx = scroll + vis;
			const Rect r = RowRect(vis);
			if(idx >= totalRows) break;
			const RowView &row = state.rows[idx];

			const bool hoveredRow = (state.hover.kind == HitTarget::RowBody ||
			                         state.hover.kind == HitTarget::RowDec ||
			                         state.hover.kind == HitTarget::RowInc) &&
			                        state.hover.index == vis;
			const bool highlight = hoveredRow || row.selected;

			const Color rowBg = highlight ? pal.invertBg : ((vis & 1) ? pal.bgAlt : pal.bg);
			const Color rowFg = !row.available ? pal.inkMuted : (highlight ? pal.invertInk : pal.ink);

			c.Fill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, rowBg);
			c.Fill((int)r.left, (int)r.bottom, (int)r.right, (int)r.bottom + 1, pal.border);

			const std::string dispLabel = QuestVrLoc::Translate(lang, row.label);
			const std::string dispValue = row.value.empty() ? std::string() : QuestVrLoc::Translate(lang, row.value);

			if(!row.hasStepper && dispValue.empty() && dispLabel.size() > 58) {
				c.DrawText(dispLabel.c_str(), (int)r.left + 8, (int)r.top + 13, 1, rowFg, 120);
			} else {
				const int maxLabelChars = row.hasStepper ? 34 : (dispValue.empty() ? 60 : 40);
				c.DrawText(dispLabel.c_str(), (int)r.left + 8, (int)r.top + 10, 2, rowFg, maxLabelChars);
			}

			if(row.hasStepper) {
				if(!dispValue.empty()) {
					c.DrawTextCentered(dispValue.c_str(), 536, (int)r.top + 10, 2, rowFg, 17);
				}
				const Rect decR = RowDecRect(vis);
				const Rect incR = RowIncRect(vis);
				const bool decHov = state.hover.kind == HitTarget::RowDec && state.hover.index == vis;
				const bool incHov = state.hover.kind == HitTarget::RowInc && state.hover.index == vis;
				auto drawStep = [&](const Rect &sr, const char *sym, bool hov) {
					const Color sbg = hov ? pal.accent : (highlight ? pal.bg : pal.panel);
					const Color sfg = hov ? pal.accentInk : pal.ink;
					c.Fill((int)sr.left, (int)sr.top, (int)sr.right, (int)sr.bottom, sbg);
					c.Frame((int)sr.left, (int)sr.top, (int)sr.right, (int)sr.bottom, pal.border, 1);
					c.DrawTextCentered(sym, (int)((sr.left + sr.right) * 0.5f), (int)sr.top + 8, 2, sfg, 2);
				};
				drawStep(decR, "<", decHov);
				drawStep(incR, ">", incHov);
			} else if(!dispValue.empty()) {
				c.DrawTextCentered(dispValue.c_str(), 660, (int)r.top + 10, 2, rowFg, 16);
			}

			if(row.sliderProgress >= 0.0f) {
				const float prog = std::clamp(row.sliderProgress, 0.0f, 1.0f);
				const int bx0 = 442, bx1 = 634, by0 = (int)r.bottom - 5, by1 = (int)r.bottom - 1;
				c.Frame(bx0, by0, bx1, by1, rowFg, 1);
				const int fillW = (int)((bx1 - bx0 - 2) * prog);
				if(fillW > 0) c.Fill(bx0 + 1, by0 + 1, bx0 + 1 + fillW, by1 - 1, rowFg);
			}
		}

		detail::DrawScrollbar(c, pal, ScrollUpRect, ScrollTrackRect, ScrollDownRect,
		                      totalRows, RowsVisible, scroll, state.hover);
		}
	}

	// --- Status Line (y = 435..454) & Hardware Bottom Button Legend Strip (y = 456..476) ---
	if(app != AppCamera) {
		c.Fill(6, 435, Width - 6, 454, pal.panel);
		c.Frame(6, 435, Width - 6, 454, pal.border, 1);
		const std::string rawFooter = !state.pageIndicator.empty()
			? state.pageIndicator
			: (!state.statusLine.empty()
			   ? state.statusLine
			   : std::string("LOVE MEDIA | TOUCH GLASS OR HOLD A (CAR: X) + TRIGGER"));
		const std::string dispFooter = QuestVrLoc::Translate(lang, rawFooter);
		c.DrawTextCentered(dispFooter.c_str(), Width / 2, 441, 1, pal.ink, 118);
	}

	// Hardware button alignment bar (y = 456..476) above the 5 physical bezel buttons
	c.Fill(6, 456, Width - 6, 476, pal.bgAlt);
	c.Frame(6, 456, Width - 6, 476, pal.border, 1);
	auto drawHwHint = [&](int x0, int x1, const char *lbl, bool active, bool dim) {
		const Color bg = active ? pal.accent : pal.panel;
		const Color fg = active ? pal.accentInk : (dim ? pal.inkMuted : pal.ink);
		c.Fill(x0, 458, x1, 474, bg);
		c.Frame(x0, 458, x1, 474, pal.border, 1);
		c.DrawTextCentered(lbl, (x0 + x1) / 2, 463, 1, fg, 8);
	};
	drawHwHint(26, 86,   "<", state.hover.kind == HitTarget::BezelBack, false);
	drawHwHint(98, 158,  "<< PG", state.hover.kind == HitTarget::BezelPrevPage, !state.hasPrevNextPage);
	drawHwHint(370, 430, QuestVrLoc::Translate(lang, "HOME").c_str(),
	           app == AppHome || state.hover.kind == HitTarget::BezelHome, false);
	drawHwHint(642, 702, "PG >>", state.hover.kind == HitTarget::BezelNextPage, !state.hasPrevNextPage);
	drawHwHint(714, 774, QuestVrLoc::Translate(lang, state.locked ? "LOCK*" : "LOCK").c_str(),
	           state.locked || state.hover.kind == HitTarget::BezelLock, false);

	// --- Confirmation Modal Dialog (overlays any app) ---
	if(state.modalOpen) {
		c.BlendRect(2, 35, Width - 2, Height - 2, pal.titleBg, 150);
		const Rect &m = ModalBoxRect;
		c.Fill((int)m.left, (int)m.top, (int)m.right, (int)m.bottom, pal.bg);
		c.Frame((int)m.left, (int)m.top, (int)m.right, (int)m.bottom, pal.border, 3);
		c.Fill((int)m.left + 3, (int)m.top + 3, (int)m.right - 3, (int)m.top + 34, pal.titleBg);
		c.DrawTextCentered(QuestVrLoc::Translate(lang, state.modalTitle).c_str(),
		                   (int)((m.left + m.right) * 0.5f), (int)m.top + 11, 2, pal.titleInk, 34);
		c.DrawTextCentered(state.modalBody.c_str(),
		                   (int)((m.left + m.right) * 0.5f), (int)m.top + 66, 2, pal.ink, 36);
		const bool okActive = state.hover.kind == HitTarget::DialogOk || (state.locked && state.modalFocus == 0);
		const bool cancelActive = state.hover.kind == HitTarget::DialogCancel || (state.locked && state.modalFocus == 1);
		detail::DrawButton(c, pal, ModalOkRect, QuestVrLoc::Translate(lang, "OK").c_str(),
		                   okActive, okActive);
		detail::DrawButton(c, pal, ModalCancelRect, QuestVrLoc::Translate(lang, "CANCEL").c_str(),
		                   cancelActive, cancelActive);
	}

	// Pointer reticle drawn crisply on top when aiming/hovering
	if(state.hasPointer && state.pointerX >= 0.0f && state.pointerX < (float)Width &&
	   state.pointerY >= 0.0f && state.pointerY < (float)Height) {
		const int px = (int)state.pointerX;
		const int py = (int)state.pointerY;
		c.Fill(px - 5, py - 1, px + 6, py + 2, pal.reticle);
		c.Fill(px - 1, py - 5, px + 2, py + 6, pal.reticle);
	}
}

} // namespace QuestPdaUi
