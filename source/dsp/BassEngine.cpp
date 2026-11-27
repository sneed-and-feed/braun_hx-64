#include "BassEngine.h"

#include <algorithm>
#include <cmath>

namespace braun::hx64 {

namespace {

inline float evaluateCurve64(const std::array<float, kNumCurvePoints>& curve,
                             float pos01,
                             float fallbackVal) noexcept {
    const float p = safeClamp(pos01, 0.0f, 1.0f, 0.0f);
    const float scaled = p * static_cast<float>(kNumCurvePoints - 1);
    const size_t i0 = static_cast<size_t>(scaled);
    const size_t i1 = std::min(i0 + 1, kNumCurvePoints - 1);
    const float frac = scaled - static_cast<float>(i0);
    const float v0 = isFinite(curve[i0]) ? curve[i0] : fallbackVal;
    const float v1 = isFinite(curve[i1]) ? curve[i1] : fallbackVal;
    return linearInterpolate(v0, v1, frac);
}

inline float computeSampleMakeupGain(const SpectralSampleData& data) noexcept {
    // Estimate peak stereo partial L2 norm across representative frames (incl. early attack frames)
    // so resynthesized real-world samples match Saw harmonic loudness (~1.28 L2) while preserving
    // natural frame-to-frame dynamics. Zero allocations, strictly bounded & finite.
    static constexpr std::array<size_t, 12> kProbeFrames {{
        0u, 2u, 4u, 7u, 11u, 16u, 22u, 29u, 37u, 45u, 53u, 60u
    }};

    float peakL2Sq = 0.0f;
    for (size_t f : kProbeFrames) {
        float sumSqL = 0.0f;
        float sumSqR = 0.0f;
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            const float aL = safeClamp(data.ampL[f][k], 0.0f, 4.0f, 0.0f);
            const float aR = safeClamp(data.ampR[f][k], 0.0f, 4.0f, 0.0f);
            sumSqL += aL * aL;
            sumSqR += aR * aR;
        }
        const float frameSq = std::max(sumSqL, sumSqR);
        if (frameSq > peakL2Sq) {
            peakL2Sq = frameSq;
        }
    }

    const float peakL2 = std::sqrt(peakL2Sq);
    if (!isFinite(peakL2) || peakL2 < 1.0e-5f) {
        return 1.0f;
    }

    // Saw L2 norm across 64 partials is sqrt(pi^2 / 6) ~= 1.2825.
    // Smoothly lift quieter FFT-analyzed real audio to match Saw / Synth FX presence 1:1 without pumping silence.
    constexpr float kTargetSampleL2 = 2.25f;
    return safeClamp(kTargetSampleL2 / std::max(peakL2, 0.12f), 1.0f, 8.0f, 2.25f);
}

inline void sampleFrameAmps(const SpectralSampleData& data,
                            float framePos01,
                            float* outAmpL64,
                            float* outAmpR64) noexcept {
    const float p = safeClamp(framePos01, 0.0f, 1.0f, 0.0f);
    const float scaled = p * static_cast<float>(kNumSpectralFrames - 1);
    const size_t f0 = static_cast<size_t>(scaled);
    const size_t f1 = std::min(f0 + 1, kNumSpectralFrames - 1);
    const float frac = scaled - static_cast<float>(f0);
    const float makeup = computeSampleMakeupGain(data);

    for (size_t k = 0; k < kNumBassPartials; ++k) {
        const float l0 = safeClamp(data.ampL[f0][k], 0.0f, 4.0f, 0.0f);
        const float l1 = safeClamp(data.ampL[f1][k], 0.0f, 4.0f, 0.0f);
        const float r0 = safeClamp(data.ampR[f0][k], 0.0f, 4.0f, 0.0f);
        const float r1 = safeClamp(data.ampR[f1][k], 0.0f, 4.0f, 0.0f);
        outAmpL64[k] = safeClamp(linearInterpolate(l0, l1, frac) * makeup, 0.0f, 6.0f, 0.0f);
        outAmpR64[k] = safeClamp(linearInterpolate(r0, r1, frac) * makeup, 0.0f, 6.0f, 0.0f);
    }
}

inline void sampleFrameRatios(const SpectralSampleData& data,
                              float framePos01,
                              float* outRatios64) noexcept {
    const float p = safeClamp(framePos01, 0.0f, 1.0f, 0.0f);
    const float scaled = p * static_cast<float>(kNumSpectralFrames - 1);
    const size_t f0 = static_cast<size_t>(scaled);
    const size_t f1 = std::min(f0 + 1, kNumSpectralFrames - 1);
    const float frac = scaled - static_cast<float>(f0);

    for (size_t k = 0; k < kNumBassPartials; ++k) {
        const float defR = static_cast<float>(k + 1);
        const float r0 = safeClamp(data.freqRatio[f0][k], 0.125f, 512.0f, defR);
        const float r1 = safeClamp(data.freqRatio[f1][k], 0.125f, 512.0f, defR);
        // Geodesic log interpolation between adjacent spectral frames
        outRatios64[k] = std::exp(linearInterpolate(std::log(r0), std::log(r1), frac));
    }
}

inline void fillAnalyticalSpectrum(BaseSpectrumType type,
                                   float framePos01,
                                   float* outAmpL64,
                                   float* outAmpR64,
                                   float& outExtraReeseDetune) noexcept {
    outExtraReeseDetune = 0.0f;
    const float fp = safeClamp(framePos01, 0.0f, 1.0f, 0.0f);

    switch (type) {
        case BaseSpectrumType::Saw: {
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                const float a = 1.0f / static_cast<float>(k + 1);
                outAmpL64[k] = a;
                outAmpR64[k] = a;
            }
            break;
        }
        case BaseSpectrumType::Square: {
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                const float a = ((k & 1u) == 0u) ? (1.0f / static_cast<float>(k + 1)) : 0.0f;
                outAmpL64[k] = a;
                outAmpR64[k] = a;
            }
            break;
        }
        case BaseSpectrumType::Reese: {
            outExtraReeseDetune = 0.55f;
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                const float n = static_cast<float>(k + 1);
                const float shimmer = 0.78f + 0.22f * AlignedSinLut::cosNorm(static_cast<float>(k) * 0.075f + fp * 0.5f);
                const float a = (1.0f / std::pow(n, 0.85f)) * shimmer;
                outAmpL64[k] = a;
                outAmpR64[k] = a;
            }
            break;
        }
        case BaseSpectrumType::Pulse: {
            // Additive zero-aliasing PWM driven by framePosition in [0.08, 0.50]
            const float duty = 0.08f + 0.42f * fp;
            const float denom0 = std::max(0.05f, std::sin(kPi * duty));
            outAmpL64[0] = 1.0f;
            outAmpR64[0] = 1.0f;
            for (size_t k = 1; k < kNumBassPartials; ++k) {
                const float n = static_cast<float>(k + 1);
                const float a = std::abs(std::sin(kPi * n * duty)) / (n * denom0);
                outAmpL64[k] = a;
                outAmpR64[k] = a;
            }
            break;
        }
        case BaseSpectrumType::FmBell: {
            // Glassy/metallic Bessel-like overtone clusters swept smoothly by framePosition
            outAmpL64[0] = 1.0f;
            outAmpR64[0] = 1.0f;
            for (size_t k = 1; k < kNumBassPartials; ++k) {
                const float n = static_cast<float>(k + 1);
                const float env = 1.0f / std::pow(n, 0.68f);
                const float cluster = 0.28f + 0.72f * std::abs(AlignedSinLut::cosNorm(0.115f * n + 0.65f * fp));
                const float a = env * cluster;
                outAmpL64[k] = a;
                outAmpR64[k] = a;
            }
            break;
        }
        default: {
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                const float a = 1.0f / static_cast<float>(k + 1);
                outAmpL64[k] = a;
                outAmpR64[k] = a;
            }
            break;
        }
    }
}

inline void readSampleTransientAt(const SpectralSampleData& data,
                                  double readPos,
                                  float& outL,
                                  float& outR) noexcept {
    if (!data.valid || data.transientLength <= 1) {
        outL = 0.0f;
        outR = 0.0f;
        return;
    }

    const int maxLen = std::min(data.transientLength, static_cast<int>(kMaxTransientSamples));
    if (readPos < 0.0 || readPos >= static_cast<double>(maxLen - 1)) {
        outL = 0.0f;
        outR = 0.0f;
        return;
    }

    const int i0 = static_cast<int>(readPos);
    const int i1 = std::min(i0 + 1, maxLen - 1);
    const float frac = static_cast<float>(readPos - static_cast<double>(i0));

    // Smooth raised-cosine tail crossfade over final 15% of transient length
    float tailEnv = 1.0f;
    const double fadeStart = static_cast<double>(maxLen) * 0.85;
    if (readPos > fadeStart) {
        const float t = safeClamp(static_cast<float>((readPos - fadeStart) / (static_cast<double>(maxLen) - fadeStart)),
                                  0.0f, 1.0f, 1.0f);
        tailEnv = 0.5f * (1.0f + std::cos(kPi * t));
    }

    const float l0 = isFinite(data.transientL[static_cast<size_t>(i0)]) ? data.transientL[static_cast<size_t>(i0)] : 0.0f;
    const float l1 = isFinite(data.transientL[static_cast<size_t>(i1)]) ? data.transientL[static_cast<size_t>(i1)] : 0.0f;
    const float r0 = isFinite(data.transientR[static_cast<size_t>(i0)]) ? data.transientR[static_cast<size_t>(i0)] : 0.0f;
    const float r1 = isFinite(data.transientR[static_cast<size_t>(i1)]) ? data.transientR[static_cast<size_t>(i1)] : 0.0f;

    outL = linearInterpolate(l0, l1, frac) * tailEnv;
    outR = linearInterpolate(r0, r1, frac) * tailEnv;
}

inline bool isRawBufValid(const RawSampleBuffer* buf) noexcept {
    return buf != nullptr
        && buf->valid
        && buf->numFrames > 0
        && buf->left.size() >= static_cast<size_t>(buf->numFrames)
        && buf->right.size() >= static_cast<size_t>(buf->numFrames)
        && isFinite(buf->sampleRate)
        && buf->sampleRate >= 8000.0;
}

inline double computeRawPlaybackRate(const RawSampleBuffer& buf,
                                     double hostSampleRate,
                                     double voiceMidi,
                                     bool keyTrack,
                                     float tuneSemi) noexcept {
    const double baseRate = buf.sampleRate / std::max(8000.0, hostSampleRate);
    const double cleanTune = static_cast<double>(safeClamp(tuneSemi, -24.0f, 24.0f, 0.0f));
    if (!keyTrack) {
        const double tuneRatio = (std::abs(cleanTune) > 1.0e-5) ? std::pow(2.0, cleanTune / 12.0) : 1.0;
        return safeClamp(baseRate * tuneRatio, 0.0625, 16.0, baseRate);
    }

    const double rootMidi = (isFinite(buf.detectedF0Hz) && buf.detectedF0Hz > 20.0f && buf.detectedF0Hz < 8000.0f)
        ? std::clamp(std::round(69.0 + 12.0 * std::log2(static_cast<double>(buf.detectedF0Hz) / 440.0)), 24.0, 96.0)
        : 48.0;
    const double pitchRatio = std::pow(2.0, (voiceMidi + cleanTune - rootMidi) / 12.0);
    return safeClamp(baseRate * pitchRatio, 0.0625, 16.0, baseRate);
}

inline float readSingleChannelHermite(const float* data,
                                      int numFrames,
                                      double pos,
                                      bool loopWrap) noexcept {
    if (numFrames <= 0) {
        return 0.0f;
    }
    if (numFrames == 1) {
        return isFinite(data[0]) ? data[0] : 0.0f;
    }

    const double clampedPos = loopWrap
        ? std::fmod(std::fmod(pos, static_cast<double>(numFrames)) + static_cast<double>(numFrames),
                    static_cast<double>(numFrames))
        : std::clamp(pos, 0.0, static_cast<double>(numFrames - 1));

    const int i0 = static_cast<int>(std::floor(clampedPos));
    const float mu = static_cast<float>(clampedPos - static_cast<double>(i0));

    int im1 = i0 - 1;
    int i1  = i0 + 1;
    int i2  = i0 + 2;

    if (loopWrap) {
        if (im1 < 0) im1 += numFrames;
        if (i1 >= numFrames) i1 -= numFrames;
        if (i2 >= numFrames) i2 -= numFrames;
    } else {
        im1 = std::clamp(im1, 0, numFrames - 1);
        i1  = std::clamp(i1,  0, numFrames - 1);
        i2  = std::clamp(i2,  0, numFrames - 1);
    }

    const float vM1 = isFinite(data[im1]) ? data[im1] : 0.0f;
    const float v0  = isFinite(data[i0])  ? data[i0]  : 0.0f;
    const float v1  = isFinite(data[i1])  ? data[i1]  : 0.0f;
    const float v2  = isFinite(data[i2])  ? data[i2]  : 0.0f;
    return interpolateHermite4P3O(vM1, v0, v1, v2, mu);
}

inline void readRawBufferHermite(const RawSampleBuffer& buf,
                                 double pos,
                                 bool loopWrap,
                                 float& outL,
                                 float& outR) noexcept {
    const int n = buf.numFrames;
    if (n <= 0) {
        outL = 0.0f;
        outR = 0.0f;
        return;
    }
    if (n == 1) {
        outL = isFinite(buf.left[0]) ? buf.left[0] : 0.0f;
        outR = isFinite(buf.right[0]) ? buf.right[0] : 0.0f;
        return;
    }

    const double clampedPos = loopWrap
        ? std::fmod(std::fmod(pos, static_cast<double>(n)) + static_cast<double>(n), static_cast<double>(n))
        : std::clamp(pos, 0.0, static_cast<double>(n - 1));

    const int i0 = static_cast<int>(std::floor(clampedPos));
    const float mu = static_cast<float>(clampedPos - static_cast<double>(i0));

    int im1 = i0 - 1;
    int i1  = i0 + 1;
    int i2  = i0 + 2;

    if (loopWrap) {
        if (im1 < 0) im1 += n;
        if (i1 >= n) i1 -= n;
        if (i2 >= n) i2 -= n;
    } else {
        im1 = std::clamp(im1, 0, n - 1);
        i1  = std::clamp(i1,  0, n - 1);
        i2  = std::clamp(i2,  0, n - 1);
    }

    const float* const lData = buf.left.data();
    const float* const rData = buf.right.data();
    const float lm1 = isFinite(lData[im1]) ? lData[im1] : 0.0f;
    const float l0  = isFinite(lData[i0])  ? lData[i0]  : 0.0f;
    const float l1  = isFinite(lData[i1])  ? lData[i1]  : 0.0f;
    const float l2  = isFinite(lData[i2])  ? lData[i2]  : 0.0f;

    const float rm1 = isFinite(rData[im1]) ? rData[im1] : 0.0f;
    const float r0  = isFinite(rData[i0])  ? rData[i0]  : 0.0f;
    const float r1  = isFinite(rData[i1])  ? rData[i1]  : 0.0f;
    const float r2  = isFinite(rData[i2])  ? rData[i2]  : 0.0f;

    outL = interpolateHermite4P3O(lm1, l0, l1, l2, mu);
    outR = interpolateHermite4P3O(rm1, r0, r1, r2, mu);
}

inline void stepSingleRawStream(const RawSampleBuffer& buf,
                                double& pos,
                                bool& done,
                                double rate,
                                bool loopEnabled,
                                float& outL,
                                float& outR) noexcept {
    outL = 0.0f;
    outR = 0.0f;

    const int n = buf.numFrames;
    if (n <= 0) {
        done = true;
        return;
    }

    if (loopEnabled) {
        done = false;
        const int xfadeFrames = std::min(n / 8, static_cast<int>(0.010 * buf.sampleRate));
        const int loopSpan = std::max(1, n - xfadeFrames);

        if (pos >= static_cast<double>(n)) {
            pos = std::fmod(pos - static_cast<double>(xfadeFrames), static_cast<double>(loopSpan))
                + static_cast<double>(xfadeFrames);
        } else if (pos < 0.0) {
            pos = 0.0;
        }

        if (xfadeFrames >= 4 && pos >= static_cast<double>(loopSpan)) {
            const float t = safeClamp(
                static_cast<float>((pos - static_cast<double>(loopSpan)) / static_cast<double>(xfadeFrames)),
                0.0f, 1.0f, 0.0f);
            float tailL = 0.0f, tailR = 0.0f, headL = 0.0f, headR = 0.0f;
            readRawBufferHermite(buf, pos, false, tailL, tailR);
            readRawBufferHermite(buf, pos - static_cast<double>(loopSpan), false, headL, headR);

            // Equal-power cosine loop crossfade (zero clicks, constant loudness)
            const float gTail = std::cos(kHalfPi * t);
            const float gHead = std::sin(kHalfPi * t);
            outL = flushDenormal(tailL * gTail + headL * gHead);
            outR = flushDenormal(tailR * gTail + headR * gHead);
        } else {
            readRawBufferHermite(buf, pos, false, outL, outR);
        }

        pos += rate;
        if (pos >= static_cast<double>(n)) {
            pos -= static_cast<double>(loopSpan);
        }
        return;
    }

    // One-shot playback with smooth ~4 ms end cosine fade-out
    if (done || pos >= static_cast<double>(n)) {
        done = true;
        return;
    }

    readRawBufferHermite(buf, pos, false, outL, outR);

    const int endFadeFrames = std::min(n / 4, std::max(16, static_cast<int>(0.004 * buf.sampleRate)));
    const double fadeStart = static_cast<double>(n - endFadeFrames);
    if (endFadeFrames > 1 && pos >= fadeStart) {
        const float t = safeClamp(
            static_cast<float>((pos - fadeStart) / static_cast<double>(endFadeFrames)),
            0.0f, 1.0f, 1.0f);
        const float env = 0.5f * (1.0f + std::cos(kPi * t));
        outL = flushDenormal(outL * env);
        outR = flushDenormal(outR * env);
    }

    pos += rate;
    if (pos >= static_cast<double>(n)) {
        done = true;
    }
}

inline void stepSingleRawStreamPhaseMod(const RawSampleBuffer& buf,
                                        double& pos,
                                        bool& done,
                                        double rate,
                                        bool loopEnabled,
                                        double phaseOffsetFramesL,
                                        double phaseOffsetFramesR,
                                        float& outL,
                                        float& outR) noexcept {
    outL = 0.0f;
    outR = 0.0f;

    const int n = buf.numFrames;
    if (n <= 0) {
        done = true;
        return;
    }

    if (loopEnabled) {
        done = false;
        const int xfadeFrames = std::min(n / 8, static_cast<int>(0.010 * buf.sampleRate));
        const int loopSpan = std::max(1, n - xfadeFrames);

        if (pos >= static_cast<double>(n)) {
            pos = std::fmod(pos - static_cast<double>(xfadeFrames), static_cast<double>(loopSpan))
                + static_cast<double>(xfadeFrames);
        } else if (pos < 0.0) {
            pos = 0.0;
        }

        if (xfadeFrames >= 4 && pos >= static_cast<double>(loopSpan)) {
            const float t = safeClamp(
                static_cast<float>((pos - static_cast<double>(loopSpan)) / static_cast<double>(xfadeFrames)),
                0.0f, 1.0f, 0.0f);
            const float tailL = readSingleChannelHermite(buf.left.data(),  n, pos + phaseOffsetFramesL, true);
            const float tailR = readSingleChannelHermite(buf.right.data(), n, pos + phaseOffsetFramesR, true);
            const double headBase = pos - static_cast<double>(loopSpan);
            const float headL = readSingleChannelHermite(buf.left.data(),  n, headBase + phaseOffsetFramesL, true);
            const float headR = readSingleChannelHermite(buf.right.data(), n, headBase + phaseOffsetFramesR, true);
            const float gTail = std::cos(kHalfPi * t);
            const float gHead = std::sin(kHalfPi * t);
            outL = flushDenormal(tailL * gTail + headL * gHead);
            outR = flushDenormal(tailR * gTail + headR * gHead);
        } else {
            outL = readSingleChannelHermite(buf.left.data(),  n, pos + phaseOffsetFramesL, true);
            outR = readSingleChannelHermite(buf.right.data(), n, pos + phaseOffsetFramesR, true);
        }

        pos += rate;
        if (pos >= static_cast<double>(n)) {
            pos -= static_cast<double>(loopSpan);
        }
        return;
    }

    if (done || pos >= static_cast<double>(n)) {
        done = true;
        return;
    }

    outL = readSingleChannelHermite(buf.left.data(),  n, pos + phaseOffsetFramesL, false);
    outR = readSingleChannelHermite(buf.right.data(), n, pos + phaseOffsetFramesR, false);

    const int endFadeFrames = std::min(n / 4, std::max(16, static_cast<int>(0.004 * buf.sampleRate)));
    const double fadeStart = static_cast<double>(n - endFadeFrames);
    if (endFadeFrames > 1 && pos >= fadeStart) {
        const float t = safeClamp(
            static_cast<float>((pos - fadeStart) / static_cast<double>(endFadeFrames)),
            0.0f, 1.0f, 1.0f);
        const float env = 0.5f * (1.0f + std::cos(kPi * t));
        outL = flushDenormal(outL * env);
        outR = flushDenormal(outR * env);
    }

    pos += rate;
    if (pos >= static_cast<double>(n)) {
        done = true;
    }
}

} // namespace

// ============================================================================
// StereoVocoder24: Zero-Allocation Cascaded 4th-Order 24-Band Stereo Vocoder
// ============================================================================
void BassEngine::StereoVocoder24::prepare(double sampleRate) noexcept {
    const double sr = (isFinite(sampleRate) && sampleRate >= 8000.0 && sampleRate <= 384000.0)
        ? sampleRate
        : 48000.0;

    constexpr double kMinFc = 65.0;
    constexpr double kMaxFc = 13500.0;
    const double maxSafeFc = sr * 0.44;
    const double ratio = kMaxFc / kMinFc;

    for (size_t b = 0; b < kNumBands; ++b) {
        const double frac = static_cast<double>(b) / static_cast<double>(kNumBands - 1);
        const double fc = std::min(kMinFc * std::pow(ratio, frac), maxSafeFc);
        const double gD = std::tan(kPiDouble * (fc / sr));
        const float g = static_cast<float>(gD);
        const float a1 = 1.0f / (1.0f + g * (g + kBandK));
        mA1[b] = a1;
        mA2[b] = g * a1;
        mA3[b] = g * mA2[b];
        // Gentle chest-resonance warmth on lowest 4 bands (65..170 Hz)
        mWarmWeight[b] = (b < 4u) ? 1.25f : 1.0f;
    }

    mModAttackCoeff  = static_cast<float>(1.0 - std::exp(-1.0 / (0.004 * sr)));
    mModReleaseCoeff = static_cast<float>(1.0 - std::exp(-1.0 / (0.022 * sr)));
    mCarEnvCoeff     = static_cast<float>(1.0 - std::exp(-1.0 / (0.012 * sr)));

    // 1-pole ~3.2 kHz HPF for Modulator unvoiced throat rasp / sibilance pass
    const double hpFc = std::min(3200.0, sr * 0.40);
    mGritHpAlpha = static_cast<float>(1.0 / (1.0 + kTwoPiDouble * (hpFc / sr)));

    reset();
}

void BassEngine::StereoVocoder24::reset() noexcept {
    mMod1Ic1L.fill(0.0f); mMod1Ic2L.fill(0.0f);
    mMod1Ic1R.fill(0.0f); mMod1Ic2R.fill(0.0f);
    mMod2Ic1L.fill(0.0f); mMod2Ic2L.fill(0.0f);
    mMod2Ic1R.fill(0.0f); mMod2Ic2R.fill(0.0f);

    mCar1Ic1L.fill(0.0f); mCar1Ic2L.fill(0.0f);
    mCar1Ic1R.fill(0.0f); mCar1Ic2R.fill(0.0f);
    mCar2Ic1L.fill(0.0f); mCar2Ic2L.fill(0.0f);
    mCar2Ic1R.fill(0.0f); mCar2Ic2R.fill(0.0f);

    mEnvModL.fill(0.0f); mEnvModR.fill(0.0f);
    mEnvCarL.fill(0.0f); mEnvCarR.fill(0.0f);
    mBandGainL.fill(0.0f); mBandGainR.fill(0.0f);

    mGritPrevInL       = 0.0f;
    mGritPrevInR       = 0.0f;
    mGritHpOutL        = 0.0f;
    mGritHpOutR        = 0.0f;
    mGainUpdateCounter = 0;
}

void BassEngine::StereoVocoder24::updateBandGains(float vocFocus, float vocShift) noexcept {
    const float focus = safeClamp(vocFocus, 0.0f, 1.0f, 0.65f);
    const float shift = safeClamp(vocShift, -12.0f, 12.0f, 0.0f);
    const float shiftBands = shift * 0.5f;

    std::array<float, kNumBands> sharpL {};
    std::array<float, kNumBands> sharpR {};
    std::array<float, kNumBands> inhibL {};
    std::array<float, kNumBands> inhibR {};

    // 1. Peak-normalized scale-invariant spectral contrast sharpening
    // Preserves full broadband modulator loudness (growls, vocals, drums) while still carving crisp formants!
    float peakL = 1.0e-4f;
    float peakR = 1.0e-4f;
    for (size_t b = 0; b < kNumBands; ++b) {
        peakL = std::max(peakL, mEnvModL[b]);
        peakR = std::max(peakR, mEnvModR[b]);
    }
    const float invPeakL = 1.0f / peakL;
    const float invPeakR = 1.0f / peakR;
    for (size_t b = 0; b < kNumBands; ++b) {
        const float eL = std::max(0.0f, mEnvModL[b]);
        const float eR = std::max(0.0f, mEnvModR[b]);
        const float normL = eL * invPeakL;
        const float normR = eR * invPeakR;
        const float contrastL = normL * ((1.0f - 0.85f * focus) + 0.85f * focus * normL);
        const float contrastR = normR * ((1.0f - 0.85f * focus) + 0.85f * focus * normR);
        sharpL[b] = contrastL * peakL;
        sharpR[b] = contrastR * peakR;
    }

    // 2. Subtle lateral inhibition across adjacent bands + soft-knee broadband modulator AGC
    // Stabilizes loudness across quiet broadband audio (vocals/growls) and hot tonal modulators
    // while keeping silence strictly 0.0 and preserving 100% of spectral formant contrast!
    const float latCoeff = 0.16f * focus;
    float sumInhibSqL = 0.0f;
    float sumInhibSqR = 0.0f;
    for (size_t b = 0; b < kNumBands; ++b) {
        const float prevL = (b > 0u) ? sharpL[b - 1u] : 0.0f;
        const float nextL = (b + 1u < kNumBands) ? sharpL[b + 1u] : 0.0f;
        inhibL[b] = std::max(0.0f, sharpL[b] - latCoeff * (prevL + nextL));
        sumInhibSqL += inhibL[b] * inhibL[b];

        const float prevR = (b > 0u) ? sharpR[b - 1u] : 0.0f;
        const float nextR = (b + 1u < kNumBands) ? sharpR[b + 1u] : 0.0f;
        inhibR[b] = std::max(0.0f, sharpR[b] - latCoeff * (prevR + nextR));
        sumInhibSqR += inhibR[b] * inhibR[b];
    }
    const float agcL = 1.0f / (0.22f + 3.2f * std::sqrt(sumInhibSqL));
    const float agcR = 1.0f / (0.22f + 3.2f * std::sqrt(sumInhibSqR));

    // 3. Fractional formant band shift + Formant-Normalized Transfer with warm chest resonance
    constexpr float kMaxBandF = static_cast<float>(kNumBands - 1u);
    for (size_t b = 0; b < kNumBands; ++b) {
        const float srcB = std::clamp(static_cast<float>(b) - shiftBands, 0.0f, kMaxBandF);
        const size_t i0  = static_cast<size_t>(srcB);
        const size_t i1  = std::min(i0 + 1u, kNumBands - 1u);
        const float frac = srcB - static_cast<float>(i0);

        const float modEnvL = (inhibL[i0] + frac * (inhibL[i1] - inhibL[i0])) * agcL;
        const float modEnvR = (inhibR[i0] + frac * (inhibR[i1] - inhibR[i0])) * agcR;

        const float w      = mWarmWeight[b];
        const float denomL = std::sqrt(mEnvCarL[b] * mEnvCarL[b] + 0.000100f); // 0.010 balanced floor
        const float denomR = std::sqrt(mEnvCarR[b] * mEnvCarR[b] + 0.000100f);
        mBandGainL[b] = std::clamp((modEnvL / denomL) * w, 0.0f, 12.0f);
        mBandGainR[b] = std::clamp((modEnvR / denomR) * w, 0.0f, 12.0f);
    }
}

void BassEngine::StereoVocoder24::processSubBlock(const float* modL,
                                                  const float* modR,
                                                  const float* carL,
                                                  const float* carR,
                                                  float* outL,
                                                  float* outR,
                                                  int subLen,
                                                  float morph01,
                                                  float vocFocus,
                                                  float vocShift,
                                                  float vocGrit) noexcept {
    const float m      = safeClamp(morph01, 0.0f, 1.0f, 0.0f);
    const float grit   = safeClamp(vocGrit, 0.0f, 1.0f, 0.25f);
    const float dryCar = std::cos(m * kHalfPi);
    const float wetVoc = std::sin(m * kHalfPi);
    const float modAtt = mModAttackCoeff;
    const float modRel = mModReleaseCoeff;
    const float carEnv = mCarEnvCoeff;
    constexpr float kVocMakeup = 1.38f;
    constexpr float kSoftCeil  = 1.20f;
    constexpr float kInvCeil   = 1.0f / kSoftCeil;

    auto tickTptBpFast = [](float x, float a1, float a2, float a3, float& ic1, float& ic2) noexcept -> float {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        return v1 * kBandK;
    };

    int pos = 0;
    while (pos < subLen) {
        if (mGainUpdateCounter == 0) {
            updateBandGains(vocFocus, vocShift);
        }
        const int chunk = std::min(subLen - pos, kGainUpdateStride - mGainUpdateCounter);
        mGainUpdateCounter = (mGainUpdateCounter + chunk) & (kGainUpdateStride - 1);

        std::array<float, kGainUpdateStride> cModL {}, cModR {}, cCarL {}, cCarR {};
        std::array<float, kGainUpdateStride> cExcCarL {}, cExcCarR {};
        std::array<float, kGainUpdateStride> vocSumL {}, vocSumR {};

        for (int s = 0; s < chunk; ++s) {
            const size_t su = static_cast<size_t>(s);
            const float xML = isFinite(modL[pos + s]) ? modL[pos + s] : 0.0f;
            const float xMR = isFinite(modR[pos + s]) ? modR[pos + s] : 0.0f;
            const float xCL = isFinite(carL[pos + s]) ? carL[pos + s] : 0.0f;
            const float xCR = isFinite(carR[pos + s]) ? carR[pos + s] : 0.0f;
            cModL[su] = xML;
            cModR[su] = xMR;
            cCarL[su] = xCL;
            cCarR[su] = xCR;
            // Subtle zero-alloc harmonic exciter on wet carrier ONLY so acoustic/dark carriers (cello, pads)
            // supply crisp upper overtones without adding harsh 6 kHz distortion when vocGrit == 0.
            cExcCarL[su] = xCL + 0.24f * (std::tanh(xCL * 3.0f) - xCL);
            cExcCarR[su] = xCR + 0.24f * (std::tanh(xCR * 3.0f) - xCR);
        }

        // Band-outer, 8-sample-inner: keeps all 4th-order SVF + envelope states register-resident!
        for (size_t b = 0; b < kNumBands; ++b) {
            const float a1 = mA1[b];
            const float a2 = mA2[b];
            const float a3 = mA3[b];
            const float gL = mBandGainL[b];
            const float gR = mBandGainR[b];

            float m1c1L = mMod1Ic1L[b], m1c2L = mMod1Ic2L[b];
            float m2c1L = mMod2Ic1L[b], m2c2L = mMod2Ic2L[b];
            float m1c1R = mMod1Ic1R[b], m1c2R = mMod1Ic2R[b];
            float m2c1R = mMod2Ic1R[b], m2c2R = mMod2Ic2R[b];

            float c1c1L = mCar1Ic1L[b], c1c2L = mCar1Ic2L[b];
            float c2c1L = mCar2Ic1L[b], c2c2L = mCar2Ic2L[b];
            float c1c1R = mCar1Ic1R[b], c1c2R = mCar1Ic2R[b];
            float c2c1R = mCar2Ic1R[b], c2c2R = mCar2Ic2R[b];

            float envML = mEnvModL[b], envMR = mEnvModR[b];
            float envCL = mEnvCarL[b], envCR = mEnvCarR[b];

            for (int s = 0; s < chunk; ++s) {
                const size_t su = static_cast<size_t>(s);
                const float xModL = cModL[su];
                const float xModR = cModR[su];
                const float xCarL = cExcCarL[su];
                const float xCarR = cExcCarR[su];

                // Cascaded 4th-order Modulator stereo TPT Bandpass (-12 dB/oct skirts, unity peak)
                const float m1L  = tickTptBpFast(xModL, a1, a2, a3, m1c1L, m1c2L);
                const float mBpL = tickTptBpFast(m1L,   a1, a2, a3, m2c1L, m2c2L);

                const float m1R  = tickTptBpFast(xModR, a1, a2, a3, m1c1R, m1c2R);
                const float mBpR = tickTptBpFast(m1R,   a1, a2, a3, m2c1R, m2c2R);

                // Cascaded 4th-order Carrier stereo TPT Bandpass (-12 dB/oct skirts, unity peak)
                const float c1L  = tickTptBpFast(xCarL, a1, a2, a3, c1c1L, c1c2L);
                const float cBpL = tickTptBpFast(c1L,   a1, a2, a3, c2c1L, c2c2L);

                const float c1R  = tickTptBpFast(xCarR, a1, a2, a3, c1c1R, c1c2R);
                const float cBpR = tickTptBpFast(c1R,   a1, a2, a3, c2c1R, c2c2R);

                // Rectified envelope followers
                const float absML = std::abs(mBpL);
                envML += ((absML > envML) ? modAtt : modRel) * (absML - envML);

                const float absMR = std::abs(mBpR);
                envMR += ((absMR > envMR) ? modAtt : modRel) * (absMR - envMR);

                envCL += carEnv * (std::abs(cBpL) - envCL);
                envCR += carEnv * (std::abs(cBpR) - envCR);

                vocSumL[su] += cBpL * gL;
                vocSumR[su] += cBpR * gR;
            }

            mMod1Ic1L[b] = flushDenormal(m1c1L); mMod1Ic2L[b] = flushDenormal(m1c2L);
            mMod2Ic1L[b] = flushDenormal(m2c1L); mMod2Ic2L[b] = flushDenormal(m2c2L);
            mMod1Ic1R[b] = flushDenormal(m1c1R); mMod1Ic2R[b] = flushDenormal(m1c2R);
            mMod2Ic1R[b] = flushDenormal(m2c1R); mMod2Ic2R[b] = flushDenormal(m2c2R);

            mCar1Ic1L[b] = flushDenormal(c1c1L); mCar1Ic2L[b] = flushDenormal(c1c2L);
            mCar2Ic1L[b] = flushDenormal(c2c1L); mCar2Ic2L[b] = flushDenormal(c2c2L);
            mCar1Ic1R[b] = flushDenormal(c1c1R); mCar1Ic2R[b] = flushDenormal(c1c2R);
            mCar2Ic1R[b] = flushDenormal(c2c1R); mCar2Ic2R[b] = flushDenormal(c2c2R);

            mEnvModL[b]  = flushDenormal(envML); mEnvModR[b]  = flushDenormal(envMR);
            mEnvCarL[b]  = flushDenormal(envCL); mEnvCarR[b]  = flushDenormal(envCR);
        }

        // Unvoiced HF throat rasp HPF + soft tanh safety ceiling + equal-power dry Carrier <-> wet Vocode mix
        for (int s = 0; s < chunk; ++s) {
            const size_t su = static_cast<size_t>(s);
            const float xModL = cModL[su];
            const float xModR = cModR[su];
            const float xCarL = cCarL[su];
            const float xCarR = cCarR[su];

            const float hpL = mGritHpAlpha * (mGritHpOutL + xModL - mGritPrevInL);
            mGritPrevInL = flushDenormal(xModL);
            mGritHpOutL  = flushDenormal(hpL);

            const float hpR = mGritHpAlpha * (mGritHpOutR + xModR - mGritPrevInR);
            mGritPrevInR = flushDenormal(xModR);
            mGritHpOutR  = flushDenormal(hpR);

            const float raspL = hpL * grit * 0.65f;
            const float raspR = hpR * grit * 0.65f;
            const float shapedL = kSoftCeil * std::tanh((vocSumL[su] * kVocMakeup + raspL) * kInvCeil);
            const float shapedR = kSoftCeil * std::tanh((vocSumR[su] * kVocMakeup + raspR) * kInvCeil);

            outL[pos + s] = flushDenormal(xCarL * dryCar + shapedL * wetVoc);
            outR[pos + s] = flushDenormal(xCarR * dryCar + shapedR * wetVoc);
        }

        pos += chunk;
    }
}

void BassEngine::prepare(double sampleRate, int maxBlockSize) noexcept {
    (void)maxBlockSize;
    mSampleRate     = (isFinite(sampleRate) && sampleRate >= 8000.0 && sampleRate <= 384000.0)
        ? sampleRate
        : 48000.0;
    mSampleRateF    = static_cast<float>(mSampleRate);
    mInvSampleRateF = 1.0f / mSampleRateF;

    // 5 ms Hann crossfade duration for click-free LRU voice stealing
    mHannFadeSamples = std::max(16, static_cast<int>(std::round(0.005 * mSampleRate)));

    // ~4.2 kHz 1-pole LPF coefficient for CrossFm modulator smoothing
    const float crossFmFc = std::min(4200.0f, 0.42f * mSampleRateF);
    mCrossFmLpAlpha = 1.0f - std::exp(-kTwoPi * crossFmFc * mInvSampleRateF);

    // Precompute 15 ms live sustain-knob smoother & dual-layer transient exciter coefficients once in prepare()
    mAdsrSustainCoeff   = 1.0f - std::exp(-mInvSampleRateF / 0.015f);
    mKnockDecayCoeff    = std::exp(-mInvSampleRateF / 0.0075f);
    mSnapDecayCoeff     = std::exp(-mInvSampleRateF / 0.0028f);
    mTransFadeStartSamp = std::max(16, static_cast<int>(std::round(0.020 * mSampleRate)));
    mTransMaxSamp       = std::max(mTransFadeStartSamp + 16, static_cast<int>(std::round(0.024 * mSampleRate)));

    mLevelSmoother.setSampleRate(mSampleRateF);
    mLevelSmoother.setTimeConstant(0.012f);
    mLevelSmoother.reset(0.80f);

    mDryLevelSmoother.setSampleRate(mSampleRateF);
    mDryLevelSmoother.setTimeConstant(0.012f);
    mDryLevelSmoother.reset(0.80f);

    mPitchBendSmoother.setSampleRate(mSampleRateF);
    mPitchBendSmoother.setTimeConstant(0.006f);
    mPitchBendSmoother.reset(0.0f);

    for (size_t s = 0; s < kNumBassSlots; ++s) {
        mSlotLevelSmoothers[s].setSampleRate(mSampleRateF);
        mSlotLevelSmoothers[s].setTimeConstant(0.012f);
        mSlotLevelSmoothers[s].reset(0.80f);

        mSlotDryLevelSmoothers[s].setSampleRate(mSampleRateF);
        mSlotDryLevelSmoothers[s].setTimeConstant(0.012f);
        mSlotDryLevelSmoothers[s].reset(0.80f);

        mSlotVocoders[s].prepare(mSampleRate);
    }

    for (auto& v : mVoices) {
        v.bank.prepare(mSampleRate);
    }
    for (auto& s : mStealSlots) {
        s.bank.prepare(mSampleRate);
    }
    mVocoder.prepare(mSampleRate);

    reset();
}

void BassEngine::reset() noexcept {
    for (auto& v : mVoices) {
        v.reset();
    }
    for (auto& s : mStealSlots) {
        s.reset();
    }
    mVocoder.reset();
    for (size_t s = 0; s < kNumBassSlots; ++s) {
        mSlotVocoders[s].reset();
        mSlotLevelSmoothers[s].reset(0.80f);
        mSlotDryLevelSmoothers[s].reset(0.80f);
    }
    mHeldNotes.fill(0);
    mHeldVels.fill(0.0f);
    mHeldCount      = 0;
    mPitchBendSemi  = 0.0f;
    mNoteAgeCounter = 0;
    mLastActiveMidi = -1;
    mPitchBendSmoother.reset(0.0f);
    mPartialEnergyL.fill(0.0f);
    mPartialEnergyR.fill(0.0f);
}

void BassEngine::setVoiceAndChordMode(BassVoiceMode voiceMode, BassChordMode chordMode) noexcept {
    if (voiceMode != mCachedVoiceMode || chordMode != mCachedChordMode) {
        // Release all currently gated live voices cleanly so switching Mono<->Poly8
        // or Chord Stack while holding notes NEVER strands gated voices!
        mHeldCount = 0;
        for (auto& v : mVoices) {
            if (v.active && v.gate && v.bassSlot < 0) {
                v.gate              = false;
                v.envStage          = EnvStage::Release;
                v.releaseStartLevel = v.envLevel;
            }
        }
    }
    mCachedVoiceMode = voiceMode;
    mCachedChordMode = chordMode;
}

void BassEngine::setSlotModes(const std::array<BassVoiceMode, kNumBassSlots>& voiceModes,
                              const std::array<BassChordMode, kNumBassSlots>& chordModes,
                              const std::array<bool, kNumBassSlots>& useChordStack) noexcept {
    for (size_t s = 0; s < kNumBassSlots; ++s) {
        const bool modeChanged = (voiceModes[s] != mSlotVoiceMode[s])
                              || (chordModes[s] != mSlotChordMode[s])
                              || (useChordStack[s] != mSlotUseChordStack[s]);
        if (modeChanged) {
            // Release any gated secondary chord voices on this slot cleanly if voice/chord mode changes
            const int slotIdx = static_cast<int>(s);
            for (auto& v : mVoices) {
                if (v.active && v.gate && v.bassSlot == slotIdx) {
                    const bool shrinkingToMono = (!useChordStack[s] || voiceModes[s] == BassVoiceMode::MonoLegato);
                    if (shrinkingToMono && v.chordIntervalSemi != 0) {
                        v.gate              = false;
                        v.envStage          = EnvStage::Release;
                        v.releaseStartLevel = v.envLevel;
                    }
                }
            }
        }
        mSlotVoiceMode[s]     = voiceModes[s];
        mSlotChordMode[s]     = chordModes[s];
        mSlotUseChordStack[s] = useChordStack[s];
    }
}

void BassEngine::setPitchBend(float semitones) noexcept {
    mPitchBendSemi = safeClamp(semitones, -24.0f, 24.0f, 0.0f);
    mPitchBendSmoother.setTarget(mPitchBendSemi);
}

int BassEngine::getChordIntervals(BassChordMode mode, std::array<int, 5>& outIntervals) noexcept {
    outIntervals = { 0, 0, 0, 0, 0 };
    switch (mode) {
        case BassChordMode::Single:
            return 1;
        case BassChordMode::Octave:
            outIntervals = { 0, 12, 0, 0, 0 };
            return 2;
        case BassChordMode::Power5th:
            outIntervals = { 0, 7, 12, 0, 0 };
            return 3;
        case BassChordMode::Minor7th:
            outIntervals = { 0, 3, 7, 10, 0 };
            return 4;
        case BassChordMode::Minor9th:
            outIntervals = { 0, 3, 7, 10, 14 };
            return 5;
        default:
            return 1;
    }
}

void BassEngine::pushStealFadeOut(const BassVoice& stolen) noexcept {
    if (!stolen.active || stolen.envLevel <= 1.0e-5f) {
        return;
    }

    // Pick a free slot, or the slot closest to finishing its 5 ms fade
    size_t bestIdx = 0;
    float bestProgress = -1.0f;
    for (size_t i = 0; i < kMaxStealFadeSlots; ++i) {
        if (!mStealSlots[i].active) {
            bestIdx = i;
            break;
        }
        const float progress = (mStealSlots[i].fadeLen > 0)
            ? (static_cast<float>(mStealSlots[i].fadePos) / static_cast<float>(mStealSlots[i].fadeLen))
            : 1.0f;
        if (progress > bestProgress) {
            bestProgress = progress;
            bestIdx = i;
        }
    }

    auto& slot = mStealSlots[bestIdx];
    slot.bank           = stolen.bank;
    slot.active         = true;
    slot.bassSlot       = stolen.bassSlot;
    slot.startGain      = flushDenormal(stolen.envLevel * stolen.velocity * stolen.chordVoiceScale);
    slot.fadePos        = 0;
    slot.fadeLen        = mHannFadeSamples;
    slot.rawPosA        = stolen.rawPosA;
    slot.rawPosB        = stolen.rawPosB;
    slot.rawDoneA       = stolen.rawDoneA;
    slot.rawDoneB       = stolen.rawDoneB;
    slot.spliceInB      = stolen.spliceInB;
    slot.spliceXfadePos = stolen.spliceXfadePos;
    slot.crossFmLpL     = stolen.crossFmLpL;
    slot.crossFmLpR     = stolen.crossFmLpR;
    slot.midiPitch      = stolen.lastShiftedMidi;
    slot.morphAb        = stolen.lastMorphAb;
    slot.rawBlend       = stolen.lastRawBlend;
    slot.fxSend         = stolen.lastFxSend;
}

int BassEngine::allocatePolyVoiceIndex(bool forLive, int requestingSlot) noexcept {
    const size_t startIdx = forLive ? 0u : 1u;

    // 1. Prefer an idle voice (sequencer slots prefer 1..15 first to keep voice 0 free for live MonoLegato)
    for (size_t i = startIdx; i < kMaxBassVoices; ++i) {
        if (!mVoices[i].active) {
            return static_cast<int>(i);
        }
    }
    if (!forLive && !mVoices[0].active) {
        return 0;
    }

    // 2. Prefer a releasing voice with the lowest envelope level (oldest quietest tail)
    int bestReleaseIdx = -1;
    float lowestReleaseEnv = 1.0e9f;
    for (size_t i = startIdx; i < kMaxBassVoices; ++i) {
        if (!mVoices[i].gate) {
            if (mVoices[i].envLevel < lowestReleaseEnv) {
                lowestReleaseEnv = mVoices[i].envLevel;
                bestReleaseIdx = static_cast<int>(i);
            }
        }
    }
    if (!forLive && !mVoices[0].gate && mVoices[0].envLevel < lowestReleaseEnv) {
        bestReleaseIdx = 0;
    }
    if (bestReleaseIdx >= 0) {
        return bestReleaseIdx;
    }

    // 3. If a Poly8 sequencer slot requests a voice while the pool is full, recycle its own oldest voice first
    if (requestingSlot >= 0) {
        int slotCount = 0;
        int oldestSameSlotIdx = -1;
        uint64_t oldestSameAge = UINT64_MAX;
        for (size_t i = 0; i < kMaxBassVoices; ++i) {
            if (mVoices[i].bassSlot == requestingSlot) {
                ++slotCount;
                if (mVoices[i].ageOrder < oldestSameAge) {
                    oldestSameAge = mVoices[i].ageOrder;
                    oldestSameSlotIdx = static_cast<int>(i);
                }
            }
        }
        if (slotCount > 1 && oldestSameSlotIdx >= 0) {
            return oldestSameSlotIdx;
        }
    }

    // 4. LRU steal of oldest active held live voice (never steal sequencer slots unless pool is completely full)
    int oldestLiveIdx = -1;
    uint64_t oldestLiveAge = UINT64_MAX;
    for (size_t i = 0; i < kMaxBassVoices; ++i) {
        if (mVoices[i].bassSlot < 0 && mVoices[i].ageOrder < oldestLiveAge) {
            oldestLiveAge = mVoices[i].ageOrder;
            oldestLiveIdx = static_cast<int>(i);
        }
    }
    if (oldestLiveIdx >= 0) {
        return oldestLiveIdx;
    }

    // 5. Fallback: LRU steal of oldest active voice overall
    int oldestIdx = 0;
    uint64_t oldestAge = mVoices[0].ageOrder;
    for (size_t i = 1; i < kMaxBassVoices; ++i) {
        if (mVoices[i].ageOrder < oldestAge) {
            oldestAge = mVoices[i].ageOrder;
            oldestIdx = static_cast<int>(i);
        }
    }
    return oldestIdx;
}

void BassEngine::triggerVoiceFresh(BassVoice& voice,
                                   int rootMidi,
                                   int noteMidi,
                                   int intervalSemi,
                                   float chordScale,
                                   float vel,
                                   bool wasStolen,
                                   int bassSlot) noexcept {
    if (wasStolen && voice.active) {
        pushStealFadeOut(voice);
    }

    voice.bank.reset();
    voice.active            = true;
    voice.gate              = true;
    voice.bassSlot          = bassSlot;
    voice.rootMidiNote      = rootMidi;
    voice.midiNote          = noteMidi;
    voice.chordIntervalSemi = intervalSemi;
    voice.chordVoiceScale   = chordScale;
    voice.velocity          = vel;
    voice.ageOrder          = ++mNoteAgeCounter;
    voice.currentMidiPitch  = static_cast<float>(noteMidi);
    voice.targetMidiPitch   = static_cast<float>(noteMidi);
    voice.noteElapsedSec    = 0.0;
    voice.envStage          = EnvStage::Attack;
    voice.envLevel          = 0.0f;
    voice.releaseStartLevel = 0.0f;
    voice.stealFadeInPos    = 0;
    voice.stealFadeInLen    = wasStolen ? mHannFadeSamples : 0;
    voice.transientReadPos   = 0.0;
    voice.transientActive    = true;
    voice.synthKnockPhase    = 0.0f;
    voice.synthKnockEnv      = 1.0f;
    voice.synthSnapPhaseA    = 0.0f;
    voice.synthSnapPhaseB    = 0.0f;
    voice.synthSnapEnv       = 1.0f;
    voice.synthSnapRng       = 0x9E3779B9u ^ (static_cast<uint32_t>(noteMidi + 17) * 2654435761u);
    if (voice.synthSnapRng == 0u) {
        voice.synthSnapRng = 0x9E3779B9u;
    }
    voice.synthTransientSamp = 0;
    voice.rawPosA            = 0.0;
    voice.rawPosB            = 0.0;
    voice.rawPosInitialized  = false;
    voice.lastRawFrameAnchor = 0.0f;
    voice.rawDoneA           = false;
    voice.rawDoneB           = false;
    voice.spliceInB         = false;
    voice.spliceXfadePos    = 0.0;
    voice.crossFmLpL        = 0.0f;
    voice.crossFmLpR        = 0.0f;
    voice.lastShiftedMidi   = static_cast<float>(noteMidi);
}

void BassEngine::pushHeldNote(int midi, float vel) noexcept {
    removeHeldNote(midi);
    if (mHeldCount >= static_cast<int>(kMaxHeldNotes)) {
        for (int i = 1; i < static_cast<int>(kMaxHeldNotes); ++i) {
            mHeldNotes[static_cast<size_t>(i - 1)] = mHeldNotes[static_cast<size_t>(i)];
            mHeldVels[static_cast<size_t>(i - 1)]  = mHeldVels[static_cast<size_t>(i)];
        }
        mHeldCount = static_cast<int>(kMaxHeldNotes) - 1;
    }
    mHeldNotes[static_cast<size_t>(mHeldCount)] = midi;
    mHeldVels[static_cast<size_t>(mHeldCount)]  = vel;
    ++mHeldCount;
}

void BassEngine::removeHeldNote(int midi) noexcept {
    for (int i = 0; i < mHeldCount; ++i) {
        if (mHeldNotes[static_cast<size_t>(i)] == midi) {
            for (int j = i + 1; j < mHeldCount; ++j) {
                mHeldNotes[static_cast<size_t>(j - 1)] = mHeldNotes[static_cast<size_t>(j)];
                mHeldVels[static_cast<size_t>(j - 1)]  = mHeldVels[static_cast<size_t>(j)];
            }
            --mHeldCount;
            break;
        }
    }
}

void BassEngine::noteOn(int midi, float vel, bool legatoGlide, int bassSlot) noexcept {
    const int cleanMidi = std::clamp(midi, 0, 127);
    const float cleanVel = safeClamp(vel, 0.0f, 1.0f, 0.85f);
    if (cleanVel <= 1.0e-5f) {
        noteOff(cleanMidi, bassSlot);
        return;
    }

    mLastActiveMidi = cleanMidi;

    // Sequencer Bass Slots (0..3):
    // - When following patch or captured with Poly8 + ChordMode (mSlotUseChordStack[s] == true),
    //   spawns ALL chord intervals with natural overlapping release tails (1:1 keyboard parity!).
    // - When MonoLegato or slot has explicit spectrum override, runs as an independent per-slot
    //   mono-legato voice so B1..B4 coexist simultaneously without choking each other or live keys.
    if (bassSlot >= 0 && bassSlot < static_cast<int>(kNumBassSlots)) {
        const size_t s = static_cast<size_t>(bassSlot);
        const bool useChord = mSlotUseChordStack[s];
        const BassVoiceMode slotVoiceMode = useChord ? mSlotVoiceMode[s] : BassVoiceMode::MonoLegato;
        const BassChordMode slotChordMode = useChord ? mSlotChordMode[s] : BassChordMode::Single;

        if (slotVoiceMode == BassVoiceMode::Poly8) {
            std::array<int, 5> intervals {};
            const int chordCount = getChordIntervals(slotChordMode, intervals);
            const float chordScale = 1.0f / std::sqrt(static_cast<float>(chordCount));

            for (int c = 0; c < chordCount; ++c) {
                const int interval = intervals[static_cast<size_t>(c)];
                const int noteMidi = std::clamp(cleanMidi + interval, 0, 127);

                // Reuse existing voice on this exact slot playing same root+note if still active
                int chosenIdx = -1;
                for (size_t i = 0; i < kMaxBassVoices; ++i) {
                    if (mVoices[i].active && mVoices[i].bassSlot == bassSlot
                        && mVoices[i].rootMidiNote == cleanMidi && mVoices[i].midiNote == noteMidi) {
                        chosenIdx = static_cast<int>(i);
                        break;
                    }
                }
                if (chosenIdx < 0) {
                    chosenIdx = allocatePolyVoiceIndex(false, bassSlot);
                }

                auto& v = mVoices[static_cast<size_t>(chosenIdx)];
                if (legatoGlide && v.active && v.gate && v.bassSlot == bassSlot && chordCount == 1) {
                    v.rootMidiNote    = cleanMidi;
                    v.midiNote        = noteMidi;
                    v.targetMidiPitch = static_cast<float>(noteMidi);
                    v.velocity        = cleanVel;
                    v.ageOrder        = ++mNoteAgeCounter;
                } else {
                    const bool wasStolen = v.active && (v.envLevel > 1.0e-4f);
                    triggerVoiceFresh(v, cleanMidi, noteMidi, interval, chordScale, cleanVel, wasStolen, bassSlot);
                }
            }
            return;
        }

        // Independent per-slot MonoLegato voice
        int chosenIdx = -1;
        for (size_t i = 0; i < kMaxBassVoices; ++i) {
            if (mVoices[i].active && mVoices[i].bassSlot == bassSlot) {
                if (chosenIdx < 0 || mVoices[i].chordIntervalSemi == 0) {
                    chosenIdx = static_cast<int>(i);
                    if (mVoices[i].chordIntervalSemi == 0) {
                        break;
                    }
                }
            }
        }
        if (chosenIdx < 0) {
            chosenIdx = allocatePolyVoiceIndex(false, bassSlot);
        }

        // Release any leftover secondary gated chord voices on this slot cleanly
        for (size_t i = 0; i < kMaxBassVoices; ++i) {
            if (static_cast<int>(i) != chosenIdx && mVoices[i].active && mVoices[i].gate && mVoices[i].bassSlot == bassSlot) {
                mVoices[i].gate              = false;
                mVoices[i].envStage          = EnvStage::Release;
                mVoices[i].releaseStartLevel = mVoices[i].envLevel;
            }
        }

        auto& v = mVoices[static_cast<size_t>(chosenIdx)];
        if (legatoGlide && v.active && v.bassSlot == bassSlot) {
            v.gate              = true;
            v.rootMidiNote      = cleanMidi;
            v.midiNote          = cleanMidi;
            v.chordIntervalSemi = 0;
            v.chordVoiceScale   = 1.0f;
            v.velocity          = cleanVel;
            v.targetMidiPitch   = static_cast<float>(cleanMidi);
            v.ageOrder          = ++mNoteAgeCounter;
            if (v.envStage == EnvStage::Release || v.envStage == EnvStage::Idle) {
                v.envStage = EnvStage::Attack;
            }
        } else {
            const bool wasStolen = v.active && (v.envLevel > 1.0e-4f);
            triggerVoiceFresh(v, cleanMidi, cleanMidi, 0, 1.0f, cleanVel, wasStolen, bassSlot);
        }
        return;
    }

    // Live keyboard / MIDI note (bassSlot < 0)
    if (mCachedVoiceMode == BassVoiceMode::MonoLegato) {
        // Release any leftover secondary live voices from Poly8 mode cleanly (never touch sequencer slots!)
        for (size_t i = 1; i < kMaxBassVoices; ++i) {
            if (mVoices[i].active && mVoices[i].gate && mVoices[i].bassSlot < 0) {
                mVoices[i].gate = false;
                mVoices[i].envStage = EnvStage::Release;
                mVoices[i].releaseStartLevel = mVoices[i].envLevel;
            }
        }

        const bool hadHeldNotes = (mHeldCount > 0);
        pushHeldNote(cleanMidi, cleanVel);

        auto& v = mVoices[0];
        const bool doLegato = v.active && v.bassSlot < 0 && (hadHeldNotes || legatoGlide);
        if (doLegato) {
            v.gate              = true;
            v.bassSlot          = -1;
            v.rootMidiNote      = cleanMidi;
            v.midiNote          = cleanMidi;
            v.chordIntervalSemi = 0;
            v.chordVoiceScale   = 1.0f;
            v.velocity          = cleanVel;
            v.targetMidiPitch   = static_cast<float>(cleanMidi);
            v.ageOrder          = ++mNoteAgeCounter;
            if (mCachedGlideMs <= 0.1f && !legatoGlide) {
                v.currentMidiPitch = v.targetMidiPitch;
            }
            if (v.envStage == EnvStage::Release || v.envStage == EnvStage::Idle) {
                v.envStage = EnvStage::Attack;
            }
        } else {
            const bool wasStolen = v.active && (v.envLevel > 1.0e-4f);
            triggerVoiceFresh(v, cleanMidi, cleanMidi, 0, 1.0f, cleanVel, wasStolen, -1);
        }
        return;
    }

    // Poly8 mode (live keyboard): spawn all intervals for the selected BassChordMode
    std::array<int, 5> intervals {};
    const int chordCount = getChordIntervals(mCachedChordMode, intervals);
    const float chordScale = 1.0f / std::sqrt(static_cast<float>(chordCount));

    for (int c = 0; c < chordCount; ++c) {
        const int interval = intervals[static_cast<size_t>(c)];
        const int noteMidi = std::clamp(cleanMidi + interval, 0, 127);

        // Reuse existing live voice playing exact same root+note if already active
        int chosenIdx = -1;
        for (size_t i = 0; i < kMaxBassVoices; ++i) {
            if (mVoices[i].active && mVoices[i].bassSlot < 0
                && mVoices[i].rootMidiNote == cleanMidi && mVoices[i].midiNote == noteMidi) {
                chosenIdx = static_cast<int>(i);
                break;
            }
        }
        if (chosenIdx < 0) {
            chosenIdx = allocatePolyVoiceIndex(true);
        }

        auto& v = mVoices[static_cast<size_t>(chosenIdx)];
        if (legatoGlide && v.active && v.gate && v.bassSlot < 0 && chordCount == 1) {
            v.rootMidiNote    = cleanMidi;
            v.midiNote        = noteMidi;
            v.targetMidiPitch = static_cast<float>(noteMidi);
            v.velocity        = cleanVel;
            v.ageOrder        = ++mNoteAgeCounter;
        } else {
            const bool wasStolen = v.active && (v.envLevel > 1.0e-4f);
            triggerVoiceFresh(v, cleanMidi, noteMidi, interval, chordScale, cleanVel, wasStolen, -1);
        }
    }
}

void BassEngine::noteOff(int midi, int bassSlot) noexcept {
    const int cleanMidi = std::clamp(midi, 0, 127);

    // Sequencer Bass Slot release (0..3): release only voices tagged for this exact slot
    if (bassSlot >= 0 && bassSlot < static_cast<int>(kNumBassSlots)) {
        for (auto& v : mVoices) {
            if (v.active && v.gate && v.bassSlot == bassSlot
                && (v.rootMidiNote == cleanMidi || v.midiNote == cleanMidi)) {
                v.gate              = false;
                v.envStage          = EnvStage::Release;
                v.releaseStartLevel = v.envLevel;
            }
        }
        return;
    }

    // Live keyboard / MIDI noteOff (bassSlot < 0)
    if (mCachedVoiceMode == BassVoiceMode::MonoLegato) {
        removeHeldNote(cleanMidi);

        // Stuck-note guard: also release any gated secondary live voices from a prior mode
        for (size_t i = 1; i < kMaxBassVoices; ++i) {
            auto& sv = mVoices[i];
            if (sv.active && sv.gate && sv.bassSlot < 0
                && (sv.rootMidiNote == cleanMidi || sv.midiNote == cleanMidi)) {
                sv.gate              = false;
                sv.envStage          = EnvStage::Release;
                sv.releaseStartLevel = sv.envLevel;
            }
        }

        auto& v = mVoices[0];
        if (!v.active || v.bassSlot >= 0) {
            return;
        }
        if (mHeldCount > 0) {
            // Legato glide back to most recent still-held note
            const int prevMidi = mHeldNotes[static_cast<size_t>(mHeldCount - 1)];
            const float prevVel = mHeldVels[static_cast<size_t>(mHeldCount - 1)];
            v.rootMidiNote    = prevMidi;
            v.midiNote        = prevMidi;
            v.targetMidiPitch = static_cast<float>(prevMidi);
            v.velocity        = prevVel;
            v.gate            = true;
            mLastActiveMidi   = prevMidi;
            if (mCachedGlideMs <= 0.1f) {
                v.currentMidiPitch = v.targetMidiPitch;
            }
        } else if (v.gate) {
            v.gate              = false;
            v.envStage          = EnvStage::Release;
            v.releaseStartLevel = v.envLevel;
        }
        return;
    }

    // Poly8 mode: release every live voice triggered by this root MIDI key (including all chord tones)
    for (auto& v : mVoices) {
        if (v.active && v.gate && v.bassSlot < 0
            && (v.rootMidiNote == cleanMidi || v.midiNote == cleanMidi)) {
            v.gate              = false;
            v.envStage          = EnvStage::Release;
            v.releaseStartLevel = v.envLevel;
        }
    }
}

void BassEngine::allNotesOff() noexcept {
    mHeldCount = 0;
    for (auto& v : mVoices) {
        if (v.active && v.gate) {
            v.gate              = false;
            v.envStage          = EnvStage::Release;
            v.releaseStartLevel = v.envLevel;
        }
    }
}

int BassEngine::getActiveVoiceCount() const noexcept {
    int count = 0;
    for (const auto& v : mVoices) {
        if (v.active) {
            ++count;
        }
    }
    return count;
}

int BassEngine::getActiveMidiNote() const noexcept {
    uint64_t newestAge = 0;
    int newestMidi = -1;
    for (const auto& v : mVoices) {
        if (v.active && v.gate && v.ageOrder >= newestAge) {
            newestAge  = v.ageOrder;
            newestMidi = v.rootMidiNote;
        }
    }
    if (newestMidi >= 0) {
        return newestMidi;
    }
    for (const auto& v : mVoices) {
        if (v.active && v.ageOrder >= newestAge) {
            newestAge  = v.ageOrder;
            newestMidi = v.rootMidiNote;
        }
    }
    return newestMidi;
}

bool BassEngine::hasActiveVoicesForSlot(int slot) const noexcept {
    if (slot < 0 || slot >= static_cast<int>(kNumBassSlots)) {
        return false;
    }
    for (const auto& v : mVoices) {
        if (v.active && v.bassSlot == slot) {
            return true;
        }
    }
    for (const auto& st : mStealSlots) {
        if (st.active && st.bassSlot == slot) {
            return true;
        }
    }
    return false;
}

void BassEngine::getPartialEnergies(std::array<float, kNumBassPartials>& outL,
                                    std::array<float, kNumBassPartials>& outR) const noexcept {
    outL = mPartialEnergyL;
    outR = mPartialEnergyR;
}

float BassEngine::advanceAdsrSample(BassVoice& voice, const AdsrCoeffs& adsr) const noexcept {
    switch (voice.envStage) {
        case EnvStage::Attack: {
            voice.envLevel += adsr.attackStep;
            if (voice.envLevel >= 1.0f) {
                voice.envLevel = 1.0f;
                voice.envStage = EnvStage::Decay;
            }
            break;
        }
        case EnvStage::Decay: {
            voice.envLevel += adsr.decayCoeff * (adsr.sustainLevel - voice.envLevel);
            if (std::abs(voice.envLevel - adsr.sustainLevel) < 5.0e-4f) {
                voice.envLevel = adsr.sustainLevel;
                voice.envStage = EnvStage::Sustain;
            }
            break;
        }
        case EnvStage::Sustain: {
            voice.envLevel += adsr.sustainCoeff * (adsr.sustainLevel - voice.envLevel);
            break;
        }
        case EnvStage::Release: {
            voice.envLevel -= adsr.releaseCoeff * voice.envLevel;
            if (voice.envLevel < 1.0e-4f) {
                voice.envLevel = 0.0f;
                voice.envStage = EnvStage::Idle;
                voice.active   = false;
            }
            break;
        }
        case EnvStage::Idle:
        default: {
            voice.envLevel = 0.0f;
            voice.active   = false;
            break;
        }
    }

    voice.envLevel = flushDenormal(safeClamp(voice.envLevel, 0.0f, 1.0f, 0.0f));
    return voice.envLevel;
}

void BassEngine::buildBaseSpectrumAndRatios(const BassVoice& voice,
                                            BaseSpectrumType voiceBaseSpectrum,
                                            bool voicePureSubSine,
                                            float framePos,
                                            float effectiveMorph,
                                            float effectiveModalWarp,
                                            const Hx64Parameters& params,
                                            const RawSampleConfig& rawCfg,
                                            const SpectralSampleData* slotA,
                                            const SpectralSampleData* slotB,
                                            float* outRatios64,
                                            float* outAmpL64,
                                            float* outAmpR64,
                                            float& outExtraReeseDetune,
                                            float& outExtraSpectralFm) const noexcept {
    outExtraReeseDetune = 0.0f;
    outExtraSpectralFm  = 0.0f;

    // Pure Sub Sine override (BassSlotTone::spectrumOverride == 7):
    // clean phase-locked fundamental + subtle warm 2nd harmonic, immune to modal warp & chord stacking
    if (voicePureSubSine) {
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            outRatios64[k] = static_cast<float>(k + 1);
            outAmpL64[k]   = 0.0f;
            outAmpR64[k]   = 0.0f;
        }
        outAmpL64[0] = 1.0f;
        outAmpR64[0] = 1.0f;
        outAmpL64[1] = 0.08f;
        outAmpR64[1] = 0.08f;
        return;
    }

    const bool hasA = (slotA != nullptr && slotA->valid);
    const bool hasB = (slotB != nullptr && slotB->valid);
    const float gainA = safeClamp(rawCfg.gainA, 0.0f, 2.0f, 1.0f);
    const float gainB = safeClamp(rawCfg.gainB, 0.0f, 2.0f, 1.0f);

    alignas(32) std::array<float, kNumBassPartials> sampleRatios {};
    bool useExtractedSampleRatios = false;

    if (voiceBaseSpectrum == BaseSpectrumType::SampleA) {
        if (hasA || hasB) {
            const SpectralSampleData& src = hasA ? *slotA : *slotB;
            const float g = hasA ? gainA : gainB;
            sampleFrameAmps(src, framePos, outAmpL64, outAmpR64);
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                outAmpL64[k] = std::min(6.0f, outAmpL64[k] * g);
                outAmpR64[k] = std::min(6.0f, outAmpR64[k] * g);
            }
            if (src.isModalMode) {
                sampleFrameRatios(src, framePos, sampleRatios.data());
                useExtractedSampleRatios = true;
            }
        } else {
            fillAnalyticalSpectrum(BaseSpectrumType::Saw, framePos, outAmpL64, outAmpR64, outExtraReeseDetune);
        }
    } else if (voiceBaseSpectrum == BaseSpectrumType::MorphAB) {
        if (hasA && hasB) {
            alignas(32) std::array<float, kNumBassPartials> ampAL {}, ampAR {}, ampBL {}, ampBR {};
            sampleFrameAmps(*slotA, framePos, ampAL.data(), ampAR.data());
            sampleFrameAmps(*slotB, framePos, ampBL.data(), ampBR.data());
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                ampAL[k] = std::min(6.0f, ampAL[k] * gainA);
                ampAR[k] = std::min(6.0f, ampAR[k] * gainA);
                ampBL[k] = std::min(6.0f, ampBL[k] * gainB);
                ampBR[k] = std::min(6.0f, ampBR[k] * gainB);
            }

            if (rawCfg.combineMode == SampleCombineMode::Vocode) {
                // 64-partial additive cross-synthesis Vocode with vocFocus contrast & vocShift formant shifting
                const auto& modL = rawCfg.swapRoles ? ampBL : ampAL;
                const auto& modR = rawCfg.swapRoles ? ampBR : ampAR;
                const auto& carL = rawCfg.swapRoles ? ampAL : ampBL;
                const auto& carR = rawCfg.swapRoles ? ampAR : ampBR;
                const SpectralSampleData* carSlot = rawCfg.swapRoles ? slotA : slotB;

                const float focus = safeClamp(rawCfg.vocFocus, 0.0f, 1.0f, 0.65f);
                const float shift = safeClamp(rawCfg.vocShift, -12.0f, 12.0f, 0.0f);
                const float shiftRatio = (std::abs(shift) > 1.0e-4f) ? semitonesToRatio(-shift) : 1.0f;

                alignas(32) std::array<float, kNumBassPartials> envL {}, envR {};
                float sumL = 0.0f;
                float sumR = 0.0f;
                for (size_t k = 0; k < kNumBassPartials; ++k) {
                    const size_t lo = (k >= 2u) ? (k - 2u) : 0u;
                    const size_t hi = std::min(k + 2u, kNumBassPartials - 1u);
                    float accL = 0.0f;
                    float accR = 0.0f;
                    for (size_t j = lo; j <= hi; ++j) {
                        accL += modL[j];
                        accR += modR[j];
                    }
                    const float invCnt = 1.0f / static_cast<float>(hi - lo + 1u);
                    envL[k] = accL * invCnt;
                    envR[k] = accR * invCnt;
                    sumL += envL[k];
                    sumR += envR[k];
                }
                const float meanL = std::max(sumL * (1.0f / static_cast<float>(kNumBassPartials)), 1.0e-4f);
                const float meanR = std::max(sumR * (1.0f / static_cast<float>(kNumBassPartials)), 1.0e-4f);
                const float invMeanL = 1.0f / meanL;
                const float invMeanR = 1.0f / meanR;

                // Apply vocFocus non-linear contrast sharpening + subtle lateral inhibition
                alignas(32) std::array<float, kNumBassPartials> sharpL {}, sharpR {};
                for (size_t k = 0; k < kNumBassPartials; ++k) {
                    const float nL = std::max(0.0f, envL[k] * invMeanL);
                    const float nR = std::max(0.0f, envR[k] * invMeanR);
                    sharpL[k] = nL + focus * (nL * std::sqrt(nL) - nL);
                    sharpR[k] = nR + focus * (nR * std::sqrt(nR) - nR);
                }

                alignas(32) std::array<float, kNumBassPartials> formL {}, formR {};
                const float latCoeff = 0.14f * focus;
                for (size_t k = 0; k < kNumBassPartials; ++k) {
                    const float prevL = (k >= 3u) ? sharpL[k - 3u] : 0.0f;
                    const float nextL = (k + 3u < kNumBassPartials) ? sharpL[k + 3u] : 0.0f;
                    formL[k] = std::max(0.0f, sharpL[k] - latCoeff * (prevL + nextL));

                    const float prevR = (k >= 3u) ? sharpR[k - 3u] : 0.0f;
                    const float nextR = (k + 3u < kNumBassPartials) ? sharpR[k + 3u] : 0.0f;
                    formR[k] = std::max(0.0f, sharpR[k] - latCoeff * (prevR + nextR));
                }

                constexpr float kMaxPartialF = static_cast<float>(kNumBassPartials - 1u);
                for (size_t k = 0; k < kNumBassPartials; ++k) {
                    const float srcIdx = std::clamp(static_cast<float>(k + 1u) * shiftRatio - 1.0f, 0.0f, kMaxPartialF);
                    const size_t i0    = static_cast<size_t>(srcIdx);
                    const size_t i1    = std::min(i0 + 1u, kNumBassPartials - 1u);
                    const float frac   = srcIdx - static_cast<float>(i0);

                    const float normEnvL = std::clamp(formL[i0] + frac * (formL[i1] - formL[i0]), 0.0f, 5.0f);
                    const float normEnvR = std::clamp(formR[i0] + frac * (formR[i1] - formR[i0]), 0.0f, 5.0f);
                    const float vocL = std::min(6.0f, carL[k] * normEnvL);
                    const float vocR = std::min(6.0f, carR[k] * normEnvR);
                    outAmpL64[k] = linearInterpolate(carL[k], vocL, effectiveMorph);
                    outAmpR64[k] = linearInterpolate(carR[k], vocR, effectiveMorph);
                }
                if (carSlot->isModalMode) {
                    sampleFrameRatios(*carSlot, framePos, sampleRatios.data());
                    useExtractedSampleRatios = true;
                }
            } else if (rawCfg.combineMode == SampleCombineMode::CrossFm) {
                // 64-partial additive CrossFm: render Carrier partials & inject Modulator RMS into spectralFmDepth
                const auto& modL = rawCfg.swapRoles ? ampBL : ampAL;
                const auto& modR = rawCfg.swapRoles ? ampBR : ampAR;
                const auto& carL = rawCfg.swapRoles ? ampAL : ampBL;
                const auto& carR = rawCfg.swapRoles ? ampAR : ampBR;
                const SpectralSampleData* carSlot = rawCfg.swapRoles ? slotA : slotB;

                float sumSqMod = 0.0f;
                for (size_t k = 0; k < kNumBassPartials; ++k) {
                    outAmpL64[k] = carL[k];
                    outAmpR64[k] = carR[k];
                    sumSqMod += 0.5f * (modL[k] * modL[k] + modR[k] * modR[k]);
                }
                const float modRmsNorm = std::clamp(std::sqrt(sumSqMod) / 1.45f, 0.0f, 1.0f);
                outExtraSpectralFm = modRmsNorm * effectiveMorph * 0.65f;

                if (carSlot->isModalMode) {
                    sampleFrameRatios(*carSlot, framePos, sampleRatios.data());
                    useExtractedSampleRatios = true;
                }
            } else {
                for (size_t k = 0; k < kNumBassPartials; ++k) {
                    outAmpL64[k] = linearInterpolate(ampAL[k], ampBL[k], effectiveMorph);
                    outAmpR64[k] = linearInterpolate(ampAR[k], ampBR[k], effectiveMorph);
                }
                if (slotA->isModalMode || slotB->isModalMode) {
                    alignas(32) std::array<float, kNumBassPartials> rA {}, rB {};
                    sampleFrameRatios(*slotA, framePos, rA.data());
                    sampleFrameRatios(*slotB, framePos, rB.data());
                    for (size_t k = 0; k < kNumBassPartials; ++k) {
                        const float la = std::log(std::max(0.125f, rA[k]));
                        const float lb = std::log(std::max(0.125f, rB[k]));
                        sampleRatios[k] = std::exp(linearInterpolate(la, lb, effectiveMorph));
                    }
                    useExtractedSampleRatios = true;
                }
            }
        } else if (hasA) {
            alignas(32) std::array<float, kNumBassPartials> ampAL {}, ampAR {}, ampSynL {}, ampSynR {};
            sampleFrameAmps(*slotA, framePos, ampAL.data(), ampAR.data());
            fillAnalyticalSpectrum(BaseSpectrumType::FmBell, framePos, ampSynL.data(), ampSynR.data(), outExtraReeseDetune);
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                outAmpL64[k] = linearInterpolate(std::min(6.0f, ampAL[k] * gainA), ampSynL[k], effectiveMorph);
                outAmpR64[k] = linearInterpolate(std::min(6.0f, ampAR[k] * gainA), ampSynR[k], effectiveMorph);
            }
            if (slotA->isModalMode) {
                alignas(32) std::array<float, kNumBassPartials> rA {};
                sampleFrameRatios(*slotA, framePos, rA.data());
                for (size_t k = 0; k < kNumBassPartials; ++k) {
                    const float la = std::log(std::max(0.125f, rA[k]));
                    const float lh = std::log(static_cast<float>(k + 1));
                    sampleRatios[k] = std::exp(linearInterpolate(la, lh, effectiveMorph));
                }
                useExtractedSampleRatios = true;
            }
        } else if (hasB) {
            // Symmetric Slot B solo morph: Saw (morph=0) <-> Slot B (pure Slot B at morph=1)
            alignas(32) std::array<float, kNumBassPartials> ampSynL {}, ampSynR {}, ampBL {}, ampBR {};
            fillAnalyticalSpectrum(BaseSpectrumType::Saw, framePos, ampSynL.data(), ampSynR.data(), outExtraReeseDetune);
            sampleFrameAmps(*slotB, framePos, ampBL.data(), ampBR.data());
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                outAmpL64[k] = linearInterpolate(ampSynL[k], std::min(6.0f, ampBL[k] * gainB), effectiveMorph);
                outAmpR64[k] = linearInterpolate(ampSynR[k], std::min(6.0f, ampBR[k] * gainB), effectiveMorph);
            }
            if (slotB->isModalMode) {
                alignas(32) std::array<float, kNumBassPartials> rB {};
                sampleFrameRatios(*slotB, framePos, rB.data());
                for (size_t k = 0; k < kNumBassPartials; ++k) {
                    const float lh = std::log(static_cast<float>(k + 1));
                    const float lb = std::log(std::max(0.125f, rB[k]));
                    sampleRatios[k] = std::exp(linearInterpolate(lh, lb, effectiveMorph));
                }
                useExtractedSampleRatios = true;
            }
        } else {
            // Smooth analytical fallback morph: Saw <-> FM Bell so Morph A/B is always alive
            alignas(32) std::array<float, kNumBassPartials> ampAL {}, ampAR {}, ampBL {}, ampBR {};
            float dummyReese = 0.0f;
            fillAnalyticalSpectrum(BaseSpectrumType::Saw, framePos, ampAL.data(), ampAR.data(), dummyReese);
            fillAnalyticalSpectrum(BaseSpectrumType::FmBell, framePos, ampBL.data(), ampBR.data(), outExtraReeseDetune);
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                outAmpL64[k] = linearInterpolate(ampAL[k], ampBL[k], effectiveMorph);
                outAmpR64[k] = linearInterpolate(ampAR[k], ampBR[k], effectiveMorph);
            }
        }
    } else {
        fillAnalyticalSpectrum(voiceBaseSpectrum, framePos, outAmpL64, outAmpR64, outExtraReeseDetune);
    }

    // Compute geodesic modal-warped & stretched partial ratios
    const SpectralSampleData* modalSampleRef = nullptr;
    if (voiceBaseSpectrum == BaseSpectrumType::MorphAB && hasA && hasB) {
        modalSampleRef = (effectiveMorph < 0.5f) ? slotA : slotB;
    } else {
        modalSampleRef = hasA ? slotA : (hasB ? slotB : nullptr);
    }

    ModalManifolds::computeWarpedRatios(params.manifoldType,
                                        params.modalMaterial,
                                        effectiveModalWarp,
                                        params.harmonicStretch,
                                        params.subLockEnable,
                                        modalSampleRef,
                                        framePos,
                                        outRatios64);

    // If playing a modal-analyzed sample directly, geodesically blend its extracted modal ratios
    // with any active geometric manifold warp
    if (useExtractedSampleRatios) {
        const float stretch = safeClamp(params.harmonicStretch, 0.25f, 4.0f, 1.0f);
        const float oneMinusW = 1.0f - effectiveModalWarp;
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            if (k == 0 && params.subLockEnable) {
                outRatios64[0] = 1.0f;
                continue;
            }
            const float sr = std::max(0.125f, sampleRatios[k]);
            const float stretchedSample = (k == 0) ? sr : std::max(0.25f, 1.0f + (sr - 1.0f) * stretch);
            if (params.manifoldType == ManifoldType::SampleModal || effectiveModalWarp <= 1.0e-5f) {
                outRatios64[k] = stretchedSample;
            } else {
                const float geomR = std::max(0.125f, outRatios64[k]);
                outRatios64[k] = std::exp(oneMinusW * std::log(stretchedSample)
                                          + effectiveModalWarp * std::log(geomR));
            }
        }
    }

    // Apply physical material overtone damping weights when modalWarp > 0
    if (effectiveModalWarp > 1.0e-5f) {
        alignas(32) std::array<float, kNumBassPartials> matWeights {};
        ModalManifolds::computeMaterialWeights(params.modalMaterial, effectiveModalWarp, matWeights.data());
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            outAmpL64[k] *= matWeights[k];
            outAmpR64[k] *= matWeights[k];
        }
    }

    // In MonoLegato mode with a chord selected, interleave chord intervals directly inside the
    // 64-partial additive bank while keeping partial 0 strictly locked to the mono root sub!
    const bool allowMonoChord = (voice.bassSlot < 0)
        || (voice.bassSlot < static_cast<int>(kNumBassSlots) && mSlotUseChordStack[static_cast<size_t>(voice.bassSlot)]);
    if (allowMonoChord
        && params.bassVoiceMode == BassVoiceMode::MonoLegato
        && params.bassChordMode != BassChordMode::Single
        && voice.chordIntervalSemi == 0) {
        std::array<int, 5> intervals {};
        const int chordCount = getChordIntervals(params.bassChordMode, intervals);
        if (chordCount > 1) {
            alignas(32) std::array<float, kNumBassPartials> srcRatios {};
            alignas(32) std::array<float, kNumBassPartials> srcAmpL {};
            alignas(32) std::array<float, kNumBassPartials> srcAmpR {};
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                srcRatios[k] = outRatios64[k];
                srcAmpL[k]   = outAmpL64[k];
                srcAmpR[k]   = outAmpR64[k];
            }

            std::array<float, 5> intervalMults {};
            for (int c = 0; c < chordCount; ++c) {
                intervalMults[static_cast<size_t>(c)] = semitonesToRatio(static_cast<float>(intervals[static_cast<size_t>(c)]));
            }
            const float chordAmpNorm = 1.0f / std::sqrt(static_cast<float>(chordCount));

            // Keep partial 0 as clean mono root fundamental
            outRatios64[0] = srcRatios[0];
            outAmpL64[0]   = srcAmpL[0];
            outAmpR64[0]   = srcAmpR[0];

            for (size_t k = 1; k < kNumBassPartials; ++k) {
                const size_t toneIdx = k % static_cast<size_t>(chordCount);
                const size_t harmIdx = k / static_cast<size_t>(chordCount);
                outRatios64[k] = srcRatios[harmIdx] * intervalMults[toneIdx];
                outAmpL64[k]   = srcAmpL[harmIdx] * chordAmpNorm;
                outAmpR64[k]   = srcAmpR[harmIdx] * chordAmpNorm;
            }
        }
    }
}

float BassEngine::evaluateTransientStereo(BassVoice& voice,
                                          BaseSpectrumType voiceBaseSpectrum,
                                          const Hx64Parameters& params,
                                          float effectiveMorph,
                                          const SpectralSampleData* slotA,
                                          const SpectralSampleData* slotB,
                                          float& outL,
                                          float& outR) const noexcept {
    outL = 0.0f;
    outR = 0.0f;

    if (!voice.transientActive) {
        return 0.0f;
    }

    const float mix = safeClamp(params.transientMix, 0.0f, 1.0f, 0.35f);
    if (mix <= 1.0e-4f) {
        voice.transientActive = false;
        return 0.0f;
    }

    const bool hasTransA = (slotA != nullptr && slotA->valid && slotA->transientLength > 1);
    const bool hasTransB = (slotB != nullptr && slotB->valid && slotB->transientLength > 1);
    const bool useSampleA = (voiceBaseSpectrum == BaseSpectrumType::SampleA && (hasTransA || hasTransB));
    const bool useMorphAB = (voiceBaseSpectrum == BaseSpectrumType::MorphAB && (hasTransA || hasTransB));

    if (useSampleA) {
        const SpectralSampleData& src = hasTransA ? *slotA : *slotB;
        const double rateStep = (isFinite(src.sourceSampleRate) && src.sourceSampleRate >= 8000.0)
            ? (src.sourceSampleRate / mSampleRate)
            : 1.0;
        readSampleTransientAt(src, voice.transientReadPos, outL, outR);
        voice.transientReadPos += rateStep;
        if (voice.transientReadPos >= static_cast<double>(std::min(src.transientLength, static_cast<int>(kMaxTransientSamples)) - 1)) {
            voice.transientActive = false;
        }
        constexpr float kSampleTransGuard = 1.15f;
        const float boost = 1.50f * mix;
        outL = flushDenormal(kSampleTransGuard * std::tanh((outL * boost) / kSampleTransGuard));
        outR = flushDenormal(kSampleTransGuard * std::tanh((outR * boost) / kSampleTransGuard));
        return mix;
    }

    if (useMorphAB) {
        float lA = 0.0f, rA = 0.0f, lB = 0.0f, rB = 0.0f;
        bool activeA = false;
        bool activeB = false;

        double rateStep = 1.0;
        if (hasTransA) {
            rateStep = (isFinite(slotA->sourceSampleRate) && slotA->sourceSampleRate >= 8000.0)
                ? (slotA->sourceSampleRate / mSampleRate)
                : 1.0;
            const int lenA = std::min(slotA->transientLength, static_cast<int>(kMaxTransientSamples));
            if (voice.transientReadPos < static_cast<double>(lenA - 1)) {
                readSampleTransientAt(*slotA, voice.transientReadPos, lA, rA);
                activeA = true;
            }
        }
        if (hasTransB) {
            if (!hasTransA) {
                rateStep = (isFinite(slotB->sourceSampleRate) && slotB->sourceSampleRate >= 8000.0)
                    ? (slotB->sourceSampleRate / mSampleRate)
                    : 1.0;
            }
            const int lenB = std::min(slotB->transientLength, static_cast<int>(kMaxTransientSamples));
            if (voice.transientReadPos < static_cast<double>(lenB - 1)) {
                readSampleTransientAt(*slotB, voice.transientReadPos, lB, rB);
                activeB = true;
            }
        }

        voice.transientReadPos += rateStep;
        if (!activeA && !activeB) {
            voice.transientActive = false;
        }

        constexpr float kSampleTransGuard = 1.15f;
        const float boost = 1.50f * mix;
        const float morphedL = linearInterpolate(lA, lB, effectiveMorph) * boost;
        const float morphedR = linearInterpolate(rA, rB, effectiveMorph) * boost;
        outL = flushDenormal(kSampleTransGuard * std::tanh(morphedL / kSampleTransGuard));
        outR = flushDenormal(kSampleTransGuard * std::tanh(morphedR / kSampleTransGuard));
        return mix;
    }

    // Dual-layer tactile percussive attack exciter for pure analytical synth modes:
    // Layer 1: Pitch-swept body knock (480 Hz -> 95 Hz, ~11 ms decay)
    // Layer 2: Crisp 2-tone inharmonic wood/pick transient + deterministic micro-snap (~6 ms decay)
    // Decays smoothly to exact 0.0 within 24 ms (< 26 ms) so steady-state FFT analysis is untouched.
    if (voice.synthTransientSamp >= mTransMaxSamp
        || (voice.synthKnockEnv < 1.0e-4f && voice.synthSnapEnv < 1.0e-4f)) {
        voice.synthKnockEnv   = 0.0f;
        voice.synthSnapEnv    = 0.0f;
        voice.transientActive = false;
        return 0.0f;
    }

    const float knockEnv = voice.synthKnockEnv;
    const float snapEnv  = voice.synthSnapEnv;

    const float knockHz = 95.0f + 385.0f * (knockEnv * knockEnv);
    voice.synthKnockPhase += knockHz * mInvSampleRateF;
    if (voice.synthKnockPhase >= 1.0f) {
        voice.synthKnockPhase -= 1.0f;
    }
    const float knockSig = knockEnv * AlignedSinLut::sinNormUnit(voice.synthKnockPhase);

    const float snapFreqA = std::min(2380.0f, 0.42f * mSampleRateF);
    const float snapFreqB = std::min(4190.0f, 0.45f * mSampleRateF);
    voice.synthSnapPhaseA += snapFreqA * mInvSampleRateF;
    if (voice.synthSnapPhaseA >= 1.0f) {
        voice.synthSnapPhaseA -= 1.0f;
    }
    voice.synthSnapPhaseB += snapFreqB * mInvSampleRateF;
    if (voice.synthSnapPhaseB >= 1.0f) {
        voice.synthSnapPhaseB -= 1.0f;
    }

    uint32_t rng = voice.synthSnapRng;
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    voice.synthSnapRng = rng;
    const float microSnap = static_cast<float>(static_cast<int32_t>(rng)) * (1.0f / 2147483648.0f);
    const float pickTones = 0.62f * AlignedSinLut::sinNormUnit(voice.synthSnapPhaseA)
                          + 0.38f * AlignedSinLut::sinNormUnit(voice.synthSnapPhaseB);
    const float snapSig   = snapEnv * (0.76f * pickTones + 0.38f * snapEnv * microSnap);

    float tailWindow = 1.0f;
    if (voice.synthTransientSamp >= mTransFadeStartSamp) {
        const float t = static_cast<float>(voice.synthTransientSamp - mTransFadeStartSamp)
                      / static_cast<float>(std::max(1, mTransMaxSamp - mTransFadeStartSamp));
        tailWindow = 0.5f * (1.0f + std::cos(kPi * std::clamp(t, 0.0f, 1.0f)));
    }

    voice.synthKnockEnv = flushDenormal(knockEnv * mKnockDecayCoeff);
    voice.synthSnapEnv  = flushDenormal(snapEnv * mSnapDecayCoeff);
    ++voice.synthTransientSamp;

    const float rawExciter = (0.72f * knockSig + 0.48f * snapSig) * tailWindow;
    constexpr float kSynthTransGuard = 0.88f;
    const float guarded = kSynthTransGuard * std::tanh((rawExciter * (0.58f * mix)) / kSynthTransGuard);
    outL = flushDenormal(guarded);
    outR = outL;
    return mix;
}

void BassEngine::stepVocodeStreams(double& posA,
                                   double& posB,
                                   bool& doneA,
                                   bool& doneB,
                                   double voiceMidi,
                                   const RawSampleConfig& cfg,
                                   const RawSampleBuffer* rawA,
                                   const RawSampleBuffer* rawB,
                                   float& outModL,
                                   float& outModR,
                                   float& outCarL,
                                   float& outCarR) const noexcept {
    outModL = 0.0f; outModR = 0.0f;
    outCarL = 0.0f; outCarR = 0.0f;

    if (!isRawBufValid(rawA) || !isRawBufValid(rawB)) {
        return;
    }

    const float gA = safeClamp(cfg.gainA, 0.0f, 2.0f, 1.0f);
    const float gB = safeClamp(cfg.gainB, 0.0f, 2.0f, 1.0f);
    const double rateA = computeRawPlaybackRate(*rawA, mSampleRate, voiceMidi, cfg.keyTrack,  cfg.tuneA);
    const double rateB = computeRawPlaybackRate(*rawB, mSampleRate, voiceMidi, cfg.keyTrackB, cfg.tuneB);

    float aL = 0.0f, aR = 0.0f, bL = 0.0f, bR = 0.0f;
    stepSingleRawStream(*rawA, posA, doneA, rateA, cfg.loopEnabled, aL, aR);
    stepSingleRawStream(*rawB, posB, doneB, rateB, cfg.loopB,       bL, bR);
    aL *= gA; aR *= gA;
    bL *= gB; bR *= gB;

    if (cfg.swapRoles) {
        outModL = bL; outModR = bR;
        outCarL = aL; outCarR = aR;
    } else {
        outModL = aL; outModR = aR;
        outCarL = bL; outCarR = bR;
    }
}

void BassEngine::stepSingleSlotVocodeRaw(double& posA,
                                         double& posB,
                                         bool& doneA,
                                         bool& doneB,
                                         double voiceMidi,
                                         const RawSampleConfig& cfg,
                                         const RawSampleBuffer* rawA,
                                         const RawSampleBuffer* rawB,
                                         float& outL,
                                         float& outR) const noexcept {
    outL = 0.0f;
    outR = 0.0f;
    if (isRawBufValid(rawA)) {
        const float gA = safeClamp(cfg.gainA, 0.0f, 2.0f, 1.0f);
        const double rateA = computeRawPlaybackRate(*rawA, mSampleRate, voiceMidi, cfg.keyTrack, cfg.tuneA);
        stepSingleRawStream(*rawA, posA, doneA, rateA, cfg.loopEnabled, outL, outR);
        outL = flushDenormal(outL * gA);
        outR = flushDenormal(outR * gA);
    } else if (isRawBufValid(rawB)) {
        const float gB = safeClamp(cfg.gainB, 0.0f, 2.0f, 1.0f);
        const double rateB = computeRawPlaybackRate(*rawB, mSampleRate, voiceMidi, cfg.keyTrackB, cfg.tuneB);
        stepSingleRawStream(*rawB, posB, doneB, rateB, cfg.loopB, outL, outR);
        outL = flushDenormal(outL * gB);
        outR = flushDenormal(outR * gB);
    }
}

void BassEngine::stepCombinedRawSample(double& posA,
                                       double& posB,
                                       bool& doneA,
                                       bool& doneB,
                                       bool& spliceInB,
                                       double& spliceXfadePos,
                                       float& crossFmLpL,
                                       float& crossFmLpR,
                                       double voiceMidi,
                                       float morph01,
                                       const RawSampleConfig& cfg,
                                       const RawSampleBuffer* rawA,
                                       const RawSampleBuffer* rawB,
                                       float& outL,
                                       float& outR) const noexcept {
    outL = 0.0f;
    outR = 0.0f;

    const bool hasA = isRawBufValid(rawA);
    const bool hasB = isRawBufValid(rawB);
    if (!hasA && !hasB) {
        return;
    }

    const float gA = safeClamp(cfg.gainA, 0.0f, 2.0f, 1.0f);
    const float gB = safeClamp(cfg.gainB, 0.0f, 2.0f, 1.0f);

    // Single valid slot: play cleanly with its own gain, tune, loop, and keyTrack across all 6 modes
    if (hasA && !hasB) {
        const double rateA = computeRawPlaybackRate(*rawA, mSampleRate, voiceMidi, cfg.keyTrack, cfg.tuneA);
        stepSingleRawStream(*rawA, posA, doneA, rateA, cfg.loopEnabled, outL, outR);
        outL = flushDenormal(outL * gA);
        outR = flushDenormal(outR * gA);
        return;
    }
    if (!hasA && hasB) {
        const double rateB = computeRawPlaybackRate(*rawB, mSampleRate, voiceMidi, cfg.keyTrackB, cfg.tuneB);
        stepSingleRawStream(*rawB, posB, doneB, rateB, cfg.loopB, outL, outR);
        outL = flushDenormal(outL * gB);
        outR = flushDenormal(outR * gB);
        return;
    }

    // Both Slot A and Slot B valid: combine via SampleCombineMode driven by m = morph01
    const float m = safeClamp(morph01, 0.0f, 1.0f, 0.0f);
    const double rateA = computeRawPlaybackRate(*rawA, mSampleRate, voiceMidi, cfg.keyTrack,  cfg.tuneA);
    const double rateB = computeRawPlaybackRate(*rawB, mSampleRate, voiceMidi, cfg.keyTrackB, cfg.tuneB);

    switch (cfg.combineMode) {
        case SampleCombineMode::Crossfade: {
            float aL = 0.0f, aR = 0.0f, bL = 0.0f, bR = 0.0f;
            stepSingleRawStream(*rawA, posA, doneA, rateA, cfg.loopEnabled, aL, aR);
            stepSingleRawStream(*rawB, posB, doneB, rateB, cfg.loopB,       bL, bR);
            const float wA = std::cos(m * kHalfPi) * gA;
            const float wB = std::sin(m * kHalfPi) * gB;
            outL = flushDenormal(wA * aL + wB * bL);
            outR = flushDenormal(wA * aR + wB * bR);
            break;
        }

        case SampleCombineMode::Layer: {
            float aL = 0.0f, aR = 0.0f, bL = 0.0f, bR = 0.0f;
            stepSingleRawStream(*rawA, posA, doneA, rateA, cfg.loopEnabled, aL, aR);
            stepSingleRawStream(*rawB, posB, doneB, rateB, cfg.loopB,       bL, bR);
            // Energy-normalized simultaneous stack: both stay audible across [0..1] while tilting A <-> B
            const float rawWA = 0.85f * (1.0f - m) + 0.52f * m;
            const float rawWB = 0.52f * (1.0f - m) + 0.85f * m;
            const float invNorm = 1.0f / std::sqrt(rawWA * rawWA + rawWB * rawWB);
            const float wA = rawWA * invNorm * gA;
            const float wB = rawWB * invNorm * gB;
            outL = flushDenormal(wA * aL + wB * bL);
            outR = flushDenormal(wA * aR + wB * bR);
            break;
        }

        case SampleCombineMode::Splice: {
            // Respect swapRoles: First (Modulator role) -> ~12 ms cosine crossfade -> Second (Carrier role)
            const RawSampleBuffer* const firstBuf  = cfg.swapRoles ? rawB  : rawA;
            const RawSampleBuffer* const secondBuf = cfg.swapRoles ? rawA  : rawB;
            double& firstPos   = cfg.swapRoles ? posB  : posA;
            double& secondPos  = cfg.swapRoles ? posA  : posB;
            bool&   firstDone  = cfg.swapRoles ? doneB : doneA;
            bool&   secondDone = cfg.swapRoles ? doneA : doneB;
            const double firstRate  = cfg.swapRoles ? rateB : rateA;
            const double secondRate = cfg.swapRoles ? rateA : rateB;
            const float  firstGain  = cfg.swapRoles ? gB    : gA;
            const float  secondGain = cfg.swapRoles ? gA    : gB;
            const bool   spliceLoop = (cfg.loopEnabled || cfg.loopB);

            const double splitFrac = static_cast<double>(std::clamp(0.08f + 0.84f * m, 0.08f, 0.92f));
            const double splitFrame = splitFrac * static_cast<double>(firstBuf->numFrames);
            const double availHostB = static_cast<double>(secondBuf->numFrames) / std::max(0.0625, secondRate);
            const double availHostA = std::max(1.0, (static_cast<double>(firstBuf->numFrames) - splitFrame) / std::max(0.0625, firstRate));
            const double xfadeSamples = std::max(8.0, std::min({ 0.012 * mSampleRate, 0.5 * availHostB, availHostA }));

            if (!spliceInB) {
                if (firstPos >= splitFrame || firstDone) {
                    spliceInB = true;
                    spliceXfadePos = 0.0;
                    secondPos = 0.0;
                    secondDone = false;
                }
            }

            if (!spliceInB) {
                float fL = 0.0f, fR = 0.0f;
                stepSingleRawStream(*firstBuf, firstPos, firstDone, firstRate, false, fL, fR);
                outL = flushDenormal(fL * firstGain);
                outR = flushDenormal(fR * firstGain);
            } else {
                float sL = 0.0f, sR = 0.0f;
                stepSingleRawStream(*secondBuf, secondPos, secondDone, secondRate, false, sL, sR);
                sL *= secondGain;
                sR *= secondGain;

                if (spliceXfadePos < xfadeSamples) {
                    float fL = 0.0f, fR = 0.0f;
                    if (!firstDone && firstPos < static_cast<double>(firstBuf->numFrames)) {
                        stepSingleRawStream(*firstBuf, firstPos, firstDone, firstRate, false, fL, fR);
                        fL *= firstGain;
                        fR *= firstGain;
                    }
                    const float t = safeClamp(static_cast<float>(spliceXfadePos / xfadeSamples), 0.0f, 1.0f, 1.0f);
                    const float fadeB = 0.5f * (1.0f - std::cos(kPi * t));
                    const float fadeA = 1.0f - fadeB;
                    outL = flushDenormal(fadeA * fL + fadeB * sL);
                    outR = flushDenormal(fadeA * fR + fadeB * sR);
                    spliceXfadePos += 1.0;
                } else {
                    outL = flushDenormal(sL);
                    outR = flushDenormal(sR);
                }

                // When looping either slot, wrap cleanly back to first slot after second slot finishes
                if (secondDone && spliceLoop) {
                    spliceInB = false;
                    spliceXfadePos = 0.0;
                    firstPos = 0.0;
                    firstDone = false;
                    secondPos = 0.0;
                    secondDone = false;
                }
            }
            break;
        }

        case SampleCombineMode::RingMod: {
            float aL = 0.0f, aR = 0.0f, bL = 0.0f, bR = 0.0f;
            stepSingleRawStream(*rawA, posA, doneA, rateA, cfg.loopEnabled, aL, aR);
            stepSingleRawStream(*rawB, posB, doneB, rateB, cfg.loopB,       bL, bR);
            aL *= gA; aR *= gA;
            bL *= gB; bR *= gB;
            const float ringL = aL * bL * 2.0f;
            const float ringR = aR * bR * 2.0f;
            const float sumL  = 0.5f * (aL + bL);
            const float sumR  = 0.5f * (aR + bR);
            const float depth = 0.25f + 0.75f * m;
            outL = flushDenormal(linearInterpolate(sumL, ringL, depth));
            outR = flushDenormal(linearInterpolate(sumR, ringR, depth));
            break;
        }

        case SampleCombineMode::CrossFm: {
            // Audio-rate Phase/FM cross-modulation: ~4.2 kHz LPF on Modulator shifts Carrier Hermite phase
            const RawSampleBuffer* const modBuf = cfg.swapRoles ? rawB  : rawA;
            const RawSampleBuffer* const carBuf = cfg.swapRoles ? rawA  : rawB;
            double& modPos  = cfg.swapRoles ? posB  : posA;
            double& carPos  = cfg.swapRoles ? posA  : posB;
            bool&   modDone = cfg.swapRoles ? doneB : doneA;
            bool&   carDone = cfg.swapRoles ? doneA : doneB;
            const double modRate = cfg.swapRoles ? rateB : rateA;
            const double carRate = cfg.swapRoles ? rateA : rateB;
            const float  modGain = cfg.swapRoles ? gB    : gA;
            const float  carGain = cfg.swapRoles ? gA    : gB;
            const bool   modLoop = cfg.swapRoles ? cfg.loopB : cfg.loopEnabled;
            const bool   carLoop = cfg.swapRoles ? cfg.loopEnabled : cfg.loopB;

            float mL = 0.0f, mR = 0.0f;
            stepSingleRawStream(*modBuf, modPos, modDone, modRate, modLoop, mL, mR);
            crossFmLpL = flushDenormal(crossFmLpL + mCrossFmLpAlpha * (mL * modGain - crossFmLpL));
            crossFmLpR = flushDenormal(crossFmLpR + mCrossFmLpAlpha * (mR * modGain - crossFmLpR));

            const double fmDepthFrames = (0.0022 * carBuf->sampleRate)
                                       * (0.15 + 0.85 * static_cast<double>(m) * static_cast<double>(m));
            const double offL = static_cast<double>(crossFmLpL) * fmDepthFrames;
            const double offR = static_cast<double>(crossFmLpR) * fmDepthFrames;

            float cL = 0.0f, cR = 0.0f;
            stepSingleRawStreamPhaseMod(*carBuf, carPos, carDone, carRate, carLoop, offL, offR, cL, cR);

            constexpr float kFmCeil = 1.25f;
            outL = flushDenormal(kFmCeil * std::tanh((cL * carGain) / kFmCeil));
            outR = flushDenormal(kFmCeil * std::tanh((cR * carGain) / kFmCeil));
            break;
        }

        case SampleCombineMode::Vocode:
        default: {
            // Vocode dual-slot runs on the polyphonic StereoVocoder24 bus in processBlock;
            // fallback here outputs Carrier cleanly if invoked directly.
            const RawSampleBuffer* const carBuf = cfg.swapRoles ? rawA  : rawB;
            double& carPos  = cfg.swapRoles ? posA  : posB;
            bool&   carDone = cfg.swapRoles ? doneA : doneB;
            const double carRate = cfg.swapRoles ? rateA : rateB;
            const float  carGain = cfg.swapRoles ? gA    : gB;
            const bool   carLoop = cfg.swapRoles ? cfg.loopEnabled : cfg.loopB;
            stepSingleRawStream(*carBuf, carPos, carDone, carRate, carLoop, outL, outR);
            outL = flushDenormal(outL * carGain);
            outR = flushDenormal(outR * carGain);
            break;
        }
    }
}

void BassEngine::renderVoiceSubBlock(BassVoice& voice,
                                     float* accumL,
                                     float* accumR,
                                     float* dryAccumL,
                                     float* dryAccumR,
                                     float* vocModAccumL,
                                     float* vocModAccumR,
                                     float* vocCarAccumL,
                                     float* vocCarAccumR,
                                     int subLen,
                                     const Hx64Parameters& params,
                                     const AdsrCoeffs& adsr,
                                     const BassModInputs& mod,
                                     const SpectralSampleData* slotA,
                                     const SpectralSampleData* slotB,
                                     const RawSampleConfig& rawCfg,
                                     float effectiveRawBlend,
                                     const RawSampleBuffer* rawA,
                                     const RawSampleBuffer* rawB,
                                     const std::array<BassSlotTone, kNumBassSlots>* slotTones,
                                     bool singleSlotSynthVocode) noexcept {
    // 1. Advance pitch glide smoother in semitone space
    const float glideMs = safeClamp(params.bassGlideMs, 0.0f, 500.0f, 25.0f);
    if (glideMs <= 0.1f) {
        voice.currentMidiPitch = voice.targetMidiPitch;
    } else {
        const float glideSec = glideMs * 0.001f;
        const float glideAlpha = 1.0f - std::exp(-static_cast<float>(subLen) * mInvSampleRateF / (glideSec * 0.35f));
        voice.currentMidiPitch += glideAlpha * (voice.targetMidiPitch - voice.currentMidiPitch);
        if (std::abs(voice.targetMidiPitch - voice.currentMidiPitch) < 1.0e-4f) {
            voice.currentMidiPitch = voice.targetMidiPitch;
        }
    }

    const float effectiveMorph = safeClamp(params.morphAb + mod.morphAbOffset, 0.0f, 1.0f, 0.0f);
    const float pitchBendNow   = mPitchBendSmoother.getCurrent();

    // Per-voice BassSlotTone overrides for sequencer bass slots B1..B4 (live keyboard keeps neutral defaults)
    const bool hasSlotTone = (voice.bassSlot >= 0
                              && voice.bassSlot < static_cast<int>(kNumBassSlots)
                              && slotTones != nullptr);

    BaseSpectrumType voiceBaseSpectrum = params.baseSpectrum;
    bool  voicePureSubSine = false;
    float voiceRawBlend    = safeClamp(effectiveRawBlend, 0.0f, 1.0f, 0.0f);
    float slotTranspose    = 0.0f;
    float slotCutoffOct    = 0.0f;
    float slotResOffset    = 0.0f;
    float slotSubBlend     = 1.0f;
    float slotFmOffset     = 0.0f;
    float slotModalOffset  = 0.0f;
    float slotGainL        = 1.0f;
    float slotGainR        = 1.0f;
    AdsrCoeffs voiceAdsr   = adsr;

    if (hasSlotTone) {
        const BassSlotTone& tone = (*slotTones)[static_cast<size_t>(voice.bassSlot)];
        const int specOv = std::clamp(tone.spectrumOverride, -1, 8);
        if (specOv >= 0 && specOv <= 6) {
            voiceBaseSpectrum = static_cast<BaseSpectrumType>(specOv);
            voiceRawBlend     = 0.0f;
        } else if (specOv == 7) {
            voicePureSubSine = true;
            voiceRawBlend    = 0.0f;
        } else if (specOv == 8) {
            const bool anyRaw = isRawBufValid(rawA) || isRawBufValid(rawB);
            voiceRawBlend     = anyRaw ? 1.0f : 0.0f;
        }

        slotTranspose   = static_cast<float>(std::clamp(tone.transposeSemi, -24, 24));
        slotCutoffOct   = safeClamp(tone.cutoffOffsetOct, -4.0f, 4.0f, 0.0f);
        slotResOffset   = safeClamp(tone.resOffset, -0.5f, 0.5f, 0.0f);
        slotSubBlend    = safeClamp(tone.subBlend, 0.0f, 1.0f, 1.0f);
        slotFmOffset    = safeClamp(tone.fmOffset, 0.0f, 1.0f, 0.0f);
        slotModalOffset = safeClamp(tone.modalOffset, 0.0f, 1.0f, 0.0f);

        const float slotDecayScale = safeClamp(tone.decayScale, 0.15f, 3.0f, 1.0f);
        if (std::abs(slotDecayScale - 1.0f) > 1.0e-4f) {
            const float invScale   = 1.0f / slotDecayScale;
            voiceAdsr.decayCoeff   = std::clamp(adsr.decayCoeff   * invScale, 1.0e-6f, 0.99f);
            voiceAdsr.releaseCoeff = std::clamp(adsr.releaseCoeff * invScale, 1.0e-6f, 0.99f);
        }

        const float slotLevel = safeClamp(tone.level, 0.0f, 1.5f, 1.0f);
        const float slotPan   = safeClamp(tone.pan, -1.0f, 1.0f, 0.0f);
        // Constant-power stereo pan centered at 0.0 (unity L=R=slotLevel when pan=0)
        const float panAngle  = (slotPan + 1.0f) * (0.25f * kPi);
        slotGainL = slotLevel * (std::cos(panAngle) * kSqrt2);
        slotGainR = slotLevel * (std::sin(panAngle) * kSqrt2);
    }

    const float baseVoiceGain  = voice.velocity * voice.chordVoiceScale;
    const float rawBlend       = safeClamp(voiceRawBlend, 0.0f, 1.0f, 0.0f);
    const float fxSend         = safeClamp(rawCfg.fxSend, 0.0f, 1.0f, 1.0f);
    const float subOctShiftSemi = (params.subOctave == SubOctaveMode::SubMinusOne) ? -12.0f : 0.0f;
    // Equal-power cosine/sine RAW<->SYN crossfade eliminates the -3 dB mid-blend dip in HYBRID
    // while keeping rawBlend=0 and rawBlend=1 exact (preserving pure-raw additive fast-skip!).
    const float addScale       = (rawBlend >= 0.99999f) ? 0.0f : std::cos(rawBlend * kHalfPi);
    const float rawScale       = (rawBlend <= 1.0e-6f)  ? 0.0f : std::sin(rawBlend * kHalfPi);
    const float rawFxScale     = rawScale * fxSend;
    const float rawDryScale    = rawScale * (1.0f - fxSend);
    const bool  renderRaw      = (rawScale > 1.0e-6f);
    const bool  useVocodeBus   = (renderRaw && vocModAccumL != nullptr && vocCarAccumL != nullptr);
    const bool  use1SlotVocode = (useVocodeBus && singleSlotSynthVocode);
    const bool  renderAdditive = (addScale > 1.0e-5f) || use1SlotVocode;
    const double rawVoiceMidi  = std::clamp(static_cast<double>(voice.currentMidiPitch + pitchBendNow + slotTranspose + subOctShiftSemi), 0.0, 127.0);
    voice.lastRawBlend         = rawBlend;
    voice.lastFxSend           = fxSend;
    voice.lastMorphAb          = effectiveMorph;
    voice.lastShiftedMidi      = static_cast<float>(rawVoiceMidi);
    constexpr float kRawHeadroomGain = 1.05f;

    // During 1-slot Synth Vocoding, ensure the live additive carrier is harmonically rich & pitched
    // (substitute Saw if baseSpectrum was pointing to SampleA / MorphAB).
    BaseSpectrumType activeAddSpectrum = voiceBaseSpectrum;
    if (use1SlotVocode && !voicePureSubSine
        && (activeAddSpectrum == BaseSpectrumType::SampleA || activeAddSpectrum == BaseSpectrumType::MorphAB)) {
        activeAddSpectrum = BaseSpectrumType::Saw;
    }

    // Live SCRUB FRAME (frame_position + modulation) connected directly to RAW sample start & live scrub
    if (renderRaw) {
        const float effectiveRawFramePos = safeClamp(params.framePosition + mod.framePosOffset, 0.0f, 0.96f, 0.0f);
        if (!voice.rawPosInitialized) {
            if (isRawBufValid(rawA)) {
                voice.rawPosA = static_cast<double>(effectiveRawFramePos) * static_cast<double>(rawA->numFrames);
            }
            if (isRawBufValid(rawB)) {
                voice.rawPosB = static_cast<double>(effectiveRawFramePos) * static_cast<double>(rawB->numFrames);
            }
            voice.lastRawFrameAnchor = effectiveRawFramePos;
            voice.rawPosInitialized  = true;
        } else if (std::abs(effectiveRawFramePos - voice.lastRawFrameAnchor) > 0.004f) {
            const double deltaFrac = static_cast<double>(effectiveRawFramePos - voice.lastRawFrameAnchor);
            auto shiftRawPos = [deltaFrac, effectiveRawFramePos](const RawSampleBuffer* buf, bool loop, double& pos, bool& done) noexcept {
                if (!isRawBufValid(buf) || buf->numFrames <= 1) {
                    return;
                }
                const double len = static_cast<double>(buf->numFrames);
                if (!loop && done) {
                    pos  = std::clamp(static_cast<double>(effectiveRawFramePos) * len, 0.0, len - 1.0);
                    done = false;
                    return;
                }
                double nextPos = pos + deltaFrac * len;
                if (loop) {
                    nextPos = std::fmod(nextPos, len);
                    if (nextPos < 0.0) {
                        nextPos += len;
                    }
                    pos  = nextPos;
                    done = false;
                } else {
                    const double maxValid = len - 1.0;
                    pos  = std::clamp(nextPos, 0.0, maxValid);
                    done = (pos >= maxValid);
                }
            };
            shiftRawPos(rawA, rawCfg.loopEnabled, voice.rawPosA, voice.rawDoneA);
            shiftRawPos(rawB, rawCfg.loopB,       voice.rawPosB, voice.rawDoneB);
            voice.lastRawFrameAnchor = effectiveRawFramePos;
        }
    }

    float ampCurveGain = 1.0f;
    alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> voiceL {};
    alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> voiceR {};

    // Skip the entire 64-partial additive / modal / spectral-filter pipeline when pure 2-slot raw/vocode mode is active!
    if (renderAdditive) {
        // 2. Compute modulated Ultra-style frame scan position
        const float frameSpeed = safeClamp(params.frameSpeed, 0.0f, 4.0f, 1.0f);
        const float baseFrame  = safeClamp(params.framePosition + mod.framePosOffset, 0.0f, 1.0f, 0.0f);
        const bool isSampleSpectrum = (!voicePureSubSine
                                       && (activeAddSpectrum == BaseSpectrumType::SampleA
                                           || activeAddSpectrum == BaseSpectrumType::MorphAB));

        float framePos = baseFrame;
        if (isSampleSpectrum && frameSpeed > 0.01f) {
            const float span = std::max(0.05f, 1.0f - baseFrame);
            const float period = 2.0f * span;
            const float scanDelta = std::max(0.0f, static_cast<float>(voice.noteElapsedSec) * frameSpeed * 0.5f);
            const float cyclePos = std::fmod(scanDelta, period);
            const float folded = (cyclePos <= span) ? cyclePos : (period - cyclePos);
            framePos = safeClamp(baseFrame + folded, 0.0f, 1.0f, baseFrame);
        }

        const float effectiveModalWarp = safeClamp(params.modalWarp + mod.modalWarpOffset + slotModalOffset, 0.0f, 1.0f, 0.0f);

        // 3. Evaluate extracted Pitch Curve & Amp Curve along note age (SampleA / MorphAB)
        float pitchCurveSemi = 0.0f;

        const bool hasA = (slotA != nullptr && slotA->valid);
        const bool hasB = (slotB != nullptr && slotB->valid);
        const float pitchAmt = safeClamp(params.pitchCurveAmt, 0.0f, 1.0f, 0.50f);
        const float ampAmt   = safeClamp(params.ampCurveAmt,   0.0f, 1.0f, 0.50f);

        if (!voicePureSubSine && activeAddSpectrum == BaseSpectrumType::SampleA && (hasA || hasB)) {
            const SpectralSampleData& src = hasA ? *slotA : *slotB;
            pitchCurveSemi = evaluateCurve64(src.pitchCurveSemi, framePos, 0.0f) * pitchAmt;
            const float rawAmp = safeClamp(evaluateCurve64(src.ampCurve, framePos, 1.0f), 0.0f, 2.0f, 1.0f);
            ampCurveGain = linearInterpolate(1.0f, rawAmp, ampAmt);
        } else if (!voicePureSubSine && activeAddSpectrum == BaseSpectrumType::MorphAB && (hasA || hasB)) {
            const float pA = hasA ? evaluateCurve64(slotA->pitchCurveSemi, framePos, 0.0f) : 0.0f;
            const float pB = hasB ? evaluateCurve64(slotB->pitchCurveSemi, framePos, 0.0f) : 0.0f;
            const float aA = hasA ? safeClamp(evaluateCurve64(slotA->ampCurve, framePos, 1.0f), 0.0f, 2.0f, 1.0f) : 1.0f;
            const float aB = hasB ? safeClamp(evaluateCurve64(slotB->ampCurve, framePos, 1.0f), 0.0f, 2.0f, 1.0f) : 1.0f;
            pitchCurveSemi = linearInterpolate(pA, pB, effectiveMorph) * pitchAmt;
            ampCurveGain   = linearInterpolate(1.0f, linearInterpolate(aA, aB, effectiveMorph), ampAmt);
        }

        const float effMidi = safeClamp(voice.currentMidiPitch + pitchBendNow + pitchCurveSemi + slotTranspose + subOctShiftSemi, 0.0f, 127.0f, 24.0f);
        const float f0Hz = midiNoteToHz(effMidi);

        // 4. Build 64-partial spectrum & geodesic modal ratios
        alignas(32) std::array<float, kNumBassPartials> ratios {};
        alignas(32) std::array<float, kNumBassPartials> ampL {};
        alignas(32) std::array<float, kNumBassPartials> ampR {};
        alignas(32) std::array<float, kNumBassPartials> freqHz {};
        float extraReeseDetune = 0.0f;
        float extraSpectralFm  = 0.0f;

        buildBaseSpectrumAndRatios(voice,
                                   activeAddSpectrum,
                                   voicePureSubSine,
                                   framePos,
                                   effectiveMorph,
                                   effectiveModalWarp,
                                   params,
                                   rawCfg,
                                   slotA,
                                   slotB,
                                   ratios.data(),
                                   ampL.data(),
                                   ampR.data(),
                                   extraReeseDetune,
                                   extraSpectralFm);

        for (size_t k = 0; k < kNumBassPartials; ++k) {
            freqHz[k] = f0Hz * ratios[k];
        }

        // 5. Apply Spectral Filters (LP24, LP96Brick, BandPass, VowelFormant, Comb, Phaser) + Tilt + Blur + Mask
        const float modOct = safeClamp(mod.specCutoffOffsetOct + slotCutoffOct, -8.0f, 8.0f, 0.0f);
        const float modCutoffHz = safeClamp(params.specCutoff * std::pow(2.0f, modOct), 20.0f, 20000.0f, 1600.0f);

        SpectralFilterParams specParams {};
        specParams.mode         = params.specFilterMode;
        specParams.cutoffHz     = modCutoffHz;
        specParams.resonance    = safeClamp(params.specResonance + mod.specResOffset + slotResOffset, 0.0f, 1.0f, 0.30f);
        specParams.formantVowel = safeClamp(params.formantVowel + mod.formantVowelOffset, 0.0f, 1.0f, 0.0f);
        specParams.formantShift = safeClamp(params.formantShift + mod.formantShiftSemi, -12.0f, 12.0f, 0.0f);
        specParams.oddEvenTilt  = voicePureSubSine ? 0.0f : safeClamp(params.oddEvenTilt, -1.0f, 1.0f, 0.0f);
        specParams.spectralBlur = voicePureSubSine ? 0.0f : safeClamp(params.spectralBlur + mod.spectralBlurOffset, 0.0f, 1.0f, 0.0f);
        specParams.preserveSub  = voicePureSubSine ? true : params.subLockEnable;

        SpectralFilters::applyInPlace(ampL.data(),
                                      ampR.data(),
                                      freqHz.data(),
                                      specParams,
                                      voicePureSubSine ? nullptr : params.partialMask.data());

        // 6. Update & render 64-partial stereo additive oscillator bank for this sub-block
        // Note: OCT -1 already shifted effMidi by -12 st, so pass SameOctave so k=0 gets full mono-locked sub anchor!
        PartialBankConfig bankCfg {};
        bankCfg.fundamentalHz    = f0Hz;
        bankCfg.subLockEnable    = voicePureSubSine ? true : params.subLockEnable;
        bankCfg.subLevel         = safeClamp(params.subLevel * slotSubBlend, 0.0f, 1.0f, 0.0f);
        bankCfg.subOctave        = SubOctaveMode::SameOctave;
        bankCfg.enableSubOsc     = !voicePureSubSine && (voice.chordIntervalSemi == 0);
        bankCfg.stereoSpreadMode = voicePureSubSine ? StereoSpreadMode::Mono : params.stereoSpreadMode;
        bankCfg.stereoWidth      = voicePureSubSine ? 0.0f : safeClamp(params.stereoWidth, 0.0f, 1.0f, 0.65f);
        bankCfg.partialDetune    = voicePureSubSine ? 0.0f : safeClamp(params.partialDetune + mod.partialDetuneOffset, 0.0f, 1.0f, 0.15f);
        bankCfg.spectralFmDepth  = voicePureSubSine ? 0.0f : safeClamp(params.spectralFmDepth + mod.spectralFmOffset + extraSpectralFm + slotFmOffset, 0.0f, 1.0f, 0.0f);
        bankCfg.spectralFmRatio  = params.spectralFmRatio;
        bankCfg.panOffset        = safeClamp(mod.panOffset, -1.0f, 1.0f, 0.0f);
        bankCfg.extraReeseDetune = voicePureSubSine ? 0.0f : extraReeseDetune;

        voice.bank.updateSubBlock(ratios.data(), ampL.data(), ampR.data(), bankCfg, subLen);
        voice.bank.renderSubBlock(voiceL.data(), voiceR.data(), subLen);
    }

    // Gentle 12 ms additive body crossfade for SampleA/MorphAB when extracted transient is mixed in
    const bool hasSampleTransient = renderAdditive
        && !voicePureSubSine
        && (activeAddSpectrum == BaseSpectrumType::SampleA || activeAddSpectrum == BaseSpectrumType::MorphAB)
        && ((slotA != nullptr && slotA->valid && slotA->transientLength > 1)
            || (slotB != nullptr && slotB->valid && slotB->transientLength > 1));
    const float trMixNow = safeClamp(params.transientMix, 0.0f, 1.0f, 0.35f);
    const float sampleBodyXfade = (hasSampleTransient && trMixNow > 1.0e-4f && voice.noteElapsedSec < 0.085)
        ? (1.0f - 0.45f * trMixNow * std::exp(-static_cast<float>(voice.noteElapsedSec) / 0.012f))
        : 1.0f;

    for (int s = 0; s < subLen; ++s) {
        const float env = advanceAdsrSample(voice, voiceAdsr);

        // 5 ms Hann de-click fade-in when this voice stole a sounding note
        float hannIn = 1.0f;
        if (voice.stealFadeInPos < voice.stealFadeInLen) {
            const float t = static_cast<float>(voice.stealFadeInPos) / static_cast<float>(voice.stealFadeInLen);
            hannIn = 0.5f * (1.0f - std::cos(kPi * t));
            ++voice.stealFadeInPos;
        }

        float synFullL = 0.0f;
        float synFullR = 0.0f;
        float addOutL  = 0.0f;
        float addOutR  = 0.0f;
        if (renderAdditive) {
            float trL = 0.0f;
            float trR = 0.0f;
            if (voice.transientActive && !voicePureSubSine) {
                (void)evaluateTransientStereo(voice, activeAddSpectrum, params, effectiveMorph, slotA, slotB, trL, trR);
            }
            const float oscGain = baseVoiceGain * env * ampCurveGain * sampleBodyXfade * hannIn;
            const float trGain  = baseVoiceGain * (voice.gate ? 1.0f : env) * hannIn;
            synFullL = (voiceL[static_cast<size_t>(s)] * oscGain + trL * trGain) * slotGainL;
            synFullR = (voiceR[static_cast<size_t>(s)] * oscGain + trR * trGain) * slotGainR;
            addOutL  = synFullL * addScale;
            addOutR  = synFullR * addScale;
        }

        if (use1SlotVocode) {
            float rawL = 0.0f, rawR = 0.0f;
            stepSingleSlotVocodeRaw(voice.rawPosA,
                                    voice.rawPosB,
                                    voice.rawDoneA,
                                    voice.rawDoneB,
                                    rawVoiceMidi,
                                    rawCfg,
                                    rawA,
                                    rawB,
                                    rawL,
                                    rawR);
            const float rawGain = baseVoiceGain * env * hannIn * kRawHeadroomGain;
            const float smpL = rawL * rawGain * slotGainL;
            const float smpR = rawR * rawGain * slotGainR;
            if (rawCfg.swapRoles) {
                // Swapped: Live 64-Partial Synth modulates loaded Sample!
                vocModAccumL[s] += synFullL;
                vocModAccumR[s] += synFullR;
                vocCarAccumL[s] += smpL;
                vocCarAccumR[s] += smpR;
            } else {
                // Default: Loaded Sample modulates Live 64-Partial Synth!
                vocModAccumL[s] += smpL;
                vocModAccumR[s] += smpR;
                vocCarAccumL[s] += synFullL;
                vocCarAccumR[s] += synFullR;
            }
        } else if (useVocodeBus) {
            float mL = 0.0f, mR = 0.0f, cL = 0.0f, cR = 0.0f;
            stepVocodeStreams(voice.rawPosA,
                              voice.rawPosB,
                              voice.rawDoneA,
                              voice.rawDoneB,
                              rawVoiceMidi,
                              rawCfg,
                              rawA,
                              rawB,
                              mL, mR, cL, cR);
            const float rawGain = baseVoiceGain * env * hannIn * kRawHeadroomGain;
            vocModAccumL[s] += mL * rawGain * slotGainL;
            vocModAccumR[s] += mR * rawGain * slotGainR;
            vocCarAccumL[s] += cL * rawGain * slotGainL;
            vocCarAccumR[s] += cR * rawGain * slotGainR;
        } else if (renderRaw) {
            float rawL = 0.0f;
            float rawR = 0.0f;
            stepCombinedRawSample(voice.rawPosA,
                                  voice.rawPosB,
                                  voice.rawDoneA,
                                  voice.rawDoneB,
                                  voice.spliceInB,
                                  voice.spliceXfadePos,
                                  voice.crossFmLpL,
                                  voice.crossFmLpR,
                                  rawVoiceMidi,
                                  effectiveMorph,
                                  rawCfg,
                                  rawA,
                                  rawB,
                                  rawL,
                                  rawR);
            const float rawGain = baseVoiceGain * env * hannIn * kRawHeadroomGain;
            addOutL += rawL * rawGain * rawFxScale * slotGainL;
            addOutR += rawR * rawGain * rawFxScale * slotGainR;

            if (dryAccumL != nullptr && dryAccumR != nullptr && rawDryScale > 1.0e-6f) {
                dryAccumL[s] += rawL * rawGain * rawDryScale * slotGainL;
                dryAccumR[s] += rawR * rawGain * rawDryScale * slotGainR;
            }
        }

        accumL[s] += addOutL;
        accumR[s] += addOutR;
    }

    voice.noteElapsedSec += static_cast<double>(subLen) / mSampleRate;
}

void BassEngine::renderStealSlotSubBlock(StealFadeSlot& slot,
                                         float* accumL,
                                         float* accumR,
                                         float* dryAccumL,
                                         float* dryAccumR,
                                         float* vocModAccumL,
                                         float* vocModAccumR,
                                         float* vocCarAccumL,
                                         float* vocCarAccumR,
                                         int subLen,
                                         const RawSampleConfig& rawCfg,
                                         const RawSampleBuffer* rawA,
                                         const RawSampleBuffer* rawB,
                                         bool singleSlotSynthVocode) noexcept {
    if (!slot.active || slot.fadeLen <= 0) {
        slot.active = false;
        return;
    }

    const bool hasAnyRaw = isRawBufValid(rawA) || isRawBufValid(rawB);
    const float effBlend = hasAnyRaw ? safeClamp(slot.rawBlend, 0.0f, 1.0f, 0.0f) : 0.0f;
    const float addScale = (effBlend >= 0.99999f) ? 0.0f : std::cos(effBlend * kHalfPi);
    const float rawScale = (effBlend <= 1.0e-6f)  ? 0.0f : std::sin(effBlend * kHalfPi);
    const float rawFxScale  = rawScale * safeClamp(slot.fxSend, 0.0f, 1.0f, 1.0f);
    const float rawDryScale = rawScale * (1.0f - safeClamp(slot.fxSend, 0.0f, 1.0f, 1.0f));
    const bool useVocodeBus   = (rawScale > 1.0e-6f && vocModAccumL != nullptr && vocCarAccumL != nullptr);
    const bool use1SlotVocode = (useVocodeBus && singleSlotSynthVocode);
    const bool renderAdditive = (addScale > 1.0e-5f) || use1SlotVocode;
    constexpr float kRawHeadroomGain = 1.05f;

    alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> tmpL {};
    alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> tmpR {};
    if (renderAdditive) {
        slot.bank.renderSubBlock(tmpL.data(), tmpR.data(), subLen);
    }

    for (int s = 0; s < subLen; ++s) {
        if (slot.fadePos >= slot.fadeLen) {
            slot.active = false;
            break;
        }
        const float t = static_cast<float>(slot.fadePos) / static_cast<float>(slot.fadeLen);
        const float hannOut = 0.5f * (1.0f + std::cos(kPi * t));
        const float g = slot.startGain * hannOut;

        const float synFullL = renderAdditive ? (tmpL[static_cast<size_t>(s)] * g) : 0.0f;
        const float synFullR = renderAdditive ? (tmpR[static_cast<size_t>(s)] * g) : 0.0f;
        float outSampleL = synFullL * addScale;
        float outSampleR = synFullR * addScale;

        if (use1SlotVocode) {
            float rawL = 0.0f, rawR = 0.0f;
            stepSingleSlotVocodeRaw(slot.rawPosA,
                                    slot.rawPosB,
                                    slot.rawDoneA,
                                    slot.rawDoneB,
                                    static_cast<double>(slot.midiPitch),
                                    rawCfg,
                                    rawA,
                                    rawB,
                                    rawL,
                                    rawR);
            const float rawG = g * kRawHeadroomGain;
            const float smpL = rawL * rawG;
            const float smpR = rawR * rawG;
            if (rawCfg.swapRoles) {
                vocModAccumL[s] += synFullL;
                vocModAccumR[s] += synFullR;
                vocCarAccumL[s] += smpL;
                vocCarAccumR[s] += smpR;
            } else {
                vocModAccumL[s] += smpL;
                vocModAccumR[s] += smpR;
                vocCarAccumL[s] += synFullL;
                vocCarAccumR[s] += synFullR;
            }
        } else if (useVocodeBus) {
            float mL = 0.0f, mR = 0.0f, cL = 0.0f, cR = 0.0f;
            stepVocodeStreams(slot.rawPosA,
                              slot.rawPosB,
                              slot.rawDoneA,
                              slot.rawDoneB,
                              static_cast<double>(slot.midiPitch),
                              rawCfg,
                              rawA,
                              rawB,
                              mL, mR, cL, cR);
            const float rawG = g * kRawHeadroomGain;
            vocModAccumL[s] += mL * rawG;
            vocModAccumR[s] += mR * rawG;
            vocCarAccumL[s] += cL * rawG;
            vocCarAccumR[s] += cR * rawG;
        } else if (effBlend > 1.0e-6f) {
            float rawL = 0.0f;
            float rawR = 0.0f;
            stepCombinedRawSample(slot.rawPosA,
                                  slot.rawPosB,
                                  slot.rawDoneA,
                                  slot.rawDoneB,
                                  slot.spliceInB,
                                  slot.spliceXfadePos,
                                  slot.crossFmLpL,
                                  slot.crossFmLpR,
                                  static_cast<double>(slot.midiPitch),
                                  slot.morphAb,
                                  rawCfg,
                                  rawA,
                                  rawB,
                                  rawL,
                                  rawR);
            const float rawG = g * kRawHeadroomGain;
            outSampleL += rawL * rawG * rawFxScale;
            outSampleR += rawR * rawG * rawFxScale;
            if (dryAccumL != nullptr && dryAccumR != nullptr && rawDryScale > 1.0e-6f) {
                dryAccumL[s] += rawL * rawG * rawDryScale;
                dryAccumR[s] += rawR * rawG * rawDryScale;
            }
        }

        accumL[s] += outSampleL;
        accumR[s] += outSampleR;
        ++slot.fadePos;
    }

    if (slot.fadePos >= slot.fadeLen) {
        slot.active = false;
    }
}

void BassEngine::processBlock(float* outL,
                              float* outR,
                              int numSamples,
                              const Hx64Parameters& params,
                              const BassModInputs& mod,
                              const SpectralSampleData* slotA,
                              const SpectralSampleData* slotB,
                              float* dryRawOutL,
                              float* dryRawOutR,
                              const RawSampleConfig* rawCfg,
                              const RawSampleBuffer* rawA,
                              const RawSampleBuffer* rawB,
                              const std::array<BassSlotTone, kNumBassSlots>* slotTones,
                              int busFilter,
                              const std::array<bool, kNumBassSlots>* capturedMask) noexcept {
    if (outL == nullptr || outR == nullptr || numSamples <= 0) {
        return;
    }

    ScopedNoDenormals noDenormals;

    const bool hasDryOut = (dryRawOutL != nullptr && dryRawOutR != nullptr);
    const bool isSecondarySlotBus = (busFilter >= 0 && busFilter < static_cast<int>(kNumBassSlots));

    auto matchesBus = [busFilter, capturedMask](int voiceSlot) noexcept -> bool {
        if (busFilter == -2) {
            return true;
        }
        if (busFilter == -1) {
            if (voiceSlot < 0) {
                return true;
            }
            if (voiceSlot < static_cast<int>(kNumBassSlots)) {
                return !(capturedMask != nullptr && (*capturedMask)[static_cast<size_t>(voiceSlot)]);
            }
            return false;
        }
        return voiceSlot == busFilter;
    };

    // Sync live modes ONLY on the main/all bus (never let a captured slot's params clobber live keyboard mode!)
    if (!isSecondarySlotBus) {
        setVoiceAndChordMode(params.bassVoiceMode, params.bassChordMode);
        mCachedGlideMs = safeClamp(params.bassGlideMs, 0.0f, 500.0f, 25.0f);
    }

    if (!params.powerState) {
        std::fill_n(outL, numSamples, 0.0f);
        std::fill_n(outR, numSamples, 0.0f);
        if (hasDryOut) {
            std::fill_n(dryRawOutL, numSamples, 0.0f);
            std::fill_n(dryRawOutR, numSamples, 0.0f);
        }
        if (!isSecondarySlotBus) {
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                mPartialEnergyL[k] = flushDenormal(mPartialEnergyL[k] * 0.85f);
                mPartialEnergyR[k] = flushDenormal(mPartialEnergyR[k] * 0.85f);
            }
        }
        return;
    }

    RawSampleConfig activeRawCfg {};
    if (rawCfg != nullptr) {
        activeRawCfg.rawBlend    = safeClamp(rawCfg->rawBlend, 0.0f, 1.0f, 0.0f);
        const int modeIdx        = static_cast<int>(rawCfg->combineMode);
        activeRawCfg.combineMode = (modeIdx >= 0 && modeIdx < kNumSampleCombineModes)
            ? rawCfg->combineMode
            : SampleCombineMode::Crossfade;
        activeRawCfg.fxSend      = safeClamp(rawCfg->fxSend, 0.0f, 1.0f, 1.0f);
        activeRawCfg.loopEnabled = rawCfg->loopEnabled;
        activeRawCfg.keyTrack    = rawCfg->keyTrack;
        activeRawCfg.gainA       = safeClamp(rawCfg->gainA, 0.0f, 2.0f, 1.0f);
        activeRawCfg.gainB       = safeClamp(rawCfg->gainB, 0.0f, 2.0f, 1.0f);
        activeRawCfg.tuneA       = safeClamp(rawCfg->tuneA, -24.0f, 24.0f, 0.0f);
        activeRawCfg.tuneB       = safeClamp(rawCfg->tuneB, -24.0f, 24.0f, 0.0f);
        activeRawCfg.swapRoles   = rawCfg->swapRoles;
        activeRawCfg.loopB       = rawCfg->loopB;
        activeRawCfg.keyTrackB   = rawCfg->keyTrackB;
        activeRawCfg.vocFocus    = safeClamp(rawCfg->vocFocus, 0.0f, 1.0f, 0.65f);
        activeRawCfg.vocShift    = safeClamp(rawCfg->vocShift, -12.0f, 12.0f, 0.0f);
        activeRawCfg.vocGrit     = safeClamp(rawCfg->vocGrit, 0.0f, 1.0f, 0.25f);
    }
    const bool hasRawA = isRawBufValid(rawA);
    const bool hasRawB = isRawBufValid(rawB);
    const bool anyRawValid = hasRawA || hasRawB;
    const float effectiveRawBlend = anyRawValid ? activeRawCfg.rawBlend : 0.0f;
    const bool useVocodeBus = (effectiveRawBlend > 1.0e-6f
                               && activeRawCfg.combineMode == SampleCombineMode::Vocode
                               && anyRawValid);
    const bool singleSlotSynthVocode = (useVocodeBus && !(hasRawA && hasRawB));

    const float busMorphAb = safeClamp(params.morphAb + mod.morphAbOffset, 0.0f, 1.0f, 0.0f);
    if (!isSecondarySlotBus) {
        mLastRawBlend = effectiveRawBlend;
        mLastFxSend   = activeRawCfg.fxSend;
        mLastMorphAb  = busMorphAb;
    }

    // Precompute ADSR coefficients ONCE per processBlock (zero std::exp() inside per-sample loop!)
    const float attackSec  = safeClamp(params.bassAttack,  0.001f, 4.0f, 0.005f);
    const float decaySec   = safeClamp(params.bassDecay,   0.005f, 6.0f, 0.35f);
    const float sustainLvl = safeClamp(params.bassSustain, 0.0f,   1.0f, 0.85f);
    const float releaseSec = safeClamp(params.bassRelease, 0.005f, 6.0f, 0.12f);

    AdsrCoeffs adsr {};
    adsr.attackStep   = mInvSampleRateF / attackSec;
    adsr.decayCoeff   = 1.0f - std::exp(-4.6f * mInvSampleRateF / decaySec);
    adsr.sustainLevel = sustainLvl;
    adsr.sustainCoeff = mAdsrSustainCoeff;
    adsr.releaseCoeff = 1.0f - std::exp(-5.0f * mInvSampleRateF / releaseSec);

    const float baseBassLevel   = safeClamp(params.bassLevel, 0.0f, 1.5f, 0.80f);
    const float targetBassLevel = baseBassLevel * safeClamp(mod.bassLevelScale, 0.0f, 2.0f, 1.0f);

    OnePoleSmoother& levelSmoother    = isSecondarySlotBus
        ? mSlotLevelSmoothers[static_cast<size_t>(busFilter)]
        : mLevelSmoother;
    OnePoleSmoother& dryLevelSmoother = isSecondarySlotBus
        ? mSlotDryLevelSmoothers[static_cast<size_t>(busFilter)]
        : mDryLevelSmoother;
    StereoVocoder24& activeVocoder    = isSecondarySlotBus
        ? mSlotVocoders[static_cast<size_t>(busFilter)]
        : mVocoder;

    levelSmoother.setTarget(targetBassLevel);
    dryLevelSmoother.setTarget(baseBassLevel);

    const float vocRawScale = (effectiveRawBlend <= 1.0e-6f) ? 0.0f : std::sin(effectiveRawBlend * kHalfPi);
    const float vocFxScale  = vocRawScale * activeRawCfg.fxSend;
    const float vocDryScale = vocRawScale * (1.0f - activeRawCfg.fxSend);

    int offset = 0;
    while (offset < numSamples) {
        const int subLen = std::min(AdditivePartialBank64::kSubBlockSize, numSamples - offset);

        // Advance shared pitch bend smoother ONCE per slice (on main/all bus only)
        if (!isSecondarySlotBus) {
            for (int s = 0; s < subLen; ++s) {
                (void)mPitchBendSmoother.next();
            }
        }

        alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> subL {};
        alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> subR {};
        alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> drySubL {};
        alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> drySubR {};
        alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> vocModL {};
        alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> vocModR {};
        alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> vocCarL {};
        alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> vocCarR {};

        float* const dryPtrL    = hasDryOut    ? drySubL.data() : nullptr;
        float* const dryPtrR    = hasDryOut    ? drySubR.data() : nullptr;
        float* const vocModPtrL = useVocodeBus ? vocModL.data() : nullptr;
        float* const vocModPtrR = useVocodeBus ? vocModR.data() : nullptr;
        float* const vocCarPtrL = useVocodeBus ? vocCarL.data() : nullptr;
        float* const vocCarPtrR = useVocodeBus ? vocCarR.data() : nullptr;

        // Render matching active synth voices for this bus
        for (auto& v : mVoices) {
            if (v.active && matchesBus(v.bassSlot)) {
                renderVoiceSubBlock(v, subL.data(), subR.data(), dryPtrL, dryPtrR,
                                    vocModPtrL, vocModPtrR, vocCarPtrL, vocCarPtrR,
                                    subLen, params, adsr, mod, slotA, slotB,
                                    activeRawCfg, effectiveRawBlend, rawA, rawB, slotTones,
                                    singleSlotSynthVocode);
            }
        }

        // Render matching 5 ms Hann crossfade-out steal tails for this bus
        for (auto& slot : mStealSlots) {
            if (slot.active && matchesBus(slot.bassSlot)) {
                renderStealSlotSubBlock(slot, subL.data(), subR.data(), dryPtrL, dryPtrR,
                                        vocModPtrL, vocModPtrR, vocCarPtrL, vocCarPtrR,
                                        subLen, activeRawCfg, rawA, rawB,
                                        singleSlotSynthVocode);
            }
        }

        // Run per-bus Cascaded 4th-Order 24-Band Stereo Vocoder
        if (useVocodeBus) {
            alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> vocOutL {};
            alignas(32) std::array<float, AdditivePartialBank64::kSubBlockSize> vocOutR {};
            activeVocoder.processSubBlock(vocModL.data(), vocModR.data(),
                                          vocCarL.data(), vocCarR.data(),
                                          vocOutL.data(), vocOutR.data(),
                                          subLen, busMorphAb,
                                          activeRawCfg.vocFocus,
                                          activeRawCfg.vocShift,
                                          activeRawCfg.vocGrit);
            for (int s = 0; s < subLen; ++s) {
                const float vL = vocOutL[static_cast<size_t>(s)];
                const float vR = vocOutR[static_cast<size_t>(s)];
                subL[static_cast<size_t>(s)] += vL * vocFxScale;
                subR[static_cast<size_t>(s)] += vR * vocFxScale;
                if (hasDryOut && vocDryScale > 1.0e-6f) {
                    drySubL[static_cast<size_t>(s)] += vL * vocDryScale;
                    drySubR[static_cast<size_t>(s)] += vR * vocDryScale;
                }
            }
        }

        // Apply smoothed output bass level & strict finite bounds
        for (int s = 0; s < subLen; ++s) {
            const float gain    = levelSmoother.next();
            const float dryGain = dryLevelSmoother.next();
            const float l = flushDenormal(safeClamp(subL[static_cast<size_t>(s)] * gain, -4.0f, 4.0f, 0.0f));
            const float r = flushDenormal(safeClamp(subR[static_cast<size_t>(s)] * gain, -4.0f, 4.0f, 0.0f));
            outL[offset + s] = l;
            outR[offset + s] = r;

            if (hasDryOut) {
                dryRawOutL[offset + s] = flushDenormal(safeClamp(drySubL[static_cast<size_t>(s)] * dryGain, -4.0f, 4.0f, 0.0f));
                dryRawOutR[offset + s] = flushDenormal(safeClamp(drySubR[static_cast<size_t>(s)] * dryGain, -4.0f, 4.0f, 0.0f));
            }
        }

        offset += subLen;
    }

    const float blockSec = static_cast<float>(numSamples) * mInvSampleRateF;
    const float decayCoeff = std::exp(-blockSec / 0.045f);

    // Check if any matching voice on this bus rendered additive partials (including 1-slot Synth Vocode carrier!)
    bool anyAdditiveVoice = ((1.0f - effectiveRawBlend) > 1.0e-5f) || singleSlotSynthVocode;
    if (!anyAdditiveVoice && slotTones != nullptr) {
        for (const auto& v : mVoices) {
            if (v.active && matchesBus(v.bassSlot) && v.bassSlot >= 0 && v.bassSlot < static_cast<int>(kNumBassSlots)) {
                const int ov = (*slotTones)[static_cast<size_t>(v.bassSlot)].spectrumOverride;
                if (ov >= 0 && ov <= 7) {
                    anyAdditiveVoice = true;
                    break;
                }
            }
        }
    }
    if (!anyAdditiveVoice) {
        if (!isSecondarySlotBus) {
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                mPartialEnergyL[k] = flushDenormal(mPartialEnergyL[k] * decayCoeff);
                mPartialEnergyR[k] = flushDenormal(mPartialEnergyR[k] * decayCoeff);
            }
        }
        return;
    }

    // Aggregate 64-partial telemetry energies across matching active voices
    std::array<float, kNumBassPartials> sumE_L {};
    std::array<float, kNumBassPartials> sumE_R {};
    const float lvl = levelSmoother.getCurrent();

    for (const auto& v : mVoices) {
        if (!v.active || !matchesBus(v.bassSlot)) {
            continue;
        }
        const float weight = v.envLevel * v.velocity * v.chordVoiceScale * lvl;
        if (weight <= 1.0e-5f) {
            continue;
        }
        const auto& eL = v.bank.getPartialEnergyL();
        const auto& eR = v.bank.getPartialEnergyR();
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            sumE_L[k] += eL[k] * weight;
            sumE_R[k] += eR[k] * weight;
        }
    }

    if (!isSecondarySlotBus) {
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            const float targetL = std::clamp(sumE_L[k], 0.0f, 1.5f);
            const float targetR = std::clamp(sumE_R[k], 0.0f, 1.5f);
            mPartialEnergyL[k] = flushDenormal(targetL > mPartialEnergyL[k]
                                               ? targetL
                                               : (mPartialEnergyL[k] * decayCoeff + targetL * (1.0f - decayCoeff)));
            mPartialEnergyR[k] = flushDenormal(targetR > mPartialEnergyR[k]
                                               ? targetR
                                               : (mPartialEnergyR[k] * decayCoeff + targetR * (1.0f - decayCoeff)));
        }
    } else {
        // Captured slot bus contributes peak partial energy on top of the main bus's decayed envelope
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            const float targetL = std::clamp(sumE_L[k], 0.0f, 1.5f);
            const float targetR = std::clamp(sumE_R[k], 0.0f, 1.5f);
            if (targetL > mPartialEnergyL[k]) {
                mPartialEnergyL[k] = flushDenormal(targetL);
            }
            if (targetR > mPartialEnergyR[k]) {
                mPartialEnergyR[k] = flushDenormal(targetR);
            }
        }
    }
}

} // namespace braun::hx64
