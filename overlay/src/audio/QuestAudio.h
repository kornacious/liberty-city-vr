#pragma once

class CVector;

namespace QuestAudio {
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
// Global closed-cabin state: applies subtle low-pass muffling to exterior 3D sounds (> 1.8m).
void SetCabinOcclusion(bool closedCabin);
// Diegetic 3D dashboard car radio stereo balance (opt-in via DashboardRadio3D=1 in vr_settings.ini).
void SetDashboardRadio3DEnabled(bool enabled);
bool IsDashboardRadio3DEnabled();
void SetDashboardRadioBalance(float leftGain, float rightGain);
}
