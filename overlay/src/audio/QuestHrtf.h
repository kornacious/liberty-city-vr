#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "QuestHrtfProfiles.h"
#if defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

// Measured, diffuse-field equalized MIT KEMAR HRIRs. Positive azimuth is
// clockwise toward the RIGHT ear; game listener X points LEFT.
namespace QuestHrtf {
constexpr int Taps = 144;
constexpr int HistorySize = 256;
struct Ring { int count, offset; };
#include "QuestHrtfData.inc"

struct Filter {
    float ear[2][Taps] = {};
    uint32_t version = 0;
    bool active = false;
};

inline std::atomic<int> &ActiveProfileStorage()
{
    static std::atomic<int> profile{int(QuestHrtfProfiles::HRTF_PROFILE_KEMAR)};
    return profile;
}

inline QuestHrtfProfiles::CustomHrirTable &CustomTableStorage()
{
    static QuestHrtfProfiles::CustomHrirTable table;
    return table;
}

inline void SetHeadProfile(QuestHrtfProfiles::HrtfHeadProfile profile)
{
    ActiveProfileStorage().store(int(QuestHrtfProfiles::ClampProfile(profile)), std::memory_order_relaxed);
}

inline QuestHrtfProfiles::HrtfHeadProfile GetHeadProfile()
{
    return QuestHrtfProfiles::ClampProfile(ActiveProfileStorage().load(std::memory_order_relaxed));
}

inline bool LoadCustomTable(const char *path, std::string *errorOut = nullptr)
{
    QuestHrtfProfiles::CustomHrirTable loaded;
    if(!QuestHrtfProfiles::LoadCustomHrirFile(path, loaded, errorOut))
        return false;
    CustomTableStorage() = std::move(loaded);
    return true;
}

inline bool HasCustomTable()
{
    return CustomTableStorage().loaded;
}

inline void ClearCustomTable()
{
    CustomTableStorage().loaded = false;
    CustomTableStorage().samples.clear();
}

inline float Coefficient(const Ring &ring, int azimuth, int ear, int tap, bool useCustom)
{
    azimuth %= ring.count;
    if(azimuth > ring.count / 2){
        azimuth = ring.count - azimuth;
        ear = 1 - ear;
    }
    const int16_t raw = useCustom
        ? CustomTableStorage().At(ring.offset + azimuth, ear, tap)
        : Responses[ring.offset + azimuth][ear][tap];
    return float(raw) / 32768.0f;
}

inline float Coefficient(const Ring &ring, int azimuth, int ear, int tap)
{
    return Coefficient(ring, azimuth, ear, tap, false);
}

inline void Build(Filter &filter, float left, float forward, float up, bool spatial)
{
    const double horizontal = std::hypot(double(left), double(forward));
    const double distance = std::hypot(horizontal, double(up));
    filter.active = spatial && std::isfinite(horizontal) && std::isfinite(up) &&
        distance > 0.01;
    filter.version++;
    if(!filter.active) return;
    constexpr double Degrees = 57.29577951308232;
    double azimuth = std::atan2(-double(left), double(forward)) * Degrees;
    if(azimuth < 0) azimuth += 360;
    const double elevation = std::max(0.0, std::min(13.0,
        (std::atan2(double(up), horizontal) * Degrees + 40.0) / 10.0));
    const int low = int(elevation), high = std::min(13, low + 1);
    const float vertical = float(elevation - low);
    const QuestHrtfProfiles::HrtfHeadProfile profile = GetHeadProfile();
    const bool useCustom = (profile == QuestHrtfProfiles::HRTF_PROFILE_CUSTOM) && HasCustomTable();
    const float timeScale = QuestHrtfProfiles::TimeScaleForProfile(profile);
    // Subtle near-field ILD boost (< 1.4 m): intimate close-range sounds gain
    // extra head-shadow contrast between the nearer and farther ear.
    float earGain[2] = { 1.0f, 1.0f };
    if(distance < 1.4 && distance > 0.05){
        const float nearFactor = float((1.4 - distance) / 1.35);
        const float lateral = float(std::max(-1.0, std::min(1.0, double(left) / distance)));
        const float bias = nearFactor * lateral * 0.18f;
        earGain[0] = 1.0f + bias; // left ear (LEFT-positive)
        earGain[1] = 1.0f - bias; // right ear
    }
    for(int ear = 0; ear < 2; ++ear){
        float rawTaps[Taps];
        for(int tap = 0; tap < Taps; ++tap){
            float values[2];
            int row = 0;
            for(int ringIndex : {low, high}){
                const Ring &ring = Rings[ringIndex];
                const double bearing = azimuth * ring.count / 360.0;
                const int first = int(bearing);
                const float fraction = float(bearing - first);
                const float a = Coefficient(ring, first, ear, tap, useCustom);
                const float b = Coefficient(ring, first + 1, ear, tap, useCustom);
                values[row++] = a + (b - a) * fraction;
            }
            rawTaps[tap] = values[0] + (values[1] - values[0]) * vertical;
        }
        const float gain = earGain[ear];
        for(int tap = 0; tap < Taps; ++tap){
            // Reverse the FIR to convolve contiguous, aligned history with SIMD.
            filter.ear[ear][Taps - 1 - tap] =
                QuestHrtfProfiles::SampleScaledTap(rawTaps, Taps, tap, timeScale) * gain;
        }
    }
}

struct History {
    float samples[HistorySize * 2] = {};
    Filter current;
    uint32_t revision = ~uint32_t(0);
    uint32_t lastTargetVersion = ~uint32_t(0);
    int settleRemaining = 0;
    int cursor = 0;

    void Reset(uint32_t nextRevision, const Filter &filter)
    {
        memset(samples, 0, sizeof(samples));
        current = filter;
        revision = nextRevision;
        lastTargetVersion = filter.version;
        settleRemaining = 0;
        cursor = 0;
    }

    void Process(float sample, const Filter &target, float &left, float &right)
    {
        samples[cursor] = samples[cursor + HistorySize] = sample;
        const float *input = samples + cursor + HistorySize - Taps + 1;
        if(target.version != lastTargetVersion){
            lastTargetVersion = target.version;
            // ~25 ms settling window at 48 kHz (5x the 5 ms smoothing tau).
            // Once settled, stationary voices skip all 288 tap writes per sample.
            settleRemaining = 1200;
        }
        const bool smoothingActive = settleRemaining > 0;
        float output[2] = {};
        if(smoothingActive){
            --settleRemaining;
            for(int ear = 0; ear < 2; ++ear){
#if defined(__aarch64__)
                float32x4_t sum = vdupq_n_f32(0);
                for(int tap = 0; tap < Taps; tap += 4){
                    float32x4_t coeff = vld1q_f32(current.ear[ear] + tap);
                    const float32x4_t goal = vld1q_f32(target.ear[ear] + tap);
                    coeff = vmlaq_n_f32(coeff, vsubq_f32(goal, coeff), 1.0f / 240.0f);
                    vst1q_f32(current.ear[ear] + tap, coeff);
                    sum = vmlaq_f32(sum, coeff, vld1q_f32(input + tap));
                }
                output[ear] = vaddvq_f32(sum);
#elif defined(__SSE2__) || defined(_M_X64)
                __m128 sum = _mm_setzero_ps();
                const __m128 smoothing = _mm_set1_ps(1.0f / 240.0f);
                for(int tap = 0; tap < Taps; tap += 4){
                    __m128 coeff = _mm_loadu_ps(current.ear[ear] + tap);
                    const __m128 goal = _mm_loadu_ps(target.ear[ear] + tap);
                    coeff = _mm_add_ps(coeff, _mm_mul_ps(_mm_sub_ps(goal, coeff), smoothing));
                    _mm_storeu_ps(current.ear[ear] + tap, coeff);
                    sum = _mm_add_ps(sum, _mm_mul_ps(coeff, _mm_loadu_ps(input + tap)));
                }
                const __m128 pairs = _mm_add_ps(sum, _mm_movehl_ps(sum, sum));
                output[ear] = _mm_cvtss_f32(_mm_add_ss(pairs, _mm_shuffle_ps(pairs, pairs, 0x55)));
#else
                for(int tap = 0; tap < Taps; ++tap){
                    float &coeff = current.ear[ear][tap];
                    coeff += (target.ear[ear][tap] - coeff) / 240.0f;
                    output[ear] += coeff * input[tap];
                }
#endif
            }
            if(settleRemaining == 0)
                current = target;
        }else{
            // Fast stationary path: read-only SIMD dot product (zero tap writes).
            for(int ear = 0; ear < 2; ++ear){
#if defined(__aarch64__)
                float32x4_t sum = vdupq_n_f32(0);
                for(int tap = 0; tap < Taps; tap += 4){
                    sum = vmlaq_f32(sum, vld1q_f32(current.ear[ear] + tap), vld1q_f32(input + tap));
                }
                output[ear] = vaddvq_f32(sum);
#elif defined(__SSE2__) || defined(_M_X64)
                __m128 sum = _mm_setzero_ps();
                for(int tap = 0; tap < Taps; tap += 4){
                    sum = _mm_add_ps(sum, _mm_mul_ps(_mm_loadu_ps(current.ear[ear] + tap), _mm_loadu_ps(input + tap)));
                }
                const __m128 pairs = _mm_add_ps(sum, _mm_movehl_ps(sum, sum));
                output[ear] = _mm_cvtss_f32(_mm_add_ss(pairs, _mm_shuffle_ps(pairs, pairs, 0x55)));
#else
                for(int tap = 0; tap < Taps; ++tap)
                    output[ear] += current.ear[ear][tap] * input[tap];
#endif
            }
        }
        cursor = (cursor + 1) % HistorySize;
        left = output[0];
        right = output[1];
    }
};
}
