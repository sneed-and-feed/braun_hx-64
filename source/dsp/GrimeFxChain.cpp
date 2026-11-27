#include "GrimeFxChain.h"

#include <algorithm>
#include <cmath>

namespace braun::hx64 {

namespace {

// Zeroth-order modified Bessel function I0(x) for Kaiser window design
[[nodiscard]] double besselI0(double x) noexcept {
    double sum = 1.0;
    double term = 1.0;
    const double halfXSq = 0.25 * x * x;
    for (int k = 1; k <= 24; ++k) {
        term *= halfXSq / (static_cast<double>(k) * static_cast<double>(k));
        sum += term;
        if (term < 1.0e-14 * sum) {
            break;
        }
    }
    return sum;
}

} // namespace

// ============================================================================
// 1. ZdfWaspFilter Implementation
// ============================================================================
void ZdfWaspFilter::prepare(double sampleRate) noexcept {
    mSampleRate = (isFinite(sampleRate) && sampleRate >= 8000.0 && sampleRate <= 384000.0)
                      ? sampleRate
                      : 48000.0;
    reset();
}

void ZdfWaspFilter::reset() noexcept {
    mChL.reset();
    mChR.reset();
    mFirstBlock = true;
    mLastMode = ZdfFilterMode::LP24Fat;
    mCurrentG = 0.1;
    mCurrentK = 1.6;
    mCurrentDblG1 = 0.07;
    mCurrentDblG2 = 0.14;
}

float ZdfWaspFilter::Channel::stepMode(double inD, double g, double k,
                                       double dblG1, double dblG2,
                                       ZdfFilterMode mode) noexcept {
    double lp1 = 0.0, bp1 = 0.0, hp1 = 0.0, nt1 = 0.0;
    double lp2 = 0.0, bp2 = 0.0, hp2 = 0.0, nt2 = 0.0;

    switch (mode) {
        case ZdfFilterMode::LP12: {
            stage1.step(inD, g, k, lp1, bp1, hp1, nt1);
            return flushDenormal(static_cast<float>(lp1));
        }
        case ZdfFilterMode::LP24Fat: {
            stage1.step(inD, g, k, lp1, bp1, hp1, nt1);
            // 4069UB CMOS inverter soft saturation between cascaded 12 dB stages
            const double cmosDrive = std::tanh(lp1 * 1.35) / 1.35;
            stage2.step(cmosDrive, g, k, lp2, bp2, hp2, nt2);
            return flushDenormal(static_cast<float>(lp2));
        }
        case ZdfFilterMode::LpNotch: {
            stage1.step(inD, g, k, lp1, bp1, hp1, nt1);
            stage2.step(lp1, g, k, lp2, bp2, hp2, nt2);
            return flushDenormal(static_cast<float>(nt2));
        }
        case ZdfFilterMode::DoubleNotch: {
            stage1.step(inD, dblG1, k, lp1, bp1, hp1, nt1);
            stage2.step(nt1, dblG2, k, lp2, bp2, hp2, nt2);
            return flushDenormal(static_cast<float>(nt2));
        }
        case ZdfFilterMode::BP24: {
            stage1.step(inD, g, k, lp1, bp1, hp1, nt1);
            stage2.step(k * bp1, g, k, lp2, bp2, hp2, nt2);
            return flushDenormal(static_cast<float>(k * bp2));
        }
        case ZdfFilterMode::HP24: {
            stage1.step(inD, g, k, lp1, bp1, hp1, nt1);
            stage2.step(hp1, g, k, lp2, bp2, hp2, nt2);
            return flushDenormal(static_cast<float>(hp2));
        }
        default: {
            stage1.step(inD, g, k, lp1, bp1, hp1, nt1);
            return flushDenormal(static_cast<float>(lp1));
        }
    }
}

void ZdfWaspFilter::processSample(float inL, float inR,
                                  float& outL, float& outR,
                                  float cutoffHz, float resonance,
                                  ZdfFilterMode mode, float cutoffModOct) noexcept {
    const double safeCut = isFinite(cutoffHz) ? static_cast<double>(cutoffHz) : 12000.0;
    const double safeMod = isFinite(cutoffModOct) ? std::clamp(static_cast<double>(cutoffModOct), -8.0, 8.0) : 0.0;
    const double modCut = safeCut * std::exp2(safeMod);
    const double fc = std::clamp(modCut, 20.0, 0.48 * mSampleRate);
    const double reso = std::clamp(isFinite(resonance) ? static_cast<double>(resonance) : 0.0, 0.0, 0.98);

    const double g = std::tan(kPiDouble * fc / mSampleRate);
    const double k = 2.0 - 1.9 * reso;

    double dblG1 = g;
    double dblG2 = g;
    if (mode == ZdfFilterMode::DoubleNotch) {
        const double fc1 = std::clamp(fc * 0.7071067811865475, 20.0, 0.48 * mSampleRate);
        const double fc2 = std::clamp(fc * 1.4142135623730951, 20.0, 0.48 * mSampleRate);
        dblG1 = std::tan(kPiDouble * fc1 / mSampleRate);
        dblG2 = std::tan(kPiDouble * fc2 / mSampleRate);
    }

    const double dL = isFinite(inL) ? static_cast<double>(inL) : 0.0;
    const double dR = isFinite(inR) ? static_cast<double>(inR) : 0.0;
    outL = mChL.stepMode(dL, g, k, dblG1, dblG2, mode);
    outR = mChR.stepMode(dR, g, k, dblG1, dblG2, mode);
}

void ZdfWaspFilter::processBlock(float* bufL, float* bufR, int numSamples,
                                 float cutoffHz, float resonance,
                                 ZdfFilterMode mode, float cutoffModOct) noexcept {
    if (bufL == nullptr || bufR == nullptr || numSamples <= 0) {
        return;
    }

    const double safeCut = isFinite(cutoffHz) ? static_cast<double>(cutoffHz) : 12000.0;
    const double safeMod = isFinite(cutoffModOct) ? std::clamp(static_cast<double>(cutoffModOct), -8.0, 8.0) : 0.0;
    const double fc = std::clamp(safeCut * std::exp2(safeMod), 20.0, 0.48 * mSampleRate);
    const double reso = std::clamp(isFinite(resonance) ? static_cast<double>(resonance) : 0.0, 0.0, 0.98);

    const double targetG = std::tan(kPiDouble * fc / mSampleRate);
    const double targetK = 2.0 - 1.9 * reso;
    double targetDblG1 = targetG;
    double targetDblG2 = targetG;
    if (mode == ZdfFilterMode::DoubleNotch) {
        const double fc1 = std::clamp(fc * 0.7071067811865475, 20.0, 0.48 * mSampleRate);
        const double fc2 = std::clamp(fc * 1.4142135623730951, 20.0, 0.48 * mSampleRate);
        targetDblG1 = std::tan(kPiDouble * fc1 / mSampleRate);
        targetDblG2 = std::tan(kPiDouble * fc2 / mSampleRate);
    }

    if (mFirstBlock) {
        mCurrentG = targetG;
        mCurrentK = targetK;
        mCurrentDblG1 = targetDblG1;
        mCurrentDblG2 = targetDblG2;
        mFirstBlock = false;
    } else if (mLastMode != mode && mode == ZdfFilterMode::DoubleNotch) {
        mCurrentDblG1 = targetDblG1;
        mCurrentDblG2 = targetDblG2;
    }
    mLastMode = mode;

    const double invN = 1.0 / static_cast<double>(numSamples);
    const double dG   = (targetG - mCurrentG) * invN;
    const double dK   = (targetK - mCurrentK) * invN;
    const double dG1  = (mode == ZdfFilterMode::DoubleNotch) ? ((targetDblG1 - mCurrentDblG1) * invN) : 0.0;
    const double dG2  = (mode == ZdfFilterMode::DoubleNotch) ? ((targetDblG2 - mCurrentDblG2) * invN) : 0.0;

    for (int i = 0; i < numSamples; ++i) {
        mCurrentG     += dG;
        mCurrentK     += dK;
        mCurrentDblG1 += dG1;
        mCurrentDblG2 += dG2;

        const double inL = isFinite(bufL[i]) ? static_cast<double>(bufL[i]) : 0.0;
        const double inR = isFinite(bufR[i]) ? static_cast<double>(bufR[i]) : 0.0;
        bufL[i] = mChL.stepMode(inL, mCurrentG, mCurrentK, mCurrentDblG1, mCurrentDblG2, mode);
        bufR[i] = mChR.stepMode(inR, mCurrentG, mCurrentK, mCurrentDblG1, mCurrentDblG2, mode);
    }

    mCurrentG = targetG;
    mCurrentK = targetK;
    if (mode == ZdfFilterMode::DoubleNotch) {
        mCurrentDblG1 = targetDblG1;
        mCurrentDblG2 = targetDblG2;
    }
}

// ============================================================================
// 2. LinkwitzRiley4Crossover Implementation
// ============================================================================
void LinkwitzRiley4Crossover::prepare(double sampleRate, double cutoffHz) noexcept {
    const double fs = (isFinite(sampleRate) && sampleRate >= 8000.0) ? sampleRate : 48000.0;
    const double fc = std::clamp(isFinite(cutoffHz) ? cutoffHz : 120.0, 20.0, 0.45 * fs);
    const double K = std::tan(kPiDouble * fc / fs);
    const double K2 = K * K;
    constexpr double kSqrt2D = 1.4142135623730950488;
    const double norm = 1.0 / (1.0 + kSqrt2D * K + K2);

    // 2nd-order Butterworth Lowpass (cascaded twice = exact LR4 LP)
    mLp1.b0 = K2 * norm;
    mLp1.b1 = 2.0 * mLp1.b0;
    mLp1.b2 = mLp1.b0;
    mLp1.a1 = 2.0 * (K2 - 1.0) * norm;
    mLp1.a2 = (1.0 - kSqrt2D * K + K2) * norm;
    mLp2 = mLp1;

    // 2nd-order Butterworth Highpass (cascaded twice = exact LR4 HP)
    mHp1.b0 = norm;
    mHp1.b1 = -2.0 * norm;
    mHp1.b2 = norm;
    mHp1.a1 = mLp1.a1;
    mHp1.a2 = mLp1.a2;
    mHp2 = mHp1;

    // Matched 2nd-order Butterworth All-Pass: exact phase match to (LP4 + HP4)
    mAllPass.b0 = mLp1.a2;
    mAllPass.b1 = mLp1.a1;
    mAllPass.b2 = 1.0;
    mAllPass.a1 = mLp1.a1;
    mAllPass.a2 = mLp1.a2;

    reset();
}

void LinkwitzRiley4Crossover::reset() noexcept {
    mLp1.reset();
    mLp2.reset();
    mHp1.reset();
    mHp2.reset();
    mAllPass.reset();
}

// ============================================================================
// 3. OversampledGrimeShaper4x Implementation
// ============================================================================
OversampledGrimeShaper4x::OversampledGrimeShaper4x() noexcept {
    initKernel();
}

void OversampledGrimeShaper4x::initKernel() noexcept {
    // 65-tap Kaiser (beta = 8.5) 4x anti-imaging / anti-aliasing lowpass FIR
    // Cutoff fc = 0.22 of 4x rate (= 0.44 * fs) -> flat passband to 0.40 fs & > 82 dB stopband!
    constexpr double kBeta = 8.5;
    constexpr double kFc = 0.22; // cycles per 4x sample (Nyquist of 4x = 0.5, base Nyquist = 0.125 -> 2x*0.125=0.25? Wait!)
    // CRITICAL: Base Nyquist is 0.5 cycles/base-sample = 0.125 cycles/(4x-sample)!
    // So ideal 4x lowpass cutoff is 0.1125 cycles/(4x-sample) (= 0.45 * base_fs)!
    (void)kFc;
    constexpr double kCutoff4x = 0.1125; // 0.45 * fs at 4x oversampled rate
    const double invI0Beta = 1.0 / besselI0(kBeta);
    constexpr double kCenter = 0.5 * static_cast<double>(kNumTaps - 1); // 32.0

    std::array<double, kNumTaps> h {};
    double totalSum = 0.0;
    for (size_t n = 0; n < kNumTaps; ++n) {
        const double m = static_cast<double>(n) - kCenter;
        const double sinc = (std::abs(m) < 1.0e-12)
                                ? (2.0 * kCutoff4x)
                                : (std::sin(kTwoPiDouble * kCutoff4x * m) / (kPiDouble * m));
        const double ratio = m / kCenter;
        const double arg = std::max(0.0, 1.0 - ratio * ratio);
        const double win = besselI0(kBeta * std::sqrt(arg)) * invI0Beta;
        h[n] = sinc * win;
        totalSum += h[n];
    }

    const double norm = (totalSum > 1.0e-12) ? (1.0 / totalSum) : 1.0;
    for (size_t n = 0; n < kNumTaps; ++n) {
        mDownCoeffs[n] = static_cast<float>(h[n] * norm);
    }

    // Build 4 polyphase upsampler branches, each normalized to exact unity DC gain (0 inter-phase ripple)
    for (size_t p = 0; p < kFactor; ++p) {
        mUpPhaseCoeffs[p].fill(0.0f);
        double phaseSum = 0.0;
        for (size_t k = 0; k < kPhaseTaps; ++k) {
            const size_t tapIdx = k * kFactor + p;
            if (tapIdx < kNumTaps) {
                phaseSum += h[tapIdx];
            }
        }
        const double phaseNorm = (phaseSum > 1.0e-12) ? (1.0 / phaseSum) : 1.0;
        for (size_t k = 0; k < kPhaseTaps; ++k) {
            const size_t tapIdx = k * kFactor + p;
            if (tapIdx < kNumTaps) {
                mUpPhaseCoeffs[p][k] = static_cast<float>(h[tapIdx] * phaseNorm);
            }
        }
    }
}

void OversampledGrimeShaper4x::prepare(double sampleRate) noexcept {
    mSampleRate = (isFinite(sampleRate) && sampleRate >= 8000.0 && sampleRate <= 384000.0)
                      ? sampleRate
                      : 48000.0;
    mChL.dcBlocker.setCutoff(static_cast<float>(mSampleRate), 18.0f);
    mChR.dcBlocker.setCutoff(static_cast<float>(mSampleRate), 18.0f);
    mChL.toneLp.setCutoff(static_cast<float>(mSampleRate), 1600.0f);
    mChR.toneLp.setCutoff(static_cast<float>(mSampleRate), 1600.0f);
    mEnvCoeff  = 1.0f - std::exp(-1.0f / static_cast<float>(mSampleRate * 0.045));
    mCompCoeff = 1.0f - std::exp(-1.0f / static_cast<float>(mSampleRate * 0.060));
    mDriveSmoother.setSampleRate(static_cast<float>(mSampleRate));
    mDriveSmoother.setTimeConstant(0.018f);
    mToneSmoother.setSampleRate(static_cast<float>(mSampleRate));
    mToneSmoother.setTimeConstant(0.018f);
    reset();
}

void OversampledGrimeShaper4x::reset() noexcept {
    mChL.reset();
    mChR.reset();
    mDriveSmoother.snapTo(0.0f);
    mToneSmoother.snapTo(0.5f);
    mFirstSample = true;
    mInEnvSq  = 0.0f;
    mOutEnvSq = 0.0f;
    mCompGain = 1.0f;
}

float OversampledGrimeShaper4x::modeDrivePreScale(GrimeMode mode, float drive) noexcept {
    switch (mode) {
        case GrimeMode::TubeAsym:   return 1.0f / (1.0f + 0.90f * drive);
        case GrimeMode::Wavefold:   return 1.0f / (1.0f + 0.80f * drive);
        case GrimeMode::HardScream: return 1.0f / (1.0f + 1.20f * drive);
        case GrimeMode::OctaveFuzz: return 1.0f / (1.0f + 1.00f * drive);
        case GrimeMode::BitSrr:
        default:                    return 1.0f / (1.0f + 0.40f * drive);
    }
}

float OversampledGrimeShaper4x::shapeOversampledSample(float x, GrimeMode mode, float drive) noexcept {
    switch (mode) {
        case GrimeMode::TubeAsym: {
            const float pre = 1.0f + drive * 11.0f;
            const float g = x * pre;
            // Asymmetric quadratic bias produces rich 2nd + 3rd tube harmonics without turnaround
            const float u = (g >= -2.7778f) ? (g + 0.18f * g * g) : -1.3889f;
            return std::tanh(u);
        }
        case GrimeMode::Wavefold: {
            const float pre = 1.0f + drive * 7.5f;
            const float g = x * pre;
            const float folded = AlignedSinLut::sinNorm(g * 0.25f); // sin(g * pi/2)
            return std::tanh(folded * (1.0f + 0.6f * drive));
        }
        case GrimeMode::HardScream: {
            const float pre = 1.0f + drive * 18.0f;
            const float g = x * pre + 0.12f * drive;
            const float clipped = std::clamp(g, -1.0f, 1.0f);
            // Smooth slight corner rounding for fierce dubstep midrange grit
            return 0.65f * clipped + 0.35f * std::tanh(g * 1.5f);
        }
        case GrimeMode::OctaveFuzz: {
            const float pre = 1.0f + drive * 12.0f;
            const float g = std::tanh(x * pre);
            const float rect = std::abs(g) - 0.35f;
            return std::tanh(g * (1.0f - 0.35f * drive) + rect * (1.15f * drive));
        }
        case GrimeMode::BitSrr:
        default: {
            return std::tanh(x * (1.0f + drive * 3.0f));
        }
    }
}

float OversampledGrimeShaper4x::processChannelPreTone(ChannelState& ch, float in,
                                                      GrimeMode mode, float smoothedDrive,
                                                      bool allowFastBypass,
                                                      float& outDelayedIn) noexcept {
    const float safeIn = isFinite(in) ? in : 0.0f;
    const float d = safeClamp(smoothedDrive, 0.0f, 1.0f, 0.0f);

    // Push base sample into upsampler history ring and capture exact 16-sample delayed reference
    ch.upHist[ch.upIdx] = safeIn;
    const float delayedIn = ch.upHist[(ch.upIdx + 1u) % kPhaseTaps];
    outDelayedIn = delayedIn;

    // Smooth, click-free CPU Fast-Bypass: only skip the 4x 65-tap polyphase FIR when BOTH
    // target drive and smoothed drive are <= 0.0005, preserving exact 16-sample alignment!
    if (allowFastBypass) {
        ch.upIdx = (ch.upIdx + 1u) % kPhaseTaps;
        ch.activeWarmup = 0;
        ch.dcBlocker.reset();
        ch.srrPhase = 0.0f;
        ch.srrHeld = delayedIn;
        return flushDenormal(delayedIn);
    }

    if (mode == GrimeMode::BitSrr) {
        ch.upIdx = (ch.upIdx + 1u) % kPhaseTaps;
        ch.activeWarmup = 0;

        // Intentional lo-fi bit-depth + sample-rate reduction (sample-rate normalized to 48 kHz)
        const float srFactor = static_cast<float>(mSampleRate / 48000.0);
        const float holdSamples = std::max(1.0f, (1.0f + d * d * 24.0f) * srFactor);
        ch.srrPhase += 1.0f;
        if (ch.srrPhase >= holdSamples) {
            ch.srrPhase -= holdSamples;
            if (ch.srrPhase >= holdSamples) {
                ch.srrPhase = 0.0f;
            }
            const float bits = 16.0f - d * 12.5f; // 16 -> 3.5 bits
            const float levels = std::pow(2.0f, bits - 1.0f);
            const float driven = std::tanh(delayedIn * (1.0f + d * 4.0f));
            ch.srrHeld = std::round(driven * levels) / levels;
        }

        // Smooth C1 engage blend across [0.0005 .. 0.025] -> clean zero-crossing with zero clicks
        const float wetMix = smoothstep(0.0005f, 0.025f, d) * std::min(1.0f, d * 5.0f);
        const float y = (delayedIn * (1.0f - wetMix) + ch.srrHeld * wetMix) * modeDrivePreScale(mode, d);
        return flushDenormal(std::clamp(y, -2.5f, 2.5f));
    }

    // 4x Polyphase Upsample -> Non-linear Waveshape -> 4x Anti-Aliasing Downsample
    // Evaluate the 65-tap downsample FIR immediately after phase p=0 so the center tap (32)
    // lands on y[4*(n-8)+0] -> exact integer latency of 16.000 base samples!
    float downSample = 0.0f;
    for (size_t p = 0; p < kFactor; ++p) {
        float upSample = 0.0f;
        const auto& coeffs = mUpPhaseCoeffs[p];
        size_t histPos = ch.upIdx;
        for (size_t k = 0; k < kPhaseTaps; ++k) {
            upSample += coeffs[k] * ch.upHist[histPos];
            histPos = (histPos == 0u) ? (kPhaseTaps - 1u) : (histPos - 1u);
        }

        const float shaped = shapeOversampledSample(upSample, mode, d);
        ch.downHist[ch.downIdx] = shaped;

        if (p == 0u) {
            size_t dPos = ch.downIdx;
            for (size_t n = 0; n < kNumTaps; ++n) {
                downSample += mDownCoeffs[n] * ch.downHist[dPos];
                dPos = (dPos == 0u) ? (kNumTaps - 1u) : (dPos - 1u);
            }
        }

        ch.downIdx = (ch.downIdx + 1u) % kNumTaps;
    }
    ch.upIdx = (ch.upIdx + 1u) % kPhaseTaps;

    // Remove asymmetric DC offset produced by TubeAsym / HardScream / OctaveFuzz and apply analytical pre-scale
    float y = ch.dcBlocker.process(downSample) * modeDrivePreScale(mode, d);

    // Smooth engage blend across [0.0005 .. 0.025] alongside 16-sample warmup fade when exiting fast-bypass
    float blend = smoothstep(0.0005f, 0.025f, d);
    if (ch.activeWarmup < kLatencySamples) {
        const float alpha = static_cast<float>(ch.activeWarmup) * (1.0f / static_cast<float>(kLatencySamples));
        blend *= alpha;
        ++ch.activeWarmup;
    }
    if (blend < 1.0f) {
        y = delayedIn * (1.0f - blend) + y * blend;
    }

    return flushDenormal(std::clamp(y, -2.5f, 2.5f));
}

float OversampledGrimeShaper4x::applyToneTilt(ChannelState& ch, float y, float tone) noexcept {
    const float t = safeClamp(tone, 0.0f, 1.0f, 0.5f);
    // 1-pole spectral Tone tilt (0 = warm dark LPF, 0.5 = flat, 1.0 = bright presence shelf)
    const float lp = ch.toneLp.process(y);
    const float hp = y - lp;
    const float toned = (t < 0.5f)
                            ? (lp + hp * (t * 2.0f))
                            : (y + hp * ((t - 0.5f) * 1.15f));
    return flushDenormal(std::clamp(toned, -2.5f, 2.5f));
}

void OversampledGrimeShaper4x::processStereoSample(float inL, float inR,
                                                   float& outL, float& outR,
                                                   GrimeMode mode, float drive, float tone) noexcept {
    const float targetDrive = safeClamp(drive, 0.0f, 1.0f, 0.0f);
    const float targetTone  = safeClamp(tone, 0.0f, 1.0f, 0.5f);

    float d = targetDrive;
    float t = targetTone;
    if (mFirstSample) {
        mDriveSmoother.snapTo(targetDrive);
        mToneSmoother.snapTo(targetTone);
        mFirstSample = false;
    } else {
        mDriveSmoother.setTarget(targetDrive);
        mToneSmoother.setTarget(targetTone);
        d = mDriveSmoother.next();
        t = mToneSmoother.next();
    }

    const bool allowFastBypass = (targetDrive <= 0.0005f && d <= 0.0005f);
    float refInL = 0.0f;
    float refInR = 0.0f;
    const float preL = processChannelPreTone(mChL, inL, mode, d, allowFastBypass, refInL);
    const float preR = processChannelPreTone(mChR, inR, mode, d, allowFastBypass, refInR);

    // Stereo-linked RMS loudness matching (45 ms window, 60 ms smoothed gain in [0.22, 1.25])
    const float inPwr  = 0.5f * (refInL * refInL + refInR * refInR);
    const float outPwr = 0.5f * (preL * preL + preR * preR);
    mInEnvSq  = flushDenormal(mInEnvSq  + mEnvCoeff * (inPwr  - mInEnvSq));
    mOutEnvSq = flushDenormal(mOutEnvSq + mEnvCoeff * (outPwr - mOutEnvSq));

    float targetGain = 1.0f;
    if (d > 0.0005f && mOutEnvSq > 1.0e-7f && mInEnvSq > 1.0e-7f) {
        const float ratio = std::sqrt((mInEnvSq + 1.0e-7f) / (mOutEnvSq + 1.0e-7f));
        const float engage = smoothstep(0.0005f, 0.15f, d);
        targetGain = std::clamp(1.0f + engage * (ratio - 1.0f), 0.22f, 1.25f);
    }
    mCompGain = flushDenormal(mCompGain + mCompCoeff * (targetGain - mCompGain));

    outL = applyToneTilt(mChL, preL * mCompGain, t);
    outR = applyToneTilt(mChR, preR * mCompGain, t);
}

void OversampledGrimeShaper4x::processBlock(float* bufL, float* bufR, int numSamples,
                                            GrimeMode mode, float drive, float tone) noexcept {
    if (bufL == nullptr || bufR == nullptr || numSamples <= 0) {
        return;
    }
    for (int i = 0; i < numSamples; ++i) {
        processStereoSample(bufL[i], bufR[i], bufL[i], bufR[i], mode, drive, tone);
    }
}

// ============================================================================
// 4. MultibandOttSmash Implementation
// ============================================================================
void MultibandOttSmash::prepare(double sampleRate) noexcept {
    mSampleRate = (isFinite(sampleRate) && sampleRate >= 8000.0 && sampleRate <= 384000.0)
                      ? sampleRate
                      : 48000.0;
    mLowSplitL.prepare(mSampleRate, 120.0);
    mLowSplitR.prepare(mSampleRate, 120.0);
    mHighSplitL.prepare(mSampleRate, 2500.0);
    mHighSplitR.prepare(mSampleRate, 2500.0);

    // Symmetric 35 ms true-RMS^2 window avoids peak^2 over-compression bias on steady basslines
    mRmsCoeff = 1.0f - std::exp(-1.0f / static_cast<float>(mSampleRate * 0.035));
    mSmashSmoother.setSampleRate(static_cast<float>(mSampleRate));
    mSmashSmoother.setTimeConstant(0.018f);
    reset();
}

void MultibandOttSmash::reset() noexcept {
    mLowSplitL.reset();
    mLowSplitR.reset();
    mHighSplitL.reset();
    mHighSplitR.reset();
    mLowDyn.reset();
    mMidDyn.reset();
    mHighDyn.reset();
    mSmashSmoother.snapTo(0.0f);
    mFirstBlock = true;
    mLastGainReductionDb = 0.0f;
}

void MultibandOttSmash::processBlock(float* bufL, float* bufR, int numSamples, float ottSmash) noexcept {
    if (bufL == nullptr || bufR == nullptr || numSamples <= 0) {
        return;
    }
    const float targetSmash = safeClamp(ottSmash, 0.0f, 1.0f, 0.0f);
    if (mFirstBlock) {
        mSmashSmoother.snapTo(targetSmash);
        mFirstBlock = false;
    } else {
        mSmashSmoother.setTarget(targetSmash);
    }

    auto computeBandGain = [this](BandDynamics& dyn, float bL, float bR,
                                  float downThreshDb, float upThreshDb, float makeupDb,
                                  float& outGrDb) noexcept -> float {
        const float pwr = 0.5f * (bL * bL + bR * bR);
        dyn.envSq = flushDenormal(dyn.envSq + mRmsCoeff * (pwr - dyn.envSq));

        const float rms = std::sqrt(std::max(dyn.envSq, 1.0e-12f));
        const float levelDb = gainToDb(rms);

        float gainDb = 0.0f;
        if (levelDb > downThreshDb) {
            // Downward compression (5:1 ratio)
            gainDb = -(levelDb - downThreshDb) * 0.80f;
        } else if (levelDb < upThreshDb && levelDb > -60.0f) {
            // Upward OTT lift (softly fades to 0 near -60 dBFS noise floor)
            const float floorFade = smoothstep(-60.0f, -48.0f, levelDb);
            const float lift = std::min((upThreshDb - levelDb) * 0.55f, 8.5f);
            gainDb = lift * floorFade;
        }

        outGrDb = gainDb;
        return dbToGain(gainDb + makeupDb);
    };

    float peakGrDb = 0.0f;

    for (int i = 0; i < numSamples; ++i) {
        const float curSmash = mSmashSmoother.next();
        const float dryL = isFinite(bufL[i]) ? bufL[i] : 0.0f;
        const float dryR = isFinite(bufR[i]) ? bufR[i] : 0.0f;

        // 3-band phase-coherent LR4 split (120 Hz & 2.5 kHz) with matched low-band APF
        float lowRawL = 0.0f, mhL = 0.0f;
        float lowRawR = 0.0f, mhR = 0.0f;
        mLowSplitL.split(dryL, lowRawL, mhL);
        mLowSplitR.split(dryR, lowRawR, mhR);

        float midL = 0.0f, highL = 0.0f;
        float midR = 0.0f, highR = 0.0f;
        mHighSplitL.split(mhL, midL, highL);
        mHighSplitR.split(mhR, midR, highR);

        const float lowL = mHighSplitL.processPhaseMatchAllPass(lowRawL);
        const float lowR = mHighSplitR.processPhaseMatchAllPass(lowRawR);

        // Phase-aligned dry reference = (low + mid + high) is a 0.000 dB flat all-pass;
        // always using it eliminates any phase-jump click when crossing 0% OTT smash!
        const float alignedDryL = lowL + midL + highL;
        const float alignedDryR = lowR + midR + highR;

        if (targetSmash <= 0.0005f && curSmash <= 0.0005f) {
            bufL[i] = flushDenormal(alignedDryL);
            bufR[i] = flushDenormal(alignedDryR);
            continue;
        }

        float grLow = 0.0f, grMid = 0.0f, grHigh = 0.0f;
        const float gLow  = computeBandGain(mLowDyn,  lowL,  lowR,  -15.5f, -29.0f, 1.4f, grLow);
        const float gMid  = computeBandGain(mMidDyn,  midL,  midR,  -16.0f, -30.0f, 1.6f, grMid);
        const float gHigh = computeBandGain(mHighDyn, highL, highR, -16.5f, -31.0f, 1.8f, grHigh);

        const float wetL = std::tanh((lowL * gLow + midL * gMid + highL * gHigh) * 0.80f) * 1.15f;
        const float wetR = std::tanh((lowR * gLow + midR * gMid + highR * gHigh) * 0.80f) * 1.15f;

        const float effSmash = (curSmash < 0.015f)
            ? (curSmash * smoothstep(0.0005f, 0.015f, curSmash))
            : curSmash;

        bufL[i] = flushDenormal(alignedDryL * (1.0f - effSmash) + wetL * effSmash);
        bufR[i] = flushDenormal(alignedDryR * (1.0f - effSmash) + wetR * effSmash);

        const float avgGr = (grLow + grMid + grHigh) * (1.0f / 3.0f) * effSmash;
        if (std::abs(avgGr) > std::abs(peakGrDb)) {
            peakGrDb = avgGr;
        }
    }

    mLastGainReductionDb = flushDenormal(peakGrDb);
}

// ============================================================================
// 5. MultiModeStereoSpace Implementation
// ============================================================================
void MultiModeStereoSpace::prepare(double sampleRate) noexcept {
    mSampleRate = (isFinite(sampleRate) && sampleRate >= 8000.0 && sampleRate <= 384000.0)
                      ? static_cast<float>(sampleRate)
                      : 48000.0f;

    mSendHpL.setCutoff(mSampleRate, 120.0f);
    mSendHpR.setCutoff(mSampleRate, 120.0f);
    mMixSmoother.setSampleRate(mSampleRate);
    mMixSmoother.setTimeConstant(0.015f);

    mChorusLfoInc = 0.65f / mSampleRate; // cycles per sample for AlignedSinLut::sinNorm
    updateChorusFilters();

    // Allocate power-of-two dub delay buffers ONCE in prepare() (>= 1.0 s @ 192 kHz = 262144)
    size_t reqDubSamples = static_cast<size_t>(std::ceil(mSampleRate * 1.25f));
    size_t dubCap = 65536u;
    while (dubCap < reqDubSamples) {
        dubCap <<= 1;
    }
    mDubBufL.assign(dubCap, 0.0f);
    mDubBufR.assign(dubCap, 0.0f);
    mDubMask = dubCap - 1u;

    mDubDelaySmootherL.setSampleRate(mSampleRate);
    mDubDelaySmootherL.setTimeConstant(0.060f);
    mDubDelaySmootherR.setSampleRate(mSampleRate);
    mDubDelaySmootherR.setTimeConstant(0.060f);
    mDubLpL.setCutoff(mSampleRate, 2900.0f);
    mDubLpR.setCutoff(mSampleRate, 2900.0f);
    mDubHpL.setCutoff(mSampleRate, 155.0f);
    mDubHpR.setCutoff(mSampleRate, 155.0f);

    for (auto& lp : mSlapDamp) {
        lp.setCutoff(mSampleRate, 6500.0f);
    }

    reset();
}

void MultiModeStereoSpace::reset() noexcept {
    mSendHpL.reset();
    mSendHpR.reset();
    mMixSmoother.reset(0.0f);

    mChorusLfoPhase = 0.0f;
    mChorusD1.reset();
    mChorusD2.reset();
    mChorusD3.reset();
    mPreEmph.reset();
    mDeEmph1.reset();
    mDeEmph2.reset();
    mDeEmph3.reset();
    mRecon1.reset();
    mRecon2.reset();
    mRecon3.reset();

    std::fill(mDubBufL.begin(), mDubBufL.end(), 0.0f);
    std::fill(mDubBufR.begin(), mDubBufR.end(), 0.0f);
    mDubWriteIdx = 0;
    const float initDelL = std::clamp(0.75f * (60.0f / 140.0f) * mSampleRate, 16.0f, static_cast<float>(mDubMask - 8u));
    const float initDelR = std::clamp(0.50f * (60.0f / 140.0f) * mSampleRate, 16.0f, static_cast<float>(mDubMask - 8u));
    mDubDelaySmootherL.snapTo(initDelL);
    mDubDelaySmootherR.snapTo(initDelR);
    mDubLpL.reset();
    mDubLpR.reset();
    mDubHpL.reset();
    mDubHpR.reset();

    for (auto& d : mSlapLines) {
        d.reset();
    }
    for (auto& lp : mSlapDamp) {
        lp.reset();
    }
}

void MultiModeStereoSpace::updateChorusFilters() noexcept {
    // NE570 Compander Pre-emphasis (+6 dB above 1.8 kHz) & Exact De-emphasis
    const float w1 = kTwoPi * 1800.0f;
    const float w2 = kTwoPi * 3600.0f;
    const float K = 2.0f * mSampleRate;

    const float preDenom = K + w2;
    mPreEmph.b0 = 2.0f * (K + w1) / preDenom;
    mPreEmph.b1 = 2.0f * (w1 - K) / preDenom;
    mPreEmph.a1 = (w2 - K) / preDenom;

    const float deDenom = K + w1;
    const float deB0 = 0.5f * (K + w2) / deDenom;
    const float deB1 = 0.5f * (w2 - K) / deDenom;
    const float deA1 = (w1 - K) / deDenom;

    mDeEmph1.b0 = deB0; mDeEmph1.b1 = deB1; mDeEmph1.a1 = deA1;
    mDeEmph2.b0 = deB0; mDeEmph2.b1 = deB1; mDeEmph2.a1 = deA1;
    mDeEmph3.b0 = deB0; mDeEmph3.b1 = deB1; mDeEmph3.a1 = deA1;

    // 2-pole Butterworth reconstruction lowpass at 9.5 kHz
    const float fc = std::clamp(9500.0f, 1000.0f, mSampleRate * 0.45f);
    const float om = std::tan(kPi * (fc / mSampleRate));
    const float om2 = om * om;
    const float sq2 = kSqrt2 * om;
    const float denom = 1.0f + sq2 + om2;

    const float b0 = om2 / denom;
    const float b1 = 2.0f * b0;
    const float b2 = b0;
    const float a1 = 2.0f * (om2 - 1.0f) / denom;
    const float a2 = (1.0f - sq2 + om2) / denom;

    auto setLp = [&](ReconLowpass& lp) {
        lp.b0 = b0; lp.b1 = b1; lp.b2 = b2;
        lp.a1 = a1; lp.a2 = a2;
    };
    setLp(mRecon1);
    setLp(mRecon2);
    setLp(mRecon3);
}

float MultiModeStereoSpace::readDubHermite(const std::vector<float>& buf,
                                           size_t writeIdx,
                                           float delaySamples) const noexcept {
    if (buf.empty()) {
        return 0.0f;
    }
    const float maxDel = static_cast<float>(mDubMask - 4u);
    const float clamped = safeClamp(delaySamples, 1.0f, maxDel, 1.0f);
    const int intDel = static_cast<int>(std::floor(clamped));
    const float frac = clamped - static_cast<float>(intDel);

    const size_t cap = buf.size();
    const size_t base  = (writeIdx + cap - 1u - static_cast<size_t>(intDel)) & mDubMask;
    const size_t idxM1 = (base + 1u) & mDubMask;
    const size_t idx0  = base;
    const size_t idx1  = (base + cap - 1u) & mDubMask;
    const size_t idx2  = (base + cap - 2u) & mDubMask;

    return interpolateHermite4P3O(buf[idxM1], buf[idx0], buf[idx1], buf[idx2], frac);
}

void MultiModeStereoSpace::processBlock(float* bufL, float* bufR, int numSamples,
                                        SpaceMode mode, float mix, float masterBpm) noexcept {
    if (bufL == nullptr || bufR == nullptr || numSamples <= 0) {
        return;
    }

    const float targetMix = safeClamp(mix, 0.0f, 1.0f, 0.0f);
    mMixSmoother.setTarget(targetMix);
    if (targetMix <= 1.0e-4f && mMixSmoother.getCurrent() <= 1.0e-4f) {
        return;
    }

    const float bpm = safeClamp(masterBpm, 60.0f, 200.0f, 140.0f);
    const float secPerBeat = 60.0f / bpm;

    if (mode == SpaceMode::DubEchoSync && !mDubBufL.empty()) {
        const float maxDel = static_cast<float>(mDubMask - 8u);
        // Dotted-8th (0.75 beat) L <-> 8th (0.50 beat) R polyrhythmic dub ping-pong
        mDubDelaySmootherL.setTarget(std::clamp(0.75f * secPerBeat * mSampleRate, 16.0f, maxDel));
        mDubDelaySmootherR.setTarget(std::clamp(0.50f * secPerBeat * mSampleRate, 16.0f, maxDel));
    }

    const float baseChorusSamples = 0.0055f * mSampleRate;
    const float depthChorusSamples = 0.0024f * mSampleRate;

    const std::array<float, 4> slapDelays = {{
        std::clamp(0.0113f * mSampleRate, 4.0f, static_cast<float>(kSlapDelayCap - 8u)),
        std::clamp(0.0179f * mSampleRate, 4.0f, static_cast<float>(kSlapDelayCap - 8u)),
        std::clamp(0.0237f * mSampleRate, 4.0f, static_cast<float>(kSlapDelayCap - 8u)),
        std::clamp(0.0311f * mSampleRate, 4.0f, static_cast<float>(kSlapDelayCap - 8u))
    }};

    for (int i = 0; i < numSamples; ++i) {
        const float inL = isFinite(bufL[i]) ? bufL[i] : 0.0f;
        const float inR = isFinite(bufR[i]) ? bufR[i] : 0.0f;
        const float curMix = mMixSmoother.next();

        // Keep sub frequencies (< 120 Hz) clean and centered out of stereo space send
        const float sendL = mSendHpL.process(inL);
        const float sendR = mSendHpR.process(inR);

        float wetL = 0.0f;
        float wetR = 0.0f;

        switch (mode) {
            case SpaceMode::DimensionChorus: {
                mChorusLfoPhase += mChorusLfoInc;
                if (mChorusLfoPhase >= 1.0f) {
                    mChorusLfoPhase -= 1.0f;
                }
                const float lfo1 = AlignedSinLut::sinNorm(mChorusLfoPhase);
                const float lfo2 = AlignedSinLut::sinNorm(mChorusLfoPhase + (1.0f / 3.0f));
                const float lfo3 = AlignedSinLut::sinNorm(mChorusLfoPhase + (2.0f / 3.0f));

                const float monoSend = 0.5f * (sendL + sendR);
                const float bbdIn = mPreEmph.process(monoSend);

                mChorusD1.write(bbdIn);
                mChorusD2.write(bbdIn);
                mChorusD3.write(bbdIn);

                const float t1 = mDeEmph1.process(mRecon1.process(mChorusD1.readHermite(baseChorusSamples + depthChorusSamples * lfo1)));
                const float t2 = mDeEmph2.process(mRecon2.process(mChorusD2.readHermite(baseChorusSamples + depthChorusSamples * lfo2)));
                const float t3 = mDeEmph3.process(mRecon3.process(mChorusD3.readHermite(baseChorusSamples + depthChorusSamples * lfo3)));

                // Mono-cancellation-immune SDD-320 Dimension matrix:
                // L + R = 0.5 * (0.5*t1 + 0.5*t2 + 1.0*t3) (strictly positive sum!)
                wetL = 0.5f * (t1 - 0.5f * t2 + 0.5f * t3);
                wetR = 0.5f * (-0.5f * t1 + t2 + 0.5f * t3);

                // Dry/wet crossfade on highs while preserving full dry sub
                const float subL = inL - sendL;
                const float subR = inR - sendR;
                bufL[i] = flushDenormal(subL + sendL * (1.0f - curMix * 0.5f) + wetL * curMix);
                bufR[i] = flushDenormal(subR + sendR * (1.0f - curMix * 0.5f) + wetR * curMix);
                break;
            }

            case SpaceMode::DubEchoSync: {
                if (!mDubBufL.empty()) {
                    const float delL = mDubDelaySmootherL.next();
                    const float delR = mDubDelaySmootherR.next();
                    const float tapL = readDubHermite(mDubBufL, mDubWriteIdx, delL);
                    const float tapR = readDubHermite(mDubBufR, mDubWriteIdx, delR);

                    const float fbL = std::tanh(mDubHpL.process(mDubLpL.process(tapR)) * 1.15f);
                    const float fbR = std::tanh(mDubHpR.process(mDubLpR.process(tapL)) * 1.15f);

                    const float kFb = std::clamp(0.44f + 0.28f * curMix, 0.44f, 0.72f);
                    mDubBufL[mDubWriteIdx] = flushDenormal(sendL + fbL * kFb);
                    mDubBufR[mDubWriteIdx] = flushDenormal(sendR + fbR * kFb);
                    mDubWriteIdx = (mDubWriteIdx + 1u) & mDubMask;

                    wetL = tapL;
                    wetR = tapR;
                }
                bufL[i] = flushDenormal(inL + wetL * (0.85f * curMix));
                bufR[i] = flushDenormal(inR + wetR * (0.85f * curMix));
                break;
            }

            case SpaceMode::MetallicSlap:
            default: {
                // 4-tap Hadamard diffuse metallic room slapback (energy-preserving orthogonal matrix)
                std::array<float, 4> d {};
                for (size_t k = 0; k < 4; ++k) {
                    d[k] = mSlapDamp[k].process(mSlapLines[k].readLinear(slapDelays[k]));
                }
                const float h0 = 0.5f * (d[0] + d[1] + d[2] + d[3]);
                const float h1 = 0.5f * (d[0] - d[1] + d[2] - d[3]);
                const float h2 = 0.5f * (d[0] + d[1] - d[2] - d[3]);
                const float h3 = 0.5f * (d[0] - d[1] - d[2] + d[3]);

                constexpr float kSlapFb = 0.36f;
                mSlapLines[0].write(sendL + h0 * kSlapFb);
                mSlapLines[1].write(sendR + h1 * kSlapFb);
                mSlapLines[2].write(sendL * 0.7f - sendR * 0.3f + h2 * kSlapFb);
                mSlapLines[3].write(sendR * 0.7f - sendL * 0.3f + h3 * kSlapFb);

                wetL = 0.5f * (d[0] + d[2]);
                wetR = 0.5f * (d[1] + d[3]);
                bufL[i] = flushDenormal(inL + wetL * (curMix * 0.70f));
                bufR[i] = flushDenormal(inR + wetR * (curMix * 0.70f));
                break;
            }
        }
    }
}

// ============================================================================
// 6. GrimeFxChain Implementation
// ============================================================================
void GrimeFxChain::prepare(double sampleRate, int /*maxBlockSize*/) {
    mSampleRate = (isFinite(sampleRate) && sampleRate >= 8000.0 && sampleRate <= 384000.0)
                      ? sampleRate
                      : 48000.0;

    mWaspFilter.prepare(mSampleRate);
    mSubSplitL.prepare(mSampleRate, 110.0);
    mSubSplitR.prepare(mSampleRate, 110.0);
    mGrimeShaper.prepare(mSampleRate);
    mOttSmash.prepare(mSampleRate);
    mStereoSpace.prepare(mSampleRate);

    mDuckAttackCoeff  = 1.0f - std::exp(-1.0f / static_cast<float>(mSampleRate * 0.002));
    mDuckReleaseCoeff = 1.0f - std::exp(-1.0f / static_cast<float>(mSampleRate * 0.140));

    mDcBlockerL.setCutoff(static_cast<float>(mSampleRate), 15.0f);
    mDcBlockerR.setCutoff(static_cast<float>(mSampleRate), 15.0f);
    mTrimSmoother.setSampleRate(static_cast<float>(mSampleRate));
    mTrimSmoother.setTimeConstant(0.020f);
    mLimiterReleaseCoeff = 1.0f - std::exp(-1.0f / static_cast<float>(mSampleRate * 0.045));
    mLimiterHoldSamples  = std::max(8, static_cast<int>(std::llround(mSampleRate * 0.0005)));

    reset();
}

void GrimeFxChain::reset() noexcept {
    mWaspFilter.reset();
    mSubSplitL.reset();
    mSubSplitR.reset();
    mSubLatencyAlign.reset();
    mGrimeShaper.reset();
    mOttSmash.reset();
    mStereoSpace.reset();

    mDuckEnv = 0.0f;
    mLastDuckReduction = 0.0f;

    mDcBlockerL.reset();
    mDcBlockerR.reset();
    mTrimSmoother.snapTo(1.0f);
    mTpHistL.fill(0.0f);
    mTpHistR.fill(0.0f);
    mLimiterGain = 1.0f;
    mLimiterHoldCounter = 0;
}

void GrimeFxChain::processBassChain(float* bassL, float* bassR, int numSamples,
                                    const Hx64Parameters& params,
                                    float zdfCutoffModOct) noexcept {
    if (bassL == nullptr || bassR == nullptr || numSamples <= 0) {
        return;
    }

    // 1. 6-Mode Stereo ZDF Wasp/SVF Resonant Filter
    mWaspFilter.processBlock(
        bassL, bassR, numSamples,
        params.zdfCutoff, params.zdfResonance, params.zdfFilterMode, zdfCutoffModOct);

    // 2. Sub-Bypass 4th-Order Linkwitz-Riley Crossover @ 110 Hz + 4x Oversampled Grime Shaper
    if (params.grimeSubBypass) {
        for (int i = 0; i < numSamples; ++i) {
            float subL = 0.0f, topL = 0.0f;
            float subR = 0.0f, topR = 0.0f;
            mSubSplitL.split(bassL[i], subL, topL);
            mSubSplitR.split(bassR[i], subR, topR);

            // Clean mono-centered sub (< 110 Hz), aligned by exact 16-sample FIR latency
            const float monoSub = 0.5f * (subL + subR);
            mSubLatencyAlign.write(monoSub);
            const float alignedSub = mSubLatencyAlign.readLinear(
                static_cast<float>(OversampledGrimeShaper4x::kLatencySamples));

            float shapedL = topL;
            float shapedR = topR;
            mGrimeShaper.processStereoSample(
                topL, topR, shapedL, shapedR,
                params.grimeMode, params.grimeDrive, params.grimeTone);

            bassL[i] = flushDenormal(alignedSub + shapedL);
            bassR[i] = flushDenormal(alignedSub + shapedR);
        }
    } else {
        mGrimeShaper.processBlock(
            bassL, bassR, numSamples,
            params.grimeMode, params.grimeDrive, params.grimeTone);
    }

    // 3. 3-Band OTT-Style Multiband Smash
    mOttSmash.processBlock(bassL, bassR, numSamples, params.ottSmash);

    // 4. Multi-Mode Stereo Space (Dimension Chorus / Synced Dub Echo / Metallic Slap)
    mStereoSpace.processBlock(
        bassL, bassR, numSamples,
        params.spaceMode, params.chorusMix, params.masterBpm);
}

void GrimeFxChain::processKickDuck(float* bassL, float* bassR,
                                   const float* kickEnv, int numSamples,
                                   float kickDuckAmount) noexcept {
    if (bassL == nullptr || bassR == nullptr || numSamples <= 0) {
        return;
    }

    const float duckAmt = safeClamp(kickDuckAmount, 0.0f, 1.0f, 0.0f);
    if (kickEnv == nullptr || duckAmt <= 1.0e-4f) {
        mDuckEnv = flushDenormal(mDuckEnv * 0.95f);
        mLastDuckReduction = 0.0f;
        return;
    }

    float maxReduction = 0.0f;
    for (int i = 0; i < numSamples; ++i) {
        const float trig = safeClamp(kickEnv[i], 0.0f, 1.0f, 0.0f);
        const float coeff = (trig > mDuckEnv) ? mDuckAttackCoeff : mDuckReleaseCoeff;
        mDuckEnv = flushDenormal(mDuckEnv + coeff * (trig - mDuckEnv));

        const float reduction = std::clamp(mDuckEnv * duckAmt * 0.92f, 0.0f, 0.95f);
        const float gain = 1.0f - reduction;
        bassL[i] = flushDenormal(bassL[i] * gain);
        bassR[i] = flushDenormal(bassR[i] * gain);
        maxReduction = std::max(maxReduction, reduction);
    }
    mLastDuckReduction = maxReduction;
}

float GrimeFxChain::applySoftKneeCeiling(float x) const noexcept {
    if (!isFinite(x)) [[unlikely]] {
        return 0.0f;
    }
    const float absX = std::abs(x);
    if (absX <= kLimiterKnee) [[likely]] {
        return x;
    }
    const float sign = (x > 0.0f) ? 1.0f : -1.0f;
    constexpr float kDelta = kLimiterCeiling - kLimiterKnee;
    constexpr float kInvDelta = 1.0f / kDelta;
    // Strictly contractive (f(x) <= x everywhere), C1 unity-slope at knee, smooth asymptote to ceiling
    const float u = (absX - kLimiterKnee) * kInvDelta;
    const float y = kLimiterKnee + kDelta * std::tanh(u);
    return flushDenormal(std::clamp(sign * y, -kLimiterCeiling, kLimiterCeiling));
}

void GrimeFxChain::processMaster(const float* bassL, const float* bassR,
                                 const float* percL, const float* percR,
                                 float* outL, float* outR, int numSamples,
                                 const Hx64Parameters& params) noexcept {
    if (outL == nullptr || outR == nullptr || numSamples <= 0) {
        return;
    }

    const float targetTrim = params.powerState
                                 ? dbToGain(safeClamp(params.masterTrimDb, -24.0f, 12.0f, 0.0f))
                                 : 0.0f;
    mTrimSmoother.setTarget(targetTrim);

    for (int i = 0; i < numSamples; ++i) {
        const float bL = (bassL != nullptr && isFinite(bassL[i])) ? bassL[i] : 0.0f;
        const float bR = (bassR != nullptr && isFinite(bassR[i])) ? bassR[i] : 0.0f;
        const float pL = (percL != nullptr && isFinite(percL[i])) ? percL[i] : 0.0f;
        const float pR = (percR != nullptr && isFinite(percR[i])) ? percR[i] : 0.0f;

        const float trim = mTrimSmoother.next();
        float l = mDcBlockerL.process((bL + pL) * trim);
        float r = mDcBlockerR.process((bR + pR) * trim);

        if (params.limiterEnable) {
            // 4-point Hermite True-Peak inter-sample detector (checks mu = 0.25, 0.50, 0.75)
            mTpHistL[0] = mTpHistL[1];
            mTpHistL[1] = mTpHistL[2];
            mTpHistL[2] = mTpHistL[3];
            mTpHistL[3] = l;

            mTpHistR[0] = mTpHistR[1];
            mTpHistR[1] = mTpHistR[2];
            mTpHistR[2] = mTpHistR[3];
            mTpHistR[3] = r;

            float tp = std::max(std::max(std::abs(mTpHistL[1]), std::abs(mTpHistR[1])),
                                std::max(std::abs(mTpHistL[2]), std::abs(mTpHistR[2])));
            for (int sub = 1; sub <= 3; ++sub) {
                const float mu = static_cast<float>(sub) * 0.25f;
                const float iL = std::abs(interpolateHermite4P3O(
                    mTpHistL[0], mTpHistL[1], mTpHistL[2], mTpHistL[3], mu));
                const float iR = std::abs(interpolateHermite4P3O(
                    mTpHistR[0], mTpHistR[1], mTpHistR[2], mTpHistR[3], mu));
                tp = std::max(tp, std::max(iL, iR));
            }

            const float desiredGain = (tp > kLimiterCeiling) ? (kLimiterCeiling / tp) : 1.0f;
            if (desiredGain < mLimiterGain) {
                mLimiterGain = desiredGain; // Instant peak-catch attack
                mLimiterHoldCounter = mLimiterHoldSamples;
            } else if (tp * mLimiterGain >= kLimiterCeiling * 0.985f) {
                // Still riding the ceiling: refresh peak-hold so steady-state ISP waves never release-pump
                mLimiterHoldCounter = mLimiterHoldSamples;
            } else if (mLimiterHoldCounter > 0) {
                --mLimiterHoldCounter;
            } else {
                mLimiterGain += mLimiterReleaseCoeff * (desiredGain - mLimiterGain);
            }
            mLimiterGain = std::clamp(flushDenormal(mLimiterGain), 0.001f, 1.0f);

            // Emit 2-sample lookahead sample aligned directly with the [mTpHist[1], mTpHist[2]] Hermite ISP interval
            l = applySoftKneeCeiling(mTpHistL[1] * mLimiterGain);
            r = applySoftKneeCeiling(mTpHistR[1] * mLimiterGain);
        } else {
            l = safeClamp(l, -1.0f, 1.0f, 0.0f);
            r = safeClamp(r, -1.0f, 1.0f, 0.0f);
        }

        outL[i] = flushDenormal(l);
        outR[i] = flushDenormal(r);
    }
}

} // namespace braun::hx64
