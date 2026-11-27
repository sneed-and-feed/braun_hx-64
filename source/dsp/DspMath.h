#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>

// Hardware denormal control includes
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#include <pmmintrin.h>
#include <xmmintrin.h>
#elif defined(__aarch64__) || defined(_M_ARM64)
#if defined(_MSC_VER)
#include <arm64intr.h>
#endif
#endif

namespace braun::hx64 {

// ============================================================================
// ScopedNoDenormals: Cross-Platform RAII Hardware FTZ/DAZ Guard
// Mandatory Rule: Instantiate EXCLUSIVELY ONCE at the top of processBlock!
// Never instantiate inside per-sample inner loops.
// ============================================================================
class ScopedNoDenormals {
public:
    ScopedNoDenormals() noexcept {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
        mOldMxcsr = _mm_getcsr();
        _mm_setcsr(mOldMxcsr | 0x8040u); // Bit 15: FTZ (Flush-To-Zero), Bit 6: DAZ (Denormals-Are-Zero)
#elif defined(__aarch64__) || defined(_M_ARM64)
#if defined(_MSC_VER)
        mOldFpcr = _ReadStatusReg(ARM64_FPCR);
        _WriteStatusReg(ARM64_FPCR, mOldFpcr | (1ULL << 24)); // Bit 24: FZ
#elif defined(__GNUC__) || defined(__clang__)
        uint64_t fpcr = 0;
        asm volatile("mrs %0, fpcr" : "=r"(fpcr));
        mOldFpcr = fpcr;
        asm volatile("msr fpcr, %0" : : "r"(fpcr | (1ULL << 24)));
#endif
#endif
    }

    ~ScopedNoDenormals() noexcept {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
        _mm_setcsr(mOldMxcsr);
#elif defined(__aarch64__) || defined(_M_ARM64)
#if defined(_MSC_VER)
        _WriteStatusReg(ARM64_FPCR, mOldFpcr);
#elif defined(__GNUC__) || defined(__clang__)
        asm volatile("msr fpcr, %0" : : "r"(mOldFpcr));
#endif
#endif
    }

    ScopedNoDenormals(const ScopedNoDenormals&) = delete;
    ScopedNoDenormals& operator=(const ScopedNoDenormals&) = delete;

private:
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    unsigned int mOldMxcsr { 0 };
#elif defined(__aarch64__) || defined(_M_ARM64)
    uint64_t mOldFpcr { 0 };
#else
    int mDummy { 0 };
#endif
};

// ============================================================================
// Bitwise IEEE 754 Finite Check & Software Denormal / NaN Flushing
// Immune to aggressive fast-math flags across MSVC, GCC, and Clang.
// ============================================================================
[[nodiscard]] inline bool isFinite(float val) noexcept {
    uint32_t bits = 0;
    std::memcpy(&bits, &val, sizeof(float));
    return ((bits >> 23) & 0xFFu) != 0xFFu;
}

[[nodiscard]] inline bool isFinite(double val) noexcept {
    uint64_t bits = 0;
    std::memcpy(&bits, &val, sizeof(double));
    return ((bits >> 52) & 0x7FFULL) != 0x7FFULL;
}

[[nodiscard]] inline float flushDenormal(float val) noexcept {
    uint32_t bits = 0;
    std::memcpy(&bits, &val, sizeof(float));
    const uint32_t exp = (bits >> 23) & 0xFFu;
    // Exponent 0xFF (255): NaN or Infinity
    // Exponent < 75: |val| < ~2.2e-16 (denormals, subnormals, +/-0.0)
    if (exp == 0xFFu || exp < 75u) [[unlikely]] {
        return 0.0f;
    }
    return val;
}

[[nodiscard]] inline double flushDenormal(double val) noexcept {
    uint64_t bits = 0;
    std::memcpy(&bits, &val, sizeof(double));
    const uint64_t exp = (bits >> 52) & 0x7FFULL;
    // Exponent 0x7FF: NaN or Infinity; Exponent < 923: |val| < ~1e-30
    if (exp == 0x7FFULL || exp < 923ULL) [[unlikely]] {
        return 0.0;
    }
    return val;
}

template <typename T>
[[nodiscard]] inline T safeClamp(T val, T lo, T hi, T fallback = T{}) noexcept {
    if constexpr (std::is_same_v<T, float> || std::is_same_v<T, double>) {
        if (!isFinite(val)) [[unlikely]] {
            return fallback;
        }
    } else {
        if (!std::isfinite(val)) [[unlikely]] {
            return fallback;
        }
    }
    return std::clamp(val, lo, hi);
}

// ============================================================================
// Mathematical Constants
// ============================================================================
inline constexpr float  kPi             = 3.14159265358979323846f;
inline constexpr float  kTwoPi          = 6.28318530717958647692f;
inline constexpr float  kHalfPi         = 1.57079632679489661923f;
inline constexpr float  kInvTwoPi       = 0.15915494309189533577f;
inline constexpr float  kSqrt2          = 1.41421356237309504880f;
inline constexpr float  kPhi            = 1.61803398874989484820f;
inline constexpr float  kGoldenAngleDeg = 137.50776405003785460f;
inline constexpr float  kGoldenAngleRad = 2.39996322972865332223f;
inline constexpr double kPiDouble       = 3.1415926535897932384626433832795;
inline constexpr double kTwoPiDouble    = 6.2831853071795864769252867665590;

// ============================================================================
// AlignedSinLut: 32-Byte Aligned 4096-Point Sine Lookup Table
// Peak linear interpolation error < 3.0e-7 (-130.6 dB), zero allocations.
// Includes a guard wrap element at index kTableSize so linear interpolation
// reads table[i0] and table[i0 + 1] without a second bitmask.
// ============================================================================
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

namespace detail {

inline constexpr size_t kSinLutTableSize = 4096;

struct alignas(32) AlignedSinLutStorage {
    std::array<float, kSinLutTableSize + 1> values {};
};

[[nodiscard]] inline AlignedSinLutStorage makeAlignedSinLutStorage() noexcept {
    AlignedSinLutStorage s {};
    for (size_t i = 0; i < kSinLutTableSize; ++i) {
        const double angle = static_cast<double>(i) * (kTwoPiDouble / static_cast<double>(kSinLutTableSize));
        s.values[i] = static_cast<float>(std::sin(angle));
    }
    s.values[kSinLutTableSize] = s.values[0];
    return s;
}

} // namespace detail

class AlignedSinLut {
public:
    static constexpr size_t kTableSize = detail::kSinLutTableSize;
    static constexpr size_t kMask      = kTableSize - 1;

    using Storage = detail::AlignedSinLutStorage;

    static inline const Storage kStorage = detail::makeAlignedSinLutStorage();

    static inline const float* data() noexcept {
        return kStorage.values.data();
    }

    // Fast linear lookup taking normalized phase in cycles (wraps any finite float)
    [[nodiscard]] static inline float sinNorm(float phase01) noexcept {
        if (!isFinite(phase01)) [[unlikely]] {
            return 0.0f;
        }
        const float scaled = phase01 * static_cast<float>(kTableSize);
        const int idx = static_cast<int>(std::floor(scaled));
        const float frac = scaled - static_cast<float>(idx);
        const size_t i0 = static_cast<size_t>(idx) & kMask;
        const float* const tbl = kStorage.values.data();
        return tbl[i0] + frac * (tbl[i0 + 1] - tbl[i0]);
    }

    // Fast lookup assuming caller guarantees finite phase01 in [0, 1)
    [[nodiscard]] static inline float sinNormUnit(float phase01) noexcept {
        const float scaled = phase01 * static_cast<float>(kTableSize);
        const size_t i0 = static_cast<size_t>(static_cast<int>(scaled)) & kMask;
        const float frac = scaled - static_cast<float>(static_cast<int>(scaled));
        const float* const tbl = kStorage.values.data();
        return tbl[i0] + frac * (tbl[i0 + 1] - tbl[i0]);
    }

    [[nodiscard]] static inline float cosNorm(float phase01) noexcept {
        return sinNorm(phase01 + 0.25f);
    }

    [[nodiscard]] static inline float sinRad(float angleRad) noexcept {
        return sinNorm(angleRad * kInvTwoPi);
    }

    [[nodiscard]] static inline float cosRad(float angleRad) noexcept {
        return sinNorm(angleRad * kInvTwoPi + 0.25f);
    }
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

// ============================================================================
// Fast Branchless XorShift64* PRNG
// Period 2^64 - 1, zero allocations, real-time safe.
// ============================================================================
class FastPRNG {
public:
    constexpr explicit FastPRNG(uint64_t seed = 0x853c49e6748fea9bULL) noexcept
        : mState(seed != 0 ? seed : 0x853c49e6748fea9bULL) {}

    void setSeed(uint64_t seed) noexcept {
        mState = (seed != 0 ? seed : 0x853c49e6748fea9bULL);
    }

    [[nodiscard]] inline uint64_t nextU64() noexcept {
        mState ^= (mState >> 12);
        mState ^= (mState << 25);
        mState ^= (mState >> 27);
        return mState * 0x2545F4914F6CDD1DULL;
    }

    // Returns uniform float in [0, 1)
    [[nodiscard]] inline float nextFloat() noexcept {
        const uint32_t u = static_cast<uint32_t>(nextU64() >> 32);
        return static_cast<float>(u) * (1.0f / 4294967296.0f);
    }

    // Returns uniform float in [-1, +1)
    [[nodiscard]] inline float nextSignedFloat() noexcept {
        return nextFloat() * 2.0f - 1.0f;
    }

    // Irwin-Hall 3-variable bell-curve approximation in [0, 1]
    [[nodiscard]] inline float nextIrwinHall() noexcept {
        return (nextFloat() + nextFloat() + nextFloat()) * (1.0f / 3.0f);
    }

private:
    uint64_t mState { 0x853c49e6748fea9bULL };
};

// ============================================================================
// Audio & Pitch Utility Conversions
// ============================================================================
[[nodiscard]] inline float dbToGain(float db) noexcept {
    if (!isFinite(db)) [[unlikely]] {
        return 0.0f;
    }
    return std::pow(10.0f, db * 0.05f);
}

[[nodiscard]] inline float gainToDb(float gain) noexcept {
    if (!isFinite(gain) || gain <= 1.0e-5f) {
        return -100.0f;
    }
    return 20.0f * std::log10(gain);
}

[[nodiscard]] inline float semitonesToRatio(float semitones) noexcept {
    if (!isFinite(semitones)) [[unlikely]] {
        return 1.0f;
    }
    return std::pow(2.0f, semitones * (1.0f / 12.0f));
}

[[nodiscard]] inline float midiNoteToHz(float midiNote, float a4Hz = 440.0f) noexcept {
    if (!isFinite(midiNote) || !isFinite(a4Hz)) [[unlikely]] {
        return 440.0f;
    }
    return a4Hz * std::pow(2.0f, (midiNote - 69.0f) * (1.0f / 12.0f));
}

[[nodiscard]] inline float smoothstep(float edge0, float edge1, float x) noexcept {
    const float denom = edge1 - edge0;
    if (std::abs(denom) < 1.0e-12f) {
        return (x >= edge1) ? 1.0f : 0.0f;
    }
    const float t = safeClamp((x - edge0) / denom, 0.0f, 1.0f, 0.0f);
    return t * t * (3.0f - 2.0f * t);
}

// ============================================================================
// Interpolation Routines
// ============================================================================
[[nodiscard]] inline float linearInterpolate(float y0, float y1, float frac) noexcept {
    return flushDenormal(y0 + frac * (y1 - y0));
}

// 4-Point, 3rd-Order Hermite Cubic Spline Interpolation (Horner Form)
// Continuous first derivative (C1), minimal high-frequency phase distortion.
[[nodiscard]] inline float interpolateHermite4P3O(float ym1, float y0, float y1, float y2, float mu) noexcept {
    const float c0 = y0;
    const float c1 = 0.5f * (y1 - ym1);
    const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
    const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
    return flushDenormal(((c3 * mu + c2) * mu + c1) * mu + c0);
}

// ============================================================================
// Fast O(N) Householder Reflection Matrix (N = 16) for Modal Percussion
// ============================================================================
inline void applyHouseholderScattering16(std::array<float, 16>& modes, float couplingDepth = 1.0f) noexcept {
    float sum = 0.0f;
    for (size_t i = 0; i < 16; ++i) {
        sum += modes[i];
    }
    const float factor = (couplingDepth * (2.0f / 16.0f)) * sum;
    for (size_t i = 0; i < 16; ++i) {
        modes[i] = flushDenormal(modes[i] - factor);
    }
}

// ============================================================================
// One-Pole Parameter Smoother (Exponential Slewer)
// ============================================================================
class OnePoleSmoother {
public:
    OnePoleSmoother() noexcept = default;

    void reset(float initialValue = 0.0f) noexcept {
        const float v = isFinite(initialValue) ? initialValue : 0.0f;
        mCurrent = v;
        mTarget = v;
    }

    void setSampleRate(float sampleRate) noexcept {
        mSampleRate = (isFinite(sampleRate) && sampleRate > 100.0f) ? sampleRate : 48000.0f;
        updateCoeff();
    }

    void setTimeConstant(float tauSec) noexcept {
        mTau = (isFinite(tauSec) && tauSec > 0.0001f) ? tauSec : 0.0001f;
        updateCoeff();
    }

    void setTarget(float target) noexcept {
        mTarget = isFinite(target) ? target : 0.0f;
    }

    void snapTo(float value) noexcept {
        const float v = isFinite(value) ? value : 0.0f;
        mTarget = v;
        mCurrent = v;
    }

    [[nodiscard]] float getTarget() const noexcept { return mTarget; }
    [[nodiscard]] float getCurrent() const noexcept { return mCurrent; }

    [[nodiscard]] inline float next() noexcept {
        mCurrent += mCoeff * (mTarget - mCurrent);
        if (std::abs(mTarget - mCurrent) < 1.0e-6f) {
            mCurrent = mTarget;
        }
        mCurrent = flushDenormal(mCurrent);
        return mCurrent;
    }

private:
    void updateCoeff() noexcept {
        mCoeff = 1.0f - std::exp(-1.0f / (mSampleRate * mTau));
    }

    float mSampleRate { 48000.0f };
    float mTau        { 0.020f };
    float mCoeff      { 0.001f };
    float mCurrent    { 0.0f };
    float mTarget     { 0.0f };
};

// ============================================================================
// One-Pole Lowpass Filter
// ============================================================================
class OnePoleLowpass {
public:
    void reset(float initialState = 0.0f) noexcept {
        mState = isFinite(initialState) ? initialState : 0.0f;
    }

    void setCutoff(float sampleRate, float cutoffHz) noexcept {
        const float fs = (isFinite(sampleRate) && sampleRate > 100.0f) ? sampleRate : 48000.0f;
        const float cleanFc = isFinite(cutoffHz) ? cutoffHz : 1000.0f;
        const float fc = std::clamp(cleanFc, 1.0f, fs * 0.495f);
        mAlpha = 1.0f - std::exp(-kTwoPi * (fc / fs));
    }

    [[nodiscard]] inline float process(float x) noexcept {
        mState = flushDenormal(mState + mAlpha * (x - mState));
        return mState;
    }

    [[nodiscard]] float getState() const noexcept { return mState; }

private:
    float mAlpha { 0.1f };
    float mState { 0.0f };
};

// ============================================================================
// One-Pole Highpass Filter
// ============================================================================
class OnePoleHighpass {
public:
    void reset() noexcept {
        mPrevX = 0.0f;
        mState = 0.0f;
    }

    void setCutoff(float sampleRate, float cutoffHz) noexcept {
        const float fs = (isFinite(sampleRate) && sampleRate > 100.0f) ? sampleRate : 48000.0f;
        const float cleanFc = isFinite(cutoffHz) ? cutoffHz : 1000.0f;
        const float fc = std::clamp(cleanFc, 1.0f, fs * 0.495f);
        mAlpha = 1.0f / (1.0f + kTwoPi * (fc / fs));
    }

    [[nodiscard]] inline float process(float x) noexcept {
        const float y = mAlpha * (mState + x - mPrevX);
        mPrevX = flushDenormal(x);
        mState = flushDenormal(y);
        return mState;
    }

private:
    float mAlpha { 0.99f };
    float mPrevX { 0.0f };
    float mState { 0.0f };
};

// ============================================================================
// Fixed-Capacity Power-of-Two Delay Line
// Guaranteed zero heap allocations in real-time audio callbacks.
// ============================================================================
template <size_t Capacity>
class FixedDelayLine {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");
    static_assert(Capacity >= 8, "Capacity must be at least 8");

public:
    static constexpr size_t kCapacity = Capacity;
    static constexpr size_t kMask     = Capacity - 1;

    void reset() noexcept {
        mBuffer.fill(0.0f);
        mWriteIndex = 0;
    }

    inline void write(float sample) noexcept {
        mBuffer[mWriteIndex] = flushDenormal(sample);
        mWriteIndex = (mWriteIndex + 1) & kMask;
    }

    // Read with fractional delay using 4-point Hermite cubic interpolation
    [[nodiscard]] inline float readHermite(float delaySamples) const noexcept {
        if (!isFinite(delaySamples)) [[unlikely]] {
            delaySamples = 1.0f;
        }
        const float clampedDelay = std::clamp(delaySamples, 1.0f, static_cast<float>(Capacity - 4));
        const int intDelay = static_cast<int>(std::floor(clampedDelay));
        const float frac = clampedDelay - static_cast<float>(intDelay);

        const size_t base  = (mWriteIndex + Capacity - 1 - static_cast<size_t>(intDelay)) & kMask;
        const size_t idxM1 = (base + 1) & kMask;
        const size_t idx0  = base;
        const size_t idx1  = (base + Capacity - 1) & kMask;
        const size_t idx2  = (base + Capacity - 2) & kMask;

        return interpolateHermite4P3O(mBuffer[idxM1], mBuffer[idx0], mBuffer[idx1], mBuffer[idx2], frac);
    }

    // Read with linear fractional interpolation
    [[nodiscard]] inline float readLinear(float delaySamples) const noexcept {
        if (!isFinite(delaySamples)) [[unlikely]] {
            delaySamples = 0.0f;
        }
        const float clampedDelay = std::clamp(delaySamples, 0.0f, static_cast<float>(Capacity - 2));
        const int intDelay = static_cast<int>(std::floor(clampedDelay));
        const float frac = clampedDelay - static_cast<float>(intDelay);

        const size_t idx0 = (mWriteIndex + Capacity - 1 - static_cast<size_t>(intDelay)) & kMask;
        const size_t idx1 = (idx0 + Capacity - 1) & kMask;

        return linearInterpolate(mBuffer[idx0], mBuffer[idx1], frac);
    }

private:
    std::array<float, Capacity> mBuffer {};
    size_t mWriteIndex { 0 };
};

} // namespace braun::hx64

namespace hx64 = braun::hx64;
