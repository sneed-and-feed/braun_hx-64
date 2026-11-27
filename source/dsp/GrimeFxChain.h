#pragma once

#include "DspMath.h"
#include "Hx64Types.h"

#include <array>
#include <cstddef>
#include <vector>

namespace braun::hx64 {

// ============================================================================
// 1. ZdfWaspFilter: 6-Mode Stereo ZDF Wasp/SVF Resonant Filter
// Modes: LP12, LP24Fat (4069UB CMOS saturation), LpNotch, DoubleNotch, BP24, HP24
// Double-precision trapezoidal TPT integration + block-rate linear coefficient ramping.
// ============================================================================
class ZdfWaspFilter {
public:
    ZdfWaspFilter() noexcept = default;

    void prepare(double sampleRate) noexcept;
    void reset() noexcept;

    void processSample(float inL, float inR,
                       float& outL, float& outR,
                       float cutoffHz, float resonance,
                       ZdfFilterMode mode, float cutoffModOct = 0.0f) noexcept;

    void processBlock(float* bufL, float* bufR, int numSamples,
                      float cutoffHz, float resonance,
                      ZdfFilterMode mode, float cutoffModOct = 0.0f) noexcept;

private:
    struct SvfStage {
        double s1 { 0.0 };
        double s2 { 0.0 };

        void reset() noexcept {
            s1 = 0.0;
            s2 = 0.0;
        }

        inline void step(double in, double g, double k,
                         double& lp, double& bp, double& hp, double& notch) noexcept {
            const double d = 1.0 + g * (g + k);
            hp = (in - (g + k) * s1 - s2) / d;
            const double v1 = g * hp;
            bp = v1 + s1;
            s1 = bp + v1;
            const double v2 = g * bp;
            lp = v2 + s2;
            s2 = lp + v2;
            notch = hp + lp;

            s1 = std::clamp(flushDenormal(s1), -12.0, 12.0);
            s2 = std::clamp(flushDenormal(s2), -12.0, 12.0);
        }
    };

    struct Channel {
        SvfStage stage1;
        SvfStage stage2;
        void reset() noexcept {
            stage1.reset();
            stage2.reset();
        }
        [[nodiscard]] float stepMode(double inD, double g, double k,
                                     double dblG1, double dblG2,
                                     ZdfFilterMode mode) noexcept;
    };

    double mSampleRate { 48000.0 };
    Channel mChL;
    Channel mChR;

    bool mFirstBlock { true };
    ZdfFilterMode mLastMode { ZdfFilterMode::LP24Fat };
    double mCurrentG     { 0.1 };
    double mCurrentK     { 1.6 };
    double mCurrentDblG1 { 0.07 };
    double mCurrentDblG2 { 0.14 };
};

// ============================================================================
// 2. LinkwitzRiley4Crossover: Phase-Coherent 4th-Order Linkwitz-Riley Filter
// LP4 + HP4 sums to an exact 2nd-order Butterworth all-pass (0.000 dB flat).
// ============================================================================
class LinkwitzRiley4Crossover {
public:
    void prepare(double sampleRate, double cutoffHz) noexcept;
    void reset() noexcept;

    inline void split(float in, float& lowOut, float& highOut) noexcept {
        const double x = isFinite(in) ? static_cast<double>(in) : 0.0;
        const double lp = mLp2.process(mLp1.process(x));
        const double hp = mHp2.process(mHp1.process(x));
        lowOut  = flushDenormal(static_cast<float>(lp));
        highOut = flushDenormal(static_cast<float>(hp));
    }

    // Matched 2nd-order Butterworth all-pass for 3-band phase alignment
    [[nodiscard]] inline float processPhaseMatchAllPass(float in) noexcept {
        const double x = isFinite(in) ? static_cast<double>(in) : 0.0;
        return flushDenormal(static_cast<float>(mAllPass.process(x)));
    }

private:
    struct BiquadD {
        double b0 { 1.0 }, b1 { 0.0 }, b2 { 0.0 }, a1 { 0.0 }, a2 { 0.0 };
        double s1 { 0.0 }, s2 { 0.0 };

        void reset() noexcept { s1 = 0.0; s2 = 0.0; }

        [[nodiscard]] inline double process(double x) noexcept {
            const double y = b0 * x + s1;
            s1 = flushDenormal(b1 * x - a1 * y + s2);
            s2 = flushDenormal(b2 * x - a2 * y);
            return flushDenormal(y);
        }
    };

    BiquadD mLp1;
    BiquadD mLp2;
    BiquadD mHp1;
    BiquadD mHp2;
    BiquadD mAllPass;
};

// ============================================================================
// 3. OversampledGrimeShaper4x: 4x Polyphase Kaiser FIR + 5 Grime Modes + Tone
// Exact 16-sample base-rate latency allows exact integer sub-crossover alignment.
// ============================================================================
class OversampledGrimeShaper4x {
public:
    static constexpr size_t kFactor          = 4;
    static constexpr size_t kNumTaps         = 65; // Symmetric around tap 32
    static constexpr size_t kPhaseTaps       = 17; // ceil(65 / 4)
    static constexpr int    kLatencySamples  = 16; // 8 up + 8 down = exact 16.0 base samples

    OversampledGrimeShaper4x() noexcept;

    void prepare(double sampleRate) noexcept;
    void reset() noexcept;

    void processStereoSample(float inL, float inR,
                             float& outL, float& outR,
                             GrimeMode mode, float drive, float tone) noexcept;

    void processBlock(float* bufL, float* bufR, int numSamples,
                      GrimeMode mode, float drive, float tone) noexcept;

private:
    struct ChannelState {
        std::array<float, kPhaseTaps> upHist {};
        size_t upIdx { 0 };
        std::array<float, kNumTaps> downHist {};
        size_t downIdx { 0 };
        OnePoleHighpass dcBlocker;
        OnePoleLowpass  toneLp;
        float srrHeld { 0.0f };
        float srrPhase { 0.0f };
        int   activeWarmup { 0 };

        void reset() noexcept {
            upHist.fill(0.0f);
            upIdx = 0;
            downHist.fill(0.0f);
            downIdx = 0;
            dcBlocker.reset();
            toneLp.reset();
            srrHeld = 0.0f;
            srrPhase = 0.0f;
            activeWarmup = 0;
        }
    };

    void initKernel() noexcept;
    [[nodiscard]] static float modeDrivePreScale(GrimeMode mode, float drive) noexcept;
    [[nodiscard]] float shapeOversampledSample(float x, GrimeMode mode, float drive) noexcept;
    [[nodiscard]] float processChannelPreTone(ChannelState& ch, float in,
                                              GrimeMode mode, float smoothedDrive,
                                              bool allowFastBypass,
                                              float& outDelayedIn) noexcept;
    [[nodiscard]] static float applyToneTilt(ChannelState& ch, float y, float tone) noexcept;

    double mSampleRate { 48000.0 };
    std::array<float, kNumTaps> mDownCoeffs {};
    std::array<std::array<float, kPhaseTaps>, kFactor> mUpPhaseCoeffs {};
    ChannelState mChL;
    ChannelState mChR;

    // 18 ms per-sample drive & tone smoothers (eliminates zipper noise; snapped on first sample after reset)
    OnePoleSmoother mDriveSmoother;
    OnePoleSmoother mToneSmoother;
    bool            mFirstSample { true };

    // Stereo-linked RMS loudness matcher (auto-gain-compensated GRIME)
    float mEnvCoeff  { 0.0005f };
    float mCompCoeff { 0.00035f };
    float mInEnvSq   { 0.0f };
    float mOutEnvSq  { 0.0f };
    float mCompGain  { 1.0f };
};

// ============================================================================
// 4. MultibandOttSmash: 3-Band Phase-Coherent OTT Upward + Downward Dynamics
// LR4 crossovers at 120 Hz & 2.5 kHz with matched 2nd-order APF on Low band.
// ============================================================================
class MultibandOttSmash {
public:
    MultibandOttSmash() noexcept = default;

    void prepare(double sampleRate) noexcept;
    void reset() noexcept;

    void processBlock(float* bufL, float* bufR, int numSamples, float ottSmash) noexcept;

    [[nodiscard]] float getLastGainReductionDb() const noexcept { return mLastGainReductionDb; }

private:
    struct BandDynamics {
        float envSq { 0.0f };
        void reset() noexcept { envSq = 0.0f; }
    };

    double mSampleRate { 48000.0 };
    float  mRmsCoeff   { 0.0006f };
    float  mLastGainReductionDb { 0.0f };

    // 18 ms per-sample OTT smash smoother (snapped on first block after reset)
    OnePoleSmoother mSmashSmoother;
    bool            mFirstBlock { true };

    LinkwitzRiley4Crossover mLowSplitL;
    LinkwitzRiley4Crossover mLowSplitR;
    LinkwitzRiley4Crossover mHighSplitL;
    LinkwitzRiley4Crossover mHighSplitR;

    BandDynamics mLowDyn;
    BandDynamics mMidDyn;
    BandDynamics mHighDyn;
};

// ============================================================================
// 5. MultiModeStereoSpace: Dimension Chorus / Synced Dub Echo / Metallic Slap
// Controlled by SpaceMode + Space Mix (chorusMix) + masterBpm. Zero RT allocs.
// ============================================================================
class MultiModeStereoSpace {
public:
    static constexpr size_t kChorusDelayCap = 4096;
    static constexpr size_t kSlapDelayCap   = 16384; // > 85 ms @ 192 kHz

    MultiModeStereoSpace() noexcept = default;

    void prepare(double sampleRate) noexcept;
    void reset() noexcept;

    void processBlock(float* bufL, float* bufR, int numSamples,
                      SpaceMode mode, float mix, float masterBpm) noexcept;

private:
    struct CompanderShelf {
        float b0 { 1.0f }, b1 { 0.0f }, a1 { 0.0f }, state { 0.0f };
        void reset() noexcept { state = 0.0f; }
        [[nodiscard]] inline float process(float x) noexcept {
            const float y = b0 * x + state;
            state = flushDenormal(b1 * x - a1 * y);
            return flushDenormal(y);
        }
    };

    struct ReconLowpass {
        float b0 { 1.0f }, b1 { 0.0f }, b2 { 0.0f }, a1 { 0.0f }, a2 { 0.0f };
        float s1 { 0.0f }, s2 { 0.0f };
        void reset() noexcept { s1 = 0.0f; s2 = 0.0f; }
        [[nodiscard]] inline float process(float x) noexcept {
            const float y = b0 * x + s1;
            s1 = flushDenormal(b1 * x - a1 * y + s2);
            s2 = flushDenormal(b2 * x - a2 * y);
            return flushDenormal(y);
        }
    };

    void updateChorusFilters() noexcept;
    [[nodiscard]] float readDubHermite(const std::vector<float>& buf, size_t writeIdx, float delaySamples) const noexcept;

    float mSampleRate { 48000.0f };
    OnePoleHighpass mSendHpL;
    OnePoleHighpass mSendHpR;
    OnePoleSmoother mMixSmoother;

    // Mode 0: Tri-phase Dimension Chorus (mono-cancellation-immune SDD-320 matrix)
    float mChorusLfoPhase { 0.0f };
    float mChorusLfoInc   { 0.0f };
    FixedDelayLine<kChorusDelayCap> mChorusD1;
    FixedDelayLine<kChorusDelayCap> mChorusD2;
    FixedDelayLine<kChorusDelayCap> mChorusD3;
    CompanderShelf mPreEmph;
    CompanderShelf mDeEmph1;
    CompanderShelf mDeEmph2;
    CompanderShelf mDeEmph3;
    ReconLowpass   mRecon1;
    ReconLowpass   mRecon2;
    ReconLowpass   mRecon3;

    // Mode 1: Tempo-Synced Ping-Pong Tape Dub Echo (allocated once in prepare())
    std::vector<float> mDubBufL;
    std::vector<float> mDubBufR;
    size_t mDubMask     { 0 };
    size_t mDubWriteIdx { 0 };
    OnePoleSmoother mDubDelaySmootherL;
    OnePoleSmoother mDubDelaySmootherR;
    OnePoleLowpass  mDubLpL;
    OnePoleLowpass  mDubLpR;
    OnePoleHighpass mDubHpL;
    OnePoleHighpass mDubHpR;

    // Mode 2: Metallic Slap / Tight Club Room (4-tap Hadamard diffuse matrix)
    std::array<FixedDelayLine<kSlapDelayCap>, 4> mSlapLines;
    std::array<OnePoleLowpass, 4> mSlapDamp;
};

// ============================================================================
// 6. GrimeFxChain: Complete Electronic Bass & Master Finishing Processor
// Zero heap allocations in process paths, strict [-1, +1] finite bounds.
// ============================================================================
class GrimeFxChain {
public:
    GrimeFxChain() noexcept = default;

    void prepare(double sampleRate, int maxBlockSize = 512);
    void reset() noexcept;

    // Processes Part B Bass in-place:
    //   ZDF Wasp Filter -> (Sub-Bypass LR4 @ 110 Hz + 4x Grime Shaper + Tone)
    //   -> 3-Band OTT Smash -> Multi-Mode Stereo Space
    void processBassChain(float* bassL, float* bassR, int numSamples,
                          const Hx64Parameters& params,
                          float zdfCutoffModOct = 0.0f) noexcept;

    // Applies Part A Kick -> Part B Bass sidechain ducking in-place
    void processKickDuck(float* bassL, float* bassR,
                         const float* kickEnv, int numSamples,
                         float kickDuckAmount) noexcept;

    // Sums Part B Bass + Part A Perc into Master outL/outR:
    //   15 Hz DC Blocker -> 20 ms Smoothed Master Trim -> C1 Hermite True-Peak Limiter (-0.1 dBFS)
    void processMaster(const float* bassL, const float* bassR,
                       const float* percL, const float* percR,
                       float* outL, float* outR, int numSamples,
                       const Hx64Parameters& params) noexcept;

    // Real-time telemetry accessors
    [[nodiscard]] float getDuckGainReduction() const noexcept { return mLastDuckReduction; }
    [[nodiscard]] float getOttGainReductionDb() const noexcept { return mOttSmash.getLastGainReductionDb(); }

    // Granular component accessors for Tier 1 DSP unit tests
    [[nodiscard]] ZdfWaspFilter&            getWaspFilter() noexcept   { return mWaspFilter; }
    [[nodiscard]] OversampledGrimeShaper4x& getGrimeShaper() noexcept  { return mGrimeShaper; }
    [[nodiscard]] MultibandOttSmash&        getOttSmash() noexcept     { return mOttSmash; }
    [[nodiscard]] MultiModeStereoSpace&     getStereoSpace() noexcept  { return mStereoSpace; }

private:
    [[nodiscard]] float applySoftKneeCeiling(float x) const noexcept;

    double mSampleRate { 48000.0 };

    // Bass chain stages
    ZdfWaspFilter            mWaspFilter;
    LinkwitzRiley4Crossover  mSubSplitL;
    LinkwitzRiley4Crossover  mSubSplitR;
    FixedDelayLine<32>       mSubLatencyAlign; // Exact 16-sample alignment matching 4x FIR
    OversampledGrimeShaper4x mGrimeShaper;
    MultibandOttSmash        mOttSmash;
    MultiModeStereoSpace     mStereoSpace;

    // Kick -> Bass sidechain ducker
    float mDuckEnv            { 0.0f };
    float mDuckAttackCoeff    { 0.05f };
    float mDuckReleaseCoeff   { 0.001f };
    float mLastDuckReduction  { 0.0f };

    // Master bus: DC blocker, smoothed trim, Hermite True-Peak Limiter (-0.1 dBFS = 0.988)
    OnePoleHighpass mDcBlockerL;
    OnePoleHighpass mDcBlockerR;
    OnePoleSmoother mTrimSmoother;

    std::array<float, 4> mTpHistL {};
    std::array<float, 4> mTpHistR {};
    float mLimiterGain         { 1.0f };
    float mLimiterReleaseCoeff { 0.001f };
    int   mLimiterHoldCounter  { 0 };
    int   mLimiterHoldSamples  { 24 };

    static constexpr float kLimiterKnee    = 0.72f;
    static constexpr float kLimiterCeiling = 0.988f; // -0.105 dBFS
};

} // namespace braun::hx64
