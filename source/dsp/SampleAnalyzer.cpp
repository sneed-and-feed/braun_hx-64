#include "SampleAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <numeric>

namespace braun::hx64 {

namespace {

// ============================================================================
// Self-Contained In-Place Radix-2 Cooley-Tukey FFT (Double Precision)
// ============================================================================
void radix2Fft(double* re, double* im, size_t n, bool inverse) noexcept {
    // Bit-reversal permutation
    size_t j = 0;
    for (size_t i = 1; i < n; ++i) {
        size_t bit = n >> 1;
        while ((j & bit) != 0u) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }

    const double sign = inverse ? 1.0 : -1.0;
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = sign * (kTwoPiDouble / static_cast<double>(len));
        const double wLenRe = std::cos(ang);
        const double wLenIm = std::sin(ang);
        const size_t half = len >> 1;

        for (size_t i = 0; i < n; i += len) {
            double wRe = 1.0;
            double wIm = 0.0;
            for (size_t k = 0; k < half; ++k) {
                const size_t uIdx = i + k;
                const size_t vIdx = uIdx + half;
                const double uRe = re[uIdx];
                const double uIm = im[uIdx];
                const double vRe = re[vIdx] * wRe - im[vIdx] * wIm;
                const double vIm = re[vIdx] * wIm + im[vIdx] * wRe;

                re[uIdx] = uRe + vRe;
                im[uIdx] = uIm + vIm;
                re[vIdx] = uRe - vRe;
                im[vIdx] = uIm - vIm;

                const double nextWRe = wRe * wLenRe - wIm * wLenIm;
                wIm = wRe * wLenIm + wIm * wLenRe;
                wRe = nextWRe;
            }
        }
    }

    if (inverse) {
        const double invN = 1.0 / static_cast<double>(n);
        for (size_t i = 0; i < n; ++i) {
            re[i] *= invN;
            im[i] *= invN;
        }
    }
}

// 4-term Blackman-Harris window (92 dB sidelobe rejection, near-Gaussian main lobe)
void buildBlackmanHarrisWindow(std::vector<double>& win, size_t n, double& outCoherentSum) {
    win.resize(n);
    constexpr double a0 = 0.35875;
    constexpr double a1 = 0.48829;
    constexpr double a2 = 0.14128;
    constexpr double a3 = 0.01168;
    const double invDenom = 1.0 / static_cast<double>(n);
    double sum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        const double phase = kTwoPiDouble * static_cast<double>(i) * invDenom;
        const double w = a0
                       - a1 * std::cos(phase)
                       + a2 * std::cos(2.0 * phase)
                       - a3 * std::cos(3.0 * phase);
        win[i] = w;
        sum += w;
    }
    outCoherentSum = (sum > 1.0e-9) ? sum : 1.0;
}

// Log-parabolic sub-bin interpolation for Blackman-Harris FFT peaks (< 0.05 dB amplitude bias)
struct ParabolicPeak {
    double exactBin  { 0.0 };
    double amplitude { 0.0 };
};

[[nodiscard]] ParabolicPeak interpolateLogParabolicPeak(const std::vector<double>& mag,
                                                        size_t bin,
                                                        size_t maxBin,
                                                        double magScale) noexcept {
    ParabolicPeak out;
    if (bin == 0 || bin >= maxBin) {
        out.exactBin = static_cast<double>(bin);
        out.amplitude = (bin <= maxBin) ? (mag[bin] * magScale) : 0.0;
        return out;
    }

    const double m0 = mag[bin];
    if (m0 <= 1.0e-12) {
        out.exactBin = static_cast<double>(bin);
        out.amplitude = 0.0;
        return out;
    }

    const double ym1 = std::log(std::max(mag[bin - 1], 1.0e-15));
    const double y0  = std::log(m0);
    const double yp1 = std::log(std::max(mag[bin + 1], 1.0e-15));

    const double denom = ym1 - 2.0 * y0 + yp1;
    double delta = 0.0;
    if (denom < -1.0e-12) {
        delta = std::clamp(0.5 * (ym1 - yp1) / denom, -0.5, 0.5);
    }

    const double logPeak = y0 - 0.25 * (ym1 - yp1) * delta;
    out.exactBin = static_cast<double>(bin) + delta;
    out.amplitude = std::exp(logPeak) * magScale;
    return out;
}

// Evaluates exact Blackman-Harris peak magnitude at a known sub-bin location
[[nodiscard]] double samplePeakNearBin(const std::vector<double>& mag,
                                       double targetBin,
                                       int searchRadius,
                                       size_t maxBin,
                                       double magScale) noexcept {
    const int center = static_cast<int>(std::llround(targetBin));
    const int lo = std::max(1, center - searchRadius);
    const int hi = std::min(static_cast<int>(maxBin) - 1, center + searchRadius);
    if (lo > hi) {
        return 0.0;
    }

    int bestBin = lo;
    double bestMag = mag[static_cast<size_t>(lo)];
    for (int b = lo + 1; b <= hi; ++b) {
        const double m = mag[static_cast<size_t>(b)];
        if (m > bestMag) {
            bestMag = m;
            bestBin = b;
        }
    }

    // Refine with log-parabolic peak interpolation if bestBin is a true local maximum
    if (bestBin > 1 && bestBin < static_cast<int>(maxBin) - 1
        && mag[static_cast<size_t>(bestBin)] >= mag[static_cast<size_t>(bestBin - 1)]
        && mag[static_cast<size_t>(bestBin)] >= mag[static_cast<size_t>(bestBin + 1)]) {
        return interpolateLogParabolicPeak(mag, static_cast<size_t>(bestBin), maxBin, magScale).amplitude;
    }
    return bestMag * magScale;
}

// FFT-accelerated exact YIN pitch estimator for one analysis frame
struct YinFrameResult {
    double f0Hz       { 0.0 };
    double confidence { 0.0 };
    bool   voiced     { false };
};

YinFrameResult estimatePitchYinFrame(const float* mono,
                                     size_t totalLen,
                                     size_t centerSample,
                                     double sampleRate,
                                     size_t yinWindow,
                                     size_t tauMin,
                                     size_t tauMax,
                                     size_t fftN,
                                     std::vector<double>& reA,
                                     std::vector<double>& imA,
                                     std::vector<double>& reB,
                                     std::vector<double>& imB,
                                     std::vector<double>& prefixSq,
                                     std::vector<double>& cmnd) {
    YinFrameResult res;
    const size_t span = yinWindow + tauMax;
    if (span < 16 || tauMax <= tauMin + 2 || totalLen < 16) {
        return res;
    }

    // Center the analysis span around centerSample without exceeding bounds
    size_t start = 0;
    if (totalLen > span) {
        const size_t halfSpan = span / 2;
        if (centerSample > halfSpan) {
            start = std::min(centerSample - halfSpan, totalLen - span);
        }
    }

    std::fill(reA.begin(), reA.end(), 0.0);
    std::fill(imA.begin(), imA.end(), 0.0);
    std::fill(reB.begin(), reB.end(), 0.0);
    std::fill(imB.begin(), imB.end(), 0.0);

    const size_t avail = (start < totalLen) ? std::min(span, totalLen - start) : 0;
    if (avail < tauMin + 8) {
        return res;
    }

    // Subtract local mean so slow residual drift never biases YIN difference energy
    double mean = 0.0;
    for (size_t i = 0; i < avail; ++i) {
        mean += static_cast<double>(mono[start + i]);
    }
    mean /= static_cast<double>(avail);

    prefixSq[0] = 0.0;
    for (size_t i = 0; i < span; ++i) {
        const double s = (i < avail) ? (static_cast<double>(mono[start + i]) - mean) : 0.0;
        if (i < yinWindow) {
            reA[i] = s;
        }
        reB[i] = s;
        prefixSq[i + 1] = prefixSq[i] + s * s;
    }

    const double energyA = prefixSq[yinWindow];
    if (energyA < 1.0e-7) {
        return res;
    }

    // Cross-correlation r[tau] = sum_{j=0}^{W-1} A[j] * B[j + tau] = IFFT(conj(FFT(A)) * FFT(B))
    radix2Fft(reA.data(), imA.data(), fftN, false);
    radix2Fft(reB.data(), imB.data(), fftN, false);

    for (size_t i = 0; i < fftN; ++i) {
        const double ar = reA[i];
        const double ai = -imA[i]; // complex conjugate of FFT(A)
        const double br = reB[i];
        const double bi = imB[i];
        reA[i] = ar * br - ai * bi;
        imA[i] = ar * bi + ai * br;
    }
    radix2Fft(reA.data(), imA.data(), fftN, true);

    cmnd[0] = 1.0;
    double runningSum = 0.0;
    for (size_t tau = 1; tau <= tauMax; ++tau) {
        const double energyB = prefixSq[tau + yinWindow] - prefixSq[tau];
        const double diff = std::max(0.0, energyA + energyB - 2.0 * reA[tau]);
        runningSum += diff;
        cmnd[tau] = (runningSum > 1.0e-12) ? (diff * static_cast<double>(tau) / runningSum) : 1.0;
    }

    // Standard YIN absolute threshold selection (first valley below 0.15)
    constexpr double kThreshold = 0.15;
    size_t bestTau = 0;
    for (size_t tau = tauMin; tau < tauMax; ++tau) {
        if (cmnd[tau] < kThreshold) {
            while (tau + 1 < tauMax && cmnd[tau + 1] < cmnd[tau]) {
                ++tau;
            }
            bestTau = tau;
            break;
        }
    }

    // Fallback to global minimum if slightly noisier/richer signal
    if (bestTau == 0) {
        double minVal = 1.0e9;
        for (size_t tau = tauMin; tau < tauMax; ++tau) {
            if (cmnd[tau] < minVal) {
                minVal = cmnd[tau];
                bestTau = tau;
            }
        }
        if (minVal > 0.55) {
            return res;
        }
    }

    // Parabolic refinement on CMND valley
    double exactTau = static_cast<double>(bestTau);
    if (bestTau > 1 && bestTau + 1 <= tauMax) {
        const double s0 = cmnd[bestTau - 1];
        const double s1 = cmnd[bestTau];
        const double s2 = cmnd[bestTau + 1];
        const double denom = 2.0 * (s0 - 2.0 * s1 + s2);
        if (std::abs(denom) > 1.0e-12) {
            const double delta = std::clamp((s0 - s2) / denom, -0.5, 0.5);
            exactTau += delta;
        }
    }

    if (exactTau > 1.0) {
        res.f0Hz = sampleRate / exactTau;
        res.confidence = std::clamp(1.0 - cmnd[bestTau], 0.0, 1.0);
        res.voiced = (res.f0Hz >= 25.0 && res.f0Hz <= 2400.0);
    }
    return res;
}

void copySampleName(std::array<char, 64>& dst, const char* src) noexcept {
    dst.fill('\0');
    if (src == nullptr) {
        return;
    }
    size_t i = 0;
    for (; i + 1 < dst.size() && src[i] != '\0'; ++i) {
        dst[i] = src[i];
    }
    dst[i] = '\0';
}

// Computes normalized [0..1] 128-bin stereo peak envelope across an entire raw buffer
void computeWaveformEnvelope(const float* inL,
                             const float* inR,
                             int numSamples,
                             std::array<float, kNumWaveformBins>& outBins) noexcept {
    outBins.fill(0.0f);
    if (numSamples <= 0 || (inL == nullptr && inR == nullptr)) {
        return;
    }
    const float* L = (inL != nullptr) ? inL : inR;
    const float* R = (inR != nullptr) ? inR : inL;

    float globalPeak = 0.0f;
    for (size_t b = 0; b < kNumWaveformBins; ++b) {
        const int i0 = static_cast<int>((static_cast<int64_t>(b) * numSamples) / static_cast<int64_t>(kNumWaveformBins));
        int i1 = static_cast<int>((static_cast<int64_t>(b + 1u) * numSamples) / static_cast<int64_t>(kNumWaveformBins));
        if (i1 <= i0) {
            i1 = std::min(numSamples, i0 + 1);
        }
        float binPeak = 0.0f;
        for (int i = i0; i < i1; ++i) {
            const float l = isFinite(L[i]) ? std::abs(L[i]) : 0.0f;
            const float r = isFinite(R[i]) ? std::abs(R[i]) : 0.0f;
            binPeak = std::max(binPeak, std::max(l, r));
        }
        outBins[b] = binPeak;
        globalPeak = std::max(globalPeak, binPeak);
    }

    if (globalPeak > 1.0e-7f) {
        const float invPeak = 1.0f / globalPeak;
        for (size_t b = 0; b < kNumWaveformBins; ++b) {
            outBins[b] = safeClamp(outBins[b] * invPeak, 0.0f, 1.0f, 0.0f);
        }
    }
}

// Computes normalized [0..1] 128-bin full-file peak envelope directly from AudioFormatReader
// without shifting when [trimStart, trimEnd] brackets are adjusted.
void computeReaderWaveformEnvelope(juce::AudioFormatReader& reader,
                                   int64_t totalFileSamples,
                                   std::array<float, kNumWaveformBins>& outBins) {
    outBins.fill(0.0f);
    if (totalFileSamples <= 0) {
        return;
    }

    const int numChannels = std::clamp(static_cast<int>(reader.numChannels), 1, 2);
    constexpr int kMaxChunk = 4096;
    juce::AudioBuffer<float> chunk(numChannels, kMaxChunk);

    float globalPeak = 0.0f;
    for (size_t b = 0; b < kNumWaveformBins; ++b) {
        const int64_t bStart = (static_cast<int64_t>(b) * totalFileSamples) / static_cast<int64_t>(kNumWaveformBins);
        int64_t bEnd = (static_cast<int64_t>(b + 1u) * totalFileSamples) / static_cast<int64_t>(kNumWaveformBins);
        if (bEnd <= bStart) {
            bEnd = std::min(totalFileSamples, bStart + 1);
        }
        const int64_t binSpan = bEnd - bStart;
        float binPeak = 0.0f;

        if (binSpan <= kMaxChunk) {
            const int toRead = static_cast<int>(binSpan);
            if (reader.read(&chunk, 0, toRead, bStart, true, numChannels > 1)) {
                const float* pL = chunk.getReadPointer(0);
                const float* pR = (numChannels > 1) ? chunk.getReadPointer(1) : pL;
                for (int i = 0; i < toRead; ++i) {
                    const float l = isFinite(pL[i]) ? std::abs(pL[i]) : 0.0f;
                    const float r = isFinite(pR[i]) ? std::abs(pR[i]) : 0.0f;
                    binPeak = std::max(binPeak, std::max(l, r));
                }
            }
        } else {
            // Strided 4 x 1024-sample windows inside huge bins keeps disk I/O < 3 ms even on multi-minute tracks
            constexpr int kSubWins = 4;
            constexpr int kSubLen  = 1024;
            for (int w = 0; w < kSubWins; ++w) {
                const int64_t wPos = bStart + (static_cast<int64_t>(w) * (binSpan - kSubLen)) / std::max(1, kSubWins - 1);
                if (reader.read(&chunk, 0, kSubLen, wPos, true, numChannels > 1)) {
                    const float* pL = chunk.getReadPointer(0);
                    const float* pR = (numChannels > 1) ? chunk.getReadPointer(1) : pL;
                    for (int i = 0; i < kSubLen; ++i) {
                        const float l = isFinite(pL[i]) ? std::abs(pL[i]) : 0.0f;
                        const float r = isFinite(pR[i]) ? std::abs(pR[i]) : 0.0f;
                        binPeak = std::max(binPeak, std::max(l, r));
                    }
                }
            }
        }

        outBins[b] = binPeak;
        globalPeak = std::max(globalPeak, binPeak);
    }

    if (globalPeak > 1.0e-7f) {
        const float invPeak = 1.0f / globalPeak;
        for (size_t b = 0; b < kNumWaveformBins; ++b) {
            outBins[b] = safeClamp(outBins[b] * invPeak, 0.0f, 1.0f, 0.0f);
        }
    }
}

SpectralSampleData decodeAndAnalyzeReader(std::unique_ptr<juce::AudioFormatReader> reader,
                                          const juce::String& nameHint,
                                          bool forceModalMode,
                                          float transientMs,
                                          float trimStart,
                                          float trimEnd,
                                          float* outDurationSec,
                                          RawSampleBuffer* outRaw) {
    SpectralSampleData empty;
    empty.clear();
    if (outDurationSec != nullptr) {
        *outDurationSec = 0.0f;
    }
    if (outRaw != nullptr) {
        outRaw->clear();
    }
    if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate < 8000.0) {
        return empty;
    }

    const int64_t totalFileSamples = reader->lengthInSamples;
    if (outDurationSec != nullptr) {
        *outDurationSec = static_cast<float>(static_cast<double>(totalFileSamples) / reader->sampleRate);
    }

    // Clamp trim range cleanly [0.0 <= tStart < tEnd <= 1.0]
    float tStart = safeClamp(trimStart, 0.0f, 0.99f, 0.0f);
    float tEnd   = safeClamp(trimEnd, 0.01f, 1.0f, 1.0f);
    if (tEnd <= tStart + 0.001f) {
        tEnd = std::min(1.0f, tStart + 0.01f);
        if (tStart >= tEnd) {
            tStart = std::max(0.0f, tEnd - 0.01f);
        }
    }

    int64_t startSample = static_cast<int64_t>(std::floor(static_cast<double>(tStart) * static_cast<double>(totalFileSamples)));
    int64_t endSample   = static_cast<int64_t>(std::ceil(static_cast<double>(tEnd) * static_cast<double>(totalFileSamples)));
    startSample = std::clamp<int64_t>(startSample, 0, totalFileSamples);
    endSample   = std::clamp<int64_t>(endSample, startSample, totalFileSamples);

    const int64_t minSlice = std::min<int64_t>(256, totalFileSamples);
    if (endSample - startSample < minSlice) {
        endSample = std::min<int64_t>(totalFileSamples, startSample + minSlice);
        if (endSample - startSample < minSlice) {
            startSample = std::max<int64_t>(0, endSample - minSlice);
        }
    }

    // Cap decoded analysis window at 10 seconds to keep memory & CPU bounded on long tracks
    const int64_t maxFrames = static_cast<int64_t>(std::llround(reader->sampleRate * 10.0));
    const int numSamples = static_cast<int>(std::min<int64_t>(endSample - startSample, maxFrames));
    if (numSamples < 32) {
        return empty;
    }

    const int numChannels = std::clamp(static_cast<int>(reader->numChannels), 1, 2);
    juce::AudioBuffer<float> buffer(numChannels, numSamples);
    if (!reader->read(&buffer, 0, numSamples, startSample, true, numChannels > 1)) {
        return empty;
    }

    const float* inL = buffer.getReadPointer(0);
    const float* inR = (numChannels > 1) ? buffer.getReadPointer(1) : inL;
    auto result = SampleAnalyzer::analyzeRawStereo(
        inL, inR, numSamples, reader->sampleRate, forceModalMode, transientMs, nameHint.toRawUTF8(), 0.0f, 1.0f, outRaw);

    // Ensure waveformPreview ALWAYS represents the full untrimmed audio file (never shifts on trim!)
    if (startSample > 0 || static_cast<int64_t>(numSamples) < totalFileSamples) {
        computeReaderWaveformEnvelope(*reader, totalFileSamples, result.waveformPreview);
    }
    return result;
}

} // namespace

// ============================================================================
// SampleAnalyzer Implementation
// ============================================================================
SpectralSampleData SampleAnalyzer::analyzeRawStereo(const float* inL,
                                                    const float* inR,
                                                    int numSamples,
                                                    double sampleRate,
                                                    bool forceModalMode,
                                                    float transientMs,
                                                    const char* nameHint,
                                                    float trimStart,
                                                    float trimEnd,
                                                    RawSampleBuffer* outRaw) {
    SpectralSampleData result;
    result.clear();
    if (outRaw != nullptr) {
        outRaw->clear();
    }

    if ((inL == nullptr && inR == nullptr) || numSamples < 32
        || !isFinite(sampleRate) || sampleRate < 8000.0 || sampleRate > 384000.0) {
        return result;
    }

    const float* baseL = (inL != nullptr) ? inL : inR;
    const float* baseR = (inR != nullptr) ? inR : inL;

    // Capture full untrimmed 128-bin waveform envelope BEFORE applying [trimStart, trimEnd] crop
    computeWaveformEnvelope(baseL, baseR, numSamples, result.waveformPreview);

    // Slice decoded stereo buffer cleanly to [trimStart, trimEnd] (min 256 samples when available)
    float tStart = safeClamp(trimStart, 0.0f, 0.99f, 0.0f);
    float tEnd   = safeClamp(trimEnd, 0.01f, 1.0f, 1.0f);
    if (tEnd <= tStart + 0.001f) {
        tEnd = std::min(1.0f, tStart + 0.01f);
        if (tStart >= tEnd) {
            tStart = std::max(0.0f, tEnd - 0.01f);
        }
    }

    int sliceStart = static_cast<int>(std::floor(static_cast<double>(tStart) * static_cast<double>(numSamples)));
    int sliceEnd   = static_cast<int>(std::ceil(static_cast<double>(tEnd) * static_cast<double>(numSamples)));
    sliceStart = std::clamp(sliceStart, 0, numSamples);
    sliceEnd   = std::clamp(sliceEnd, sliceStart, numSamples);

    const int minSlice = std::min(256, numSamples);
    if (sliceEnd - sliceStart < minSlice) {
        sliceEnd = std::min(numSamples, sliceStart + minSlice);
        if (sliceEnd - sliceStart < minSlice) {
            sliceStart = std::max(0, sliceEnd - minSlice);
        }
    }

    const float* srcL = baseL + sliceStart;
    const float* srcR = baseR + sliceStart;
    const int slicedLen = sliceEnd - sliceStart;

    const int maxAllowed = static_cast<int>(std::llround(sampleRate * 10.0));
    const int rawLen = std::min(slicedLen, std::max(32, maxAllowed));

    // ------------------------------------------------------------------------
    // Stage 1: Stereo 20 Hz HPF DC Removal, Leading Silence Trim (-48 dBFS), Peak Norm
    // ------------------------------------------------------------------------
    std::vector<float> cleanL(static_cast<size_t>(rawLen), 0.0f);
    std::vector<float> cleanR(static_cast<size_t>(rawLen), 0.0f);

    OnePoleHighpass hpfL;
    OnePoleHighpass hpfR;
    hpfL.setCutoff(static_cast<float>(sampleRate), 20.0f);
    hpfR.setCutoff(static_cast<float>(sampleRate), 20.0f);

    float rawPeak = 0.0f;
    for (int i = 0; i < rawLen; ++i) {
        const float l = hpfL.process(isFinite(srcL[i]) ? srcL[i] : 0.0f);
        const float r = hpfR.process(isFinite(srcR[i]) ? srcR[i] : 0.0f);
        cleanL[static_cast<size_t>(i)] = l;
        cleanR[static_cast<size_t>(i)] = r;
        rawPeak = std::max(rawPeak, std::max(std::abs(l), std::abs(r)));
    }

    if (rawPeak < 1.0e-6f) {
        return result;
    }

    // Trim leading silence below -48 dB relative to signal peak
    const float silenceThresh = rawPeak * dbToGain(-48.0f);
    int silenceTrimStart = 0;
    for (int i = 0; i < rawLen; ++i) {
        if (std::max(std::abs(cleanL[static_cast<size_t>(i)]),
                     std::abs(cleanR[static_cast<size_t>(i)])) >= silenceThresh) {
            silenceTrimStart = std::max(0, i - 8); // tiny pre-roll preserves leading impulse sample
            break;
        }
    }

    const size_t len = static_cast<size_t>(rawLen - silenceTrimStart);
    if (len < 32) {
        return result;
    }

    const float invPeak = 1.0f / rawPeak;
    std::vector<float> sigL(len);
    std::vector<float> sigR(len);
    for (size_t i = 0; i < len; ++i) {
        sigL[i] = cleanL[static_cast<size_t>(silenceTrimStart) + i] * invPeak;
        sigR[i] = cleanR[static_cast<size_t>(silenceTrimStart) + i] * invPeak;
    }

    // Build mono pitch-tracking guide resilient to stereo cancellation / hard panning
    double energyL = 0.0;
    double energyR = 0.0;
    double energySum = 0.0;
    for (size_t i = 0; i < len; ++i) {
        const double l = sigL[i];
        const double r = sigR[i];
        const double m = 0.5 * (l + r);
        energyL += l * l;
        energyR += r * r;
        energySum += m * m;
    }
    std::vector<float> mono(len);
    if (energySum >= 0.25 * 0.5 * (energyL + energyR)) {
        for (size_t i = 0; i < len; ++i) {
            mono[i] = 0.5f * (sigL[i] + sigR[i]);
        }
    } else if (energyL >= energyR) {
        mono = sigL;
    } else {
        mono = sigR;
    }

    // ------------------------------------------------------------------------
    // Stage 2: Spectral Flux Onset Detection + Raised-Cosine Transient Split
    // ------------------------------------------------------------------------
    const float clampedTransMs = safeClamp(transientMs, kMinTransientMs, kMaxTransientMs, 25.0f);
    const size_t targetTransLen = std::clamp<size_t>(
        static_cast<size_t>(std::llround(static_cast<double>(clampedTransMs) * 0.001 * sampleRate)),
        16u,
        std::min(len, kMaxTransientSamples));

    // Short-time spectral flux over leading attack zone (first <= 120 ms)
    constexpr size_t kFluxN = 256;
    constexpr size_t kFluxHop = 64;
    size_t onsetIdx = 0;
    if (len >= kFluxN) {
        const size_t searchMax = std::min(len - kFluxN,
                                          static_cast<size_t>(std::llround(0.12 * sampleRate)));
        std::array<double, kFluxN> hann {};
        for (size_t i = 0; i < kFluxN; ++i) {
            hann[i] = 0.5 * (1.0 - std::cos(kTwoPiDouble * static_cast<double>(i) / static_cast<double>(kFluxN)));
        }
        std::array<double, kFluxN> fRe {};
        std::array<double, kFluxN> fIm {};
        std::array<double, kFluxN / 2 + 1> prevMag {};
        double bestFlux = -1.0;
        size_t bestFramePos = 0;
        for (size_t pos = 0; pos <= searchMax; pos += kFluxHop) {
            for (size_t i = 0; i < kFluxN; ++i) {
                fRe[i] = static_cast<double>(mono[pos + i]) * hann[i];
                fIm[i] = 0.0;
            }
            radix2Fft(fRe.data(), fIm.data(), kFluxN, false);
            double flux = 0.0;
            for (size_t b = 1; b <= kFluxN / 2; ++b) {
                const double m = std::hypot(fRe[b], fIm[b]);
                const double d = m - prevMag[b];
                if (d > 0.0) {
                    flux += d;
                }
                prevMag[b] = m;
            }
            if (flux > bestFlux) {
                bestFlux = flux;
                bestFramePos = pos;
            }
        }
        // Only shift transient window forward if the main onset happens noticeably after start
        if (bestFramePos > targetTransLen / 2 && bestFramePos + targetTransLen <= len) {
            onsetIdx = bestFramePos;
        }
    }

    const size_t transLen = std::min(targetTransLen, len - onsetIdx);
    const size_t fadeLen = std::max<size_t>(16u, transLen / 6u);
    const size_t fadeStart = (transLen > fadeLen) ? (transLen - fadeLen) : 0u;
    result.transientLength = static_cast<int>(transLen);
    for (size_t i = 0; i < transLen; ++i) {
        float win = 1.0f;
        if (i >= fadeStart && fadeLen > 1) {
            const float u = static_cast<float>(i - fadeStart) / static_cast<float>(fadeLen - 1);
            win = 0.5f * (1.0f + std::cos(kPi * u));
        }
        result.transientL[i] = flushDenormal(sigL[onsetIdx + i] * win);
        result.transientR[i] = flushDenormal(sigR[onsetIdx + i] * win);
    }

    // ------------------------------------------------------------------------
    // Stage 3 & Stage 4: Stereo RMS Envelope + FFT-Accelerated YIN Pitch Tracker
    // ------------------------------------------------------------------------
    std::array<double, kNumCurvePoints> frameRms {};
    double maxRms = 0.0;
    const double frameHop = static_cast<double>(len) / static_cast<double>(kNumCurvePoints);
    const size_t rmsHalfWin = std::max<size_t>(16u, static_cast<size_t>(std::llround(frameHop)));

    for (size_t f = 0; f < kNumCurvePoints; ++f) {
        const size_t center = static_cast<size_t>(std::llround((static_cast<double>(f) + 0.5) * frameHop));
        const size_t lo = (center > rmsHalfWin) ? (center - rmsHalfWin) : 0u;
        const size_t hi = std::min(len, center + rmsHalfWin);
        double acc = 0.0;
        for (size_t i = lo; i < hi; ++i) {
            const double l = sigL[i];
            const double r = sigR[i];
            acc += 0.5 * (l * l + r * r);
        }
        const double count = static_cast<double>(std::max<size_t>(1u, hi - lo));
        const double rms = std::sqrt(acc / count);
        frameRms[f] = rms;
        maxRms = std::max(maxRms, rms);
    }

    const double invMaxRms = (maxRms > 1.0e-9) ? (1.0 / maxRms) : 0.0;
    for (size_t f = 0; f < kNumCurvePoints; ++f) {
        result.ampCurve[f] = safeClamp(static_cast<float>(frameRms[f] * invMaxRms), 0.0f, 1.0f, 0.0f);
    }

    // Configure FFT-YIN dimensions based on sampleRate and available signal length
    size_t tauMin = std::max<size_t>(2u, static_cast<size_t>(std::floor(sampleRate / 2000.0)));
    size_t tauMax = static_cast<size_t>(std::ceil(sampleRate / 30.0));
    size_t yinWin = std::clamp<size_t>(static_cast<size_t>(std::llround(sampleRate * 0.035)), 512u, 2048u);
    if (yinWin + tauMax > len) {
        yinWin = std::max<size_t>(64u, len / 2u);
        tauMax = std::max<size_t>(tauMin + 4u, len - yinWin);
    }
    tauMax = std::min<size_t>(tauMax, 3072u);

    size_t yinFftN = 512u;
    while (yinFftN < (yinWin + tauMax) * 2u) {
        yinFftN <<= 1;
    }

    std::vector<double> yinReA(yinFftN, 0.0);
    std::vector<double> yinImA(yinFftN, 0.0);
    std::vector<double> yinReB(yinFftN, 0.0);
    std::vector<double> yinImB(yinFftN, 0.0);
    std::vector<double> yinPrefixSq(yinWin + tauMax + 1u, 0.0);
    std::vector<double> yinCmnd(tauMax + 1u, 1.0);

    std::array<YinFrameResult, kNumCurvePoints> yinFrames {};
    struct WeightedPitch {
        double f0;
        double weight;
    };
    std::vector<WeightedPitch> voicedPitches;
    voicedPitches.reserve(kNumCurvePoints);

    for (size_t f = 0; f < kNumCurvePoints; ++f) {
        const size_t center = static_cast<size_t>(std::llround((static_cast<double>(f) + 0.5) * frameHop));
        yinFrames[f] = estimatePitchYinFrame(
            mono.data(), len, center, sampleRate,
            yinWin, tauMin, tauMax, yinFftN,
            yinReA, yinImA, yinReB, yinImB, yinPrefixSq, yinCmnd);
        if (yinFrames[f].voiced && result.ampCurve[f] > 0.05f) {
            const double w = yinFrames[f].confidence * static_cast<double>(result.ampCurve[f]);
            voicedPitches.push_back({ yinFrames[f].f0Hz, std::max(w, 1.0e-4) });
        }
    }

    double baseF0 = 110.0;
    if (!voicedPitches.empty()) {
        std::sort(voicedPitches.begin(), voicedPitches.end(),
                  [](const WeightedPitch& a, const WeightedPitch& b) { return a.f0 < b.f0; });
        double totalWeight = 0.0;
        for (const auto& vp : voicedPitches) {
            totalWeight += vp.weight;
        }
        double accW = 0.0;
        for (const auto& vp : voicedPitches) {
            accW += vp.weight;
            if (accW >= 0.5 * totalWeight) {
                baseF0 = vp.f0;
                break;
            }
        }
    }
    result.detectedF0Hz = safeClamp(static_cast<float>(baseF0), 25.0f, 2400.0f, 110.0f);

    // Build continuous pitch curve in semitones relative to baseF0, filling unvoiced edges cleanly
    std::array<float, kNumCurvePoints> rawSemi {};
    std::array<bool, kNumCurvePoints> hasSemi {};
    for (size_t f = 0; f < kNumCurvePoints; ++f) {
        if (yinFrames[f].voiced) {
            rawSemi[f] = safeClamp(
                static_cast<float>(12.0 * std::log2(yinFrames[f].f0Hz / static_cast<double>(result.detectedF0Hz))),
                -24.0f, 24.0f, 0.0f);
            hasSemi[f] = true;
        }
    }

    // Fill unvoiced gaps via nearest voiced neighbor
    for (size_t f = 0; f < kNumCurvePoints; ++f) {
        if (!hasSemi[f]) {
            float fillVal = 0.0f;
            size_t bestDist = kNumCurvePoints + 1;
            for (size_t g = 0; g < kNumCurvePoints; ++g) {
                if (hasSemi[g]) {
                    const size_t dist = (f > g) ? (f - g) : (g - f);
                    if (dist < bestDist) {
                        bestDist = dist;
                        fillVal = rawSemi[g];
                    }
                }
            }
            rawSemi[f] = fillVal;
        }
    }

    // 3-point median filter removes single-frame octave glitches while preserving smooth pitch glides
    for (size_t f = 0; f < kNumCurvePoints; ++f) {
        const float a = rawSemi[(f > 0) ? (f - 1) : 0];
        const float b = rawSemi[f];
        const float c = rawSemi[(f + 1 < kNumCurvePoints) ? (f + 1) : (kNumCurvePoints - 1)];
        const float med = std::max(std::min(a, b), std::min(std::max(a, b), c));
        result.pitchCurveSemi[f] = safeClamp(med, -24.0f, 24.0f, 0.0f);
    }

    // ------------------------------------------------------------------------
    // Stage 5: 64-Frame Stereo 4096-pt 4-Term Blackman-Harris FFT Analysis
    // ------------------------------------------------------------------------
    std::vector<double> bhWin;
    double bhCoherentSum = 1.0;
    buildBlackmanHarrisWindow(bhWin, kFftSize, bhCoherentSum);
    const double magScale = 2.0 / bhCoherentSum; // exact single-sided sinusoid peak calibration
    const size_t numBins = kFftSize / 2u + 1u;
    const double binHz = sampleRate / static_cast<double>(kFftSize);

    std::vector<std::vector<double>> magFramesL(kNumSpectralFrames, std::vector<double>(numBins, 0.0));
    std::vector<std::vector<double>> magFramesR(kNumSpectralFrames, std::vector<double>(numBins, 0.0));
    std::vector<double> avgSpecPower(numBins, 0.0);

    std::vector<double> fftRe(kFftSize, 0.0);
    std::vector<double> fftIm(kFftSize, 0.0);

    double totalHarmPower = 0.0;
    double totalSpecPower = 0.0;
    const double specHop = static_cast<double>(len) / static_cast<double>(kNumSpectralFrames);

    for (size_t f = 0; f < kNumSpectralFrames; ++f) {
        const int64_t center = static_cast<int64_t>(std::llround((static_cast<double>(f) + 0.5) * specHop));
        const int64_t start = center - static_cast<int64_t>(kFftSize / 2u);

        // Left channel FFT
        for (size_t i = 0; i < kFftSize; ++i) {
            const int64_t idx = start + static_cast<int64_t>(i);
            const double s = (idx >= 0 && idx < static_cast<int64_t>(len))
                                 ? static_cast<double>(sigL[static_cast<size_t>(idx)])
                                 : 0.0;
            fftRe[i] = s * bhWin[i];
            fftIm[i] = 0.0;
        }
        radix2Fft(fftRe.data(), fftIm.data(), kFftSize, false);
        for (size_t b = 0; b < numBins; ++b) {
            magFramesL[f][b] = std::hypot(fftRe[b], fftIm[b]);
        }

        // Right channel FFT
        for (size_t i = 0; i < kFftSize; ++i) {
            const int64_t idx = start + static_cast<int64_t>(i);
            const double s = (idx >= 0 && idx < static_cast<int64_t>(len))
                                 ? static_cast<double>(sigR[static_cast<size_t>(idx)])
                                 : 0.0;
            fftRe[i] = s * bhWin[i];
            fftIm[i] = 0.0;
        }
        radix2Fft(fftRe.data(), fftIm.data(), kFftSize, false);
        for (size_t b = 0; b < numBins; ++b) {
            magFramesR[f][b] = std::hypot(fftRe[b], fftIm[b]);
        }

        // Accumulate harmonicity metric & average stereo power spectrum
        const double frameF0 = static_cast<double>(result.detectedF0Hz)
                             * std::pow(2.0, static_cast<double>(result.pitchCurveSemi[f]) / 12.0);
        const size_t minScoreBin = std::max<size_t>(1u, static_cast<size_t>(std::floor(0.5 * frameF0 / binHz)));
        const double frameWeight = static_cast<double>(result.ampCurve[f]) + 0.05;

        for (size_t b = 1; b < numBins; ++b) {
            const double pwr = 0.5 * (magFramesL[f][b] * magFramesL[f][b] + magFramesR[f][b] * magFramesR[f][b]);
            avgSpecPower[b] += pwr * frameWeight;
            if (b >= minScoreBin) {
                totalSpecPower += pwr;
            }
        }

        for (size_t k = 1; k <= 32; ++k) {
            const double targetBin = (static_cast<double>(k) * frameF0) / binHz;
            if (targetBin >= static_cast<double>(numBins - 2u)) {
                break;
            }
            const int bCenter = static_cast<int>(std::llround(targetBin));
            const int lo = std::max(1, bCenter - 2);
            const int hi = std::min(static_cast<int>(numBins) - 1, bCenter + 2);
            for (int b = lo; b <= hi; ++b) {
                const size_t ub = static_cast<size_t>(b);
                totalHarmPower += 0.5 * (magFramesL[f][ub] * magFramesL[f][ub]
                                       + magFramesR[f][ub] * magFramesR[f][ub]);
            }
        }
    }

    result.harmonicityScore = (totalSpecPower > 1.0e-12)
                                  ? safeClamp(static_cast<float>(totalHarmPower / totalSpecPower), 0.0f, 1.0f, 0.0f)
                                  : 0.0f;
    result.isModalMode = forceModalMode;

    if (!result.isModalMode) {
        // --------------------------------------------------------------------
        // Harmonic Mode: Track k * f0(t) for k = 1..64 independently on L & R
        // --------------------------------------------------------------------
        for (size_t f = 0; f < kNumSpectralFrames; ++f) {
            const double frameF0 = static_cast<double>(result.detectedF0Hz)
                                 * std::pow(2.0, static_cast<double>(result.pitchCurveSemi[f]) / 12.0);
            const int searchRad = std::clamp(static_cast<int>(std::floor(0.35 * frameF0 / binHz)), 1, 4);

            for (size_t k = 0; k < kNumBassPartials; ++k) {
                const double ratio = static_cast<double>(k + 1);
                const double fk = ratio * frameF0;
                result.freqRatio[f][k] = static_cast<float>(ratio);

                if (fk >= 0.48 * sampleRate || fk < 15.0) {
                    result.ampL[f][k] = 0.0f;
                    result.ampR[f][k] = 0.0f;
                    continue;
                }

                const double targetBin = fk / binHz;
                const double aL = samplePeakNearBin(magFramesL[f], targetBin, searchRad, numBins - 1u, magScale);
                const double aR = samplePeakNearBin(magFramesR[f], targetBin, searchRad, numBins - 1u, magScale);
                result.ampL[f][k] = flushDenormal(static_cast<float>(std::max(0.0, aL)));
                result.ampR[f][k] = flushDenormal(static_cast<float>(std::max(0.0, aR)));
            }
        }
        result.modalDecayRates.fill(2.0f);
    } else {
        // --------------------------------------------------------------------
        // Modal Mode: Top 64 Parabolic Peaks (spacing >= 18 Hz) + OLS Log-Decay
        // --------------------------------------------------------------------
        std::vector<double> avgMag(numBins, 0.0);
        for (size_t b = 1; b < numBins; ++b) {
            avgMag[b] = std::sqrt(std::max(0.0, avgSpecPower[b]));
        }

        struct CandidatePeak {
            size_t bin;
            double freqHz;
            double mag;
        };
        std::vector<CandidatePeak> candidates;
        candidates.reserve(256);

        const size_t minBin = std::max<size_t>(2u, static_cast<size_t>(std::ceil(25.0 / binHz)));
        const size_t maxBin = std::min<size_t>(numBins - 2u, static_cast<size_t>(std::floor(0.47 * sampleRate / binHz)));

        for (size_t b = minBin; b <= maxBin; ++b) {
            if (avgMag[b] > avgMag[b - 1] && avgMag[b] >= avgMag[b + 1] && avgMag[b] > 1.0e-7) {
                const auto peak = interpolateLogParabolicPeak(avgMag, b, numBins - 1u, 1.0);
                candidates.push_back({ b, peak.exactBin * binHz, peak.amplitude });
            }
        }

        std::sort(candidates.begin(), candidates.end(),
                  [](const CandidatePeak& a, const CandidatePeak& b) { return a.mag > b.mag; });

        std::vector<CandidatePeak> selected;
        selected.reserve(kNumBassPartials);
        for (const auto& c : candidates) {
            if (selected.size() >= kNumBassPartials) {
                break;
            }
            bool tooClose = false;
            for (const auto& s : selected) {
                if (std::abs(c.freqHz - s.freqHz) < static_cast<double>(kMinModalSpacingHz)) {
                    tooClose = true;
                    break;
                }
            }
            if (!tooClose) {
                selected.push_back(c);
            }
        }

        std::sort(selected.begin(), selected.end(),
                  [](const CandidatePeak& a, const CandidatePeak& b) { return a.freqHz < b.freqHz; });

        const double modalBaseHz = (!selected.empty() && selected[0].freqHz >= 20.0)
                                       ? selected[0].freqHz
                                       : static_cast<double>(result.detectedF0Hz);
        if (!selected.empty() && modalBaseHz >= 20.0 && modalBaseHz <= 4000.0) {
            result.detectedF0Hz = static_cast<float>(modalBaseHz);
        }

        const double dtFrame = (static_cast<double>(len) / sampleRate) / static_cast<double>(kNumSpectralFrames);

        for (size_t k = 0; k < kNumBassPartials; ++k) {
            if (k >= selected.size()) {
                result.modalDecayRates[k] = 6.0f;
                for (size_t f = 0; f < kNumSpectralFrames; ++f) {
                    result.freqRatio[f][k] = static_cast<float>(k + 1);
                    result.ampL[f][k] = 0.0f;
                    result.ampR[f][k] = 0.0f;
                }
                continue;
            }

            const double fk = selected[k].freqHz;
            const double targetBin = fk / binHz;
            const float ratio = safeClamp(static_cast<float>(fk / modalBaseHz), 0.25f, 128.0f, static_cast<float>(k + 1));

            std::array<double, kNumSpectralFrames> modeEnv {};
            size_t peakFrame = 0;
            double peakEnv = 0.0;

            for (size_t f = 0; f < kNumSpectralFrames; ++f) {
                const double aL = samplePeakNearBin(magFramesL[f], targetBin, 2, numBins - 1u, magScale);
                const double aR = samplePeakNearBin(magFramesR[f], targetBin, 2, numBins - 1u, magScale);
                result.freqRatio[f][k] = ratio;
                result.ampL[f][k] = flushDenormal(static_cast<float>(std::max(0.0, aL)));
                result.ampR[f][k] = flushDenormal(static_cast<float>(std::max(0.0, aR)));

                const double env = std::sqrt(0.5 * (aL * aL + aR * aR));
                modeEnv[f] = env;
                if (env > peakEnv) {
                    peakEnv = env;
                    peakFrame = f;
                }
            }

            // Multi-slice OLS log-decay regression: ln(A(t)) = c - alpha_k * t
            double sumT = 0.0;
            double sumY = 0.0;
            double sumTT = 0.0;
            double sumTY = 0.0;
            int count = 0;
            const double floorThresh = peakEnv * 0.015; // -36 dB below mode peak

            if (peakEnv > 1.0e-6) {
                for (size_t f = peakFrame; f < kNumSpectralFrames; ++f) {
                    if (modeEnv[f] < floorThresh) {
                        if (count >= 3) {
                            break;
                        }
                        continue;
                    }
                    const double t = static_cast<double>(f - peakFrame) * dtFrame;
                    const double y = std::log(modeEnv[f]);
                    sumT += t;
                    sumY += y;
                    sumTT += t * t;
                    sumTY += t * y;
                    ++count;
                }
            }

            float decayRate = 4.0f;
            if (count >= 3) {
                const double nD = static_cast<double>(count);
                const double denom = nD * sumTT - sumT * sumT;
                if (denom > 1.0e-10) {
                    const double slope = (nD * sumTY - sumT * sumY) / denom;
                    decayRate = safeClamp(static_cast<float>(-slope), 0.1f, 80.0f, 4.0f);
                }
            }
            result.modalDecayRates[k] = decayRate;
        }
    }

    result.sourceSampleRate = sampleRate;
    result.valid = true;
    copySampleName(result.sampleName, (nameHint != nullptr && nameHint[0] != '\0') ? nameHint : "Analyzed Sample");

    if (outRaw != nullptr) {
        const size_t rawOutFrames = std::min(static_cast<size_t>(rawLen), kMaxRawSampleFrames);
        if (rawOutFrames >= 32 && rawPeak > 1.0e-6f) {
            const float activeThresh = 0.02f * rawPeak;
            double activeSumSq = 0.0;
            size_t activeCount = 0;
            float slicePeak = 0.0f;
            for (size_t i = 0; i < rawOutFrames; ++i) {
                const float l = cleanL[i];
                const float r = cleanR[i];
                const float pk = std::max(std::abs(l), std::abs(r));
                slicePeak = std::max(slicePeak, pk);
                if (pk >= activeThresh) {
                    activeSumSq += 0.5 * (static_cast<double>(l) * l + static_cast<double>(r) * r);
                    ++activeCount;
                }
            }

            const float effPeak = std::max(slicePeak, 1.0e-6f);
            constexpr float kTargetRawRms = 0.28f; // ~ -11 dBFS body loudness parity with Synth FX
            const float baseGain = 0.89f / effPeak;
            const float activeRms = (activeCount > 0)
                                        ? static_cast<float>(std::sqrt(activeSumSq / static_cast<double>(activeCount)))
                                        : 0.0f;
            const float rmsGain = (activeRms > 1.0e-4f) ? (kTargetRawRms / activeRms) : baseGain;
            const float rawGain = std::clamp(rmsGain, baseGain, baseGain * 3.2f);

            outRaw->sampleRate   = sampleRate;
            outRaw->numFrames    = static_cast<int>(rawOutFrames);
            outRaw->detectedF0Hz = result.detectedF0Hz;
            outRaw->left.resize(rawOutFrames);
            outRaw->right.resize(rawOutFrames);

            if (effPeak * rawGain <= 0.895f) {
                // Bit-linear path for dense/sine signals (0 distortion, preserves -100+ dB THD)
                for (size_t i = 0; i < rawOutFrames; ++i) {
                    outRaw->left[i]  = flushDenormal(cleanL[i] * rawGain);
                    outRaw->right[i] = flushDenormal(cleanR[i] * rawGain);
                }
            } else {
                // Transparent C1 soft-knee peak guard above 0.86f (strictly <= 0.95f) for high-crest recordings
                auto softPeakGuard = [](float x) noexcept -> float {
                    const float ax = std::abs(x);
                    if (ax <= 0.86f) {
                        return flushDenormal(x);
                    }
                    const float sgn = (x >= 0.0f) ? 1.0f : -1.0f;
                    return flushDenormal(sgn * (0.86f + 0.09f * std::tanh((ax - 0.86f) / 0.09f)));
                };
                for (size_t i = 0; i < rawOutFrames; ++i) {
                    outRaw->left[i]  = softPeakGuard(cleanL[i] * rawGain);
                    outRaw->right[i] = softPeakGuard(cleanR[i] * rawGain);
                }
            }
            outRaw->valid = true;
        } else {
            outRaw->clear();
        }
    }

    return result;
}

SpectralSampleData SampleAnalyzer::analyzeAudioFile(const juce::File& file,
                                                    bool forceModalMode,
                                                    float transientMs,
                                                    float trimStart,
                                                    float trimEnd,
                                                    float* outDurationSec,
                                                    RawSampleBuffer* outRaw) {
    SpectralSampleData empty;
    empty.clear();
    if (outDurationSec != nullptr) {
        *outDurationSec = 0.0f;
    }
    if (outRaw != nullptr) {
        outRaw->clear();
    }
    if (!file.existsAsFile()) {
        return empty;
    }

    juce::AudioFormatManager formatManager;
    formatManager.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(file));
    return decodeAndAnalyzeReader(
        std::move(reader), file.getFileNameWithoutExtension(),
        forceModalMode, transientMs, trimStart, trimEnd, outDurationSec, outRaw);
}

SpectralSampleData SampleAnalyzer::analyzeAudioMemory(const void* data,
                                                      size_t numBytes,
                                                      const juce::String& nameHint,
                                                      bool forceModalMode,
                                                      float transientMs,
                                                      float trimStart,
                                                      float trimEnd,
                                                      float* outDurationSec,
                                                      RawSampleBuffer* outRaw) {
    SpectralSampleData empty;
    empty.clear();
    if (outDurationSec != nullptr) {
        *outDurationSec = 0.0f;
    }
    if (outRaw != nullptr) {
        outRaw->clear();
    }
    if (data == nullptr || numBytes < 16) {
        return empty;
    }

    juce::AudioFormatManager formatManager;
    formatManager.registerBasicFormats();
    auto memStream = std::make_unique<juce::MemoryInputStream>(data, numBytes, false);
    std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(std::move(memStream)));
    return decodeAndAnalyzeReader(
        std::move(reader), nameHint, forceModalMode, transientMs, trimStart, trimEnd, outDurationSec, outRaw);
}

// ============================================================================
// AsyncSampleLoader Implementation
// ============================================================================
AsyncSampleLoader::AsyncSampleLoader()
    : juce::Thread("Hx64SampleAnalyzerThread") {
    for (auto& c : mSlotCompletions) {
        c.store(0, std::memory_order_relaxed);
    }
    for (auto& d : mSlotDurationsSec) {
        d.store(0.0f, std::memory_order_relaxed);
    }
    startThread(juce::Thread::Priority::normal);
}

AsyncSampleLoader::~AsyncSampleLoader() {
    stopLoader();
}

void AsyncSampleLoader::stopLoader() {
    signalThreadShouldExit();
    notify();
    if (isThreadRunning()) {
        stopThread(3000);
    }
}

void AsyncSampleLoader::clearSlotMeta(int slotIndex) {
    if (slotIndex < 0 || slotIndex >= static_cast<int>(kNumSampleSlots)) {
        return;
    }
    const size_t idx = static_cast<size_t>(slotIndex);
    {
        const std::lock_guard<std::mutex> lock(mMetaMutex);
        mSlotErrors[idx].clear();
    }
    mSlotDurationsSec[idx].store(0.0f, std::memory_order_release);
}

juce::String AsyncSampleLoader::getSlotLastError(int slotIndex) const {
    if (slotIndex < 0 || slotIndex >= static_cast<int>(kNumSampleSlots)) {
        return {};
    }
    const std::lock_guard<std::mutex> lock(mMetaMutex);
    return mSlotErrors[static_cast<size_t>(slotIndex)];
}

float AsyncSampleLoader::getSlotDurationSec(int slotIndex) const noexcept {
    if (slotIndex < 0 || slotIndex >= static_cast<int>(kNumSampleSlots)) {
        return 0.0f;
    }
    return mSlotDurationsSec[static_cast<size_t>(slotIndex)].load(std::memory_order_acquire);
}

bool AsyncSampleLoader::pushRequest(Request&& req) {
    if (req.targetSlot == nullptr) {
        return false;
    }
    const size_t slotIdx = static_cast<size_t>(std::clamp(req.slotIndex, 0, static_cast<int>(kNumSampleSlots) - 1));
    {
        const std::lock_guard<std::mutex> metaLock(mMetaMutex);
        mSlotErrors[slotIdx].clear();
    }
    {
        const std::lock_guard<std::mutex> lock(mQueueMutex);
        // If queue is full, drop oldest superseded request for the same slot (or oldest overall)
        if (mQueue.size() >= kMaxPendingRequests) {
            auto it = std::find_if(mQueue.begin(), mQueue.end(),
                                   [&](const Request& existing) { return existing.slotIndex == req.slotIndex; });
            if (it != mQueue.end()) {
                mQueue.erase(it);
            } else {
                mQueue.pop_front();
            }
        }
        mQueue.push_back(std::move(req));
    }
    mBusy.store(true, std::memory_order_release);
    notify();
    return true;
}

bool AsyncSampleLoader::enqueueFile(int slotIndex,
                                    LockFreeSampleSlot* targetSlot,
                                    const juce::File& file,
                                    bool forceModalMode,
                                    float transientMs,
                                    float trimStart,
                                    float trimEnd,
                                    LockFreeRawSampleSlot* targetRawSlot) {
    if (targetSlot == nullptr || !file.existsAsFile()) {
        return false;
    }
    Request req;
    req.slotIndex      = std::clamp(slotIndex, 0, static_cast<int>(kNumSampleSlots) - 1);
    req.targetSlot     = targetSlot;
    req.targetRawSlot  = targetRawSlot;
    req.isMemory       = false;
    req.forceModalMode = forceModalMode;
    req.transientMs    = transientMs;
    req.trimStart      = trimStart;
    req.trimEnd        = trimEnd;
    req.file           = file;
    req.nameHint       = file.getFileNameWithoutExtension();
    return pushRequest(std::move(req));
}

bool AsyncSampleLoader::enqueueMemory(int slotIndex,
                                      LockFreeSampleSlot* targetSlot,
                                      const void* data,
                                      size_t numBytes,
                                      const juce::String& nameHint,
                                      bool forceModalMode,
                                      float transientMs,
                                      float trimStart,
                                      float trimEnd,
                                      LockFreeRawSampleSlot* targetRawSlot) {
    if (targetSlot == nullptr || data == nullptr || numBytes < 16) {
        return false;
    }
    Request req;
    req.slotIndex      = std::clamp(slotIndex, 0, static_cast<int>(kNumSampleSlots) - 1);
    req.targetSlot     = targetSlot;
    req.targetRawSlot  = targetRawSlot;
    req.isMemory       = true;
    req.forceModalMode = forceModalMode;
    req.transientMs    = transientMs;
    req.trimStart      = trimStart;
    req.trimEnd        = trimEnd;
    req.nameHint       = nameHint;
    const auto* bytes  = static_cast<const uint8_t*>(data);
    req.memoryBytes.assign(bytes, bytes + numBytes);
    return pushRequest(std::move(req));
}

void AsyncSampleLoader::run() {
    while (!threadShouldExit()) {
        Request req;
        bool hasReq = false;
        {
            const std::lock_guard<std::mutex> lock(mQueueMutex);
            if (!mQueue.empty()) {
                req = std::move(mQueue.front());
                mQueue.pop_front();
                hasReq = true;
            }
        }

        if (!hasReq) {
            mBusy.store(false, std::memory_order_release);
            wait(250);
            continue;
        }

        mBusy.store(true, std::memory_order_release);
        float durationSec = 0.0f;
        RawSampleBuffer rawBuf;
        RawSampleBuffer* rawPtr = (req.targetRawSlot != nullptr) ? &rawBuf : nullptr;
        SpectralSampleData analyzed;
        if (req.isMemory) {
            analyzed = SampleAnalyzer::analyzeAudioMemory(
                req.memoryBytes.data(), req.memoryBytes.size(), req.nameHint,
                req.forceModalMode, req.transientMs, req.trimStart, req.trimEnd, &durationSec, rawPtr);
        } else {
            analyzed = SampleAnalyzer::analyzeAudioFile(
                req.file, req.forceModalMode, req.transientMs, req.trimStart, req.trimEnd, &durationSec, rawPtr);
        }

        if (!threadShouldExit() && req.targetSlot != nullptr) {
            const size_t idx = static_cast<size_t>(std::clamp(req.slotIndex, 0, static_cast<int>(kNumSampleSlots) - 1));
            if (analyzed.valid) {
                {
                    const std::lock_guard<std::mutex> lock(mMetaMutex);
                    mSlotErrors[idx].clear();
                }
                mSlotDurationsSec[idx].store(durationSec, std::memory_order_release);
                if (req.targetRawSlot != nullptr && rawBuf.valid) {
                    req.targetRawSlot->publish(std::move(rawBuf));
                }
                req.targetSlot->publish(analyzed);
            } else {
                const std::lock_guard<std::mutex> lock(mMetaMutex);
                mSlotErrors[idx] = "Unsupported or empty audio file (use WAV/FLAC/MP3/AIFF/OGG)";
            }
            // Always bump completion counters so the UI refreshes status or displays decode errors
            mSlotCompletions[idx].fetch_add(1, std::memory_order_release);
            mTotalCompletions.fetch_add(1, std::memory_order_release);
        }
    }
    mBusy.store(false, std::memory_order_release);
}

} // namespace braun::hx64
