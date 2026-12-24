#pragma once
#include <cstdint>
namespace NativeAudioOutput {
using Callback = int32_t (*)(void *user, void *stereoInt16, int32_t frames);
// Both adapters deliver interleaved 48 kHz stereo PCM to the existing HRTF mixer.
bool Open(Callback callback, void *user);
void Close();

// Optional 16 kHz mono PCM16 microphone capture for multiplayer voice chat
// (AAudio VOICE_COMMUNICATION on Android Quest/Pico; SDL3 recording stream on PCVR).
bool StartMicCapture();
void StopMicCapture();
bool IsMicCaptureActive();
bool PopMicFrame16k(int16_t outSamples[320]);
}
