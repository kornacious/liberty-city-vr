#pragma once
#ifndef LIBERTYVR_VR_CONTROLLER_DIAGRAM_H
#define LIBERTYVR_VR_CONTROLLER_DIAGRAM_H

#include "VrControllerProfiles.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace VrControllerDiagram {

enum LegendMode
{
	LEGEND_ON_FOOT = 0,
	LEGEND_VEHICLE = 1,
	LEGEND_COUNT   = 2
};

struct Color
{
	uint8_t r, g, b, a;
};

struct DiagramPalette
{
	Color bg;
	Color panelBg;
	Color border;
	Color headerBg;
	Color headerText;
	Color bodyFill;
	Color bodyOutline;
	Color bodyShade;
	Color buttonFill;
	Color buttonOutline;
	Color accent;
	Color accentText;
	Color calloutLine;
	Color calloutDot;
	Color labelText;
	Color labelMuted;
	bool monochrome;
};

struct RenderRequest
{
	VrControllerProfiles::ControllerType controller = VrControllerProfiles::CONTROLLER_QUEST_TOUCH;
	VrControllerProfiles::InputProfile profile;
	LegendMode legendMode = LEGEND_ON_FOOT;
	bool isDetectedController = false;
	bool showHeader = true;
};

inline LegendMode ClampLegendMode(int mode)
{
	return mode == LEGEND_VEHICLE ? LEGEND_VEHICLE : LEGEND_ON_FOOT;
}

inline DiagramPalette MakeNativeMenuPalette()
{
	return {
		{  18,  20,  24, 242 }, // bg
		{  28,  30,  36, 255 }, // panelBg
		{ 140, 112,  52, 255 }, // border
		{  38,  34,  24, 255 }, // headerBg
		{ 255, 217, 106, 255 }, // headerText
		{  52,  56,  64, 255 }, // bodyFill
		{ 210, 190, 145, 255 }, // bodyOutline
		{  36,  39,  46, 255 }, // bodyShade
		{  74,  78,  88, 255 }, // buttonFill
		{ 235, 170,  50, 255 }, // buttonOutline
		{ 235, 170,  50, 255 }, // accent
		{  20,  18,  14, 255 }, // accentText
		{ 165, 145, 102, 255 }, // calloutLine
		{ 255, 217, 106, 255 }, // calloutDot
		{ 246, 232, 198, 255 }, // labelText
		{ 138, 130, 114, 255 }, // labelMuted
		false
	};
}

inline DiagramPalette MakeVrOverlayPalette()
{
	return {
		{  16,  18,  26, 240 }, // bg
		{  26,  28,  38, 255 }, // panelBg
		{ 168, 132,  58, 255 }, // border
		{  42,  38,  52, 255 }, // headerBg
		{ 255, 215, 110, 255 }, // headerText
		{  56,  60,  72, 255 }, // bodyFill
		{ 216, 196, 152, 255 }, // bodyOutline
		{  38,  41,  50, 255 }, // bodyShade
		{  82,  86, 100, 255 }, // buttonFill
		{ 240, 178,  48, 255 }, // buttonOutline
		{ 240, 178,  48, 255 }, // accent
		{  18,  16,  20, 255 }, // accentText
		{ 176, 156, 116, 255 }, // calloutLine
		{ 255, 220, 120, 255 }, // calloutDot
		{ 248, 236, 208, 255 }, // labelText
		{ 140, 136, 128, 255 }, // labelMuted
		false
	};
}

inline DiagramPalette MakePdaPalette(
	uint8_t bgR, uint8_t bgG, uint8_t bgB,
	uint8_t bgAltR, uint8_t bgAltG, uint8_t bgAltB,
	uint8_t panelR, uint8_t panelG, uint8_t panelB,
	uint8_t inkR, uint8_t inkG, uint8_t inkB,
	uint8_t inkMutedR, uint8_t inkMutedG, uint8_t inkMutedB,
	uint8_t borderR, uint8_t borderG, uint8_t borderB,
	uint8_t accentR, uint8_t accentG, uint8_t accentB,
	uint8_t accentInkR, uint8_t accentInkG, uint8_t accentInkB,
	uint8_t titleBgR, uint8_t titleBgG, uint8_t titleBgB,
	uint8_t titleInkR, uint8_t titleInkG, uint8_t titleInkB,
	bool monochrome)
{
	return {
		{ bgR, bgG, bgB, 255 },
		{ bgAltR, bgAltG, bgAltB, 255 },
		{ borderR, borderG, borderB, 255 },
		{ titleBgR, titleBgG, titleBgB, 255 },
		{ titleInkR, titleInkG, titleInkB, 255 },
		{ panelR, panelG, panelB, 255 },
		{ borderR, borderG, borderB, 255 },
		{ bgAltR, bgAltG, bgAltB, 255 },
		{ bgR, bgG, bgB, 255 },
		{ inkR, inkG, inkB, 255 },
		{ accentR, accentG, accentB, 255 },
		{ accentInkR, accentInkG, accentInkB, 255 },
		{ inkMutedR, inkMutedG, inkMutedB, 255 },
		{ accentR, accentG, accentB, 255 },
		{ inkR, inkG, inkB, 255 },
		{ inkMutedR, inkMutedG, inkMutedB, 255 },
		monochrome
	};
}

inline uint64_t HashRequest(const RenderRequest &req)
{
	uint64_t h = 14695981039346656037ull;
	auto mix = [&](uint64_t v) {
		h ^= v;
		h *= 1099511628211ull;
	};
	auto mixStr = [&](const std::string &s) {
		mix(static_cast<uint64_t>(s.size()));
		for(unsigned char ch : s) mix(ch);
	};
	mix(static_cast<uint64_t>(req.controller));
	mix(static_cast<uint64_t>(req.legendMode));
	mix(req.isDetectedController ? 1ull : 0ull);
	mix(req.showHeader ? 1ull : 0ull);
	mixStr(req.profile.id);
	mixStr(req.profile.name);
	mix(req.profile.isDefault ? 1ull : 0ull);
	for(int i = 0; i < VrControllerProfiles::INPUT_SOURCE_COUNT; ++i)
		mix(static_cast<uint64_t>(req.profile.bindings[i] + 100));
	mix(req.profile.stickLookBehind ? 1ull : 0ull);
	mix(req.profile.stickCrouch ? 1ull : 0ull);
	mix(req.profile.gripForceGate ? 1ull : 0ull);
	mix(static_cast<uint64_t>(req.profile.gripThresholdPercent));
	return h;
}

namespace detail {

inline const uint8_t *Glyph5x7(char raw)
{
	const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(raw)));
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
		{'?',{0x0E,0x11,0x02,0x04,0x04,0x00,0x04}},
		{'_',{0x00,0x00,0x00,0x00,0x00,0x00,0x1F}},
		{'|',{0x04,0x04,0x04,0x04,0x04,0x04,0x04}},
		{'*',{0x00,0x15,0x0E,0x1F,0x0E,0x15,0x00}},
	};
	if(c == ' ') return kSpace;
	for(const auto &e : kTable){
		if(e.ch == c) return e.rows;
	}
	return kQuest;
}

struct Canvas
{
	uint8_t *rgba = nullptr;
	int bufW = 0;
	int bufH = 0;
	int clipX0 = 0;
	int clipY0 = 0;
	int clipX1 = 0;
	int clipY1 = 0;

	void BlendPixel(int x, int y, Color c, float cov = 1.0f) const
	{
		if(!rgba || x < clipX0 || x >= clipX1 || y < clipY0 || y >= clipY1)
			return;
		const int alpha = static_cast<int>(static_cast<float>(c.a) * std::clamp(cov, 0.0f, 1.0f) + 0.5f);
		if(alpha <= 0) return;
		uint8_t *px = rgba + (static_cast<size_t>(y) * static_cast<size_t>(bufW) + static_cast<size_t>(x)) * 4u;
		if(alpha >= 255){
			px[0] = c.r; px[1] = c.g; px[2] = c.b; px[3] = 255;
			return;
		}
		if(px[3] == 0){
			px[0] = c.r; px[1] = c.g; px[2] = c.b; px[3] = static_cast<uint8_t>(alpha);
			return;
		}
		const int inv = 255 - alpha;
		px[0] = static_cast<uint8_t>((px[0] * inv + c.r * alpha) / 255);
		px[1] = static_cast<uint8_t>((px[1] * inv + c.g * alpha) / 255);
		px[2] = static_cast<uint8_t>((px[2] * inv + c.b * alpha) / 255);
		px[3] = static_cast<uint8_t>((std::max)(static_cast<int>(px[3]), alpha));
	}

	void FillRect(int x0, int y0, int x1, int y1, Color c) const
	{
		x0 = (std::max)(clipX0, x0);
		y0 = (std::max)(clipY0, y0);
		x1 = (std::min)(clipX1, x1);
		y1 = (std::min)(clipY1, y1);
		for(int y = y0; y < y1; ++y){
			for(int x = x0; x < x1; ++x)
				BlendPixel(x, y, c, 1.0f);
		}
	}

	void FrameRect(int x0, int y0, int x1, int y1, Color c, int t = 1) const
	{
		FillRect(x0, y0, x1, y0 + t, c);
		FillRect(x0, y1 - t, x1, y1, c);
		FillRect(x0, y0, x0 + t, y1, c);
		FillRect(x1 - t, y0, x1, y1, c);
	}

	void FillCircle(float cx, float cy, float r, Color c) const
	{
		if(r <= 0.0f) return;
		const int x0 = (std::max)(clipX0, static_cast<int>(std::floor(cx - r - 1.5f)));
		const int x1 = (std::min)(clipX1, static_cast<int>(std::ceil(cx + r + 1.5f)));
		const int y0 = (std::max)(clipY0, static_cast<int>(std::floor(cy - r - 1.5f)));
		const int y1 = (std::min)(clipY1, static_cast<int>(std::ceil(cy + r + 1.5f)));
		for(int y = y0; y < y1; ++y){
			for(int x = x0; x < x1; ++x){
				const float d = std::hypotf((x + 0.5f) - cx, (y + 0.5f) - cy) - r;
				if(d < 0.75f){
					const float cov = std::clamp(0.75f - d, 0.0f, 1.0f);
					BlendPixel(x, y, c, cov);
				}
			}
		}
	}

	void StrokeCircle(float cx, float cy, float r, float thickness, Color c) const
	{
		if(r <= 0.0f || thickness <= 0.0f) return;
		const float half = thickness * 0.5f;
		const int x0 = (std::max)(clipX0, static_cast<int>(std::floor(cx - r - half - 1.5f)));
		const int x1 = (std::min)(clipX1, static_cast<int>(std::ceil(cx + r + half + 1.5f)));
		const int y0 = (std::max)(clipY0, static_cast<int>(std::floor(cy - r - half - 1.5f)));
		const int y1 = (std::min)(clipY1, static_cast<int>(std::ceil(cy + r + half + 1.5f)));
		for(int y = y0; y < y1; ++y){
			for(int x = x0; x < x1; ++x){
				const float d = std::fabs(std::hypotf((x + 0.5f) - cx, (y + 0.5f) - cy) - r) - half;
				if(d < 0.75f){
					const float cov = std::clamp(0.75f - d, 0.0f, 1.0f);
					BlendPixel(x, y, c, cov);
				}
			}
		}
	}

	void FillRotatedEllipse(float cx, float cy, float rx, float ry, float angleRad, Color c) const
	{
		if(rx <= 0.5f || ry <= 0.5f) return;
		const float ca = std::cos(angleRad), sa = std::sin(angleRad);
		const float bound = (std::max)(rx, ry) + 2.0f;
		const int x0 = (std::max)(clipX0, static_cast<int>(std::floor(cx - bound)));
		const int x1 = (std::min)(clipX1, static_cast<int>(std::ceil(cx + bound)));
		const int y0 = (std::max)(clipY0, static_cast<int>(std::floor(cy - bound)));
		const int y1 = (std::min)(clipY1, static_cast<int>(std::ceil(cy + bound)));
		const float minR = (std::min)(rx, ry);
		for(int y = y0; y < y1; ++y){
			for(int x = x0; x < x1; ++x){
				const float dx = (x + 0.5f) - cx;
				const float dy = (y + 0.5f) - cy;
				const float lx = dx * ca + dy * sa;
				const float ly = -dx * sa + dy * ca;
				const float norm = std::hypotf(lx / rx, ly / ry);
				const float dist = (norm - 1.0f) * minR;
				if(dist < 0.75f){
					BlendPixel(x, y, c, std::clamp(0.75f - dist, 0.0f, 1.0f));
				}
			}
		}
	}

	void StrokeRotatedEllipse(float cx, float cy, float rx, float ry, float angleRad,
	                          float thickness, Color c) const
	{
		if(rx <= 0.5f || ry <= 0.5f || thickness <= 0.0f) return;
		const float ca = std::cos(angleRad), sa = std::sin(angleRad);
		const float bound = (std::max)(rx, ry) + thickness + 2.0f;
		const int x0 = (std::max)(clipX0, static_cast<int>(std::floor(cx - bound)));
		const int x1 = (std::min)(clipX1, static_cast<int>(std::ceil(cx + bound)));
		const int y0 = (std::max)(clipY0, static_cast<int>(std::floor(cy - bound)));
		const int y1 = (std::min)(clipY1, static_cast<int>(std::ceil(cy + bound)));
		const float half = thickness * 0.5f;
		const float minR = (std::min)(rx, ry);
		for(int y = y0; y < y1; ++y){
			for(int x = x0; x < x1; ++x){
				const float dx = (x + 0.5f) - cx;
				const float dy = (y + 0.5f) - cy;
				const float lx = dx * ca + dy * sa;
				const float ly = -dx * sa + dy * ca;
				const float norm = std::hypotf(lx / rx, ly / ry);
				const float dist = std::fabs(norm - 1.0f) * minR - half;
				if(dist < 0.75f){
					BlendPixel(x, y, c, std::clamp(0.75f - dist, 0.0f, 1.0f));
				}
			}
		}
	}

	void DrawCapsule(float ax, float ay, float bx, float by, float radius, Color c) const
	{
		if(radius <= 0.0f) return;
		const int x0 = (std::max)(clipX0, static_cast<int>(std::floor((std::min)(ax, bx) - radius - 1.5f)));
		const int x1 = (std::min)(clipX1, static_cast<int>(std::ceil((std::max)(ax, bx) + radius + 1.5f)));
		const int y0 = (std::max)(clipY0, static_cast<int>(std::floor((std::min)(ay, by) - radius - 1.5f)));
		const int y1 = (std::min)(clipY1, static_cast<int>(std::ceil((std::max)(ay, by) + radius + 1.5f)));
		const float vx = bx - ax, vy = by - ay;
		const float lenSq = vx * vx + vy * vy;
		for(int y = y0; y < y1; ++y){
			for(int x = x0; x < x1; ++x){
				const float px = (x + 0.5f) - ax;
				const float py = (y + 0.5f) - ay;
				const float t = lenSq > 1e-5f ? std::clamp((px * vx + py * vy) / lenSq, 0.0f, 1.0f) : 0.0f;
				const float dist = std::hypotf(px - t * vx, py - t * vy) - radius;
				if(dist < 0.75f){
					BlendPixel(x, y, c, std::clamp(0.75f - dist, 0.0f, 1.0f));
				}
			}
		}
	}

	void DrawLine(float ax, float ay, float bx, float by, float thickness, Color c) const
	{
		DrawCapsule(ax, ay, bx, by, (std::max)(0.5f, thickness * 0.5f), c);
	}

	void DrawArc(float cx, float cy, float r, float startDeg, float endDeg,
	             float thickness, Color c) const
	{
		const int steps = 24;
		constexpr float kDegToRad = 3.14159265f / 180.0f;
		float prevX = cx + r * std::cos(startDeg * kDegToRad);
		float prevY = cy + r * std::sin(startDeg * kDegToRad);
		for(int i = 1; i <= steps; ++i){
			const float a = (startDeg + (endDeg - startDeg) * (static_cast<float>(i) / steps)) * kDegToRad;
			const float nx = cx + r * std::cos(a);
			const float ny = cy + r * std::sin(a);
			DrawLine(prevX, prevY, nx, ny, thickness, c);
			prevX = nx;
			prevY = ny;
		}
	}

	int TextWidth(const char *text, int scale, int maxChars = 64) const
	{
		if(!text) return 0;
		const int len = (std::min)(maxChars, static_cast<int>(std::strlen(text)));
		return len > 0 ? len * 6 * scale - scale : 0;
	}

	void DrawText(const char *text, int x, int y, int scale, Color c, int maxChars = 64) const
	{
		if(!text) return;
		const int len = (std::min)(maxChars, static_cast<int>(std::strlen(text)));
		for(int i = 0; i < len; ++i){
			const uint8_t *rows = Glyph5x7(text[i]);
			for(int r = 0; r < 7; ++r){
				for(int col = 0; col < 5; ++col){
					if(rows[r] & (1u << (4 - col))){
						FillRect(x + col * scale, y + r * scale,
						         x + (col + 1) * scale, y + (r + 1) * scale, c);
					}
				}
			}
			x += 6 * scale;
		}
	}

	void DrawTextCentered(const char *text, int cx, int y, int scale, Color c, int maxChars = 64) const
	{
		const int w = TextWidth(text, scale, maxChars);
		DrawText(text, cx - w / 2, y, scale, c, maxChars);
	}

	void DrawTextRight(const char *text, int rightX, int y, int scale, Color c, int maxChars = 64) const
	{
		const int w = TextWidth(text, scale, maxChars);
		DrawText(text, rightX - w, y, scale, c, maxChars);
	}
};

struct CalloutItem
{
	float anchorX = 0.0f;
	float anchorY = 0.0f;
	std::string buttonTag;
	std::string actionText;
	bool dimmed = false;
	bool highlighted = false;
};

struct ControllerAnchors
{
	float facePrimaryX = 0, facePrimaryY = 0;
	float faceSecondaryX = 0, faceSecondaryY = 0;
	float stickX = 0, stickY = 0;
	float triggerX = 0, triggerY = 0;
	float gripX = 0, gripY = 0;
	float auxX = 0, auxY = 0; // Menu on Quest/Pico, Trackpad on Index
};

inline void DrawQuestTouchPair(const Canvas &c, const DiagramPalette &pal,
                               float leftCx, float rightCx, float cy, float unit,
                               ControllerAnchors &leftOut, ControllerAnchors &rightOut)
{
	auto drawOne = [&](float cx, int side, ControllerAnchors &a) {
		// side: -1 = left, +1 = right
		const float s = static_cast<float>(side);
		// Trigger horn behind faceplate
		const float trigX = cx + s * 0.24f * unit;
		const float trigY = cy - 0.56f * unit;
		c.DrawCapsule(cx + s * 0.10f * unit, cy - 0.36f * unit,
		              trigX, trigY, 0.11f * unit, pal.bodyShade);
		c.DrawCapsule(cx + s * 0.10f * unit, cy - 0.36f * unit,
		              trigX, trigY, 0.085f * unit, pal.buttonFill);

		// Grip handle tapering downward & slightly outward
		const float gripTopX = cx + s * 0.02f * unit;
		const float gripTopY = cy + 0.04f * unit;
		const float gripBotX = cx + s * 0.20f * unit;
		const float gripBotY = cy + 0.72f * unit;
		c.DrawCapsule(gripTopX, gripTopY, gripBotX, gripBotY, 0.175f * unit, pal.bodyOutline);
		c.DrawCapsule(gripTopX, gripTopY, gripBotX, gripBotY, 0.155f * unit, pal.bodyFill);

		// Side grip trigger pad on the inner edge of the handle
		const float gripBtnX = cx - s * 0.11f * unit;
		const float gripBtnY = cy + 0.34f * unit;
		c.DrawCapsule(gripBtnX, gripBtnY - 0.11f * unit,
		              gripBtnX + s * 0.03f * unit, gripBtnY + 0.11f * unit,
		              0.055f * unit, pal.buttonOutline);
		c.DrawCapsule(gripBtnX, gripBtnY - 0.11f * unit,
		              gripBtnX + s * 0.03f * unit, gripBtnY + 0.11f * unit,
		              0.040f * unit, pal.buttonFill);

		// Quest tracking ring / rim & angled oval faceplate
		c.StrokeRotatedEllipse(cx, cy - 0.24f * unit, 0.42f * unit, 0.34f * unit,
		                       s * 0.22f, (std::max)(2.0f, 0.032f * unit), pal.bodyOutline);
		c.FillRotatedEllipse(cx, cy - 0.18f * unit, 0.34f * unit, 0.27f * unit,
		                     s * 0.18f, pal.bodyShade);
		c.FillRotatedEllipse(cx, cy - 0.18f * unit, 0.31f * unit, 0.24f * unit,
		                     s * 0.18f, pal.bodyFill);

		// Thumbstick (outer-upper on Quest Touch)
		const float stX = cx + s * 0.11f * unit;
		const float stY = cy - 0.25f * unit;
		c.FillCircle(stX, stY, 0.115f * unit, pal.bodyShade);
		c.StrokeCircle(stX, stY, 0.115f * unit, 1.5f, pal.bodyOutline);
		c.FillCircle(stX, stY, 0.075f * unit, pal.buttonFill);
		c.StrokeCircle(stX, stY, 0.075f * unit, 1.5f, pal.buttonOutline);

		// Secondary button (Y on left, B on right) - upper inner
		const float secX = cx - s * 0.13f * unit;
		const float secY = cy - 0.27f * unit;
		c.FillCircle(secX, secY, 0.068f * unit, pal.buttonFill);
		c.StrokeCircle(secX, secY, 0.068f * unit, 1.5f, pal.buttonOutline);

		// Primary button (X on left, A on right) - lower inner
		const float priX = cx - s * 0.15f * unit;
		const float priY = cy - 0.10f * unit;
		c.FillCircle(priX, priY, 0.068f * unit, pal.buttonFill);
		c.StrokeCircle(priX, priY, 0.068f * unit, 1.5f, pal.buttonOutline);

		// Menu button (left) / Oculus system button (right)
		const float menuX = cx + s * 0.02f * unit;
		const float menuY = cy - 0.04f * unit;
		c.FillCircle(menuX, menuY, 0.044f * unit, pal.bodyShade);
		c.StrokeCircle(menuX, menuY, 0.044f * unit, 1.2f,
		               side < 0 ? pal.buttonOutline : pal.labelMuted);

		// Crisp letter markers inside face buttons when big enough
		if(unit >= 42.0f){
			c.DrawTextCentered(side < 0 ? "Y" : "B", static_cast<int>(secX), static_cast<int>(secY) - 3, 1, pal.labelText, 1);
			c.DrawTextCentered(side < 0 ? "X" : "A", static_cast<int>(priX), static_cast<int>(priY) - 3, 1, pal.labelText, 1);
		}

		a.facePrimaryX = priX; a.facePrimaryY = priY;
		a.faceSecondaryX = secX; a.faceSecondaryY = secY;
		a.stickX = stX; a.stickY = stY;
		a.triggerX = trigX; a.triggerY = trigY;
		a.gripX = gripBtnX; a.gripY = gripBtnY;
		a.auxX = menuX; a.auxY = menuY;
	};
	drawOne(leftCx, -1, leftOut);
	drawOne(rightCx, +1, rightOut);
}

inline void DrawValveIndexPair(const Canvas &c, const DiagramPalette &pal,
                               float leftCx, float rightCx, float cy, float unit,
                               ControllerAnchors &leftOut, ControllerAnchors &rightOut)
{
	auto drawOne = [&](float cx, int side, ControllerAnchors &a) {
		const float s = static_cast<float>(side);

		// Sweeping Knuckles hand-strap arc on the outer side
		const float strapCx = cx + s * 0.14f * unit;
		const float strapCy = cy + 0.14f * unit;
		const float startDeg = side < 0 ? 118.0f : -62.0f;
		const float endDeg   = side < 0 ? 242.0f :  62.0f;
		c.DrawArc(strapCx, strapCy, 0.56f * unit, startDeg, endDeg,
		          (std::max)(3.0f, 0.065f * unit), pal.bodyOutline);
		c.DrawArc(strapCx, strapCy, 0.56f * unit, startDeg, endDeg,
		          (std::max)(1.5f, 0.036f * unit), pal.bodyShade);

		// Index trigger curving forward on upper outer shoulder
		const float trigX = cx + s * 0.24f * unit;
		const float trigY = cy - 0.58f * unit;
		c.DrawCapsule(cx + s * 0.06f * unit, cy - 0.36f * unit,
		              trigX, trigY, 0.095f * unit, pal.buttonFill);
		c.DrawCapsule(cx + s * 0.06f * unit, cy - 0.36f * unit,
		              trigX, trigY, 0.065f * unit, pal.bodyShade);

		// Sleek elongated Knuckles body + capacitive grip handle
		const float topX = cx - s * 0.04f * unit;
		const float topY = cy - 0.34f * unit;
		const float botX = cx + s * 0.14f * unit;
		const float botY = cy + 0.74f * unit;
		c.DrawCapsule(topX, topY, botX, botY, 0.19f * unit, pal.bodyOutline);
		c.DrawCapsule(topX, topY, botX, botY, 0.17f * unit, pal.bodyFill);

		// Force-sensitive grip sleeve shading on lower handle
		const float gripMidX = cx + s * 0.08f * unit;
		const float gripMidY = cy + 0.34f * unit;
		c.DrawCapsule(cx + s * 0.02f * unit, cy + 0.14f * unit,
		              cx + s * 0.12f * unit, cy + 0.56f * unit,
		              0.125f * unit, pal.bodyShade);
		c.DrawCapsule(cx - s * 0.10f * unit, cy + 0.18f * unit,
		              cx - s * 0.03f * unit, cy + 0.50f * unit,
		              0.042f * unit, pal.accent);

		// Angled upper control faceplate
		c.FillRotatedEllipse(cx, cy - 0.24f * unit, 0.33f * unit, 0.27f * unit,
		                     s * 0.16f, pal.bodyOutline);
		c.FillRotatedEllipse(cx, cy - 0.24f * unit, 0.305f * unit, 0.245f * unit,
		                     s * 0.16f, pal.bodyFill);

		// Centered vertical pill-shaped capacitive trackpad
		const float padX = cx - s * 0.02f * unit;
		const float padY = cy - 0.24f * unit;
		c.DrawCapsule(padX, padY - 0.12f * unit, padX, padY + 0.12f * unit,
		              0.068f * unit, pal.buttonOutline);
		c.DrawCapsule(padX, padY - 0.12f * unit, padX, padY + 0.12f * unit,
		              0.054f * unit, pal.buttonFill);

		// Thumbstick positioned to the outer side of the pill trackpad
		const float stX = cx + s * 0.17f * unit;
		const float stY = cy - 0.26f * unit;
		c.FillCircle(stX, stY, 0.105f * unit, pal.bodyShade);
		c.StrokeCircle(stX, stY, 0.105f * unit, 1.5f, pal.bodyOutline);
		c.FillCircle(stX, stY, 0.068f * unit, pal.buttonFill);
		c.StrokeCircle(stX, stY, 0.068f * unit, 1.5f, pal.buttonOutline);

		// B & A face buttons stacked on the inner side (both Left and Right!)
		const float secX = cx - s * 0.17f * unit;
		const float secY = cy - 0.33f * unit;
		c.FillCircle(secX, secY, 0.060f * unit, pal.buttonFill);
		c.StrokeCircle(secX, secY, 0.060f * unit, 1.5f, pal.buttonOutline);

		const float priX = cx - s * 0.18f * unit;
		const float priY = cy - 0.17f * unit;
		c.FillCircle(priX, priY, 0.060f * unit, pal.buttonFill);
		c.StrokeCircle(priX, priY, 0.060f * unit, 1.5f, pal.buttonOutline);

		// Tiny recessed SteamVR system button at bottom of faceplate
		c.FillCircle(cx + s * 0.01f * unit, cy - 0.01f * unit, 0.032f * unit, pal.bodyShade);

		if(unit >= 42.0f){
			c.DrawTextCentered("B", static_cast<int>(secX), static_cast<int>(secY) - 3, 1, pal.labelText, 1);
			c.DrawTextCentered("A", static_cast<int>(priX), static_cast<int>(priY) - 3, 1, pal.labelText, 1);
		}

		a.facePrimaryX = priX; a.facePrimaryY = priY;
		a.faceSecondaryX = secX; a.faceSecondaryY = secY;
		a.stickX = stX; a.stickY = stY;
		a.triggerX = trigX; a.triggerY = trigY;
		a.gripX = gripMidX - s * 0.14f * unit; a.gripY = gripMidY;
		a.auxX = padX; a.auxY = padY;
	};
	drawOne(leftCx, -1, leftOut);
	drawOne(rightCx, +1, rightOut);
}

inline void DrawPico4Pair(const Canvas &c, const DiagramPalette &pal,
                          float leftCx, float rightCx, float cy, float unit,
                          ControllerAnchors &leftOut, ControllerAnchors &rightOut)
{
	auto drawOne = [&](float cx, int side, ControllerAnchors &a) {
		const float s = static_cast<float>(side);

		// Upper index trigger shoulder
		const float trigX = cx + s * 0.22f * unit;
		const float trigY = cy - 0.56f * unit;
		c.DrawCapsule(cx + s * 0.08f * unit, cy - 0.36f * unit,
		              trigX, trigY, 0.10f * unit, pal.buttonFill);

		// Contoured handle
		const float gripTopX = cx + s * 0.01f * unit;
		const float gripTopY = cy + 0.04f * unit;
		const float gripBotX = cx + s * 0.18f * unit;
		const float gripBotY = cy + 0.72f * unit;
		c.DrawCapsule(gripTopX, gripTopY, gripBotX, gripBotY, 0.165f * unit, pal.bodyOutline);
		c.DrawCapsule(gripTopX, gripTopY, gripBotX, gripBotY, 0.145f * unit, pal.bodyFill);

		// Side grip trigger
		const float gripBtnX = cx - s * 0.10f * unit;
		const float gripBtnY = cy + 0.33f * unit;
		c.DrawCapsule(gripBtnX, gripBtnY - 0.10f * unit,
		              gripBtnX + s * 0.03f * unit, gripBtnY + 0.10f * unit,
		              0.052f * unit, pal.buttonOutline);
		c.DrawCapsule(gripBtnX, gripBtnY - 0.10f * unit,
		              gripBtnX + s * 0.03f * unit, gripBtnY + 0.10f * unit,
		              0.038f * unit, pal.buttonFill);

		// Pico 4 signature diagonal sweeping ring arching over the faceplate
		c.StrokeRotatedEllipse(cx + s * 0.03f * unit, cy - 0.18f * unit,
		                       0.47f * unit, 0.25f * unit,
		                       -s * 0.65f, (std::max)(2.5f, 0.048f * unit), pal.bodyOutline);
		c.StrokeRotatedEllipse(cx + s * 0.03f * unit, cy - 0.18f * unit,
		                       0.47f * unit, 0.25f * unit,
		                       -s * 0.65f, (std::max)(1.5f, 0.022f * unit), pal.bodyShade);

		// Flat circular-oval faceplate
		c.FillRotatedEllipse(cx, cy - 0.18f * unit, 0.31f * unit, 0.25f * unit,
		                     s * 0.10f, pal.bodyShade);
		c.FillRotatedEllipse(cx, cy - 0.18f * unit, 0.285f * unit, 0.225f * unit,
		                     s * 0.10f, pal.bodyFill);

		// Thumbstick
		const float stX = cx + s * 0.10f * unit;
		const float stY = cy - 0.24f * unit;
		c.FillCircle(stX, stY, 0.105f * unit, pal.bodyShade);
		c.StrokeCircle(stX, stY, 0.105f * unit, 1.5f, pal.bodyOutline);
		c.FillCircle(stX, stY, 0.068f * unit, pal.buttonFill);
		c.StrokeCircle(stX, stY, 0.068f * unit, 1.5f, pal.buttonOutline);

		// Face buttons (Y/X on left, B/A on right)
		const float secX = cx - s * 0.12f * unit;
		const float secY = cy - 0.27f * unit;
		c.FillCircle(secX, secY, 0.062f * unit, pal.buttonFill);
		c.StrokeCircle(secX, secY, 0.062f * unit, 1.5f, pal.buttonOutline);

		const float priX = cx - s * 0.13f * unit;
		const float priY = cy - 0.10f * unit;
		c.FillCircle(priX, priY, 0.062f * unit, pal.buttonFill);
		c.StrokeCircle(priX, priY, 0.062f * unit, 1.5f, pal.buttonOutline);

		// Menu / Home pill button
		const float menuX = cx + s * 0.03f * unit;
		const float menuY = cy - 0.03f * unit;
		c.FillCircle(menuX, menuY, 0.042f * unit, pal.bodyShade);
		c.StrokeCircle(menuX, menuY, 0.042f * unit, 1.2f,
		               side < 0 ? pal.buttonOutline : pal.labelMuted);

		if(unit >= 42.0f){
			c.DrawTextCentered(side < 0 ? "Y" : "B", static_cast<int>(secX), static_cast<int>(secY) - 3, 1, pal.labelText, 1);
			c.DrawTextCentered(side < 0 ? "X" : "A", static_cast<int>(priX), static_cast<int>(priY) - 3, 1, pal.labelText, 1);
		}

		a.facePrimaryX = priX; a.facePrimaryY = priY;
		a.faceSecondaryX = secX; a.faceSecondaryY = secY;
		a.stickX = stX; a.stickY = stY;
		a.triggerX = trigX; a.triggerY = trigY;
		a.gripX = gripBtnX; a.gripY = gripBtnY;
		a.auxX = menuX; a.auxY = menuY;
	};
	drawOne(leftCx, -1, leftOut);
	drawOne(rightCx, +1, rightOut);
}

inline std::string FormatOnFootBinding(const VrControllerProfiles::InputProfile &profile,
                                       int source, bool isGrip, bool supportsGripForce)
{
	const int target = profile.bindings[source];
	std::string action = VrControllerProfiles::ActionTargetShortName(target);
	if(isGrip){
		std::string prefix = supportsGripForce && profile.gripForceGate ? "GRAB(F)" : "GRAB";
		if(target == VrControllerProfiles::ACTION_NONE)
			return prefix;
		return prefix + " / " + action;
	}
	return action;
}

inline void DrawCalloutColumn(const Canvas &c, const DiagramPalette &pal,
                              const CalloutItem *items, int count,
                              int topY, int botY, int labelEdgeX, int elbowX,
                              bool isLeftColumn, int maxLabelWidthPx)
{
	if(count <= 0) return;
	const float span = static_cast<float>((std::max)(24, botY - topY));
	const float pitch = span / static_cast<float>(count);
	const bool twoLine = (pitch >= 28.0f);
	const int maxChars = (std::max)(10, maxLabelWidthPx / 6);

	for(int i = 0; i < count; ++i){
		const CalloutItem &it = items[i];
		const int rowCy = topY + static_cast<int>((static_cast<float>(i) + 0.5f) * pitch);

		const Color lineCol = it.dimmed ? pal.labelMuted : pal.calloutLine;
		const Color dotCol = it.highlighted ? pal.accent : (it.dimmed ? pal.labelMuted : pal.calloutDot);
		const Color tagCol = it.dimmed ? pal.labelMuted : pal.accent;
		const Color actCol = it.dimmed ? pal.labelMuted : pal.labelText;

		// Leader line: anchor dot -> elbow -> label edge
		c.DrawLine(it.anchorX, it.anchorY, static_cast<float>(elbowX), static_cast<float>(rowCy), 1.4f, lineCol);
		c.DrawLine(static_cast<float>(elbowX), static_cast<float>(rowCy),
		           static_cast<float>(labelEdgeX + (isLeftColumn ? 3 : -3)),
		           static_cast<float>(rowCy), 1.4f, lineCol);
		c.FillCircle(it.anchorX, it.anchorY, 3.2f, dotCol);

		if(twoLine){
			if(isLeftColumn){
				c.DrawTextRight(it.buttonTag.c_str(), labelEdgeX, rowCy - 8, 1, tagCol, maxChars);
				c.DrawTextRight(it.actionText.c_str(), labelEdgeX, rowCy + 2, 1, actCol, maxChars);
			}else{
				c.DrawText(it.buttonTag.c_str(), labelEdgeX, rowCy - 8, 1, tagCol, maxChars);
				c.DrawText(it.actionText.c_str(), labelEdgeX, rowCy + 2, 1, actCol, maxChars);
			}
		}else{
			const std::string combined = it.buttonTag + ": " + it.actionText;
			if(isLeftColumn)
				c.DrawTextRight(combined.c_str(), labelEdgeX, rowCy - 3, 1, actCol, maxChars);
			else
				c.DrawText(combined.c_str(), labelEdgeX, rowCy - 3, 1, actCol, maxChars);
		}
	}
}

} // namespace detail

inline void Render(uint8_t *rgba, int bufW, int bufH,
                   int dstX, int dstY, int dstW, int dstH,
                   const RenderRequest &req, const DiagramPalette &pal)
{
	if(!rgba || bufW <= 0 || bufH <= 0 || dstW < 120 || dstH < 80)
		return;

	detail::Canvas c;
	c.rgba = rgba;
	c.bufW = bufW;
	c.bufH = bufH;
	c.clipX0 = (std::max)(0, dstX);
	c.clipY0 = (std::max)(0, dstY);
	c.clipX1 = (std::min)(bufW, dstX + dstW);
	c.clipY1 = (std::min)(bufH, dstY + dstH);
	if(c.clipX1 <= c.clipX0 || c.clipY1 <= c.clipY0)
		return;

	const auto ctrl = VrControllerProfiles::ClampControllerType(req.controller);
	const auto &desc = VrControllerProfiles::GetControllerDescriptor(ctrl);
	const LegendMode mode = ClampLegendMode(req.legendMode);

	// Background & crisp outer frame
	c.FillRect(dstX, dstY, dstX + dstW, dstY + dstH, pal.bg);
	c.FrameRect(dstX, dstY, dstX + dstW, dstY + dstH, pal.border, 2);

	int bodyTop = dstY + 6;
	if(req.showHeader){
		const int headerH = std::clamp(static_cast<int>(dstH * 0.11f), 22, 34);
		c.FillRect(dstX + 2, dstY + 2, dstX + dstW - 2, dstY + headerH, pal.headerBg);
		c.FillRect(dstX + 2, dstY + headerH, dstX + dstW - 2, dstY + headerH + 1, pal.border);

		const int textY = dstY + (headerH - 7) / 2;
		std::string leftTitle = desc.displayName;
		if(req.isDetectedController) leftTitle += " [ACTIVE]";
		c.DrawText(leftTitle.c_str(), dstX + 10, textY, 1, pal.headerText, 32);

		std::string midTitle = "PROFILE: " + req.profile.name +
		                       (req.profile.isDefault ? " (LOCKED)" : "");
		c.DrawTextCentered(midTitle.c_str(), dstX + dstW / 2 + 12, textY, 1, pal.headerText, 32);

		const char *modeBadge = mode == LEGEND_VEHICLE ? "VEHICLE" : "ON-FOOT";
		const int badgeW = c.TextWidth(modeBadge, 1, 12) + 12;
		const int bx0 = dstX + dstW - badgeW - 8;
		c.FillRect(bx0, dstY + 4, dstX + dstW - 8, dstY + headerH - 3, pal.accent);
		c.DrawTextCentered(modeBadge, (bx0 + dstX + dstW - 8) / 2, textY, 1, pal.accentText, 12);

		bodyTop = dstY + headerH + 6;
	}

	const int bodyBot = dstY + dstH - 6;
	const int bodyH = (std::max)(60, bodyBot - bodyTop);

	// Subtle center divider & L / R hand titles
	const int midX = dstX + dstW / 2;
	c.FillRect(midX, bodyTop + 16, midX + 1, bodyBot - 16, pal.panelBg);

	const int leftColRight = dstX + static_cast<int>(dstW * 0.25f);
	const int rightColLeft = dstX + static_cast<int>(dstW * 0.75f);
	const int leftElbowX = leftColRight + 8;
	const int rightElbowX = rightColLeft - 8;

	const float leftCx = static_cast<float>(dstX) + static_cast<float>(dstW) * 0.39f;
	const float rightCx = static_cast<float>(dstX) + static_cast<float>(dstW) * 0.61f;
	const float sketchCy = static_cast<float>(bodyTop + bodyBot) * 0.51f;
	const float unit = (std::min)(static_cast<float>(bodyH) * 0.54f,
	                              static_cast<float>(dstW) * 0.145f);

	c.DrawTextCentered("LEFT", static_cast<int>(leftCx), bodyTop + 2, 1, pal.labelMuted, 8);
	c.DrawTextCentered("RIGHT", static_cast<int>(rightCx), bodyTop + 2, 1, pal.labelMuted, 8);

	detail::ControllerAnchors leftA, rightA;
	switch(ctrl){
	case VrControllerProfiles::CONTROLLER_VALVE_INDEX:
		detail::DrawValveIndexPair(c, pal, leftCx, rightCx, sketchCy, unit, leftA, rightA);
		break;
	case VrControllerProfiles::CONTROLLER_PICO_4:
	case VrControllerProfiles::CONTROLLER_VIVE_FOCUS3:
		detail::DrawPico4Pair(c, pal, leftCx, rightCx, sketchCy, unit, leftA, rightA);
		break;
	case VrControllerProfiles::CONTROLLER_QUEST_TOUCH_PRO:
	case VrControllerProfiles::CONTROLLER_WMR:
	case VrControllerProfiles::CONTROLLER_VIVE_WAND:
	case VrControllerProfiles::CONTROLLER_PSVR2_SENSE:
	case VrControllerProfiles::CONTROLLER_QUEST_TOUCH:
	default:
		detail::DrawQuestTouchPair(c, pal, leftCx, rightCx, sketchCy, unit, leftA, rightA);
		break;
	}

	// Subtle hardware silhouettes distinguishing newer controller families.
	if(ctrl == VrControllerProfiles::CONTROLLER_QUEST_TOUCH_PRO){
		// Touch Pro has no tracking ring — render compact camera-dot accent badges.
		c.FillCircle(leftCx, sketchCy - 0.56f * unit, 2.5f, pal.accent);
		c.FillCircle(rightCx, sketchCy - 0.56f * unit, 2.5f, pal.accent);
	}else if(ctrl == VrControllerProfiles::CONTROLLER_VIVE_FOCUS3){
		c.FrameRect(static_cast<int>(leftCx - 0.20f * unit), static_cast<int>(sketchCy - 0.72f * unit),
		            static_cast<int>(leftCx + 0.20f * unit), static_cast<int>(sketchCy - 0.62f * unit),
		            pal.accent, 1);
		c.FrameRect(static_cast<int>(rightCx - 0.20f * unit), static_cast<int>(sketchCy - 0.72f * unit),
		            static_cast<int>(rightCx + 0.20f * unit), static_cast<int>(sketchCy - 0.62f * unit),
		            pal.accent, 1);
	}else if(ctrl == VrControllerProfiles::CONTROLLER_WMR){
		// WMR / HP G2 distinctive forward halo ring accent.
		c.DrawLine(leftCx - 0.24f * unit, sketchCy - 0.68f * unit, leftCx + 0.24f * unit, sketchCy - 0.68f * unit, 2.0f, pal.accent);
		c.DrawLine(rightCx - 0.24f * unit, sketchCy - 0.68f * unit, rightCx + 0.24f * unit, sketchCy - 0.68f * unit, 2.0f, pal.accent);
	}else if(ctrl == VrControllerProfiles::CONTROLLER_VIVE_WAND){
		// Vive Wand large circular central trackpad accent.
		c.FillCircle(leftA.stickX, leftA.stickY, 0.16f * unit, pal.panelBg);
		c.FillCircle(rightA.stickX, rightA.stickY, 0.16f * unit, pal.panelBg);
	}else if(ctrl == VrControllerProfiles::CONTROLLER_PSVR2_SENSE){
		// PSVR2 Sense distinctive wrap-around spherical orb halo arcs.
		c.DrawArc(leftCx - 0.04f * unit, sketchCy + 0.04f * unit,
		          0.46f * unit, 110.0f, 340.0f, 2.4f, pal.accent);
		c.DrawArc(rightCx + 0.04f * unit, sketchCy + 0.04f * unit,
		          0.46f * unit, 200.0f, 430.0f, 2.4f, pal.accent);
	}

	using namespace VrControllerProfiles;
	detail::CalloutItem leftItems[7];
	detail::CalloutItem rightItems[7];
	int leftCount = 0;
	int rightCount = 0;

	const bool isIndex = (ctrl == CONTROLLER_VALVE_INDEX);

	if(mode == LEGEND_ON_FOOT){
		leftItems[leftCount++] = { leftA.triggerX, leftA.triggerY, desc.inputLabels[INPUT_LEFT_TRIGGER], "FIRE (LEFT)", false, false };
		leftItems[leftCount++] = { leftA.stickX, leftA.stickY, "L STICK", "MOVE", false, false };
		{
			const int t = req.profile.bindings[INPUT_LEFT_FACE_SECONDARY];
			leftItems[leftCount++] = { leftA.faceSecondaryX, leftA.faceSecondaryY,
				desc.inputLabels[INPUT_LEFT_FACE_SECONDARY],
				ActionTargetShortName(t), t == ACTION_NONE, t != ACTION_NONE };
		}
		{
			const int t = req.profile.bindings[INPUT_LEFT_FACE_PRIMARY];
			leftItems[leftCount++] = { leftA.facePrimaryX, leftA.facePrimaryY,
				desc.inputLabels[INPUT_LEFT_FACE_PRIMARY],
				ActionTargetShortName(t), t == ACTION_NONE, t != ACTION_NONE };
		}
		{
			const int src = isIndex ? INPUT_LEFT_TRACKPAD_CLICK : INPUT_LEFT_MENU;
			const int t = req.profile.bindings[src];
			leftItems[leftCount++] = { leftA.auxX, leftA.auxY,
				desc.shortInputLabels[src],
				ActionTargetShortName(t), t == ACTION_NONE, t == ACTION_PAUSE_MENU };
		}
		{
			const int t = req.profile.bindings[INPUT_LEFT_GRIP];
			leftItems[leftCount++] = { leftA.gripX, leftA.gripY,
				desc.inputLabels[INPUT_LEFT_GRIP],
				detail::FormatOnFootBinding(req.profile, INPUT_LEFT_GRIP, true, desc.supportsGripForce),
				false, false };
		}
		{
			const int t = req.profile.bindings[INPUT_LEFT_STICK_CLICK];
			std::string txt = req.profile.stickCrouch ? "CROUCH / REC" : "RECENTER";
			if(t != ACTION_NONE && t != ACTION_L3)
				txt = std::string(ActionTargetShortName(t));
			leftItems[leftCount++] = { leftA.stickX, leftA.stickY + 0.05f * unit,
				"L3 CLICK", txt, false, false };
		}

		// Right side
		rightItems[rightCount++] = { rightA.triggerX, rightA.triggerY, desc.inputLabels[INPUT_RIGHT_TRIGGER], "FIRE (RIGHT)", false, false };
		rightItems[rightCount++] = { rightA.stickX, rightA.stickY, "R STICK", "SNAP / TURN", false, false };
		{
			const int t = req.profile.bindings[INPUT_RIGHT_FACE_SECONDARY];
			rightItems[rightCount++] = { rightA.faceSecondaryX, rightA.faceSecondaryY,
				desc.inputLabels[INPUT_RIGHT_FACE_SECONDARY],
				ActionTargetShortName(t), t == ACTION_NONE, t != ACTION_NONE };
		}
		{
			const int t = req.profile.bindings[INPUT_RIGHT_FACE_PRIMARY];
			rightItems[rightCount++] = { rightA.facePrimaryX, rightA.facePrimaryY,
				desc.inputLabels[INPUT_RIGHT_FACE_PRIMARY],
				ActionTargetShortName(t), t == ACTION_NONE, t != ACTION_NONE };
		}
		if(isIndex){
			const int t = req.profile.bindings[INPUT_RIGHT_TRACKPAD_CLICK];
			rightItems[rightCount++] = { rightA.auxX, rightA.auxY,
				desc.shortInputLabels[INPUT_RIGHT_TRACKPAD_CLICK],
				ActionTargetShortName(t), t == ACTION_NONE, t != ACTION_NONE };
		}
		{
			rightItems[rightCount++] = { rightA.gripX, rightA.gripY,
				desc.inputLabels[INPUT_RIGHT_GRIP],
				detail::FormatOnFootBinding(req.profile, INPUT_RIGHT_GRIP, true, desc.supportsGripForce),
				false, false };
		}
		{
			const int t = req.profile.bindings[INPUT_RIGHT_STICK_CLICK];
			std::string txt = req.profile.stickLookBehind ? "LOOK BACK" : "RECENTER";
			if(t != ACTION_NONE && t != ACTION_R3)
				txt = std::string(ActionTargetShortName(t));
			rightItems[rightCount++] = { rightA.stickX, rightA.stickY + 0.05f * unit,
				"R3 CLICK", txt, false, false };
		}
	}else{
		// Vehicle Legend
		leftItems[leftCount++] = { leftA.triggerX, leftA.triggerY, desc.inputLabels[INPUT_LEFT_TRIGGER], "BRAKE / REV", false, false };
		leftItems[leftCount++] = { leftA.stickX, leftA.stickY, "L STICK", "STEER", false, false };
		leftItems[leftCount++] = { leftA.faceSecondaryX, leftA.faceSecondaryY,
			desc.inputLabels[INPUT_LEFT_FACE_SECONDARY], "EXIT VEHICLE", false, false };
		leftItems[leftCount++] = { leftA.facePrimaryX, leftA.facePrimaryY,
			desc.inputLabels[INPUT_LEFT_FACE_PRIMARY], "RADIO / PDA", false, false };
		{
			const int src = isIndex ? INPUT_LEFT_TRACKPAD_CLICK : INPUT_LEFT_MENU;
			const int t = req.profile.bindings[src];
			leftItems[leftCount++] = { leftA.auxX, leftA.auxY,
				desc.shortInputLabels[src],
				ActionTargetShortName(t), t == ACTION_NONE, t == ACTION_PAUSE_MENU };
		}
		leftItems[leftCount++] = { leftA.gripX, leftA.gripY,
			desc.inputLabels[INPUT_LEFT_GRIP], "WHEEL GRIP", false, false };
		leftItems[leftCount++] = { leftA.stickX, leftA.stickY + 0.05f * unit,
			"L3 CLICK", "HORN", false, false };

		rightItems[rightCount++] = { rightA.triggerX, rightA.triggerY, "R TRIGGER", "ACCELERATE", false, false };
		rightItems[rightCount++] = { rightA.stickX, rightA.stickY, "R STICK", "CAMERA", false, false };
		rightItems[rightCount++] = { rightA.faceSecondaryX, rightA.faceSecondaryY,
			desc.inputLabels[INPUT_RIGHT_FACE_SECONDARY], "DRIVE-BY FIRE", false, false };
		rightItems[rightCount++] = { rightA.facePrimaryX, rightA.facePrimaryY,
			desc.inputLabels[INPUT_RIGHT_FACE_PRIMARY], "HANDBRAKE", false, false };
		if(isIndex){
			const int t = req.profile.bindings[INPUT_RIGHT_TRACKPAD_CLICK];
			rightItems[rightCount++] = { rightA.auxX, rightA.auxY,
				desc.shortInputLabels[INPUT_RIGHT_TRACKPAD_CLICK],
				ActionTargetShortName(t), t == ACTION_NONE, t != ACTION_NONE };
		}
		rightItems[rightCount++] = { rightA.gripX, rightA.gripY,
			desc.inputLabels[INPUT_RIGHT_GRIP], "WHEEL GRIP", false, false };
		rightItems[rightCount++] = { rightA.stickX, rightA.stickY + 0.05f * unit,
			"R3 CLICK", "SUB-MISSION", false, false };
	}

	const int maxLabelW = (std::max)(60, static_cast<int>(dstW * 0.25f) - 10);
	detail::DrawCalloutColumn(c, pal, leftItems, leftCount, bodyTop + 12, bodyBot - 8,
	                          leftColRight, leftElbowX, true, maxLabelW);
	detail::DrawCalloutColumn(c, pal, rightItems, rightCount, bodyTop + 12, bodyBot - 8,
	                          rightColLeft, rightElbowX, false, maxLabelW);

	// Footer hint for Valve Index grip force gating when active
	if(isIndex && req.profile.gripForceGate && mode == LEGEND_ON_FOOT){
		char note[48];
		std::snprintf(note, sizeof(note), "FORCE-GATED GRIP (%d%%)", req.profile.gripThresholdPercent);
		c.DrawTextCentered(note, midX, bodyBot - 11, 1, pal.labelMuted, 30);
	}
}

} // namespace VrControllerDiagram
#endif // LIBERTYVR_VR_CONTROLLER_DIAGRAM_H
