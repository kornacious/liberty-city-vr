#include "common.h"
#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))
#include "QuestPortableAudio.h"
#include "QuestRadioStream.h"
#include "ModelSets.h"
#include "platform_android.h"
#include "MusicManager.h"
#include "AudioManager.h"
#include "sampman.h"
#include "Frontend.h"
#include "CutsceneMgr.h"
#include "Timer.h"
#include "PlayerPed.h"
#include "Vehicle.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

extern CVehicle *FindPlayerVehicle(void);

namespace QuestPortableAudio {
namespace {

constexpr int kPortableStream = 3;

const char *kStationNames[StationCount] = {
	"HEAD RADIO",
	"DOUBLE CLEF",
	"K-JAH",
	"RISE FM",
	"LIPS 106",
	"GAME FM",
	"MSX FM",
	"FLASHBACK",
	"CHATTERBOX"
};

const char *kStationFiles[StationCount] = {
	"AUDIO\\HEAD.WAV",
	"AUDIO\\CLASS.WAV",
	"AUDIO\\KJAH.WAV",
	"AUDIO\\RISE.WAV",
	"AUDIO\\LIPS.WAV",
	"AUDIO\\GAME.WAV",
	"AUDIO\\MSX.WAV",
	"AUDIO\\FLASH.WAV",
	"AUDIO\\CHAT.WAV"
};

bool gSettingsLoaded = false;
int gVolumePercent = 75;
bool gShuffle = false;
int gSelectedMp3Track = 0;
uint32_t gShuffleSeed = 0x13572468u;
std::string gNowPlayingTitle = "STOPPED";
std::vector<QuestMusic::TrackInfo> gTracks;
QuestPortableAudioCore::HandoffState gHandoff;
QuestPortableAudioCore::LcdVisualizer gVisualizer;
bool gStreamLoaded = false;
bool gLastShouldPlay = false;

std::string SettingsPath() {
	return ".\\vr_settings.ini";
}

void LoadSettings() {
	if(gSettingsLoaded) return;
	gSettingsLoaded = true;
	gVolumePercent = std::clamp((int)GetPrivateProfileIntA("LovePad", "PortableVolume", 75, SettingsPath().c_str()), 0, 100);
}

void SaveSettings() {
	char buf[16];
	std::snprintf(buf, sizeof(buf), "%d", gVolumePercent);
	WritePrivateProfileStringA("LovePad", "PortableVolume", buf, SettingsPath().c_str());
}

void ApplyVolume() {
	LoadSettings();
	const float gain = (float)gVolumePercent / 100.0f;
	platform::audioSetStreamVolume(kPortableStream, gain, gain);
}

bool ResolveRadioPath(int station, char *out, size_t cap) {
	if(station < 0 || station >= StationCount) return false;
	if(ModelSets::GetOriginalXboxAudioPath(kStationFiles[station], out, cap))
		return true;
	return QuestResolveRadioStream(out, cap, kStationFiles[station], true,
	                               platform::resolveGamePathCaseInsensitive);
}

bool StartRadioStream(int station) {
	if(station < 0 || station >= StationCount) return false;
	char path[768] = {};
	if(!ResolveRadioPath(station, path, sizeof(path))) {
		gNowPlayingTitle = std::string(kStationNames[station]) + " (UNAVAILABLE)";
		gStreamLoaded = false;
		return false;
	}
	uint32_t durationMs = SampleManager.GetStreamedFileLength((uint8)station);
	if(durationMs == 0) durationMs = platform::audioProbeDuration(path);
	int startMs = 0;
	if(durationMs > 1000) {
		startMs = (int)((CTimer::GetTimeInMilliseconds() + (uint32_t)station * 37123u) % durationMs);
	}
	const bool autoStart = !gHandoff.pausedByCarRadio && !gHandoff.pausedBySystem;
	if(!platform::audioLoadStream(kPortableStream, path, startMs, true, autoStart)) {
		gNowPlayingTitle = std::string(kStationNames[station]) + " (LOAD ERROR)";
		gStreamLoaded = false;
		return false;
	}
	gStreamLoaded = true;
	gLastShouldPlay = autoStart;
	ApplyVolume();
	gNowPlayingTitle = kStationNames[station];
	return true;
}

bool StartMp3Stream(int index) {
	RefreshTracks();
	if(gTracks.empty()) {
		gStreamLoaded = false;
		gNowPlayingTitle = "NO MP3 TRACKS";
		return false;
	}
	const int count = (int)gTracks.size();
	index = ((index % count) + count) % count;
	for(int tried = 0; tried < count; ++tried) {
		const int candidate = (index + tried) % count;
		if(gTracks[candidate].failed) continue;
		const bool autoStart = !gHandoff.pausedByCarRadio && !gHandoff.pausedBySystem;
		if(platform::audioLoadStream(kPortableStream, gTracks[candidate].path.c_str(), 0, false, autoStart)) {
			gSelectedMp3Track = candidate;
			gStreamLoaded = true;
			gLastShouldPlay = autoStart;
			ApplyVolume();
			gNowPlayingTitle = gTracks[candidate].title;
			return true;
		}
		gTracks[candidate].failed = true;
	}
	gStreamLoaded = false;
	gNowPlayingTitle = "NO PLAYABLE MP3";
	return false;
}

int NextRandomTrackIndex(int count, int current) {
	if(count <= 1) return 0;
	gShuffleSeed = gShuffleSeed * 1664525u + 1013904223u;
	int pick = (int)((gShuffleSeed >> 16) % (uint32_t)(count - 1));
	if(pick >= current) ++pick;
	return pick;
}

void QueryCarRadioState(bool &inCarOut, bool &carRadioOnOut) {
	CVehicle *veh = FindPlayerVehicle();
	inCarOut = MusicManager.IsInitialised() && MusicManager.PlayerInCar() && veh != nil;
	if(!inCarOut) {
		carRadioOnOut = false;
		return;
	}
	const bool usesPoliceRadio = MusicManager.UsesPoliceRadio(veh) != FALSE;
	const uint8 carStation = MusicManager.GetRadioInCar();
	carRadioOnOut = QuestPortableAudioCore::IsCarMusicRadioActive(
		inCarOut, usesPoliceRadio, (int)carStation, (int)NUM_RADIOS);
}

} // namespace

const char *StationName(int station) {
	if(station < 0 || station >= StationCount) return "RADIO";
	return kStationNames[station];
}

void RefreshTracks() {
	gTracks = QuestMusic::GetTracks();
	if(!gTracks.empty()) {
		gSelectedMp3Track = std::clamp(gSelectedMp3Track, 0, (int)gTracks.size() - 1);
	} else {
		gSelectedMp3Track = 0;
	}
}

const std::vector<QuestMusic::TrackInfo> &Tracks() {
	return gTracks;
}

void PlayRadio(int station) {
	LoadSettings();
	station = std::clamp(station, 0, StationCount - 1);
	gHandoff.source = QuestPortableAudioCore::SourceRadio;
	gHandoff.radioStation = station;
	gHandoff.userPlaying = true;
	// Re-evaluate car radio state immediately before starting stream
	bool inCar = false, carRadioOn = false;
	QueryCarRadioState(inCar, carRadioOn);
	const bool sysPaused = CTimer::GetIsPaused() || FrontEndMenuManager.m_bMenuActive ||
	                       CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing();
	gHandoff.Update(inCar, carRadioOn, sysPaused);
	StartRadioStream(station);
}

void PlayMp3Track(int trackIndex) {
	LoadSettings();
	RefreshTracks();
	gHandoff.source = QuestPortableAudioCore::SourceMp3;
	gHandoff.userPlaying = true;
	bool inCar = false, carRadioOn = false;
	QueryCarRadioState(inCar, carRadioOn);
	const bool sysPaused = CTimer::GetIsPaused() || FrontEndMenuManager.m_bMenuActive ||
	                       CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing();
	gHandoff.Update(inCar, carRadioOn, sysPaused);
	if(!StartMp3Stream(trackIndex)) {
		gHandoff.userPlaying = false;
	}
}

void TogglePlayPause() {
	LoadSettings();
	if(gHandoff.userPlaying) {
		gHandoff.userPlaying = false;
		if(gStreamLoaded) {
			platform::audioPauseStream(kPortableStream, true);
		}
		gLastShouldPlay = false;
	} else {
		if(gHandoff.source == QuestPortableAudioCore::SourceNone) {
			RefreshTracks();
			if(!gTracks.empty()) {
				PlayMp3Track(gSelectedMp3Track);
			} else {
				PlayRadio(gHandoff.radioStation);
			}
			return;
		}
		gHandoff.userPlaying = true;
		if(!gStreamLoaded) {
			if(gHandoff.source == QuestPortableAudioCore::SourceRadio) {
				StartRadioStream(gHandoff.radioStation);
			} else {
				StartMp3Stream(gSelectedMp3Track);
			}
		}
	}
}

void Stop() {
	gHandoff.userPlaying = false;
	gHandoff.pausedByCarRadio = false;
	gHandoff.streamPlaying = false;
	gLastShouldPlay = false;
	if(gStreamLoaded) {
		platform::audioStopStream(kPortableStream);
		gStreamLoaded = false;
	}
	gNowPlayingTitle = "STOPPED";
	gVisualizer.Clear();
}

void SkipTrack(int direction) {
	RefreshTracks();
	if(gTracks.empty()) return;
	const int count = (int)gTracks.size();
	int next = gSelectedMp3Track;
	if(gShuffle && count > 1) {
		next = NextRandomTrackIndex(count, gSelectedMp3Track);
	} else {
		next = ((gSelectedMp3Track + (direction < 0 ? -1 : 1)) % count + count) % count;
	}
	PlayMp3Track(next);
}

void ToggleShuffle() {
	gShuffle = !gShuffle;
}

bool IsShuffle() {
	return gShuffle;
}

void SetVolume(int percent0to100) {
	LoadSettings();
	gVolumePercent = std::clamp(percent0to100, 0, 100);
	SaveSettings();
	ApplyVolume();
}

int GetVolume() {
	LoadSettings();
	return gVolumePercent;
}

bool IsPlaying() {
	return gHandoff.userPlaying;
}

bool IsAudible() {
	return gHandoff.streamPlaying && gStreamLoaded;
}

bool IsPausedByCarRadio() {
	return gHandoff.pausedByCarRadio;
}

int ActiveSource() {
	return (int)gHandoff.source;
}

int ActiveRadioStation() {
	return gHandoff.radioStation;
}

int ActiveMp3TrackIndex() {
	return gSelectedMp3Track;
}

const char *NowPlayingTitle() {
	return gNowPlayingTitle.c_str();
}

float TrackProgress() {
	if(!gStreamLoaded || gHandoff.source != QuestPortableAudioCore::SourceMp3) return -1.0f;
	const int dur = platform::audioGetStreamDuration(kPortableStream);
	if(dur <= 0) return -1.0f;
	const int pos = platform::audioGetStreamPosition(kPortableStream);
	return std::clamp((float)pos / (float)dur, 0.0f, 1.0f);
}

const QuestPortableAudioCore::LcdVisualizer &Visualizer() {
	return gVisualizer;
}

void Service(float dt) {
	LoadSettings();
	if(gTracks.empty()) RefreshTracks();

	bool inCar = false, carRadioOn = false;
	QueryCarRadioState(inCar, carRadioOn);
	const bool sysPaused = CTimer::GetIsPaused() || FrontEndMenuManager.m_bMenuActive ||
	                       CCutsceneMgr::IsRunning() || CCutsceneMgr::IsCutsceneProcessing();
	const auto res = gHandoff.Update(inCar, carRadioOn, sysPaused);
	if(gStreamLoaded && res.shouldPlay != gLastShouldPlay) {
		platform::audioPauseStream(kPortableStream, !res.shouldPlay);
		if(res.shouldPlay) ApplyVolume();
		gLastShouldPlay = res.shouldPlay;
	}

	// Auto-advance MP3 when current track ends naturally
	if(res.shouldPlay && gStreamLoaded && gHandoff.source == QuestPortableAudioCore::SourceMp3) {
		if(!platform::audioIsStreamPlaying(kPortableStream)) {
			const int next = gShuffle ? NextRandomTrackIndex((int)gTracks.size(), gSelectedMp3Track)
			                          : (gSelectedMp3Track + 1);
			if(!StartMp3Stream(next)) {
				gHandoff.userPlaying = false;
				gHandoff.streamPlaying = false;
				gLastShouldPlay = false;
			}
		}
	}

	float bands[16] = {};
	const bool hasSpec = res.shouldPlay && platform::audioGetStreamSpectrum(kPortableStream, bands);
	gVisualizer.Update(dt, res.shouldPlay, hasSpec ? bands : nullptr);
}

void Shutdown() {
	Stop();
}

} // namespace QuestPortableAudio
#endif
