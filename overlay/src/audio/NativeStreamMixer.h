#pragma once
#ifndef LIBERTYVR_NATIVE_STREAM_MIXER_H
#define LIBERTYVR_NATIVE_STREAM_MIXER_H

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

// Portable C++17 native audio stream mixer for Android (AAudio) and host tests.
// Replaces Java MediaPlayer temp-file writes and JNI playback overhead with:
//   - Lock-free SPSC 48 kHz stereo float ring buffers mixed directly into the
//     AAudio 32-bit stereo bus alongside HRTF SFX (sharing the single soft-knee
//     master limiter and sub-bass haptic detector).
//   - In-memory XOR-0x22 .adf radio decryption (zero temporary .mp3 files).
//   - Built-in pure-C++ PCM and IMA-ADPCM (0x0011) WAV decoding (zero temporary
//     .wav files on flash storage).
//   - Smooth per-block mission-dialogue ducking for car radio (slot 0) and
//     LovePad portable player (slot 3) while dialogue (slot 1) is active.
//   - 512-sample Hann-windowed 16-band Goertzel spectrum capture for the
//     in-car VR Radio Board equalizer on standalone Quest/Pico headsets.
namespace NativeStreamMixer {

static constexpr uint32_t kOutputRate = 48000;
static constexpr uint32_t kRingCapacity = 32768; // ~682 ms @ 48 kHz
static constexpr uint32_t kVisSize = 512;
static constexpr int kSlotCount = 4;

inline const std::array<float, kVisSize> &HannWindow512()
{
	static const std::array<float, kVisSize> table = []() {
		std::array<float, kVisSize> w{};
		constexpr float kTwoPi = 6.28318530718f;
		for(uint32_t k = 0; k < kVisSize; ++k)
			w[k] = 0.5f * (1.0f - std::cos(kTwoPi * float(k) / float(kVisSize - 1)));
		return w;
	}();
	return table;
}

inline uint16_t ReadLe16(const uint8_t *p)
{
	return uint16_t(p[0]) | (uint16_t(p[1]) << 8);
}

inline uint32_t ReadLe32(const uint8_t *p)
{
	return uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
		(uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

inline bool HasExtensionNoCase(const char *path, const char *ext)
{
	if(!path || !ext) return false;
	const size_t len = std::strlen(path);
	const size_t elen = std::strlen(ext);
	if(len < elen) return false;
	const char *tail = path + (len - elen);
	for(size_t i = 0; i < elen; ++i){
		char a = tail[i];
		char b = ext[i];
		if(a >= 'A' && a <= 'Z') a = char(a + 32);
		if(b >= 'A' && b <= 'Z') b = char(b + 32);
		if(a != b) return false;
	}
	return true;
}

// Random-access file source with transparent in-memory XOR-0x22 decryption
// for GTA III .adf radio stations (no temporary file written to flash).
class AdfFileSource {
public:
	~AdfFileSource() { Close(); }

	bool Open(const char *path, bool forceDecrypt = false)
	{
		Close();
		if(!path || !path[0]) return false;
		m_file = std::fopen(path, "rb");
		if(!m_file) return false;
		if(std::fseek(m_file, 0, SEEK_END) != 0){
			Close();
			return false;
		}
		const long sz = std::ftell(m_file);
		if(sz <= 0 || std::fseek(m_file, 0, SEEK_SET) != 0){
			Close();
			return false;
		}
		m_size = int64_t(sz);
		m_encrypted = forceDecrypt || HasExtensionNoCase(path, ".adf");
		return true;
	}

	void Close()
	{
		if(m_file){
			std::fclose(m_file);
			m_file = nullptr;
		}
		m_size = 0;
		m_encrypted = false;
	}

	int64_t Size() const { return m_size; }
	bool IsEncrypted() const { return m_encrypted; }

	// Returns bytes read, 0 on EOF, or -1 on error.
	int64_t ReadAt(int64_t offset, void *buffer, size_t size)
	{
		if(!m_file || !buffer) return -1;
		if(offset < 0 || offset >= m_size) return 0;
		const size_t avail = size_t(std::min<int64_t>(int64_t(size), m_size - offset));
		if(avail == 0) return 0;
		if(std::fseek(m_file, long(offset), SEEK_SET) != 0) return -1;
		const size_t got = std::fread(buffer, 1, avail, m_file);
		if(m_encrypted && got > 0){
			uint8_t *bytes = static_cast<uint8_t *>(buffer);
			for(size_t i = 0; i < got; ++i)
				bytes[i] ^= 0x22u;
		}
		return int64_t(got);
	}

private:
	std::FILE *m_file = nullptr;
	int64_t m_size = 0;
	bool m_encrypted = false;
};

// Stateful linear stereo resampler from any source sample rate/channel count
// (16-bit PCM) to 48 kHz interleaved stereo float [-1, +1].
class StereoResampler {
public:
	void Configure(uint32_t srcRate, uint32_t srcChannels)
	{
		m_srcRate = std::max<uint32_t>(1000u, srcRate);
		m_srcChannels = (srcChannels == 1u) ? 1u : 2u;
		Reset();
	}

	void Reset()
	{
		m_fracPos = 0.0;
		m_prevL = 0.0f;
		m_prevR = 0.0f;
		m_hasPrev = false;
	}

	// Appends resampled 48 kHz interleaved stereo float frames to `out`.
	void Process(const int16_t *srcInterleaved, size_t srcFrames, std::vector<float> &out)
	{
		if(!srcInterleaved || srcFrames == 0)
			return;
		constexpr float kScale = 1.0f / 32768.0f;
		if(m_srcRate == kOutputRate){
			const size_t base = out.size();
			out.resize(base + srcFrames * 2u);
			for(size_t i = 0; i < srcFrames; ++i){
				if(m_srcChannels == 1u){
					const float s = float(srcInterleaved[i]) * kScale;
					out[base + i * 2u] = s;
					out[base + i * 2u + 1u] = s;
				}else{
					out[base + i * 2u] = float(srcInterleaved[i * 2u]) * kScale;
					out[base + i * 2u + 1u] = float(srcInterleaved[i * 2u + 1u]) * kScale;
				}
			}
			m_prevL = out[out.size() - 2u];
			m_prevR = out[out.size() - 1u];
			m_hasPrev = true;
			return;
		}

		auto getSample = [srcInterleaved, this](size_t idx, float &l, float &r) {
			if(m_srcChannels == 1u){
				const float s = float(srcInterleaved[idx]) * kScale;
				l = s;
				r = s;
			}else{
				l = float(srcInterleaved[idx * 2u]) * kScale;
				r = float(srcInterleaved[idx * 2u + 1u]) * kScale;
			}
		};

		if(!m_hasPrev){
			getSample(0, m_prevL, m_prevR);
			m_hasPrev = true;
		}

		const double step = double(m_srcRate) / double(kOutputRate);
		double pos = m_fracPos;
		const double limit = double(srcFrames);
		out.reserve(out.size() + size_t(std::ceil(limit / step)) * 2u + 8u);
		while(pos < limit){
			const int64_t i1 = int64_t(std::floor(pos));
			const float t = float(pos - double(i1));
			float l0 = m_prevL, r0 = m_prevR;
			float l1 = m_prevL, r1 = m_prevR;
			if(i1 <= 0){
				getSample(0, l1, r1);
			}else{
				getSample(size_t(i1 - 1), l0, r0);
				getSample(size_t(std::min<int64_t>(i1, int64_t(srcFrames - 1))), l1, r1);
			}
			out.push_back(l0 + (l1 - l0) * t);
			out.push_back(r0 + (r1 - r0) * t);
			pos += step;
		}
		m_fracPos = pos - limit;
		getSample(srcFrames - 1u, m_prevL, m_prevR);
	}

private:
	uint32_t m_srcRate = kOutputRate;
	uint32_t m_srcChannels = 2;
	double m_fracPos = 0.0;
	float m_prevL = 0.0f;
	float m_prevR = 0.0f;
	bool m_hasPrev = false;
};

// Pure C++ PCM (0x0001) and IMA-ADPCM (0x0011) WAV decoder (mono & stereo).
// Decodes directly in RAM without writing temporary WAV files to flash.
class WavDecoder {
public:
	static int16_t DecodeImaNibble(uint8_t nibble, int &predictor, int &stepIndex)
	{
		static const int kStepTable[89] = {
			7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28,
			31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
			118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
			337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876,
			963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
			2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
			5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
			12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
			27086, 29794, 32767
		};
		static const int kIndexTable[16] = {
			-1, -1, -1, -1, 2, 4, 6, 8,
			-1, -1, -1, -1, 2, 4, 6, 8,
		};
		const int step = kStepTable[stepIndex];
		int diff = step >> 3;
		if(nibble & 1) diff += step >> 2;
		if(nibble & 2) diff += step >> 1;
		if(nibble & 4) diff += step;
		predictor += (nibble & 8) ? -diff : diff;
		predictor = std::max(-32768, std::min(32767, predictor));
		stepIndex = std::max(0, std::min(88, stepIndex + kIndexTable[nibble & 0x0F]));
		return int16_t(predictor);
	}

	bool OpenMemory(const uint8_t *data, size_t size)
	{
		Reset();
		if(!data || size < 44) return false;
		if(std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8, "WAVE", 4) != 0)
			return false;

		const uint8_t *fmt = nullptr;
		size_t fmtSize = 0;
		const uint8_t *payload = nullptr;
		size_t payloadSize = 0;
		uint32_t factSamples = 0;

		for(size_t off = 12; off + 8 <= size;){
			const uint8_t *hdr = data + off;
			const uint32_t chunkSize = ReadLe32(hdr + 4);
			const size_t dataOff = off + 8;
			if(dataOff > size || size_t(chunkSize) > size - dataOff)
				return false;
			if(std::memcmp(hdr, "fmt ", 4) == 0){
				fmt = data + dataOff;
				fmtSize = chunkSize;
			}else if(std::memcmp(hdr, "data", 4) == 0){
				payload = data + dataOff;
				payloadSize = chunkSize;
			}else if(std::memcmp(hdr, "fact", 4) == 0 && chunkSize >= 4){
				factSamples = ReadLe32(data + dataOff);
			}
			const size_t padded = size_t(chunkSize) + (chunkSize & 1u);
			if(padded > size - dataOff) break;
			off = dataOff + padded;
		}
		if(!fmt || fmtSize < 16 || !payload || payloadSize == 0)
			return false;

		const uint16_t formatTag = ReadLe16(fmt);
		const uint16_t channels = ReadLe16(fmt + 2);
		const uint32_t sampleRate = ReadLe32(fmt + 4);
		const uint16_t blockAlign = ReadLe16(fmt + 12);
		const uint16_t bitsPerSample = ReadLe16(fmt + 14);
		if((channels != 1 && channels != 2) || sampleRate < 4000 || sampleRate > 192000)
			return false;

		m_sampleRate = sampleRate;
		m_channels = channels;

		if(formatTag == 0x0001){
			if(bitsPerSample == 16){
				const size_t sampleCount = payloadSize / 2u;
				m_pcm.resize(sampleCount);
				for(size_t i = 0; i < sampleCount; ++i)
					m_pcm[i] = int16_t(ReadLe16(payload + i * 2u));
			}else if(bitsPerSample == 8){
				m_pcm.resize(payloadSize);
				for(size_t i = 0; i < payloadSize; ++i)
					m_pcm[i] = int16_t((int(payload[i]) - 128) << 8);
			}else{
				return false;
			}
		}else if(formatTag == 0x0011){
			if(fmtSize < 20 || bitsPerSample != 4 || blockAlign < channels * 4u)
				return false;
			const uint16_t samplesPerBlock = ReadLe16(fmt + 18);
			if(samplesPerBlock == 0) return false;
			if(!DecodeImaAdpcm(payload, payloadSize, channels, blockAlign, samplesPerBlock, factSamples))
				return false;
		}else{
			return false;
		}

		m_totalFrames = m_pcm.size() / size_t(m_channels);
		if(m_totalFrames == 0) return false;
		m_durationMs = int(std::min<uint64_t>(INT32_MAX, (uint64_t(m_totalFrames) * 1000u) / m_sampleRate));
		m_resampler.Configure(m_sampleRate, m_channels);
		m_frameCursor = 0;
		return true;
	}

	bool OpenFile(const char *path)
	{
		Reset();
		if(!path || !HasExtensionNoCase(path, ".wav")) return false;
		std::FILE *fp = std::fopen(path, "rb");
		if(!fp) return false;
		if(std::fseek(fp, 0, SEEK_END) != 0){ std::fclose(fp); return false; }
		const long sz = std::ftell(fp);
		if(sz < 44 || sz > 256L * 1024L * 1024L || std::fseek(fp, 0, SEEK_SET) != 0){
			std::fclose(fp);
			return false;
		}
		std::vector<uint8_t> raw(static_cast<size_t>(sz));
		const bool ok = std::fread(raw.data(), 1, raw.size(), fp) == raw.size();
		std::fclose(fp);
		return ok && OpenMemory(raw.data(), raw.size());
	}

	void Reset()
	{
		m_pcm.clear();
		m_sampleRate = kOutputRate;
		m_channels = 2;
		m_totalFrames = 0;
		m_frameCursor = 0;
		m_durationMs = 0;
	}

	int DurationMs() const { return m_durationMs; }
	uint32_t SampleRate() const { return m_sampleRate; }
	uint32_t Channels() const { return m_channels; }
	size_t TotalFrames() const { return m_totalFrames; }

	bool SeekMs(int ms)
	{
		if(m_totalFrames == 0) return false;
		const uint64_t clampedMs = ms > 0 ? uint64_t(ms) : 0u;
		m_frameCursor = size_t(std::min<uint64_t>(m_totalFrames, (clampedMs * m_sampleRate) / 1000u));
		m_resampler.Reset();
		return true;
	}

	// Decodes up to `chunkSrcFrames` source frames and appends 48 kHz stereo float to `out`.
	// Returns false when EOF has been reached.
	bool ReadNextChunk(std::vector<float> &out, size_t chunkSrcFrames = 2048)
	{
		out.clear();
		if(m_frameCursor >= m_totalFrames) return false;
		const size_t take = std::min(chunkSrcFrames, m_totalFrames - m_frameCursor);
		m_resampler.Process(m_pcm.data() + m_frameCursor * size_t(m_channels), take, out);
		m_frameCursor += take;
		return !out.empty();
	}

private:
	bool DecodeImaAdpcm(const uint8_t *compressed, size_t compressedSize,
		uint16_t channels, uint16_t blockAlign, uint16_t samplesPerBlock, uint32_t factSamples)
	{
		const size_t fullBlocks = compressedSize / blockAlign;
		const size_t trailing = compressedSize % blockAlign;
		size_t est = fullBlocks * size_t(samplesPerBlock) * channels;
		if(trailing >= size_t(channels) * 4u)
			est += (1u + (trailing - size_t(channels) * 4u) * 2u / channels) * channels;
		if(factSamples != 0)
			est = std::min(est, size_t(factSamples) * channels);
		m_pcm.clear();
		m_pcm.reserve(est);

		size_t offset = 0;
		if(channels == 1){
			while(offset + 4 <= compressedSize && (factSamples == 0 || m_pcm.size() < factSamples)){
				const size_t bytesInBlock = std::min(size_t(blockAlign), compressedSize - offset);
				const uint8_t *block = compressed + offset;
				int predictor = int16_t(ReadLe16(block));
				int stepIndex = block[2];
				if(stepIndex > 88) return false;
				m_pcm.push_back(int16_t(predictor));
				size_t inBlock = 1;
				for(size_t i = 4; i < bytesInBlock && inBlock < samplesPerBlock; ++i){
					m_pcm.push_back(DecodeImaNibble(block[i] & 0x0F, predictor, stepIndex));
					++inBlock;
					if(inBlock >= samplesPerBlock || (factSamples != 0 && m_pcm.size() >= factSamples))
						break;
					m_pcm.push_back(DecodeImaNibble(block[i] >> 4, predictor, stepIndex));
					++inBlock;
					if(factSamples != 0 && m_pcm.size() >= factSamples)
						break;
				}
				offset += bytesInBlock;
			}
		}else{
			const size_t maxTotal = factSamples != 0 ? size_t(factSamples) * 2u : SIZE_MAX;
			while(offset + 8 <= compressedSize && m_pcm.size() < maxTotal){
				const size_t bytesInBlock = std::min(size_t(blockAlign), compressedSize - offset);
				const uint8_t *block = compressed + offset;
				int lPred = int16_t(ReadLe16(block));
				int lStep = block[2];
				int rPred = int16_t(ReadLe16(block + 4));
				int rStep = block[6];
				if(lStep > 88 || rStep > 88) return false;
				m_pcm.push_back(int16_t(lPred));
				m_pcm.push_back(int16_t(rPred));
				size_t pairs = 1;
				size_t pos = 8;
				while(pos + 8 <= bytesInBlock && pairs < samplesPerBlock && m_pcm.size() < maxTotal){
					int16_t lBuf[8], rBuf[8];
					for(size_t i = 0; i < 4; ++i){
						lBuf[i * 2 + 0] = DecodeImaNibble(block[pos + i] & 0x0F, lPred, lStep);
						lBuf[i * 2 + 1] = DecodeImaNibble(block[pos + i] >> 4, lPred, lStep);
					}
					for(size_t i = 0; i < 4; ++i){
						rBuf[i * 2 + 0] = DecodeImaNibble(block[pos + 4 + i] & 0x0F, rPred, rStep);
						rBuf[i * 2 + 1] = DecodeImaNibble(block[pos + 4 + i] >> 4, rPred, rStep);
					}
					for(size_t s = 0; s < 8 && pairs < samplesPerBlock && m_pcm.size() < maxTotal; ++s){
						m_pcm.push_back(lBuf[s]);
						m_pcm.push_back(rBuf[s]);
						++pairs;
					}
					pos += 8;
				}
				offset += bytesInBlock;
			}
		}
		if(factSamples != 0 && m_pcm.size() > size_t(factSamples) * channels)
			m_pcm.resize(size_t(factSamples) * channels);
		return !m_pcm.empty();
	}

	std::vector<int16_t> m_pcm;
	StereoResampler m_resampler;
	uint32_t m_sampleRate = kOutputRate;
	uint32_t m_channels = 2;
	size_t m_totalFrames = 0;
	size_t m_frameCursor = 0;
	int m_durationMs = 0;
};

// Lock-free SPSC stereo float ring buffer for a single native stream slot.
struct StreamSlot {
	std::vector<float> samples = std::vector<float>(kRingCapacity * 2u, 0.0f);
	std::array<float, kVisSize> visSamples{};
	std::atomic<uint64_t> read{0};
	std::atomic<uint64_t> write{0};
	std::atomic<uint64_t> played{0};
	std::atomic<uint32_t> visWrite{0};
	std::atomic<bool> active{false};
	std::atomic<bool> inConsumer{false};
	std::atomic<bool> paused{true};
	std::atomic<bool> loop{false};
	std::atomic<bool> eof{false};
	std::atomic<float> left{1.0f};
	std::atomic<float> right{1.0f};
	std::atomic<int> startMs{0};
	std::atomic<int> durationMs{0};
	float smoothLeft = 1.0f;
	float smoothRight = 1.0f;

	void Prepare(int startPositionMs, int totalDurationMs, bool shouldLoop, bool startPaused)
	{
		active.store(false, std::memory_order_seq_cst);
		// Wait briefly for any in-flight RT callback reading this slot to exit before
		// resetting ring indices and visSamples (producer thread only, never blocks RT).
		for(int spin = 0; spin < 200 && inConsumer.load(std::memory_order_seq_cst); ++spin)
			std::this_thread::yield();
		read.store(0, std::memory_order_relaxed);
		write.store(0, std::memory_order_relaxed);
		played.store(0, std::memory_order_relaxed);
		visWrite.store(0, std::memory_order_relaxed);
		visSamples.fill(0.0f);
		startMs.store(std::max(0, startPositionMs), std::memory_order_relaxed);
		durationMs.store(std::max(0, totalDurationMs), std::memory_order_relaxed);
		loop.store(shouldLoop, std::memory_order_relaxed);
		eof.store(false, std::memory_order_relaxed);
		paused.store(startPaused, std::memory_order_relaxed);
		smoothLeft = left.load(std::memory_order_relaxed);
		smoothRight = right.load(std::memory_order_relaxed);
		active.store(true, std::memory_order_release);
	}

	void Deactivate()
	{
		active.store(false, std::memory_order_release);
		paused.store(true, std::memory_order_relaxed);
		eof.store(true, std::memory_order_relaxed);
	}

	bool HasBufferedAudio() const
	{
		return read.load(std::memory_order_relaxed) != write.load(std::memory_order_acquire);
	}

	bool IsPlaying() const
	{
		if(!active.load(std::memory_order_acquire)) return false;
		if(paused.load(std::memory_order_relaxed)) return false;
		if(eof.load(std::memory_order_acquire) && !HasBufferedAudio()) return false;
		return true;
	}

	int PositionMs() const
	{
		if(!active.load(std::memory_order_acquire)) return 0;
		const uint64_t ms = uint64_t(std::max(0, startMs.load(std::memory_order_relaxed))) +
			(played.load(std::memory_order_relaxed) * 1000u) / kOutputRate;
		const int dur = durationMs.load(std::memory_order_relaxed);
		if(loop.load(std::memory_order_relaxed) && dur > 0)
			return int(ms % uint64_t(dur));
		return int(std::min<uint64_t>(INT32_MAX, ms));
	}

	// Producer-thread push (blocks briefly when ring is full until consumer drains or stop triggers).
	bool PushFrames(const float *interleavedStereo, int frameCount, const std::atomic<bool> &stopFlag)
	{
		if(!interleavedStereo || frameCount <= 0) return true;
		for(int i = 0; i < frameCount; ){
			if(stopFlag.load(std::memory_order_acquire))
				return false;
			const uint64_t w = write.load(std::memory_order_relaxed);
			const uint64_t r = read.load(std::memory_order_acquire);
			const uint64_t freeSpace = kRingCapacity - (w - r);
			if(freeSpace == 0){
				std::this_thread::sleep_for(std::chrono::milliseconds(2));
				continue;
			}
			const uint32_t take = uint32_t(std::min<uint64_t>(uint64_t(frameCount - i), freeSpace));
			for(uint32_t n = 0; n < take; ++n){
				const uint64_t idx = ((w + n) % kRingCapacity) * 2u;
				samples[idx] = interleavedStereo[size_t(i + int(n)) * 2u];
				samples[idx + 1u] = interleavedStereo[size_t(i + int(n)) * 2u + 1u];
			}
			write.store(w + take, std::memory_order_release);
			i += int(take);
		}
		return true;
	}
};

class Engine {
public:
	StreamSlot &Slot(int index) { return m_slots[size_t(index)]; }
	const StreamSlot &Slot(int index) const { return m_slots[size_t(index)]; }

	void ResetAll()
	{
		for(auto &s : m_slots){
			s.Deactivate();
			s.left.store(1.0f, std::memory_order_relaxed);
			s.right.store(1.0f, std::memory_order_relaxed);
		}
		m_dialogueDuckGain = 1.0f;
	}

	void SetVolume(int slot, float left, float right)
	{
		if(slot < 0 || slot >= kSlotCount) return;
		// Allow up to 1.25f to preserve diegetic 3D ipsilateral head-shadow boost.
		m_slots[size_t(slot)].left.store(std::max(0.0f, std::min(1.25f, left)), std::memory_order_relaxed);
		m_slots[size_t(slot)].right.store(std::max(0.0f, std::min(1.25f, right)), std::memory_order_relaxed);
	}

	void SetPaused(int slot, bool paused)
	{
		if(slot < 0 || slot >= kSlotCount) return;
		m_slots[size_t(slot)].paused.store(paused, std::memory_order_relaxed);
	}

	void SetLoop(int slot, bool loop)
	{
		if(slot < 0 || slot >= kSlotCount) return;
		m_slots[size_t(slot)].loop.store(loop, std::memory_order_relaxed);
	}

	bool IsActive(int slot) const
	{
		return slot >= 0 && slot < kSlotCount && m_slots[size_t(slot)].active.load(std::memory_order_acquire);
	}

	bool IsPlaying(int slot) const
	{
		return slot >= 0 && slot < kSlotCount && m_slots[size_t(slot)].IsPlaying();
	}

	int PositionMs(int slot) const
	{
		return (slot >= 0 && slot < kSlotCount) ? m_slots[size_t(slot)].PositionMs() : 0;
	}

	int DurationMs(int slot) const
	{
		return (slot >= 0 && slot < kSlotCount) ? m_slots[size_t(slot)].durationMs.load(std::memory_order_relaxed) : 0;
	}

	float CurrentDialogueDuckGain() const { return m_dialogueDuckGain; }
	uint64_t MixEpoch() const { return m_mixEpoch.load(std::memory_order_relaxed); }

	// Real-time audio-thread mixer: accumulates all active native streams into
	// the 32-bit interleaved stereo bus (zero allocations, zero mutexes).
	// Uses sample-rate-invariant per-sample ramping for dialogue ducking and L/R
	// gain changes so 96-frame AAudio and 1024-frame SDL sound identical.
	// When `outRadioLeft` / `outRadioRight` are non-null, Slot 0 (car radio) is
	// routed into those float buffers (scaled to int16 amplitude) for HRTF spatialization
	// instead of being summed directly into `mixInterleaved`.
	void MixIntoBus(int32_t *mixInterleaved, int32_t numFrames, bool monoMode = false,
	                float *outRadioLeft = nullptr, float *outRadioRight = nullptr,
	                int32_t *outRadioFrames = nullptr)
	{
		m_mixEpoch.fetch_add(1u, std::memory_order_relaxed);
		if(outRadioFrames) *outRadioFrames = 0;
		if(!mixInterleaved || numFrames <= 0)
			return;

		// Sample-rate-invariant per-sample smoothing at 48 kHz:
		// Attack tau = 35 ms (~0.000595/sample), Release tau = 105 ms (~0.000198/sample),
		// Volume glide tau = 18 ms (~0.00116/sample).
		const bool dialogueActive = m_slots[1].IsPlaying();
		const float targetDuck = dialogueActive ? 0.45f : 1.0f;
		const float duckStep = dialogueActive ? 0.000595f : 0.000198f;
		constexpr float kVolStep = 0.00116f;

		const float blockStartDuck = m_dialogueDuckGain;
		float blockEndDuck = blockStartDuck;

		for(int slotIdx = 0; slotIdx < kSlotCount; ++slotIdx){
			StreamSlot &slot = m_slots[size_t(slotIdx)];
			slot.inConsumer.store(true, std::memory_order_seq_cst);
			if(!slot.active.load(std::memory_order_acquire) || slot.paused.load(std::memory_order_relaxed)){
				slot.inConsumer.store(false, std::memory_order_release);
				continue;
			}
			const uint64_t r = slot.read.load(std::memory_order_relaxed);
			const uint64_t w = slot.write.load(std::memory_order_acquire);
			const int32_t available = int32_t(std::min<uint64_t>(uint64_t(numFrames), w - r));
			if(available <= 0){
				slot.inConsumer.store(false, std::memory_order_release);
				continue;
			}

			const bool applyDuck = (slotIdx == 0 || slotIdx == 3);
			const bool routeRadioSpatial = (slotIdx == 0 && outRadioLeft != nullptr && outRadioRight != nullptr);
			const float targetL = slot.left.load(std::memory_order_relaxed);
			const float targetR = slot.right.load(std::memory_order_relaxed);
			float curL = slot.smoothLeft;
			float curR = slot.smoothRight;
			float curDuck = blockStartDuck;
			const uint32_t vw = slot.visWrite.load(std::memory_order_relaxed);

			for(int32_t n = 0; n < available; ++n){
				curDuck += (targetDuck - curDuck) * duckStep;
				curL += (targetL - curL) * kVolStep;
				curR += (targetR - curR) * kVolStep;
				const float duck = applyDuck ? curDuck : 1.0f;
				const uint64_t idx = ((r + uint64_t(n)) % kRingCapacity) * 2u;
				const float sl = slot.samples[idx];
				const float sr = slot.samples[idx + 1u];
				slot.visSamples[(vw + uint32_t(n)) % kVisSize] = 0.5f * (sl + sr);
				if(routeRadioSpatial){
					const float scale = 32767.0f * duck;
					outRadioLeft[n] = sl * curL * scale;
					outRadioRight[n] = sr * curR * scale;
				}else{
					float outL = sl * curL * 32767.0f * duck;
					float outR = sr * curR * 32767.0f * duck;
					if(monoMode){
						const float m = 0.5f * (outL + outR);
						outL = m;
						outR = m;
					}
					mixInterleaved[n * 2] += int32_t(outL);
					mixInterleaved[n * 2 + 1] += int32_t(outR);
				}
			}
			slot.smoothLeft = curL;
			slot.smoothRight = curR;
			if(routeRadioSpatial && outRadioFrames)
				*outRadioFrames = available;
			slot.visWrite.store(vw + uint32_t(available), std::memory_order_release);
			slot.read.store(r + uint64_t(available), std::memory_order_release);
			slot.played.fetch_add(uint64_t(available), std::memory_order_relaxed);
			slot.inConsumer.store(false, std::memory_order_release);
		}

		// Advance shared dialogue ducking envelope cleanly for the full block length.
		for(int32_t n = 0; n < numFrames; ++n)
			blockEndDuck += (targetDuck - blockEndDuck) * duckStep;
		m_dialogueDuckGain = blockEndDuck;
	}

	static const std::array<float, 16> &GoertzelCoeffs16()
	{
		static const std::array<float, 16> coeffs = []() {
			std::array<float, 16> c{};
			constexpr float kTwoPi = 6.28318530718f;
			for(int b = 0; b < 16; ++b){
				const float freq = 65.0f * std::pow(11000.0f / 65.0f, float(b) / 15.0f);
				c[size_t(b)] = 2.0f * std::cos(kTwoPi * freq / float(kOutputRate));
			}
			return c;
		}();
		return coeffs;
	}

	// Real-time 16-band log-spaced Goertzel EQ spectrum (65 Hz .. 11 kHz) for
	// the VR Radio Board visualizer.
	bool GetSpectrum(int slotIdx, float outBands[16]) const
	{
		if(!outBands) return false;
		std::fill_n(outBands, 16, 0.0f);
		if(slotIdx < 0 || slotIdx >= kSlotCount) return false;
		const StreamSlot &slot = m_slots[size_t(slotIdx)];
		if(!slot.IsPlaying()) return false;

		std::array<float, kVisSize> win{};
		const auto &hann = HannWindow512();
		const auto &coeffs = GoertzelCoeffs16();
		const uint32_t end = slot.visWrite.load(std::memory_order_acquire);
		const uint32_t start = end - kVisSize;
		for(uint32_t k = 0; k < kVisSize; ++k)
			win[k] = slot.visSamples[(start + k) % kVisSize] * hann[k];

		for(int b = 0; b < 16; ++b){
			const float coeff = coeffs[size_t(b)];
			float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f;
			for(uint32_t k = 0; k < kVisSize; ++k){
				s0 = win[k] + coeff * s1 - s2;
				s2 = s1;
				s1 = s0;
			}
			const float power = std::max(0.0f, s1 * s1 + s2 * s2 - coeff * s1 * s2);
			const float mag = std::sqrt(power) * (2.0f / float(kVisSize));
			outBands[b] = std::max(0.0f, std::min(1.0f, std::log1pf(mag * 20.0f) / 2.2f));
		}
		return true;
	}

private:
	std::array<StreamSlot, kSlotCount> m_slots{};
	float m_dialogueDuckGain = 1.0f;
	std::atomic<uint64_t> m_mixEpoch{0};
};

inline Engine &Global()
{
	static Engine instance;
	return instance;
}

} // namespace NativeStreamMixer

#endif
