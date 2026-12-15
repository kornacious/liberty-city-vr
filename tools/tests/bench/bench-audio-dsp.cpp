#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

#include "QuestAudioDsp.h"
#include "QuestHrtf.h"

// Audio DSP CPU-budget micro-benchmark: measures 16 simultaneous 144-tap KEMAR
// HRTF voices + 1-pole occlusion LPF + 4-line stereo FDN room reverb + soft-knee
// limiter + stereo sub-bass detector over 48,000 samples (1.0 second of audio).
int main()
{
	constexpr int kVoices = 16;
	constexpr int kSampleRate = 48000;
	constexpr int kBlock = 192; // 4 ms Quest AAudio burst
	constexpr int kBlocks = kSampleRate / kBlock; // 250 bursts = 1.0 s audio

	std::vector<QuestHrtf::Filter> filters(kVoices);
	std::vector<QuestHrtf::History> histories(kVoices);
	std::vector<QuestAudioDsp::OnePoleLowPass> lpfs(kVoices);

	for(int v = 0; v < kVoices; ++v){
		const float ang = float(v) * 6.2831853f / float(kVoices);
		QuestHrtf::Build(filters[size_t(v)], std::sin(ang) * 4.0f, std::cos(ang) * 4.0f, 0.2f, true, false);
		histories[size_t(v)].Reset(1, filters[size_t(v)]);
	}

	QuestAudioDsp::StereoFdnReverb reverb;
	const float room[5] = { 4.0f, 4.0f, 5.0f, 5.0f, 3.5f };
	reverb.ConfigureFromProbe(room);
	QuestAudioDsp::SubBassHapticDetector subBass;

	std::vector<float> src(kBlock);
	for(int i = 0; i < kBlock; ++i)
		src[size_t(i)] = std::sin(6.2831853f * 440.0f * float(i) / float(kSampleRate)) * 4000.0f;

	std::vector<int32_t> mix(kBlock * 2, 0);
	volatile int64_t sink = 0;

	const auto t0 = std::chrono::steady_clock::now();
	for(int b = 0; b < kBlocks; ++b){
		std::fill(mix.begin(), mix.end(), 0);
		for(int v = 0; v < kVoices; ++v){
			auto &h = histories[size_t(v)];
			const auto &f = filters[size_t(v)];
			auto &lpf = lpfs[size_t(v)];
			for(int i = 0; i < kBlock; ++i){
				const float s = lpf.Process(src[size_t(i)], 0.35f);
				float l = 0.0f, r = 0.0f;
				h.Process(s, f, l, r);
				mix[size_t(i) * 2u] += int32_t(l);
				mix[size_t(i) * 2u + 1u] += int32_t(r);
			}
		}
		for(int i = 0; i < kBlock; ++i){
			float wl = 0.0f, wr = 0.0f;
			reverb.Process(float(mix[size_t(i) * 2u]), float(mix[size_t(i) * 2u + 1u]), wl, wr);
			const int16_t ol = QuestAudioDsp::SoftClipSample(mix[size_t(i) * 2u] + int32_t(wl));
			const int16_t orr = QuestAudioDsp::SoftClipSample(mix[size_t(i) * 2u + 1u] + int32_t(wr));
			const auto sub = subBass.ProcessStereo(float(ol) / 32768.0f, float(orr) / 32768.0f);
			sink += ol + orr + int64_t(sub.left * 100.0f);
		}
	}
	const auto t1 = std::chrono::steady_clock::now();
	const double elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
	const double cpuPct = (elapsedMs / 1000.0) * 100.0;
	std::printf("bench-audio-dsp: 16 HRTF voices + FDN reverb + softclip + sub-bass (1.0s @ 48kHz): %.2f ms (%.2f%% RT budget, sink=%lld)\n",
		elapsedMs, cpuPct, (long long)sink);
	// Must stay well within real-time budget (< 80% even under debug/ASan CI runners).
	return elapsedMs < 800.0 ? 0 : 1;
}
