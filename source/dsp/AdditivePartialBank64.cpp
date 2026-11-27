#include "AdditivePartialBank64.h"

#include <algorithm>
#include <cmath>

namespace braun::hx64 {

namespace {

constexpr float kHalfCycleToI32    = 2147483648.0f;         // 2^31 (shifted << 1 -> full 2^32 cycles)
constexpr float kQuarterCycleToI32 = 1073741824.0f;         // 2^30 (shifted << 2 -> full 2^32 cycles, overflow-safe up to 1.99 cycles)
constexpr float kFrac20Scale       = 1.0f / 1048576.0f;     // 2^-20 for 12.20 LUT interpolation

// Deterministic pseudo-random signed detune table in [-1, +1] for partials 0..63
// Gives rich organic analog/Reese chorus spread with zero runtime allocations or jitter.
const std::array<float, kNumBassPartials>& getDetunePattern() noexcept {
    static const std::array<float, kNumBassPartials> kPattern = []() {
        std::array<float, kNumBassPartials> p {};
        p[0] = 0.0f;
        for (size_t k = 1; k < kNumBassPartials; ++k) {
            const float sign = ((k & 1u) != 0u) ? 1.0f : -1.0f;
            const float mag  = 0.45f + 0.55f * std::abs(std::sin(static_cast<float>(k) * kGoldenAngleRad));
            p[k] = sign * mag;
        }
        return p;
    }();
    return kPattern;
}

// Precomputed golden-angle trig tables for partials 0..63 (eliminates per-partial sin/cos!)
struct GoldenTrigTables {
    alignas(32) std::array<float, kNumBassPartials> sinVals {};
    alignas(32) std::array<float, kNumBassPartials> cosVals {};
};

const GoldenTrigTables& getGoldenTrig() noexcept {
    static const GoldenTrigTables kTables = []() {
        GoldenTrigTables t {};
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            const double angle = static_cast<double>(k) * static_cast<double>(kGoldenAngleRad);
            t.sinVals[k] = static_cast<float>(std::sin(angle));
            t.cosVals[k] = static_cast<float>(std::cos(angle));
        }
        return t;
    }();
    return kTables;
}

// Fast micro-detune semitone-to-ratio for small |semitones| <= 0.5 (peak error < 3e-8, 3 FMAs vs powf)
[[nodiscard]] inline float fastMicroDetuneRatio(float semitones) noexcept {
    constexpr float kLn2Over12 = 0.057762265046662109f;
    const float u = semitones * kLn2Over12;
    return 1.0f + u * (1.0f + u * (0.5f + u * 0.16666667f));
}

// Branchless 12.20 fixed-point sine LUT lookup (peak error < 3e-7, -138 dB THD, zero branches!)
[[nodiscard]] inline float lookupSinU32(const float* tbl, uint32_t phaseU32) noexcept {
    const uint32_t i0 = phaseU32 >> 20;
    const float frac  = static_cast<float>(phaseU32 & 0xFFFFFu) * kFrac20Scale;
    return tbl[i0] + frac * (tbl[i0 + 1] - tbl[i0]);
}

[[nodiscard]] inline uint32_t cyclesToPhaseU32(float cycles) noexcept {
    const float clamped = std::clamp(cycles, -0.95f, 0.95f);
    return static_cast<uint32_t>(static_cast<int32_t>(clamped * kHalfCycleToI32)) << 1;
}

} // namespace

void AdditivePartialBank64::prepare(double sampleRate) noexcept {
    const double cleanSr = (isFinite(sampleRate) && sampleRate >= 8000.0 && sampleRate <= 384000.0)
        ? sampleRate
        : 48000.0;
    mSampleRate        = static_cast<float>(cleanSr);
    mInvSampleRate     = 1.0f / mSampleRate;
    mFreqToPhaseIncU32 = static_cast<float>(4294967296.0 / cleanSr);

    // Sample-rate-invariant ~22 ms telemetry smoothing per sub-block
    const float subBlockSec = static_cast<float>(kSubBlockSize) * mInvSampleRate;
    mEnergyAlpha = 1.0f - std::exp(-subBlockSec / 0.022f);

    reset();
}

void AdditivePartialBank64::reset() noexcept {
    resetPhases();
    mAmpL.fill(0.0f);
    mAmpR.fill(0.0f);
    mAmpStepL.fill(0.0f);
    mAmpStepR.fill(0.0f);
    mPhaseIncL.fill(0u);
    mPhaseIncR.fill(0u);
    mFmNyquistScale.fill(0.0f);
    mPhaseOffsetR.fill(0.0f);
    mPhaseOffsetRStep.fill(0.0f);
    mMonoPhaseLocked.fill(1u);
    mFreqHz.fill(0.0f);
    mPartialEnergyL.fill(0.0f);
    mPartialEnergyR.fill(0.0f);
    mActiveIndices.fill(0u);

    mActiveListCount    = 0;
    mFmActive           = false;
    mCurrentFmDepth     = 0.0f;
    mTargetFmDepth      = 0.0f;
    mFmDepthStep        = 0.0f;
    mCoherentFmPhase    = 0u;
    mCoherentFmPhaseInc = 0u;
    mSubPhaseInc        = 0.0;
    mSubAmp             = 0.0f;
    mSubAmpStep         = 0.0f;
    mSubOscActive       = false;
}

void AdditivePartialBank64::resetPhases() noexcept {
    mPhaseL.fill(0u);
    mPhaseR.fill(0u);
    mCoherentFmPhase = 0u;
    mSubPhase = 0.0;
}

void AdditivePartialBank64::updateSubBlock(const float* ratios64,
                                           const float* targetAmpL64,
                                           const float* targetAmpR64,
                                           const PartialBankConfig& cfg,
                                           int subBlockSamples) noexcept {
    if (ratios64 == nullptr || targetAmpL64 == nullptr || targetAmpR64 == nullptr) {
        return;
    }

    const int nSamp         = std::clamp(subBlockSamples, 1, kSubBlockSize);
    const uint32_t nSampU32 = static_cast<uint32_t>(nSamp);
    const float invNSamp    = 1.0f / static_cast<float>(nSamp);

    const float f0           = safeClamp(cfg.fundamentalHz, 12.0f, mSampleRate * 0.45f, 55.0f);
    const float subLevel     = safeClamp(cfg.subLevel, 0.0f, 1.0f, 0.70f);
    const float width        = safeClamp(cfg.stereoWidth, 0.0f, 1.0f, 0.65f);
    const float detune       = safeClamp(cfg.partialDetune, 0.0f, 1.0f, 0.15f);
    const float extraReese   = safeClamp(cfg.extraReeseDetune, 0.0f, 1.0f, 0.0f);
    const float panOffset    = safeClamp(cfg.panOffset, -1.0f, 1.0f, 0.0f);
    const float fmDepthNorm  = safeClamp(cfg.spectralFmDepth, 0.0f, 1.0f, 0.0f);
    const float fmRatioVal   = spectralFmRatioValue(cfg.spectralFmRatio);

    const float nyqStart    = 0.45f * mSampleRate;
    const float nyqEnd      = 0.485f * mSampleRate;
    const float maxSafeHz   = 0.49f * mSampleRate;
    const float fmNyqLo     = 0.34f * mSampleRate;
    const float fmNyqHi     = 0.45f * mSampleRate;
    const float fmModCutoff = 0.44f * mSampleRate;

    // Coherent Fundamental-Locked Spectral FM depth with expressive curve & linear sub-block ramp
    const float shapedFm = fmDepthNorm * (0.45f + 0.55f * fmDepthNorm);
    mTargetFmDepth       = shapedFm * kMaxFmIndexCycles;
    mFmDepthStep         = (mTargetFmDepth - mCurrentFmDepth) * invNSamp;
    mFmActive            = (mCurrentFmDepth > 1.0e-5f || mTargetFmDepth > 1.0e-5f);
    const float fMod     = f0 * fmRatioVal;
    const float f2u      = mFreqToPhaseIncU32;
    mCoherentFmPhaseInc  = mFmActive
        ? static_cast<uint32_t>(std::clamp(fMod, 0.0f, maxSafeHz) * f2u)
        : 0u;
    const float effectivePeakFmDepth = std::max(mCurrentFmDepth, mTargetFmDepth);

    // Master pan gain tilt (equal-power gentle pan shift via AlignedSinLut; zero trig)
    const float masterPanNorm  = 0.5f + 0.45f * panOffset;
    const float masterPanL_sq2 = AlignedSinLut::sinNormUnit(0.25f * (1.0f - masterPanNorm)) * 2.0f;
    const float masterPanR_sq2 = AlignedSinLut::sinNormUnit(0.25f * masterPanNorm) * 2.0f;

    // Precompute panOffset rotation once for GoldenAngle angle-addition identity (zero per-partial trig)
    const float panAngleCycles = panOffset * 0.5f;
    const float panRotSin = AlignedSinLut::sinNorm(panAngleCycles);
    const float panRotCos = AlignedSinLut::cosNorm(panAngleCycles);

    const auto& detunePat  = getDetunePattern();
    const auto& goldenTrig = getGoldenTrig();

    const bool isReeseMode      = (cfg.stereoSpreadMode == StereoSpreadMode::ReeseDetune);
    const bool isMonoSpread     = (cfg.stereoSpreadMode == StereoSpreadMode::Mono);
    const float totalDetune     = std::min(1.0f, detune + extraReese * 0.65f);
    const bool hasAnyDetune     = (totalDetune > 1.0e-5f || isReeseMode);
    const float detuneSemiCoeff = (0.04f + 0.24f * totalDetune) * totalDetune;
    const float reeseHzCoeff    = 0.45f + 2.4f * totalDetune;
    const bool sameOctSubAnchor = (cfg.enableSubOsc && cfg.subOctave == SubOctaveMode::SameOctave);

    alignas(32) std::array<float, kNumBassPartials> nextTargetL {};
    alignas(32) std::array<float, kNumBassPartials> nextTargetR {};

    float sumAbsL = 0.0f;
    float sumAbsR = 0.0f;

    for (size_t k = 0; k < kNumBassPartials; ++k) {
        const float rawRatio = (k == 0 && cfg.subLockEnable)
            ? 1.0f
            : safeClamp(ratios64[k], 0.125f, 1024.0f, static_cast<float>(k + 1));

        const float baseFreq = f0 * rawRatio;
        mFreqHz[k] = baseFreq;

        float aL = safeClamp(targetAmpL64[k], 0.0f, 8.0f, 0.0f);
        float aR = safeClamp(targetAmpR64[k], 0.0f, 8.0f, 0.0f);

        const bool isSubAnchoredPartial = (k == 0 && cfg.subLockEnable && sameOctSubAnchor);
        const bool isSilentPartial = (!isSubAnchoredPartial
                                      && aL <= 1.0e-6f && aR <= 1.0e-6f
                                      && mAmpL[k] <= 1.0e-6f && mAmpR[k] <= 1.0e-6f);

        // Fast-path skip for silent or above-Nyquist partials with O(1) exact integer phase advance
        if (baseFreq >= nyqEnd || isSilentPartial) {
            nextTargetL[k] = 0.0f;
            nextTargetR[k] = 0.0f;
            if (baseFreq < nyqEnd) {
                const uint32_t incU32 = static_cast<uint32_t>(std::clamp(baseFreq, 0.0f, maxSafeHz) * f2u);
                mPhaseIncL[k] = incU32;
                mPhaseIncR[k] = incU32;
                mPhaseL[k]   += incU32 * nSampU32;
                mPhaseR[k]    = (cfg.subLockEnable && (k == 0 || baseFreq <= 120.0f))
                    ? mPhaseL[k]
                    : (mPhaseR[k] + incU32 * nSampU32);
            } else if (mAmpL[k] <= 1.0e-6f && mAmpR[k] <= 1.0e-6f) {
                mPhaseIncL[k] = 0u;
                mPhaseIncR[k] = 0u;
            }
            mFmNyquistScale[k]   = 0.0f;
            mPhaseOffsetRStep[k] = 0.0f;
            continue;
        }

        // Mono-Locked Sub Anchor guard
        float subMonoFade = 1.0f;
        if (cfg.subLockEnable) {
            if (k == 0) {
                subMonoFade = 0.0f;
            } else if (baseFreq < 165.0f) {
                subMonoFade = smoothstep(120.0f, 165.0f, baseFreq);
            }
        }

        const float effWidth = isMonoSpread ? 0.0f : (width * subMonoFade);

        // Compute L/R frequency micro-detuning (zero powf via fastMicroDetuneRatio)
        float freqL = baseFreq;
        float freqR = baseFreq;

        if (subMonoFade > 1.0e-4f && hasAnyDetune) {
            const float pat = detunePat[k];
            const float detuneSemi = detuneSemiCoeff * pat * subMonoFade;
            if (isReeseMode || extraReese > 0.01f) {
                const float stereoSplit = isReeseMode ? (0.35f + 0.65f * effWidth) : (0.55f * extraReese * effWidth);
                const float hzBeat      = reeseHzCoeff * pat * stereoSplit * subMonoFade;
                const float halfShift   = detuneSemi * 0.5f * stereoSplit;
                freqL = std::max(10.0f, baseFreq * fastMicroDetuneRatio(halfShift) + hzBeat);
                freqR = std::max(10.0f, baseFreq * fastMicroDetuneRatio(-halfShift) - hzBeat);
            } else {
                const float commonFreq = baseFreq * fastMicroDetuneRatio(detuneSemi * 0.65f);
                const float lrBeat     = 0.25f * totalDetune * effWidth * pat * subMonoFade;
                freqL = std::max(10.0f, commonFreq + lrBeat);
                freqR = std::max(10.0f, commonFreq - lrBeat);
            }
        }

        // Strict C1 smoothstep Nyquist guard (0.45*fs -> 0.485*fs) -> >98 dB alias rejection
        const float fMax = std::max(freqL, freqR);
        float nyqGuard = 1.0f;
        if (fMax >= nyqEnd) {
            nyqGuard = 0.0f;
        } else if (fMax > nyqStart) {
            nyqGuard = 1.0f - smoothstep(nyqStart, nyqEnd, fMax);
        }

        const uint32_t incL = static_cast<uint32_t>(std::clamp(freqL, 0.0f, maxSafeHz) * f2u);
        const uint32_t incR = static_cast<uint32_t>(std::clamp(freqR, 0.0f, maxSafeHz) * f2u);
        mPhaseIncL[k] = incL;

        // Keep mono-locked sub partials strictly phase-coherent (and gently PLL-pull during glide)
        const bool lockedMono = (subMonoFade <= 1.0e-5f);
        mMonoPhaseLocked[k] = lockedMono ? 1u : 0u;
        if (lockedMono) {
            const int32_t errI32 = static_cast<int32_t>(mPhaseL[k] - mPhaseR[k]);
            if (errI32 > -429496 && errI32 < 429496) { // < 1e-4 cycles
                mPhaseR[k]    = mPhaseL[k];
                mPhaseIncR[k] = incL;
            } else {
                const int32_t pullStep = static_cast<int32_t>(static_cast<float>(errI32) * (0.12f * invNSamp));
                mPhaseIncR[k] = static_cast<uint32_t>(static_cast<int64_t>(incL) + static_cast<int64_t>(pullStep));
            }
        } else {
            mPhaseIncR[k] = incR;
        }

        // Coherent Fundamental-Locked Spectral FM + Carson-bandwidth anti-alias rolloff
        // Keeps k=0 pure mono sub when subLockEnable is true; applies rich tapered FM to partials k>=1 (and k=0 if unlocked)
        if (mFmActive && !(k == 0 && cfg.subLockEnable) && fMod <= fmModCutoff) {
            const float partialFmWeight = (k == 0)
                ? 1.0f
                : (1.0f / (1.0f + 0.055f * static_cast<float>(k - 1)));
            const float sidebandCeiling = fMax + (1.5f + kTwoPi * effectivePeakFmDepth * partialFmWeight) * fMod;
            const float fmGuard = (sidebandCeiling <= fmNyqLo)
                ? 1.0f
                : ((sidebandCeiling >= fmNyqHi) ? 0.0f : (1.0f - smoothstep(fmNyqLo, fmNyqHi, sidebandCeiling)));
            mFmNyquistScale[k] = nyqGuard * fmGuard * partialFmWeight;
        } else {
            mFmNyquistScale[k] = 0.0f;
        }

        // Compute stereo spread panning & mono-safe quadrature phase offset (<= +/-0.25 cycles)
        float targetPhaseOffsetR = 0.0f;

        if (lockedMono) {
            const float monoAmp = 0.5f * (aL + aR);
            aL = monoAmp;
            aR = monoAmp;

            if (isSubAnchoredPartial) {
                const float subScaled = monoAmp * (0.40f + 0.85714286f * subLevel);
                const float subFloor  = 0.35f * subLevel * std::max(0.0f, 1.0f - monoAmp);
                const float anchored  = subScaled + subFloor;
                aL = anchored;
                aR = anchored;
            }
            targetPhaseOffsetR = 0.0f;
        } else {
            float pan = 0.5f;
            switch (cfg.stereoSpreadMode) {
                case StereoSpreadMode::Mono: {
                    const float monoAmp = 0.5f * (aL + aR);
                    aL = monoAmp;
                    aR = monoAmp;
                    pan = 0.5f;
                    targetPhaseOffsetR = 0.0f;
                    break;
                }
                case StereoSpreadMode::GoldenAngle: {
                    const float gSin = goldenTrig.sinVals[k];
                    const float gCos = goldenTrig.cosVals[k];
                    const float spreadSin = gSin * panRotCos + gCos * panRotSin;
                    const float spreadCos = gCos * panRotCos - gSin * panRotSin;
                    pan = 0.5f + 0.5f * effWidth * spreadSin;
                    targetPhaseOffsetR = 0.24f * effWidth * spreadCos;
                    break;
                }
                case StereoSpreadMode::OddEven: {
                    const float sign = ((k & 1u) != 0u) ? 1.0f : -1.0f;
                    pan = 0.5f + 0.5f * effWidth * sign;
                    targetPhaseOffsetR = 0.14f * effWidth * sign;
                    break;
                }
                case StereoSpreadMode::ReeseDetune: {
                    pan = 0.5f + 0.36f * effWidth * goldenTrig.sinVals[k];
                    targetPhaseOffsetR = 0.20f * effWidth * detunePat[k];
                    break;
                }
                default: {
                    pan = 0.5f;
                    targetPhaseOffsetR = 0.0f;
                    break;
                }
            }

            const float clampedPan = std::clamp(pan, 0.0f, 1.0f);
            const float spreadL = AlignedSinLut::sinNormUnit(0.25f * (1.0f - clampedPan));
            const float spreadR = AlignedSinLut::sinNormUnit(0.25f * clampedPan);

            aL *= spreadL * masterPanL_sq2;
            aR *= spreadR * masterPanR_sq2;
        }

        // Apply Nyquist guard
        aL *= nyqGuard;
        aR *= nyqGuard;

        nextTargetL[k] = flushDenormal(aL);
        nextTargetR[k] = flushDenormal(aR);
        sumAbsL += std::abs(nextTargetL[k]);
        sumAbsR += std::abs(nextTargetR[k]);

        mPhaseOffsetRStep[k] = (targetPhaseOffsetR - mPhaseOffsetR[k]) * invNSamp;
    }

    // Energy-aware headroom guard
    const float maxSum = std::max(sumAbsL, sumAbsR);
    constexpr float kSoftNormThreshold = 6.5f;
    const float headroomScale = (maxSum > kSoftNormThreshold)
        ? (kBankOutputGain * (kSoftNormThreshold / maxSum))
        : kBankOutputGain;

    // Build compact active-partial index list for O(active) rendering
    int activeListCount = 0;
    const float decayKeep = 1.0f - mEnergyAlpha;

    for (size_t k = 0; k < kNumBassPartials; ++k) {
        const float tL = nextTargetL[k];
        const float tR = nextTargetR[k];
        const float scaledL = flushDenormal(tL * headroomScale);
        const float scaledR = flushDenormal(tR * headroomScale);

        if (scaledL > 1.0e-6f || scaledR > 1.0e-6f || mAmpL[k] > 1.0e-6f || mAmpR[k] > 1.0e-6f) {
            mAmpStepL[k] = (scaledL - mAmpL[k]) * invNSamp;
            mAmpStepR[k] = (scaledR - mAmpR[k]) * invNSamp;
            mActiveIndices[static_cast<size_t>(activeListCount++)] = static_cast<uint8_t>(k);

            const float visL = std::clamp(tL, 0.0f, 1.5f);
            const float visR = std::clamp(tR, 0.0f, 1.5f);
            mPartialEnergyL[k] = flushDenormal(mPartialEnergyL[k] + mEnergyAlpha * (visL - mPartialEnergyL[k]));
            mPartialEnergyR[k] = flushDenormal(mPartialEnergyR[k] + mEnergyAlpha * (visR - mPartialEnergyR[k]));
        } else {
            if (tL > 0.0f || tR > 0.0f) {
                mPhaseL[k] += mPhaseIncL[k] * nSampU32;
                mPhaseR[k] += mPhaseIncR[k] * nSampU32;
            }
            mAmpL[k]     = 0.0f;
            mAmpR[k]     = 0.0f;
            mAmpStepL[k] = 0.0f;
            mAmpStepR[k] = 0.0f;
            if (mPartialEnergyL[k] > 0.0f) {
                mPartialEnergyL[k] = flushDenormal(mPartialEnergyL[k] * decayKeep);
            }
            if (mPartialEnergyR[k] > 0.0f) {
                mPartialEnergyR[k] = flushDenormal(mPartialEnergyR[k] * decayKeep);
            }
        }
    }

    mActiveListCount = activeListCount;

    // Dedicated -1 oct pure mono sine sub oscillator
    if (cfg.enableSubOsc && cfg.subOctave == SubOctaveMode::SubMinusOne && subLevel > 1.0e-5f) {
        const float subFreq = std::clamp(f0 * 0.5f, 16.0f, nyqStart);
        const float subNyq  = (subFreq <= nyqStart) ? 1.0f : (1.0f - smoothstep(nyqStart, nyqEnd, subFreq));
        mSubPhaseInc = static_cast<double>(subFreq) / static_cast<double>(mSampleRate);
        const float targetSubAmp = flushDenormal(subLevel * 0.50f * subNyq);
        mSubAmpStep = (targetSubAmp - mSubAmp) * invNSamp;
        mSubOscActive = (targetSubAmp > 1.0e-6f || mSubAmp > 1.0e-6f);
    } else {
        mSubAmpStep = (0.0f - mSubAmp) * invNSamp;
        mSubOscActive = (mSubAmp > 1.0e-6f);
    }
}

void AdditivePartialBank64::renderSubBlock(float* outL, float* outR, int subBlockSamples) noexcept {
    if (outL == nullptr || outR == nullptr || subBlockSamples <= 0) {
        return;
    }

    const int nSamp         = std::clamp(subBlockSamples, 1, kSubBlockSize);
    const int listCount     = mActiveListCount;
    const uint32_t nSampU32 = static_cast<uint32_t>(nSamp);
    const float nSampF      = static_cast<float>(nSamp);
    const float* const tbl  = AlignedSinLut::data();

    for (int s = 0; s < nSamp; ++s) {
        outL[s] = 0.0f;
        outR[s] = 0.0f;
    }

    if (listCount == 0 && !mSubOscActive) {
        if (mFmActive) {
            mCoherentFmPhase += mCoherentFmPhaseInc * nSampU32;
            mCurrentFmDepth   = flushDenormal(mTargetFmDepth);
        }
        return;
    }

    if (!mFmActive) {
        // Branchless 32-bit phase accumulator, partial-outer / sample-inner over compact active list
        for (int i = 0; i < listCount; ++i) {
            const size_t idx = static_cast<size_t>(mActiveIndices[static_cast<size_t>(i)]);

            float aL          = mAmpL[idx];
            float aR          = mAmpR[idx];
            const float daL   = mAmpStepL[idx];
            const float daR   = mAmpStepR[idx];
            uint32_t phL      = mPhaseL[idx];
            const uint32_t iL = mPhaseIncL[idx];

            if (mMonoPhaseLocked[idx] != 0u) {
                for (int s = 0; s < nSamp; ++s) {
                    aL += daL;
                    aR += daR;
                    phL += iL;
                    const float sinL = lookupSinU32(tbl, phL);
                    outL[s] += aL * sinL;
                    outR[s] += aR * sinL;
                }
                mPhaseR[idx]       += mPhaseIncR[idx] * nSampU32;
                mPhaseOffsetR[idx]  = flushDenormal(mPhaseOffsetR[idx] + mPhaseOffsetRStep[idx] * nSampF);
            } else {
                uint32_t phR        = mPhaseR[idx];
                const uint32_t iR   = mPhaseIncR[idx];
                uint32_t offR       = cyclesToPhaseU32(mPhaseOffsetR[idx]);
                const uint32_t doff = cyclesToPhaseU32(mPhaseOffsetRStep[idx]);

                for (int s = 0; s < nSamp; ++s) {
                    aL += daL;
                    aR += daR;
                    phL += iL;
                    phR += iR;
                    offR += doff;
                    outL[s] += aL * lookupSinU32(tbl, phL);
                    outR[s] += aR * lookupSinU32(tbl, phR + offR);
                }
                mPhaseR[idx]       = phR;
                mPhaseOffsetR[idx] = flushDenormal(mPhaseOffsetR[idx] + mPhaseOffsetRStep[idx] * nSampF);
            }

            mAmpL[idx]   = flushDenormal(aL);
            mAmpR[idx]   = flushDenormal(aR);
            mPhaseL[idx] = phL;
        }
    } else {
        // Branchless zero-drift Coherent Fundamental-Locked Harmonic FM / Phase Warp
        // Evaluate the shared coherent modulator once per sub-block (overflow-safe up to 1.99 cycles via << 2).
        alignas(32) std::array<float, kSubBlockSize> fmWarpQuarterBuf {};
        {
            float fmDepth        = mCurrentFmDepth;
            const float fmStep   = mFmDepthStep;
            uint32_t fmPh        = mCoherentFmPhase;
            const uint32_t fmInc = mCoherentFmPhaseInc;
            for (int s = 0; s < nSamp; ++s) {
                fmDepth += fmStep;
                fmPh    += fmInc;
                const float clampedDepth = std::clamp(fmDepth, 0.0f, kMaxFmIndexCycles);
                fmWarpQuarterBuf[static_cast<size_t>(s)] = clampedDepth * kQuarterCycleToI32 * lookupSinU32(tbl, fmPh);
            }
            mCoherentFmPhase = fmPh;
        }

        for (int i = 0; i < listCount; ++i) {
            const size_t idx = static_cast<size_t>(mActiveIndices[static_cast<size_t>(i)]);

            float aL          = mAmpL[idx];
            float aR          = mAmpR[idx];
            const float daL   = mAmpStepL[idx];
            const float daR   = mAmpStepR[idx];
            uint32_t phL      = mPhaseL[idx];
            const uint32_t iL = mPhaseIncL[idx];
            const float fmScale   = std::clamp(mFmNyquistScale[idx], 0.0f, 1.0f);
            const bool monoLocked = (mMonoPhaseLocked[idx] != 0u);

            if (fmScale > 1.0e-5f) {
                if (monoLocked) {
                    for (int s = 0; s < nSamp; ++s) {
                        aL  += daL;
                        aR  += daR;
                        phL += iL;
                        const uint32_t modU = static_cast<uint32_t>(
                            static_cast<int32_t>(fmScale * fmWarpQuarterBuf[static_cast<size_t>(s)])) << 2;
                        const float sinL = lookupSinU32(tbl, phL + modU);
                        outL[s] += aL * sinL;
                        outR[s] += aR * sinL;
                    }
                    mPhaseR[idx]       += mPhaseIncR[idx] * nSampU32;
                    mPhaseOffsetR[idx]  = flushDenormal(mPhaseOffsetR[idx] + mPhaseOffsetRStep[idx] * nSampF);
                } else {
                    uint32_t phR        = mPhaseR[idx];
                    const uint32_t iR   = mPhaseIncR[idx];
                    uint32_t offR       = cyclesToPhaseU32(mPhaseOffsetR[idx]);
                    const uint32_t doff = cyclesToPhaseU32(mPhaseOffsetRStep[idx]);

                    for (int s = 0; s < nSamp; ++s) {
                        aL   += daL;
                        aR   += daR;
                        phL  += iL;
                        phR  += iR;
                        offR += doff;
                        const uint32_t modU = static_cast<uint32_t>(
                            static_cast<int32_t>(fmScale * fmWarpQuarterBuf[static_cast<size_t>(s)])) << 2;
                        outL[s] += aL * lookupSinU32(tbl, phL + modU);
                        outR[s] += aR * lookupSinU32(tbl, phR + offR + modU);
                    }
                    mPhaseR[idx]       = phR;
                    mPhaseOffsetR[idx] = flushDenormal(mPhaseOffsetR[idx] + mPhaseOffsetRStep[idx] * nSampF);
                }
            } else {
                if (monoLocked) {
                    for (int s = 0; s < nSamp; ++s) {
                        aL += daL;
                        aR += daR;
                        phL += iL;
                        const float sinL = lookupSinU32(tbl, phL);
                        outL[s] += aL * sinL;
                        outR[s] += aR * sinL;
                    }
                    mPhaseR[idx]       += mPhaseIncR[idx] * nSampU32;
                    mPhaseOffsetR[idx]  = flushDenormal(mPhaseOffsetR[idx] + mPhaseOffsetRStep[idx] * nSampF);
                } else {
                    uint32_t phR        = mPhaseR[idx];
                    const uint32_t iR   = mPhaseIncR[idx];
                    uint32_t offR       = cyclesToPhaseU32(mPhaseOffsetR[idx]);
                    const uint32_t doff = cyclesToPhaseU32(mPhaseOffsetRStep[idx]);

                    for (int s = 0; s < nSamp; ++s) {
                        aL += daL;
                        aR += daR;
                        phL += iL;
                        phR += iR;
                        offR += doff;
                        outL[s] += aL * lookupSinU32(tbl, phL);
                        outR[s] += aR * lookupSinU32(tbl, phR + offR);
                    }
                    mPhaseR[idx]       = phR;
                    mPhaseOffsetR[idx] = flushDenormal(mPhaseOffsetR[idx] + mPhaseOffsetRStep[idx] * nSampF);
                }
            }

            mAmpL[idx]   = flushDenormal(aL);
            mAmpR[idx]   = flushDenormal(aR);
            mPhaseL[idx] = phL;
        }

        mCurrentFmDepth = flushDenormal(mTargetFmDepth);
    }

    if (mSubOscActive) {
        double subPh = mSubPhase;
        const double subInc = mSubPhaseInc;
        float subAmp = mSubAmp;
        const float subStep = mSubAmpStep;
        for (int s = 0; s < nSamp; ++s) {
            subAmp += subStep;
            subPh += subInc;
            if (subPh >= 1.0) {
                subPh -= 1.0;
            }
            const float subSample = subAmp * AlignedSinLut::sinNormUnit(static_cast<float>(subPh));
            outL[s] += subSample;
            outR[s] += subSample;
        }
        mSubPhase = subPh;
        mSubAmp   = flushDenormal(subAmp);
    }

    for (int s = 0; s < nSamp; ++s) {
        outL[s] = flushDenormal(outL[s]);
        outR[s] = flushDenormal(outR[s]);
    }
}

} // namespace braun::hx64
