#pragma once

#include "DspMath.h"
#include "Hx64Types.h"

#include <array>
#include <cstddef>

namespace braun::hx64 {

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

// ============================================================================
// Sub-Block Control Parameters for AdditivePartialBank64
// ============================================================================
struct PartialBankConfig {
    float            fundamentalHz    { 55.0f };
    bool             subLockEnable    { true };
    float            subLevel         { 0.70f };
    SubOctaveMode    subOctave        { SubOctaveMode::SameOctave };
    bool             enableSubOsc     { true };
    StereoSpreadMode stereoSpreadMode { StereoSpreadMode::GoldenAngle };
    float            stereoWidth      { 0.65f };
    float            partialDetune    { 0.15f };
    float            spectralFmDepth  { 0.0f };
    SpectralFmRatio  spectralFmRatio  { SpectralFmRatio::Two };
    float            panOffset        { 0.0f };  // [-1, +1] stereo pan/phase rotation
    float            extraReeseDetune { 0.0f };  // Additional L/R micro-detune for Reese spectrum
};

// ============================================================================
// AdditivePartialBank64
// Cache-aligned (32-byte) 64-partial stereo additive oscillator bank using
// AlignedSinLut. Features 32-sample sub-block spectral updates with per-sample
// linear amplitude ramping, compact active-partial compaction with O(1) inactive
// phase advance, zero-drift Harmonic FM / Phase Warp, mono-locked sub anchor
// (< 120 Hz phase-coherent mono + optional -1 oct pure sine sub), 4 stereo
// spread modes (Mono, GoldenAngle, OddEven, ReeseDetune), and automatic C1
// smoothstep Nyquist rolloff (0.45*fs -> 0.485*fs).
// Strictly zero heap allocations, real-time safe.
// ============================================================================
class alignas(32) AdditivePartialBank64 {
public:
    static constexpr int   kSubBlockSize      = 32;
    static constexpr float kBankOutputGain    = 0.42f;
    static constexpr float kMaxFmIndexCycles  = 1.25f; // ~7.85 rad peak phase warp

    AdditivePartialBank64() noexcept = default;

    void prepare(double sampleRate) noexcept;
    void reset() noexcept;

    // Resets oscillator phases cleanly to zero-crossing without clearing sample rate.
    void resetPhases() noexcept;

    // Updates partial frequencies, stereo spread, mono sub anchor, Nyquist rolloff,
    // and linear amplitude ramp slopes for the next subBlockSamples (1..kSubBlockSize).
    void updateSubBlock(const float* ratios64,
                        const float* targetAmpL64,
                        const float* targetAmpR64,
                        const PartialBankConfig& cfg,
                        int subBlockSamples) noexcept;

    // Renders subBlockSamples (1..kSubBlockSize) into outL and outR (overwrites buffers).
    void renderSubBlock(float* outL, float* outR, int subBlockSamples) noexcept;

    // Returns current per-partial target/ramped energies for UI telemetry.
    [[nodiscard]] const std::array<float, kNumBassPartials>& getPartialEnergyL() const noexcept {
        return mPartialEnergyL;
    }

    [[nodiscard]] const std::array<float, kNumBassPartials>& getPartialEnergyR() const noexcept {
        return mPartialEnergyR;
    }

    [[nodiscard]] const std::array<float, kNumBassPartials>& getCurrentFreqsHz() const noexcept {
        return mFreqHz;
    }

private:
    float mSampleRate        { 48000.0f };
    float mInvSampleRate     { 1.0f / 48000.0f };
    float mFreqToPhaseIncU32 { 89478.484f }; // 2^32 / sampleRate
    float mEnergyAlpha       { 0.25f };
    int   mActiveListCount   { 0 };

    bool     mFmActive           { false };
    float    mCurrentFmDepth     { 0.0f };
    float    mTargetFmDepth      { 0.0f };
    float    mFmDepthStep        { 0.0f };
    uint32_t mCoherentFmPhase    { 0u };
    uint32_t mCoherentFmPhaseInc { 0u };

    // Dedicated mono-locked -1 oct pure sine sub oscillator
    double mSubPhase     { 0.0 };
    double mSubPhaseInc  { 0.0 };
    float  mSubAmp       { 0.0f };
    float  mSubAmpStep   { 0.0f };
    bool   mSubOscActive { false };

    // Compact list of audible partial indices for O(active) rendering
    alignas(32) std::array<uint8_t, kNumBassPartials> mActiveIndices {};

    // Cache-aligned 64-partial state arrays (32-bit branchless phase accumulators)
    alignas(32) std::array<uint32_t, kNumBassPartials> mPhaseL {};
    alignas(32) std::array<uint32_t, kNumBassPartials> mPhaseR {};
    alignas(32) std::array<uint32_t, kNumBassPartials> mPhaseIncL {};
    alignas(32) std::array<uint32_t, kNumBassPartials> mPhaseIncR {};

    alignas(32) std::array<float, kNumBassPartials>    mFmNyquistScale {};

    alignas(32) std::array<float, kNumBassPartials> mAmpL {};
    alignas(32) std::array<float, kNumBassPartials> mAmpR {};
    alignas(32) std::array<float, kNumBassPartials> mAmpStepL {};
    alignas(32) std::array<float, kNumBassPartials> mAmpStepR {};

    alignas(32) std::array<float, kNumBassPartials> mPhaseOffsetR {};
    alignas(32) std::array<float, kNumBassPartials> mPhaseOffsetRStep {};
    alignas(32) std::array<uint8_t, kNumBassPartials> mMonoPhaseLocked {};

    alignas(32) std::array<float, kNumBassPartials> mFreqHz {};
    alignas(32) std::array<float, kNumBassPartials> mPartialEnergyL {};
    alignas(32) std::array<float, kNumBassPartials> mPartialEnergyR {};
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace braun::hx64
