#pragma once
#include "QuestPdaLayout.h"
#include "../core/QuestVrLocalization.h"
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
};

struct RenderState {
	int theme = QuestPdaLayout::ThemeClassicGreenLcd;
	int language = QuestVrLoc::LangEnglish;
	int activeTopTab = 0;
	int activeSubTab = 0;
	int scrollOffset = 0;
	int clockHours = 12;
	int clockMinutes = 0;
	bool pinned = false;
	bool laserActive = false;
	bool hasPointer = false;
	float pointerX = 0.0f;
	float pointerY = 0.0f;
	QuestPdaLayout::HitTarget hover;
	std::string pageHeading;
	std::string statusLine;
	std::vector<RowView> rows;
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
		{'/',{0x01,0x02,0x02,0x04,0x08,0x08,0x10}},
		{'%',{0x19,0x1A,0x02,0x04,0x08,0x0B,0x13}},
		{'<',{0x02,0x04,0x08,0x10,0x08,0x04,0x02}},
		{'>',{0x08,0x04,0x02,0x01,0x02,0x04,0x08}},
		{'(',{0x02,0x04,0x08,0x08,0x08,0x04,0x02}},
		{')',{0x08,0x04,0x02,0x02,0x02,0x04,0x08}},
		{'[',{0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}},
		{']',{0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}},
		{'!',{0x04,0x04,0x04,0x04,0x04,0x00,0x04}},
		{'_',{0x00,0x00,0x00,0x00,0x00,0x00,0x1F}},
		{'|',{0x04,0x04,0x04,0x04,0x04,0x04,0x04}},
		{'*',{0x00,0x15,0x0E,0x1F,0x0E,0x15,0x00}},
		{'\'',{0x04,0x04,0x08,0x00,0x00,0x00,0x00}},
		{'#',{0x0A,0x1F,0x0A,0x0A,0x1F,0x0A,0x00}},
		{'&',{0x0C,0x12,0x14,0x08,0x15,0x12,0x0D}},
		{'=',{0x00,0x00,0x1F,0x00,0x1F,0x00,0x00}},
		{'^',{0x04,0x0A,0x11,0x00,0x00,0x00,0x00}},
	};
	if(c == ' ') return kSpace;
	for(const auto &e : kTable) {
		if(e.ch == c) return e.rows;
	}
	return kQuest;
}

// 8x8 pixel icons for the 8 top tabs.
inline const uint8_t *TabIcon8x8(int iconId) {
	static const uint8_t kIcons[8][8] = {
		// 0: GFX (Monitor)
		{ 0xFF, 0x81, 0xBD, 0xA5, 0x81, 0xFF, 0x18, 0x3C },
		// 1: HUD (Radar/Frame)
		{ 0xFF, 0x81, 0x99, 0xA5, 0xA5, 0x99, 0x81, 0xFF },
		// 2: VEH (Car)
		{ 0x00, 0x3C, 0x42, 0xFF, 0xFF, 0xDB, 0x66, 0x00 },
		// 3: CTRL (D-Pad)
		{ 0x18, 0x18, 0xFF, 0xFF, 0xFF, 0x18, 0x18, 0x00 },
		// 4: WPN (Crosshair)
		{ 0x18, 0x3C, 0x5A, 0xFF, 0xFF, 0x5A, 0x3C, 0x18 },
		// 5: WRLD (Globe)
		{ 0x3C, 0x5A, 0x99, 0xFF, 0xFF, 0x99, 0x5A, 0x3C },
		// 6: AUD (Speaker)
		{ 0x08, 0x18, 0x7A, 0x7D, 0x7D, 0x7A, 0x18, 0x08 },
		// 7: MOD (Star)
		{ 0x18, 0x18, 0xFF, 0x7E, 0x3C, 0x66, 0xC3, 0x00 },
	};
	return kIcons[iconId & 7];
}

struct Canvas {
	uint8_t *rgba;
	int w, h;

	void Put(int x, int y, QuestPdaLayout::Color c) {
		if(x < 0 || x >= w || y < 0 || y >= h) return;
		const size_t off = ((size_t)y * (size_t)w + (size_t)x) * 4u;
		rgba[off + 0] = c.r;
		rgba[off + 1] = c.g;
		rgba[off + 2] = c.b;
		rgba[off + 3] = 255;
	}

	void Fill(int x0, int y0, int x1, int y1, QuestPdaLayout::Color c) {
		x0 = std::max(0, x0); y0 = std::max(0, y0);
		x1 = std::min(w, x1); y1 = std::min(h, y1);
		for(int y = y0; y < y1; ++y) {
			uint8_t *row = rgba + ((size_t)y * (size_t)w + (size_t)x0) * 4u;
			for(int x = x0; x < x1; ++x) {
				row[0] = c.r; row[1] = c.g; row[2] = c.b; row[3] = 255;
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

	void Frame(int x0, int y0, int x1, int y1, QuestPdaLayout::Color c, int thickness = 1) {
		Fill(x0, y0, x1, y0 + thickness, c);
		Fill(x0, y1 - thickness, x1, y1, c);
		Fill(x0, y0, x0 + thickness, y1, c);
		Fill(x1 - thickness, y0, x1, y1, c);
	}

	void RoundedFill(int x0, int y0, int x1, int y1, QuestPdaLayout::Color c) {
		Fill(x0 + 2, y0, x1 - 2, y1, c);
		Fill(x0 + 1, y0 + 1, x1 - 1, y1 - 1, c);
		Fill(x0, y0 + 2, x1, y1 - 2, c);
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
};

} // namespace detail

inline void Render(const RenderState &state, uint8_t *rgbaOut) {
	using namespace QuestPdaLayout;
	const Palette &pal = GetPalette(state.theme);
	detail::Canvas c{ rgbaOut, Width, Height };

	// Base LCD canvas
	c.Fill(0, 0, Width, Height, pal.bg);

	// Subtle 2001 LCD scanline texture on monochrome palettes
	if(pal.monochrome) {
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

	// Brand pill + OS version
	c.RoundedFill(8, 5, 198, 29, pal.monochrome ? pal.bg : pal.accent);
	c.DrawText("LOVEOS 3.1", 18, 10, 2, pal.monochrome ? pal.ink : pal.accentInk, 14);

	// In-game clock + tiny pixel battery icon
	char clockBuf[24];
	std::snprintf(clockBuf, sizeof(clockBuf), "%02d:%02d",
	              std::clamp(state.clockHours, 0, 23),
	              std::clamp(state.clockMinutes, 0, 59));
	c.DrawText(clockBuf, 214, 10, 2, pal.titleInk, 8);

	// Battery glyph (24x12)
	c.Frame(290, 11, 314, 23, pal.titleInk, 1);
	c.Fill(314, 14, 317, 20, pal.titleInk);
	c.Fill(292, 13, 308, 21, pal.titleInk);

	// Compact device badge in center-right
	c.DrawText("LOVEPAD 2001", 342, 13, 1, pal.titleInk, 16);

	// Title bar action buttons: [BACK] [PIN] [CTR] [X]
	auto drawTitleBtn = [&](const Rect &r, const char *label, bool active, bool hovered) {
		const Color fill = (active || hovered) ? pal.invertInk : pal.panel;
		const Color textCol = (active || hovered) ? pal.invertBg : pal.ink;
		c.RoundedFill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, fill);
		c.Frame((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, pal.border, 1);
		c.DrawTextCentered(label, (int)((r.left + r.right) * 0.5f), (int)r.top + 6, 2, textCol, 5);
	};
	const int lang = QuestVrLoc::ClampLang(state.language);
	drawTitleBtn(BackButtonRect, QuestVrLoc::Translate(lang, "<BACK").c_str(), false,
	             state.hover.kind == HitTarget::Back);
	drawTitleBtn(PinButtonRect, QuestVrLoc::Translate(lang, state.pinned ? "PIN*" : "PIN").c_str(), state.pinned,
	             state.hover.kind == HitTarget::Pin);
	drawTitleBtn(RecenterButtonRect, QuestVrLoc::Translate(lang, "CTR").c_str(), false,
	             state.hover.kind == HitTarget::Recenter);
	drawTitleBtn(CloseButtonRect, "X", false,
	             state.hover.kind == HitTarget::Close);

	// --- Top 8 Folder Tabs (y = 36..80) ---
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

	// --- Sub-Tab Strip (y = 84..112) ---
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

	// --- Content Panel & Rows (y = 116..435) ---
	c.Frame(8, 115, 763, 435, pal.border, 1);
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

		// Label on left (auto-scale down to 1x for long read-only info lines like About)
		if(!row.hasStepper && dispValue.empty() && dispLabel.size() > 58) {
			c.DrawText(dispLabel.c_str(), (int)r.left + 8, (int)r.top + 13, 1, rowFg, 120);
		} else {
			const int maxLabelChars = row.hasStepper ? 34 : (dispValue.empty() ? 60 : 40);
			c.DrawText(dispLabel.c_str(), (int)r.left + 8, (int)r.top + 10, 2, rowFg, maxLabelChars);
		}

		// Value / Slider / Stepper on right
		if(row.hasStepper) {
			// Value text to the left of the [<] [>] buttons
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

		// Optional pixel slider bar under value
		if(row.sliderProgress >= 0.0f) {
			const float prog = std::clamp(row.sliderProgress, 0.0f, 1.0f);
			const int bx0 = 442, bx1 = 634, by0 = (int)r.bottom - 5, by1 = (int)r.bottom - 1;
			c.Frame(bx0, by0, bx1, by1, rowFg, 1);
			const int fillW = (int)((bx1 - bx0 - 2) * prog);
			if(fillW > 0) c.Fill(bx0 + 1, by0 + 1, bx0 + 1 + fillW, by1 - 1, rowFg);
		}
	}

	// --- Classic Palm OS Vertical Scrollbar (x = 606..632) ---
	auto drawScrollBtn = [&](const Rect &r, const char *sym, bool hov) {
		c.Fill((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, hov ? pal.invertBg : pal.panel);
		c.Frame((int)r.left, (int)r.top, (int)r.right, (int)r.bottom, pal.border, 1);
		c.DrawTextCentered(sym, (int)((r.left + r.right) * 0.5f), (int)r.top + 7, 2,
		                   hov ? pal.invertInk : pal.ink, 1);
	};
	drawScrollBtn(ScrollUpRect, "^", state.hover.kind == HitTarget::ScrollUp);
	drawScrollBtn(ScrollDownRect, "V", state.hover.kind == HitTarget::ScrollDown);

	c.FillDither((int)ScrollTrackRect.left, (int)ScrollTrackRect.top,
	             (int)ScrollTrackRect.right, (int)ScrollTrackRect.bottom, pal.bg, pal.panel);
	c.Frame((int)ScrollTrackRect.left, (int)ScrollTrackRect.top,
	        (int)ScrollTrackRect.right, (int)ScrollTrackRect.bottom, pal.border, 1);

	const float trackH = ScrollTrackRect.bottom - ScrollTrackRect.top - 4.0f;
	const float thumbFrac = totalRows > RowsVisible ? (float)RowsVisible / (float)totalRows : 1.0f;
	const float thumbH = std::max(24.0f, trackH * thumbFrac);
	const float thumbOffset = maxScroll > 0 ? ((float)scroll / (float)maxScroll) * (trackH - thumbH) : 0.0f;
	const int ty0 = (int)(ScrollTrackRect.top + 2.0f + thumbOffset);
	const int ty1 = (int)(ty0 + thumbH);
	c.Fill((int)ScrollTrackRect.left + 3, ty0, (int)ScrollTrackRect.right - 3, ty1,
	       state.hover.kind == HitTarget::ScrollTrack ? pal.accent : pal.invertBg);

	// --- Bottom Status / Love Media Footer (y = 439..476) ---
	c.Fill(6, 439, Width - 6, 474, pal.panel);
	c.Frame(6, 439, Width - 6, 474, pal.border, 1);
	const std::string rawFooter = !state.statusLine.empty()
		? state.statusLine
		: std::string("LOVE MEDIA | TOUCH GLASS OR HOLD A (CAR: X) + TRIGGER | GRIP BEZEL TO MOVE");
	const std::string dispFooter = QuestVrLoc::Translate(lang, rawFooter);
	c.DrawTextCentered(dispFooter.c_str(), Width / 2, 449, 1, pal.ink, 120);

	// Pointer reticle drawn crisply on the LCD when aiming/hovering
	if(state.hasPointer && state.pointerX >= 0.0f && state.pointerX < (float)Width &&
	   state.pointerY >= 0.0f && state.pointerY < (float)Height) {
		const int px = (int)state.pointerX;
		const int py = (int)state.pointerY;
		c.Fill(px - 5, py - 1, px + 6, py + 2, pal.reticle);
		c.Fill(px - 1, py - 5, px + 2, py + 6, pal.reticle);
	}
}

} // namespace QuestPdaUi
