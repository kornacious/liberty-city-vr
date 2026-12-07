#pragma once

#include "common.h"
#include "QuestNativeSettings.h"

enum {
	VR_DEBUG_WIDTH = 512,
	VR_DEBUG_HEIGHT = 482,
	VR_DETAILS_HEIGHT = 768,
	VR_FPS_HEIGHT = 128,
	VR_MINIMAL_HEIGHT = 64,
	VR_MENU_WIDTH = 1024,
	VR_MENU_HEIGHT = 768,
	VR_CHEAT_ITEMS_PER_PAGE = 14,
	VR_SPAWN_VEHICLES_PER_PAGE = VR_CHEAT_ITEMS_PER_PAGE-1,
};

extern uint8 gDebugPixels[VR_DEBUG_WIDTH*VR_DETAILS_HEIGHT*4];
extern uint8 gVrMenuPixels[VR_MENU_WIDTH*VR_MENU_HEIGHT*4];
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
extern QuestNativeSettings::Page *gNativeSettingsPage;
#endif

const uint8 *FindDebugGlyph(char character);
void PutDebugPixel(int x, int y, uint8 red, uint8 green, uint8 blue, uint8 alpha);
void DrawDebugText(const char *value, int centreX, int y, int scale,
                   uint8 red, uint8 green, uint8 blue);
void PutVrMenuPixel(int x, int y, uint8 red, uint8 green, uint8 blue, uint8 alpha);
void FillVrMenuRect(int left, int top, int right, int bottom,
                    uint8 red, uint8 green, uint8 blue, uint8 alpha);
void DrawVrMenuText(const char *value, int centreX, int y, int scale,
                    uint8 red, uint8 green, uint8 blue);
void BeginFullVrMenuPage(const char *heading, const char *subtitle = nil);
void DrawFullVrMenuRow(const char *text, int y, int scale, bool selected,
                       bool available = true, bool warning = false,
                       bool positive = false, bool highlight = false);
