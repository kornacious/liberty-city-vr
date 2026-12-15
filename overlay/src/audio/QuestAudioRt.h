#pragma once
#ifndef LIBERTYVR_QUEST_AUDIO_RT_H
#define LIBERTYVR_QUEST_AUDIO_RT_H

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace QuestAudioRt {

// Sample-rate- and block-size-invariant exponential smoothing coefficient.
inline float TimeConstantAlpha(float tauSec, float dtSec)
{
	if(!std::isfinite(tauSec) || tauSec <= 1e-6f)
		return 1.0f;
	if(!std::isfinite(dtSec) || dtSec <= 0.0f)
		return 0.0f;
	const float a = 1.0f - std::exp(-dtSec / tauSec);
	return std::clamp(a, 0.0f, 1.0f);
}

inline float PerSampleAlpha(float tauSec, float sampleRate = 48000.0f)
{
	const float sr = (std::isfinite(sampleRate) && sampleRate >= 8000.0f) ? sampleRate : 48000.0f;
	return TimeConstantAlpha(tauSec, 1.0f / sr);
}

// Lock-free single-producer single-consumer ring buffer (Capacity must be power of two).
template<typename T, size_t Capacity>
class SpscRing
{
	static_assert((Capacity & (Capacity - 1u)) == 0u && Capacity >= 2u,
	              "SpscRing capacity must be a power of two >= 2");
public:
	bool Push(const T &item)
	{
		const uint32_t w = write_.load(std::memory_order_relaxed);
		const uint32_t r = read_.load(std::memory_order_acquire);
		if((w - r) >= static_cast<uint32_t>(Capacity))
			return false;
		buffer_[w & (Capacity - 1u)] = item;
		write_.store(w + 1u, std::memory_order_release);
		return true;
	}

	bool Pop(T &out)
	{
		const uint32_t r = read_.load(std::memory_order_relaxed);
		const uint32_t w = write_.load(std::memory_order_acquire);
		if(r == w)
			return false;
		out = buffer_[r & (Capacity - 1u)];
		read_.store(r + 1u, std::memory_order_release);
		return true;
	}

	void Clear()
	{
		const uint32_t w = write_.load(std::memory_order_acquire);
		read_.store(w, std::memory_order_release);
	}

	uint32_t Size() const
	{
		return write_.load(std::memory_order_acquire) - read_.load(std::memory_order_acquire);
	}

private:
	std::array<T, Capacity> buffer_{};
	std::atomic<uint32_t> write_{0};
	std::atomic<uint32_t> read_{0};
};

// Wait-free seqlock carrying the latest OpenXR HMD head orientation quaternion
// (x, y, z, w in OpenXR play space: +X right, +Y up, -Z forward) so the RT audio
// callback can refresh HRTF azimuth/ITD within ~2-4 ms during fast head turns.
class AtomicPoseRing
{
public:
	struct Snapshot
	{
		float quat[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		int64_t timeNs = 0;
		bool valid = false;
	};

	void Publish(const float quat[4], int64_t timeNs = 0)
	{
		if(!quat)
			return;
		const float len2 = quat[0]*quat[0] + quat[1]*quat[1] + quat[2]*quat[2] + quat[3]*quat[3];
		if(!std::isfinite(len2) || len2 < 1e-6f)
			return;
		const float inv = 1.0f / std::sqrt(len2);
		const uint32_t seq = seq_.load(std::memory_order_relaxed);
		seq_.store(seq + 1u, std::memory_order_release); // odd = writing
		std::atomic_thread_fence(std::memory_order_acq_rel);
		quat_[0] = quat[0] * inv;
		quat_[1] = quat[1] * inv;
		quat_[2] = quat[2] * inv;
		quat_[3] = quat[3] * inv;
		timeNs_ = timeNs;
		valid_ = true;
		std::atomic_thread_fence(std::memory_order_release);
		seq_.store(seq + 2u, std::memory_order_release); // even = stable
	}

	// Non-blocking RT read: tries up to 4 times without ever sleeping/locking.
	// Returns false if writer is concurrently mid-update or no pose published yet.
	bool Read(Snapshot &out) const
	{
		for(int attempt = 0; attempt < 4; ++attempt){
			const uint32_t s0 = seq_.load(std::memory_order_acquire);
			if((s0 & 1u) != 0u)
				continue;
			Snapshot tmp;
			tmp.quat[0] = quat_[0];
			tmp.quat[1] = quat_[1];
			tmp.quat[2] = quat_[2];
			tmp.quat[3] = quat_[3];
			tmp.timeNs = timeNs_;
			tmp.valid = valid_;
			std::atomic_thread_fence(std::memory_order_acquire);
			const uint32_t s1 = seq_.load(std::memory_order_acquire);
			if(s0 == s1){
				out = tmp;
				return tmp.valid;
			}
		}
		return false;
	}

	void Reset()
	{
		const uint32_t seq = seq_.load(std::memory_order_relaxed);
		seq_.store(seq + 1u, std::memory_order_release);
		quat_[0] = quat_[1] = quat_[2] = 0.0f;
		quat_[3] = 1.0f;
		timeNs_ = 0;
		valid_ = false;
		seq_.store(seq + 2u, std::memory_order_release);
	}

private:
	std::atomic<uint32_t> seq_{0};
	float quat_[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	int64_t timeNs_ = 0;
	bool valid_ = false;
};

// Rotates a GTA listener-space vector (X = LEFT, Y = FORWARD, Z = UP) computed
// under OpenXR head orientation baseQuat into the fresher orientation liveQuat.
// Used on the RT audio thread to eliminate 11-16 ms game-tick HRTF lag on rapid turns.
inline void RotateListenerVectorByHeadDelta(const float inListener[3],
                                            const float baseQuat[4],
                                            const float liveQuat[4],
                                            float outListener[3])
{
	if(!inListener || !outListener)
		return;
	if(!baseQuat || !liveQuat){
		outListener[0] = inListener[0];
		outListener[1] = inListener[1];
		outListener[2] = inListener[2];
		return;
	}
	// Delta q = conj(liveQuat) * baseQuat (maps head-local at base -> head-local at live).
	const float lx = -liveQuat[0], ly = -liveQuat[1], lz = -liveQuat[2], lw = liveQuat[3];
	const float bx = baseQuat[0],  by = baseQuat[1],  bz = baseQuat[2],  bw = baseQuat[3];
	float qx = lw * bx + lx * bw + ly * bz - lz * by;
	float qy = lw * by - lx * bz + ly * bw + lz * bx;
	float qz = lw * bz + lx * by - ly * bx + lz * bw;
	float qw = lw * bw - lx * bx - ly * by - lz * bz;
	const float len2 = qx*qx + qy*qy + qz*qz + qw*qw;
	if(len2 < 1e-6f || (qw * qw) > 0.999999f){
		outListener[0] = inListener[0];
		outListener[1] = inListener[1];
		outListener[2] = inListener[2];
		return;
	}
	const float inv = 1.0f / std::sqrt(len2);
	qx *= inv; qy *= inv; qz *= inv; qw *= inv;

	// Convert GTA listener-local (X=left, Y=fwd, Z=up) -> OpenXR head-local (x=-left, y=up, z=-fwd).
	const float vx = -inListener[0];
	const float vy =  inListener[2];
	const float vz = -inListener[1];

	// Rotate v by unit quaternion q: v' = v + 2 * cross(q.xyz, cross(q.xyz, v) + q.w * v)
	const float tx = 2.0f * (qy * vz - qz * vy);
	const float ty = 2.0f * (qz * vx - qx * vz);
	const float tz = 2.0f * (qx * vy - qy * vx);
	const float rx = vx + qw * tx + (qy * tz - qz * ty);
	const float ry = vy + qw * ty + (qz * tx - qx * tz);
	const float rz = vz + qw * tz + (qx * ty - qy * tx);

	// Convert back to GTA listener-local (X=-x, Y=-z, Z=y).
	outListener[0] = -rx;
	outListener[1] = -rz;
	outListener[2] =  ry;
}

// Zero-allocation RT stereo resampler converting the internal 48 kHz HRTF/FDN
// mixer output to arbitrary hardware output sample rates (44.1 kHz, 96 kHz, etc.).
class StereoOutputResampler
{
public:
	static constexpr int32_t kInternalRate = 48000;
	static constexpr int32_t kRingFrames = 2048;

	void Configure(int32_t outputSampleRate)
	{
		outputRate_ = (outputSampleRate >= 8000 && outputSampleRate <= 192000)
			? outputSampleRate : kInternalRate;
		step_ = static_cast<double>(kInternalRate) / static_cast<double>(outputRate_);
		Reset();
	}

	int32_t OutputRate() const { return outputRate_; }

	void Reset()
	{
		buffered_ = 0;
		phase_ = 0.0;
		prevL_ = 0.0f;
		prevR_ = 0.0f;
		hasPrev_ = false;
	}

	// Fills `outFrames` stereo int16 frames at `outputRate_` by pulling 48 kHz
	// chunks via `pull48k(int16_t *dst, int32_t frames)`.
	template<typename PullFn>
	void Render(int16_t *outInterleaved, int32_t outFrames, PullFn &&pull48k)
	{
		if(!outInterleaved || outFrames <= 0)
			return;
		if(outputRate_ == kInternalRate){
			pull48k(outInterleaved, outFrames);
			return;
		}

		int32_t written = 0;
		while(written < outFrames){
			const int32_t idx = static_cast<int32_t>(phase_);
			if(idx + 1 >= buffered_){
				// Shift tail frames down and pull a fresh 48 kHz chunk.
				const int32_t keepStart = std::max(0, std::min(idx, buffered_));
				const int32_t remaining = buffered_ - keepStart;
				if(remaining > 0 && keepStart > 0){
					std::memmove(ring_.data(), ring_.data() + size_t(keepStart) * 2u,
					             size_t(remaining) * 2u * sizeof(int16_t));
				}
				phase_ -= static_cast<double>(keepStart);
				buffered_ = remaining;
				const int32_t space = kRingFrames - buffered_;
				const int32_t want = std::min(space, 512);
				if(want <= 0)
					break;
				pull48k(ring_.data() + size_t(buffered_) * 2u, want);
				buffered_ += want;
				if(buffered_ < 2)
					break;
				continue;
			}

			const float frac = static_cast<float>(phase_ - static_cast<double>(idx));
			const size_t i0 = static_cast<size_t>(idx) * 2u;
			const size_t i1 = i0 + 2u;
			const float l0 = static_cast<float>(ring_[i0]);
			const float r0 = static_cast<float>(ring_[i0 + 1u]);
			const float l1 = static_cast<float>(ring_[i1]);
			const float r1 = static_cast<float>(ring_[i1 + 1u]);
			const float outL = l0 + (l1 - l0) * frac;
			const float outR = r0 + (r1 - r0) * frac;
			outInterleaved[size_t(written) * 2u] =
				static_cast<int16_t>(std::clamp(static_cast<int32_t>(std::lrint(outL)), -32767, 32767));
			outInterleaved[size_t(written) * 2u + 1u] =
				static_cast<int16_t>(std::clamp(static_cast<int32_t>(std::lrint(outR)), -32767, 32767));
			++written;
			phase_ += step_;
		}
	}

private:
	int32_t outputRate_ = kInternalRate;
	double step_ = 1.0;
	double phase_ = 0.0;
	int32_t buffered_ = 0;
	float prevL_ = 0.0f;
	float prevR_ = 0.0f;
	bool hasPrev_ = false;
	std::array<int16_t, size_t(kRingFrames) * 2u> ring_{};
};

} // namespace QuestAudioRt
#endif // LIBERTYVR_QUEST_AUDIO_RT_H
