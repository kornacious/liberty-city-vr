#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace QuestPortableAudioCore {

enum Source {
	SourceNone = 0,
	SourceRadio = 1,
	SourceMp3 = 2,
};

inline bool IsCarMusicRadioActive(bool inCar, bool usesPoliceRadio, int station, int musicStationCount) {
	if(!inCar || usesPoliceRadio) return false;
	return station >= 0 && station < musicStationCount;
}

struct HandoffState {
	Source source = SourceNone;
	int radioStation = 0;
	bool userPlaying = false;
	bool pausedByCarRadio = false;
	bool pausedBySystem = false;
	bool streamPlaying = false;

	struct Result {
		bool shouldPlay = false;
		bool pausedByCar = false;
		bool changed = false;
	};

	Result Update(bool inVehicle, bool carRadioActive, bool systemPaused) {
		const bool prevPlay = streamPlaying;
		const bool prevCar = pausedByCarRadio;

		pausedBySystem = systemPaused;
		bool wantPlay = false;
		if(!userPlaying || source == SourceNone) {
			pausedByCarRadio = false;
			wantPlay = false;
		} else if(systemPaused) {
			// Keep pausedByCarRadio semantic clean even while game menu/cutscene pauses everything
			pausedByCarRadio = inVehicle && carRadioActive;
			wantPlay = false;
		} else if(inVehicle && carRadioActive) {
			pausedByCarRadio = true;
			wantPlay = false;
		} else {
			pausedByCarRadio = false;
			wantPlay = true;
		}
		streamPlaying = wantPlay;
		return { wantPlay, pausedByCarRadio, (wantPlay != prevPlay) || (pausedByCarRadio != prevCar) };
	}
};

// 2000s passive-matrix STN LCD 16x10 dot-matrix visualizer with persistence/blur decay.
struct LcdVisualizer {
	static constexpr int Bands = 16;
	static constexpr int Rows = 10;

	float dots[Bands][Rows] = {};
	float peakRow[Bands] = {};
	float phase = 0.0f;

	void Clear() {
		for(int b = 0; b < Bands; ++b) {
			peakRow[b] = 0.0f;
			for(int r = 0; r < Rows; ++r) dots[b][r] = 0.0f;
		}
	}

	void Update(float dt, bool playing, const float *spectrumBands16) {
		dt = std::clamp(dt, 0.0f, 0.1f);
		phase += dt * 4.2f;
		if(phase > 628.3185f) phase -= 628.3185f;

		for(int b = 0; b < Bands; ++b) {
			float target = 0.0f;
			if(playing) {
				if(spectrumBands16 != nullptr) {
					target = std::clamp(spectrumBands16[b], 0.0f, 1.0f);
				} else {
					const float fb = (float)b;
					const float wave1 = 0.5f + 0.5f * std::sin(phase * 1.9f + fb * 0.55f);
					const float wave2 = 0.5f + 0.5f * std::cos(phase * 3.1f - fb * 0.90f);
					const float tilt = 1.0f - 0.35f * (fb / (float)(Bands - 1));
					target = std::clamp((0.25f + 0.50f * wave1 + 0.25f * wave2) * tilt, 0.0f, 1.0f);
				}
			}

			const float litRows = target * (float)Rows;
			if(litRows > peakRow[b]) {
				peakRow[b] = litRows;
			} else {
				peakRow[b] = std::max(0.0f, peakRow[b] - dt * 4.5f);
			}

			for(int r = 0; r < Rows; ++r) {
				const bool lit = ((float)r + 0.25f) < litRows;
				if(lit) {
					dots[b][r] = std::min(1.0f, dots[b][r] + dt * 18.0f);
				} else {
					// Slow exponential-feel decay gives authentic 2000s LCD blur trail
					dots[b][r] = std::max(0.0f, dots[b][r] - dt * 2.8f);
				}
			}

			if(playing && peakRow[b] > 0.35f) {
				const int pr = std::clamp((int)std::floor(peakRow[b] - 0.1f), 0, Rows - 1);
				dots[b][pr] = std::max(dots[b][pr], 0.85f);
			}
		}
	}
};

} // namespace QuestPortableAudioCore
