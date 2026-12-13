#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include "QuestHrtfProfiles.h"
#if defined(__aarch64__)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

// Measured, diffuse-field equalized MIT KEMAR HRIRs with Minimum-Phase +
// Fractional ITD decomposition. Positive azimuth is clockwise toward the RIGHT
// ear; game listener X points LEFT.
//
// Each raw HRIR is decomposed once (per table) via the real cepstrum into:
//   1. A minimum-phase FIR kernel (identical magnitude / pinna cues, main
//      energy aligned at tap 0), and
//   2. A continuous sub-sample arrival delay (ITD) in samples.
//
// Interpolating minimum-phase kernels and scalar delays separately eliminates
// double-pulse comb filtering both between elevation/azimuth grid points and
// during rapid head rotation, while head-size profiles scale ITD cleanly
// without warping pinna spectral notches.
namespace QuestHrtf {
constexpr int Taps = 144;
constexpr int HistorySize = 256;
constexpr int DelayBufSize = 128;
constexpr int MaxDelaySamples = 64;
struct Ring { int count, offset; };
#include "QuestHrtfData.inc"

struct Filter {
    // Reconstructed causal reversed FIR (kept for diagnostic/test inspection).
    float ear[2][Taps] = {};
    // Minimum-phase reversed FIR (energy aligned at tap 0, zero excess delay).
    float minEar[2][Taps] = {};
    // Continuous fractional arrival delay in samples for each ear.
    float delay[2] = {};
    uint32_t version = 0;
    bool active = false;
};

namespace Detail {

constexpr int kFftSize = 256;
constexpr double kPi = 3.14159265358979323846;

inline void Fft256(double re[kFftSize], double im[kFftSize], bool inverse)
{
    for(int i = 1, j = 0; i < kFftSize; ++i){
        int bit = kFftSize >> 1;
        for(; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if(i < j){
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    const double sign = inverse ? 1.0 : -1.0;
    for(int len = 2; len <= kFftSize; len <<= 1){
        const double ang = sign * 2.0 * kPi / double(len);
        const double wLenRe = std::cos(ang);
        const double wLenIm = std::sin(ang);
        for(int i = 0; i < kFftSize; i += len){
            double wRe = 1.0, wIm = 0.0;
            const int half = len >> 1;
            for(int j = 0; j < half; ++j){
                const double uRe = re[i + j];
                const double uIm = im[i + j];
                const double vRe = re[i + j + half] * wRe - im[i + j + half] * wIm;
                const double vIm = re[i + j + half] * wIm + im[i + j + half] * wRe;
                re[i + j] = uRe + vRe;
                im[i + j] = uIm + vIm;
                re[i + j + half] = uRe - vRe;
                im[i + j + half] = uIm - vIm;
                const double nextWRe = wRe * wLenRe - wIm * wLenIm;
                wIm = wRe * wLenIm + wIm * wLenRe;
                wRe = nextWRe;
            }
        }
    }
    if(inverse){
        constexpr double invN = 1.0 / double(kFftSize);
        for(int i = 0; i < kFftSize; ++i){
            re[i] *= invN;
            im[i] *= invN;
        }
    }
}

// 3-point causal Lagrange fractional delay evaluation (100% causal for all
// delay >= 0, zero future reads). Evaluates y(t - (iDelay + frac)) from
// y0 = y(t - iDelay), y1 = y(t - iDelay - 1), y2 = y(t - iDelay - 2).
inline float EvalCausalLagrange3(float y0, float y1, float y2, float frac)
{
    if(frac < 1e-6f)
        return y0;
    const float l0 = 0.5f * (frac - 1.0f) * (frac - 2.0f);
    const float l1 = -frac * (frac - 2.0f);
    const float l2 = 0.5f * frac * (frac - 1.0f);
    return l0 * y0 + l1 * y1 + l2 * y2;
}

inline float SampleCausalDelayed(const float *buf, int count, int outTap, float delay)
{
    const float d = std::max(0.0f, std::min(float(MaxDelaySamples), delay));
    const int iDelay = int(d);
    const float frac = d - float(iDelay);
    auto at = [buf, count](int idx) -> float {
        return (idx >= 0 && idx < count) ? buf[idx] : 0.0f;
    };
    const int base = outTap - iDelay;
    return EvalCausalLagrange3(at(base), at(base - 1), at(base - 2), frac);
}

// Decomposes a causal Taps-length HRIR into a minimum-phase FIR (energy aligned
// at tap 0, identical magnitude spectrum) plus a sub-sample fractional delay.
inline void DecomposeMinPhaseAndDelay(const float raw[Taps], float minOut[Taps], float &delayOut)
{
    double energy = 0.0;
    for(int i = 0; i < Taps; ++i)
        energy += double(raw[i]) * double(raw[i]);
    if(energy < 1e-12){
        std::memset(minOut, 0, sizeof(float) * Taps);
        delayOut = 0.0f;
        return;
    }

    double hRe[kFftSize] = {};
    double hIm[kFftSize] = {};
    for(int i = 0; i < Taps; ++i)
        hRe[i] = double(raw[i]);
    Fft256(hRe, hIm, false);

    // Real cepstrum: c = IFFT(log |H|).
    double cepRe[kFftSize] = {};
    double cepIm[kFftSize] = {};
    for(int k = 0; k < kFftSize; ++k){
        const double mag2 = hRe[k] * hRe[k] + hIm[k] * hIm[k];
        cepRe[k] = 0.5 * std::log(std::max(mag2, 1e-12));
    }
    Fft256(cepRe, cepIm, true);

    // Causal minimum-phase lifter in cepstral domain.
    for(int n = 1; n < kFftSize / 2; ++n)
        cepRe[n] *= 2.0;
    for(int n = kFftSize / 2 + 1; n < kFftSize; ++n)
        cepRe[n] = 0.0;
    std::memset(cepIm, 0, sizeof(cepIm));

    Fft256(cepRe, cepIm, false);
    double mRe[kFftSize] = {};
    double mIm[kFftSize] = {};
    for(int k = 0; k < kFftSize; ++k){
        const double mag = std::exp(cepRe[k]);
        mRe[k] = mag * std::cos(cepIm[k]);
        mIm[k] = mag * std::sin(cepIm[k]);
    }

    // Cross-correlation R = IFFT(H * conj(H_min)) finds exact excess-phase lag.
    double xcorrRe[kFftSize] = {};
    double xcorrIm[kFftSize] = {};
    for(int k = 0; k < kFftSize; ++k){
        xcorrRe[k] = hRe[k] * mRe[k] + hIm[k] * mIm[k];
        xcorrIm[k] = hIm[k] * mRe[k] - hRe[k] * mIm[k];
    }
    Fft256(xcorrRe, xcorrIm, true);

    int bestLag = 0;
    double bestAbs = -1.0;
    const int searchLimit = std::min(Taps - 1, MaxDelaySamples);
    for(int lag = 0; lag <= searchLimit; ++lag){
        const double a = std::fabs(xcorrRe[lag]);
        if(a > bestAbs){
            bestAbs = a;
            bestLag = lag;
        }
    }
    const float polarity = (xcorrRe[bestLag] < 0.0) ? -1.0f : 1.0f;

    // 3-point parabolic refinement for sub-sample fractional delay.
    double fracOffset = 0.0;
    if(bestLag > 0 && bestLag < searchLimit){
        const double y0 = std::fabs(xcorrRe[bestLag - 1]);
        const double y1 = std::fabs(xcorrRe[bestLag]);
        const double y2 = std::fabs(xcorrRe[bestLag + 1]);
        const double denom = y0 - 2.0 * y1 + y2;
        if(denom < -1e-12){
            fracOffset = std::max(-0.5, std::min(0.5, 0.5 * (y0 - y2) / denom));
        }
    }
    delayOut = float(std::max(0.0, std::min(double(MaxDelaySamples), double(bestLag) + fracOffset)));

    // Time-domain minimum-phase kernel.
    Fft256(mRe, mIm, true);
    for(int i = 0; i < Taps; ++i)
        minOut[i] = float(mRe[i]) * polarity;
}

struct MinPhaseTable {
    std::vector<float> minTaps; // [368][2][Taps]
    std::vector<float> delays;  // [368][2]
    bool built = false;

    void BuildFromBuiltin()
    {
        constexpr size_t count = QuestHrtfProfiles::kExpectedResponses;
        minTaps.resize(count * 2u * size_t(Taps));
        delays.resize(count * 2u);
        for(size_t r = 0; r < count; ++r){
            for(int ear = 0; ear < 2; ++ear){
                float raw[Taps];
                for(int tap = 0; tap < Taps; ++tap)
                    raw[tap] = float(Responses[r][ear][tap]) / 32768.0f;
                float *dst = &minTaps[(r * 2u + size_t(ear)) * size_t(Taps)];
                DecomposeMinPhaseAndDelay(raw, dst, delays[r * 2u + size_t(ear)]);
            }
        }
        built = true;
    }

    void BuildFromCustom(const QuestHrtfProfiles::CustomHrirTable &custom)
    {
        if(!custom.loaded){
            built = false;
            minTaps.clear();
            delays.clear();
            return;
        }
        constexpr size_t count = QuestHrtfProfiles::kExpectedResponses;
        minTaps.resize(count * 2u * size_t(Taps));
        delays.resize(count * 2u);
        for(size_t r = 0; r < count; ++r){
            for(int ear = 0; ear < 2; ++ear){
                float raw[Taps];
                for(int tap = 0; tap < Taps; ++tap)
                    raw[tap] = float(custom.At(int(r), ear, tap)) / 32768.0f;
                float *dst = &minTaps[(r * 2u + size_t(ear)) * size_t(Taps)];
                DecomposeMinPhaseAndDelay(raw, dst, delays[r * 2u + size_t(ear)]);
            }
        }
        built = true;
    }

    void Lookup(const Ring &ring, int azimuth, int ear, const float *&tapsOut, float &delayOut) const
    {
        azimuth %= ring.count;
        if(azimuth < 0) azimuth += ring.count;
        if(azimuth > ring.count / 2){
            azimuth = ring.count - azimuth;
            ear = 1 - ear;
        }
        const size_t idx = size_t(ring.offset + azimuth) * 2u + size_t(ear);
        tapsOut = &minTaps[idx * size_t(Taps)];
        delayOut = delays[idx];
    }
};

inline const MinPhaseTable &BuiltinMinPhaseTable()
{
    static const MinPhaseTable table = []() {
        MinPhaseTable t;
        t.BuildFromBuiltin();
        return t;
    }();
    return table;
}

inline MinPhaseTable &CustomMinPhaseTableStorage()
{
    static MinPhaseTable table;
    return table;
}

} // namespace Detail

inline std::atomic<int> &ActiveProfileStorage()
{
    static std::atomic<int> profile{int(QuestHrtfProfiles::HRTF_PROFILE_KEMAR)};
    return profile;
}

inline std::atomic<uint32_t> &TableGenerationStorage()
{
    static std::atomic<uint32_t> generation{1};
    return generation;
}

inline QuestHrtfProfiles::CustomHrirTable &CustomTableStorage()
{
    static QuestHrtfProfiles::CustomHrirTable table;
    return table;
}

inline void SetHeadProfile(QuestHrtfProfiles::HrtfHeadProfile profile)
{
    const int clamped = int(QuestHrtfProfiles::ClampProfile(profile));
    if(ActiveProfileStorage().exchange(clamped, std::memory_order_relaxed) != clamped)
        TableGenerationStorage().fetch_add(1u, std::memory_order_relaxed);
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
    Detail::MinPhaseTable decomposed;
    decomposed.BuildFromCustom(loaded);
    CustomTableStorage() = std::move(loaded);
    Detail::CustomMinPhaseTableStorage() = std::move(decomposed);
    TableGenerationStorage().fetch_add(1u, std::memory_order_relaxed);
    return true;
}

inline bool HasCustomTable()
{
    return CustomTableStorage().loaded && Detail::CustomMinPhaseTableStorage().built;
}

inline void ClearCustomTable()
{
    CustomTableStorage().loaded = false;
    CustomTableStorage().samples.clear();
    Detail::CustomMinPhaseTableStorage().built = false;
    Detail::CustomMinPhaseTableStorage().minTaps.clear();
    Detail::CustomMinPhaseTableStorage().delays.clear();
    TableGenerationStorage().fetch_add(1u, std::memory_order_relaxed);
}

struct FilterCacheKey {
    uint32_t generation = 0;
    int16_t azimuthHalfDeg = 0;
    int16_t elevationHalfDeg = 0;
    uint16_t nearFieldCm = 0;
    uint8_t active = 0;

    bool operator==(const FilterCacheKey &other) const
    {
        return generation == other.generation &&
            azimuthHalfDeg == other.azimuthHalfDeg &&
            elevationHalfDeg == other.elevationHalfDeg &&
            nearFieldCm == other.nearFieldCm &&
            active == other.active;
    }
    bool operator!=(const FilterCacheKey &other) const { return !(*this == other); }
};

inline FilterCacheKey MakeFilterCacheKey(float left, float forward, float up, bool spatial)
{
    FilterCacheKey key;
    key.generation = TableGenerationStorage().load(std::memory_order_relaxed);
    const double horizontal = std::hypot(double(left), double(forward));
    const double distance = std::hypot(horizontal, double(up));
    const bool active = spatial && std::isfinite(horizontal) && std::isfinite(up) &&
        distance > 0.01;
    key.active = active ? 1u : 0u;
    if(!active)
        return key;
    constexpr double Degrees = 57.29577951308232;
    double azimuth = std::atan2(-double(left), double(forward)) * Degrees;
    if(azimuth < 0.0) azimuth += 360.0;
    const double elevDeg = std::max(-40.0, std::min(90.0,
        std::atan2(double(up), horizontal) * Degrees));
    // Quantize to 0.5-degree angular bins (10x finer than the 5-degree KEMAR grid)
    // and 1 cm near-field bins below 1.45 m so stationary/straight-approaching
    // emitters skip redundant 288-tap HRIR rebuilds and audio-thread smoothing churn.
    key.azimuthHalfDeg = int16_t(std::lround(azimuth * 2.0) % 720);
    key.elevationHalfDeg = int16_t(std::lround(elevDeg * 2.0));
    key.nearFieldCm = (distance < 1.45)
        ? uint16_t(std::max(0L, std::min(254L, std::lround(distance * 100.0))))
        : uint16_t(255u);
    return key;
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

inline void Build(Filter &filter, float left, float forward, float up, bool spatial,
                  bool reconstructCausalEar = true)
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
    const Detail::MinPhaseTable &table = useCustom
        ? Detail::CustomMinPhaseTableStorage()
        : Detail::BuiltinMinPhaseTable();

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

    const Ring &ringLow = Rings[low];
    const Ring &ringHigh = Rings[high];
    const double bearingLow = azimuth * ringLow.count / 360.0;
    const int firstLow = int(bearingLow);
    const float fracLow = float(bearingLow - firstLow);
    const double bearingHigh = azimuth * ringHigh.count / 360.0;
    const int firstHigh = int(bearingHigh);
    const float fracHigh = float(bearingHigh - firstHigh);

    const float w00 = (1.0f - fracLow) * (1.0f - vertical);
    const float w01 = fracLow * (1.0f - vertical);
    const float w10 = (1.0f - fracHigh) * vertical;
    const float w11 = fracHigh * vertical;

    float interpMin[2][Taps];
    float interpDelay[2] = {};
    for(int ear = 0; ear < 2; ++ear){
        const float *t00 = nullptr, *t01 = nullptr, *t10 = nullptr, *t11 = nullptr;
        float d00 = 0.0f, d01 = 0.0f, d10 = 0.0f, d11 = 0.0f;
        table.Lookup(ringLow,  firstLow,      ear, t00, d00);
        table.Lookup(ringLow,  firstLow + 1,  ear, t01, d01);
        table.Lookup(ringHigh, firstHigh,     ear, t10, d10);
        table.Lookup(ringHigh, firstHigh + 1, ear, t11, d11);

        // Interpolate minimum-phase kernels separately from arrival delays so
        // inter-grid directions never suffer double-pulse comb filtering.
        for(int tap = 0; tap < Taps; ++tap){
            interpMin[ear][tap] =
                t00[tap] * w00 + t01[tap] * w01 + t10[tap] * w10 + t11[tap] * w11;
        }
        interpDelay[ear] = d00 * w00 + d01 * w01 + d10 * w10 + d11 * w11;
    }

    // Scale interaural time difference (ITD) by head-size profile without
    // pitch-warping pinna spectral notches.
    const float meanDelay = 0.5f * (interpDelay[0] + interpDelay[1]);
    for(int ear = 0; ear < 2; ++ear){
        const float itdOffset = interpDelay[ear] - meanDelay;
        const float scaledDelay = std::max(0.0f,
            std::min(float(MaxDelaySamples), meanDelay + itdOffset * timeScale));
        filter.delay[ear] = scaledDelay;
        const float gain = earGain[ear];
        for(int tap = 0; tap < Taps; ++tap){
            // Reverse minimum-phase FIR for contiguous SIMD convolution.
            filter.minEar[ear][Taps - 1 - tap] = interpMin[ear][tap] * gain;
            if(reconstructCausalEar){
                // Reconstruct causal fractional-delayed FIR for inspection/tests.
                filter.ear[ear][Taps - 1 - tap] =
                    Detail::SampleCausalDelayed(interpMin[ear], Taps, tap, scaledDelay) * gain;
            }
        }
    }
}

struct History {
    float samples[HistorySize * 2] = {};
    // Per-ear output ring for continuous fractional ITD delay (comb-filter-free
    // head rotation and Doppler-smooth ITD glides).
    float earBuf[2][DelayBufSize * 2] = {};
    Filter current;
    uint32_t revision = ~uint32_t(0);
    uint32_t lastTargetVersion = ~uint32_t(0);
    int settleRemaining = 0;
    int cursor = 0;
    int delayCursor = 0;

    void Reset(uint32_t nextRevision, const Filter &filter)
    {
        memset(samples, 0, sizeof(samples));
        memset(earBuf, 0, sizeof(earBuf));
        current = filter;
        revision = nextRevision;
        lastTargetVersion = filter.version;
        settleRemaining = 0;
        cursor = 0;
        delayCursor = 0;
    }

    static inline float ReadFractionalDelay(const float *ring, int cur, float delay)
    {
        const float d = std::max(0.0f, std::min(float(MaxDelaySamples), delay));
        const int iDelay = int(d);
        const float frac = d - float(iDelay);
        const int base = cur + DelayBufSize - iDelay;
        return Detail::EvalCausalLagrange3(ring[base], ring[base - 1], ring[base - 2], frac);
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
        float minOut[2] = {};
        if(smoothingActive){
            --settleRemaining;
            for(int ear = 0; ear < 2; ++ear){
#if defined(__aarch64__)
                float32x4_t sum = vdupq_n_f32(0);
                for(int tap = 0; tap < Taps; tap += 4){
                    float32x4_t coeff = vld1q_f32(current.minEar[ear] + tap);
                    const float32x4_t goal = vld1q_f32(target.minEar[ear] + tap);
                    coeff = vmlaq_n_f32(coeff, vsubq_f32(goal, coeff), 1.0f / 240.0f);
                    vst1q_f32(current.minEar[ear] + tap, coeff);
                    sum = vmlaq_f32(sum, coeff, vld1q_f32(input + tap));
                }
                minOut[ear] = vaddvq_f32(sum);
#elif defined(__SSE2__) || defined(_M_X64)
                __m128 sum = _mm_setzero_ps();
                const __m128 smoothing = _mm_set1_ps(1.0f / 240.0f);
                for(int tap = 0; tap < Taps; tap += 4){
                    __m128 coeff = _mm_loadu_ps(current.minEar[ear] + tap);
                    const __m128 goal = _mm_loadu_ps(target.minEar[ear] + tap);
                    coeff = _mm_add_ps(coeff, _mm_mul_ps(_mm_sub_ps(goal, coeff), smoothing));
                    _mm_storeu_ps(current.minEar[ear] + tap, coeff);
                    sum = _mm_add_ps(sum, _mm_mul_ps(coeff, _mm_loadu_ps(input + tap)));
                }
                const __m128 pairs = _mm_add_ps(sum, _mm_movehl_ps(sum, sum));
                minOut[ear] = _mm_cvtss_f32(_mm_add_ss(pairs, _mm_shuffle_ps(pairs, pairs, 0x55)));
#else
                for(int tap = 0; tap < Taps; ++tap){
                    float &coeff = current.minEar[ear][tap];
                    coeff += (target.minEar[ear][tap] - coeff) / 240.0f;
                    minOut[ear] += coeff * input[tap];
                }
#endif
                current.delay[ear] += (target.delay[ear] - current.delay[ear]) / 240.0f;
            }
            if(settleRemaining == 0)
                current = target;
        }else{
            // Fast stationary path: read-only SIMD dot product (zero tap writes).
            for(int ear = 0; ear < 2; ++ear){
#if defined(__aarch64__)
                float32x4_t sum = vdupq_n_f32(0);
                for(int tap = 0; tap < Taps; tap += 4){
                    sum = vmlaq_f32(sum, vld1q_f32(current.minEar[ear] + tap), vld1q_f32(input + tap));
                }
                minOut[ear] = vaddvq_f32(sum);
#elif defined(__SSE2__) || defined(_M_X64)
                __m128 sum = _mm_setzero_ps();
                for(int tap = 0; tap < Taps; tap += 4){
                    sum = _mm_add_ps(sum, _mm_mul_ps(_mm_loadu_ps(current.minEar[ear] + tap), _mm_loadu_ps(input + tap)));
                }
                const __m128 pairs = _mm_add_ps(sum, _mm_movehl_ps(sum, sum));
                minOut[ear] = _mm_cvtss_f32(_mm_add_ss(pairs, _mm_shuffle_ps(pairs, pairs, 0x55)));
#else
                for(int tap = 0; tap < Taps; ++tap)
                    minOut[ear] += current.minEar[ear][tap] * input[tap];
#endif
            }
        }

        // Apply continuous fractional ITD delay per ear.
        earBuf[0][delayCursor] = earBuf[0][delayCursor + DelayBufSize] = minOut[0];
        earBuf[1][delayCursor] = earBuf[1][delayCursor + DelayBufSize] = minOut[1];
        left  = ReadFractionalDelay(earBuf[0], delayCursor, current.delay[0]);
        right = ReadFractionalDelay(earBuf[1], delayCursor, current.delay[1]);

        cursor = (cursor + 1) % HistorySize;
        delayCursor = (delayCursor + 1) % DelayBufSize;
    }
};
}
