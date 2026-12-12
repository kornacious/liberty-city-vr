#include "NativeStreamMixer.h"
#include "QuestAudioDsp.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace NativeStreamMixer;

static void check(bool ok, const char *msg)
{
	if(!ok){
		std::fprintf(stderr, "FAIL: %s\n", msg);
		std::exit(1);
	}
}

static void appendLe16(std::vector<uint8_t> &buf, uint16_t v)
{
	buf.push_back(uint8_t(v & 0xFF));
	buf.push_back(uint8_t((v >> 8) & 0xFF));
}

static void appendLe32(std::vector<uint8_t> &buf, uint32_t v)
{
	buf.push_back(uint8_t(v & 0xFF));
	buf.push_back(uint8_t((v >> 8) & 0xFF));
	buf.push_back(uint8_t((v >> 16) & 0xFF));
	buf.push_back(uint8_t((v >> 24) & 0xFF));
}

static std::vector<uint8_t> buildPcmWav(uint32_t rate, uint16_t channels, const std::vector<int16_t> &pcm)
{
	const uint32_t dataBytes = uint32_t(pcm.size() * 2u);
	std::vector<uint8_t> wav;
	wav.reserve(44 + dataBytes);
	wav.insert(wav.end(), { 'R', 'I', 'F', 'F' });
	appendLe32(wav, 36u + dataBytes);
	wav.insert(wav.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
	appendLe32(wav, 16);
	appendLe16(wav, 1); // PCM
	appendLe16(wav, channels);
	appendLe32(wav, rate);
	appendLe32(wav, rate * channels * 2u);
	appendLe16(wav, uint16_t(channels * 2u));
	appendLe16(wav, 16);
	wav.insert(wav.end(), { 'd', 'a', 't', 'a' });
	appendLe32(wav, dataBytes);
	for(int16_t s : pcm)
		appendLe16(wav, uint16_t(s));
	return wav;
}

static std::vector<uint8_t> buildMonoImaAdpcmWav(uint32_t rate, int16_t initialPred, uint8_t stepIdx, const std::vector<uint8_t> &nibbleBytes)
{
	const uint16_t blockAlign = uint16_t(4u + nibbleBytes.size());
	const uint16_t samplesPerBlock = uint16_t(1u + nibbleBytes.size() * 2u);
	const uint32_t dataBytes = blockAlign;
	std::vector<uint8_t> wav;
	wav.insert(wav.end(), { 'R', 'I', 'F', 'F' });
	appendLe32(wav, 40u + dataBytes);
	wav.insert(wav.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
	appendLe32(wav, 20);
	appendLe16(wav, 0x0011); // IMA ADPCM
	appendLe16(wav, 1);      // mono
	appendLe32(wav, rate);
	appendLe32(wav, rate / 2u);
	appendLe16(wav, blockAlign);
	appendLe16(wav, 4);
	appendLe16(wav, 2);
	appendLe16(wav, samplesPerBlock);
	wav.insert(wav.end(), { 'd', 'a', 't', 'a' });
	appendLe32(wav, dataBytes);
	appendLe16(wav, uint16_t(initialPred));
	wav.push_back(stepIdx);
	wav.push_back(0);
	wav.insert(wav.end(), nibbleBytes.begin(), nibbleBytes.end());
	return wav;
}

int main()
{
	// 1. In-memory XOR-0x22 .adf decryption (zero temporary file creation).
	{
		const char *path = "test_native_radio.adf";
		const uint8_t plain[8] = { 0xFF, 0xFB, 0x90, 0x64, 'L', 'C', 'V', 'R' };
		uint8_t enc[8];
		for(int i = 0; i < 8; ++i) enc[i] = plain[i] ^ 0x22u;
		std::FILE *fp = std::fopen(path, "wb");
		check(fp != nullptr, "open synthetic .adf");
		std::fwrite(enc, 1, sizeof(enc), fp);
		std::fclose(fp);

		AdfFileSource src;
		check(src.Open(path), "AdfFileSource::Open");
		check(src.IsEncrypted() && src.Size() == 8, "AdfFileSource detects .adf encryption and size");
		uint8_t out[8] = {};
		check(src.ReadAt(0, out, 8) == 8, "AdfFileSource::ReadAt full");
		check(std::memcmp(out, plain, 8) == 0, "AdfFileSource decrypts XOR-0x22 in memory");
		uint8_t tail[4] = {};
		check(src.ReadAt(4, tail, 4) == 4 && std::memcmp(tail, plain + 4, 4) == 0,
		      "AdfFileSource random-access seek read");
		src.Close();
		std::remove(path);
	}

	// 2. Pure C++ PCM WAV decoding + 22050 Hz -> 48000 Hz stereo resampling.
	{
		std::vector<int16_t> pcm(22050, 0); // 1.0s mono @ 22050 Hz
		for(size_t i = 0; i < pcm.size(); ++i)
			pcm[i] = int16_t(16000.0 * std::sin(6.28318530718 * 1000.0 * double(i) / 22050.0));
		const auto wavBytes = buildPcmWav(22050, 1, pcm);
		WavDecoder dec;
		check(dec.OpenMemory(wavBytes.data(), wavBytes.size()), "WavDecoder opens 22050Hz mono PCM");
		check(dec.DurationMs() == 1000 && dec.SampleRate() == 22050 && dec.Channels() == 1,
		      "WavDecoder metadata matches 1.0s mono 22050Hz");

		std::vector<float> chunk;
		size_t totalOutFrames = 0;
		while(dec.ReadNextChunk(chunk, 1024))
			totalOutFrames += chunk.size() / 2u;
		check(totalOutFrames >= 47900 && totalOutFrames <= 48100,
		      "22050Hz -> 48000Hz resampler produces ~48000 stereo frames");
	}

	// 3. Pure C++ IMA-ADPCM (0x0011) WAV decoding (zero temp WAV files).
	{
		std::vector<uint8_t> nibbles(32, 0x22);
		const auto imaWav = buildMonoImaAdpcmWav(22050, 1200, 10, nibbles);
		WavDecoder dec;
		check(dec.OpenMemory(imaWav.data(), imaWav.size()), "WavDecoder opens IMA-ADPCM 0x0011");
		check(dec.TotalFrames() == 65, "IMA-ADPCM block decodes exact sample count");
		std::vector<float> out;
		check(dec.ReadNextChunk(out, 256) && !out.empty(), "IMA-ADPCM yields resampled stereo audio");
	}

	// 4. Unified bus mixing, smooth dialogue ducking, mono mode, and 16-band spectrum.
	{
		Engine engine;
		engine.ResetAll();
		std::atomic<bool> neverStop{false};

		// Slot 0: 1 kHz sine wave car radio at full scale 0.5
		engine.Slot(0).Prepare(0, 60000, true, false);
		engine.SetVolume(0, 1.0f, 1.0f);
		std::vector<float> radioTone(4096 * 2u);
		for(size_t i = 0; i < 4096; ++i){
			const float s = 0.5f * std::sin(6.2831853f * 1000.0f * float(i) / 48000.0f);
			radioTone[i * 2u] = s;
			radioTone[i * 2u + 1u] = s;
		}
		check(engine.Slot(0).PushFrames(radioTone.data(), 4096, neverStop), "push radio frames");

		std::vector<int32_t> mix(1024 * 2u, 0);
		engine.MixIntoBus(mix.data(), 1024, false);
		check(engine.PositionMs(0) >= 20 && engine.PositionMs(0) <= 22, "position tracks ~21ms @ 1024 frames");

		// 16-band Goertzel spectrum should peak in the ~1 kHz band (bands 6..9) and stay low at 65 Hz (band 0).
		float bands[16] = {};
		check(engine.GetSpectrum(0, bands), "GetSpectrum returns active 16-band spectrum");
		float midPeak = 0.0f;
		for(int b = 6; b <= 9; ++b) midPeak = std::max(midPeak, bands[b]);
		check(midPeak > 0.4f && bands[0] < midPeak * 0.25f, "1 kHz tone peaks in mid-frequency EQ bands");

		// Activate mission dialogue on slot 1: radio (slot 0) must smoothly duck toward 0.45.
		engine.Slot(1).Prepare(0, 5000, false, false);
		std::vector<float> dlg(4096 * 2u, 0.1f);
		check(engine.Slot(1).PushFrames(dlg.data(), 4096, neverStop), "push dialogue frames");
		const float gainBefore = engine.CurrentDialogueDuckGain();
		for(int blk = 0; blk < 20; ++blk){
			std::fill(mix.begin(), mix.end(), 0);
			engine.MixIntoBus(mix.data(), 128, false);
		}
		const float gainDucked = engine.CurrentDialogueDuckGain();
		check(gainDucked < gainBefore && gainDucked < 0.60f && gainDucked >= 0.44f,
		      "active dialogue on slot 1 smoothly ducks radio/LovePad gain");

		// Stop dialogue and confirm duck gain smoothly recovers.
		engine.Slot(1).Deactivate();
		for(int blk = 0; blk < 40; ++blk){
			std::fill(mix.begin(), mix.end(), 0);
			engine.MixIntoBus(mix.data(), 64, false);
		}
		check(engine.CurrentDialogueDuckGain() > gainDucked + 0.15f,
		      "stopping dialogue smoothly releases radio ducking");
	}

	std::printf("PASS test-native-stream-mixer\n");
	return 0;
}
