#include "../../../overlay/src/audio/QuestPortableAudioCore.h"
#include <cassert>
#include <cstdio>

using namespace QuestPortableAudioCore;

int main() {
	// 1. Car-radio handoff state machine
	{
		HandoffState s;
		s.source = SourceRadio;
		s.radioStation = 3; // MSX FM
		s.userPlaying = true;

		// On foot -> plays normally
		auto r = s.Update(/*inVehicle=*/false, /*carRadioActive=*/false, /*systemPaused=*/false);
		assert(r.shouldPlay && !r.pausedByCar && r.changed);

		// Enter vehicle with car radio OFF -> portable stays playing
		r = s.Update(true, false, false);
		assert(r.shouldPlay && !r.pausedByCar && !r.changed);

		// Turn car radio ON (or custom soundtracks) -> portable pauses, station intact
		r = s.Update(true, true, false);
		assert(!r.shouldPlay && r.pausedByCar && r.changed);
		assert(s.radioStation == 3);
		assert(s.source == SourceRadio);

		// Turn car radio OFF while still driving -> portable resumes
		r = s.Update(true, false, false);
		assert(r.shouldPlay && !r.pausedByCar && r.changed);

		// Turn car radio back ON, then exit car -> portable resumes
		r = s.Update(true, true, false);
		assert(!r.shouldPlay && r.pausedByCar);
		r = s.Update(false, false, false);
		assert(r.shouldPlay && !r.pausedByCar && r.changed);

		// System pause / cutscene suspends portable cleanly and resumes without losing pausedByCar
		r = s.Update(true, true, true);
		assert(!r.shouldPlay && r.pausedByCar);
		r = s.Update(true, true, false);
		assert(!r.shouldPlay && r.pausedByCar);
		r = s.Update(false, false, true);
		assert(!r.shouldPlay && !r.pausedByCar);
		r = s.Update(false, false, false);
		assert(r.shouldPlay && !r.pausedByCar);

		// User explicitly stopped -> never auto-resumes on vehicle exit
		s.userPlaying = false;
		r = s.Update(true, true, false);
		assert(!r.shouldPlay && !r.pausedByCar);
		r = s.Update(false, false, false);
		assert(!r.shouldPlay && !r.pausedByCar);
	}

	// 2. 2000s STN LCD 16x10 dot-matrix visualizer physics (rise + persistence decay)
	{
		LcdVisualizer vis;
		float bands[LcdVisualizer::Bands] = {};
		for(int b = 0; b < LcdVisualizer::Bands; ++b)
			bands[b] = (b % 2 == 0) ? 0.9f : 0.4f;

		// Ramp up over several frames
		for(int f = 0; f < 10; ++f)
			vis.Update(0.016f, true, bands);

		assert(vis.dots[0][8] > 0.7f);
		assert(vis.dots[1][2] > 0.7f);

		// Stop playback: passive-matrix LCD persistence must keep dots > 0 for several frames
		for(int f = 0; f < 6; ++f)
			vis.Update(0.016f, false, nullptr);
		assert(vis.dots[0][8] > 0.2f);

		// Eventually decays cleanly to zero
		for(int f = 0; f < 140; ++f)
			vis.Update(0.016f, false, nullptr);
		assert(vis.dots[0][8] == 0.0f);
		assert(vis.peakRow[0] == 0.0f);

		// Synthesized fallback when spectrum pointer is null
		for(int f = 0; f < 8; ++f)
			vis.Update(0.016f, true, nullptr);
		bool anyLit = false;
		for(int b = 0; b < LcdVisualizer::Bands; ++b)
			if(vis.dots[b][0] > 0.1f) anyLit = true;
		assert(anyLit);
	}

	// 3. Special / non-music vehicles never mute portable audio
	{
		constexpr int kNumRadios = 10;   // HEAD_RADIO..USERTRACK
		constexpr int kPoliceRadio = 10; // POLICE_RADIO
		constexpr int kRadioOff = 11;    // RADIO_OFF
		constexpr int kNoTrack = 255;    // NO_TRACK

		// Normal car with music station (0..8) or custom soundtracks (9) pauses portable audio
		assert(IsCarMusicRadioActive(true, false, 0, kNumRadios));
		assert(IsCarMusicRadioActive(true, false, 9, kNumRadios));

		// Normal car with RADIO_OFF or NO_TRACK keeps portable audio playing
		assert(!IsCarMusicRadioActive(true, false, kRadioOff, kNumRadios));
		assert(!IsCarMusicRadioActive(true, false, kNoTrack, kNumRadios));

		// Police/FBI/Enforcer/Rhino/Barracks: keep portable audio playing (dispatcher plays on stream 0)
		assert(!IsCarMusicRadioActive(true, true, kPoliceRadio, kNumRadios));
		assert(!IsCarMusicRadioActive(true, true, 0, kNumRadios)); // even if stale frontend station

		// Ambulance/Firetruck/Mr. Whoopee/boats/train (PlayerInCar == false)
		assert(!IsCarMusicRadioActive(false, false, 0, kNumRadios));
		assert(!IsCarMusicRadioActive(false, true, kPoliceRadio, kNumRadios));

		HandoffState s;
		s.source = SourceMp3;
		s.userPlaying = true;

		// Enter police car: portable audio continues playing alongside police dispatcher audio
		auto r = s.Update(true, IsCarMusicRadioActive(true, true, kPoliceRadio, kNumRadios), false);
		assert(r.shouldPlay && !r.pausedByCar);

		// Enter normal car with radio on -> pauses portable; switch to firetruck/ambulance -> resumes
		r = s.Update(true, IsCarMusicRadioActive(true, false, 3, kNumRadios), false);
		assert(!r.shouldPlay && r.pausedByCar);
		r = s.Update(false, IsCarMusicRadioActive(false, false, 0, kNumRadios), false);
		assert(r.shouldPlay && !r.pausedByCar);
	}

	std::printf("test-portable-audio: ALL PASSED\n");
	return 0;
}
