#pragma once

#include <cstdint>

class CVector;

namespace QuestAudio {
// Optional real-time stereo 48 kHz voice chat mixer callback (mixed before master limiter).
using VoiceMixCallback = void (*)(int32_t *stereoMix48k, int32_t numFrames);
void SetVoiceMixCallback(VoiceMixCallback callback);
// Game-thread listener snapshot, refreshed before servicing audio, without
// replacing the game camera used by simulation and visibility.
void UpdateListener();
const CVector &ListenerPosition();
void TranslateEntity(const CVector &world, CVector &local);
// World positions use the game's LEFT-positive listener coordinate system.
// Synthetic frontend positions encode stereo pan directly and bypass HRTFs.
void SetChannel2D(unsigned int channel, bool is2D);
// Per-channel acoustic occlusion [0.0 = clear, 1.0 = muffled/occluded].
void SetChannelOcclusion(unsigned int channel, float occlusion);
// Global closed-cabin occlusion: continuous [0.0 = open/exterior .. 0.62 = sealed cabin]
// or legacy bool overload (0.58 vs 0.0). Accounts for doors, ajar swing, and broken windscreen.
void SetCabinOcclusion(bool closedCabin);
void SetCabinOcclusionAmount(float occlusionAmount);
// Directional emitter cone in listener-local space (LEFT-positive X, forward Y, up Z).
// innerDeg/outerDeg in degrees; outerGain in [0.15, 1.0]. Pass outerDeg <= 0 to disable.
void SetChannelCone(unsigned int channel, const float localDir[3],
                    float innerDeg, float outerDeg, float outerGain);
// Publishes latest OpenXR head orientation (play-space quaternion x,y,z,w) into
// the wait-free RT audio pose ring for ~2-4 ms HRTF head-turn tracking.
void PublishRtHeadOrientation(const float playQuat[4], long long timeNs = 0);
// Snapshots the current RT head orientation as the base frame for the game-thread
// listener update so the audio thread can apply exact head-turn deltas between ticks.
// LatchListenerBaseOrientation captures the base orientation at the start of audio
// servicing (clearing it when not in first-person XR view) and CommitListenerBaseOrientation
// publishes it to the RT thread only after all channel 3D positions & HRTF filters update.
void LatchListenerBaseOrientation(bool firstPerson);
void CommitListenerBaseOrientation();
void MarkListenerBaseOrientation();
// Dynamic 5-ray acoustic reflection distances (+Y, -Y, -X, +X, +Z in metres)
// driving the native stereo 4-line FDN room reverb bus.
void SetRoomReverbProbe(const float distances[5]);
// Consumes the peak <120 Hz sub-bass audio-haptic impulse [0.0, 1.0] since last query.
float ConsumeSubBassHapticLevel();
// Stereo L/R localized sub-bass audio haptics with estimated dominant bass frequency (Hz).
void ConsumeSubBassHapticStereo(float *outLeft, float *outRight, float *outFreqHz);
// Diegetic 3D car radio (HRTF dashboard speakers inside vehicle, muffled exterior
// spatial car radio when standing near an idling / open-door vehicle).
void SetDashboardRadio3DEnabled(bool enabled);
bool IsDashboardRadio3DEnabled();
void SetDashboardRadioBalance(float leftGain, float rightGain);
void SetSpatialRadioPose(bool active, const float localPos[3], float occlusion, float distanceGain,
                         const float localDashRight[3] = nullptr);
}
