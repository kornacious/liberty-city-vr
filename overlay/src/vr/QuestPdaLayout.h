#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace QuestPdaLayout {

constexpr int Width = 800;
constexpr int Height = 480;
constexpr int RowsVisible = 9;

// Outer 3D casing/bezel extent in logical screen pixels.
constexpr float BezelLeft = -28.0f;
constexpr float BezelRight = 828.0f;
constexpr float BezelTop = -36.0f;
constexpr float BezelBottom = 532.0f;

// Corner resize grip in outer bezel (bottom-right).
constexpr float ResizeMinX = 776.0f;
constexpr float ResizeMinY = 478.0f;

// Physical width bounds in metres (height is Width * 0.60).
constexpr float DefaultWidth = 0.56f;
constexpr float MinWidth = 0.28f;
constexpr float MaxWidth = 1.05f;

struct Color {
	uint8_t r, g, b;
};

enum Theme {
	ThemeClassicGreenLcd = 0,
	ThemeBeigePaperLcd = 1,
	ThemeNightBacklit = 2,
	ThemeLovePadColor = 3,
	ThemeCount = 4
};

struct Palette {
	const char *name;
	bool monochrome;
	Color bg;
	Color bgAlt;
	Color panel;
	Color ink;
	Color inkMuted;
	Color invertBg;
	Color invertInk;
	Color border;
	Color accent;
	Color accentInk;
	Color titleBg;
	Color titleInk;
	Color bezelOuter;
	Color bezelInner;
	Color bezelAccent;
	Color laserStart;
	Color laserEnd;
	Color reticle;
};

inline int ClampTheme(int theme) {
	return theme < 0 ? 0 : (theme >= ThemeCount ? ThemeCount - 1 : theme);
}

inline const Palette &GetPalette(int theme) {
	static const Palette palettes[ThemeCount] = {
		// 0: Classic Green LCD (default - 2001 reflective olive-green monochrome)
		{
			"CLASSIC GREEN LCD", true,
			{ 158, 168, 132 }, // bg
			{ 148, 158, 122 }, // bgAlt
			{ 138, 148, 112 }, // panel
			{  22,  30,  20 }, // ink
			{  64,  74,  54 }, // inkMuted
			{  24,  34,  22 }, // invertBg
			{ 164, 174, 138 }, // invertInk
			{  34,  44,  30 }, // border
			{  42,  54,  36 }, // accent
			{ 164, 174, 138 }, // accentInk
			{  24,  34,  22 }, // titleBg
			{ 164, 174, 138 }, // titleInk
			{  52,  54,  58 }, // bezelOuter
			{  36,  38,  42 }, // bezelInner
			{ 138, 146, 128 }, // bezelAccent
			{ 130, 210, 140 }, // laserStart
			{ 230, 250, 170 }, // laserEnd
			{  22,  30,  20 }, // reticle
		},
		// 1: Beige Paper LCD (warm Palm IIIx/Vx parchment)
		{
			"BEIGE PAPER LCD", true,
			{ 207, 201, 178 }, // bg
			{ 196, 190, 166 }, // bgAlt
			{ 186, 179, 154 }, // panel
			{  26,  25,  22 }, // ink
			{  94,  89,  76 }, // inkMuted
			{  32,  30,  26 }, // invertBg
			{ 212, 206, 184 }, // invertInk
			{  46,  43,  38 }, // border
			{  54,  50,  44 }, // accent
			{ 212, 206, 184 }, // accentInk
			{  32,  30,  26 }, // titleBg
			{ 212, 206, 184 }, // titleInk
			{  66,  64,  60 }, // bezelOuter
			{  46,  44,  40 }, // bezelInner
			{ 176, 168, 148 }, // bezelAccent
			{ 215, 198, 150 }, // laserStart
			{ 255, 240, 190 }, // laserEnd
			{  26,  25,  22 }, // reticle
		},
		// 2: Night Backlit (inverted glowing Indiglo LCD)
		{
			"NIGHT BACKLIT", true,
			{  14,  34,  30 }, // bg
			{  18,  44,  38 }, // bgAlt
			{  22,  52,  46 }, // panel
			{ 102, 240, 184 }, // ink
			{  52, 140, 108 }, // inkMuted
			{  92, 224, 172 }, // invertBg
			{  12,  30,  26 }, // invertInk
			{  66, 178, 138 }, // border
			{  84, 212, 164 }, // accent
			{  12,  30,  26 }, // accentInk
			{  30,  86,  72 }, // titleBg
			{ 152, 255, 212 }, // titleInk
			{  34,  38,  42 }, // bezelOuter
			{  22,  26,  30 }, // bezelInner
			{  76, 196, 152 }, // bezelAccent
			{  80, 220, 180 }, // laserStart
			{ 170, 255, 225 }, // laserEnd
			{ 180, 255, 225 }, // reticle
		},
		// 3: LovePad Color (2000s Palm IIIc 256-color TFT)
		{
			"LOVEPAD COLOR", false,
			{ 232, 236, 240 }, // bg
			{ 218, 224, 232 }, // bgAlt
			{ 204, 212, 224 }, // panel
			{  20,  22,  26 }, // ink
			{  96, 106, 120 }, // inkMuted
			{  28,  92, 158 }, // invertBg
			{ 248, 250, 252 }, // invertInk
			{  48,  64,  88 }, // border
			{ 184,  41,  47 }, // accent (Love Media crimson)
			{ 252, 248, 244 }, // accentInk
			{  16,  40,  80 }, // titleBg
			{ 244, 248, 255 }, // titleInk
			{  58,  62,  70 }, // bezelOuter
			{  38,  42,  48 }, // bezelInner
			{ 196,  52,  56 }, // bezelAccent
			{  90, 180, 255 }, // laserStart
			{ 255, 220, 120 }, // laserEnd
			{ 184,  41,  47 }, // reticle
		},
	};
	return palettes[ClampTheme(theme)];
}

// Mirrors eQuestSettingsPage values so this header stays dependency-free.
struct SubTab {
	const char *label;
	int page;
};

struct TopTab {
	const char *label;
	int iconId;
	int subTabCount;
	SubTab subTabs[6];
};

constexpr int TopTabCount = 8;

// Page ID constants matching QuestSettingsMenu.h enum eQuestSettingsPage.
enum PageId {
	PageSettings = 0,
	PageGraphics = 1,
	PageOptimizations = 2,
	PageLighting = 3,
	PageWater = 4,
	PageWeapons = 5,
	PageHud = 6,
	PageWristRadar = 7,
	PageTraffic = 8,
	PageRagdoll = 9,
	PageDeformation = 10,
	PageModelAssets = 11,
	PageVehicle = 12,
	PageVehicleCalibration = 13,
	PageRadio = 14,
	PageSpeedometer = 15,
	PageLocomotion = 16,
	PageHeadCalibration = 17,
	PageControls = 18,
	PageCalibration = 19,
	PageHolsters = 20,
	PageCheats = 21,
	PageMissions = 22,
	PageAbout = 23,
	PageSimulation = 24,
	PageAudio = 25,
	PageLanguage = 26,
	PageVisualization = 27,
	PageHudNotifications = 28,
	PageMirrors = 29,
	PageTriPack = 30,
	PagePda = 31,
};

inline const TopTab (&GetTopTabs())[TopTabCount] {
	static const TopTab tabs[TopTabCount] = {
		{ "GFX", 0, 6, {
			{ "MAIN",  PageGraphics },
			{ "OPT",   PageOptimizations },
			{ "LIGHT", PageLighting },
			{ "WATER", PageWater },
			{ "LOOK",  PageModelAssets },
			{ "VIZ",   PageVisualization },
		} },
		{ "HUD", 1, 4, {
			{ "MAIN",  PageHud },
			{ "RADAR", PageWristRadar },
			{ "NOTIF", PageHudNotifications },
			{ "PDA",   PagePda },
		} },
		{ "VEH", 2, 4, {
			{ "MAIN",   PageVehicle },
			{ "SPEED",  PageSpeedometer },
			{ "MIRROR", PageMirrors },
			{ "CALIB",  PageVehicleCalibration },
		} },
		{ "CTRL", 3, 4, {
			{ "CTRL",  PageControls },
			{ "MOVE",  PageLocomotion },
			{ "HEAD",  PageHeadCalibration },
			{ "CALIB", PageCalibration },
		} },
		{ "WPN", 4, 2, {
			{ "WEAPONS",  PageWeapons },
			{ "HOLSTERS", PageHolsters },
		} },
		{ "WRLD", 5, 3, {
			{ "TRAFFIC", PageTraffic },
			{ "RAGDOLL", PageRagdoll },
			{ "DEFORM",  PageDeformation },
		} },
		{ "AUD", 6, 3, {
			{ "AUDIO", PageAudio },
			{ "RADIO", PageRadio },
			{ "LANG",  PageLanguage },
		} },
		{ "MOD", 7, 4, {
			{ "CHEATS", PageCheats },
			{ "MISSN",  PageMissions },
			{ "REPLAY", PageSimulation },
			{ "ABOUT",  PageAbout },
		} },
	};
	return tabs;
}

inline bool FindTabForPage(int page, int &topTabOut, int &subTabOut) {
	const auto &tabs = GetTopTabs();
	if(page == PageTriPack) {
		topTabOut = 0;
		subTabOut = 4; // LOOK
		return true;
	}
	for(int t = 0; t < TopTabCount; ++t) {
		for(int s = 0; s < tabs[t].subTabCount; ++s) {
			if(tabs[t].subTabs[s].page == page) {
				topTabOut = t;
				subTabOut = s;
				return true;
			}
		}
	}
	return false;
}

struct Rect {
	float left, top, right, bottom;
	bool Contains(float x, float y) const {
		return x >= left && x <= right && y >= top && y <= bottom;
	}
};

// Title bar buttons
constexpr Rect BackButtonRect     = { 548.0f, 4.0f, 622.0f, 30.0f };
constexpr Rect PinButtonRect      = { 626.0f, 4.0f, 682.0f, 30.0f };
constexpr Rect RecenterButtonRect = { 686.0f, 4.0f, 742.0f, 30.0f };
constexpr Rect CloseButtonRect    = { 746.0f, 4.0f, 794.0f, 30.0f };

// Tab bars
constexpr float TopTabTop = 36.0f;
constexpr float TopTabBottom = 80.0f;
constexpr float TopTabLeft = 8.0f;
constexpr float TopTabRight = 792.0f;

constexpr float SubTabTop = 84.0f;
constexpr float SubTabBottom = 112.0f;
constexpr float SubTabLeft = 8.0f;
constexpr float SubTabRight = 792.0f;

// Content rows & scrollbar
constexpr float RowAreaLeft = 10.0f;
constexpr float RowAreaRight = 760.0f;
constexpr float RowAreaTop = 118.0f;
constexpr float RowHeight = 33.0f;
constexpr float RowPitch = 35.0f;
constexpr float RowDecLeft = 644.0f;
constexpr float RowDecRight = 698.0f;
constexpr float RowIncLeft = 702.0f;
constexpr float RowIncRight = 756.0f;

constexpr Rect ScrollUpRect    = { 766.0f, 118.0f, 792.0f, 146.0f };
constexpr Rect ScrollTrackRect = { 766.0f, 148.0f, 792.0f, 403.0f };
constexpr Rect ScrollDownRect  = { 766.0f, 405.0f, 792.0f, 433.0f };

inline Rect TopTabRect(int index) {
	const float w = (TopTabRight - TopTabLeft) / (float)TopTabCount;
	const float x0 = TopTabLeft + index * w;
	return { x0 + 1.0f, TopTabTop, x0 + w - 1.0f, TopTabBottom };
}

inline Rect SubTabRect(int index, int count) {
	if(count <= 0) return { 0, 0, 0, 0 };
	const float w = (SubTabRight - SubTabLeft) / (float)count;
	const float x0 = SubTabLeft + index * w;
	return { x0 + 1.0f, SubTabTop, x0 + w - 1.0f, SubTabBottom };
}

inline Rect RowRect(int visibleIndex) {
	const float y0 = RowAreaTop + visibleIndex * RowPitch;
	return { RowAreaLeft, y0, RowAreaRight, y0 + RowHeight };
}

inline Rect RowDecRect(int visibleIndex) {
	const float y0 = RowAreaTop + visibleIndex * RowPitch;
	return { RowDecLeft, y0 + 2.0f, RowDecRight, y0 + RowHeight - 2.0f };
}

inline Rect RowIncRect(int visibleIndex) {
	const float y0 = RowAreaTop + visibleIndex * RowPitch;
	return { RowIncLeft, y0 + 2.0f, RowIncRight, y0 + RowHeight - 2.0f };
}

struct HitTarget {
	enum Kind {
		None = 0,
		Close,
		Back,
		Pin,
		Recenter,
		TopTab,
		SubTab,
		RowBody,
		RowDec,
		RowInc,
		ScrollUp,
		ScrollDown,
		ScrollTrack,
		BezelMove,
		BezelResize,
	};
	Kind kind = None;
	int index = -1;
	float scrollRatio = 0.0f;

	bool operator==(const HitTarget &o) const {
		return kind == o.kind && index == o.index;
	}
	bool operator!=(const HitTarget &o) const { return !(*this == o); }
};

// Hit-test a logical pixel coordinate (may be inside bezel bounds).
inline HitTarget HitTest(float x, float y, int activeTopTab, int visibleRowCount,
                         const bool *rowHasStepper = nullptr) {
	HitTarget hit;
	if(!std::isfinite(x) || !std::isfinite(y)) return hit;
	if(x < BezelLeft || x > BezelRight || y < BezelTop || y > BezelBottom) return hit;

	// Outer bezel region (for moving & resizing)
	if(x < 0.0f || x > (float)Width || y < 0.0f || y > (float)Height) {
		if(x >= ResizeMinX && y >= ResizeMinY) {
			hit.kind = HitTarget::BezelResize;
		} else {
			hit.kind = HitTarget::BezelMove;
		}
		return hit;
	}

	if(CloseButtonRect.Contains(x, y))    { hit.kind = HitTarget::Close; return hit; }
	if(RecenterButtonRect.Contains(x, y)) { hit.kind = HitTarget::Recenter; return hit; }
	if(PinButtonRect.Contains(x, y))      { hit.kind = HitTarget::Pin; return hit; }
	if(BackButtonRect.Contains(x, y))     { hit.kind = HitTarget::Back; return hit; }

	if(y >= TopTabTop && y <= TopTabBottom) {
		for(int i = 0; i < TopTabCount; ++i) {
			if(TopTabRect(i).Contains(x, y)) {
				hit.kind = HitTarget::TopTab;
				hit.index = i;
				return hit;
			}
		}
	}

	if(y >= SubTabTop && y <= SubTabBottom && activeTopTab >= 0 && activeTopTab < TopTabCount) {
		const int subCount = GetTopTabs()[activeTopTab].subTabCount;
		for(int i = 0; i < subCount; ++i) {
			if(SubTabRect(i, subCount).Contains(x, y)) {
				hit.kind = HitTarget::SubTab;
				hit.index = i;
				return hit;
			}
		}
	}

	if(ScrollUpRect.Contains(x, y))   { hit.kind = HitTarget::ScrollUp; return hit; }
	if(ScrollDownRect.Contains(x, y)) { hit.kind = HitTarget::ScrollDown; return hit; }
	if(ScrollTrackRect.Contains(x, y)) {
		hit.kind = HitTarget::ScrollTrack;
		const float span = ScrollTrackRect.bottom - ScrollTrackRect.top;
		hit.scrollRatio = span > 0.0f ? std::clamp((y - ScrollTrackRect.top) / span, 0.0f, 1.0f) : 0.0f;
		return hit;
	}

	const int rows = std::clamp(visibleRowCount, 0, RowsVisible);
	for(int i = 0; i < rows; ++i) {
		if(RowRect(i).Contains(x, y)) {
			const bool stepper = rowHasStepper != nullptr && rowHasStepper[i];
			if(stepper && RowDecRect(i).Contains(x, y)) {
				hit.kind = HitTarget::RowDec;
				hit.index = i;
				return hit;
			}
			if(stepper && RowIncRect(i).Contains(x, y)) {
				hit.kind = HitTarget::RowInc;
				hit.index = i;
				return hit;
			}
			hit.kind = HitTarget::RowBody;
			hit.index = i;
			return hit;
		}
	}

	return hit;
}

// Convert panel-local metres (origin at screen center, +X right, +Y up) to logical pixels.
inline void LocalToPixel(float ox, float oy, float width, float &px, float &py) {
	const float ppu = (float)Width / width;
	px = (float)Width * 0.5f + ox * ppu;
	py = (float)Height * 0.5f - oy * ppu;
}

// Ray already expressed in the panel basis (normal towards viewer, +Z out of screen).
inline bool Intersect(float ox, float oy, float oz, float dx, float dy, float dz,
                      float width, float &px, float &py, float &tOut, bool includeBezel = true) {
	if(!std::isfinite(oz) || !std::isfinite(dz) || oz <= 0.0f || dz >= -0.0001f || width <= 0.0f)
		return false;
	const float t = -oz / dz;
	if(t < 0.0f || t > 3.5f) return false;
	LocalToPixel(ox + t * dx, oy + t * dy, width, px, py);
	if(!std::isfinite(px) || !std::isfinite(py)) return false;
	const float minX = includeBezel ? BezelLeft : 0.0f;
	const float maxX = includeBezel ? BezelRight : (float)Width;
	const float minY = includeBezel ? BezelTop : 0.0f;
	const float maxY = includeBezel ? BezelBottom : (float)Height;
	if(px < minX || px > maxX || py < minY || py > maxY) return false;
	tOut = t;
	return true;
}

// Shared Hold-X priority: returns true when PDA should win over the radio board.
inline bool PdaWinsRayPriority(bool pdaHit, float pdaDist, bool radioHit, float radioDist) {
	if(!pdaHit) return false;
	if(!radioHit) return true;
	return pdaDist <= radioDist + 0.01f;
}

// Direct fingertip touch state machine (matches RadioBoard::Touch semantics).
struct Touch {
	bool armed = false;
	void Reset() { armed = false; }

	HitTarget Update(float ox, float oy, float oz, float width,
	                 int activeTopTab, int visibleRowCount, const bool *rowHasStepper,
	                 HitTarget &hoverOut, float &pxOut, float &pyOut, bool &nearSurfaceOut) {
		hoverOut = {};
		nearSurfaceOut = false;
		if(!std::isfinite(ox) || !std::isfinite(oy) || !std::isfinite(oz) ||
		   !std::isfinite(width) || width <= 0.0f) {
			Reset();
			return {};
		}
		if(oz >= 0.03f) armed = true;
		if(oz < -0.025f) { Reset(); return {}; }
		if(oz > 0.07f) return {};

		LocalToPixel(ox, oy, width, pxOut, pyOut);
		if(pxOut < BezelLeft || pxOut > BezelRight || pyOut < BezelTop || pyOut > BezelBottom)
			return {};

		nearSurfaceOut = true;
		hoverOut = HitTest(pxOut, pyOut, activeTopTab, visibleRowCount, rowHasStepper);
		if(oz > 0.008f || !armed) return {};
		// Contact anywhere on the glass consumes this poke; sliding cannot click.
		armed = false;
		return hoverOut;
	}
};

// Player-relative floating anchor state (body-relative offset + scale).
struct AnchorConfig {
	float right = 0.0f;
	float forward = 0.56f;
	float up = -0.08f;
	float yawDeg = 0.0f;
	float pitchDeg = -8.0f;
	float width = DefaultWidth;
	bool pinned = false;

	void ClampValues() {
		right = std::clamp(right, -0.90f, 0.90f);
		forward = std::clamp(forward, 0.25f, 1.50f);
		up = std::clamp(up, -0.55f, 0.55f);
		if(yawDeg > 180.0f) yawDeg -= 360.0f;
		if(yawDeg < -180.0f) yawDeg += 360.0f;
		pitchDeg = std::clamp(pitchDeg, -65.0f, 65.0f);
		width = std::clamp(width, MinWidth, MaxWidth);
	}

	void Reset() {
		right = 0.0f;
		forward = 0.56f;
		up = -0.08f;
		yawDeg = 0.0f;
		pitchDeg = -8.0f;
		width = DefaultWidth;
		pinned = false;
	}
};

enum HolsterSlot {
	HolsterLeftChest = 0,
	HolsterCenterChest = 1,
	HolsterRightChest = 2,
	HolsterLeftWaist = 3,
	HolsterRightWaist = 4,
	HolsterOff = 5,
	HolsterCount = 6
};

inline int ClampHolsterSlot(int slot) {
	return slot < 0 ? 0 : (slot >= HolsterCount ? HolsterCount - 1 : slot);
}

inline const char *HolsterSlotName(int slot) {
	static const char *kNames[HolsterCount] = {
		"LEFT CHEST", "CENTER CHEST", "RIGHT CHEST", "LEFT WAIST", "RIGHT WAIST", "OFF"
	};
	return kNames[ClampHolsterSlot(slot)];
}

enum GrabDistance {
	GrabClose = 0,
	GrabMedium = 1,
	GrabFar = 2,
	GrabCount = 3
};

inline int ClampGrabDistance(int d) {
	return d < 0 ? 0 : (d >= GrabCount ? GrabCount - 1 : d);
}

inline float GrabDistanceMetres(int d) {
	static const float kRadii[GrabCount] = { 0.11f, 0.16f, 0.22f };
	return kRadii[ClampGrabDistance(d)];
}

inline const char *GrabDistanceName(int d) {
	static const char *kNames[GrabCount] = { "CLOSE", "MEDIUM", "FAR" };
	return kNames[ClampGrabDistance(d)];
}

} // namespace QuestPdaLayout
