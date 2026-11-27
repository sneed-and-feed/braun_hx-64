#pragma once

#include "DspMath.h"
#include "Hx64Types.h"

#include <array>

namespace braun::hx64 {

// ============================================================================
// Calibrated 3-Formant Vocal & Electronic Growl Target Table
// ============================================================================
struct FormantPreset {
    std::array<float, 3> freqHz;
    std::array<float, 3> bwHz;
    std::array<float, 3> gain;
};

// ============================================================================
// SpectralFilterParams: Evaluated per 16-sample sub-block at control rate
// ============================================================================
struct SpectralFilterParams {
    SpectralFilterMode mode          { SpectralFilterMode::LP24 };
    float              cutoffHz      { 1600.0f };
    float              resonance     { 0.30f };
    float              formantVowel  { 0.0f };  // [0..1] across A,E,I,O,U,YOI,WUB,MONSTER
    float              formantShift  { 0.0f };  // [-12..+12] semitones
    float              oddEvenTilt   { 0.0f };  // [-1..+1] (-1 = odd/square, +1 = even/octave)
    float              spectralBlur  { 0.0f };  // [0..1] 3-tap adjacent partial smoothing
    bool               preserveSub   { false }; // Keeps partial 0 unblurred when true
};

// ============================================================================
// SpectralFilters
// Operates directly on cache-aligned 64-partial stereo amplitude arrays
// (ampL[64], ampR[64]) and frequencies (freqHz[64]) at 16-sample control rate.
// Zero heap allocations, strictly finite outputs, sample-rate invariant.
// ============================================================================
class SpectralFilters {
public:
    static constexpr size_t kNumFormantVowels = 8; // A, E, I, O, U, YOI, WUB, MONSTER

    // Interpolates the 3 formant center frequencies (Hz), bandwidths (Hz), and peak gains
    // for formantVowel in [0..1] and formantShift in [-12..+12] semitones.
    static void computeFormantPeaks(float formantVowel,
                                    float formantShiftSemi,
                                    std::array<float, 3>& outFreqHz,
                                    std::array<float, 3>& outBwHz,
                                    std::array<float, 3>& outGain) noexcept;

    // Evaluates the scalar spectral filter gain at a single partial frequency freqHz.
    [[nodiscard]] static float evaluateFilterGain(SpectralFilterMode mode,
                                                  float freqHz,
                                                  float cutoffHz,
                                                  float resonance,
                                                  const std::array<float, 3>& formantFreqHz,
                                                  const std::array<float, 3>& formantBwHz,
                                                  const std::array<float, 3>& formantGain) noexcept;

    // Applies the full spectral sculpting stage in-place to ampL[64] and ampR[64]:
    //   1. Odd/Even harmonic tilt
    //   2. Spectral Filter (LP24, LP96Brick, BandPass, VowelFormant, Comb, Phaser)
    //   3. User partialMask[64] (if non-null)
    //   4. Spectral Blur (3-tap smoothing across adjacent partial energies)
    static void applyInPlace(float* ampL64,
                             float* ampR64,
                             const float* freqHz64,
                             const SpectralFilterParams& params,
                             const float* partialMask64 = nullptr) noexcept;
};

} // namespace braun::hx64
