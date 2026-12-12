#include "RadioBoardUi.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static void WriteBmp(const std::string &path, const uint8_t *rgba, int w, int h) {
	FILE *f = std::fopen(path.c_str(), "wb");
	assert(f != nullptr);
	const int rowStride = w * 3;
	const uint32_t imgSize = (uint32_t)(rowStride * h);
	const uint32_t fileSize = 54u + imgSize;
	uint8_t hdr[54] = {
		'B', 'M',
		(uint8_t)(fileSize), (uint8_t)(fileSize >> 8), (uint8_t)(fileSize >> 16), (uint8_t)(fileSize >> 24),
		0, 0, 0, 0,
		54, 0, 0, 0,
		40, 0, 0, 0,
		(uint8_t)(w), (uint8_t)(w >> 8), (uint8_t)(w >> 16), (uint8_t)(w >> 24),
		(uint8_t)(h), (uint8_t)(h >> 8), (uint8_t)(h >> 16), (uint8_t)(h >> 24),
		1, 0,
		24, 0,
		0, 0, 0, 0,
		(uint8_t)(imgSize), (uint8_t)(imgSize >> 8), (uint8_t)(imgSize >> 16), (uint8_t)(imgSize >> 24),
		0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
	};
	std::fwrite(hdr, 1, sizeof(hdr), f);
	std::vector<uint8_t> row((size_t)rowStride);
	for(int y = h - 1; y >= 0; --y) {
		for(int x = 0; x < w; ++x) {
			const size_t off = ((size_t)y * (size_t)w + (size_t)x) * 4u;
			row[(size_t)x * 3 + 0] = rgba[off + 2];
			row[(size_t)x * 3 + 1] = rgba[off + 1];
			row[(size_t)x * 3 + 2] = rgba[off + 0];
		}
		std::fwrite(row.data(), 1, row.size(), f);
	}
	std::fclose(f);
}

static size_t DiffPixelsInRect(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b,
                               int x0, int y0, int x1, int y1) {
	size_t diffs = 0;
	for(int y = y0; y < y1; ++y) {
		for(int x = x0; x < x1; ++x) {
			const size_t off = ((size_t)y * (size_t)RadioBoardUi::Width + (size_t)x) * 4u;
			if(std::memcmp(&a[off], &b[off], 4) != 0) ++diffs;
		}
	}
	return diffs;
}

int main(int argc, char **argv) {
	using namespace RadioBoardUi;

	// 1. Verify vehicle-to-style split across GTA III models
	const int loveSonicIds[] = { 92, 95, 96, 99, 101, 105, 114, 119, 120, 134, 135, 136, 137, 138, 139, 142, 149, 150 };
	for(int id : loveSonicIds) {
		assert(StyleForVehicle(id) == DashboardStyle::LoveSonicVfd);
	}
	const int maibatsuIds[] = { 90, 91, 93, 94, 97, 98, 100, 102, 103, 104, 106, 107, 108, 109, 110, 111, 112, 113, 116, 117, 118, 121, 122, 123, 127, 128, 129, 130, 132, 133, 143, 144, 145, 146, 148 };
	for(int id : maibatsuIds) {
		assert(StyleForVehicle(id) == DashboardStyle::MaibatsuOem);
	}

	// Custom / Upstate vehicle fallback by CCarCtrl::eCarClass
	assert(StyleForVehicle(200, 1, false) == DashboardStyle::LoveSonicVfd);  // RICH
	assert(StyleForVehicle(200, 2, false) == DashboardStyle::LoveSonicVfd);  // EXEC
	assert(StyleForVehicle(200, 8, false) == DashboardStyle::LoveSonicVfd);  // MAFIA
	assert(StyleForVehicle(200, 0, false) == DashboardStyle::MaibatsuOem);   // POOR
	assert(StyleForVehicle(200, 3, false) == DashboardStyle::MaibatsuOem);   // WORKER
	assert(StyleForVehicle(200, 6, false) == DashboardStyle::MaibatsuOem);   // TAXI
	assert(StyleForVehicle(200, 17, false) == DashboardStyle::MaibatsuOem);  // COPS

	// 2. Render both styles and verify pixel invariants
	const size_t bufBytes = (size_t)Width * (size_t)Height * 4u;
	std::vector<uint8_t> vfdA(bufBytes), vfdHover(bufBytes), vfdCustom(bufBytes), oemA(bufBytes), edgeCase(bufBytes);

	RenderState sVfd;
	sVfd.style = DashboardStyle::LoveSonicVfd;
	sVfd.stationIndex = 4;
	sVfd.stationName = "LIPS 106";
	sVfd.trackTitle = "LIBERTY CITY RADIO";
	sVfd.volumePercent = 75;
	sVfd.libraryStatus = "42 TRACKS";
	sVfd.notice = "TOUCH BUTTONS WITH YOUR INDEX FINGER";
	sVfd.animTimeSec = 1.25;
	sVfd.marqueeElapsedSec = 1.0;
	Render(sVfd, vfdA.data());

	// Verify fully opaque alpha across entire texture
	for(size_t i = 3; i < bufBytes; i += 4) {
		assert(vfdA[i] == 255);
	}

	// Verify VFD display window actually contains bright cyan/amber lit pixels
	int brightVfdPixels = 0;
	for(int y = 40; y < 136; ++y) {
		for(int x = 36; x < 990; ++x) {
			const size_t off = ((size_t)y * (size_t)Width + (size_t)x) * 4u;
			if(vfdA[off + 0] > 180 || vfdA[off + 1] > 180 || vfdA[off + 2] > 180) {
				++brightVfdPixels;
			}
		}
	}
	assert(brightVfdPixels > 2500);

	// Hovering button 1 (STATION +) changes pixels inside button 1 rect
	RenderState sHover = sVfd;
	sHover.hoverButton = 1;
	Render(sHover, vfdHover.data());
	const auto &b1 = RadioBoard::Buttons[1];
	assert(DiffPixelsInRect(vfdA, vfdHover, (int)b1.left * Scale, (int)b1.top * Scale,
	                        (int)b1.right * Scale, (int)b1.bottom * Scale) > 500);

	// Custom soundtrack mode enables PREV/PAUSE/NEXT (buttons 4..6)
	RenderState sCustom = sVfd;
	sCustom.stationIndex = 9;
	sCustom.stationName = "CUSTOM SOUNDTRACKS";
	sCustom.trackTitle = "FAT LARRY - ACT LIKE YOU KNOW";
	sCustom.isCustomStation = true;
	sCustom.isPaused = true;
	Render(sCustom, vfdCustom.data());
	const auto &b5 = RadioBoard::Buttons[5];
	assert(DiffPixelsInRect(vfdA, vfdCustom, (int)b5.left * Scale, (int)b5.top * Scale,
	                        (int)b5.right * Scale, (int)b5.bottom * Scale) > 500);

	// Render Concept 2 (Maibatsu OEM)
	RenderState sOem = sVfd;
	sOem.style = DashboardStyle::MaibatsuOem;
	sOem.stationIndex = 0;
	sOem.stationName = "HEAD RADIO";
	sOem.trackTitle = "LIBERTY CITY RADIO";
	Render(sOem, oemA.data());

	// Both concepts must look markedly distinct across the whole frame
	assert(DiffPixelsInRect(vfdA, oemA, 0, 0, Width, Height) > 250000);

	// Edge states (RADIO OFF, POLICE RADIO, Placement Preview, null/long strings)
	RenderState sEdge;
	sEdge.style = DashboardStyle::MaibatsuOem;
	sEdge.stationIndex = 10;
	sEdge.stationName = "POLICE RADIO";
	sEdge.trackTitle = nullptr;
	sEdge.volumePercent = 140;
	sEdge.libraryStatus = nullptr;
	sEdge.notice = nullptr;
	sEdge.isPoliceRadio = true;
	sEdge.isPlacementPreview = true;
	Render(sEdge, edgeCase.data());

	sEdge.style = DashboardStyle::LoveSonicVfd;
	sEdge.stationIndex = 11;
	sEdge.stationName = "RADIO OFF";
	sEdge.isPoliceRadio = false;
	sEdge.isRadioOff = true;
	Render(sEdge, edgeCase.data());

	if(argc >= 2 && argv[1] && argv[1][0]) {
		const std::string dir(argv[1]);
		WriteBmp(dir + "/render_c1_lovesonic.bmp", vfdA.data(), Width, Height);
		WriteBmp(dir + "/render_c2_maibatsu.bmp", oemA.data(), Width, Height);
	}

	std::puts("Radio UI: vehicle split, VFD/OEM rendering, hover/disabled states and edge guards passed.");
	return 0;
}
