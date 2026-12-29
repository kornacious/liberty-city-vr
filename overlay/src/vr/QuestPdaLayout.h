#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace QuestPdaLayout {

constexpr int Width = 800;
constexpr int Height = 480;
constexpr int RowsVisible = 9;
constexpr int AppRowsVisible = 11;

enum AppId {
	AppHome = 0,
	AppGame = 1,
	AppMap = 2,
	AppMusic = 3,
	AppCamera = 4,
	AppLogs = 5,
	AppSettings = 6,
	AppNet = 7,
	AppCount = 8
};

enum CameraAspect {
	Aspect16x9 = 0,
	Aspect16x10 = 1,
	Aspect4x3 = 2,
	Aspect1x1 = 3,
	AspectCount = 4
};

inline int ClampApp(int app) {
	return (app >= 0 && app < AppCount) ? app : AppHome;
}

inline int ClampCameraAspect(int aspect) {
	return (aspect >= 0 && aspect < AspectCount) ? aspect : Aspect16x9;
}

inline float CameraAspectRatio(int aspect) {
	switch(ClampCameraAspect(aspect)) {
	case Aspect16x9:  return 16.0f / 9.0f;
	case Aspect16x10: return 16.0f / 10.0f;
	case Aspect4x3:   return 4.0f / 3.0f;
	case Aspect1x1:   return 1.0f;
	default:          return 16.0f / 9.0f;
	}
}

inline const char *CameraAspectLabel(int aspect) {
	static const char *kLabels[AspectCount] = { "16:9", "16:10", "4:3", "1:1" };
	return kLabels[ClampCameraAspect(aspect)];
}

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
	PageControllerDiagram = 32,
	PagePerformance = 33,
	PageDiagnostics = 34,
};

inline const TopTab (&GetTopTabs())[TopTabCount] {
	static const TopTab tabs[TopTabCount] = {
		{ "GFX", 0, 6, {
			{ "MAIN",  PageGraphics },
			{ "LIGHT", PageLighting },
			{ "WATER", PageWater },
			{ "PERF",  PagePerformance },
			{ "OPT",   PageOptimizations },
			{ "LOOK",  PageModelAssets },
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
		{ "CTRL", 3, 5, {
			{ "CTRL",  PageControls },
			{ "VIEW",  PageControllerDiagram },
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
		{ "MOD", 7, 6, {
			{ "CHEATS", PageCheats },
			{ "MISSN",  PageMissions },
			{ "DEBUG",  PageDiagnostics },
			{ "VIZ",    PageVisualization },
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
		subTabOut = 5; // LOOK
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
constexpr Rect LockButtonRect     = { 488.0f, 4.0f, 544.0f, 30.0f };
constexpr Rect BackButtonRect     = { 548.0f, 4.0f, 622.0f, 30.0f };
constexpr Rect PinButtonRect      = { 626.0f, 4.0f, 682.0f, 30.0f };
constexpr Rect RecenterButtonRect = { 686.0f, 4.0f, 742.0f, 30.0f };
constexpr Rect CloseButtonRect    = { 746.0f, 4.0f, 794.0f, 30.0f };

// 5 Physical bottom-bezel hardware buttons (mapped from QuestPdaMesh.h)
constexpr Rect BezelBackRect      = { 26.0f, 494.0f, 86.0f, 534.0f };
constexpr Rect BezelPrevPageRect  = { 98.0f, 494.0f, 158.0f, 534.0f };
constexpr Rect BezelHomeRect      = { 370.0f, 494.0f, 430.0f, 534.0f };
constexpr Rect BezelNextPageRect  = { 642.0f, 494.0f, 702.0f, 534.0f };
constexpr Rect BezelLockRect      = { 714.0f, 494.0f, 774.0f, 534.0f };

// Home screen 4+3 app tiles (Row 0: GAME, MAP, MUSIC, CAMERA; Row 1: LOGS, NET, SETTINGS)
constexpr int HomeTileCount = 7;
inline Rect HomeTileRect(int index) {
	constexpr float kTileW = 184.0f;
	constexpr float kTileH = 176.0f;
	if(index < 4) {
		const float x0 = 16.0f + (float)index * 194.0f;
		return { x0, 48.0f, x0 + kTileW, 48.0f + kTileH };
	}
	const int col = index - 4;
	const float x0 = 113.0f + (float)col * 194.0f;
	return { x0, 240.0f, x0 + kTileW, 240.0f + kTileH };
}

// App tab strip (Game: 3 tabs, Music: 2 tabs, Logs: 3 tabs, Net: 6 tabs [PLAY, JOIN, RULES, CREW, VOICE, ARCADE])
constexpr int GameTabCount = 3;
constexpr int LogsTabCount = 3;
constexpr int NetTabCount = 6;
constexpr float AppTabTop = 40.0f;
constexpr float AppTabBottom = 70.0f;
constexpr float AppTabLeft = 10.0f;
constexpr float AppTabRight = 790.0f;
inline Rect AppTabRect(int index, int count) {
	if(count <= 0) return { 0, 0, 0, 0 };
	const float w = (AppTabRight - AppTabLeft) / (float)count;
	const float x0 = AppTabLeft + index * w;
	return { x0 + 2.0f, AppTabTop, x0 + w - 2.0f, AppTabBottom };
}

// App list rows & scrollbar (Game, Logs)
constexpr float AppRowTop = 76.0f;
constexpr float AppRowHeight = 30.0f;
constexpr float AppRowPitch = 32.0f;
inline Rect AppRowRect(int visibleIndex) {
	const float y0 = AppRowTop + visibleIndex * AppRowPitch;
	return { 10.0f, y0, 760.0f, y0 + AppRowHeight };
}
constexpr Rect AppScrollUpRect    = { 766.0f, 76.0f, 792.0f, 104.0f };
constexpr Rect AppScrollTrackRect = { 766.0f, 106.0f, 792.0f, 398.0f };
constexpr Rect AppScrollDownRect  = { 766.0f, 400.0f, 792.0f, 428.0f };

// Confirmation Modal Dialog
constexpr Rect ModalBoxRect    = { 170.0f, 148.0f, 630.0f, 332.0f };
constexpr Rect ModalOkRect     = { 210.0f, 274.0f, 380.0f, 314.0f };
constexpr Rect ModalCancelRect = { 420.0f, 274.0f, 590.0f, 314.0f };

// Map screen
constexpr float MapMinZoom = 1.0f;
constexpr float MapMaxZoom = 14.0f;

inline float MapZoomFromNormalized(float normalized) {
	const float t = normalized < 0.0f ? 0.0f : (normalized > 1.0f ? 1.0f : normalized);
	return MapMinZoom * std::pow(MapMaxZoom / MapMinZoom, t);
}

inline float MapZoomToNormalized(float zoom) {
	if(zoom <= MapMinZoom) return 0.0f;
	if(zoom >= MapMaxZoom) return 1.0f;
	const float t = std::log(zoom / MapMinZoom) / std::log(MapMaxZoom / MapMinZoom);
	return t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
}

constexpr Rect MapViewportRect   = { 10.0f, 40.0f, 790.0f, 390.0f };
constexpr Rect MapAutoRotateRect = { 646.0f, 46.0f, 688.0f, 84.0f };
constexpr Rect MapCenterOnceRect = { 694.0f, 46.0f, 736.0f, 84.0f };
constexpr Rect MapMarkRect       = { 742.0f, 46.0f, 784.0f, 84.0f };
constexpr Rect MapZoomOutRect    = { 14.0f, 396.0f, 74.0f, 428.0f };
constexpr Rect MapZoomSliderRect = { 82.0f, 396.0f, 540.0f, 428.0f };
constexpr Rect MapZoomInRect     = { 548.0f, 396.0f, 608.0f, 428.0f };
constexpr Rect MapTrackRect      = { 618.0f, 396.0f, 786.0f, 428.0f };

// Music screen - Radio tab
constexpr Rect RadioPlayStopRect  = { 14.0f, 392.0f, 174.0f, 428.0f };
constexpr Rect RadioVolDecRect    = { 184.0f, 392.0f, 240.0f, 428.0f };
constexpr Rect RadioVolSliderRect = { 248.0f, 392.0f, 722.0f, 428.0f };
constexpr Rect RadioVolIncRect    = { 730.0f, 392.0f, 786.0f, 428.0f };

// Music screen - MP3 tab (left track list + right controls/visualizer)
constexpr int Mp3RowsVisible = 11;
inline Rect Mp3RowRect(int visibleIndex) {
	const float y0 = AppRowTop + visibleIndex * AppRowPitch;
	return { 10.0f, y0, 388.0f, y0 + AppRowHeight };
}
constexpr Rect Mp3ScrollUpRect    = { 392.0f, 76.0f, 416.0f, 104.0f };
constexpr Rect Mp3ScrollTrackRect = { 392.0f, 106.0f, 416.0f, 398.0f };
constexpr Rect Mp3ScrollDownRect  = { 392.0f, 400.0f, 416.0f, 428.0f };
constexpr Rect Mp3VisRect         = { 430.0f, 124.0f, 784.0f, 284.0f };
constexpr Rect Mp3PrevRect        = { 430.0f, 292.0f, 496.0f, 330.0f };
constexpr Rect Mp3PlayPauseRect   = { 502.0f, 292.0f, 578.0f, 330.0f };
constexpr Rect Mp3NextRect        = { 584.0f, 292.0f, 650.0f, 330.0f };
constexpr Rect Mp3ShuffleRect     = { 656.0f, 292.0f, 722.0f, 330.0f };
constexpr Rect Mp3StopRect        = { 728.0f, 292.0f, 784.0f, 330.0f };
constexpr Rect Mp3VolDecRect      = { 430.0f, 386.0f, 482.0f, 424.0f };
constexpr Rect Mp3VolSliderRect   = { 490.0f, 386.0f, 724.0f, 424.0f };
constexpr Rect Mp3VolIncRect      = { 732.0f, 386.0f, 784.0f, 424.0f };

// Camera screen
constexpr Rect CamViewportRect      = {  4.0f,  38.0f, 796.0f, 444.0f };
constexpr Rect CamGalleryToggleRect = { 18.0f,  46.0f, 168.0f,  72.0f };
constexpr Rect CamGalleryPrevRect   = { 18.0f, 404.0f, 130.0f, 434.0f };
constexpr Rect CamGalleryNextRect   = { 138.0f, 404.0f, 250.0f, 434.0f };
constexpr Rect CamGalleryDeleteRect = { 660.0f, 404.0f, 782.0f, 434.0f };
constexpr Rect CamAspectRect        = { 14.0f, 402.0f,  86.0f, 438.0f };
constexpr Rect CamFlipRect       = { 92.0f, 402.0f, 198.0f, 438.0f };
constexpr Rect CamZoomOutRect    = { 204.0f, 402.0f, 248.0f, 438.0f };
constexpr Rect CamZoomSliderRect = { 254.0f, 402.0f, 540.0f, 438.0f };
constexpr Rect CamZoomInRect     = { 546.0f, 402.0f, 590.0f, 438.0f };
constexpr Rect CamCaptureRect    = { 600.0f, 402.0f, 786.0f, 438.0f };

inline Rect CameraSubRect(int aspect) {
	const float availW = CamViewportRect.right - CamViewportRect.left;
	const float availH = CamViewportRect.bottom - CamViewportRect.top;
	const float ratio = CameraAspectRatio(aspect);
	float w = availW;
	float h = w / ratio;
	if(h > availH) {
		h = availH;
		w = h * ratio;
	}
	const float cx = (CamViewportRect.left + CamViewportRect.right) * 0.5f;
	const float cy = (CamViewportRect.top + CamViewportRect.bottom) * 0.5f;
	return { cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f };
}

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

// Controller Diagram interactive footer bar (inside CTRL -> VIEW)
constexpr Rect DiagramPrevCtrlRect     = {  12.0f, 402.0f, 112.0f, 430.0f };
constexpr Rect DiagramNextCtrlRect     = { 118.0f, 402.0f, 218.0f, 430.0f };
constexpr Rect DiagramCycleProfileRect = { 230.0f, 402.0f, 540.0f, 430.0f };
constexpr Rect DiagramToggleModeRect   = { 552.0f, 402.0f, 788.0f, 430.0f };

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
		Lock,
		BezelBack,
		BezelPrevPage,
		BezelHome,
		BezelNextPage,
		BezelLock,
		HomeTile,
		AppTab,
		DialogOk,
		DialogCancel,
		MapViewport,
		MapZoomOut,
		MapZoomSlider,
		MapZoomIn,
		MapTrack,
		MapAutoRotate,
		MapCenterOnce,
		MapMark,
		MusicRadioStation,
		MusicTrack,
		MusicPlayPause,
		MusicStop,
		MusicPrev,
		MusicNext,
		MusicShuffle,
		MusicVolDec,
		MusicVolSlider,
		MusicVolInc,
		CamCapture,
		CamZoomOut,
		CamZoomSlider,
		CamZoomIn,
		CamAspect,
		CamFlip,
		CamGalleryToggle,
		CamGalleryPrev,
		CamGalleryNext,
		CamGalleryDelete,
		TopTab,
		SubTab,
		RowBody,
		RowDec,
		RowInc,
		ScrollUp,
		ScrollDown,
		ScrollTrack,
		DiagramPrevCtrl,
		DiagramNextCtrl,
		DiagramCycleProfile,
		DiagramToggleMode,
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

struct HitContext {
	int activeApp = AppSettings;
	int activeTopTab = 0;
	int visibleRowCount = 0;
	const bool *rowHasStepper = nullptr;
	int subTab = 0; // For Game/Music/Logs active sub-tab
	bool camGalleryMode = false;
	bool modalOpen = false;
	bool controllerDiagram = false;
};

inline float RatioX(float x, const Rect &r) {
	const float span = r.right - r.left;
	return span > 0.0f ? std::clamp((x - r.left) / span, 0.0f, 1.0f) : 0.0f;
}

inline float RatioY(float y, const Rect &r) {
	const float span = r.bottom - r.top;
	return span > 0.0f ? std::clamp((y - r.top) / span, 0.0f, 1.0f) : 0.0f;
}

inline HitTarget HitTest(float x, float y, const HitContext &ctx) {
	HitTarget hit;
	if(!std::isfinite(x) || !std::isfinite(y)) return hit;
	if(x < BezelLeft || x > BezelRight || y < BezelTop || y > BezelBottom) return hit;

	// Outer bezel region (5 hardware buttons take priority over BezelMove/BezelResize)
	if(x < 0.0f || x > (float)Width || y < 0.0f || y > (float)Height) {
		if(BezelBackRect.Contains(x, y))     { hit.kind = HitTarget::BezelBack; return hit; }
		if(BezelPrevPageRect.Contains(x, y)) { hit.kind = HitTarget::BezelPrevPage; return hit; }
		if(BezelHomeRect.Contains(x, y))     { hit.kind = HitTarget::BezelHome; return hit; }
		if(BezelNextPageRect.Contains(x, y)) { hit.kind = HitTarget::BezelNextPage; return hit; }
		if(BezelLockRect.Contains(x, y))     { hit.kind = HitTarget::BezelLock; return hit; }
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
	if(LockButtonRect.Contains(x, y))     { hit.kind = HitTarget::Lock; return hit; }

	if(ctx.modalOpen) {
		if(ModalOkRect.Contains(x, y))     { hit.kind = HitTarget::DialogOk; return hit; }
		if(ModalCancelRect.Contains(x, y)) { hit.kind = HitTarget::DialogCancel; return hit; }
		return hit;
	}

	switch(ctx.activeApp) {
	case AppHome:
		for(int i = 0; i < HomeTileCount; ++i) {
			if(HomeTileRect(i).Contains(x, y)) {
				hit.kind = HitTarget::HomeTile;
				hit.index = i;
				return hit;
			}
		}
		return hit;

	case AppGame:
	case AppLogs:
	case AppNet: {
		const int tabCount = (ctx.activeApp == AppGame)
			? GameTabCount
			: (ctx.activeApp == AppNet ? NetTabCount : LogsTabCount);
		for(int i = 0; i < tabCount; ++i) {
			if(AppTabRect(i, tabCount).Contains(x, y)) {
				hit.kind = HitTarget::AppTab;
				hit.index = i;
				return hit;
			}
		}
		if(AppScrollUpRect.Contains(x, y))   { hit.kind = HitTarget::ScrollUp; return hit; }
		if(AppScrollDownRect.Contains(x, y)) { hit.kind = HitTarget::ScrollDown; return hit; }
		if(AppScrollTrackRect.Contains(x, y)) {
			hit.kind = HitTarget::ScrollTrack;
			hit.scrollRatio = RatioY(y, AppScrollTrackRect);
			return hit;
		}
		const int rows = std::clamp(ctx.visibleRowCount, 0, AppRowsVisible);
		for(int i = 0; i < rows; ++i) {
			if(AppRowRect(i).Contains(x, y)) {
				hit.kind = HitTarget::RowBody;
				hit.index = i;
				return hit;
			}
		}
		return hit;
	}

	case AppMap:
		if(MapZoomOutRect.Contains(x, y))    { hit.kind = HitTarget::MapZoomOut; return hit; }
		if(MapZoomInRect.Contains(x, y))     { hit.kind = HitTarget::MapZoomIn; return hit; }
		if(MapTrackRect.Contains(x, y))      { hit.kind = HitTarget::MapTrack; return hit; }
		if(MapZoomSliderRect.Contains(x, y)) {
			hit.kind = HitTarget::MapZoomSlider;
			hit.scrollRatio = RatioX(x, MapZoomSliderRect);
			return hit;
		}
		if(MapAutoRotateRect.Contains(x, y)) { hit.kind = HitTarget::MapAutoRotate; return hit; }
		if(MapCenterOnceRect.Contains(x, y)) { hit.kind = HitTarget::MapCenterOnce; return hit; }
		if(MapMarkRect.Contains(x, y))       { hit.kind = HitTarget::MapMark; return hit; }
		if(MapViewportRect.Contains(x, y))   { hit.kind = HitTarget::MapViewport; return hit; }
		return hit;

	case AppMusic:
		for(int i = 0; i < 2; ++i) {
			if(AppTabRect(i, 2).Contains(x, y)) {
				hit.kind = HitTarget::AppTab;
				hit.index = i;
				return hit;
			}
		}
		if(ctx.subTab == 0) {
			// Radio tab
			if(RadioPlayStopRect.Contains(x, y)) { hit.kind = HitTarget::MusicPlayPause; return hit; }
			if(RadioVolDecRect.Contains(x, y))   { hit.kind = HitTarget::MusicVolDec; return hit; }
			if(RadioVolIncRect.Contains(x, y))   { hit.kind = HitTarget::MusicVolInc; return hit; }
			if(RadioVolSliderRect.Contains(x, y)) {
				hit.kind = HitTarget::MusicVolSlider;
				hit.scrollRatio = RatioX(x, RadioVolSliderRect);
				return hit;
			}
			const int rows = std::clamp(ctx.visibleRowCount, 0, 9);
			for(int i = 0; i < rows; ++i) {
				if(AppRowRect(i).Contains(x, y)) {
					hit.kind = HitTarget::MusicRadioStation;
					hit.index = i;
					return hit;
				}
			}
		} else {
			// MP3 tab
			if(Mp3ScrollUpRect.Contains(x, y))   { hit.kind = HitTarget::ScrollUp; return hit; }
			if(Mp3ScrollDownRect.Contains(x, y)) { hit.kind = HitTarget::ScrollDown; return hit; }
			if(Mp3ScrollTrackRect.Contains(x, y)) {
				hit.kind = HitTarget::ScrollTrack;
				hit.scrollRatio = RatioY(y, Mp3ScrollTrackRect);
				return hit;
			}
			if(Mp3PrevRect.Contains(x, y))      { hit.kind = HitTarget::MusicPrev; return hit; }
			if(Mp3PlayPauseRect.Contains(x, y)) { hit.kind = HitTarget::MusicPlayPause; return hit; }
			if(Mp3NextRect.Contains(x, y))      { hit.kind = HitTarget::MusicNext; return hit; }
			if(Mp3ShuffleRect.Contains(x, y))   { hit.kind = HitTarget::MusicShuffle; return hit; }
			if(Mp3StopRect.Contains(x, y))      { hit.kind = HitTarget::MusicStop; return hit; }
			if(Mp3VolDecRect.Contains(x, y))    { hit.kind = HitTarget::MusicVolDec; return hit; }
			if(Mp3VolIncRect.Contains(x, y))    { hit.kind = HitTarget::MusicVolInc; return hit; }
			if(Mp3VolSliderRect.Contains(x, y)) {
				hit.kind = HitTarget::MusicVolSlider;
				hit.scrollRatio = RatioX(x, Mp3VolSliderRect);
				return hit;
			}
			const int rows = std::clamp(ctx.visibleRowCount, 0, Mp3RowsVisible);
			for(int i = 0; i < rows; ++i) {
				if(Mp3RowRect(i).Contains(x, y)) {
					hit.kind = HitTarget::MusicTrack;
					hit.index = i;
					return hit;
				}
			}
		}
		return hit;

	case AppCamera:
		if(CamGalleryToggleRect.Contains(x, y)) { hit.kind = HitTarget::CamGalleryToggle; return hit; }
		if(ctx.camGalleryMode) {
			if(CamGalleryPrevRect.Contains(x, y))   { hit.kind = HitTarget::CamGalleryPrev; return hit; }
			if(CamGalleryNextRect.Contains(x, y))   { hit.kind = HitTarget::CamGalleryNext; return hit; }
			if(CamGalleryDeleteRect.Contains(x, y)) { hit.kind = HitTarget::CamGalleryDelete; return hit; }
			return hit;
		}
		if(CamAspectRect.Contains(x, y))  { hit.kind = HitTarget::CamAspect; return hit; }
		if(CamFlipRect.Contains(x, y))    { hit.kind = HitTarget::CamFlip; return hit; }
		if(CamZoomOutRect.Contains(x, y)) { hit.kind = HitTarget::CamZoomOut; return hit; }
		if(CamZoomInRect.Contains(x, y))  { hit.kind = HitTarget::CamZoomIn; return hit; }
		if(CamCaptureRect.Contains(x, y)) { hit.kind = HitTarget::CamCapture; return hit; }
		if(CamZoomSliderRect.Contains(x, y)) {
			hit.kind = HitTarget::CamZoomSlider;
			hit.scrollRatio = RatioX(x, CamZoomSliderRect);
			return hit;
		}
		return hit;

	case AppSettings:
	default:
		break;
	}

	if(y >= TopTabTop && y <= TopTabBottom) {
		for(int i = 0; i < TopTabCount; ++i) {
			if(TopTabRect(i).Contains(x, y)) {
				hit.kind = HitTarget::TopTab;
				hit.index = i;
				return hit;
			}
		}
	}

	if(y >= SubTabTop && y <= SubTabBottom && ctx.activeTopTab >= 0 && ctx.activeTopTab < TopTabCount) {
		const int subCount = GetTopTabs()[ctx.activeTopTab].subTabCount;
		for(int i = 0; i < subCount; ++i) {
			if(SubTabRect(i, subCount).Contains(x, y)) {
				hit.kind = HitTarget::SubTab;
				hit.index = i;
				return hit;
			}
		}
	}

	if(ctx.controllerDiagram) {
		if(DiagramPrevCtrlRect.Contains(x, y))     { hit.kind = HitTarget::DiagramPrevCtrl; return hit; }
		if(DiagramNextCtrlRect.Contains(x, y))     { hit.kind = HitTarget::DiagramNextCtrl; return hit; }
		if(DiagramCycleProfileRect.Contains(x, y)) { hit.kind = HitTarget::DiagramCycleProfile; return hit; }
		if(DiagramToggleModeRect.Contains(x, y))   { hit.kind = HitTarget::DiagramToggleMode; return hit; }
		return hit;
	}

	if(ScrollUpRect.Contains(x, y))   { hit.kind = HitTarget::ScrollUp; return hit; }
	if(ScrollDownRect.Contains(x, y)) { hit.kind = HitTarget::ScrollDown; return hit; }
	if(ScrollTrackRect.Contains(x, y)) {
		hit.kind = HitTarget::ScrollTrack;
		hit.scrollRatio = RatioY(y, ScrollTrackRect);
		return hit;
	}

	const int rows = std::clamp(ctx.visibleRowCount, 0, RowsVisible);
	for(int i = 0; i < rows; ++i) {
		if(RowRect(i).Contains(x, y)) {
			const bool stepper = ctx.rowHasStepper != nullptr && ctx.rowHasStepper[i];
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

// Backwards-compatible settings HitTest helper.
inline HitTarget HitTest(float x, float y, int activeTopTab, int visibleRowCount,
                         const bool *rowHasStepper = nullptr) {
	HitContext ctx;
	ctx.activeApp = AppSettings;
	ctx.activeTopTab = activeTopTab;
	ctx.visibleRowCount = visibleRowCount;
	ctx.rowHasStepper = rowHasStepper;
	return HitTest(x, y, ctx);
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

// Direct fingertip touch state machine + continuous glass drag + physical collision math.
struct Touch {
	bool armed = false;
	bool touching = false;
	float lastPx = 0.0f;
	float lastPy = 0.0f;
	float dragDx = 0.0f;
	float dragDy = 0.0f;
	HitTarget activeDragTarget;

	void Reset() {
		armed = false;
		touching = false;
		lastPx = 0.0f;
		lastPy = 0.0f;
		dragDx = 0.0f;
		dragDy = 0.0f;
		activeDragTarget = {};
	}

	HitTarget Update(float ox, float oy, float oz, float width, const HitContext &ctx,
	                 HitTarget &hoverOut, float &pxOut, float &pyOut, bool &nearSurfaceOut) {
		hoverOut = {};
		nearSurfaceOut = false;
		dragDx = 0.0f;
		dragDy = 0.0f;

		if(!std::isfinite(ox) || !std::isfinite(oy) || !std::isfinite(oz) ||
		   !std::isfinite(width) || width <= 0.0f) {
			Reset();
			return {};
		}
		if(oz >= 0.03f) armed = true;
		if(oz < -0.045f) { Reset(); return {}; }
		if(oz > 0.07f) {
			touching = false;
			activeDragTarget = {};
			return {};
		}

		LocalToPixel(ox, oy, width, pxOut, pyOut);
		if(pxOut < BezelLeft || pxOut > BezelRight || pyOut < BezelTop || pyOut > BezelBottom) {
			touching = false;
			activeDragTarget = {};
			return {};
		}

		nearSurfaceOut = true;
		hoverOut = HitTest(pxOut, pyOut, ctx);

		if(touching) {
			if(oz <= 0.016f) {
				dragDx = pxOut - lastPx;
				dragDy = pyOut - lastPy;
				lastPx = pxOut;
				lastPy = pyOut;
			} else {
				touching = false;
				activeDragTarget = {};
			}
			return {};
		}

		if(oz > 0.008f || !armed) return {};
		// Contact anywhere on the glass consumes this poke; sliding cannot click buttons.
		armed = false;
		touching = true;
		lastPx = pxOut;
		lastPy = pyOut;
		activeDragTarget = hoverOut;
		return hoverOut;
	}

	HitTarget Update(float ox, float oy, float oz, float width,
	                 int activeTopTab, int visibleRowCount, const bool *rowHasStepper,
	                 HitTarget &hoverOut, float &pxOut, float &pyOut, bool &nearSurfaceOut) {
		HitContext ctx;
		ctx.activeApp = AppSettings;
		ctx.activeTopTab = activeTopTab;
		ctx.visibleRowCount = visibleRowCount;
		ctx.rowHasStepper = rowHasStepper;
		return Update(ox, oy, oz, width, ctx, hoverOut, pxOut, pyOut, nearSurfaceOut);
	}
};

// Returns distance (>= 0) to push the pointing hand out along +plane.normal so the
// fingertip cannot penetrate past contactZ when approaching the front glass.
inline float ComputeFingerCollisionPush(float ox, float oy, float oz, float width,
                                        bool approachedFromFront, float contactZ = 0.005f) {
	if(!approachedFromFront || !std::isfinite(ox) || !std::isfinite(oy) ||
	   !std::isfinite(oz) || !std::isfinite(width) || width <= 0.0f)
		return 0.0f;
	float px = 0.0f, py = 0.0f;
	LocalToPixel(ox, oy, width, px, py);
	if(px < BezelLeft || px > BezelRight || py < BezelTop || py > BezelBottom)
		return 0.0f;
	if(oz >= contactZ || oz <= -0.35f)
		return 0.0f;
	return std::clamp(contactZ - oz, 0.0f, 0.35f);
}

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

// Transliterates ISO-8859-1 (Latin-1) accented characters (U+00C0..U+00FF)
// to clean ASCII for the PDA's 5x7 bitmap font.
inline const char *FoldLatin1ToAscii(uint16_t ch) {
	if(ch < 0xC0u || ch > 0xFFu)
		return nullptr;
	static const char *const kTable[64] = {
		"A",  "A",  "A",  "A",  "A",  "A",  "AE", "C",  // C0..C7: ÀÁÂÃÄÅÆÇ
		"E",  "E",  "E",  "E",  "I",  "I",  "I",  "I",  // C8..CF: ÈÉÊËÌÍÎÏ
		"D",  "N",  "O",  "O",  "O",  "O",  "O",  "x",  // D0..D7: ÐÑÒÓÔÕÖ×
		"O",  "U",  "U",  "U",  "U",  "Y",  "TH", "ss", // D8..DF: ØÙÚÛÜÝÞß
		"a",  "a",  "a",  "a",  "a",  "a",  "ae", "c",  // E0..E7: àáâãäåæç
		"e",  "e",  "e",  "e",  "i",  "i",  "i",  "i",  // E8..EF: èéêëìíîï
		"d",  "n",  "o",  "o",  "o",  "o",  "o",  "/",  // F0..F7: ðñòóôõö÷
		"o",  "u",  "u",  "u",  "u",  "y",  "th", "y",  // F8..FF: øùúûüýþÿ
	};
	return kTable[ch - 0xC0u];
}

} // namespace QuestPdaLayout
