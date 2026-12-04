#pragma once
#include "QuestMusic.h"
#include "QuestPortableAudioCore.h"
#include <vector>

namespace QuestPortableAudio {

constexpr int StationCount = 9;

const char *StationName(int station);
void Service(float dt);
void Shutdown();

void PlayRadio(int station);
void PlayMp3Track(int trackIndex);
void TogglePlayPause();
void Stop();
void SkipTrack(int direction);
void ToggleShuffle();
bool IsShuffle();

void SetVolume(int percent0to100);
int GetVolume();

bool IsPlaying();
bool IsAudible();
bool IsPausedByCarRadio();
int ActiveSource();
int ActiveRadioStation();
int ActiveMp3TrackIndex();
const char *NowPlayingTitle();
float TrackProgress();

const QuestPortableAudioCore::LcdVisualizer &Visualizer();
void RefreshTracks();
const std::vector<QuestMusic::TrackInfo> &Tracks();

} // namespace QuestPortableAudio
