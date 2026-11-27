// ============================================================================
// BRAUN HX-64 Tier 1 & Tier 2 Independent Opaque-Box DSP Verification Suite
// ============================================================================
#include "AdditivePartialBank64.h"
#include "BassEngine.h"
#include "DspMath.h"
#include "GrimeFxChain.h"
#include "GrooveSequencer.h"
#include "Hx64Engine.h"
#include "Hx64Types.h"
#include "LorenzAttractor.h"
#include "ModalManifolds.h"
#include "PercEngine.h"
#include "SampleAnalyzer.h"
#include "SpectralFilters.h"
#include "WobbleMseg.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <memory>
#include <numeric>
#include <set>
#include <string>
#include <vector>

using namespace braun::hx64;

namespace {

int gPassed = 0;
int gFailed = 0;

void check(bool cond, const std::string& name, const std::string& detail = "") {
    if (cond) {
        ++gPassed;
        std::cout << "[PASS] " << name;
        if (!detail.empty()) {
            std::cout << " (" << detail << ")";
        }
        std::cout << "\n";
    } else {
        ++gFailed;
        std::cerr << "[FAIL] " << name;
        if (!detail.empty()) {
            std::cerr << " (" << detail << ")";
        }
        std::cerr << "\n";
    }
}

// ============================================================================
// Self-contained Double-Precision Radix-2 FFT & Spectral Measurement Helpers
// ============================================================================
void fftRadix2(std::vector<double>& re, std::vector<double>& im, bool inverse = false) {
    const size_t n = re.size();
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
        const double ang = sign * kTwoPiDouble / static_cast<double>(len);
        const double wLenRe = std::cos(ang);
        const double wLenIm = std::sin(ang);
        const size_t half = len >> 1;

        for (size_t i = 0; i < n; i += len) {
            double wRe = 1.0;
            double wIm = 0.0;
            for (size_t k = 0; k < half; ++k) {
                const size_t u = i + k;
                const size_t v = u + half;
                const double uRe = re[u], uIm = im[u];
                const double vRe = re[v] * wRe - im[v] * wIm;
                const double vIm = re[v] * wIm + im[v] * wRe;
                re[u] = uRe + vRe;
                im[u] = uIm + vIm;
                re[v] = uRe - vRe;
                im[v] = uIm - vIm;
                const double nextRe = wRe * wLenRe - wIm * wLenIm;
                wIm = wRe * wLenIm + wIm * wLenRe;
                wRe = nextRe;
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

std::vector<double> computeBhSpectrumMag(const std::vector<float>& sig, size_t offset, size_t fftN) {
    std::vector<double> re(fftN, 0.0), im(fftN, 0.0);
    double winSum = 0.0;
    for (size_t i = 0; i < fftN; ++i) {
        const double ph = kTwoPiDouble * static_cast<double>(i) / static_cast<double>(fftN);
        const double w = 0.35875 - 0.48829 * std::cos(ph) + 0.14128 * std::cos(2.0 * ph) - 0.01168 * std::cos(3.0 * ph);
        winSum += w;
        const double s = (offset + i < sig.size()) ? static_cast<double>(sig[offset + i]) : 0.0;
        re[i] = s * w;
    }
    fftRadix2(re, im, false);
    const double scale = 2.0 / winSum;
    std::vector<double> mag(fftN / 2 + 1, 0.0);
    for (size_t b = 0; b <= fftN / 2; ++b) {
        mag[b] = std::hypot(re[b], im[b]) * scale;
    }
    return mag;
}

double peakMagNearFreq(const std::vector<double>& mag, double freqHz, double sampleRate, size_t fftN, int radius = 3) {
    const double bin = freqHz * static_cast<double>(fftN) / sampleRate;
    const int c = static_cast<int>(std::llround(bin));
    const int lo = std::max(1, c - radius);
    const int hi = std::min(static_cast<int>(mag.size()) - 2, c + radius);
    int bestBin = lo;
    double best = 0.0;
    for (int b = lo; b <= hi; ++b) {
        if (mag[static_cast<size_t>(b)] > best) {
            best = mag[static_cast<size_t>(b)];
            bestBin = b;
        }
    }
    // Log-parabolic interpolation eliminates Blackman-Harris half-bin scalloping loss (< 0.05 dB bias)
    if (bestBin > 1 && bestBin + 1 < static_cast<int>(mag.size()) && best > 1e-12
        && mag[static_cast<size_t>(bestBin)] >= mag[static_cast<size_t>(bestBin - 1)]
        && mag[static_cast<size_t>(bestBin)] >= mag[static_cast<size_t>(bestBin + 1)]) {
        const double ym1 = std::log(std::max(mag[static_cast<size_t>(bestBin - 1)], 1e-15));
        const double y0  = std::log(best);
        const double yp1 = std::log(std::max(mag[static_cast<size_t>(bestBin + 1)], 1e-15));
        const double denom = ym1 - 2.0 * y0 + yp1;
        if (denom < -1e-12) {
            const double delta = std::clamp(0.5 * (ym1 - yp1) / denom, -0.5, 0.5);
            return std::exp(y0 - 0.25 * (ym1 - yp1) * delta);
        }
    }
    return best;
}

double dominantFreqHz(const std::vector<float>& sig, size_t offset, size_t fftN, double sampleRate,
                      double minHz = 20.0, double maxHz = 20000.0) {
    const auto mag = computeBhSpectrumMag(sig, offset, fftN);
    const size_t lo = std::max<size_t>(1, static_cast<size_t>(std::floor(minHz * static_cast<double>(fftN) / sampleRate)));
    const size_t hi = std::min(mag.size() - 2, static_cast<size_t>(std::ceil(maxHz * static_cast<double>(fftN) / sampleRate)));
    size_t bestBin = lo;
    double bestVal = -1.0;
    for (size_t b = lo; b <= hi; ++b) {
        if (mag[b] > bestVal) {
            bestVal = mag[b];
            bestBin = b;
        }
    }
    // Log-parabolic refinement
    double exactBin = static_cast<double>(bestBin);
    if (bestBin > 1 && bestBin + 1 < mag.size() && mag[bestBin] > 1e-12) {
        const double ym1 = std::log(std::max(mag[bestBin - 1], 1e-15));
        const double y0  = std::log(mag[bestBin]);
        const double yp1 = std::log(std::max(mag[bestBin + 1], 1e-15));
        const double denom = ym1 - 2.0 * y0 + yp1;
        if (denom < -1e-12) {
            exactBin += std::clamp(0.5 * (ym1 - yp1) / denom, -0.5, 0.5);
        }
    }
    return exactBin * sampleRate / static_cast<double>(fftN);
}

double pearsonCorr(const std::vector<float>& a, const std::vector<float>& b, size_t start, size_t end) {
    double sumAB = 0.0, sumAA = 0.0, sumBB = 0.0;
    for (size_t i = start; i < end; ++i) {
        const double x = static_cast<double>(a[i]);
        const double y = static_cast<double>(b[i]);
        sumAB += x * y;
        sumAA += x * x;
        sumBB += y * y;
    }
    const double denom = std::sqrt(sumAA * sumBB);
    return (denom > 1e-12) ? (sumAB / denom) : 0.0;
}

double rmsInRange(const std::vector<float>& v, size_t start, size_t end) {
    double acc = 0.0;
    for (size_t i = start; i < end; ++i) {
        acc += static_cast<double>(v[i]) * static_cast<double>(v[i]);
    }
    return std::sqrt(acc / static_cast<double>(std::max<size_t>(1, end - start)));
}

double bandEnergy(const std::vector<double>& mag, double loHz, double hiHz, double sampleRate, size_t fftN) {
    const size_t bLo = std::max<size_t>(1, static_cast<size_t>(std::floor(loHz * static_cast<double>(fftN) / sampleRate)));
    const size_t bHi = std::min(mag.size() - 1, static_cast<size_t>(std::ceil(hiHz * static_cast<double>(fftN) / sampleRate)));
    double e = 0.0;
    for (size_t b = bLo; b <= bHi; ++b) {
        e += mag[b] * mag[b];
    }
    return e;
}

std::string fmt(double v, int prec = 4) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", prec, v);
    return std::string(buf);
}

// ============================================================================
// T01: AlignedSinLut Accuracy & THD + 64-Partial Harmonic Accuracy
// ============================================================================
void testLutAndHarmonics() {
    double maxErrNorm = 0.0;
    double maxErrUnit = 0.0;
    double maxErrCos  = 0.0;
    for (int i = 0; i < 65536; ++i) {
        const double p = static_cast<double>(i) / 65536.0;
        const float pf = static_cast<float>(p);
        const double exactSin = std::sin(kTwoPiDouble * p);
        const double exactCos = std::cos(kTwoPiDouble * p);
        maxErrNorm = std::max(maxErrNorm, std::abs(static_cast<double>(AlignedSinLut::sinNorm(pf)) - exactSin));
        maxErrUnit = std::max(maxErrUnit, std::abs(static_cast<double>(AlignedSinLut::sinNormUnit(pf)) - exactSin));
        maxErrCos  = std::max(maxErrCos,  std::abs(static_cast<double>(AlignedSinLut::cosNorm(pf)) - exactCos));
    }
    check(maxErrNorm < 1.0e-6 && maxErrUnit < 1.0e-6 && maxErrCos < 1.0e-6,
          "T01a: AlignedSinLut pointwise accuracy < 1e-6",
          "sinNorm=" + fmt(maxErrNorm, 8) + ", sinUnit=" + fmt(maxErrUnit, 8) + ", cos=" + fmt(maxErrCos, 8));

    // Measure AlignedSinLut THD via coherent 16384-pt DFT (prime bin 341 -> ~999.02 Hz @ 48 kHz)
    constexpr size_t kN = 16384;
    constexpr size_t kBin = 341;
    std::vector<double> re(kN, 0.0), im(kN, 0.0);
    for (size_t n = 0; n < kN; ++n) {
        const double ph = std::fmod(static_cast<double>(n * kBin) / static_cast<double>(kN), 1.0);
        re[n] = static_cast<double>(AlignedSinLut::sinNormUnit(static_cast<float>(ph)));
    }
    fftRadix2(re, im, false);
    const double fundPwr = re[kBin] * re[kBin] + im[kBin] * im[kBin];
    double distPwr = 0.0;
    for (size_t b = 1; b < kN / 2; ++b) {
        if (b != kBin) {
            distPwr += re[b] * re[b] + im[b] * im[b];
        }
    }
    const double thdDb = 10.0 * std::log10(std::max(distPwr, 1e-30) / std::max(fundPwr, 1e-30));
    check(thdDb < -115.0,
          "T01b: AlignedSinLut coherent THD < -115 dB",
          "THD=" + fmt(thdDb, 2) + " dB");

    // 64-Partial Harmonic Accuracy (Saw & Square via AdditivePartialBank64)
    constexpr double kSr = 48000.0;
    constexpr float kF0 = 120.0f; // 64 * 120 = 7680 Hz (all 64 partials cleanly below Nyquist!)
    AdditivePartialBank64 bank;
    bank.prepare(kSr);

    std::array<float, kNumBassPartials> ratios {};
    std::array<float, kNumBassPartials> sawAmp {};
    std::array<float, kNumBassPartials> sqAmp {};
    for (size_t k = 0; k < kNumBassPartials; ++k) {
        ratios[k] = static_cast<float>(k + 1);
        sawAmp[k] = 1.0f / static_cast<float>(k + 1);
        sqAmp[k]  = ((k & 1u) == 0u) ? (1.0f / static_cast<float>(k + 1)) : 0.0f;
    }

    PartialBankConfig cfg {};
    cfg.fundamentalHz    = kF0;
    cfg.subLockEnable    = true;
    cfg.subLevel         = 0.70f;
    cfg.subOctave        = SubOctaveMode::SameOctave;
    cfg.enableSubOsc     = false; // raw partial accuracy check
    cfg.stereoSpreadMode = StereoSpreadMode::Mono;
    cfg.stereoWidth      = 0.0f;
    cfg.partialDetune    = 0.0f;

    constexpr size_t kTotal = 24576;
    std::vector<float> sawL(kTotal, 0.0f), sawR(kTotal, 0.0f);
    for (size_t pos = 0; pos < kTotal; pos += 16) {
        bank.updateSubBlock(ratios.data(), sawAmp.data(), sawAmp.data(), cfg, 16);
        bank.renderSubBlock(sawL.data() + pos, sawR.data() + pos, 16);
    }

    const auto magSaw = computeBhSpectrumMag(sawL, 4096, 16384);
    const double a1 = peakMagNearFreq(magSaw, kF0, kSr, 16384, 2);
    double maxSawRatioErrDb = 0.0;
    for (int h = 1; h <= 64; ++h) {
        const double expected = a1 / static_cast<double>(h);
        const double measured = peakMagNearFreq(magSaw, kF0 * h, kSr, 16384, 2);
        const double errDb = std::abs(20.0 * std::log10(std::max(measured, 1e-12) / std::max(expected, 1e-12)));
        maxSawRatioErrDb = std::max(maxSawRatioErrDb, errDb);
    }
    check(maxSawRatioErrDb < 0.35,
          "T01c: 64-partial Saw harmonic amplitudes match 1/k across k=1..64 (< 0.35 dB)",
          "maxErr=" + fmt(maxSawRatioErrDb, 4) + " dB");

    // Verify Square wave suppresses all 32 even harmonics
    bank.reset();
    std::vector<float> sqL(kTotal, 0.0f), sqR(kTotal, 0.0f);
    for (size_t pos = 0; pos < kTotal; pos += 16) {
        bank.updateSubBlock(ratios.data(), sqAmp.data(), sqAmp.data(), cfg, 16);
        bank.renderSubBlock(sqL.data() + pos, sqR.data() + pos, 16);
    }
    const auto magSq = computeBhSpectrumMag(sqL, 4096, 16384);
    const double sqFund = peakMagNearFreq(magSq, kF0, kSr, 16384, 2);
    double maxEvenDb = -200.0;
    for (int h = 2; h <= 64; h += 2) {
        const double m = peakMagNearFreq(magSq, kF0 * h, kSr, 16384, 2);
        maxEvenDb = std::max(maxEvenDb, 20.0 * std::log10(std::max(m, 1e-12) / std::max(sqFund, 1e-12)));
    }
    check(maxEvenDb < -75.0,
          "T01d: 64-partial Square wave suppresses all even harmonics (< -75 dBc)",
          "worstEven=" + fmt(maxEvenDb, 2) + " dBc");
}

// ============================================================================
// T02: Mono-Locked Sub Phase Coherence vs Wide Upper Partials
// ============================================================================
void testMonoLockedSubCoherence() {
    constexpr double kSr = 48000.0;
    constexpr int kBlock = 256;
    constexpr int kNumBlocks = 96; // 24576 samples (~0.51 s)
    constexpr size_t kTotal = static_cast<size_t>(kBlock * kNumBlocks);

    struct ModeCase {
        StereoSpreadMode mode;
        const char* name;
        bool requireWideDecorrelation;
    };
    const std::array<ModeCase, 3> cases {{
        { StereoSpreadMode::GoldenAngle, "GoldenAngle", true },
        { StereoSpreadMode::OddEven,     "OddEven",     true },
        { StereoSpreadMode::ReeseDetune, "ReeseDetune", true }
    }};

    for (const auto& mc : cases) {
        BassEngine engine;
        engine.prepare(kSr, kBlock);

        Hx64Parameters p {};
        p.powerState       = true;
        p.bassLevel        = 0.90f;
        p.bassVoiceMode    = BassVoiceMode::MonoLegato;
        p.bassChordMode    = BassChordMode::Single;
        p.baseSpectrum     = BaseSpectrumType::Saw;
        p.subLockEnable    = true;
        p.subLevel         = 0.85f;
        p.subOctave        = SubOctaveMode::SameOctave;
        p.stereoSpreadMode = mc.mode;
        p.stereoWidth      = 1.0f;
        p.partialDetune    = 0.55f;
        p.specFilterMode   = SpectralFilterMode::LP24;
        p.specCutoff       = 18000.0f;
        p.specResonance    = 0.0f;
        p.transientMix     = 0.0f;
        p.bassAttack       = 0.002f;
        p.bassSustain      = 1.0f;

        engine.setVoiceAndChordMode(p.bassVoiceMode, p.bassChordMode);
        engine.noteOn(33, 1.0f, false); // A1 = 55 Hz

        std::vector<float> bufL(kTotal, 0.0f), bufR(kTotal, 0.0f);
        BassModInputs mod {};
        for (int b = 0; b < kNumBlocks; ++b) {
            engine.processBlock(bufL.data() + b * kBlock, bufR.data() + b * kBlock, kBlock, p, mod, nullptr, nullptr);
        }

        // Split below 100 Hz (sub) and above 220 Hz (upper partials) using phase-coherent LR4 crossovers
        LinkwitzRiley4Crossover subSplitL, subSplitR, hiSplitL, hiSplitR;
        subSplitL.prepare(kSr, 100.0);
        subSplitR.prepare(kSr, 100.0);
        hiSplitL.prepare(kSr, 220.0);
        hiSplitR.prepare(kSr, 220.0);

        std::vector<float> subL(kTotal), subR(kTotal), hiL(kTotal), hiR(kTotal);
        for (size_t i = 0; i < kTotal; ++i) {
            float dummyHiL = 0.0f, dummyHiR = 0.0f, dummyLoL = 0.0f, dummyLoR = 0.0f;
            subSplitL.split(bufL[i], subL[i], dummyHiL);
            subSplitR.split(bufR[i], subR[i], dummyHiR);
            hiSplitL.split(bufL[i], dummyLoL, hiL[i]);
            hiSplitR.split(bufR[i], dummyLoR, hiR[i]);
        }

        const double rSub = pearsonCorr(subL, subR, 4096, kTotal);
        const double rHi  = pearsonCorr(hiL, hiR, 4096, kTotal);

        const bool okSub = (rSub > 0.995);
        const bool okHi  = (!mc.requireWideDecorrelation || rHi < 0.65);
        check(okSub && okHi,
              std::string("T02: Mono-locked sub coherence vs wide highs [") + mc.name + "]",
              "r_sub=" + fmt(rSub, 6) + " (>0.995), r_hi=" + fmt(rHi, 4) + " (<0.65)");
    }

    // Also verify SubMinusOne (-1 oct dedicated pure sine sub @ 27.5 Hz for A1 55 Hz)
    {
        BassEngine engine;
        engine.prepare(kSr, kBlock);
        Hx64Parameters p {};
        p.baseSpectrum     = BaseSpectrumType::Saw;
        p.subLockEnable    = true;
        p.subLevel         = 1.0f;
        p.subOctave        = SubOctaveMode::SubMinusOne;
        p.stereoSpreadMode = StereoSpreadMode::OddEven;
        p.stereoWidth      = 1.0f;
        p.specCutoff       = 18000.0f;
        p.specResonance    = 0.0f;
        p.transientMix     = 0.0f;
        p.bassAttack       = 0.002f;
        engine.noteOn(33, 1.0f, false); // 55 Hz -> -1 oct = 27.5 Hz
        std::vector<float> bufL(kTotal, 0.0f), bufR(kTotal, 0.0f);
        BassModInputs mod {};
        for (int b = 0; b < kNumBlocks; ++b) {
            engine.processBlock(bufL.data() + b * kBlock, bufR.data() + b * kBlock, kBlock, p, mod, nullptr, nullptr);
        }
        const auto magL = computeBhSpectrumMag(bufL, 4096, 16384);
        const auto magR = computeBhSpectrumMag(bufR, 4096, 16384);
        const double sub27L = peakMagNearFreq(magL, 27.5, kSr, 16384, 2);
        const double sub27R = peakMagNearFreq(magR, 27.5, kSr, 16384, 2);
        const double balanceDb = std::abs(20.0 * std::log10(std::max(sub27L, 1e-12) / std::max(sub27R, 1e-12)));
        check(sub27L > 0.08 && balanceDb < 0.05,
              "T02d: SubMinusOne (-1 oct) pure mono sub present at 27.5 Hz",
              "magL=" + fmt(sub27L, 4) + ", L/R diff=" + fmt(balanceDb, 4) + " dB");
    }
}

// ============================================================================
// T03: Nyquist Alias Rejection at C7 (2093 Hz @ 48 kHz) > 75 dB
// ============================================================================
void testNyquistAliasRejection() {
    constexpr double kSr = 48000.0;
    constexpr int kBlock = 256;
    constexpr size_t kFftN = 32768;
    constexpr size_t kSkip = 4096;
    constexpr size_t kTotal = kSkip + kFftN;

    BassEngine engine;
    engine.prepare(kSr, kBlock);

    Hx64Parameters p {};
    p.powerState       = true;
    p.bassLevel        = 0.90f;
    p.baseSpectrum     = BaseSpectrumType::Saw;
    p.subLockEnable    = true;
    p.subLevel         = 0.70f;
    p.stereoSpreadMode = StereoSpreadMode::Mono;
    p.stereoWidth      = 0.0f;
    p.partialDetune    = 0.0f;
    p.specFilterMode   = SpectralFilterMode::LP24;
    p.specCutoff       = 20000.0f;
    p.specResonance    = 0.0f;
    p.transientMix     = 0.0f;
    p.bassAttack       = 0.002f;
    p.bassSustain      = 1.0f;

    engine.noteOn(96, 1.0f, false); // C7 = 2093.0045 Hz
    std::vector<float> bufL(kTotal, 0.0f), bufR(kTotal, 0.0f);
    BassModInputs mod {};
    for (size_t pos = 0; pos < kTotal; pos += static_cast<size_t>(kBlock)) {
        const int n = static_cast<int>(std::min<size_t>(kBlock, kTotal - pos));
        engine.processBlock(bufL.data() + pos, bufR.data() + pos, n, p, mod, nullptr, nullptr);
    }

    const double f0 = static_cast<double>(midiNoteToHz(96.0f)); // 2093.0045 Hz
    const auto mag = computeBhSpectrumMag(bufL, kSkip, kFftN);
    const double fundMag = peakMagNearFreq(mag, f0, kSr, kFftN, 4);

    // Mask out legitimate harmonics k*f0 < Nyquist (k = 1..11) with ±6 bin Blackman-Harris main lobe guard
    std::vector<uint8_t> isHarmBin(mag.size(), 0u);
    for (int k = 1; k * f0 < 0.5 * kSr; ++k) {
        const int c = static_cast<int>(std::llround(k * f0 * static_cast<double>(kFftN) / kSr));
        for (int b = std::max(0, c - 6); b <= std::min(static_cast<int>(mag.size()) - 1, c + 6); ++b) {
            isHarmBin[static_cast<size_t>(b)] = 1u;
        }
    }

    double maxAliasMag = 0.0;
    size_t worstBin = 0;
    for (size_t b = 10; b < mag.size() - 4; ++b) {
        if (!isHarmBin[b] && mag[b] > maxAliasMag) {
            maxAliasMag = mag[b];
            worstBin = b;
        }
    }

    const double aliasRejDb = 20.0 * std::log10(std::max(fundMag, 1e-12) / std::max(maxAliasMag, 1e-12));
    const double worstHz = static_cast<double>(worstBin) * kSr / static_cast<double>(kFftN);
    check(aliasRejDb > 75.0,
          "T03a: C7 (2093 Hz @ 48 kHz) Nyquist alias rejection strictly > 75 dB",
          "rejection=" + fmt(aliasRejDb, 2) + " dB, worstSpur@" + fmt(worstHz, 1) + " Hz");

    // Also test Spectral FM anti-alias rolloff at C7
    engine.reset();
    p.spectralFmDepth = 0.75f;
    p.spectralFmRatio = SpectralFmRatio::Two;
    engine.noteOn(96, 1.0f, false);
    for (size_t pos = 0; pos < kTotal; pos += static_cast<size_t>(kBlock)) {
        const int n = static_cast<int>(std::min<size_t>(kBlock, kTotal - pos));
        engine.processBlock(bufL.data() + pos, bufR.data() + pos, n, p, mod, nullptr, nullptr);
    }
    const auto magFm = computeBhSpectrumMag(bufL, kSkip, kFftN);
    const double fundFm = peakMagNearFreq(magFm, f0, kSr, kFftN, 4);
    double maxFmAlias = 0.0;
    for (size_t b = 10; b < magFm.size() - 4; ++b) {
        if (!isHarmBin[b]) {
            maxFmAlias = std::max(maxFmAlias, magFm[b]);
        }
    }
    const double fmRejDb = 20.0 * std::log10(std::max(fundFm, 1e-12) / std::max(maxFmAlias, 1e-12));
    check(fmRejDb > 65.0,
          "T03b: C7 Spectral FM (ratio 2x, depth 0.75) Carson-guarded alias rejection > 65 dB",
          "rejection=" + fmt(fmRejDb, 2) + " dB");
}

// ============================================================================
// T04: Geodesic Modal Warp Continuity Across 5 Manifolds & 6 Materials
// ============================================================================
void testModalManifoldsAndMaterials() {
    const std::array<ManifoldType, 5> manifolds {{
        ManifoldType::ChladniPlate,
        ManifoldType::StiffBeam,
        ManifoldType::VocalFormant,
        ManifoldType::PoincareHorn,
        ManifoldType::DiffusePlate
    }};
    const std::array<MaterialType, 6> materials {{
        MaterialType::Wood,
        MaterialType::Glass,
        MaterialType::Steel,
        MaterialType::Brass,
        MaterialType::Nylon,
        MaterialType::MicroGlitch
    }};

    bool allMonotonic = true;
    for (auto mf : manifolds) {
        const auto& r = ModalManifolds::getManifoldRatios(mf);
        if (std::abs(r[0] - 1.0f) > 1e-6f) {
            allMonotonic = false;
        }
        for (size_t k = 1; k < kNumBassPartials; ++k) {
            if (!isFinite(r[k]) || r[k] <= r[k - 1]) {
                allMonotonic = false;
            }
        }
    }
    check(allMonotonic, "T04a: All 5 manifolds strictly monotonic across all 64 partials with r[0]==1.0");

    double maxGeoMidErr = 0.0;
    double maxStepLogJump = 0.0;
    bool allFinitePositive = true;
    bool allFundLocked = true;

    for (auto mf : manifolds) {
        for (auto mat : materials) {
            std::array<float, kNumBassPartials> r0 {}, rHalf {}, r1 {};
            ModalManifolds::computeWarpedRatios(mf, mat, 0.0f, 1.0f, true, nullptr, 0.0f, r0.data());
            ModalManifolds::computeWarpedRatios(mf, mat, 0.5f, 1.0f, true, nullptr, 0.0f, rHalf.data());
            ModalManifolds::computeWarpedRatios(mf, mat, 1.0f, 1.0f, true, nullptr, 0.0f, r1.data());

            for (size_t k = 0; k < kNumBassPartials; ++k) {
                const double geoMean = std::sqrt(static_cast<double>(r0[k]) * static_cast<double>(r1[k]));
                const double relErr = std::abs(static_cast<double>(rHalf[k]) - geoMean) / std::max(geoMean, 1e-9);
                maxGeoMidErr = std::max(maxGeoMidErr, relErr);
            }

            std::array<float, kNumBassPartials> prev = r0;
            for (int step = 1; step <= 100; ++step) {
                const float w = static_cast<float>(step) * 0.01f;
                std::array<float, kNumBassPartials> cur {};
                ModalManifolds::computeWarpedRatios(mf, mat, w, 1.0f, true, nullptr, 0.0f, cur.data());
                if (std::abs(cur[0] - 1.0f) > 1e-6f) {
                    allFundLocked = false;
                }
                for (size_t k = 0; k < kNumBassPartials; ++k) {
                    if (!isFinite(cur[k]) || cur[k] <= 0.0f) {
                        allFinitePositive = false;
                    } else {
                        const double dLog = std::abs(std::log(static_cast<double>(cur[k])) - std::log(static_cast<double>(prev[k])));
                        maxStepLogJump = std::max(maxStepLogJump, dLog);
                    }
                }
                prev = cur;
            }
        }
    }

    check(allFinitePositive && allFundLocked && maxGeoMidErr < 1e-5 && maxStepLogJump < 0.05,
          "T04b: Geodesic modal warp C0 continuity & exact geometric midpoint across 5 manifolds x 6 materials",
          "maxGeoErr=" + fmt(maxGeoMidErr, 8) + ", maxStepDLog=" + fmt(maxStepLogJump, 5));

    // Material weights & frequency-dependent decay rates
    bool matValid = true;
    for (auto mat : materials) {
        std::array<float, kNumBassPartials> w0 {}, w1 {};
        ModalManifolds::computeMaterialWeights(mat, 0.0f, w0.data());
        ModalManifolds::computeMaterialWeights(mat, 1.0f, w1.data());
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            if (std::abs(w0[k] - 1.0f) > 1e-6f || !isFinite(w1[k]) || w1[k] <= 0.0f) {
                matValid = false;
            }
        }
        const float dLow = ModalManifolds::computeModalDecayRate(mat, 200.0f);
        const float dHi  = ModalManifolds::computeModalDecayRate(mat, 4000.0f);
        if (!isFinite(dLow) || !isFinite(dHi) || !(dHi > dLow)) {
            matValid = false;
        }
    }
    check(matValid, "T04c: All 6 material profiles have unity blend at w=0 and monotonic physical high-freq damping");
}

// ============================================================================
// T05: Spectral VowelFormant Peak Shifting (+12 st = 2x) + Comb/Phaser Notches
// ============================================================================
void testSpectralFilters() {
    // 1. VowelFormant +12 st = exact 2.0x peak frequency shift
    double maxShiftErr = 0.0;
    for (int v = 0; v < 8; ++v) {
        const float vowelPos = static_cast<float>(v) / 7.0f;
        std::array<float, 3> f0 {}, bw0 {}, g0 {};
        std::array<float, 3> fUp {}, bwUp {}, gUp {};
        SpectralFilters::computeFormantPeaks(vowelPos, 0.0f, f0, bw0, g0);
        SpectralFilters::computeFormantPeaks(vowelPos, 12.0f, fUp, bwUp, gUp);
        for (size_t i = 0; i < 3; ++i) {
            const double ratio = static_cast<double>(fUp[i]) / static_cast<double>(f0[i]);
            maxShiftErr = std::max(maxShiftErr, std::abs(ratio - 2.0));
        }
    }
    check(maxShiftErr < 1e-4,
          "T05a: VowelFormant +12 st shifts all F1/F2/F3 peaks by exact 2.0x across all 8 vowels",
          "maxRatioErr=" + fmt(maxShiftErr, 7));

    // Verify VowelFormant spectral response peak moves 2x when evaluated across 64 partials
    auto findVocalPeakHz = [](float shiftSemi) {
        std::array<float, 3> f {}, bw {}, g {};
        SpectralFilters::computeFormantPeaks(0.0f, shiftSemi, f, bw, g); // Vowel A: F1=730 Hz
        double bestFreq = 0.0;
        double bestGain = -1.0;
        for (int hz = 400; hz <= 2000; hz += 5) {
            const double gain = SpectralFilters::evaluateFilterGain(
                SpectralFilterMode::VowelFormant, static_cast<float>(hz), 4000.0f, 0.85f, f, bw, g);
            if (gain > bestGain) {
                bestGain = gain;
                bestFreq = static_cast<double>(hz);
            }
        }
        return std::pair<double, double>{ bestFreq, bestGain };
    };
    const auto [pk0Hz, pk0Gain]   = findVocalPeakHz(0.0f);
    const auto [pk12Hz, pk12Gain] = findVocalPeakHz(12.0f);
    const double peakRatio = pk12Hz / pk0Hz;

    std::array<float, 3> fA {}, bwA {}, gA {};
    SpectralFilters::computeFormantPeaks(0.0f, 0.0f, fA, bwA, gA);
    const float valleyGain = SpectralFilters::evaluateFilterGain(
        SpectralFilterMode::VowelFormant, 1750.0f, 4000.0f, 0.85f, fA, bwA, gA);
    const double contrastDb = 20.0 * std::log10(pk0Gain / std::max<double>(valleyGain, 1e-6));
    check(std::abs(peakRatio - 2.0) < 0.03 && contrastDb > 15.0,
          "T05b: VowelFormant response F1 peak shifts 2x at +12 st & strong peak/valley contrast",
          "pk0=" + fmt(pk0Hz, 1) + " Hz, pk12=" + fmt(pk12Hz, 1) + " Hz (ratio=" + fmt(peakRatio, 4)
              + "), contrast=" + fmt(contrastDb, 2) + " dB");

    // 2. Comb linear-frequency periodic notches
    const float combFc = 1000.0f; // spacing = 500 Hz -> peaks at 500, 1000, 1500; notches at 250, 750, 1250
    const float combPk1 = SpectralFilters::evaluateFilterGain(SpectralFilterMode::Comb, 500.0f,  combFc, 0.90f, fA, bwA, gA);
    const float combNt1 = SpectralFilters::evaluateFilterGain(SpectralFilterMode::Comb, 750.0f,  combFc, 0.90f, fA, bwA, gA);
    const float combPk2 = SpectralFilters::evaluateFilterGain(SpectralFilterMode::Comb, 1000.0f, combFc, 0.90f, fA, bwA, gA);
    const float combNt2 = SpectralFilters::evaluateFilterGain(SpectralFilterMode::Comb, 1250.0f, combFc, 0.90f, fA, bwA, gA);
    const double combDepthDb = 20.0 * std::log10(std::min(combPk1, combPk2) / std::max<double>(std::max(combNt1, combNt2), 1e-6));
    check(combDepthDb > 20.0,
          "T05c: Spectral Comb filter creates deep periodic linear-Hz notches (> 20 dB)",
          "pk=" + fmt(combPk1, 3) + ", notch=" + fmt(combNt1, 3) + ", depth=" + fmt(combDepthDb, 2) + " dB");

    // 3. Phaser log-frequency (octave-periodic) notches: 1.5 cycles/octave -> peak at fc, notch at fc * 2^(1/3), peak at fc * 2^(2/3)
    const float phFc = 800.0f;
    const float phPk1 = SpectralFilters::evaluateFilterGain(SpectralFilterMode::Phaser, phFc, phFc, 0.90f, fA, bwA, gA);
    const float phNt1 = SpectralFilters::evaluateFilterGain(SpectralFilterMode::Phaser, phFc * std::pow(2.0f, 1.0f / 3.0f), phFc, 0.90f, fA, bwA, gA);
    const float phPk2 = SpectralFilters::evaluateFilterGain(SpectralFilterMode::Phaser, phFc * std::pow(2.0f, 2.0f / 3.0f), phFc, 0.90f, fA, bwA, gA);
    const float phNt2 = SpectralFilters::evaluateFilterGain(SpectralFilterMode::Phaser, phFc * 2.0f, phFc, 0.90f, fA, bwA, gA);
    const double phDepthDb = 20.0 * std::log10(std::min(phPk1, phPk2) / std::max<double>(std::max(phNt1, phNt2), 1e-6));
    check(phDepthDb > 20.0,
          "T05d: Spectral Phaser creates deep log-frequency octave-periodic notches (> 20 dB)",
          "pk=" + fmt(phPk1, 3) + ", notch=" + fmt(phNt1, 3) + ", depth=" + fmt(phDepthDb, 2) + " dB");
}

// ============================================================================
// T06: WobbleMseg Zero Drift @ 96 kHz, Phase-Continuous Rate Switch & OneShot
// ============================================================================
void testWobbleMseg() {
    // 1. Zero timing drift over 384,000 samples @ 96 kHz
    WobbleMseg mseg;
    mseg.prepare(96000.0);
    mseg.setPreset(WobbleShapePreset::SineWub);
    mseg.setRate(RateDivision::Div1_8, 120.0f); // 4.0 cycles/sec -> 384000 / 96000 * 4 = 16.000000 exact cycles
    mseg.trigger();
    for (int i = 0; i < 384000; ++i) {
        (void)mseg.processSample();
    }
    const double ph1 = mseg.getCurrentPhaseDouble();
    const double drift1 = std::min(ph1, 1.0 - ph1);

    // Non-integer BPM drift test (137 BPM, Div1_8T = 3 cycles/beat over 384,000 samples @ 96 kHz)
    mseg.reset();
    mseg.setRate(RateDivision::Div1_8T, 137.0f);
    for (int i = 0; i < 384000; ++i) {
        (void)mseg.processSample();
    }
    const double expectedCycles = (137.0 / 60.0) * 3.0 * (384000.0 / 96000.0);
    const double expectedPhase = expectedCycles - std::floor(expectedCycles);
    double drift2 = std::abs(mseg.getCurrentPhaseDouble() - expectedPhase);
    drift2 = std::min(drift2, 1.0 - drift2);

    check(drift1 < 1e-8 && drift2 < 1e-8,
          "T06a: WobbleMseg zero timing drift over 384,000 samples @ 96 kHz (< 1e-8 cycles)",
          "120bpm_1/8_drift=" + fmt(drift1, 12) + ", 137bpm_1/8T_drift=" + fmt(drift2, 12));

    // 2. Phase-continuous live rate switching (internal AND host PPQ sync)
    mseg.prepare(48000.0);
    mseg.setPreset(WobbleShapePreset::SineWub);
    mseg.setRate(RateDivision::Div1_4, 140.0f);
    double hostPpq = 0.0;
    const double beatsPerBlock = (140.0 / 60.0) * (64.0 / 48000.0);
    const std::array<RateDivision, 5> rateSeq {{
        RateDivision::Div1_4, RateDivision::Div1_8T, RateDivision::Div1_16, RateDivision::Div1_32, RateDivision::Div1_2
    }};
    double maxPhaseJump = 0.0;
    float maxValJump = 0.0f;
    float prevVal = 0.0f;
    bool havePrev = false;

    for (int blk = 0; blk < 40; ++blk) {
        mseg.syncToHostPpq(hostPpq, true, blk == 0);
        if (blk > 0 && blk % 8 == 0) {
            const double phBefore = mseg.getCurrentPhaseDouble();
            const float vBefore = mseg.getCurrentValue();
            mseg.setRate(rateSeq[static_cast<size_t>((blk / 8) % 5)], 140.0f);
            // Next block starts with syncToHostPpq at current hostPpq
            mseg.syncToHostPpq(hostPpq, true, false);
            const double phAfter = mseg.getCurrentPhaseDouble();
            double dPh = std::abs(phAfter - phBefore);
            dPh = std::min(dPh, 1.0 - dPh);
            maxPhaseJump = std::max(maxPhaseJump, dPh);
            maxValJump = std::max(maxValJump, std::abs(mseg.getCurrentValue() - vBefore));
        }
        std::array<float, 64> vals {};
        mseg.processBlock(vals.data(), 64);
        for (int i = 0; i < 64; ++i) {
            if (havePrev) {
                maxValJump = std::max(maxValJump, std::abs(vals[static_cast<size_t>(i)] - prevVal));
            }
            prevVal = vals[static_cast<size_t>(i)];
            havePrev = true;
        }
        hostPpq += beatsPerBlock;
    }
    check(maxPhaseJump < 1e-6 && maxValJump < 0.05f,
          "T06b: WobbleMseg phase-continuous rate switching under DAW PPQ sync",
          "maxPhaseJump=" + fmt(maxPhaseJump, 9) + ", maxSampleStep=" + fmt(maxValJump, 5));

    // 3. One-Shot envelope hold behavior
    mseg.prepare(48000.0);
    MsegCurveData custom {};
    custom.numNodes = 4;
    custom.nodes[0] = { 0.0f, 0.0f, 0.0f };
    custom.nodes[1] = { 0.2f, 1.0f, 0.0f };
    custom.nodes[2] = { 0.7f, 0.5f, 0.0f };
    custom.nodes[3] = { 1.0f, 0.37f, 0.0f };
    custom.oneShot = true;
    mseg.setCustomCurve(custom);
    mseg.setRate(RateDivision::FreeHz, 120.0f, 10.0f); // 100 ms total duration = 4800 samples
    mseg.trigger();

    bool sawPeak = false;
    for (int i = 0; i < 4800; ++i) {
        const float v = mseg.processSample();
        if (v > 0.98f) sawPeak = true;
    }
    const bool finishedAtEnd = mseg.isFinished();
    float maxHoldErr = 0.0f;
    for (int i = 0; i < 4800; ++i) {
        const float v = mseg.processSample();
        maxHoldErr = std::max(maxHoldErr, std::abs(v - 0.37f));
    }
    // Retrigger must reset cleanly
    mseg.trigger();
    const bool restarted = !mseg.isFinished() && (mseg.getCurrentPhaseDouble() < 1e-6) && (std::abs(mseg.processSample() - 0.0f) < 1e-4f);
    check(sawPeak && finishedAtEnd && maxHoldErr < 1e-5f && restarted,
          "T06c: WobbleMseg oneShot reaches peak, holds final node value indefinitely, retriggers cleanly",
          "holdErr=" + fmt(maxHoldErr, 7));
}

// ============================================================================
// T07: PercEngine Unified Primitive (Kick, Snare, Microhouse Clicks, Locks, KickEnv)
// ============================================================================
void testPercEngine() {
    constexpr double kSr = 48000.0;
    constexpr int kLen = 65536; // ~1.365 s so full kick decay tail settles cleanly

    auto renderSingleHit = [&](int lane, const Hx64Parameters& params,
                               float vel, float pitchLock, float timbreLock,
                               std::vector<float>& outL, std::vector<float>& outR, std::vector<float>& kickEnv) {
        PercEngine perc;
        perc.prepare(kSr, 512);
        outL.assign(kLen, 0.0f);
        outR.assign(kLen, 0.0f);
        kickEnv.assign(kLen, 0.0f);
        perc.triggerLane(lane, vel, pitchLock, timbreLock, -1.0f);
        for (int pos = 0; pos < kLen; pos += 256) {
            perc.processBlock(outL.data() + pos, outR.data() + pos, kickEnv.data() + pos, 256, params);
        }
    };

    Hx64Parameters p {};
    p.percMasterLevel = 1.0f;
    p.percGrimeDrive  = 0.10f;
    p.percRoomMix     = 0.0f;
    p.kickPitch       = 50.0f;
    p.kickDecay       = 0.35f;
    p.kickPunch       = 0.75f;
    p.kickLevel       = 1.0f;
    p.snarePitch      = 200.0f;
    p.snareDecay      = 0.20f;
    p.snareSnap       = 0.75f;
    p.snareLevel      = 1.0f;
    p.hatPitch        = 8000.0f;
    p.hatDecay        = 0.010f;
    p.hatMetal        = 0.65f;
    p.hatLevel        = 1.0f;
    p.foleyPitch      = 500.0f;
    p.foleyDecay      = 0.25f;
    p.foleyModal      = 0.50f;
    p.foleyLevel      = 1.0f;

    // 1. Heavy Sub Kick + kickEnvOut generation
    std::vector<float> kL, kR, kEnv;
    renderSingleHit(0, p, 1.0f, 0.0f, 0.0f, kL, kR, kEnv);
    const auto kMag = computeBhSpectrumMag(kL, 1024, 8192); // tail after initial pitch drop
    const double kSubE = bandEnergy(kMag, 30.0, 100.0, kSr, 8192);
    const double kTotE = bandEnergy(kMag, 20.0, 20000.0, kSr, 8192);
    const double kSubFrac = kSubE / std::max(kTotE, 1e-12);
    const float kEnvPeak = *std::max_element(kEnv.begin(), kEnv.begin() + 2048);
    const float kEnvTail = kEnv.back();
    check(kSubFrac > 0.75 && kEnvPeak > 0.70f && kEnvTail < 0.25f * kEnvPeak,
          "T07a: PercEngine Lane 0 heavy sub kick (<100 Hz dominant) & clean kickEnvOut signal",
          "subFrac=" + fmt(kSubFrac, 3) + ", kickEnvPeak=" + fmt(kEnvPeak, 3) + ", tail=" + fmt(kEnvTail, 4));

    // 2. 200 Hz Punch-Crack Snare
    std::vector<float> sL, sR, sEnv;
    renderSingleHit(1, p, 1.0f, 0.0f, 0.0f, sL, sR, sEnv);
    const auto sMag = computeBhSpectrumMag(sL, 0, 8192);
    const double sBodyE  = bandEnergy(sMag, 140.0, 320.0, kSr, 8192);
    const double sCrackE = bandEnergy(sMag, 1500.0, 10000.0, kSr, 8192);
    const double sRms    = rmsInRange(sL, 0, 4096);
    const float sKickEnvMax = *std::max_element(sEnv.begin(), sEnv.end());
    check(sRms > 0.05 && sBodyE > 1e-4 && sCrackE > 1e-4 && sKickEnvMax < 1e-5f,
          "T07b: PercEngine Lane 1 200 Hz punch-crack snare (body + HF crack, zero kickEnv bleed)",
          "rms=" + fmt(sRms, 4) + ", bodyE=" + fmt(sBodyE, 5) + ", crackE=" + fmt(sCrackE, 5));

    // 3. Microhouse Surgical Clicks (Lane 2 short decay)
    std::vector<float> hL, hR, hEnv;
    renderSingleHit(2, p, 1.0f, 0.0f, -0.5f, hL, hR, hEnv);
    const double hAttackRms = rmsInRange(hL, 0, 512);       // first ~10.6 ms
    const double hLateRms   = rmsInRange(hL, 4096, 8192);   // 85..170 ms
    const auto hMag = computeBhSpectrumMag(hL, 0, 4096);
    const double hHighE = bandEnergy(hMag, 2500.0, 18000.0, kSr, 4096);
    const double hLowE  = bandEnergy(hMag, 20.0, 500.0, kSr, 4096);
    check(hAttackRms > 0.02 && hLateRms < 0.05 * hAttackRms && hHighE > 10.0 * hLowE,
          "T07c: PercEngine Lane 2 microhouse click (crisp HF transient, tight decay)",
          "attRms=" + fmt(hAttackRms, 4) + ", lateRatio=" + fmt(hLateRms / std::max(hAttackRms, 1e-9), 5));

    // 4. pitchLockSemi (+12 st -> 2x frequency) & timbreLock acoustic response
    std::vector<float> f0L, f0R, f0Env, f12L, f12R, f12Env;
    Hx64Parameters pLock = p;
    pLock.kickPunch = 0.0f; // clean fundamental measurement
    renderSingleHit(0, pLock, 1.0f, 0.0f, 0.0f, f0L, f0R, f0Env);
    renderSingleHit(0, pLock, 1.0f, 12.0f, 0.0f, f12L, f12R, f12Env);
    const double fBase = dominantFreqHz(f0L, 4096, 8192, kSr, 25.0, 400.0);
    const double fUp   = dominantFreqHz(f12L, 4096, 8192, kSr, 25.0, 400.0);
    const double pitchRatio = fUp / std::max(fBase, 1.0);
    check(std::abs(pitchRatio - 2.0) < 0.12,
          "T07d: PercEngine pitchLockSemi (+12 st) doubles fundamental pitch",
          "f0=" + fmt(fBase, 2) + " Hz, f+12=" + fmt(fUp, 2) + " Hz, ratio=" + fmt(pitchRatio, 4));

    // timbreLock on Lane 2 (opens/closes decay and timbre)
    std::vector<float> tNegL, tNegR, tNegE, tPosL, tPosR, tPosE;
    Hx64Parameters pHat = p;
    pHat.hatDecay = 0.06f;
    renderSingleHit(2, pHat, 1.0f, 0.0f, -0.8f, tNegL, tNegR, tNegE);
    renderSingleHit(2, pHat, 1.0f, 0.0f, +0.8f, tPosL, tPosR, tPosE);
    const double tailNeg = rmsInRange(tNegL, 2048, 8192);
    const double tailPos = rmsInRange(tPosL, 2048, 8192);
    check(tailPos > tailNeg * 2.5,
          "T07e: PercEngine timbreLock dramatically modulates decay/timbre",
          "tail(-0.8)=" + fmt(tailNeg, 5) + ", tail(+0.8)=" + fmt(tailPos, 5));
}

// ============================================================================
// T08: GrooveSequencer Polymetric Lanes, Swing, Euclidean & 4-Slot 0 Stuck Notes
// ============================================================================
void testGrooveSequencer() {
    constexpr double kSr = 48000.0;

    // 1. Polymetric lane lengths: 16 vs 13 vs 11
    {
        GrooveSequencer seq;
        seq.prepare(kSr);
        auto pat = GrooveSequencer::makeEmptyPatternHeap(1);
        pat->percLaneLength = { 16, 16, 13, 11 };
        pat->bassSlotLength = { 16, 16, 16, 16 };
        pat->percLanes[0][0].active = true; pat->percLanes[0][0].probability = 1.0f;
        pat->percLanes[2][0].active = true; pat->percLanes[2][0].probability = 1.0f;
        pat->percLanes[3][0].active = true; pat->percLanes[3][0].probability = 1.0f;
        seq.setPattern(*pat);

        // 120 BPM @ 48 kHz => exactly 6000 samples per 16th step
        constexpr int kStepSamples = 6000;
        constexpr int kStepsToRun = 160;
        constexpr int kBlock = 128;
        std::array<std::vector<int64_t>, 4> fireSamples;

        std::array<SeqEvent, 64> evs {};
        int64_t sampleCursor = 0;
        const int64_t totalSamples = static_cast<int64_t>(kStepsToRun) * kStepSamples;
        while (sampleCursor < totalSamples) {
            const int n = static_cast<int>(std::min<int64_t>(kBlock, totalSamples - sampleCursor));
            const int cnt = seq.processBlock(evs.data(), static_cast<int>(evs.size()), n, true, 120.0f, 0.0f);
            for (int i = 0; i < cnt; ++i) {
                if (evs[static_cast<size_t>(i)].type == SeqEventType::PercTrigger) {
                    fireSamples[static_cast<size_t>(evs[static_cast<size_t>(i)].lane)]
                        .push_back(sampleCursor + evs[static_cast<size_t>(i)].sampleOffset);
                }
            }
            sampleCursor += n;
        }

        auto checkPeriod = [&](int lane, int expectedSteps) -> bool {
            const auto& v = fireSamples[static_cast<size_t>(lane)];
            if (v.size() < 5) return false;
            const int64_t expectedDiff = static_cast<int64_t>(expectedSteps) * kStepSamples;
            for (size_t i = 1; i < v.size(); ++i) {
                if (std::abs((v[i] - v[i - 1]) - expectedDiff) > 1) return false;
            }
            return true;
        };

        check(checkPeriod(0, 16) && checkPeriod(2, 13) && checkPeriod(3, 11),
              "T08a: GrooveSequencer polymetric lane lengths (16 vs 13 vs 11 steps)",
              "hits=[L0:" + std::to_string(fireSamples[0].size())
                  + ", L2:" + std::to_string(fireSamples[2].size())
                  + ", L3:" + std::to_string(fireSamples[3].size()) + "]");
    }

    // 2. Swing timing & negative pre-grid microTiming across small blocks (Lane 0 remains grid-exact!)
    {
        GrooveSequencer seq;
        seq.prepare(kSr);
        auto pat = GrooveSequencer::makeEmptyPatternHeap(1);
        pat->percLaneLength = { 16, 16, 16, 16 };
        pat->percLanes[0][0].active = true; pat->percLanes[0][0].microTiming = 0.0f;
        pat->percLanes[0][1].active = true; pat->percLanes[0][1].microTiming = 0.0f;
        pat->percLanes[0][2].active = true; pat->percLanes[0][2].microTiming = -0.25f; // pre-grid nudge!
        seq.setPattern(*pat);

        // 120 BPM @ 48 kHz => 6000 samples/step; swing=0.50 => odd step delayed by 0.50*(2/3) = 1/3 step = +2000 samples
        // Expected: step 0 @ 0, step 1 @ 8000, step 2 @ 12000 - 1500 = 10500
        std::vector<int64_t> times;
        std::array<SeqEvent, 32> evs {};
        for (int64_t pos = 0; pos < 18000; pos += 64) {
            const int cnt = seq.processBlock(evs.data(), 32, 64, true, 120.0f, 0.50f);
            for (int i = 0; i < cnt; ++i) {
                if (evs[static_cast<size_t>(i)].type == SeqEventType::PercTrigger) {
                    times.push_back(pos + evs[static_cast<size_t>(i)].sampleOffset);
                }
            }
        }
        const bool okTiming = (times.size() == 3)
            && std::abs(times[0] - 0) <= 1
            && std::abs(times[1] - 8000) <= 1
            && std::abs(times[2] - 10500) <= 1;
        check(okTiming,
              "T08b: GrooveSequencer swing + negative microTiming sample-accurate offsets",
              times.size() == 3
                  ? ("offsets=[" + std::to_string(times[0]) + "," + std::to_string(times[1]) + "," + std::to_string(times[2]) + "]")
                  : ("count=" + std::to_string(times.size())));
    }

    // 3. Euclidean E(k, n, r) pulse counts, maximal evenness, and rotation
    {
        struct EucCase { int k; int n; int r; };
        const std::array<EucCase, 6> cases {{
            { 5, 16, 0 }, { 3, 8, 0 }, { 7, 11, 2 }, { 0, 16, 0 }, { 16, 16, 0 }, { 5, 13, 4 }
        }};
        bool eucOk = true;
        auto pat  = GrooveSequencer::makeEmptyPatternHeap(1);
        auto base = GrooveSequencer::makeEmptyPatternHeap(1);
        for (const auto& ec : cases) {
            GrooveSequencer::initEmptyPattern(*pat, 1);
            GrooveSequencer::fillEuclidean(*pat, 2, ec.k, ec.n, ec.r);
            if (pat->percLaneLength[2] != ec.n) eucOk = false;
            int count = 0;
            std::vector<int> idx;
            for (int s = 0; s < ec.n; ++s) {
                if (pat->percLanes[2][static_cast<size_t>(s)].active) {
                    ++count;
                    idx.push_back(s);
                }
            }
            if (count != ec.k) eucOk = false;
            // Verify steps beyond n are inactive
            for (int s = ec.n; s < static_cast<int>(kNumSeqSteps); ++s) {
                if (pat->percLanes[2][static_cast<size_t>(s)].active) eucOk = false;
            }
            // Verify maximal evenness: cyclic inter-onset intervals differ by at most 1
            if (idx.size() >= 2) {
                int minGap = 999, maxGap = 0;
                for (size_t i = 0; i < idx.size(); ++i) {
                    const int next = (i + 1 < idx.size()) ? idx[i + 1] : (idx[0] + ec.n);
                    const int gap = next - idx[i];
                    minGap = std::min(minGap, gap);
                    maxGap = std::max(maxGap, gap);
                }
                if (maxGap - minGap > 1) eucOk = false;
            }
            // Verify rotation actually rotates E(k,n,0) cyclically by r
            if (ec.r != 0) {
                GrooveSequencer::initEmptyPattern(*base, 1);
                GrooveSequencer::fillEuclidean(*base, 2, ec.k, ec.n, 0);
                for (int s = 0; s < ec.n; ++s) {
                    const int rotPos = (s + ec.r) % ec.n;
                    if (pat->percLanes[2][static_cast<size_t>(rotPos)].active != base->percLanes[2][static_cast<size_t>(s)].active) {
                        eucOk = false;
                    }
                }
            }
        }
        check(eucOk, "T08c: GrooveSequencer Bjorklund Euclidean E(k,n,r) exact pulse counts, evenness & rotation");
    }

    // 4. Zero stuck bass notes across 4 simultaneous polymetric bass slots (ties, slides, rateLocks, Mute/Solo/Stop, block 137)
    {
        auto seq = std::make_unique<GrooveSequencer>();
        seq->prepare(kSr);

        auto pat = GrooveSequencer::makeEmptyPatternHeap(2);
        pat->bassSlotLength = { 16, 13, 11, 15 };
        // Slot 0 (B1): held tie + legato slide + rate lock
        pat->bassSlots[0][0]  = { true,  36, 0.92f, false, true,  8, false };
        pat->bassSlots[0][1]  = { false, 36, 0.92f, false, false, -1, true };
        pat->bassSlots[0][2]  = { true,  39, 0.88f, true,  false, 10, false };
        pat->bassSlots[0][8]  = { true,  41, 0.95f, false, true,  11, false };
        pat->bassSlots[0][9]  = { false, 41, 0.95f, false, false, -1, true };
        pat->bassSlots[0][10] = { false, 41, 0.95f, false, false, -1, true };
        // Slot 1 (B2, len 13): syncopated reese layer
        pat->bassSlots[1][0]  = { true,  48, 0.85f, false, false, -1, false };
        pat->bassSlots[1][5]  = { true,  51, 0.80f, true,  false, -1, false };
        pat->bassSlots[1][6]  = { false, 51, 0.80f, false, false, -1, true };
        pat->bassSlots[1][9]  = { true,  46, 0.82f, false, true,  -1, false };
        // Slot 2 (B3, len 11): acid counterline
        pat->bassSlots[2][2]  = { true,  55, 0.88f, false, true,  -1, false };
        pat->bassSlots[2][6]  = { true,  58, 0.86f, true,  false, -1, false };
        pat->bassSlots[2][10] = { true,  53, 0.80f, false, false, -1, false };
        // Slot 3 (B4, len 15): FM stabs
        pat->bassSlots[3][3]  = { true,  60, 0.90f, false, true,  -1, false };
        pat->bassSlots[3][7]  = { true,  63, 0.85f, false, false, -1, false };
        pat->bassSlots[3][12] = { true,  58, 0.88f, false, true,  -1, false };
        seq->setPattern(*pat);

        auto bassMono = std::make_unique<BassEngine>();
        auto bassPoly = std::make_unique<BassEngine>();
        bassMono->prepare(kSr, 256);
        bassPoly->prepare(kSr, 256);
        Hx64Parameters hpMono {}, hpPoly {};
        hpMono.bassVoiceMode = BassVoiceMode::MonoLegato;
        hpMono.bassRelease   = 0.01f;
        hpPoly.bassVoiceMode = BassVoiceMode::Poly8;
        hpPoly.bassChordMode = BassChordMode::Minor7th;
        hpPoly.bassRelease   = 0.01f;
        bassMono->setVoiceAndChordMode(hpMono.bassVoiceMode, hpMono.bassChordMode);
        bassPoly->setVoiceAndChordMode(hpPoly.bassVoiceMode, hpPoly.bassChordMode);

        std::array<std::set<int>, kNumBassSlots> activeBySlot {};
        std::array<int, kNumBassSlots> slotNoteCounts {};
        std::array<SeqEvent, 128> evs {};
        std::array<float, 137> tmpL {}, tmpR {};
        BassModInputs mod {};

        // Run ~6 seconds with live mid-run Mute/Solo toggles + Stop transition
        for (int blk = 0; blk < 2100; ++blk) {
            if (blk == 700) {
                pat->bassTones[1].enabled = false; // Live mute B2
                seq->setPattern(*pat);
            } else if (blk == 1100) {
                pat->bassTones[2].solo = true; // Live solo B3
                seq->setPattern(*pat);
            } else if (blk == 1450) {
                pat->bassTones[1].enabled = true;
                pat->bassTones[2].solo = false; // Un-solo / un-mute all
                seq->setPattern(*pat);
            }

            const bool playing = (blk < 1950);
            const int cnt = seq->processBlock(evs.data(), 128, 137, playing, 138.0f, 0.35f);
            for (int i = 0; i < cnt; ++i) {
                const auto& ev = evs[static_cast<size_t>(i)];
                if (ev.type == SeqEventType::BassNoteOn && ev.bassSlot >= 0 && ev.bassSlot < static_cast<int>(kNumBassSlots)) {
                    activeBySlot[static_cast<size_t>(ev.bassSlot)].insert(ev.midiNote);
                    ++slotNoteCounts[static_cast<size_t>(ev.bassSlot)];
                    bassMono->noteOn(ev.midiNote, ev.vel, ev.glide, ev.bassSlot);
                    bassPoly->noteOn(ev.midiNote, ev.vel, ev.glide, ev.bassSlot);
                } else if (ev.type == SeqEventType::BassNoteOff && ev.bassSlot >= 0 && ev.bassSlot < static_cast<int>(kNumBassSlots)) {
                    activeBySlot[static_cast<size_t>(ev.bassSlot)].erase(ev.midiNote);
                    bassMono->noteOff(ev.midiNote, ev.bassSlot);
                    bassPoly->noteOff(ev.midiNote, ev.bassSlot);
                }
            }
            bassMono->processBlock(tmpL.data(), tmpR.data(), 137, hpMono, mod, nullptr, nullptr,
                                   nullptr, nullptr, nullptr, nullptr, nullptr, &pat->bassTones);
            bassPoly->processBlock(tmpL.data(), tmpR.data(), 137, hpPoly, mod, nullptr, nullptr,
                                   nullptr, nullptr, nullptr, nullptr, nullptr, &pat->bassTones);
        }

        bool allSlotsActive = true;
        bool allSlotsClean = true;
        int totalNotesPlayed = 0;
        int stuckSetCount = 0;
        for (size_t s = 0; s < kNumBassSlots; ++s) {
            if (slotNoteCounts[s] < 8) allSlotsActive = false;
            if (!activeBySlot[s].empty()) {
                allSlotsClean = false;
                stuckSetCount += static_cast<int>(activeBySlot[s].size());
            }
            totalNotesPlayed += slotNoteCounts[s];
        }
        const bool zeroVoices = (bassMono->getActiveVoiceCount() == 0 && bassPoly->getActiveVoiceCount() == 0);
        check(allSlotsActive && allSlotsClean && zeroVoices && totalNotesPlayed >= 32,
              "T08d: Zero stuck bass notes across 4 simultaneous polymetric bass slots + Mute/Solo/Stop (Mono & Poly8)",
              "notes=[" + std::to_string(slotNoteCounts[0]) + "," + std::to_string(slotNoteCounts[1]) + ","
                  + std::to_string(slotNoteCounts[2]) + "," + std::to_string(slotNoteCounts[3])
                  + "], stuckSet=" + std::to_string(stuckSetCount)
                  + ", monoV=" + std::to_string(bassMono->getActiveVoiceCount())
                  + ", polyV=" + std::to_string(bassPoly->getActiveVoiceCount()));
    }
}

// ============================================================================
// T09: GrimeFxChain (ZDF Wasp, LR4 Sub-Bypass, 4x Alias Suppression, OTT, DubEcho, Duck, Limiter)
// ============================================================================
void testGrimeFxChain() {
    constexpr double kSr = 48000.0;

    // 1. ZDF Wasp 6-Mode Filter Slopes & Responses
    {
        auto measureZdfGainDb = [&](ZdfFilterMode mode, double freqHz, float cutoffHz, float res) {
            ZdfWaspFilter flt;
            flt.prepare(kSr);
            constexpr size_t kN = 8192;
            std::vector<float> L(kN), R(kN);
            for (size_t i = 0; i < kN; ++i) {
                const float s = 0.05f * std::sin(static_cast<float>(kTwoPiDouble * freqHz * static_cast<double>(i) / kSr));
                L[i] = s;
                R[i] = s;
            }
            flt.processBlock(L.data(), R.data(), static_cast<int>(kN), cutoffHz, res, mode, 0.0f);
            const double inRms = 0.05 / std::sqrt(2.0);
            const double outRms = rmsInRange(L, 4096, kN);
            return 20.0 * std::log10(std::max(outRms, 1e-12) / inRms);
        };

        const double lp12_2k = measureZdfGainDb(ZdfFilterMode::LP12, 2000.0, 1000.0f, 0.0f);
        const double lp12_4k = measureZdfGainDb(ZdfFilterMode::LP12, 4000.0, 1000.0f, 0.0f);
        const double lp12Slope = lp12_4k - lp12_2k;

        const double lp24_2k = measureZdfGainDb(ZdfFilterMode::LP24Fat, 2000.0, 1000.0f, 0.0f);
        const double lp24_4k = measureZdfGainDb(ZdfFilterMode::LP24Fat, 4000.0, 1000.0f, 0.0f);
        const double lp24Slope = lp24_4k - lp24_2k;

        const double hp24_500 = measureZdfGainDb(ZdfFilterMode::HP24, 500.0, 1000.0f, 0.0f);
        const double hp24_250 = measureZdfGainDb(ZdfFilterMode::HP24, 250.0, 1000.0f, 0.0f);
        const double hp24Slope = hp24_250 - hp24_500;

        const double bp_1k   = measureZdfGainDb(ZdfFilterMode::BP24, 1000.0, 1000.0f, 0.35f);
        const double bp_250  = measureZdfGainDb(ZdfFilterMode::BP24, 250.0,  1000.0f, 0.35f);
        const double bp_4k   = measureZdfGainDb(ZdfFilterMode::BP24, 4000.0, 1000.0f, 0.35f);

        const double lpn_100 = measureZdfGainDb(ZdfFilterMode::LpNotch, 100.0,  1000.0f, 0.40f);
        const double lpn_1k  = measureZdfGainDb(ZdfFilterMode::LpNotch, 1000.0, 1000.0f, 0.40f);

        const double dn_100  = measureZdfGainDb(ZdfFilterMode::DoubleNotch, 100.0,   1000.0f, 0.50f);
        const double dn_707  = measureZdfGainDb(ZdfFilterMode::DoubleNotch, 707.1,   1000.0f, 0.50f);
        const double dn_1414 = measureZdfGainDb(ZdfFilterMode::DoubleNotch, 1414.2,  1000.0f, 0.50f);

        const bool okZdf = (lp12Slope > -14.0 && lp12Slope < -10.5)
            && (lp24Slope > -27.5 && lp24Slope < -21.0)
            && (hp24Slope > -27.5 && hp24Slope < -21.0)
            && (bp_1k - bp_250 > 18.0 && bp_1k - bp_4k > 18.0)
            && (lpn_100 - lpn_1k > 20.0)
            && (dn_100 - dn_707 > 20.0 && dn_100 - dn_1414 > 20.0);

        check(okZdf,
              "T09a: ZdfWaspFilter all 6 modes verified (LP12/LP24Fat/HP24/BP24/LpNotch/DoubleNotch)",
              "LP12=" + fmt(lp12Slope, 2) + " dB/oct, LP24=" + fmt(lp24Slope, 2)
                  + " dB/oct, HP24=" + fmt(hp24Slope, 2) + " dB/oct, LpNotch=" + fmt(lpn_1k - lpn_100, 1)
                  + " dB, DblNotch=" + fmt(dn_707 - dn_100, 1) + "/" + fmt(dn_1414 - dn_100, 1) + " dB");
    }

    // 2. 110 Hz LR4 Sub-Bypass Flatness + Sub Purity under Heavy Grime
    {
        GrimeFxChain fx;
        fx.prepare(kSr, 512);
        Hx64Parameters p {};
        p.zdfFilterMode  = ZdfFilterMode::LP12;
        p.zdfCutoff      = 20000.0f;
        p.zdfResonance   = 0.0f;
        p.grimeMode      = GrimeMode::TubeAsym;
        p.grimeDrive     = 0.0f;
        p.grimeTone      = 0.5f;
        p.grimeSubBypass = true;
        p.ottSmash       = 0.0f;
        p.chorusMix      = 0.0f;

        const std::array<double, 7> freqs {{ 45.0, 80.0, 110.0, 150.0, 220.0, 500.0, 1500.0 }};
        double minDb = 999.0, maxDb = -999.0;
        for (double f : freqs) {
            fx.reset();
            constexpr size_t kN = 12288;
            std::vector<float> L(kN), R(kN);
            for (size_t i = 0; i < kN; ++i) {
                const float s = 0.25f * std::sin(static_cast<float>(kTwoPiDouble * f * static_cast<double>(i) / kSr));
                L[i] = s;
                R[i] = s;
            }
            fx.processBassChain(L.data(), R.data(), static_cast<int>(kN), p, 0.0f);
            const double gainDb = 20.0 * std::log10(rmsInRange(L, 6144, kN) / (0.25 / std::sqrt(2.0)));
            minDb = std::min(minDb, gainDb);
            maxDb = std::max(maxDb, gainDb);
        }
        const double rippleDb = maxDb - minDb;

        // Also check 55 Hz sub remains clean (low THD) when grimeDrive = 0.90 & grimeSubBypass = true
        fx.reset();
        p.grimeMode = GrimeMode::HardScream;
        p.grimeDrive = 0.90f;
        constexpr size_t kN = 20480;
        std::vector<float> L(kN), R(kN);
        for (size_t i = 0; i < kN; ++i) {
            const float s = 0.5f * std::sin(static_cast<float>(kTwoPiDouble * 55.0 * static_cast<double>(i) / kSr));
            L[i] = s;
            R[i] = s;
        }
        fx.processBassChain(L.data(), R.data(), static_cast<int>(kN), p, 0.0f);
        const auto magSub = computeBhSpectrumMag(L, 4096, 16384);
        const double f1 = peakMagNearFreq(magSub, 55.0, kSr, 16384, 3);
        const double f3 = peakMagNearFreq(magSub, 165.0, kSr, 16384, 3);
        const double subCleanDb = 20.0 * std::log10(f1 / std::max(f3, 1e-12));

        check(rippleDb < 0.25 && subCleanDb > 22.0,
              "T09b: 110 Hz LR4 Sub-Bypass crossover flatness (< 0.25 dB) & clean sub under heavy grime",
              "ripple=" + fmt(rippleDb, 4) + " dB, 55Hz_H1/H3=" + fmt(subCleanDb, 2) + " dB");
    }

    // 3. 4x Oversampled Grime Alias Suppression vs Unoversampled Naive Clipping
    {
        constexpr double kTestFreq = 5130.0; // Non-divisor of 48 kHz -> folded aliases land cleanly off harmonics
        constexpr size_t kFftN = 16384;
        constexpr size_t kTotal = 4096 + kFftN;
        constexpr float kDrive = 0.85f;

        std::vector<float> osL(kTotal), osR(kTotal), naiveL(kTotal);
        for (size_t i = 0; i < kTotal; ++i) {
            const float s = 0.70f * std::sin(static_cast<float>(kTwoPiDouble * kTestFreq * static_cast<double>(i) / kSr));
            osL[i] = s;
            osR[i] = s;
            // Exact unoversampled 1x HardScream waveshaper formula
            const float g = s * (1.0f + kDrive * 18.0f) + 0.12f * kDrive;
            const float clipped = std::clamp(g, -1.0f, 1.0f);
            naiveL[i] = 0.65f * clipped + 0.35f * std::tanh(g * 1.5f);
        }

        OversampledGrimeShaper4x shaper;
        shaper.prepare(kSr);
        shaper.processBlock(osL.data(), osR.data(), static_cast<int>(kTotal), GrimeMode::HardScream, kDrive, 0.5f);

        auto measureAliasToSignalDb = [&](const std::vector<float>& buf) {
            const auto mag = computeBhSpectrumMag(buf, 4096, kFftN);
            std::vector<uint8_t> harmMask(mag.size(), 0u);
            double sigPwr = 0.0;
            for (int k = 1; k * kTestFreq < 0.5 * kSr; ++k) {
                const int c = static_cast<int>(std::llround(k * kTestFreq * static_cast<double>(kFftN) / kSr));
                for (int b = std::max(1, c - 6); b <= std::min(static_cast<int>(mag.size()) - 1, c + 6); ++b) {
                    harmMask[static_cast<size_t>(b)] = 1u;
                    sigPwr += mag[static_cast<size_t>(b)] * mag[static_cast<size_t>(b)];
                }
            }
            double aliasPwr = 0.0;
            for (size_t b = 12; b < mag.size() - 4; ++b) {
                if (!harmMask[b]) {
                    aliasPwr += mag[b] * mag[b];
                }
            }
            return 10.0 * std::log10(std::max(aliasPwr, 1e-30) / std::max(sigPwr, 1e-30));
        };

        const double osAliasDb    = measureAliasToSignalDb(osL);
        const double naiveAliasDb = measureAliasToSignalDb(naiveL);
        const double suppressionDb = naiveAliasDb - osAliasDb;
        check(suppressionDb > 12.0,
              "T09c: 4x Oversampled Grime suppresses aliasing vs naive 1x clipping (> 12 dB improvement)",
              "4x=" + fmt(osAliasDb, 2) + " dB, naive1x=" + fmt(naiveAliasDb, 2) + " dB, gain=" + fmt(suppressionDb, 2) + " dB");
    }

    // 4. 3-Band OTT Upward & Downward Leveling
    {
        MultibandOttSmash ott;
        ott.prepare(kSr);

        auto runOtt = [&](float amp) {
            ott.reset();
            constexpr size_t kN = 16384;
            std::vector<float> L(kN), R(kN);
            for (size_t i = 0; i < kN; ++i) {
                const double t = static_cast<double>(i) / kSr;
                const float s = amp * (0.33f * std::sin(static_cast<float>(kTwoPiDouble * 70.0 * t))
                                     + 0.33f * std::sin(static_cast<float>(kTwoPiDouble * 800.0 * t))
                                     + 0.33f * std::sin(static_cast<float>(kTwoPiDouble * 5000.0 * t)));
                L[i] = s;
                R[i] = s;
            }
            const double inRms = rmsInRange(L, 8192, kN);
            ott.processBlock(L.data(), R.data(), static_cast<int>(kN), 1.0f);
            const double outRms = rmsInRange(L, 8192, kN);
            return 20.0 * std::log10(std::max(outRms, 1e-12) / std::max(inRms, 1e-12));
        };

        const double quietGainDb = runOtt(0.025f); // ~ -38 dBFS RMS -> upward lift
        const double loudGainDb  = runOtt(0.95f);  // ~ -7 dBFS RMS  -> downward compression
        check(quietGainDb > 4.0 && loudGainDb < -1.0,
              "T09d: 3-band OTT performs upward lift on quiet signals and downward compression on loud signals",
              "quietGain=" + fmt(quietGainDb, 2) + " dB, loudGain=" + fmt(loudGainDb, 2) + " dB");
    }

    // 5. DubEchoSync BPM-Locked Delay Taps (dotted-8th L / 8th R)
    {
        MultiModeStereoSpace space;
        space.prepare(kSr);
        constexpr size_t kN = 32768;
        std::vector<float> L(kN, 0.0f), R(kN, 0.0f);
        // Settle mix smoother with 4096 samples of silence first
        std::vector<float> warmL(4096, 0.0f), warmR(4096, 0.0f);
        space.processBlock(warmL.data(), warmR.data(), 4096, SpaceMode::DubEchoSync, 1.0f, 120.0f);

        // Inject crisp 12-sample 2 kHz burst at index 0
        for (size_t i = 0; i < 12; ++i) {
            const float s = 0.8f * std::sin(static_cast<float>(kTwoPiDouble * 2000.0 * static_cast<double>(i) / kSr));
            L[i] = s;
            R[i] = s;
        }
        space.processBlock(L.data(), R.data(), static_cast<int>(kN), SpaceMode::DubEchoSync, 1.0f, 120.0f);

        auto findPeakIndex = [](const std::vector<float>& buf, size_t lo, size_t hi) {
            size_t bestIdx = lo;
            float bestVal = 0.0f;
            for (size_t i = lo; i < hi; ++i) {
                if (std::abs(buf[i]) > bestVal) {
                    bestVal = std::abs(buf[i]);
                    bestIdx = i;
                }
            }
            return std::pair<size_t, float>{ bestIdx, bestVal };
        };

        // At 120 BPM @ 48 kHz: dotted-8th L = 0.75 * 24000 = 18000 samples, 8th R = 0.50 * 24000 = 12000 samples
        const auto [tapL, valL] = findPeakIndex(L, 8000, 24000);
        const auto [tapR, valR] = findPeakIndex(R, 8000, 24000);
        const bool okTaps = (valL > 0.1f && valR > 0.1f)
            && (std::abs(static_cast<int>(tapL) - 18000) <= 32)
            && (std::abs(static_cast<int>(tapR) - 12000) <= 32);
        check(okTaps,
              "T09e: DubEchoSync locks L (dotted-8th) & R (8th) delay taps to Master BPM",
              "tapL=" + std::to_string(tapL) + " (exp ~18000), tapR=" + std::to_string(tapR) + " (exp ~12000)");
    }

    // 6. processKickDuck Gain Reduction Depth
    {
        GrimeFxChain fx;
        fx.prepare(kSr, 512);
        constexpr size_t kN = 16384; // ~341 ms (> 2.2x 140 ms duck release tau)
        std::vector<float> L(kN, 0.5f), R(kN, 0.5f), kEnv(kN, 0.0f);
        for (size_t i = 0; i < 1024; ++i) kEnv[i] = 1.0f;
        fx.processKickDuck(L.data(), R.data(), kEnv.data(), static_cast<int>(kN), 1.0f);

        const float duckedMin = std::abs(L[1000]);
        const float recovered = std::abs(L[kN - 1]);
        const double duckDb = 20.0 * std::log10(std::max<double>(duckedMin, 1e-6) / 0.5);
        check(duckDb < -18.0 && fx.getDuckGainReduction() > 0.88f && recovered > 0.40f,
              "T09f: processKickDuck delivers deep sidechain ducking (> 18 dB) and smooth release",
              "duckDepth=" + fmt(duckDb, 2) + " dB, GR=" + fmt(fx.getDuckGainReduction(), 3) + ", recov=" + fmt(recovered, 3));
    }

    // 7. Hermite True-Peak Limiter Strict <= 0.988 Ceiling (including ISP worst-case +45 deg fs/4 signal)
    {
        GrimeFxChain fx;
        fx.prepare(kSr, 512);
        Hx64Parameters p {};
        p.powerState    = true;
        p.masterTrimDb  = 12.0f; // +12 dB trim on already hot inputs!
        p.limiterEnable = true;

        constexpr size_t kN = 8192;
        std::vector<float> bL(kN), bR(kN), pL(kN, 0.0f), pR(kN, 0.0f), outL(kN), outR(kN);
        for (size_t i = 0; i < kN; ++i) {
            if (i < 4096) {
                // Worst-case +45 deg fs/4 inter-sample peak signal (+1,+1,-1,-1) * 2.5
                const double ph = kTwoPiDouble * 0.25 * static_cast<double>(i) + (kPiDouble * 0.25);
                bL[i] = static_cast<float>(2.5 * std::sin(ph));
                bR[i] = static_cast<float>(2.5 * std::cos(ph));
            } else {
                // Hot broadband burst + spike
                bL[i] = (i == 5000) ? 12.0f : (3.0f * std::sin(static_cast<float>(kTwoPiDouble * 317.0 * i / kSr)));
                bR[i] = (i == 5000) ? -12.0f : (3.0f * std::cos(static_cast<float>(kTwoPiDouble * 523.0 * i / kSr)));
            }
        }
        fx.processMaster(bL.data(), bR.data(), pL.data(), pR.data(), outL.data(), outR.data(), static_cast<int>(kN), p);

        float maxSamplePeak = 0.0f;
        float maxSteadyIsp = 0.0f;
        for (size_t i = 0; i < kN; ++i) {
            maxSamplePeak = std::max(maxSamplePeak, std::max(std::abs(outL[i]), std::abs(outR[i])));
            if (i >= 128 && i + 2 < 4096) {
                for (int sub = 1; sub <= 3; ++sub) {
                    const float mu = static_cast<float>(sub) * 0.25f;
                    maxSteadyIsp = std::max(maxSteadyIsp, std::abs(interpolateHermite4P3O(outL[i - 1], outL[i], outL[i + 1], outL[i + 2], mu)));
                    maxSteadyIsp = std::max(maxSteadyIsp, std::abs(interpolateHermite4P3O(outR[i - 1], outR[i], outR[i + 1], outR[i + 2], mu)));
                }
            }
        }
        check(maxSamplePeak <= 0.98801f && maxSteadyIsp <= 0.9885f,
              "T09g: Hermite True-Peak Limiter enforces strict <= 0.988 ceiling (sample & steady ISP)",
              "maxSamplePeak=" + fmt(maxSamplePeak, 6) + ", maxSteadyISP=" + fmt(maxSteadyIsp, 6));
    }
}

// ============================================================================
// T10: Raw Stereo Sampler, Clean DRY<->FX Bypass, 4-Mode A/B Combiner, Loop & KeyTrack
// ============================================================================
void testRawStereoSamplerAndCombiner() {
    constexpr double kSr = 48000.0;

    auto makeRawSine = [&](int numFrames, double freqL, double freqR, float ampL, float ampR, float f0Hz) {
        RawSampleBuffer buf;
        buf.valid        = true;
        buf.sampleRate   = kSr;
        buf.numFrames    = numFrames;
        buf.detectedF0Hz = f0Hz;
        buf.left.resize(static_cast<size_t>(numFrames));
        buf.right.resize(static_cast<size_t>(numFrames));
        for (int i = 0; i < numFrames; ++i) {
            const double t = static_cast<double>(i) / kSr;
            buf.left[static_cast<size_t>(i)]  = ampL * static_cast<float>(std::sin(kTwoPiDouble * freqL * t));
            buf.right[static_cast<size_t>(i)] = ampR * static_cast<float>(std::sin(kTwoPiDouble * freqR * t));
        }
        return buf;
    };

    auto renderNote = [&](Hx64Engine& eng, int midiNote, size_t totalSamples,
                          std::vector<float>& outL, std::vector<float>& outR) {
        outL.assign(totalSamples, 0.0f);
        outR.assign(totalSamples, 0.0f);
        eng.reset();
        eng.handleNoteOn(midiNote, 1.0f, false);
        size_t off = 0;
        while (off < totalSamples) {
            const int n = static_cast<int>(std::min<size_t>(256, totalSamples - off));
            eng.processBlock(outL.data() + off, outR.data() + off, n, false, 0.0, 0.0);
            off += static_cast<size_t>(n);
        }
    };

    auto engine = std::make_unique<Hx64Engine>();
    engine->prepare(kSr, 256);

    // 1. T10a: RAW CLEAN (rawBlend=1.0, fxSend=0.0) bypasses extreme destructive FX vs fxSend=1.0
    {
        engine->getRawSampleSlot(0).publish(makeRawSine(48000, 1000.0, 1000.0, 0.70f, 0.70f, 1000.0f));
        engine->getRawSampleSlot(1).clear();

        Hx64Parameters p {};
        p.powerState     = true;
        p.seqPlaying     = false;
        p.masterTrimDb   = 0.0f;
        p.limiterEnable  = true;
        p.bassLevel      = 0.90f;
        p.subLevel       = 0.0f;
        p.bassAttack     = 0.001f;
        p.bassSustain    = 1.0f;
        p.bassRelease    = 0.05f;
        // Extreme destructive FX chain (80 Hz LP24 + max HardScream + max OTT + 80% MetallicSlap)
        p.zdfFilterMode  = ZdfFilterMode::LP24Fat;
        p.zdfCutoff      = 80.0f;
        p.zdfResonance   = 0.65f;
        p.grimeMode      = GrimeMode::HardScream;
        p.grimeDrive     = 1.0f;
        p.grimeSubBypass = false;
        p.ottSmash       = 1.0f;
        p.spaceMode      = SpaceMode::MetallicSlap;
        p.chorusMix      = 0.80f;
        engine->setParameters(p);

        RawSampleConfig dryCfg;
        dryCfg.rawBlend    = 1.0f;
        dryCfg.combineMode = SampleCombineMode::Crossfade;
        dryCfg.fxSend      = 0.0f;
        dryCfg.loopEnabled = true;
        dryCfg.keyTrack    = false;
        engine->setRawSampleConfig(dryCfg);

        std::vector<float> dryL, dryR, fxL, fxR;
        renderNote(*engine, 60, 8192, dryL, dryR);
        const auto drySpec = computeBhSpectrumMag(dryL, 2048, 4096);
        const double dryFund = peakMagNearFreq(drySpec, 1000.0, kSr, 4096);
        double dryHarmSq = 0.0;
        for (int h = 2; h <= 6; ++h) {
            const double mh = peakMagNearFreq(drySpec, 1000.0 * static_cast<double>(h), kSr, 4096);
            dryHarmSq += mh * mh;
        }
        const double dryThdDb = 20.0 * std::log10(std::max(std::sqrt(dryHarmSq), 1e-12) / std::max(dryFund, 1e-12));
        const double dryRms   = rmsInRange(dryL, 2048, 6144);

        RawSampleConfig wetCfg = dryCfg;
        wetCfg.fxSend = 1.0f;
        engine->setRawSampleConfig(wetCfg);
        renderNote(*engine, 60, 8192, fxL, fxR);
        const auto fxSpec   = computeBhSpectrumMag(fxL, 2048, 4096);
        const double fxFund = peakMagNearFreq(fxSpec, 1000.0, kSr, 4096);
        const double attenDb = 20.0 * std::log10(std::max(dryFund, 1e-12) / std::max(fxFund, 1e-12));

        check(dryRms > 0.25 && dryThdDb < -55.0 && attenDb > 18.0,
              "T10a: RAW CLEAN (fxSend=0) cleanly bypasses extreme ZDF80Hz/HardScream/OTT/Space vs fxSend=1",
              "dryRms=" + fmt(dryRms, 3) + ", dryTHD=" + fmt(dryThdDb, 1) + " dB, fxSend1_1kAtten=" + fmt(attenDb, 1) + " dB");
    }

    // 2. T10b: All 4 SampleCombineModes (Crossfade, Layer, Splice, RingMod) produce finite distinct expected outputs
    {
        // Slot A: 300 Hz stereo-left-leaning; Slot B: 750 Hz stereo-right-leaning (1.0 s @ 48 kHz)
        engine->getRawSampleSlot(0).publish(makeRawSine(48000, 300.0, 300.0, 0.78f, 0.45f, 300.0f));
        engine->getRawSampleSlot(1).publish(makeRawSine(48000, 750.0, 750.0, 0.45f, 0.78f, 750.0f));

        Hx64Parameters p {};
        p.powerState    = true;
        p.seqPlaying    = false;
        p.bassLevel     = 0.90f;
        p.subLevel      = 0.0f;
        p.morphAb       = 0.50f;
        p.bassAttack    = 0.001f;
        p.bassSustain   = 1.0f;
        p.masterTrimDb  = 0.0f;
        p.limiterEnable = true;
        engine->setParameters(p);

        auto renderMode = [&](SampleCombineMode mode, float morph, std::vector<float>& L, std::vector<float>& R) {
            p.morphAb = morph;
            engine->setParameters(p);
            RawSampleConfig cfg;
            cfg.rawBlend    = 1.0f;
            cfg.combineMode = mode;
            cfg.fxSend      = 0.0f;
            cfg.loopEnabled = false;
            cfg.loopB       = false;
            cfg.keyTrack    = false;
            cfg.keyTrackB   = false;
            engine->setRawSampleConfig(cfg);
            renderNote(*engine, 60, 40960, L, R);
        };

        std::vector<float> xf0L, xf0R, xf1L, xf1R, xfL, xfR, lay0L, lay0R, splL, splR, rmL, rmR;
        renderMode(SampleCombineMode::Crossfade, 0.00f, xf0L, xf0R);
        renderMode(SampleCombineMode::Crossfade, 1.00f, xf1L, xf1R);
        renderMode(SampleCombineMode::Crossfade, 0.50f, xfL, xfR);
        renderMode(SampleCombineMode::Layer,     0.00f, lay0L, lay0R);
        renderMode(SampleCombineMode::Splice,    0.50f, splL, splR);
        renderMode(SampleCombineMode::RingMod,   0.85f, rmL, rmR);

        // Verify all 4 finite
        auto allFinite = [](const std::vector<float>& v) {
            for (float x : v) {
                if (!isFinite(x)) return false;
            }
            return true;
        };
        const bool finiteOk = allFinite(xf0L) && allFinite(xf1L) && allFinite(xfL) && allFinite(xfR)
                           && allFinite(lay0L) && allFinite(lay0R) && allFinite(splL) && allFinite(splR)
                           && allFinite(rmL) && allFinite(rmR);

        // Crossfade sweeps cleanly: m=0 -> pure A (300 Hz), m=1 -> pure B (750 Hz), m=0.5 -> both
        const auto xf0Spec  = computeBhSpectrumMag(xf0L, 4096, 4096);
        const auto xf1Spec  = computeBhSpectrumMag(xf1R, 4096, 4096);
        const auto xfSpec   = computeBhSpectrumMag(xfL, 4096, 4096);
        const bool xfOk = (peakMagNearFreq(xf0Spec, 300.0, kSr, 4096) > 0.25)
                       && (peakMagNearFreq(xf0Spec, 750.0, kSr, 4096) < 1e-3)
                       && (peakMagNearFreq(xf1Spec, 750.0, kSr, 4096) > 0.25)
                       && (peakMagNearFreq(xf1Spec, 300.0, kSr, 4096) < 1e-3)
                       && (peakMagNearFreq(xfSpec,  300.0, kSr, 4096) > 0.15)
                       && (peakMagNearFreq(xfSpec,  750.0, kSr, 4096) > 0.08);

        // Layer at m=0.0 stacks BOTH Slot A & Slot B simultaneously (distinct from Crossfade m=0.0!)
        const auto laySpec = computeBhSpectrumMag(lay0L, 4096, 4096);
        const double lay300 = peakMagNearFreq(laySpec, 300.0, kSr, 4096);
        const double lay750 = peakMagNearFreq(laySpec, 750.0, kSr, 4096);
        const bool layOk = (lay300 > 0.20) && (lay750 > 0.08);

        // Splice: early window (< 24000) dominated by 300 Hz (Slot A); late window (> 28000) dominated by 750 Hz (Slot B)
        const auto splEarly = computeBhSpectrumMag(splL, 4096, 4096);
        const auto splLate  = computeBhSpectrumMag(splR, 30000, 4096);
        const double splEarly300 = peakMagNearFreq(splEarly, 300.0, kSr, 4096);
        const double splEarly750 = peakMagNearFreq(splEarly, 750.0, kSr, 4096);
        const double splLate300  = peakMagNearFreq(splLate, 300.0, kSr, 4096);
        const double splLate750  = peakMagNearFreq(splLate, 750.0, kSr, 4096);
        const bool splOk = (splEarly300 > 5.0 * splEarly750) && (splLate750 > 5.0 * splLate300);

        // RingMod: generates difference (450 Hz) & sum (1050 Hz) intermodulation sidebands absent in Layer
        const auto rmSpec  = computeBhSpectrumMag(rmL, 4096, 4096);
        const double rm450   = peakMagNearFreq(rmSpec, 450.0, kSr, 4096);
        const double rm1050  = peakMagNearFreq(rmSpec, 1050.0, kSr, 4096);
        const double lay450  = peakMagNearFreq(laySpec, 450.0, kSr, 4096);
        const bool rmOk = (rm450 > 0.05) && (rm1050 > 0.05) && (rm450 > 20.0 * std::max(lay450, 1e-6));

        // Pairwise waveform distinctness across all 4 modes
        auto l2Diff = [](const std::vector<float>& a, const std::vector<float>& b) {
            double s = 0.0;
            const size_t n = std::min(a.size(), b.size());
            for (size_t i = 0; i < n; ++i) {
                const double d = static_cast<double>(a[i]) - static_cast<double>(b[i]);
                s += d * d;
            }
            return std::sqrt(s / static_cast<double>(n));
        };
        const bool distinctOk = (l2Diff(xf0L, lay0L) > 0.05) && (l2Diff(xfL, splL) > 0.05)
                             && (l2Diff(xfL, rmL) > 0.05) && (l2Diff(lay0L, splL) > 0.05)
                             && (l2Diff(lay0L, rmL) > 0.05) && (l2Diff(splL, rmL) > 0.05);

        check(finiteOk && xfOk && layOk && splOk && rmOk && distinctOk,
              "T10b: All 4 SampleCombineModes (Crossfade, Layer, Splice, RingMod) finite, expected spectra & distinct",
              "lay0_300/750=" + fmt(lay300, 3) + "/" + fmt(lay750, 3)
                  + ", splEarly=" + fmt(splEarly300, 3) + "/" + fmt(splEarly750, 4)
                  + ", splLate=" + fmt(splLate750, 3) + "/" + fmt(splLate300, 4)
                  + ", rm450/1050=" + fmt(rm450, 3) + "/" + fmt(rm1050, 3));
    }

    // 3. T10c: loopEnabled (sustain vs clean one-shot silence) & keyTrack (original pitch vs semitone tracking)
    {
        // Short 0.25 s (12000 samples @ 48 kHz) 220 Hz (A3 = MIDI 57) stereo buffer
        engine->getRawSampleSlot(0).publish(makeRawSine(12000, 220.0, 220.0, 0.75f, 0.75f, 220.0f));
        engine->getRawSampleSlot(1).clear();

        Hx64Parameters p {};
        p.powerState    = true;
        p.seqPlaying    = false;
        p.bassLevel     = 0.90f;
        p.subLevel      = 0.0f;
        p.bassAttack    = 0.001f;
        p.bassSustain   = 1.0f;
        p.masterTrimDb  = 0.0f;
        p.limiterEnable = true;
        engine->setParameters(p);

        // Loop ON vs Loop OFF over 0.60 s (28800 samples, > 2x sample length)
        RawSampleConfig cfg;
        cfg.rawBlend    = 1.0f;
        cfg.combineMode = SampleCombineMode::Crossfade;
        cfg.fxSend      = 0.0f;
        cfg.loopEnabled = true;
        cfg.keyTrack    = false;
        engine->setRawSampleConfig(cfg);

        std::vector<float> loopL, loopR, shotL, shotR;
        renderNote(*engine, 57, 28800, loopL, loopR);
        const double loopTailRms = rmsInRange(loopL, 20480, 26624);

        cfg.loopEnabled = false;
        engine->setRawSampleConfig(cfg);
        renderNote(*engine, 57, 28800, shotL, shotR);
        const double shotTailRms = rmsInRange(shotL, 20480, 26624);

        // keyTrack=false vs keyTrack=true across MIDI 57 (A3) and MIDI 69 (A4, +12 st)
        cfg.loopEnabled = true;
        cfg.keyTrack    = false;
        engine->setRawSampleConfig(cfg);
        std::vector<float> fixed57L, fixed57R, fixed69L, fixed69R;
        renderNote(*engine, 57, 12288, fixed57L, fixed57R);
        renderNote(*engine, 69, 12288, fixed69L, fixed69R);
        const double fFixed57 = dominantFreqHz(fixed57L, 2048, 4096, kSr, 80.0, 1200.0);
        const double fFixed69 = dominantFreqHz(fixed69L, 2048, 4096, kSr, 80.0, 1200.0);

        cfg.keyTrack = true;
        engine->setRawSampleConfig(cfg);
        std::vector<float> trk57L, trk57R, trk69L, trk69R;
        renderNote(*engine, 57, 12288, trk57L, trk57R);
        renderNote(*engine, 69, 12288, trk69L, trk69R);
        const double fTrk57 = dominantFreqHz(trk57L, 2048, 4096, kSr, 80.0, 1200.0);
        const double fTrk69 = dominantFreqHz(trk69L, 2048, 4096, kSr, 80.0, 1200.0);

        const bool loopOk     = (loopTailRms > 0.20) && (shotTailRms < 1e-4);
        const bool fixedOk    = (std::abs(fFixed57 - 220.0) < 8.0) && (std::abs(fFixed69 - 220.0) < 8.0);
        const double trkRatio = fTrk69 / std::max(fTrk57, 1.0);
        const bool trkOk      = (std::abs(fTrk57 - 220.0) < 8.0) && (std::abs(trkRatio - 2.0) < 0.04);

        check(loopOk && fixedOk && trkOk,
              "T10c: Raw sampler loopEnabled sustain/one-shot & keyTrack fixed-vs-semitone pitch tracking",
              "loopTail=" + fmt(loopTailRms, 3) + ", shotTail=" + fmt(shotTailRms, 6)
                  + ", fixed=" + fmt(fFixed57, 1) + "/" + fmt(fFixed69, 1) + "Hz"
                  + ", keyTrack=" + fmt(fTrk57, 1) + "/" + fmt(fTrk69, 1) + "Hz (ratio=" + fmt(trkRatio, 3) + ")");
    }

    // 4. T10d: Vocoder (SampleCombineMode::Vocode) — Raw 16-band formant transfer, swapRoles & 64-partial additive Vocode
    {
        // Modulator (Slot A): pure 1200 Hz formant tone; Carrier (Slot B): broadband harmonic saw (100 Hz, k=1..40)
        RawSampleBuffer modBuf = makeRawSine(48000, 1200.0, 1200.0, 0.80f, 0.80f, 1200.0f);
        RawSampleBuffer carBuf;
        carBuf.valid        = true;
        carBuf.sampleRate   = kSr;
        carBuf.numFrames    = 48000;
        carBuf.detectedF0Hz = 100.0f;
        carBuf.left.resize(48000);
        carBuf.right.resize(48000);
        for (int i = 0; i < 48000; ++i) {
            const double t = static_cast<double>(i) / kSr;
            double s = 0.0;
            for (int k = 1; k <= 40; ++k) {
                s += (1.0 / std::sqrt(static_cast<double>(k))) * std::sin(kTwoPiDouble * 100.0 * static_cast<double>(k) * t);
            }
            const float val = static_cast<float>(s * 0.14);
            carBuf.left[static_cast<size_t>(i)]  = val;
            carBuf.right[static_cast<size_t>(i)] = val * 0.92f;
        }

        engine->getRawSampleSlot(0).publish(modBuf);
        engine->getRawSampleSlot(1).publish(carBuf);

        Hx64Parameters p {};
        p.powerState    = true;
        p.seqPlaying    = false;
        p.bassLevel     = 0.90f;
        p.subLevel      = 0.0f;
        p.morphAb       = 1.0f;
        p.bassAttack    = 0.001f;
        p.bassSustain   = 1.0f;
        p.masterTrimDb  = 0.0f;
        p.limiterEnable = true;
        engine->setParameters(p);

        RawSampleConfig cfg;
        cfg.rawBlend    = 1.0f;
        cfg.combineMode = SampleCombineMode::Vocode;
        cfg.fxSend      = 0.0f;
        cfg.loopEnabled = true;
        cfg.loopB       = true;
        cfg.keyTrack    = false;
        cfg.keyTrackB   = false;
        cfg.swapRoles   = false;
        engine->setRawSampleConfig(cfg);

        std::vector<float> vocL, vocR, swapL, swapR;
        renderNote(*engine, 60, 12288, vocL, vocR);

        cfg.swapRoles = true;
        engine->setRawSampleConfig(cfg);
        renderNote(*engine, 60, 12288, swapL, swapR);

        auto bandEnergy = [&](const std::vector<double>& mag, double loHz, double hiHz) {
            const size_t loBin = std::max<size_t>(1, static_cast<size_t>(std::floor(loHz * 4096.0 / kSr)));
            const size_t hiBin = std::min<size_t>(mag.size() - 1, static_cast<size_t>(std::ceil(hiHz * 4096.0 / kSr)));
            double sumSq = 0.0;
            for (size_t b = loBin; b <= hiBin; ++b) {
                sumSq += mag[b] * mag[b];
            }
            return std::sqrt(sumSq);
        };

        const auto vocSpec = computeBhSpectrumMag(vocL, 4096, 4096);
        const double e1200 = bandEnergy(vocSpec, 950.0, 1500.0);
        const double e300  = bandEnergy(vocSpec, 180.0, 420.0);
        const double formantTiltDb = 20.0 * std::log10(std::max(e1200, 1e-12) / std::max(e300, 1e-12));

        bool finiteVoc = true;
        double swapDiffSq = 0.0;
        for (size_t i = 0; i < vocL.size(); ++i) {
            if (!isFinite(vocL[i]) || !isFinite(vocR[i]) || !isFinite(swapL[i]) || !isFinite(swapR[i])) {
                finiteVoc = false;
            }
            const double d = static_cast<double>(vocL[i]) - static_cast<double>(swapL[i]);
            swapDiffSq += d * d;
        }
        const double swapDiff = std::sqrt(swapDiffSq / static_cast<double>(vocL.size()));

        // Additive 64-partial Vocode check (rawBlend=0, baseSpectrum=MorphAB, Modulator peaked at partial 8)
        SpectralSampleData addMod;
        SpectralSampleData addCar;
        addMod.clear();
        addCar.clear();
        addMod.valid = true;
        addCar.valid = true;
        addMod.detectedF0Hz = 110.0f;
        addCar.detectedF0Hz = 110.0f;
        for (size_t f = 0; f < kNumSpectralFrames; ++f) {
            for (size_t k = 0; k < 16; ++k) {
                addCar.ampL[f][k] = 0.50f;
                addCar.ampR[f][k] = 0.50f;
                const float modAmp = (k >= 6 && k <= 9) ? 1.0f : 0.015f;
                addMod.ampL[f][k] = modAmp;
                addMod.ampR[f][k] = modAmp;
            }
        }
        engine->getSampleSlot(0).publish(addMod);
        engine->getSampleSlot(1).publish(addCar);

        Hx64Parameters addP = p;
        addP.baseSpectrum = BaseSpectrumType::MorphAB;
        addP.morphAb      = 1.0f;
        addP.specCutoff   = 18000.0f;
        addP.zdfCutoff    = 18000.0f;
        addP.grimeDrive   = 0.0f;
        addP.ottSmash     = 0.0f;
        addP.chorusMix    = 0.0f;
        engine->setParameters(addP);

        RawSampleConfig addCfg;
        addCfg.rawBlend    = 0.0f;
        addCfg.combineMode = SampleCombineMode::Vocode;
        addCfg.fxSend      = 1.0f;
        addCfg.swapRoles   = false;
        engine->setRawSampleConfig(addCfg);

        std::vector<float> addL, addR;
        renderNote(*engine, 45, 12288, addL, addR); // A2 = 110 Hz -> partial 2 = 220 Hz, partial 8 = 880 Hz
        const auto addSpec = computeBhSpectrumMag(addL, 4096, 4096);
        const double addP8 = peakMagNearFreq(addSpec, 880.0, kSr, 4096);
        const double addP2 = peakMagNearFreq(addSpec, 220.0, kSr, 4096);
        const double addTiltDb = 20.0 * std::log10(std::max(addP8, 1e-12) / std::max(addP2, 1e-12));

        check(finiteVoc && formantTiltDb > 8.0 && swapDiff > 0.05 && addTiltDb > 8.0,
              "T10d: Vocode mode (raw 16-band formant transfer, swapRoles, and 64-partial additive Vocode)",
              "rawTilt=" + fmt(formantTiltDb, 1) + " dB, swapDiff=" + fmt(swapDiff, 3)
                  + ", addVocTilt=" + fmt(addTiltDb, 1) + " dB");
    }

    // 5. T10e: Cross-FM (SampleCombineMode::CrossFm) — audio-rate sidebands scaling with morphAb & swapRoles
    {
        // Modulator (Slot A) = 150 Hz; Carrier (Slot B) = 600 Hz -> sidebands at 450 Hz & 750 Hz
        engine->getRawSampleSlot(0).publish(makeRawSine(48000, 150.0, 150.0, 0.80f, 0.80f, 150.0f));
        engine->getRawSampleSlot(1).publish(makeRawSine(48000, 600.0, 600.0, 0.80f, 0.80f, 600.0f));

        Hx64Parameters p {};
        p.powerState    = true;
        p.seqPlaying    = false;
        p.bassLevel     = 0.90f;
        p.subLevel      = 0.0f;
        p.bassAttack    = 0.001f;
        p.bassSustain   = 1.0f;
        p.masterTrimDb  = 0.0f;
        p.limiterEnable = true;

        RawSampleConfig cfg;
        cfg.rawBlend    = 1.0f;
        cfg.combineMode = SampleCombineMode::CrossFm;
        cfg.fxSend      = 0.0f;
        cfg.loopEnabled = true;
        cfg.loopB       = true;
        cfg.keyTrack    = false;
        cfg.keyTrackB   = false;
        cfg.swapRoles   = false;
        engine->setRawSampleConfig(cfg);

        auto sumUpperSidebands = [&](const std::vector<double>& spec) {
            // Higher-order FM sidebands fc + k*fm for k=2..6 (900, 1050, 1200, 1350, 1500 Hz)
            double s = 0.0;
            for (int k = 2; k <= 6; ++k) {
                const double m = peakMagNearFreq(spec, 600.0 + 150.0 * static_cast<double>(k), kSr, 4096);
                s += m * m;
            }
            return std::sqrt(s);
        };

        p.morphAb = 0.05f;
        engine->setParameters(p);
        std::vector<float> lowL, lowR;
        renderNote(*engine, 60, 12288, lowL, lowR);
        const auto lowSpec = computeBhSpectrumMag(lowL, 4096, 4096);
        const double lowSb450  = peakMagNearFreq(lowSpec, 450.0, kSr, 4096);
        const double lowSb750  = peakMagNearFreq(lowSpec, 750.0, kSr, 4096);
        const double lowHiOrd  = sumUpperSidebands(lowSpec);

        p.morphAb = 0.95f;
        engine->setParameters(p);
        std::vector<float> hiL, hiR;
        renderNote(*engine, 60, 12288, hiL, hiR);
        const auto hiSpec = computeBhSpectrumMag(hiL, 4096, 4096);
        const double hiSb450 = peakMagNearFreq(hiSpec, 450.0, kSr, 4096);
        const double hiSb750 = peakMagNearFreq(hiSpec, 750.0, kSr, 4096);
        const double hiHiOrd = sumUpperSidebands(hiSpec);

        cfg.swapRoles = true;
        engine->setRawSampleConfig(cfg);
        std::vector<float> swL, swR;
        renderNote(*engine, 60, 12288, swL, swR);

        bool finiteFm = true;
        double swDiffSq = 0.0;
        for (size_t i = 0; i < hiL.size(); ++i) {
            if (!isFinite(hiL[i]) || !isFinite(hiR[i]) || !isFinite(swL[i]) || !isFinite(swR[i])) {
                finiteFm = false;
            }
            const double d = static_cast<double>(hiL[i]) - static_cast<double>(swL[i]);
            swDiffSq += d * d;
        }
        const double swDiff = std::sqrt(swDiffSq / static_cast<double>(hiL.size()));

        check(finiteFm && lowSb450 > 0.08 && lowSb750 > 0.08
                  && hiSb450 > 0.08 && hiSb750 > 0.08
                  && hiHiOrd > lowHiOrd * 2.5 && swDiff > 0.05,
              "T10e: CrossFm creates audio-rate carrier sidebands expanding Bessel bandwidth with morphAb & swapRoles",
              "sb450/750(hi)=" + fmt(hiSb450, 3) + "/" + fmt(hiSb750, 3)
                  + ", upperOrd(low->hi)=" + fmt(lowHiOrd, 3) + "->" + fmt(hiHiOrd, 3)
                  + ", swapDiff=" + fmt(swDiff, 3));
    }

    // 6. T10f: Per-slot mixer (gainA/B & tuneA/B across keyTrack=false and keyTrack=true)
    {
        // Use 0.25 amplitude so gain=2.0 stays well below True-Peak limiter knee for exact 2.0x scaling
        engine->getRawSampleSlot(0).publish(makeRawSine(24000, 220.0, 220.0, 0.25f, 0.25f, 220.0f));
        engine->getRawSampleSlot(1).clear();

        Hx64Parameters p {};
        p.powerState    = true;
        p.seqPlaying    = false;
        p.bassLevel     = 0.90f;
        p.subLevel      = 0.0f;
        p.bassAttack    = 0.001f;
        p.bassSustain   = 1.0f;
        p.masterTrimDb  = 0.0f;
        p.limiterEnable = true;
        engine->setParameters(p);

        RawSampleConfig cfg;
        cfg.rawBlend    = 1.0f;
        cfg.combineMode = SampleCombineMode::Crossfade;
        cfg.fxSend      = 0.0f;
        cfg.loopEnabled = true;
        cfg.keyTrack    = false;

        std::vector<float> g0L, g0R, g1L, g1R, g2L, g2R;
        cfg.gainA = 0.0f;
        engine->setRawSampleConfig(cfg);
        renderNote(*engine, 57, 8192, g0L, g0R);
        const double rmsG0 = rmsInRange(g0L, 2048, 6144);

        cfg.gainA = 1.0f;
        engine->setRawSampleConfig(cfg);
        renderNote(*engine, 57, 8192, g1L, g1R);
        const double rmsG1 = rmsInRange(g1L, 2048, 6144);

        cfg.gainA = 2.0f;
        engine->setRawSampleConfig(cfg);
        renderNote(*engine, 57, 8192, g2L, g2R);
        const double rmsG2 = rmsInRange(g2L, 2048, 6144);
        const double gainRatio = rmsG2 / std::max(rmsG1, 1e-9);

        // tuneA = +12.0 st doubles playback frequency under BOTH keyTrack=false & keyTrack=true
        cfg.gainA = 1.0f;
        cfg.tuneA = 12.0f;
        cfg.keyTrack = false;
        engine->setRawSampleConfig(cfg);
        std::vector<float> tFixL, tFixR, tTrkL, tTrkR;
        renderNote(*engine, 57, 12288, tFixL, tFixR);
        const double fTuneFix = dominantFreqHz(tFixL, 2048, 4096, kSr, 80.0, 1200.0);

        cfg.keyTrack = true;
        engine->setRawSampleConfig(cfg);
        renderNote(*engine, 57, 12288, tTrkL, tTrkR); // A3 (220 Hz root) + 12 st tuneA -> 440 Hz
        const double fTuneTrk = dominantFreqHz(tTrkL, 2048, 4096, kSr, 80.0, 1200.0);

        check(rmsG0 < 1e-5 && std::abs(gainRatio - 2.0) < 0.05
                  && std::abs(fTuneFix - 440.0) < 8.0 && std::abs(fTuneTrk - 440.0) < 8.0,
              "T10f: Per-slot gainA (0/1/2x) & tuneA (+12st in keyTrack false/true) exact",
              "rmsG0=" + fmt(rmsG0, 6) + ", g2/g1=" + fmt(gainRatio, 3)
                  + ", tuneFix=" + fmt(fTuneFix, 1) + "Hz, tuneTrk=" + fmt(fTuneTrk, 1) + "Hz");
    }

    // 7. T10g: Minimal Dub Techno Audit (Preset 12 patches-only pattern preservation + C3 Minor9th DubEchoSync tail)
    {
        engine->reset();
        auto userPat = GrooveSequencer::makeEmptyPatternHeap(2);
        userPat->bassSlots[2][6] = { true, 55, 0.91f, false, true, -1, false };
        userPat->percLanes[0][4].active = true;
        engine->setGroovePattern(*userPat);

        engine->applyFactoryPreset(11, false); // 12 DUB TECHNO MIN9 STAB (sound patch only!)
        auto afterPat = std::make_unique<GroovePattern>();
        engine->copyGroovePatternSnapshot(*afterPat);
        const bool patchPreservedPattern = afterPat->bassSlots[2][6].gate
                                        && (afterPat->bassSlots[2][6].midiNote == 55)
                                        && afterPat->percLanes[0][4].active
                                        && (afterPat->numBars == 2);

        auto p = engine->getParameters();
        p.powerState = true;
        p.seqPlaying = false;
        engine->setParameters(p);

        constexpr size_t kTotal = 120000; // 2.5 s @ 48 kHz
        std::vector<float> dubL(kTotal, 0.0f), dubR(kTotal, 0.0f);
        engine->handleNoteOn(48, 0.92f, false); // C3 Minor9th dub stab
        size_t off = 0;
        bool sentOff = false;
        while (off < kTotal) {
            if (!sentOff && off >= 5760) { // ~120 ms chord stab
                engine->handleNoteOff(48);
                sentOff = true;
            }
            const int n = static_cast<int>(std::min<size_t>(256, kTotal - off));
            engine->processBlock(dubL.data() + off, dubR.data() + off, n, false, 0.0, 0.0);
            off += static_cast<size_t>(n);
        }

        // Measure cascading DubEchoSync stereo tail well after stab release (0.60 s .. 1.90 s)
        const double tailRmsL = rmsInRange(dubL, 28800, 91200);
        const double tailRmsR = rmsInRange(dubR, 28800, 91200);
        double stereoDiffSq = 0.0;
        float maxPeak = 0.0f;
        bool allFin = true;
        for (size_t i = 0; i < kTotal; ++i) {
            if (!isFinite(dubL[i]) || !isFinite(dubR[i])) allFin = false;
            maxPeak = std::max(maxPeak, std::max(std::abs(dubL[i]), std::abs(dubR[i])));
            if (i >= 28800 && i < 91200) {
                const double d = static_cast<double>(dubL[i]) - static_cast<double>(dubR[i]);
                stereoDiffSq += d * d;
            }
        }
        const double stereoDiff = std::sqrt(stereoDiffSq / static_cast<double>(91200 - 28800));

        check(patchPreservedPattern && allFin && maxPeak <= 0.9885f && tailRmsL > 0.008 && tailRmsR > 0.008 && stereoDiff > 0.005,
              "T10g: Minimal Dub Techno (Preset 12 patches-only preservation & cascading stereo DubEchoSync tail)",
              "patPreserved=" + std::string(patchPreservedPattern ? "ok" : "FAIL")
                  + ", tailRmsL/R=" + fmt(tailRmsL, 4) + "/" + fmt(tailRmsR, 4)
                  + ", stereoDiff=" + fmt(stereoDiff, 4) + ", peak=" + fmt(maxPeak, 4));
    }
}

// ============================================================================
// T11: Auto-Gain Grime/OTT/Perc, 4th-Order Pro Vocoder, & 32-Bar Held-Note Seq
// ============================================================================
void testPhase3AudioQualityAnd32BarSeq() {
    constexpr double kSr = 48000.0;

    // 1. T11a: Auto-Gain-Compensated GRIME (all 5 modes <= ±1.5 dB), OTT (<= ±2.5 dB), Perc Drive (<= ±2.0 dB)
    {
        constexpr size_t kN = 28800; // 0.60 s so RMS auto-gain settles completely
        std::vector<float> srcL(kN), srcR(kN);
        for (size_t i = 0; i < kN; ++i) {
            const double t = static_cast<double>(i) / kSr;
            double s = 0.0;
            for (int h = 1; h <= 5; ++h) {
                s += (0.26 / static_cast<double>(h)) * std::sin(kTwoPiDouble * 220.0 * static_cast<double>(h) * t);
            }
            srcL[i] = static_cast<float>(s);
            srcR[i] = static_cast<float>(s * 0.95);
        }

        double maxGrimeDriftDb = 0.0;
        bool allGrimeHarmonicRise = true;
        double maxOttDriftDb = 0.0;

        auto runBassFx = [&](GrimeMode mode, float grimeDrive, float ottSmash,
                             double& outRms, double& outHfRms) {
            GrimeFxChain fx;
            fx.prepare(kSr, 256);
            Hx64Parameters p {};
            p.powerState     = true;
            p.zdfFilterMode  = ZdfFilterMode::LP12;
            p.zdfCutoff      = 18000.0f;
            p.zdfResonance   = 0.0f;
            p.grimeMode      = mode;
            p.grimeDrive     = grimeDrive;
            p.grimeTone      = 0.50f;
            p.grimeSubBypass = false;
            p.ottSmash       = ottSmash;
            p.chorusMix      = 0.0f;
            std::vector<float> L = srcL;
            std::vector<float> R = srcR;
            for (size_t off = 0; off < kN; off += 256) {
                const int n = static_cast<int>(std::min<size_t>(256, kN - off));
                fx.processBassChain(L.data() + off, R.data() + off, n, p, 0.0f);
            }
            outRms = rmsInRange(L, 14400, kN);
            const auto spec = computeBhSpectrumMag(L, 20480, 4096);
            double hfSq = 0.0;
            const size_t loBin = static_cast<size_t>(std::ceil(1500.0 * 4096.0 / kSr));
            const size_t hiBin = static_cast<size_t>(std::floor(12000.0 * 4096.0 / kSr));
            for (size_t b = loBin; b <= hiBin; ++b) {
                hfSq += spec[b] * spec[b];
            }
            outHfRms = std::sqrt(hfSq);
        };

        for (int m = 0; m < kNumGrimeModes; ++m) {
            const auto mode = static_cast<GrimeMode>(m);
            double rms0 = 0.0, hf0 = 0.0, rmsMid = 0.0, hfMid = 0.0, rms1 = 0.0, hf1 = 0.0;
            runBassFx(mode, 0.0f, 0.0f, rms0, hf0);
            runBassFx(mode, 0.5f, 0.0f, rmsMid, hfMid);
            runBassFx(mode, 1.0f, 0.0f, rms1, hf1);
            const double dMid = std::abs(20.0 * std::log10(std::max(rmsMid, 1e-9) / std::max(rms0, 1e-9)));
            const double d1   = std::abs(20.0 * std::log10(std::max(rms1, 1e-9) / std::max(rms0, 1e-9)));
            maxGrimeDriftDb = std::max(maxGrimeDriftDb, std::max(dMid, d1));
            if (hf1 <= hf0 * 1.4) {
                allGrimeHarmonicRise = false;
            }
        }

        {
            double rms0 = 0.0, hf0 = 0.0, rmsMid = 0.0, hfMid = 0.0, rms1 = 0.0, hf1 = 0.0;
            runBassFx(GrimeMode::TubeAsym, 0.0f, 0.0f, rms0, hf0);
            runBassFx(GrimeMode::TubeAsym, 0.0f, 0.5f, rmsMid, hfMid);
            runBassFx(GrimeMode::TubeAsym, 0.0f, 1.0f, rms1, hf1);
            maxOttDriftDb = std::max(
                std::abs(20.0 * std::log10(std::max(rmsMid, 1e-9) / std::max(rms0, 1e-9))),
                std::abs(20.0 * std::log10(std::max(rms1, 1e-9) / std::max(rms0, 1e-9))));
        }

        // Perc Drive loudness neutrality across 4-lane beat
        auto runPercDrive = [&](float percDrive) {
            PercEngine perc;
            perc.prepare(kSr, 256);
            Hx64Parameters p {};
            p.percMasterLevel = 0.85f;
            p.percGrimeDrive  = percDrive;
            p.percRoomMix     = 0.0f;
            p.kickLevel       = 0.90f;
            p.snareLevel      = 0.85f;
            p.hatLevel        = 0.70f;
            p.foleyLevel      = 0.70f;

            constexpr size_t kPercN = 32768;
            std::vector<float> pL(kPercN), pR(kPercN), kEnv(kPercN);
            for (size_t off = 0; off < kPercN; off += 256) {
                if ((off % 4096) == 0) {
                    perc.triggerLane(0, 0.92f);
                    perc.triggerLane(2, 0.70f);
                }
                if ((off % 8192) == 4096) {
                    perc.triggerLane(1, 0.88f);
                    perc.triggerLane(3, 0.75f);
                }
                perc.processBlock(pL.data() + off, pR.data() + off, kEnv.data() + off, 256, p, nullptr, nullptr);
            }
            return rmsInRange(pL, 0, kPercN);
        };
        const double pRms0   = runPercDrive(0.0f);
        const double pRmsMid = runPercDrive(0.5f);
        const double pRms1   = runPercDrive(1.0f);
        const double maxPercDriftDb = std::max(
            std::abs(20.0 * std::log10(std::max(pRmsMid, 1e-9) / std::max(pRms0, 1e-9))),
            std::abs(20.0 * std::log10(std::max(pRms1, 1e-9) / std::max(pRms0, 1e-9))));

        check(maxGrimeDriftDb <= 1.5 && allGrimeHarmonicRise && maxOttDriftDb <= 2.5 && maxPercDriftDb <= 2.0,
              "T11a: Auto-gain-compensated GRIME (5 modes <=1.5dB + harmonics), OTT (<=2.5dB), Perc Drive (<=2.0dB)",
              "maxGrime=" + fmt(maxGrimeDriftDb, 2) + " dB, maxOtt=" + fmt(maxOttDriftDb, 2)
                  + " dB, maxPerc=" + fmt(maxPercDriftDb, 2) + " dB");
    }

    // 2. T11b: 4th-Order Pro Vocoder (tilt > 20 dB, vocFocus, vocShift +6/-6, vocGrit) + Per-Slot Loop/KeyTrack
    {
        auto engine = std::make_unique<Hx64Engine>();
        engine->prepare(kSr, 256);

        auto renderNote = [&](int midiNote, size_t totalSamples, std::vector<float>& outL, std::vector<float>& outR) {
            outL.assign(totalSamples, 0.0f);
            outR.assign(totalSamples, 0.0f);
            engine->reset();
            engine->handleNoteOn(midiNote, 1.0f, false);
            for (size_t off = 0; off < totalSamples; off += 256) {
                const int n = static_cast<int>(std::min<size_t>(256, totalSamples - off));
                engine->processBlock(outL.data() + off, outR.data() + off, n, false, 0.0, 0.0);
            }
        };

        auto bandEnergy = [&](const std::vector<double>& mag, double loHz, double hiHz) {
            const size_t loBin = std::max<size_t>(1, static_cast<size_t>(std::floor(loHz * 4096.0 / kSr)));
            const size_t hiBin = std::min<size_t>(mag.size() - 1, static_cast<size_t>(std::ceil(hiHz * 4096.0 / kSr)));
            double sumSq = 0.0;
            for (size_t b = loBin; b <= hiBin; ++b) {
                sumSq += mag[b] * mag[b];
            }
            return std::sqrt(sumSq);
        };

        auto spectralCentroid = [&](const std::vector<double>& mag, double loHz, double hiHz) {
            const size_t loBin = std::max<size_t>(1, static_cast<size_t>(std::floor(loHz * 4096.0 / kSr)));
            const size_t hiBin = std::min<size_t>(mag.size() - 1, static_cast<size_t>(std::ceil(hiHz * 4096.0 / kSr)));
            double num = 0.0, den = 0.0;
            for (size_t b = loBin; b <= hiBin; ++b) {
                const double f = static_cast<double>(b) * (kSr / 4096.0);
                num += mag[b] * f;
                den += mag[b];
            }
            return (den > 1e-12) ? (num / den) : 0.0;
        };

        // Modulator (Slot A): 1200 Hz formant + 6000 Hz HF sibilance (for vocGrit check)
        // Carrier (Slot B): broadband harmonic saw up to 3.5 kHz (no 6 kHz energy so vocGrit rasp is cleanly measurable)
        RawSampleBuffer modBuf, modCleanBuf, carBuf;
        modBuf.valid = modCleanBuf.valid = carBuf.valid = true;
        modBuf.sampleRate = modCleanBuf.sampleRate = carBuf.sampleRate = kSr;
        modBuf.numFrames = modCleanBuf.numFrames = carBuf.numFrames = 48000;
        modBuf.detectedF0Hz = modCleanBuf.detectedF0Hz = 1200.0f;
        carBuf.detectedF0Hz = 100.0f;
        modBuf.left.resize(48000); modBuf.right.resize(48000);
        modCleanBuf.left.resize(48000); modCleanBuf.right.resize(48000);
        carBuf.left.resize(48000); carBuf.right.resize(48000);
        for (int i = 0; i < 48000; ++i) {
            const double t = static_cast<double>(i) / kSr;
            const float m1200 = static_cast<float>(0.72 * std::sin(kTwoPiDouble * 1200.0 * t));
            const float mFloor = static_cast<float>(0.07 * std::sin(kTwoPiDouble * 300.0 * t));
            const float m6k   = static_cast<float>(0.35 * std::sin(kTwoPiDouble * 6000.0 * t));
            modCleanBuf.left[static_cast<size_t>(i)]  = m1200 + mFloor;
            modCleanBuf.right[static_cast<size_t>(i)] = m1200 + mFloor;
            modBuf.left[static_cast<size_t>(i)]       = m1200 + m6k;
            modBuf.right[static_cast<size_t>(i)]      = m1200 + m6k;
            double cs = 0.0;
            for (int k = 1; k <= 34; ++k) {
                cs += (1.0 / std::sqrt(static_cast<double>(k))) * std::sin(kTwoPiDouble * 100.0 * static_cast<double>(k) * t);
            }
            const float cv = static_cast<float>(cs * 0.14);
            carBuf.left[static_cast<size_t>(i)]  = cv;
            carBuf.right[static_cast<size_t>(i)] = cv * 0.95f;
        }

        Hx64Parameters p {};
        p.powerState    = true;
        p.seqPlaying    = false;
        p.bassLevel     = 0.90f;
        p.subLevel      = 0.0f;
        p.morphAb       = 1.0f;
        p.bassAttack    = 0.001f;
        p.bassSustain   = 1.0f;
        p.masterTrimDb  = 0.0f;
        p.limiterEnable = true;
        engine->setParameters(p);

        engine->getRawSampleSlot(0).publish(modCleanBuf);
        engine->getRawSampleSlot(1).publish(carBuf);

        RawSampleConfig cfg;
        cfg.rawBlend    = 1.0f;
        cfg.combineMode = SampleCombineMode::Vocode;
        cfg.fxSend      = 0.0f;
        cfg.loopEnabled = true;
        cfg.loopB       = true;
        cfg.keyTrack    = false;
        cfg.keyTrackB   = false;
        cfg.vocGrit     = 0.0f;
        cfg.vocShift    = 0.0f;

        // vocFocus = 0.0 vs 1.0
        cfg.vocFocus = 0.0f;
        engine->setRawSampleConfig(cfg);
        std::vector<float> f0L, f0R, f1L, f1R;
        renderNote(60, 12288, f0L, f0R);
        const auto sF0 = computeBhSpectrumMag(f0L, 4096, 4096);
        const double tiltF0 = 20.0 * std::log10(std::max(bandEnergy(sF0, 950, 1500), 1e-12)
                                                / std::max(bandEnergy(sF0, 200, 420), 1e-12));

        cfg.vocFocus = 1.0f;
        engine->setRawSampleConfig(cfg);
        renderNote(60, 12288, f1L, f1R);
        const auto sF1 = computeBhSpectrumMag(f1L, 4096, 4096);
        const double tiltF1 = 20.0 * std::log10(std::max(bandEnergy(sF1, 950, 1500), 1e-12)
                                                / std::max(bandEnergy(sF1, 200, 420), 1e-12));

        // vocShift = +6 vs -6
        cfg.vocFocus = 0.85f;
        cfg.vocShift = 6.0f;
        engine->setRawSampleConfig(cfg);
        std::vector<float> shPL, shPR, shML, shMR;
        renderNote(60, 12288, shPL, shPR);
        const double centPlus6 = spectralCentroid(computeBhSpectrumMag(shPL, 4096, 4096), 200.0, 4000.0);

        cfg.vocShift = -6.0f;
        engine->setRawSampleConfig(cfg);
        renderNote(60, 12288, shML, shMR);
        const double centMinus6 = spectralCentroid(computeBhSpectrumMag(shML, 4096, 4096), 200.0, 4000.0);

        // vocGrit = 0.0 vs 1.0 (using modBuf with 6 kHz sibilance)
        engine->getRawSampleSlot(0).publish(modBuf);
        cfg.vocShift = 0.0f;
        cfg.vocGrit  = 0.0f;
        engine->setRawSampleConfig(cfg);
        std::vector<float> gr0L, gr0R, gr1L, gr1R;
        renderNote(60, 12288, gr0L, gr0R);
        const double hfGrit0 = bandEnergy(computeBhSpectrumMag(gr0L, 4096, 4096), 5000.0, 7000.0);

        cfg.vocGrit = 1.0f;
        engine->setRawSampleConfig(cfg);
        renderNote(60, 12288, gr1L, gr1R);
        const double hfGrit1 = bandEnergy(computeBhSpectrumMag(gr1L, 4096, 4096), 5000.0, 7000.0);

        // Independent per-slot Loop & KeyTrack: Slot A = ORIG + LOOP (220 Hz), Slot B = KEY + LOOP (330 Hz @ E4 -> +12st @ E5 = 660 Hz)
        auto makeShortRaw = [&](int frames, double freqHz) {
            RawSampleBuffer b;
            b.valid = true;
            b.sampleRate = kSr;
            b.numFrames = frames;
            b.detectedF0Hz = static_cast<float>(freqHz);
            b.left.resize(static_cast<size_t>(frames));
            b.right.resize(static_cast<size_t>(frames));
            for (int i = 0; i < frames; ++i) {
                const float v = static_cast<float>(0.65 * std::sin(kTwoPiDouble * freqHz * static_cast<double>(i) / kSr));
                b.left[static_cast<size_t>(i)]  = v;
                b.right[static_cast<size_t>(i)] = v;
            }
            return b;
        };
        engine->getRawSampleSlot(0).publish(makeShortRaw(9600, 220.0)); // 0.20 s
        engine->getRawSampleSlot(1).publish(makeShortRaw(9600, 329.62756)); // E4 (MIDI 64), 0.20 s
        p.morphAb = 0.5f;
        engine->setParameters(p);

        RawSampleConfig perSlotCfg;
        perSlotCfg.rawBlend    = 1.0f;
        perSlotCfg.combineMode = SampleCombineMode::Layer;
        perSlotCfg.fxSend      = 0.0f;
        perSlotCfg.loopEnabled = true;
        perSlotCfg.keyTrack    = false; // Slot A stays fixed 220 Hz
        perSlotCfg.loopB       = true;
        perSlotCfg.keyTrackB   = true;  // Slot B tracks +12 st on MIDI 76 (E5) -> 659.25 Hz
        engine->setRawSampleConfig(perSlotCfg);

        std::vector<float> psL, psR, psOneL, psOneR;
        renderNote(76, 20480, psL, psR); // > 0.42 s (past 0.20 s sample length!)
        const auto psSpec = computeBhSpectrumMag(psL, 14336, 4096);
        const double magA220 = peakMagNearFreq(psSpec, 220.0, kSr, 4096);
        const double magB659 = peakMagNearFreq(psSpec, 659.25, kSr, 4096);

        // Now turn Slot B loop OFF while Slot A loop stays ON -> late window retains 220 Hz, silences 659 Hz
        perSlotCfg.loopB = false;
        engine->setRawSampleConfig(perSlotCfg);
        renderNote(76, 20480, psOneL, psOneR);
        const auto psOneSpec = computeBhSpectrumMag(psOneL, 14336, 4096);
        const double magA220Still = peakMagNearFreq(psOneSpec, 220.0, kSr, 4096);
        const double magB659Gone  = peakMagNearFreq(psOneSpec, 659.25, kSr, 4096);

        const bool vocOk = (tiltF1 > 20.0) && (tiltF1 > tiltF0 + 1.5)
                        && (centPlus6 > centMinus6 * 1.35)
                        && (hfGrit1 > hfGrit0 * 3.0 && hfGrit1 > 0.04);
        const bool perSlotOk = (magA220 > 0.15) && (magB659 > 0.15)
                            && (magA220Still > 0.15) && (magB659Gone < 1e-3);

        check(vocOk && perSlotOk,
              "T11b: 4th-Order Pro Vocoder (tilt>20dB, focus, shift +6/-6, grit) & independent per-slot Loop/KeyTrack",
              "tilt(F0->F1)=" + fmt(tiltF0, 1) + "->" + fmt(tiltF1, 1) + "dB"
                  + ", cent(-6/+6)=" + fmt(centMinus6, 0) + "/" + fmt(centPlus6, 0) + "Hz"
                  + ", grit6k=" + fmt(hfGrit0, 4) + "->" + fmt(hfGrit1, 3)
                  + ", perSlot(220/659)=" + fmt(magA220, 3) + "/" + fmt(magB659, 3)
                  + ", loopBOff=" + fmt(magB659Gone, 5));
    }

    // 3. T11c: 32-Bar (512-Step) Sequencer, Multi-Bar Held BassStep::tie, & 64-Step Stack-Safe Euclidean
    {
        // (a) 32-bar wrap + telemetry (Bar 31 Step 15 -> wrap back to Bar 0 Step 0)
        auto seq = std::make_unique<GrooveSequencer>();
        seq->prepare(kSr);
        auto pat32 = GrooveSequencer::makeEmptyPatternHeap(32);
        pat32->numBars        = 32;
        pat32->lengthSteps    = 512;
        pat32->bassSlotLength = { 512, 512, 512, 512 };
        pat32->percLaneLength = { 512, 512, 512, 512 };
        pat32->percLanes[0][0].active   = true; // Bar 0 Step 0
        pat32->percLanes[1][511].active = true; // Bar 31 Step 15
        seq->setPattern(*pat32);

        std::array<SeqEvent, 64> evs {};
        int kickCount = 0;
        int snare511Count = 0;
        bool reachedBar31Step15 = false;
        bool wrappedBackToBar0  = false;
        // 530 steps at 160 BPM = 530 * (60/(160*4)) * 48000 = 2,385,000 samples (~9320 blocks of 256)
        for (int blk = 0; blk < 9400; ++blk) {
            const int cnt = seq->processBlock(evs.data(), 64, 256, true, 160.0f, 0.0f);
            for (int i = 0; i < cnt; ++i) {
                if (evs[static_cast<size_t>(i)].type == SeqEventType::PercTrigger) {
                    if (evs[static_cast<size_t>(i)].lane == 0) ++kickCount;
                    if (evs[static_cast<size_t>(i)].lane == 1) ++snare511Count;
                }
            }
            if (seq->getCurrentBar() == 31 && seq->getCurrentStepInBar() == 15) {
                reachedBar31Step15 = true;
            }
            if (reachedBar31Step15 && seq->getCurrentBar() == 0 && seq->getCurrentStepInBar() == 0) {
                wrappedBackToBar0 = true;
            }
        }
        const bool wrap32Ok = reachedBar31Step15 && wrappedBackToBar0 && (kickCount == 2) && (snare511Count == 1);

        // (b) Multi-bar BassStep::tie across Bar 0 -> Bar 1 (steps 14..19 held cleanly, 1 NoteOn + 1 NoteOff, 0 stuck on stop)
        auto seqTie = std::make_unique<GrooveSequencer>();
        seqTie->prepare(kSr);
        auto patTie = GrooveSequencer::makeEmptyPatternHeap(2);
        patTie->numBars        = 2;
        patTie->lengthSteps    = 32;
        patTie->bassSlotLength = { 32, 32, 32, 32 };
        patTie->percLaneLength = { 32, 32, 32, 32 };
        patTie->bassSlots[0][14] = { true, 48, 0.90f, false, false, -1, false };
        for (int s = 15; s <= 19; ++s) {
            patTie->bassSlots[0][static_cast<size_t>(s)] = { false, 48, 0.90f, false, false, -1, true };
        }
        // Also place an orphan tie on step 4 (no preceding active note -> must emit 0 events!)
        patTie->bassSlots[0][4] = { false, 36, 0.90f, false, false, -1, true };
        seqTie->setPattern(*patTie);

        int noteOnCount = 0;
        int noteOffCount = 0;
        int64_t onSample = -1;
        int64_t offSample = -1;
        const int64_t samplesPerStep = 6000; // 120 BPM @ 48 kHz -> exactly 6000 samples / 16th step
        // Run exactly 1 full 32-step cycle (192,000 samples = 750 blocks of 256)
        for (int blk = 0; blk < 750; ++blk) {
            const int cnt = seqTie->processBlock(evs.data(), 64, 256, true, 120.0f, 0.0f);
            for (int i = 0; i < cnt; ++i) {
                const auto& ev = evs[static_cast<size_t>(i)];
                const int64_t absSamp = static_cast<int64_t>(blk) * 256 + ev.sampleOffset;
                if (ev.type == SeqEventType::BassNoteOn) {
                    ++noteOnCount;
                    onSample = absSamp;
                } else if (ev.type == SeqEventType::BassNoteOff) {
                    ++noteOffCount;
                    offSample = absSamp;
                }
            }
        }
        // Stop cleanly mid-tie on a fresh run to verify 0 stuck notes
        seqTie->reset();
        int activeCount = 0;
        for (int blk = 0; blk < 460; ++blk) {
            const bool play = (blk < 420); // stops mid-tie around step 17!
            const int cnt = seqTie->processBlock(evs.data(), 64, 256, play, 120.0f, 0.0f);
            for (int i = 0; i < cnt; ++i) {
                if (evs[static_cast<size_t>(i)].type == SeqEventType::BassNoteOn) ++activeCount;
                if (evs[static_cast<size_t>(i)].type == SeqEventType::BassNoteOff) --activeCount;
            }
        }
        const int64_t heldSamples = offSample - onSample;
        const bool tieOk = (noteOnCount == 1) && (noteOffCount == 1)
                        && (heldSamples > 5 * samplesPerStep && heldSamples <= 6 * samplesPerStep)
                        && (activeCount == 0);

        // (c) Stack-safe 64-step fillEuclidean + out-of-range clamp
        auto eucPat = GrooveSequencer::makeEmptyPatternHeap(1);
        GrooveSequencer::fillEuclidean(*eucPat, 0, 19, 64, 5);
        int eucHits64 = 0, eucTail = 0;
        for (size_t s = 0; s < kNumSeqSteps; ++s) {
            if (eucPat->percLanes[0][s].active) {
                if (s < 64) ++eucHits64;
                else ++eucTail;
            }
        }
        GrooveSequencer::fillEuclidean(*eucPat, 1, 200, 200, 0);
        const bool eucOk = (eucHits64 == 19) && (eucTail == 0) && (eucPat->percLaneLength[1] <= 64);

        check(wrap32Ok && tieOk && eucOk,
              "T11c: 32-bar (512-step) wrap/telemetry, multi-bar BassStep::tie (1 On/1 Off, 0 stuck) & 64-step Euclidean",
              "wrap32=" + std::string(wrap32Ok ? "ok" : "FAIL")
                  + "(k=" + std::to_string(kickCount) + ",s511=" + std::to_string(snare511Count) + ")"
                  + ", tieOn/Off=" + std::to_string(noteOnCount) + "/" + std::to_string(noteOffCount)
                  + "(held=" + std::to_string(heldSamples) + "smp,stuck=" + std::to_string(activeCount) + ")"
                  + ", euc19/64=" + std::to_string(eucHits64));
    }

    // 4. T11d: Musical tuning audit (clean blank 1-bar boot, 24 in-key presets, warm VowelFormant sub preservation)
    {
        // (a) Default sequencer boot is clean blank 1-bar pattern across all 4 perc lanes & 4 bass slots
        auto blankSeq = std::make_unique<GrooveSequencer>();
        const auto& bootPat = blankSeq->getPattern();
        int activeStepsAtBoot = 0;
        for (size_t s = 0; s < kNumSeqSteps; ++s) {
            for (size_t l = 0; l < kNumPercLanes; ++l) {
                if (bootPat.percLanes[l][s].active) ++activeStepsAtBoot;
            }
            for (size_t bs = 0; bs < kNumBassSlots; ++bs) {
                if (bootPat.bassSlots[bs][s].gate || bootPat.bassSlots[bs][s].tie) ++activeStepsAtBoot;
            }
        }
        const auto defTones = detail::makeDefaultBassTones();
        bool defaultTonesOk = true;
        for (size_t bs = 0; bs < kNumBassSlots; ++bs) {
            if (bootPat.bassTones[bs].spectrumOverride != defTones[bs].spectrumOverride
                || bootPat.bassTones[bs].transposeSemi != defTones[bs].transposeSemi
                || std::abs(bootPat.bassTones[bs].pan - defTones[bs].pan) > 1e-5f) {
                defaultTonesOk = false;
            }
        }
        const bool cleanBlankBoot = (bootPat.numBars == 1) && (bootPat.lengthSteps == 16)
                                 && (activeStepsAtBoot == 0) && defaultTonesOk;

        // (b) All 24 factory presets: modalWarp <= 0.50f (with #141 pitch-coherent k=0..3 manifolds; Preset 21 = 0.42f)
        //     and zero LorenzDest::ModalAndDetune / FormantAndShift
        bool allPresetsInKey = true;
        float maxModalWarp = 0.0f;
        int badLorenzCount = 0;
        for (size_t i = 0; i < kNumFactoryPresets; ++i) {
            const auto& pr = getFactoryPreset(i).params;
            maxModalWarp = std::max(maxModalWarp, pr.modalWarp);
            if (pr.modalWarp > 0.50f) {
                allPresetsInKey = false;
            }
            if (pr.lorenzDest == LorenzDest::ModalAndDetune || pr.lorenzDest == LorenzDest::FormantAndShift) {
                allPresetsInKey = false;
                ++badLorenzCount;
            }
        }

        // (c) VowelFormant warm fundamental preservation: k=0 >= 0.65f across all 8 vowels when preserveSub=true
        bool vowelSubWarmOk = true;
        float minSubAmp = 1.0f;
        std::array<float, kNumBassPartials> freqHz {};
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            freqHz[k] = 55.0f * static_cast<float>(k + 1); // A1 = 55 Hz bass
        }
        constexpr std::array<float, 3> kResTests { 0.35f, 0.55f, 0.85f };
        for (size_t v = 0; v < SpectralFilters::kNumFormantVowels; ++v) {
            for (float res : kResTests) {
                std::array<float, kNumBassPartials> ampL {}, ampR {};
                ampL.fill(1.0f);
                ampR.fill(1.0f);

                SpectralFilterParams sfp {};
                sfp.mode         = SpectralFilterMode::VowelFormant;
                sfp.resonance    = res;
                sfp.formantVowel = static_cast<float>(v) / static_cast<float>(SpectralFilters::kNumFormantVowels - 1);
                sfp.formantShift = 0.0f;
                sfp.preserveSub  = true;

                SpectralFilters::applyInPlace(ampL.data(), ampR.data(), freqHz.data(), sfp, nullptr);
                float sumE = 0.0f;
                for (size_t k = 0; k < kNumBassPartials; ++k) {
                    if (!isFinite(ampL[k]) || !isFinite(ampR[k])) {
                        vowelSubWarmOk = false;
                    }
                    sumE += ampL[k] + ampR[k];
                }
                minSubAmp = std::min(minSubAmp, std::min(ampL[0], ampR[0]));
                if (ampL[0] < 0.649f || ampR[0] < 0.649f || sumE <= 1.0f) {
                    vowelSubWarmOk = false;
                }
            }
        }

        check(cleanBlankBoot && allPresetsInKey && vowelSubWarmOk,
              "T11d: Clean blank 1-bar boot (4 bass slots), 24 in-key presets & warm VowelFormant sub preservation",
              "bootSteps=" + std::to_string(activeStepsAtBoot) + ", maxModalWarp=" + fmt(maxModalWarp, 2)
                  + ", badLorenz=" + std::to_string(badLorenzCount)
                  + ", minVowelSubK0=" + fmt(minSubAmp, 3));
    }

    // 5. T11e: Loudness parity in BassEngine across Saw, Raw, Hybrid(0.5), Vocode, and SampleA additive
    {
        constexpr int kSrcN = 24000; // 0.50 s @ 48 kHz
        std::vector<float> sawSrcL(static_cast<size_t>(kSrcN)), sawSrcR(static_cast<size_t>(kSrcN));
        std::vector<float> vocModL(static_cast<size_t>(kSrcN)), vocModR(static_cast<size_t>(kSrcN));
        for (int i = 0; i < kSrcN; ++i) {
            const double t = static_cast<double>(i) / kSr;
            double s = 0.0;
            for (int h = 1; h <= 24; ++h) {
                s += (0.50 / static_cast<double>(h)) * std::sin(kTwoPiDouble * 130.81278 * static_cast<double>(h) * t);
            }
            sawSrcL[static_cast<size_t>(i)] = static_cast<float>(s * 0.55);
            sawSrcR[static_cast<size_t>(i)] = static_cast<float>(s * 0.52);

            // Modulator with rich 3-formant vocal-like harmonic energy (for realistic Vocode loudness)
            const double m = 0.45 * std::sin(kTwoPiDouble * 520.0 * t)
                           + 0.35 * std::sin(kTwoPiDouble * 1250.0 * t)
                           + 0.22 * std::sin(kTwoPiDouble * 2600.0 * t);
            vocModL[static_cast<size_t>(i)] = static_cast<float>(m);
            vocModR[static_cast<size_t>(i)] = static_cast<float>(m * 0.96);
        }

        RawSampleBuffer rawSaw, rawMod;
        auto specSaw = std::make_unique<SpectralSampleData>(
            SampleAnalyzer::analyzeRawStereo(sawSrcL.data(), sawSrcR.data(), kSrcN, kSr, false, 25.0f, "SawRef", 0.0f, 1.0f, &rawSaw));
        auto specMod = std::make_unique<SpectralSampleData>(
            SampleAnalyzer::analyzeRawStereo(vocModL.data(), vocModR.data(), kSrcN, kSr, false, 25.0f, "VocMod", 0.0f, 1.0f, &rawMod));

        auto bass = std::make_unique<BassEngine>();
        bass->prepare(kSr, 256);

        auto measureMode = [&](BaseSpectrumType specType,
                               const RawSampleConfig& rCfg,
                               const SpectralSampleData* sA,
                               const SpectralSampleData* sB,
                               const RawSampleBuffer* rA,
                               const RawSampleBuffer* rB,
                               float morphAb,
                               bool& outClean,
                               float& outPeak) -> double {
            bass->reset();
            Hx64Parameters p {};
            p.powerState       = true;
            p.bassLevel        = 0.85f;
            p.bassVoiceMode    = BassVoiceMode::MonoLegato;
            p.bassChordMode    = BassChordMode::Single;
            p.baseSpectrum     = specType;
            p.subLockEnable    = true;
            p.subLevel         = 0.0f; // Compare pure voice synthesis/raw/vocoder loudness
            p.framePosition    = 0.15f;
            p.frameSpeed       = 0.50f;
            p.morphAb          = morphAb;
            p.pitchCurveAmt    = 0.0f;
            p.ampCurveAmt      = 0.0f;
            p.transientMix     = 0.20f;
            p.modalWarp        = 0.0f;
            p.stereoSpreadMode = StereoSpreadMode::GoldenAngle;
            p.stereoWidth      = 0.35f;
            p.partialDetune    = 0.0f;
            p.specFilterMode   = SpectralFilterMode::LP24;
            p.specCutoff       = 12000.0f;
            p.specResonance    = 0.0f;
            p.bassAttack       = 0.002f;
            p.bassDecay        = 0.30f;
            p.bassSustain      = 1.0f;
            p.bassRelease      = 0.08f;

            bass->setVoiceAndChordMode(p.bassVoiceMode, p.bassChordMode);
            bass->noteOn(48, 0.90f, false); // C3 = 130.81 Hz

            constexpr size_t kRenderN = 12288;
            std::vector<float> fxL(kRenderN, 0.0f), fxR(kRenderN, 0.0f);
            std::vector<float> dryL(kRenderN, 0.0f), dryR(kRenderN, 0.0f);
            BassModInputs mod {};

            for (size_t off = 0; off < kRenderN; off += 256) {
                const int n = static_cast<int>(std::min<size_t>(256, kRenderN - off));
                bass->processBlock(fxL.data() + off, fxR.data() + off, n, p, mod, sA, sB,
                                   dryL.data() + off, dryR.data() + off, &rCfg, rA, rB);
            }

            double sumSq = 0.0;
            size_t count = 0;
            outClean = true;
            outPeak = 0.0f;
            for (size_t i = 0; i < kRenderN; ++i) {
                const float l = fxL[i] + dryL[i];
                const float r = fxR[i] + dryR[i];
                if (!isFinite(l) || !isFinite(r)) {
                    outClean = false;
                    continue;
                }
                outPeak = std::max(outPeak, std::max(std::abs(l), std::abs(r)));
                if (i >= 4096) {
                    sumSq += 0.5 * (static_cast<double>(l) * l + static_cast<double>(r) * r);
                    ++count;
                }
            }
            const double rms = (count > 0) ? std::sqrt(sumSq / static_cast<double>(count)) : 0.0;
            return 20.0 * std::log10(std::max(rms, 1e-12));
        };

        RawSampleConfig cfgSaw {};
        cfgSaw.rawBlend = 0.0f;

        RawSampleConfig cfgRaw {};
        cfgRaw.rawBlend = 1.0f;
        cfgRaw.fxSend   = 0.0f;
        cfgRaw.loopEnabled = true;
        cfgRaw.keyTrack = true;

        RawSampleConfig cfgHybrid {};
        cfgHybrid.rawBlend = 0.5f;
        cfgHybrid.fxSend   = 1.0f;
        cfgHybrid.loopEnabled = true;
        cfgHybrid.keyTrack = true;

        RawSampleConfig cfgVocode {};
        cfgVocode.rawBlend    = 1.0f;
        cfgVocode.combineMode = SampleCombineMode::Vocode;
        cfgVocode.fxSend      = 0.0f;
        cfgVocode.loopEnabled = true;
        cfgVocode.loopB       = true;
        cfgVocode.keyTrack    = false;
        cfgVocode.keyTrackB   = true;
        cfgVocode.vocFocus    = 0.72f;
        cfgVocode.vocShift    = 0.0f;
        cfgVocode.vocGrit     = 0.25f;

        bool cSaw = false, cRaw = false, cHyb = false, cVoc = false, cAdd = false;
        float pkSaw = 0.0f, pkRaw = 0.0f, pkHyb = 0.0f, pkVoc = 0.0f, pkAdd = 0.0f;

        const double dbSaw = measureMode(BaseSpectrumType::Saw,     cfgSaw,    nullptr,       nullptr,       nullptr, nullptr, 0.0f, cSaw, pkSaw);
        const double dbRaw = measureMode(BaseSpectrumType::Saw,     cfgRaw,    specSaw.get(), nullptr,       &rawSaw, nullptr, 0.0f, cRaw, pkRaw);
        const double dbHyb = measureMode(BaseSpectrumType::Saw,     cfgHybrid, specSaw.get(), nullptr,       &rawSaw, nullptr, 0.0f, cHyb, pkHyb);
        const double dbVoc = measureMode(BaseSpectrumType::Saw,     cfgVocode, specMod.get(), specSaw.get(), &rawMod, &rawSaw, 0.80f, cVoc, pkVoc);
        const double dbAdd = measureMode(BaseSpectrumType::SampleA, cfgSaw,    specSaw.get(), nullptr,       &rawSaw, nullptr, 0.0f, cAdd, pkAdd);

        auto inParityRange = [&](double db) {
            const double diff = db - dbSaw;
            return diff >= -4.5 && diff <= 6.0;
        };
        const bool noMidDip = (dbHyb >= std::min(dbSaw, dbRaw) - 1.0);
        const bool allClean = cSaw && cRaw && cHyb && cVoc && cAdd
                           && pkSaw <= 1.25f && pkRaw <= 1.25f && pkHyb <= 1.25f && pkVoc <= 1.25f && pkAdd <= 1.25f;

        check(allClean && inParityRange(dbRaw) && inParityRange(dbHyb) && inParityRange(dbVoc) && inParityRange(dbAdd) && noMidDip,
              "T11e: BassEngine loudness parity across Saw, Raw, Hybrid(0.5 no mid-dip), Vocode & SampleA additive",
              "Saw=" + fmt(dbSaw, 2) + "dB, Raw=" + fmt(dbRaw - dbSaw, 2) + "dB, Hyb=" + fmt(dbHyb - dbSaw, 2)
                  + "dB, Voc=" + fmt(dbVoc - dbSaw, 2) + "dB, AddA=" + fmt(dbAdd - dbSaw, 2) + "dB");
    }
}

// ============================================================================
// T12: 5-Archetype Foley, 4 Bass Slots + BassSlotTone, Swing & Stuck-Note Safety
// ============================================================================
void testFourBassSlotsFoleySwingAndStuckNotes() {
    constexpr double kSr = 48000.0;

    // 1. T12a: 5-Archetype Physical Foley Engine (WOOD, CRACKLE, DROP w/ upward chirp, GLASS, METAL)
    {
        constexpr std::array<float, 5> kCenters { 0.10f, 0.31f, 0.53f, 0.74f, 0.92f };
        constexpr int kLen = 16384;

        auto spectralCentroidHz = [&](const std::vector<float>& L, const std::vector<float>& R) {
            std::vector<float> mono(L.size());
            for (size_t i = 0; i < L.size(); ++i) mono[i] = 0.5f * (L[i] + R[i]);
            const auto mag = computeBhSpectrumMag(mono, 0, 8192);
            double num = 0.0, den = 0.0;
            for (size_t b = 1; b < mag.size(); ++b) {
                const double f = static_cast<double>(b) * (kSr / 8192.0);
                num += mag[b] * f;
                den += mag[b];
            }
            return (den > 1e-12) ? (num / den) : 0.0;
        };

        Hx64Parameters p {};
        p.percMasterLevel = 1.0f;
        p.percGrimeDrive  = 0.0f;
        p.percRoomMix     = 0.0f; // Must still have rich 3D stereo width at roomMix == 0!
        p.foleyPitch      = 520.0f;
        p.foleyDecay      = 0.28f;
        p.foleyLevel      = 1.0f;

        std::array<double, 5> centroids {};
        std::array<double, 5> widths {};
        bool allFiniteAndBounded = true;
        bool allAudible = true;
        double dropEarlyHz = 0.0;
        double dropLateHz  = 0.0;

        for (size_t a = 0; a < 5; ++a) {
            PercEngine perc;
            perc.prepare(kSr, 256);
            p.foleyModal = kCenters[a];

            std::vector<float> outL(kLen, 0.0f), outR(kLen, 0.0f), kEnv(kLen, 0.0f);
            perc.triggerLane(3, 1.0f, 0.0f, 0.0f, -1.0f);
            for (int pos = 0; pos < kLen; pos += 256) {
                perc.processBlock(outL.data() + pos, outR.data() + pos, kEnv.data() + pos, 256, p);
            }

            double sumMidSq = 0.0, sumSideSq = 0.0;
            float peak = 0.0f;
            for (int i = 0; i < kLen; ++i) {
                const float l = outL[static_cast<size_t>(i)];
                const float r = outR[static_cast<size_t>(i)];
                if (!isFinite(l) || !isFinite(r)) allFiniteAndBounded = false;
                peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
                const double mid  = 0.5 * (static_cast<double>(l) + static_cast<double>(r));
                const double side = 0.5 * (static_cast<double>(l) - static_cast<double>(r));
                sumMidSq  += mid * mid;
                sumSideSq += side * side;
            }
            if (peak > 1.35f) allFiniteAndBounded = false;
            if (rmsInRange(outL, 0, 4096) < 0.015) allAudible = false;

            centroids[a] = spectralCentroidHz(outL, outR);
            widths[a] = std::sqrt(sumSideSq / std::max(sumMidSq, 1e-12));

            // Archetype 2 = WATER/DROP (0.53): verify authentic Minnaert UPWARD chirp!
            if (a == 2) {
                dropEarlyHz = dominantFreqHz(outL, 0, 1024, kSr, 120.0, 1600.0);
                dropLateHz  = dominantFreqHz(outL, 1536, 4096, kSr, 120.0, 1600.0);
            }
        }

        // Organic hit-to-hit PRNG variation (two consecutive hits on same PercEngine with identical params)
        double hitDiffRms = 0.0;
        {
            PercEngine perc;
            perc.prepare(kSr, 256);
            p.foleyModal = 0.31f; // CRACKLE/WOOD grain + pitch + pan micro-variation
            std::vector<float> h1L(8192, 0.0f), h1R(8192, 0.0f), h2L(8192, 0.0f), h2R(8192, 0.0f), kE(8192, 0.0f);
            perc.triggerLane(3, 0.95f);
            for (int pos = 0; pos < 8192; pos += 256) {
                perc.processBlock(h1L.data() + pos, h1R.data() + pos, kE.data() + pos, 256, p);
            }
            // Drain 0.5 s before second hit
            std::vector<float> drainL(24576, 0.0f), drainR(24576, 0.0f), drainE(24576, 0.0f);
            for (int pos = 0; pos < 24576; pos += 256) {
                perc.processBlock(drainL.data() + pos, drainR.data() + pos, drainE.data() + pos, 256, p);
            }
            perc.triggerLane(3, 0.95f);
            for (int pos = 0; pos < 8192; pos += 256) {
                perc.processBlock(h2L.data() + pos, h2R.data() + pos, kE.data() + pos, 256, p);
            }
            double diffSq = 0.0;
            for (size_t i = 0; i < 4096; ++i) {
                const double dL = static_cast<double>(h1L[i]) - static_cast<double>(h2L[i]);
                const double dR = static_cast<double>(h1R[i]) - static_cast<double>(h2R[i]);
                diffSq += 0.5 * (dL * dL + dR * dR);
            }
            hitDiffRms = std::sqrt(diffSq / 4096.0);
        }

        const double minWidth = *std::min_element(widths.begin(), widths.end());
        const double minCent  = *std::min_element(centroids.begin(), centroids.end());
        const double maxCent  = *std::max_element(centroids.begin(), centroids.end());
        const bool distinctCentroids = (centroids[0] < 2200.0) && (centroids[2] < 2000.0)
                                    && (centroids[1] > 2200.0) && (centroids[3] > 2400.0) && (centroids[4] > 2400.0)
                                    && ((maxCent - minCent) > 1500.0);
        const bool dropChirpUp = (dropLateHz > dropEarlyHz * 1.25);

        check(allFiniteAndBounded && allAudible && distinctCentroids && dropChirpUp
                  && minWidth > 0.12 && hitDiffRms > 0.02,
              "T12a: 5-Archetype Foley Engine (WOOD/CRACKLE/DROP upward chirp/GLASS/METAL, 3D stereo @ room=0, hit life)",
              "cent=[" + fmt(centroids[0], 0) + "," + fmt(centroids[1], 0) + "," + fmt(centroids[2], 0) + ","
                  + fmt(centroids[3], 0) + "," + fmt(centroids[4], 0) + "]Hz, drop=" + fmt(dropEarlyHz, 0) + "->"
                  + fmt(dropLateHz, 0) + "Hz, minStereoW=" + fmt(minWidth, 3) + ", hitDiff=" + fmt(hitDiffRms, 3));
    }

    // 2. T12b: 4 Simultaneous Bass Slots + BassSlotTone Overrides + Live Coexistence + Mute/Solo Release
    {
        auto bass = std::make_unique<BassEngine>();
        bass->prepare(kSr, 256);

        Hx64Parameters p {};
        p.powerState       = true;
        p.bassLevel        = 0.85f;
        p.bassVoiceMode    = BassVoiceMode::MonoLegato; // All 4 slots + live MUST coexist even in MonoLegato!
        p.bassChordMode    = BassChordMode::Single;
        p.baseSpectrum     = BaseSpectrumType::Saw;
        p.subLockEnable    = true;
        p.subLevel         = 0.50f;
        p.stereoSpreadMode = StereoSpreadMode::Mono;
        p.stereoWidth      = 0.0f;
        p.specFilterMode   = SpectralFilterMode::LP24;
        p.specCutoff       = 12000.0f;
        p.specResonance    = 0.0f;
        p.transientMix     = 0.0f;
        p.bassAttack       = 0.002f;
        p.bassDecay        = 0.35f;
        p.bassSustain      = 1.0f;
        p.bassRelease      = 0.01f;
        bass->setVoiceAndChordMode(p.bassVoiceMode, p.bassChordMode);

        std::array<BassSlotTone, kNumBassSlots> tones = detail::makeDefaultBassTones();
        // Slot 0: Pure Sub Sine (7), center pan
        tones[0].spectrumOverride = 7;
        tones[0].transposeSemi    = 0;
        tones[0].pan              = 0.0f;
        tones[0].level            = 1.0f;
        // Slot 1: FmBell (4), +12 st, hard Left
        tones[1].spectrumOverride = 4;
        tones[1].transposeSemi    = 12;
        tones[1].pan              = -1.0f;
        tones[1].level            = 1.0f;
        // Slot 2: Pulse (3), +7 st, hard Right
        tones[2].spectrumOverride = 3;
        tones[2].transposeSemi    = 7;
        tones[2].pan              = +1.0f;
        tones[2].level            = 1.0f;
        // Slot 3: Saw (0), short decay
        tones[3].spectrumOverride = 0;
        tones[3].transposeSemi    = 0;
        tones[3].pan              = 0.0f;
        tones[3].decayScale       = 0.20f;

        BassModInputs mod {};
        std::vector<float> bL(8192, 0.0f), bR(8192, 0.0f);

        // (a) Simultaneous 4 seq slots + 1 live keyboard voice = 5 concurrent voices in MonoLegato!
        bass->noteOn(36, 0.9f, false, 0);
        bass->noteOn(40, 0.9f, false, 1);
        bass->noteOn(43, 0.9f, false, 2);
        bass->noteOn(48, 0.9f, false, 3);
        bass->noteOn(55, 0.9f, false, -1); // live keyboard
        for (int pos = 0; pos < 1024; pos += 256) {
            bass->processBlock(bL.data() + pos, bR.data() + pos, 256, p, mod, nullptr, nullptr,
                               nullptr, nullptr, nullptr, nullptr, nullptr, &tones);
        }
        const int fiveVoices = bass->getActiveVoiceCount();
        // Release ONLY live keyboard -> 4 seq slots stay active
        bass->noteOff(55, -1);
        for (int blk = 0; blk < 16; ++blk) {
            bass->processBlock(bL.data(), bR.data(), 256, p, mod, nullptr, nullptr,
                               nullptr, nullptr, nullptr, nullptr, nullptr, &tones);
        }
        const int fourSeqVoices = bass->getActiveVoiceCount();

        // (b) Pure Sub Sine (slot 0, override=7) purity check: H1 >> H3+ by > 25 dB
        bass->reset();
        bass->noteOn(45, 0.95f, false, 0); // A2 = 110 Hz
        for (int pos = 0; pos < 8192; pos += 256) {
            bass->processBlock(bL.data() + pos, bR.data() + pos, 256, p, mod, nullptr, nullptr,
                               nullptr, nullptr, nullptr, nullptr, nullptr, &tones);
        }
        const auto subSpec = computeBhSpectrumMag(bL, 2048, 4096);
        const double subH1 = peakMagNearFreq(subSpec, 110.0, kSr, 4096);
        double subUpperSq = 0.0;
        for (int h = 3; h <= 10; ++h) {
            const double mh = peakMagNearFreq(subSpec, 110.0 * static_cast<double>(h), kSr, 4096);
            subUpperSq += mh * mh;
        }
        const double pureSubPurityDb = 20.0 * std::log10(std::max(subH1, 1e-12) / std::max(std::sqrt(subUpperSq), 1e-12));

        // (c) Hard Left Pan + +12 st Transpose on Slot 1 (FmBell) vs Hard Right Pan on Slot 2 (Pulse)
        bass->reset();
        bass->noteOn(45, 0.95f, false, 1); // A2 (110 Hz) + 12st = A3 (220 Hz), pan = -1.0
        for (int pos = 0; pos < 8192; pos += 256) {
            bass->processBlock(bL.data() + pos, bR.data() + pos, 256, p, mod, nullptr, nullptr,
                               nullptr, nullptr, nullptr, nullptr, nullptr, &tones);
        }
        const double s1RmsL = rmsInRange(bL, 2048, 6144);
        const double s1RmsR = rmsInRange(bR, 2048, 6144);
        const double s1Fund = dominantFreqHz(bL, 2048, 4096, kSr, 150.0, 500.0);

        bass->reset();
        bass->noteOn(45, 0.95f, false, 2); // A2 + 7st = E3 (~164.8 Hz), pan = +1.0
        for (int pos = 0; pos < 8192; pos += 256) {
            bass->processBlock(bL.data() + pos, bR.data() + pos, 256, p, mod, nullptr, nullptr,
                               nullptr, nullptr, nullptr, nullptr, nullptr, &tones);
        }
        const double s2RmsL = rmsInRange(bL, 2048, 6144);
        const double s2RmsR = rmsInRange(bR, 2048, 6144);

        // (d) Live Mute & Solo clean BassNoteOff release in GrooveSequencer across held notes
        auto seq = std::make_unique<GrooveSequencer>();
        seq->prepare(kSr);
        auto pat = GrooveSequencer::makeEmptyPatternHeap(1);
        for (size_t s = 0; s < kNumBassSlots; ++s) {
            pat->bassSlots[s][0] = { true, static_cast<int>(36 + s * 4), 0.9f, false, false, -1, false };
            pat->bassSlots[s][1] = { false, static_cast<int>(36 + s * 4), 0.9f, false, false, -1, true };
            pat->bassSlots[s][2] = { false, static_cast<int>(36 + s * 4), 0.9f, false, false, -1, true };
        }
        seq->setPattern(*pat);
        std::array<SeqEvent, 64> evs {};
        int on0 = seq->processBlock(evs.data(), 64, 256, true, 120.0f, 0.0f);
        int initOns = 0;
        for (int i = 0; i < on0; ++i) {
            if (evs[static_cast<size_t>(i)].type == SeqEventType::BassNoteOn) ++initOns;
        }
        // Mute slot 1 mid-hold -> must immediately emit BassNoteOff for slot 1
        pat->bassTones[1].enabled = false;
        seq->setPattern(*pat);
        int muteCnt = seq->processBlock(evs.data(), 64, 256, true, 120.0f, 0.0f);
        bool mutedSlot1Off = false;
        for (int i = 0; i < muteCnt; ++i) {
            if (evs[static_cast<size_t>(i)].type == SeqEventType::BassNoteOff && evs[static_cast<size_t>(i)].bassSlot == 1) {
                mutedSlot1Off = true;
            }
        }
        // Solo slot 2 mid-hold -> must immediately emit BassNoteOff for slots 0 and 3
        pat->bassTones[2].solo = true;
        seq->setPattern(*pat);
        int soloCnt = seq->processBlock(evs.data(), 64, 256, true, 120.0f, 0.0f);
        bool soloOff0 = false, soloOff3 = false;
        for (int i = 0; i < soloCnt; ++i) {
            if (evs[static_cast<size_t>(i)].type == SeqEventType::BassNoteOff) {
                if (evs[static_cast<size_t>(i)].bassSlot == 0) soloOff0 = true;
                if (evs[static_cast<size_t>(i)].bassSlot == 3) soloOff3 = true;
            }
        }

        const bool coexOk = (fiveVoices == 5) && (fourSeqVoices == 4);
        const bool toneOk = (pureSubPurityDb > 25.0)
                         && (s1RmsL > 3.0 * std::max(s1RmsR, 1e-6)) && (std::abs(s1Fund - 220.0) < 8.0)
                         && (s2RmsR > 3.0 * std::max(s2RmsL, 1e-6));
        const bool muteSoloOk = (initOns == 4) && mutedSlot1Off && soloOff0 && soloOff3;

        check(coexOk && toneOk && muteSoloOk,
              "T12b: 4 Bass Slots + Live coexistence (5 voices in MonoLegato), BassSlotTone overrides & Mute/Solo release",
              "voices=" + std::to_string(fiveVoices) + "->" + std::to_string(fourSeqVoices)
                  + ", pureSubH1/H3+=" + fmt(pureSubPurityDb, 1) + "dB, s1(L/R,f0)=" + fmt(s1RmsL, 3) + "/"
                  + fmt(s1RmsR, 4) + "," + fmt(s1Fund, 1) + "Hz, s2(L/R)=" + fmt(s2RmsL, 4) + "/" + fmt(s2RmsR, 3));
    }

    // 3. T12c: WobbleMseg::setSwing (0.0 exact / 0.50 triplet / 0.75 3:1 / bypass) & #120 Groove Pocket Humanization
    {
        // (a) WobbleMseg::setSwing exact math on linear ramp [0 -> 1]
        MsegCurveData ramp {};
        ramp.numNodes = 3;
        ramp.nodes[0] = { 0.0f, 0.0f, 0.0f };
        ramp.nodes[1] = { 0.5f, 0.5f, 0.0f };
        ramp.nodes[2] = { 1.0f, 1.0f, 0.0f };
        ramp.oneShot  = false;
        ramp.isCustom = true;

        auto evalAtPhase = [&](float swing, RateDivision div, bool oneShot, double targetRawPhase) {
            WobbleMseg w;
            w.prepare(48000.0);
            MsegCurveData c = ramp;
            c.oneShot = oneShot;
            w.setCustomCurve(c);
            w.setRate(div, 120.0f, 4.0f); // Div1_8 @ 120 BPM = 4 Hz -> 12000 samples/cycle
            w.setSwing(swing);
            w.trigger();
            const int steps = static_cast<int>(std::llround(targetRawPhase * 12000.0));
            if (steps > 0) w.advanceSamples(steps);
            const float val = w.processSample();
            return std::pair<float, float>{ val, w.getCurrentPhase() };
        };

        const auto [v0_50, p0_50]     = evalAtPhase(0.0f,  RateDivision::Div1_8, false, 0.50);
        const auto [v50_mid, p50_mid] = evalAtPhase(0.50f, RateDivision::Div1_8, false, 2.0 / 3.0); // mid = 2/3 -> 0.50
        const auto [v50_half, _p1]    = evalAtPhase(0.50f, RateDivision::Div1_8, false, 0.50);      // 0.5/(2/3)*0.5 = 0.375
        const auto [v75_mid, p75_mid] = evalAtPhase(0.75f, RateDivision::Div1_8, false, 0.75);      // mid = 0.75 -> 0.50
        const auto [vOneShot, _p2]    = evalAtPhase(0.75f, RateDivision::Div1_8, true,  0.50);      // bypass -> 0.50
        const auto [vFreeHz,  _p3]    = evalAtPhase(0.75f, RateDivision::FreeHz, false, 0.50);      // bypass -> 0.50
        (void)_p1; (void)_p2; (void)_p3;

        const bool wobbleSwingOk = (std::abs(v0_50 - 0.50f) < 1e-4f)
                                && (std::abs(v50_mid - 0.50f) < 1e-3f) && (std::abs(p50_mid - 0.50f) < 1e-3f)
                                && (std::abs(v50_half - 0.375f) < 1e-3f)
                                && (std::abs(v75_mid - 0.50f) < 1e-3f) && (std::abs(p75_mid - 0.50f) < 1e-3f)
                                && (std::abs(vOneShot - 0.50f) < 1e-3f)
                                && (std::abs(vFreeHz - 0.50f) < 1e-3f);

        // (b) #120 Groove Humanization & Pocket (block-size invariant 64 vs 512, Kick exact, Hat pocket+jitter, vel dynamics, B2 pocket)
        auto runPocketSim = [&](int blockSize,
                                int64_t& kick2, int64_t& hat2,
                                float& velDownbeat, float& velOddGhost,
                                int64_t& b1Step2, int64_t& b2Step2) {
            auto seq = std::make_unique<GrooveSequencer>();
            seq->prepare(kSr);
            seq->setSeed(0xCAFEBABE12345678ULL);
            auto pat = GrooveSequencer::makeEmptyPatternHeap(1);
            for (int s = 0; s < 4; ++s) {
                pat->percLanes[0][static_cast<size_t>(s)] = { true, 0.80f, 0.0f, 1.0f, 0.0f, 0.0f, -1.0f };
                pat->percLanes[2][static_cast<size_t>(s)] = { true, 0.80f, 0.0f, 1.0f, 0.0f, 0.0f, -1.0f };
            }
            pat->bassSlots[0][2] = { true, 36, 0.90f, false, false, -1, false };
            pat->bassSlots[1][2] = { true, 48, 0.90f, false, false, -1, false };
            seq->setPattern(*pat);

            std::array<SeqEvent, 64> evs {};
            int kickHit = 0, hatHit = 0;
            for (int64_t pos = 0; pos < 24000; pos += blockSize) {
                const int cnt = seq->processBlock(evs.data(), 64, blockSize, true, 120.0f, 0.50f);
                for (int i = 0; i < cnt; ++i) {
                    const auto& ev = evs[static_cast<size_t>(i)];
                    const int64_t absSmp = pos + ev.sampleOffset;
                    if (ev.type == SeqEventType::PercTrigger) {
                        if (ev.lane == 0) {
                            if (kickHit == 0) velDownbeat = ev.vel;
                            if (kickHit == 2) kick2 = absSmp;
                            ++kickHit;
                        } else if (ev.lane == 2) {
                            if (hatHit == 1) velOddGhost = ev.vel;
                            if (hatHit == 2) hat2 = absSmp;
                            ++hatHit;
                        }
                    } else if (ev.type == SeqEventType::BassNoteOn) {
                        if (ev.bassSlot == 0) b1Step2 = absSmp;
                        if (ev.bassSlot == 1) b2Step2 = absSmp;
                    }
                }
            }
        };

        int64_t k64 = -1, h64 = -1, b1_64 = -1, b2_64 = -1;
        int64_t k512 = -1, h512 = -1, b1_512 = -1, b2_512 = -1;
        float vDown64 = 0.0f, vOdd64 = 0.0f, vDown512 = 0.0f, vOdd512 = 0.0f;
        runPocketSim(64,  k64,  h64,  vDown64,  vOdd64,  b1_64,  b2_64);
        runPocketSim(512, k512, h512, vDown512, vOdd512, b1_512, b2_512);

        const bool pocketOk = (k64 == 12000 && k512 == 12000)
                           && (h64 == h512) && (h64 >= 12220 && h64 <= 12500)
                           && (std::abs(vDown64 - 0.832f) < 1e-3f)
                           && (std::abs(vOdd64 - 0.720f) < 1e-3f)
                           && (b1_64 == 12000) && (std::abs((b2_64 - b1_64) - 240) <= 1) && (b2_64 == b2_512);

        check(wobbleSwingOk && pocketOk,
              "T12c: WobbleMseg::setSwing (0/50/75%/bypass) & #120 Groove Pocket Humanization (block-size invariant)",
              "wob(50%@0.5)=" + fmt(v50_half, 3) + ", kick2=" + std::to_string(k64)
                  + ", hat2(64/512)=" + std::to_string(h64) + "/" + std::to_string(h512)
                  + ", B2-B1=" + std::to_string(b2_64 - b1_64)
                  + ", vel=" + fmt(vDown64, 3) + "/" + fmt(vOdd64, 3));
    }

    // 4. T12d: Stuck-Note Safety on Live VoiceMode (MonoLegato <-> Poly8) & BassChordMode Switches
    {
        auto bass = std::make_unique<BassEngine>();
        bass->prepare(kSr, 256);
        Hx64Parameters p {};
        p.powerState    = true;
        p.bassLevel     = 0.85f;
        p.bassVoiceMode = BassVoiceMode::Poly8;
        p.bassChordMode = BassChordMode::Minor9th;
        p.bassAttack    = 0.002f;
        p.bassSustain   = 1.0f;
        p.bassRelease   = 0.01f;
        bass->setVoiceAndChordMode(p.bassVoiceMode, p.bassChordMode);

        BassModInputs mod {};
        std::array<float, 256> tmpL {}, tmpR {};

        // Hold Minor9th chord (5 live voices) + 1 sequencer bass slot (slot 0)
        bass->noteOn(48, 0.9f, false, -1);
        bass->noteOn(36, 0.9f, false, 0);
        for (int b = 0; b < 4; ++b) {
            bass->processBlock(tmpL.data(), tmpR.data(), 256, p, mod, nullptr, nullptr);
        }
        const int voicesBeforeSwitch = bass->getActiveVoiceCount(); // 5 live + 1 seq = 6

        // Switch Poly8/Minor9th -> MonoLegato/Single while holding -> live voices MUST release, seq slot 0 stays alive!
        p.bassVoiceMode = BassVoiceMode::MonoLegato;
        p.bassChordMode = BassChordMode::Single;
        for (int b = 0; b < 24; ++b) {
            bass->processBlock(tmpL.data(), tmpR.data(), 256, p, mod, nullptr, nullptr);
        }
        const int voicesAfterPolyToMono = bass->getActiveVoiceCount(); // exactly 1 (seq slot 0)

        // Release seq slot 0 -> 0 voices
        bass->noteOff(36, 0);
        for (int b = 0; b < 24; ++b) {
            bass->processBlock(tmpL.data(), tmpR.data(), 256, p, mod, nullptr, nullptr);
        }
        const int voicesAfterSeqOff = bass->getActiveVoiceCount();

        // Hold live note in MonoLegato -> switch to Poly8/Minor7th -> release -> 0 stuck voices
        bass->noteOn(50, 0.9f, false, -1);
        bass->processBlock(tmpL.data(), tmpR.data(), 256, p, mod, nullptr, nullptr);
        p.bassVoiceMode = BassVoiceMode::Poly8;
        p.bassChordMode = BassChordMode::Minor7th;
        for (int b = 0; b < 24; ++b) {
            bass->processBlock(tmpL.data(), tmpR.data(), 256, p, mod, nullptr, nullptr);
        }
        const int voicesAfterMonoToPoly = bass->getActiveVoiceCount();

        check(voicesBeforeSwitch == 6 && voicesAfterPolyToMono == 1
                  && voicesAfterSeqOff == 0 && voicesAfterMonoToPoly == 0,
              "T12d: Stuck-note safety across Poly8/Minor9th <-> MonoLegato/Single live switches (seq slot preserved)",
              "before=" + std::to_string(voicesBeforeSwitch)
                  + ", afterPoly->Mono=" + std::to_string(voicesAfterPolyToMono)
                  + ", afterSeqOff=" + std::to_string(voicesAfterSeqOff)
                  + ", afterMono->Poly=" + std::to_string(voicesAfterMonoToPoly));
    }

    // 5. T12e: Follow-Patch 1:1 Chord/FX Parity (Keyboard vs Seq B1) & Multi-Slot CAPTURE PATCH Isolation
    {
        constexpr size_t kRenderN = 96000; // 2.0 s @ 48 kHz
        constexpr size_t kReleaseAt = 5760; // ~120 ms chord stab

        auto engKbd = std::make_unique<Hx64Engine>();
        auto engSeq = std::make_unique<Hx64Engine>();
        engKbd->prepare(kSr, 256);
        engSeq->prepare(kSr, 256);

        // Preset 11: 12 DUB TECHNO MIN9 STAB (Poly8 + Minor9th + DubEchoSync)
        engKbd->applyFactoryPreset(11, false);
        engSeq->applyFactoryPreset(11, false);
        auto pDub = engKbd->getParameters();
        pDub.powerState = true;
        pDub.seqPlaying = false;
        engKbd->setParameters(pDub);
        engSeq->setParameters(pDub);
        engKbd->flushPendingEventsAndControl();
        engSeq->flushPendingEventsAndControl();

        std::vector<float> kbdL(kRenderN, 0.0f), kbdR(kRenderN, 0.0f);
        std::vector<float> seqL(kRenderN, 0.0f), seqR(kRenderN, 0.0f);

        engKbd->handleNoteOn(48, 0.92f, false, -1); // Live Keyboard C3
        engSeq->handleNoteOn(48, 0.92f, false,  0); // Sequencer B1 (FOLLOW PATCH)
        int kbdVoices = 0;
        int seqVoices = 0;
        bool released = false;
        for (size_t off = 0; off < kRenderN; off += 256) {
            if (!released && off >= kReleaseAt) {
                engKbd->handleNoteOff(48, -1);
                engSeq->handleNoteOff(48,  0);
                released = true;
            }
            const int n = static_cast<int>(std::min<size_t>(256, kRenderN - off));
            engKbd->processBlock(kbdL.data() + off, kbdR.data() + off, n, false, 0.0, 0.0);
            engSeq->processBlock(seqL.data() + off, seqR.data() + off, n, false, 0.0, 0.0);
            if (off == 0) {
                kbdVoices = engKbd->getBassEngine().getActiveVoiceCount();
                seqVoices = engSeq->getBassEngine().getActiveVoiceCount();
            }
        }

        float maxParityDiff = 0.0f;
        for (size_t i = 0; i < kRenderN; ++i) {
            maxParityDiff = std::max(maxParityDiff, std::abs(kbdL[i] - seqL[i]));
            maxParityDiff = std::max(maxParityDiff, std::abs(kbdR[i] - seqR[i]));
        }
        const double seqTailL = rmsInRange(seqL, 28800, 86400);
        const double seqTailR = rmsInRange(seqR, 28800, 86400);
        const bool parityOk = (kbdVoices == 5) && (seqVoices == 5)
                           && (maxParityDiff < 1.0e-4f)
                           && (seqTailL > 0.008) && (seqTailR > 0.008);

        // Multi-Slot CAPTURE PATCH Isolation:
        // Capture Preset 11 (Dub Techno Min9) -> B1, Preset 0 (Filthy Wobble Sub) -> B2, Live -> Preset 14 (Tech-House Roller)
        auto makeCapturedFromPreset = [](size_t idx) {
            auto cap = std::make_unique<CapturedSlotPatch>();
            const auto& pr = getFactoryPreset(idx);
            cap->active = true;
            cap->name.fill('\0');
            for (size_t ci = 0; ci + 1 < cap->name.size() && pr.name[ci] != '\0'; ++ci) {
                cap->name[ci] = pr.name[ci];
            }
            cap->params = pr.params;
            cap->params.powerState = true;
            cap->rawCfg = RawSampleConfig {};
            cap->msegs[0] = WobbleMseg::makePresetCurve(pr.params.wobble1Shape);
            cap->msegs[0].oneShot = pr.wobble1OneShot;
            cap->msegs[1] = WobbleMseg::makePresetCurve(pr.params.wobble2Shape);
            cap->msegs[1].oneShot = pr.wobble2OneShot;
            return cap;
        };

        auto engCap = std::make_unique<Hx64Engine>();
        engCap->prepare(kSr, 256);
        auto neutralPat = GrooveSequencer::makeEmptyPatternHeap(1);
        for (size_t bs = 0; bs < kNumBassSlots; ++bs) {
            neutralPat->bassTones[bs] = BassSlotTone {}; // exact neutral FOLLOW PATCH trim
        }
        engCap->setGroovePattern(*neutralPat);
        auto capB1 = makeCapturedFromPreset(11); // 12 DUB TECHNO MIN9 STAB
        auto capB2 = makeCapturedFromPreset(0);  // 01 FILTHY WOBBLE SUB
        engCap->setCapturedSlotPatch(0, *capB1);
        engCap->setCapturedSlotPatch(1, *capB2);

        // Switch Live patch to 3rd preset (15 TECH-HOUSE ROLLER: MonoLegato/Single, dry)
        engCap->applyFactoryPreset(14, false);
        auto pLive = engCap->getParameters();
        pLive.powerState = true;
        pLive.seqPlaying = false;
        pLive.masterBpm  = getFactoryPreset(11).params.masterBpm; // match BPM for DubEchoSync comparison
        engCap->setParameters(pLive);
        engCap->flushPendingEventsAndControl();

        // First verify captured B1 solo plays full 5-voice Minor9th + Dub Echo tail independently via mSlotFx[0]
        std::vector<float> capB1L(kRenderN, 0.0f), capB1R(kRenderN, 0.0f);
        engCap->handleNoteOn(48, 0.92f, false, 0);
        int capB1Voices = 0;
        bool relCap = false;
        for (size_t off = 0; off < kRenderN; off += 256) {
            if (!relCap && off >= kReleaseAt) {
                engCap->handleNoteOff(48, 0);
                relCap = true;
            }
            const int n = static_cast<int>(std::min<size_t>(256, kRenderN - off));
            engCap->processBlock(capB1L.data() + off, capB1R.data() + off, n, false, 0.0, 0.0);
            if (off == 0) {
                capB1Voices = engCap->getBassEngine().getActiveVoiceCount();
            }
        }
        const double capB1TailL = rmsInRange(capB1L, 28800, 86400);
        const double capB1TailR = rmsInRange(capB1R, 28800, 86400);
        double capStereoSq = 0.0;
        for (size_t i = 28800; i < 86400; ++i) {
            const double d = static_cast<double>(capB1L[i]) - static_cast<double>(capB1R[i]);
            capStereoSq += d * d;
        }
        const double capStereoDiff = std::sqrt(capStereoSq / static_cast<double>(86400 - 28800));

        // Now verify B1 (5-voice captured Dub Techno) + B2 (1-voice captured Filthy Wobble) + Live (1-voice Tech-House) concurrently!
        engCap->reset();
        engCap->flushPendingEventsAndControl();
        std::vector<float> mixL(16384, 0.0f), mixR(16384, 0.0f);
        engCap->handleNoteOn(48, 0.90f, false, 0);  // B1: 5 voices
        engCap->handleNoteOn(36, 0.92f, false, 1);  // B2: 1 voice
        engCap->handleNoteOn(55, 0.85f, false, -1); // Live: 1 voice
        int concurrentVoices = 0;
        bool mixFinite = true;
        float mixPeak = 0.0f;
        for (size_t off = 0; off < mixL.size(); off += 256) {
            const int n = static_cast<int>(std::min<size_t>(256, mixL.size() - off));
            engCap->processBlock(mixL.data() + off, mixR.data() + off, n, false, 0.0, 0.0);
            if (off == 0) {
                concurrentVoices = engCap->getBassEngine().getActiveVoiceCount();
            }
            for (int i = 0; i < n; ++i) {
                const float l = mixL[off + static_cast<size_t>(i)];
                const float r = mixR[off + static_cast<size_t>(i)];
                if (!isFinite(l) || !isFinite(r)) mixFinite = false;
                mixPeak = std::max(mixPeak, std::max(std::abs(l), std::abs(r)));
            }
        }
        const double mixRms = rmsInRange(mixL, 2048, 14336);
        const bool captureIsoOk = (capB1Voices == 5)
                               && (capB1TailL > 0.008) && (capB1TailR > 0.008) && (capStereoDiff > 0.005)
                               && (concurrentVoices == 7) && mixFinite
                               && (mixRms > 0.08) && (mixPeak <= 0.9885f);

        check(parityOk && captureIsoOk,
              "T12e: Follow-Patch 1:1 Chord/FX parity (Kbd vs Seq B1) & multi-slot CAPTURE PATCH isolation (B1+B2+Live)",
              "kbd/seqV=" + std::to_string(kbdVoices) + "/" + std::to_string(seqVoices)
                  + ", parityMaxDiff=" + fmt(maxParityDiff, 6)
                  + ", capB1TailL/R=" + fmt(capB1TailL, 4) + "/" + fmt(capB1TailR, 4)
                  + ", concurrentV=" + std::to_string(concurrentVoices)
                  + ", mixPeak=" + fmt(mixPeak, 4));
    }
}

// ============================================================================
// T13: Musical Modal Manifolds, OCT -1 Shift, Bar Select/Loop, Mid-Hold Wobble Rate Locks & 1-Slot/Broadband Vocoder
// ============================================================================
void testWave141QualityOverhaul() {
    constexpr double kSr = 48000.0;

    // 1. T13a: Musical Pitch-Coherent Modal Manifolds (5 manifolds x 6 materials @ modalWarp=1.0)
    {
        const std::array<ManifoldType, 5> manifolds {{
            ManifoldType::ChladniPlate,
            ManifoldType::StiffBeam,
            ManifoldType::VocalFormant,
            ManifoldType::PoincareHorn,
            ManifoldType::DiffusePlate
        }};
        const std::array<MaterialType, 6> materials {{
            MaterialType::Wood,
            MaterialType::Glass,
            MaterialType::Steel,
            MaterialType::Brass,
            MaterialType::Nylon,
            MaterialType::MicroGlitch
        }};

        bool coreExact = true;
        bool r3InRange = true;
        bool strictlyMono = true;
        double maxCoreErr = 0.0;
        double minR3 = 99.0, maxR3 = 0.0;
        int monoFailCount = 0;
        std::string firstMonoFail;

        for (auto mf : manifolds) {
            for (auto mat : materials) {
                std::array<float, kNumBassPartials> r {};
                ModalManifolds::computeWarpedRatios(mf, mat, 1.0f, 1.0f, true, nullptr, 0.0f, r.data());
                const double e0 = std::abs(static_cast<double>(r[0]) - 1.0);
                const double e1 = std::abs(static_cast<double>(r[1]) - 2.0);
                const double e2 = std::abs(static_cast<double>(r[2]) - 3.0);
                maxCoreErr = std::max(maxCoreErr, std::max(e0, std::max(e1, e2)));
                if (e0 >= 1e-4 || e1 >= 1e-4 || e2 >= 1e-4) coreExact = false;
                minR3 = std::min(minR3, static_cast<double>(r[3]));
                maxR3 = std::max(maxR3, static_cast<double>(r[3]));
                if (r[3] < 3.95f || r[3] > 4.05f) r3InRange = false;
                for (size_t k = 1; k < kNumBassPartials; ++k) {
                    if (!isFinite(r[k]) || r[k] <= r[k - 1]) {
                        strictlyMono = false;
                        ++monoFailCount;
                        if (firstMonoFail.empty()) {
                            firstMonoFail = "mf=" + std::to_string(static_cast<int>(mf))
                                + ",mat=" + std::to_string(static_cast<int>(mat))
                                + ",k=" + std::to_string(k)
                                + "(" + fmt(r[k - 1], 4) + "->" + fmt(r[k], 4) + ")";
                        }
                    }
                }
            }
        }

        // Verify each analytical manifold differs distinctly from pure harmonics across k=4..63 & pairwise distinct
        bool allDistinctFromHarm = true;
        bool allPairwiseDistinct = true;
        double minHarmDev = 999.0;
        double minPairRms = 999.0;
        for (size_t i = 0; i < manifolds.size(); ++i) {
            const auto& ri = ModalManifolds::getManifoldRatios(manifolds[i]);
            double maxRelDev = 0.0;
            for (size_t k = 4; k < kNumBassPartials; ++k) {
                const double harm = static_cast<double>(k + 1);
                maxRelDev = std::max(maxRelDev, std::abs(static_cast<double>(ri[k]) - harm) / harm);
            }
            minHarmDev = std::min(minHarmDev, maxRelDev);
            if (maxRelDev < 0.01) allDistinctFromHarm = false;

            for (size_t j = i + 1; j < manifolds.size(); ++j) {
                const auto& rj = ModalManifolds::getManifoldRatios(manifolds[j]);
                double diffSq = 0.0;
                for (size_t k = 4; k < kNumBassPartials; ++k) {
                    const double d = static_cast<double>(ri[k]) - static_cast<double>(rj[k]);
                    diffSq += d * d;
                }
                const double pairRms = std::sqrt(diffSq / 60.0);
                minPairRms = std::min(minPairRms, pairRms);
                if (pairRms < 0.05) allPairwiseDistinct = false;
            }
        }

        check(coreExact && r3InRange && strictlyMono && allDistinctFromHarm && allPairwiseDistinct,
              "T13a: Musical pitch-coherent Modal Manifolds (5x6 @ warp=1: r[0..2]=1/2/3, r[3]~4, monotonic, distinct k=4..63)",
              "maxCoreErr=" + fmt(maxCoreErr, 7) + ", r3=[" + fmt(minR3, 3) + "," + fmt(maxR3, 3)
                  + "], monoFails=" + std::to_string(monoFailCount)
                  + (firstMonoFail.empty() ? "" : " (" + firstMonoFail + ")")
                  + ", minHarmDev=" + fmt(minHarmDev * 100.0, 2) + "%, minPairRms=" + fmt(minPairRms, 3));
    }

    // 2. T13b: OCT -1 (SubOctaveMode::SubMinusOne) drops BOTH Additive (subLevel=0 & 1) and Raw sample playback by -12 st
    {
        auto measureAdditiveFund = [&](float subLevel, SubOctaveMode octMode) {
            auto bass = std::make_unique<BassEngine>();
            bass->prepare(kSr, 256);
            Hx64Parameters p {};
            p.powerState       = true;
            p.bassLevel        = 0.90f;
            p.baseSpectrum     = BaseSpectrumType::Saw;
            p.subLockEnable    = true;
            p.subLevel         = subLevel;
            p.subOctave        = octMode;
            p.stereoSpreadMode = StereoSpreadMode::Mono;
            p.stereoWidth      = 0.0f;
            p.partialDetune    = 0.0f;
            p.specFilterMode   = SpectralFilterMode::LP24;
            p.specCutoff       = 16000.0f;
            p.specResonance    = 0.0f;
            p.transientMix     = 0.0f;
            p.bassAttack       = 0.002f;
            p.bassSustain      = 1.0f;
            bass->setVoiceAndChordMode(p.bassVoiceMode, p.bassChordMode);
            bass->noteOn(45, 1.0f, false); // A2 = 110 Hz (OCT -1 -> A1 = 55 Hz)
            constexpr size_t kN = 20480;
            std::vector<float> L(kN, 0.0f), R(kN, 0.0f);
            BassModInputs mod {};
            for (size_t off = 0; off < kN; off += 256) {
                bass->processBlock(L.data() + off, R.data() + off, 256, p, mod, nullptr, nullptr);
            }
            return dominantFreqHz(L, 4096, 16384, kSr, 30.0, 300.0);
        };

        const double fAdd0Same = measureAdditiveFund(0.0f, SubOctaveMode::SameOctave);
        const double fAdd0Sub  = measureAdditiveFund(0.0f, SubOctaveMode::SubMinusOne);
        const double fAdd1Same = measureAdditiveFund(1.0f, SubOctaveMode::SameOctave);
        const double fAdd1Sub  = measureAdditiveFund(1.0f, SubOctaveMode::SubMinusOne);

        // Raw sample playback with rawBlend=1.0, keyTrack=true (220 Hz @ A3 -> 110 Hz at OCT -1)
        auto measureRawFund = [&](SubOctaveMode octMode) {
            auto eng = std::make_unique<Hx64Engine>();
            eng->prepare(kSr, 256);
            RawSampleBuffer raw;
            raw.valid        = true;
            raw.sampleRate   = kSr;
            raw.numFrames    = 24000;
            raw.detectedF0Hz = 220.0f;
            raw.left.resize(24000);
            raw.right.resize(24000);
            for (int i = 0; i < 24000; ++i) {
                const float v = static_cast<float>(0.70 * std::sin(kTwoPiDouble * 220.0 * static_cast<double>(i) / kSr));
                raw.left[static_cast<size_t>(i)]  = v;
                raw.right[static_cast<size_t>(i)] = v;
            }
            eng->getRawSampleSlot(0).publish(raw);
            Hx64Parameters p {};
            p.powerState    = true;
            p.seqPlaying    = false;
            p.bassLevel     = 0.90f;
            p.subLevel      = 0.0f;
            p.subOctave     = octMode;
            p.bassAttack    = 0.001f;
            p.bassSustain   = 1.0f;
            p.limiterEnable = true;
            eng->setParameters(p);
            RawSampleConfig cfg {};
            cfg.rawBlend    = 1.0f;
            cfg.fxSend      = 0.0f;
            cfg.loopEnabled = true;
            cfg.keyTrack    = true;
            eng->setRawSampleConfig(cfg);
            eng->flushPendingEventsAndControl();
            eng->handleNoteOn(57, 1.0f, false); // A3 = 220 Hz (OCT -1 -> 110 Hz)
            constexpr size_t kN = 16384;
            std::vector<float> L(kN, 0.0f), R(kN, 0.0f);
            for (size_t off = 0; off < kN; off += 256) {
                eng->processBlock(L.data() + off, R.data() + off, 256, false, 0.0, 0.0);
            }
            return dominantFreqHz(L, 4096, 8192, kSr, 50.0, 500.0);
        };

        const double fRawSame = measureRawFund(SubOctaveMode::SameOctave);
        const double fRawSub  = measureRawFund(SubOctaveMode::SubMinusOne);

        const double rAdd0 = fAdd0Sub / std::max(fAdd0Same, 1.0);
        const double rAdd1 = fAdd1Sub / std::max(fAdd1Same, 1.0);
        const double rRaw  = fRawSub  / std::max(fRawSame,  1.0);
        check(std::abs(rAdd0 - 0.5) < 0.02 && std::abs(rAdd1 - 0.5) < 0.02 && std::abs(rRaw - 0.5) < 0.02,
              "T13b: OCT -1 drops BOTH additive (sub=0 & sub=1) and raw keyTracked voices exact -12 st (0.5x Hz)",
              "add0=" + fmt(fAdd0Same, 1) + "->" + fmt(fAdd0Sub, 1) + "Hz, add1=" + fmt(fAdd1Same, 1) + "->"
                  + fmt(fAdd1Sub, 1) + "Hz, raw=" + fmt(fRawSame, 1) + "->" + fmt(fRawSub, 1) + "Hz");
    }

    // 3. T13c: Manual Playing-Bar Selection, Live Bar Jump (0 stuck notes) & LOOP BAR [barStart, barStart+16)
    {
        auto seq = std::make_unique<GrooveSequencer>();
        seq->prepare(kSr);
        auto pat = GrooveSequencer::makeEmptyPatternHeap(4);
        const std::array<int, 4> barNotes {{ 36, 40, 43, 48 }};
        for (int b = 0; b < 4; ++b) {
            const size_t base = static_cast<size_t>(b * 16);
            pat->percLanes[0][base].active = true;
            pat->percLanes[0][base + 4].active = true;
            pat->bassSlots[0][base]     = { true,  barNotes[static_cast<size_t>(b)], 0.90f, false, true,  -1, false };
            pat->bassSlots[0][base + 1] = { false, barNotes[static_cast<size_t>(b)], 0.90f, false, false, -1, true  };
            pat->bassSlots[0][base + 2] = { false, barNotes[static_cast<size_t>(b)], 0.90f, false, false, -1, true  };
        }
        seq->setPattern(*pat);
        seq->setStartBar(2, true);
        const bool stoppedAtBar2 = (seq->getStartBar() == 2) && (seq->getCurrentBar() == 2);

        // Start playback from Bar 2 -> must fire note 43 first; then live jump to Bar 1 mid-hold -> clean NoteOff(43) + NoteOn(40)
        std::array<SeqEvent, 64> evs {};
        int firstNote = -1;
        bool jumpedCleanOff43 = false;
        int noteAfterJump = -1;
        std::set<int> activeNotes;
        for (int blk = 0; blk < 60; ++blk) {
            if (blk == 20) {
                seq->setStartBar(1, true); // Live jump while note 43 is still held!
            }
            const int cnt = seq->processBlock(evs.data(), 64, 256, true, 120.0f, 0.0f);
            for (int i = 0; i < cnt; ++i) {
                const auto& ev = evs[static_cast<size_t>(i)];
                if (ev.type == SeqEventType::BassNoteOn) {
                    activeNotes.insert(ev.midiNote);
                    if (firstNote < 0) firstNote = ev.midiNote;
                    if (blk >= 20 && noteAfterJump < 0) noteAfterJump = ev.midiNote;
                } else if (ev.type == SeqEventType::BassNoteOff) {
                    activeNotes.erase(ev.midiNote);
                    if (blk >= 20 && ev.midiNote == 43) jumpedCleanOff43 = true;
                }
            }
        }
        // Stop cleanly and confirm 0 stuck notes
        const int stopCnt = seq->processBlock(evs.data(), 64, 256, false, 120.0f, 0.0f);
        for (int i = 0; i < stopCnt; ++i) {
            if (evs[static_cast<size_t>(i)].type == SeqEventType::BassNoteOff) {
                activeNotes.erase(evs[static_cast<size_t>(i)].midiNote);
            }
        }

        // Hx64Engine integration: enqueueSeqSelectBar(2) + enqueueSeqLoopBar(true) loops strictly inside [32..47]
        auto eng = std::make_unique<Hx64Engine>();
        eng->prepare(kSr, 256);
        eng->setGroovePattern(*pat);
        auto p = eng->getParameters();
        p.powerState  = true;
        p.seqPlaying  = true;
        p.masterBpm   = 120.0f;
        p.masterSwing = 0.0f;
        eng->setParameters(p);
        eng->enqueueSeqSelectBar(2, true);
        eng->enqueueSeqLoopBar(true);
        const bool mirrorOk = (eng->getSeqStartBar() == 2) && eng->isSeqLoopSingleBar();

        std::array<float, 256> oL {}, oR {};
        int minStep = 999, maxStep = -1;
        int wrapCount = 0;
        int prevStep = -1;
        bool engFinite = true;
        float engPeak = 0.0f;
        // 3 bars @ 120 BPM = 288,000 samples = 1125 blocks of 256
        for (int blk = 0; blk < 1125; ++blk) {
            eng->processBlock(oL.data(), oR.data(), 256, false, 0.0, 0.0);
            for (int i = 0; i < 256; ++i) {
                if (!isFinite(oL[static_cast<size_t>(i)]) || !isFinite(oR[static_cast<size_t>(i)])) engFinite = false;
                engPeak = std::max(engPeak, std::max(std::abs(oL[static_cast<size_t>(i)]), std::abs(oR[static_cast<size_t>(i)])));
            }
            const int curStep = eng->getVisualizerFrame().currentSeqStep;
            minStep = std::min(minStep, curStep);
            maxStep = std::max(maxStep, curStep);
            if (prevStep >= 45 && curStep <= 34) ++wrapCount;
            prevStep = curStep;
        }

        const bool loopBarOk = mirrorOk && engFinite && (engPeak > 0.05f && engPeak <= 0.9885f)
                            && (minStep == 32) && (maxStep == 47) && (wrapCount >= 2);
        check(stoppedAtBar2 && firstNote == 43 && jumpedCleanOff43 && noteAfterJump == 40
                  && activeNotes.empty() && loopBarOk,
              "T13c: Manual start bar, live bar jump (0 stuck) & Hx64Engine LOOP BAR strictly inside [32..47]",
              "first=" + std::to_string(firstNote) + ", jump=" + std::to_string(noteAfterJump)
                  + ", stuck=" + std::to_string(activeNotes.size())
                  + ", loopSteps=[" + std::to_string(minStep) + ".." + std::to_string(maxStep)
                  + "], wraps=" + std::to_string(wrapCount));
    }

    // 4. T13d: Mid-Hold Sequencer Wobble Rate Locks (SeqEventType::BassRateLock) on Main + Captured Slots
    {
        auto seq = std::make_unique<GrooveSequencer>();
        seq->prepare(kSr);
        auto pat = GrooveSequencer::makeEmptyPatternHeap(1);
        // 4-step held note on B1: step 0 = Div1_4 (5), step 1 = tie(-1 hold), step 2 = tie(Div1_16=11), step 3 = tie(Div1_32=13)
        pat->bassSlots[0][0] = { true,  36, 0.92f, false, true,   5, false };
        pat->bassSlots[0][1] = { false, 36, 0.92f, false, false, -1, true  };
        pat->bassSlots[0][2] = { false, 36, 0.92f, false, false, 11, true  };
        pat->bassSlots[0][3] = { false, 36, 0.92f, false, false, 13, true  };
        seq->setPattern(*pat);

        std::array<SeqEvent, 64> evs {};
        int onCnt = 0, offCnt = 0;
        std::vector<int> lockRates;
        std::vector<int64_t> lockSamples;
        for (int64_t pos = 0; pos < 90000; pos += 256) { // 15 steps @ 120 BPM (strictly before bar wrap at 96000)
            const int cnt = seq->processBlock(evs.data(), 64, 256, true, 120.0f, 0.0f);
            for (int i = 0; i < cnt; ++i) {
                const auto& ev = evs[static_cast<size_t>(i)];
                if (ev.type == SeqEventType::BassNoteOn)   ++onCnt;
                if (ev.type == SeqEventType::BassNoteOff)  ++offCnt;
                if (ev.type == SeqEventType::BassRateLock) {
                    lockRates.push_back(ev.rateLock);
                    lockSamples.push_back(pos + ev.sampleOffset);
                }
            }
        }
        const bool seqEventOk = (onCnt == 1) && (offCnt == 1)
                             && (lockRates.size() == 2)
                             && (lockRates[0] == 11) && (lockRates[1] == 13)
                             && (std::abs(lockSamples[0] - 12000) <= 2)
                             && (std::abs(lockSamples[1] - 18000) <= 2);

        // Verify Hx64Engine main mWobble1 switches rate mid-hold without re-triggering
        auto engMain = std::make_unique<Hx64Engine>();
        engMain->prepare(kSr, 256);
        engMain->applyFactoryPreset(0, false);
        auto pm = engMain->getParameters();
        pm.powerState = true;
        pm.seqPlaying = true;
        pm.masterBpm  = 120.0f;
        engMain->setParameters(pm);
        engMain->setGroovePattern(*pat);

        RateDivision divStep1 = RateDivision::Div1_8;
        RateDivision divStep2 = RateDivision::Div1_8;
        RateDivision divStep3 = RateDivision::Div1_8;
        bool voiceHeldContinuously = true;
        std::array<float, 256> tmpL {}, tmpR {};
        for (int blk = 0; blk < 90; ++blk) { // 23040 samples (~3.84 steps)
            engMain->processBlock(tmpL.data(), tmpR.data(), 256, false, 0.0, 0.0);
            const int smp = (blk + 1) * 256;
            if (smp >= 1024 && smp <= 21000 && engMain->getBassEngine().getActiveVoiceCount() != 1) {
                voiceHeldContinuously = false;
            }
            if (smp >= 8000  && smp < 8300)  divStep1 = engMain->getWobble1().getRateDivision();
            if (smp >= 14000 && smp < 14300) divStep2 = engMain->getWobble1().getRateDivision();
            if (smp >= 20000 && smp < 20300) divStep3 = engMain->getWobble1().getRateDivision();
        }
        const bool mainWobbleSwitchOk = voiceHeldContinuously
                                     && (divStep1 == RateDivision::Div1_4)
                                     && (divStep2 == RateDivision::Div1_16)
                                     && (divStep3 == RateDivision::Div1_32);

        // Verify captured slot B2 (slot 1) mSlotWobble1[1] responds to mid-hold BassRateLock independently!
        auto renderCapturedSlotB2 = [&](int step2Lock, std::vector<float>& outL) {
            auto eng = std::make_unique<Hx64Engine>();
            eng->prepare(kSr, 256);
            auto cap = std::make_unique<CapturedSlotPatch>();
            const auto& pr0 = getFactoryPreset(0); // Filthy Wobble Sub (strong wobble1 -> SpecCutoff)
            cap->active = true;
            cap->params = pr0.params;
            cap->params.powerState     = true;
            cap->params.wobble1Depth   = 0.95f;
            cap->params.wobble1RateDiv = RateDivision::Div1_4;
            cap->params.lorenzDepth    = 0.0f; // deterministic comparison
            cap->msegs[0] = WobbleMseg::makePresetCurve(WobbleShapePreset::SineWub);
            cap->msegs[1] = WobbleMseg::makePresetCurve(WobbleShapePreset::Sharkfin);
            eng->setCapturedSlotPatch(1, *cap);

            // Keep Main live patch on a different preset so slot 1 runs purely through mSlotWobble1[1] + mSlotFx[1]
            eng->applyFactoryPreset(14, false);
            auto pl = eng->getParameters();
            pl.powerState = true;
            pl.seqPlaying = true;
            pl.masterBpm  = 120.0f;
            eng->setParameters(pl);

            auto pCap = GrooveSequencer::makeEmptyPatternHeap(1);
            pCap->bassTones[1] = BassSlotTone {}; // neutral follow-captured
            pCap->bassSlots[1][0] = { true,  36, 0.92f, false, true,  5, false }; // Div1_4
            pCap->bassSlots[1][1] = { false, 36, 0.92f, false, false, -1, true };
            pCap->bassSlots[1][2] = { false, 36, 0.92f, false, false, step2Lock, true };
            pCap->bassSlots[1][3] = { false, 36, 0.92f, false, false, -1, true };
            eng->setGroovePattern(*pCap);

            outL.assign(24576, 0.0f);
            std::vector<float> outR(24576, 0.0f);
            for (size_t off = 0; off < outL.size(); off += 256) {
                eng->processBlock(outL.data() + off, outR.data() + off, 256, false, 0.0, 0.0);
            }
        };

        std::vector<float> capSlowL, capFastL;
        renderCapturedSlotB2(5,  capSlowL); // hold Div1_4
        renderCapturedSlotB2(13, capFastL); // mid-hold switch to Div1_32 at step 2 (sample 12000)!
        double capDiffSq = 0.0;
        for (size_t i = 12288; i < 23040; ++i) {
            const double d = static_cast<double>(capFastL[i]) - static_cast<double>(capSlowL[i]);
            capDiffSq += d * d;
        }
        const double capMidHoldDiff = std::sqrt(capDiffSq / static_cast<double>(23040 - 12288));

        check(seqEventOk && mainWobbleSwitchOk && capMidHoldDiff > 0.05,
              "T13d: Mid-hold BassRateLock on tied steps switches Main mWobble1 & Captured mSlotWobble1[s] (0 re-trigger)",
              "on/off=" + std::to_string(onCnt) + "/" + std::to_string(offCnt)
                  + ", locks=" + std::to_string(lockRates.size())
                  + ", mainDiv=" + std::to_string(static_cast<int>(divStep1)) + "->"
                  + std::to_string(static_cast<int>(divStep2)) + "->" + std::to_string(static_cast<int>(divStep3))
                  + ", capSlotDiff=" + fmt(capMidHoldDiff, 4));
    }

    // 5. T13e: 1-Slot Synth Vocoding (Sample A x Live 64-Partial Synth + swapRoles) & 2-Slot Broadband Growl x Dark Cello
    {
        auto eng = std::make_unique<Hx64Engine>();
        eng->prepare(kSr, 256);

        // (a) 1-Slot Synth Vocoding: Slot A = 1200 Hz formant tone (+ subtle 300 Hz), Slot B = EMPTY!
        RawSampleBuffer mod1;
        mod1.valid        = true;
        mod1.sampleRate   = kSr;
        mod1.numFrames    = 48000;
        mod1.detectedF0Hz = 1200.0f;
        mod1.left.resize(48000);
        mod1.right.resize(48000);
        for (int i = 0; i < 48000; ++i) {
            const double t = static_cast<double>(i) / kSr;
            const float v = static_cast<float>(0.72 * std::sin(kTwoPiDouble * 1200.0 * t)
                                             + 0.08 * std::sin(kTwoPiDouble * 300.0 * t));
            mod1.left[static_cast<size_t>(i)]  = v;
            mod1.right[static_cast<size_t>(i)] = v;
        }
        eng->getRawSampleSlot(0).publish(mod1);
        eng->getRawSampleSlot(1).clear();

        Hx64Parameters p {};
        p.powerState       = true;
        p.seqPlaying       = false;
        p.bassLevel        = 0.85f;
        p.baseSpectrum     = BaseSpectrumType::Saw;
        p.subLevel         = 0.0f;
        p.morphAb          = 1.0f;
        p.specFilterMode   = SpectralFilterMode::LP24;
        p.specCutoff       = 16000.0f;
        p.specResonance    = 0.0f;
        p.zdfCutoff        = 18000.0f;
        p.grimeDrive       = 0.0f;
        p.ottSmash         = 0.0f;
        p.chorusMix        = 0.0f;
        p.bassAttack       = 0.002f;
        p.bassSustain      = 1.0f;
        p.limiterEnable    = true;
        eng->setParameters(p);

        auto renderEng = [&](const RawSampleConfig& cfg, std::vector<float>& L, std::vector<float>& R, float& outMaxPartial) {
            eng->reset();
            eng->setRawSampleConfig(cfg);
            eng->flushPendingEventsAndControl();
            eng->handleNoteOn(45, 0.92f, false); // A2 = 110 Hz
            L.assign(16384, 0.0f);
            R.assign(16384, 0.0f);
            for (size_t off = 0; off < L.size(); off += 256) {
                eng->processBlock(L.data() + off, R.data() + off, 256, false, 0.0, 0.0);
            }
            const auto vis = eng->getVisualizerFrame();
            outMaxPartial = 0.0f;
            for (float e : vis.partialEnergyL) outMaxPartial = std::max(outMaxPartial, e);
        };

        RawSampleConfig cfgSaw {};
        cfgSaw.rawBlend = 0.0f;
        std::vector<float> sawL, sawR, v1L, v1R, v1SwL, v1SwR;
        float maxPartSaw = 0.0f, maxPartVoc1 = 0.0f, maxPartSwap = 0.0f;
        renderEng(cfgSaw, sawL, sawR, maxPartSaw);

        RawSampleConfig cfgVoc1 {};
        cfgVoc1.rawBlend    = 1.0f;
        cfgVoc1.combineMode = SampleCombineMode::Vocode;
        cfgVoc1.fxSend      = 0.0f;
        cfgVoc1.loopEnabled = true;
        cfgVoc1.keyTrack    = false;
        cfgVoc1.vocFocus    = 0.85f;
        cfgVoc1.vocShift    = 0.0f;
        cfgVoc1.vocGrit     = 0.10f;
        cfgVoc1.swapRoles   = false;
        renderEng(cfgVoc1, v1L, v1R, maxPartVoc1);

        cfgVoc1.swapRoles = true;
        renderEng(cfgVoc1, v1SwL, v1SwR, maxPartSwap);

        const double rmsSaw  = rmsInRange(sawL, 4096, 14336);
        const double rmsVoc1 = rmsInRange(v1L,  4096, 14336);
        const double voc1VsSawDb = 20.0 * std::log10(std::max(rmsVoc1, 1e-12) / std::max(rmsSaw, 1e-12));

        const auto v1Spec = computeBhSpectrumMag(v1L, 4096, 4096);
        const double v1Hi = std::sqrt(bandEnergy(v1Spec, 950.0, 1500.0, kSr, 4096));
        const double v1Lo = std::sqrt(bandEnergy(v1Spec, 180.0, 420.0,  kSr, 4096));
        const double v1TiltDb = 20.0 * std::log10(std::max(v1Hi, 1e-12) / std::max(v1Lo, 1e-12));

        double sw1DiffSq = 0.0;
        for (size_t i = 4096; i < 14336; ++i) {
            const double d = static_cast<double>(v1L[i]) - static_cast<double>(v1SwL[i]);
            sw1DiffSq += d * d;
        }
        const double sw1Diff = std::sqrt(sw1DiffSq / static_cast<double>(14336 - 4096));
        const bool oneSlotOk = (voc1VsSawDb >= -6.0 && voc1VsSawDb <= 8.0)
                            && (v1TiltDb > 8.0)
                            && (maxPartVoc1 > 0.05f)
                            && (sw1Diff > 0.04);

        // (b) 2-Slot Broadband Growl (Slot A) x Dark Acoustic Cello (Slot B)
        RawSampleBuffer growlBuf, celloBuf;
        growlBuf.valid = celloBuf.valid = true;
        growlBuf.sampleRate = celloBuf.sampleRate = kSr;
        growlBuf.numFrames = celloBuf.numFrames = 48000;
        growlBuf.detectedF0Hz = 110.0f;
        celloBuf.detectedF0Hz = 110.0f;
        growlBuf.left.resize(48000); growlBuf.right.resize(48000);
        celloBuf.left.resize(48000); celloBuf.right.resize(48000);
        FastPRNG prng { 0x123456789ABCDEF0ULL };
        for (int i = 0; i < 48000; ++i) {
            const double t = static_cast<double>(i) / kSr;
            // Broadband talking growl with strong 1.2–4.0 kHz formant energy + grit
            const double g = 0.30 * std::sin(kTwoPiDouble * 110.0 * t)
                           + 0.35 * std::sin(kTwoPiDouble * 1450.0 * t)
                           + 0.30 * std::sin(kTwoPiDouble * 2750.0 * t)
                           + 0.22 * std::sin(kTwoPiDouble * 3900.0 * t)
                           + 0.14 * static_cast<double>(prng.nextSignedFloat());
            growlBuf.left[static_cast<size_t>(i)]  = static_cast<float>(std::tanh(g * 1.4) * 0.65);
            growlBuf.right[static_cast<size_t>(i)] = static_cast<float>(std::tanh(g * 1.4) * 0.62);

            // Dark acoustic cello (110 Hz with steep 1/k^2.4 rolloff — very dark upper spectrum!)
            double c = 0.0;
            for (int h = 1; h <= 10; ++h) {
                c += (0.55 / std::pow(static_cast<double>(h), 2.4)) * std::sin(kTwoPiDouble * 110.0 * static_cast<double>(h) * t);
            }
            celloBuf.left[static_cast<size_t>(i)]  = static_cast<float>(c);
            celloBuf.right[static_cast<size_t>(i)] = static_cast<float>(c * 0.95);
        }

        auto bass = std::make_unique<BassEngine>();
        bass->prepare(kSr, 256);
        RawSampleConfig cfg2 {};
        cfg2.rawBlend    = 1.0f;
        cfg2.combineMode = SampleCombineMode::Vocode;
        cfg2.fxSend      = 0.0f;
        cfg2.loopEnabled = true;
        cfg2.loopB       = true;
        cfg2.keyTrack    = false;
        cfg2.keyTrackB   = true;
        cfg2.vocFocus    = 0.75f;
        cfg2.vocShift    = 0.0f;
        cfg2.vocGrit     = 0.30f;

        bass->noteOn(45, 0.92f, false);
        constexpr size_t kN2 = 16384;
        std::vector<float> fxL(kN2, 0.0f), fxR(kN2, 0.0f), dryL(kN2, 0.0f), dryR(kN2, 0.0f);
        BassModInputs mod {};
        for (size_t off = 0; off < kN2; off += 256) {
            bass->processBlock(fxL.data() + off, fxR.data() + off, 256, p, mod, nullptr, nullptr,
                               dryL.data() + off, dryR.data() + off, &cfg2, &growlBuf, &celloBuf);
        }
        bool bbFinite = true;
        float bbPeak = 0.0f;
        for (size_t i = 0; i < kN2; ++i) {
            dryL[i] += fxL[i];
            dryR[i] += fxR[i];
            if (!isFinite(dryL[i]) || !isFinite(dryR[i])) bbFinite = false;
            bbPeak = std::max(bbPeak, std::max(std::abs(dryL[i]), std::abs(dryR[i])));
        }
        const double bbRms = rmsInRange(dryL, 4096, 14336);
        const auto bbSpec  = computeBhSpectrumMag(dryL, 4096, 4096);
        const double bbHiFormant = std::sqrt(bandEnergy(bbSpec, 1200.0, 5000.0, kSr, 4096));
        const bool broadbandOk = bbFinite && (bbRms > 0.08) && (bbPeak <= 1.25f) && (bbHiFormant > 0.04);

        check(oneSlotOk && broadbandOk,
              "T13e: 1-Slot Synth Vocoding (+swapRoles, Spectrum64 live) & 2-Slot Broadband Growl x Dark Cello",
              "1slotVsSaw=" + fmt(voc1VsSawDb, 2) + "dB, tilt=" + fmt(v1TiltDb, 1) + "dB, partE="
                  + fmt(maxPartVoc1, 3) + ", swapDiff=" + fmt(sw1Diff, 3)
                  + ", growlXCello(rms=" + fmt(bbRms, 3) + ",hiF=" + fmt(bbHiFormant, 3) + ",pk=" + fmt(bbPeak, 3) + ")");
    }
}

// ============================================================================
// T14: Wave 155 Musicality, Sample Lab WYSIWYG, Wobble-on-Raw, FM/Transient & Foley
// ============================================================================
void testWave155MusicalityAndSampleOverhaul() {
    constexpr double kSr = 48000.0;

    // 1. T14a: TRANSIENT Knob Punch & Cleanliness (Analytical Synth + SampleA)
    {
        auto renderAnalytical = [&](float transMix, std::vector<float>& L, std::vector<float>& R) {
            auto bass = std::make_unique<BassEngine>();
            bass->prepare(kSr, 256);
            Hx64Parameters p {};
            p.powerState       = true;
            p.bassLevel        = 0.90f;
            p.baseSpectrum     = BaseSpectrumType::Saw;
            p.subLockEnable    = true;
            p.subLevel         = 0.0f;
            p.stereoSpreadMode = StereoSpreadMode::Mono;
            p.stereoWidth      = 0.0f;
            p.specFilterMode   = SpectralFilterMode::LP24;
            p.specCutoff       = 16000.0f;
            p.specResonance    = 0.0f;
            p.transientMix     = transMix;
            p.bassAttack       = 0.002f;
            p.bassSustain      = 1.0f;
            bass->noteOn(45, 1.0f, false); // A2 = 110 Hz
            L.assign(8192, 0.0f);
            R.assign(8192, 0.0f);
            BassModInputs mod {};
            for (size_t off = 0; off < L.size(); off += 256) {
                bass->processBlock(L.data() + off, R.data() + off, 256, p, mod, nullptr, nullptr);
            }
        };

        std::vector<float> a0L, a0R, a1L, a1R;
        renderAnalytical(0.0f, a0L, a0R);
        renderAnalytical(1.0f, a1L, a1R);

        // Early attack window (< 24 ms = 1152 samples) vs steady-state (>= 26.7 ms = 1280 samples)
        double earlySq = 0.0;
        double earlyPeakDiff = 0.0;
        bool analFinite = true;
        for (size_t i = 0; i < 1152; ++i) {
            if (!isFinite(a1L[i]) || !isFinite(a1R[i])) analFinite = false;
            const double dL = static_cast<double>(a1L[i]) - static_cast<double>(a0L[i]);
            const double dR = static_cast<double>(a1R[i]) - static_cast<double>(a0R[i]);
            earlySq += 0.5 * (dL * dL + dR * dR);
            earlyPeakDiff = std::max(earlyPeakDiff, std::max(std::abs(dL), std::abs(dR)));
        }
        const double earlyDiffRms = std::sqrt(earlySq / 1152.0);

        double lateMaxDiff = 0.0;
        for (size_t i = 1280; i < a1L.size(); ++i) {
            if (!isFinite(a1L[i]) || !isFinite(a1R[i])) analFinite = false;
            lateMaxDiff = std::max(lateMaxDiff, std::max(
                std::abs(static_cast<double>(a1L[i]) - static_cast<double>(a0L[i])),
                std::abs(static_cast<double>(a1R[i]) - static_cast<double>(a0R[i]))));
        }

        // SampleA with extracted 20 ms percussive transient burst
        auto specA = std::make_unique<SpectralSampleData>();
        specA->clear();
        specA->valid = true;
        specA->detectedF0Hz = 110.0f;
        specA->harmonicityScore = 0.98f;
        specA->transientLength = 960; // 20 ms @ 48 kHz
        for (int i = 0; i < 960; ++i) {
            const double t = static_cast<double>(i) / kSr;
            const float burst = static_cast<float>(
                0.68 * std::exp(-t / 0.005) * std::sin(kTwoPiDouble * 2100.0 * t));
            specA->transientL[static_cast<size_t>(i)] = burst;
            specA->transientR[static_cast<size_t>(i)] = burst;
        }
        specA->ampCurve.fill(1.0f);
        specA->pitchCurveSemi.fill(0.0f);
        for (size_t f = 0; f < kNumSpectralFrames; ++f) {
            for (size_t k = 0; k < 12; ++k) {
                const float amp = 0.35f / static_cast<float>(k + 1);
                specA->ampL[f][k] = amp;
                specA->ampR[f][k] = amp;
                specA->freqRatio[f][k] = static_cast<float>(k + 1);
            }
        }

        auto renderSampleA = [&](float transMix, std::vector<float>& L, std::vector<float>& R) {
            auto bass = std::make_unique<BassEngine>();
            bass->prepare(kSr, 256);
            Hx64Parameters p {};
            p.powerState       = true;
            p.bassLevel        = 0.90f;
            p.baseSpectrum     = BaseSpectrumType::SampleA;
            p.subLockEnable    = true;
            p.subLevel         = 0.0f;
            p.stereoSpreadMode = StereoSpreadMode::Mono;
            p.stereoWidth      = 0.0f;
            p.specFilterMode   = SpectralFilterMode::LP24;
            p.specCutoff       = 16000.0f;
            p.specResonance    = 0.0f;
            p.transientMix     = transMix;
            p.bassAttack       = 0.001f;
            p.bassSustain      = 1.0f;
            bass->noteOn(45, 1.0f, false);
            L.assign(12288, 0.0f);
            R.assign(12288, 0.0f);
            BassModInputs mod {};
            for (size_t off = 0; off < L.size(); off += 256) {
                bass->processBlock(L.data() + off, R.data() + off, 256, p, mod, specA.get(), nullptr);
            }
        };

        std::vector<float> s0L, s0R, s1L, s1R;
        renderSampleA(0.0f, s0L, s0R);
        renderSampleA(1.0f, s1L, s1R);

        double sampEarlySq = 0.0;
        double sampLateMax = 0.0;
        bool sampFinite = true;
        for (size_t i = 0; i < 960; ++i) {
            if (!isFinite(s1L[i]) || !isFinite(s1R[i])) sampFinite = false;
            const double d = static_cast<double>(s1L[i]) - static_cast<double>(s0L[i]);
            sampEarlySq += d * d;
        }
        const double sampEarlyDiffRms = std::sqrt(sampEarlySq / 960.0);
        for (size_t i = 9600; i < s1L.size(); ++i) { // >= 200 ms: post-transient & post-12ms crossfade
            if (!isFinite(s1L[i]) || !isFinite(s1R[i])) sampFinite = false;
            sampLateMax = std::max(sampLateMax, std::abs(static_cast<double>(s1L[i]) - static_cast<double>(s0L[i])));
        }

        const bool analOk = analFinite && earlyDiffRms > 0.04 && earlyPeakDiff > 0.15 && lateMaxDiff < 1e-6;
        const bool sampOk = sampFinite && sampEarlyDiffRms > 0.06 && sampLateMax < 1e-4;
        check(analOk && sampOk,
              "T14a: TRANSIENT knob punch (<24 ms) & 0 steady-state diff (>=26 ms) on analytical Saw & SampleA",
              "sawEarlyRms=" + fmt(earlyDiffRms, 4) + ", sawPkDiff=" + fmt(earlyPeakDiff, 4)
                  + ", sawLateMax=" + fmt(lateMaxDiff, 7)
                  + ", sampEarlyRms=" + fmt(sampEarlyDiffRms, 4) + ", sampLateMax=" + fmt(sampLateMax, 6));
    }

    // 2. T14b: Coherent SPEC FM Richness across 0.5x, 2x, 3x, phi on 55 Hz bass (+ mono sub lock)
    {
        const std::array<SpectralFmRatio, 4> ratios {{
            SpectralFmRatio::Half,
            SpectralFmRatio::Two,
            SpectralFmRatio::Three,
            SpectralFmRatio::Phi
        }};
        constexpr size_t kN = 16384;

        auto renderFm = [&](SpectralFmRatio ratio, float depth, std::vector<float>& L, std::vector<float>& R) {
            auto bass = std::make_unique<BassEngine>();
            bass->prepare(kSr, 256);
            Hx64Parameters p {};
            p.powerState       = true;
            p.bassLevel        = 0.85f;
            p.baseSpectrum     = BaseSpectrumType::Saw;
            p.subLockEnable    = true;
            p.subLevel         = 0.50f;
            p.stereoSpreadMode = StereoSpreadMode::GoldenAngle;
            p.stereoWidth      = 0.85f;
            p.specFilterMode   = SpectralFilterMode::LP24;
            p.specCutoff       = 18000.0f;
            p.specResonance    = 0.0f;
            p.transientMix     = 0.0f;
            p.spectralFmRatio  = ratio;
            p.spectralFmDepth  = depth;
            p.bassAttack       = 0.002f;
            p.bassSustain      = 1.0f;
            bass->noteOn(33, 0.95f, false); // A1 = 55 Hz
            L.assign(kN, 0.0f);
            R.assign(kN, 0.0f);
            BassModInputs mod {};
            for (size_t off = 0; off < kN; off += 256) {
                bass->processBlock(L.data() + off, R.data() + off, 256, p, mod, nullptr, nullptr);
            }
        };

        std::vector<float> dryL, dryR;
        renderFm(SpectralFmRatio::Two, 0.0f, dryL, dryR);

        std::array<std::vector<float>, 4> fmL {}, fmR {};
        bool allFiniteBounded = true;
        double minDiffVsDry = 999.0;
        double maxSubBalDb = 0.0;
        for (size_t i = 0; i < ratios.size(); ++i) {
            renderFm(ratios[i], 1.0f, fmL[i], fmR[i]);
            float pk = 0.0f;
            double dSq = 0.0;
            for (size_t s = 4096; s < kN; ++s) {
                if (!isFinite(fmL[i][s]) || !isFinite(fmR[i][s])) allFiniteBounded = false;
                pk = std::max(pk, std::max(std::abs(fmL[i][s]), std::abs(fmR[i][s])));
                const double d = static_cast<double>(fmL[i][s]) - static_cast<double>(dryL[s]);
                dSq += d * d;
            }
            if (pk < 0.05f || pk > 1.5f) allFiniteBounded = false;
            minDiffVsDry = std::min(minDiffVsDry, std::sqrt(dSq / static_cast<double>(kN - 4096)));

            const auto magL = computeBhSpectrumMag(fmL[i], 4096, 8192);
            const auto magR = computeBhSpectrumMag(fmR[i], 4096, 8192);
            const double subL = peakMagNearFreq(magL, 55.0, kSr, 8192, 2);
            const double subR = peakMagNearFreq(magR, 55.0, kSr, 8192, 2);
            const double balDb = std::abs(20.0 * std::log10(std::max(subL, 1e-12) / std::max(subR, 1e-12)));
            maxSubBalDb = std::max(maxSubBalDb, balDb);
        }

        // Isolate k=0 alone with subLockEnable=true, GoldenAngle width=1.0 & spectralFmDepth=1.0:
        // must remain strictly pure mono sine (L==R, zero FM sidebands on k=0)
        float maxK0MonoErr = 0.0f;
        double k0SidebandDb = 0.0;
        {
            auto bass = std::make_unique<BassEngine>();
            bass->prepare(kSr, 256);
            Hx64Parameters p {};
            p.powerState       = true;
            p.bassLevel        = 0.85f;
            p.baseSpectrum     = BaseSpectrumType::Saw;
            p.subLockEnable    = true;
            p.subLevel         = 0.50f;
            p.stereoSpreadMode = StereoSpreadMode::GoldenAngle;
            p.stereoWidth      = 1.0f;
            p.specFilterMode   = SpectralFilterMode::LP24;
            p.specCutoff       = 18000.0f;
            p.specResonance    = 0.0f;
            p.transientMix     = 0.0f;
            p.spectralFmRatio  = SpectralFmRatio::Two;
            p.spectralFmDepth  = 1.0f;
            p.bassAttack       = 0.002f;
            p.bassSustain      = 1.0f;
            p.partialMask.fill(0.0f);
            p.partialMask[0]   = 1.0f;
            bass->noteOn(33, 0.95f, false);
            std::vector<float> k0L(kN, 0.0f), k0R(kN, 0.0f);
            BassModInputs mod {};
            for (size_t off = 0; off < kN; off += 256) {
                bass->processBlock(k0L.data() + off, k0R.data() + off, 256, p, mod, nullptr, nullptr);
            }
            for (size_t s = 4096; s < kN; ++s) {
                maxK0MonoErr = std::max(maxK0MonoErr, std::abs(k0L[s] - k0R[s]));
            }
            const auto magK0 = computeBhSpectrumMag(k0L, 4096, 8192);
            const double f55  = peakMagNearFreq(magK0, 55.0,  kSr, 8192, 2);
            const double f165 = peakMagNearFreq(magK0, 165.0, kSr, 8192, 2);
            k0SidebandDb = 20.0 * std::log10(std::max(f165, 1e-12) / std::max(f55, 1e-12));
        }

        double minPairDiff = 999.0;
        for (size_t i = 0; i < ratios.size(); ++i) {
            for (size_t j = i + 1; j < ratios.size(); ++j) {
                double dSq = 0.0;
                for (size_t s = 4096; s < kN; ++s) {
                    const double d = static_cast<double>(fmL[i][s]) - static_cast<double>(fmL[j][s]);
                    dSq += d * d;
                }
                minPairDiff = std::min(minPairDiff, std::sqrt(dSq / static_cast<double>(kN - 4096)));
            }
        }

        check(allFiniteBounded && minDiffVsDry > 0.08 && minPairDiff > 0.05
                  && maxK0MonoErr < 1e-5f && k0SidebandDb < -80.0 && maxSubBalDb < 2.0,
              "T14b: Coherent SPEC FM (0.5x/2x/3x/phi @ depth=1.0 on 55 Hz bass, rich distinct sidebands & pure k=0 mono sub)",
              "minDiffVsDry=" + fmt(minDiffVsDry, 4) + ", minPairDiff=" + fmt(minPairDiff, 4)
                  + ", k0MonoErr=" + fmt(maxK0MonoErr, 6) + ", k0Sb=" + fmt(k0SidebandDb, 1) + "dB");
    }

    // 3. T14c: RAW Sample Wobble-to-ZDF Bridge on Preset 1 (01 FILTHY WOBBLE SUB) & rawBlend=0 Bit-Identity
    {
        // Build a bright broadband raw sample (36-harmonic 110 Hz saw + noise)
        RawSampleBuffer bbRaw;
        bbRaw.valid = true;
        bbRaw.sampleRate = kSr;
        bbRaw.numFrames = 48000;
        bbRaw.detectedF0Hz = 110.0f;
        bbRaw.left.resize(48000);
        bbRaw.right.resize(48000);
        FastPRNG prng { 0xCAFEBABE13579BDFULL };
        for (int i = 0; i < 48000; ++i) {
            const double t = static_cast<double>(i) / kSr;
            double v = 0.0;
            for (int h = 1; h <= 36; ++h) {
                v += (0.40 / static_cast<double>(h)) * std::sin(kTwoPiDouble * 110.0 * static_cast<double>(h) * t);
            }
            v += 0.16 * static_cast<double>(prng.nextSignedFloat());
            const float s = static_cast<float>(std::clamp(v * 0.72, -0.95, 0.95));
            bbRaw.left[static_cast<size_t>(i)]  = s;
            bbRaw.right[static_cast<size_t>(i)] = s;
        }

        auto engRawWob = std::make_unique<Hx64Engine>();
        engRawWob->prepare(kSr, 256);
        engRawWob->applyFactoryPreset(0, false); // 01 FILTHY WOBBLE SUB (Wobble 1: 1/8 SineWub -> SpecCutoff)
        engRawWob->getRawSampleSlot(0).publish(bbRaw);

        auto p = engRawWob->getParameters();
        p.powerState  = true;
        p.seqPlaying  = false;
        p.masterBpm   = 120.0f; // 1/8 wobble cycle = 0.25 s = 12,000 samples
        p.lorenzDepth = 0.0f;   // deterministic wobble sweep measurement
        p.bassSustain = 0.92f;
        engRawWob->setParameters(p);

        RawSampleConfig rawFxCfg {};
        rawFxCfg.rawBlend    = 1.0f;
        rawFxCfg.fxSend      = 1.0f;
        rawFxCfg.loopEnabled = true;
        rawFxCfg.keyTrack    = false;
        engRawWob->setRawSampleConfig(rawFxCfg);
        engRawWob->flushPendingEventsAndControl();

        constexpr size_t kN = 48000; // 4 full 1/8 wobble cycles
        std::vector<float> wL(kN, 0.0f), wR(kN, 0.0f);
        engRawWob->handleNoteOn(36, 0.95f, false);
        bool wobFinite = true;
        float wobPeak = 0.0f;
        for (size_t off = 0; off < kN; off += 256) {
            const int n = static_cast<int>(std::min<size_t>(256, kN - off));
            engRawWob->processBlock(wL.data() + off, wR.data() + off, n, false, 0.0, 0.0);
            for (int i = 0; i < n; ++i) {
                const float l = wL[off + static_cast<size_t>(i)];
                const float r = wR[off + static_cast<size_t>(i)];
                if (!isFinite(l) || !isFinite(r)) wobFinite = false;
                wobPeak = std::max(wobPeak, std::max(std::abs(l), std::abs(r)));
            }
        }

        // Measure high-frequency (> 1.2 kHz) energy swing across steady wobble cycles [12000..44000)
        double minHfDb = 999.0;
        double maxHfDb = -999.0;
        for (size_t winStart = 12000; winStart + 1024 <= 44000; winStart += 256) {
            const auto spec = computeBhSpectrumMag(wL, winStart, 1024);
            const double hfRms = std::sqrt(bandEnergy(spec, 1200.0, 10000.0, kSr, 1024));
            const double hfDb = 20.0 * std::log10(std::max(hfRms, 1e-9));
            minHfDb = std::min(minHfDb, hfDb);
            maxHfDb = std::max(maxHfDb, hfDb);
        }
        const double hfSwingDb = maxHfDb - minHfDb;

        // Verify rawBlend == 0.0 stays 100% bit-identical whether or not a raw sample is loaded
        auto engRef0 = std::make_unique<Hx64Engine>();
        auto engRaw0 = std::make_unique<Hx64Engine>();
        engRef0->prepare(kSr, 256);
        engRaw0->prepare(kSr, 256);
        engRef0->applyFactoryPreset(0, false);
        engRaw0->applyFactoryPreset(0, false);
        engRaw0->getRawSampleSlot(0).publish(bbRaw);
        engRef0->setParameters(p);
        engRaw0->setParameters(p);
        RawSampleConfig zeroCfg {};
        zeroCfg.rawBlend = 0.0f;
        zeroCfg.fxSend   = 1.0f;
        engRef0->setRawSampleConfig(zeroCfg);
        engRaw0->setRawSampleConfig(zeroCfg);
        engRef0->flushPendingEventsAndControl();
        engRaw0->flushPendingEventsAndControl();

        std::vector<float> r0L(16384, 0.0f), r0R(16384, 0.0f), z0L(16384, 0.0f), z0R(16384, 0.0f);
        engRef0->handleNoteOn(36, 0.95f, false);
        engRaw0->handleNoteOn(36, 0.95f, false);
        for (size_t off = 0; off < 16384; off += 256) {
            engRef0->processBlock(r0L.data() + off, r0R.data() + off, 256, false, 0.0, 0.0);
            engRaw0->processBlock(z0L.data() + off, z0R.data() + off, 256, false, 0.0, 0.0);
        }
        float maxBitDiff = 0.0f;
        for (size_t i = 0; i < 16384; ++i) {
            maxBitDiff = std::max(maxBitDiff, std::abs(r0L[i] - z0L[i]));
            maxBitDiff = std::max(maxBitDiff, std::abs(r0R[i] - z0R[i]));
        }

        check(wobFinite && wobPeak <= 0.9885f && hfSwingDb > 8.0 && maxBitDiff == 0.0f,
              "T14c: Preset 1 RAW+FX SpecCutoff Wobble-to-ZDF bridge (>8 dB HF swing) & rawBlend=0 bit-identity",
              "hfSwing=" + fmt(hfSwingDb, 2) + " dB, pk=" + fmt(wobPeak, 4) + ", raw0BitDiff=" + fmt(maxBitDiff, 7));
    }

    // 4. T14d: Live SCRUB FRAME (frame_position) on RAW Playback (start pos & mid-hold live scrub)
    {
        // 2.0 s (96,000 samples) 2-zone raw buffer: [0..48000) = 220 Hz, [48000..96000) = 880 Hz
        RawSampleBuffer twoZone;
        twoZone.valid = true;
        twoZone.sampleRate = kSr;
        twoZone.numFrames = 96000;
        twoZone.detectedF0Hz = 220.0f;
        twoZone.left.resize(96000);
        twoZone.right.resize(96000);
        for (int i = 0; i < 96000; ++i) {
            const double t = static_cast<double>(i) / kSr;
            const double f = (i < 48000) ? 220.0 : 880.0;
            const float v = static_cast<float>(0.72 * std::sin(kTwoPiDouble * f * t));
            twoZone.left[static_cast<size_t>(i)]  = v;
            twoZone.right[static_cast<size_t>(i)] = v;
        }

        auto eng = std::make_unique<Hx64Engine>();
        eng->prepare(kSr, 256);
        eng->getRawSampleSlot(0).publish(twoZone);

        Hx64Parameters p {};
        p.powerState    = true;
        p.seqPlaying    = false;
        p.bassLevel     = 0.90f;
        p.subLevel      = 0.0f;
        p.wobble1Depth  = 0.0f;
        p.wobble2Depth  = 0.0f;
        p.lorenzDepth   = 0.0f;
        p.bassAttack    = 0.001f;
        p.bassSustain   = 1.0f;
        p.limiterEnable = true;

        RawSampleConfig cfg {};
        cfg.rawBlend    = 1.0f;
        cfg.fxSend      = 0.0f;
        cfg.loopEnabled = true;
        cfg.keyTrack    = false;
        eng->setRawSampleConfig(cfg);

        auto measureStartPosHz = [&](float framePos) {
            eng->reset();
            p.framePosition = framePos;
            eng->setParameters(p);
            eng->flushPendingEventsAndControl();
            eng->handleNoteOn(57, 0.95f, false);
            std::vector<float> L(8192, 0.0f), R(8192, 0.0f);
            for (size_t off = 0; off < L.size(); off += 256) {
                eng->processBlock(L.data() + off, R.data() + off, 256, false, 0.0, 0.0);
            }
            return dominantFreqHz(L, 1024, 4096, kSr, 100.0, 1400.0);
        };

        const double fStart00 = measureStartPosHz(0.0f);
        const double fStart60 = measureStartPosHz(0.60f);

        // Live mid-hold scrub WITHOUT retrigger: 0.0 -> 0.60 -> 0.10 on ONE held note
        eng->reset();
        p.framePosition = 0.0f;
        eng->setParameters(p);
        eng->flushPendingEventsAndControl();
        eng->handleNoteOn(57, 0.95f, false);

        auto renderSeg = [&](float nextFramePos, int& voicesOut) {
            p.framePosition = nextFramePos;
            eng->setParameters(p);
            std::vector<float> L(8192, 0.0f), R(8192, 0.0f);
            for (size_t off = 0; off < L.size(); off += 256) {
                eng->processBlock(L.data() + off, R.data() + off, 256, false, 0.0, 0.0);
            }
            voicesOut = eng->getBassEngine().getActiveVoiceCount();
            return dominantFreqHz(L, 1024, 4096, kSr, 100.0, 1400.0);
        };

        int v1 = 0, v2 = 0, v3 = 0;
        const double fLive1 = renderSeg(0.0f,  v1);
        const double fLive2 = renderSeg(0.60f, v2);
        const double fLive3 = renderSeg(0.10f, v3);

        const bool freqsOk = (std::abs(fStart00 - 220.0) < 12.0)
                          && (std::abs(fStart60 - 880.0) < 18.0)
                          && (std::abs(fLive1   - 220.0) < 12.0)
                          && (std::abs(fLive2   - 880.0) < 18.0)
                          && (std::abs(fLive3   - 220.0) < 12.0)
                          && (v1 == 1 && v2 == 1 && v3 == 1);

        check(freqsOk,
              "T14d: Live SCRUB FRAME (frame_position) sets RAW start position & scrubs live mid-hold (0 retrigger)",
              "start(0/0.6)=" + fmt(fStart00, 1) + "/" + fmt(fStart60, 1) + "Hz, live(0->0.6->0.1)="
                  + fmt(fLive1, 1) + "->" + fmt(fLive2, 1) + "->" + fmt(fLive3, 1) + "Hz");
    }

    // 5. T14e: Non-Stuttery 21 BOWED STEEL MODAL Preset (Silky sustained chords, no 1/4-note vertical chop)
    {
        const auto& pr21 = getFactoryPreset(20); // 21 BOWED STEEL MODAL
        const bool paramsOk = (pr21.params.wobble1Shape == WobbleShapePreset::SineWub)
                           && (pr21.params.wobble2Shape == WobbleShapePreset::SineWub)
                           && (pr21.params.spaceMode == SpaceMode::DimensionChorus)
                           && (std::abs(pr21.params.modalWarp - 0.42f) < 1e-4f)
                           && (pr21.params.baseSpectrum == BaseSpectrumType::Reese)
                           && (pr21.params.bassAttack >= 0.15f);

        auto eng = std::make_unique<Hx64Engine>();
        eng->prepare(kSr, 256);
        eng->applyFactoryPreset(20, false);
        auto p = eng->getParameters();
        p.powerState = true;
        p.seqPlaying = false;
        eng->setParameters(p);
        eng->flushPendingEventsAndControl();

        constexpr size_t kN = 120000; // 2.5 s sustained C minor triad
        std::vector<float> L(kN, 0.0f), R(kN, 0.0f);
        eng->handleNoteOn(48, 0.85f, false);
        eng->handleNoteOn(51, 0.85f, false);
        eng->handleNoteOn(55, 0.85f, false);

        bool allFinite = true;
        float pk = 0.0f;
        for (size_t off = 0; off < kN; off += 256) {
            const int n = static_cast<int>(std::min<size_t>(256, kN - off));
            eng->processBlock(L.data() + off, R.data() + off, n, false, 0.0, 0.0);
            for (int i = 0; i < n; ++i) {
                const float l = L[off + static_cast<size_t>(i)];
                const float r = R[off + static_cast<size_t>(i)];
                if (!isFinite(l) || !isFinite(r)) allFinite = false;
                pk = std::max(pk, std::max(std::abs(l), std::abs(r)));
            }
        }

        const double earlyRms  = rmsInRange(L, 0, 4096);
        const double steadyRms = rmsInRange(L, 24576, 114688);
        double maxAdjRmsRatio = 1.0;
        double prevWinRms = rmsInRange(L, 24576, 26624);
        for (size_t w = 26624; w + 2048 <= 114688; w += 2048) {
            const double curWinRms = rmsInRange(L, w, w + 2048);
            const double ratio = std::max(curWinRms, prevWinRms) / std::max(std::min(curWinRms, prevWinRms), 1e-6);
            maxAdjRmsRatio = std::max(maxAdjRmsRatio, ratio);
            prevWinRms = curWinRms;
        }

        check(paramsOk && allFinite && pk <= 0.9885f && earlyRms < steadyRms && steadyRms > 0.08 && maxAdjRmsRatio < 1.35,
              "T14e: 21 BOWED STEEL MODAL renders silky sustained chords (SineWub, DimensionChorus, modalWarp=0.42, 0 chop)",
              "earlyRms=" + fmt(earlyRms, 4) + ", steadyRms=" + fmt(steadyRms, 4)
                  + ", pk=" + fmt(pk, 4) + ", maxStepRatio=" + fmt(maxAdjRmsRatio, 3));
    }

    // 6. T14f: Crystal GLASS (0.74) & Buzz-Free METAL (0.92) Physical Foley
    {
        auto auditFoley = [&](float foleyModal, double& outFundHz, double& outCentHz, double& outMudFrac) {
            auto perc = std::make_unique<PercEngine>();
            perc->prepare(kSr, 256);
            Hx64Parameters p {};
            p.percMasterLevel = 1.0f;
            p.percGrimeDrive  = 0.0f;
            p.percRoomMix     = 0.0f;
            p.foleyPitch      = 520.0f;
            p.foleyDecay      = 0.28f;
            p.foleyModal      = foleyModal;
            p.foleyLevel      = 1.0f;

            constexpr int kLen = 16384;
            std::vector<float> L(kLen, 0.0f), R(kLen, 0.0f), kEnv(kLen, 0.0f);
            perc->triggerLane(3, 1.0f, 0.0f, 0.0f, -1.0f);
            for (int pos = 0; pos < kLen; pos += 256) {
                perc->processBlock(L.data() + pos, R.data() + pos, kEnv.data() + pos, 256, p);
            }
            std::vector<float> mono(kLen);
            for (size_t i = 0; i < kLen; ++i) mono[i] = 0.5f * (L[i] + R[i]);

            const auto mag = computeBhSpectrumMag(mono, 0, 8192);
            double cNum = 0.0, cDen = 0.0;
            for (size_t b = 1; b < mag.size(); ++b) {
                const double f = static_cast<double>(b) * (kSr / 8192.0);
                cNum += mag[b] * f;
                cDen += mag[b];
            }
            outCentHz = (cDen > 1e-12) ? (cNum / cDen) : 0.0;
            outFundHz = dominantFreqHz(mono, 0, 8192, kSr, 100.0, 6000.0);
            const double totE = bandEnergy(mag, 20.0, 22000.0, kSr, 8192);
            const double mudE = bandEnergy(mag, 20.0, 500.0,   kSr, 8192);
            outMudFrac = (totE > 1e-12) ? (mudE / totE) : 1.0;
        };

        double glassFund = 0.0, glassCent = 0.0, glassMud = 1.0;
        double metalFund = 0.0, metalCent = 0.0, metalMud = 1.0;
        auditFoley(0.74f, glassFund, glassCent, glassMud);
        auditFoley(0.92f, metalFund, metalCent, metalMud);

        const bool glassOk = (glassFund > 1200.0) && (glassMud < 0.02) && (glassCent > 2400.0);
        const bool metalOk = (metalFund > 750.0)  && (metalMud < 0.03) && (metalCent > 2400.0);
        check(glassOk && metalOk,
              "T14f: Crystal GLASS (>1.2 kHz ring, <2% mud) & buzz-free METAL (>2.4 kHz cent, <3% mud, 0 DC buzz)",
              "glass(f0=" + fmt(glassFund, 0) + "Hz,cent=" + fmt(glassCent, 0) + "Hz,mud=" + fmt(glassMud * 100.0, 2) + "%), "
                  + "metal(f0=" + fmt(metalFund, 0) + "Hz,cent=" + fmt(metalCent, 0) + "Hz,mud=" + fmt(metalMud * 100.0, 2) + "%)");
    }

    // 7. T14g: Zero Zipper Noise across 256-sample Block Sweeps (Grime 5 modes, OTT, Macro-Grime chain, ZDF 6 modes)
    {
        constexpr int kBlock = 256;
        constexpr int kWarmBlks = 4;
        constexpr int kUpBlks   = 24;
        constexpr int kDownBlks = 24;
        constexpr int kTailBlks = 4;
        constexpr int kTotalBlks = kWarmBlks + kUpBlks + kDownBlks + kTailBlks;
        constexpr size_t kTotalN = static_cast<size_t>(kTotalBlks * kBlock);

        auto sweepCurveAt = [&](int blk) -> float {
            if (blk < kWarmBlks) return 0.0f;
            if (blk < kWarmBlks + kUpBlks) {
                return static_cast<float>(blk - kWarmBlks + 1) / static_cast<float>(kUpBlks);
            }
            if (blk < kWarmBlks + kUpBlks + kDownBlks) {
                return 1.0f - static_cast<float>(blk - (kWarmBlks + kUpBlks) + 1) / static_cast<float>(kDownBlks);
            }
            return 0.0f;
        };

        // Measure 2nd-order finite-difference curvature spikes near block boundaries (b*256) & 4x FIR offset (+16)
        // vs smooth interior samples across all active sweep blocks.
        struct ZipperMetrics {
            bool   finite    { true };
            double peakRatio { 0.0 };
            double rmsRatio  { 0.0 };
        };
        auto analyzeZipper = [&](const std::vector<float>& y) -> ZipperMetrics {
            ZipperMetrics m {};
            for (float v : y) {
                if (!isFinite(v)) m.finite = false;
            }
            double bndPk = 0.0, intPk = 0.0;
            double bndSq = 0.0, intSq = 0.0;
            size_t bndN = 0, intN = 0;
            for (int blk = kWarmBlks; blk < kWarmBlks + kUpBlks + kDownBlks; ++blk) {
                const size_t base = static_cast<size_t>(blk * kBlock);
                for (int i = 0; i < kBlock; ++i) {
                    const size_t idx = base + static_cast<size_t>(i);
                    if (idx < 2 || idx >= y.size()) continue;
                    const double d2 = std::abs(static_cast<double>(y[idx])
                                               - 2.0 * static_cast<double>(y[idx - 1])
                                               + static_cast<double>(y[idx - 2]));
                    const bool nearBoundary = (i <= 2) || (i >= kBlock - 2) || (i >= 14 && i <= 18);
                    const bool inInterior   = (i >= 24 && i < kBlock - 8);
                    if (nearBoundary) {
                        bndPk = std::max(bndPk, d2);
                        bndSq += d2 * d2;
                        ++bndN;
                    } else if (inInterior) {
                        intPk = std::max(intPk, d2);
                        intSq += d2 * d2;
                        ++intN;
                    }
                }
            }
            const double bndRms = (bndN > 0) ? std::sqrt(bndSq / static_cast<double>(bndN)) : 0.0;
            const double intRms = (intN > 0) ? std::sqrt(intSq / static_cast<double>(intN)) : 0.0;
            m.peakRatio = bndPk  / std::max(intPk,  1e-6);
            m.rmsRatio  = bndRms / std::max(intRms, 1e-6);
            return m;
        };

        auto fillSine220 = [&](std::vector<float>& L, std::vector<float>& R) {
            L.resize(kTotalN);
            R.resize(kTotalN);
            for (size_t i = 0; i < kTotalN; ++i) {
                const float s = static_cast<float>(0.55 * std::sin(kTwoPiDouble * 220.0 * static_cast<double>(i) / kSr));
                L[i] = s;
                R[i] = s;
            }
        };

        // (a) OversampledGrimeShaper4x: grimeDrive 0 -> 1 -> 0 across all 5 GrimeModes
        const std::array<GrimeMode, 5> grimeModes {{
            GrimeMode::TubeAsym,
            GrimeMode::Wavefold,
            GrimeMode::HardScream,
            GrimeMode::OctaveFuzz,
            GrimeMode::BitSrr
        }};
        double worstGrimePk = 0.0, worstGrimeRms = 0.0;
        bool grimeOk = true;
        for (auto mode : grimeModes) {
            OversampledGrimeShaper4x shaper;
            shaper.prepare(kSr);
            std::vector<float> L, R;
            fillSine220(L, R);
            for (int blk = 0; blk < kTotalBlks; ++blk) {
                const float u = sweepCurveAt(blk);
                const float tone = 0.35f + 0.45f * u;
                shaper.processBlock(L.data() + blk * kBlock, R.data() + blk * kBlock, kBlock, mode, u, tone);
            }
            const auto zm = analyzeZipper(L);
            worstGrimePk  = std::max(worstGrimePk,  zm.peakRatio);
            worstGrimeRms = std::max(worstGrimeRms, zm.rmsRatio);
            if (!zm.finite || zm.peakRatio > 1.35 || zm.rmsRatio > 1.45) grimeOk = false;
        }

        // (b) MultibandOttSmash: ottSmash 0 -> 1 -> 0 across 120 Hz / 2500 Hz LR4 crossovers
        MultibandOttSmash ott;
        ott.prepare(kSr);
        std::vector<float> ottL, ottR;
        fillSine220(ottL, ottR);
        for (int blk = 0; blk < kTotalBlks; ++blk) {
            const float u = sweepCurveAt(blk);
            ott.processBlock(ottL.data() + blk * kBlock, ottR.data() + blk * kBlock, kBlock, u);
        }
        const auto ottZm = analyzeZipper(ottL);
        const bool ottOk = ottZm.finite && (ottZm.peakRatio <= 1.25) && (ottZm.rmsRatio <= 1.25);

        // (c) Full macro_grime chain (GrimeFxChain::processBassChain sweeping grimeDrive + tone + ottSmash across all 5 modes)
        double worstMacroPk = 0.0, worstMacroRms = 0.0;
        bool macroOk = true;
        for (auto mode : grimeModes) {
            auto fx = std::make_unique<GrimeFxChain>();
            fx->prepare(kSr, kBlock);
            std::vector<float> L, R;
            fillSine220(L, R);
            Hx64Parameters p {};
            p.powerState     = true;
            p.zdfFilterMode  = ZdfFilterMode::LP24Fat;
            p.zdfCutoff      = 14000.0f;
            p.zdfResonance   = 0.15f;
            p.grimeMode      = mode;
            p.grimeSubBypass = true;
            p.chorusMix      = 0.0f;
            for (int blk = 0; blk < kTotalBlks; ++blk) {
                const float u = sweepCurveAt(blk);
                p.grimeDrive = u;
                p.grimeTone  = 0.35f + 0.45f * u;
                p.ottSmash   = 0.65f * u;
                fx->processBassChain(L.data() + blk * kBlock, R.data() + blk * kBlock, kBlock, p, 0.0f);
            }
            const auto zm = analyzeZipper(L);
            worstMacroPk  = std::max(worstMacroPk,  zm.peakRatio);
            worstMacroRms = std::max(worstMacroRms, zm.rmsRatio);
            if (!zm.finite || zm.peakRatio > 1.35 || zm.rmsRatio > 1.35) macroOk = false;
        }

        // (d) ZdfWaspFilter cutoff + resonance sweep across all 6 filter modes
        const std::array<ZdfFilterMode, 6> zdfModes {{
            ZdfFilterMode::LP12,
            ZdfFilterMode::LP24Fat,
            ZdfFilterMode::LpNotch,
            ZdfFilterMode::DoubleNotch,
            ZdfFilterMode::BP24,
            ZdfFilterMode::HP24
        }};
        double worstZdfPk = 0.0, worstZdfRms = 0.0;
        bool zdfOk = true;
        for (auto fm : zdfModes) {
            ZdfWaspFilter zdf;
            zdf.prepare(kSr);
            std::vector<float> L, R;
            fillSine220(L, R);
            for (int blk = 0; blk < kTotalBlks; ++blk) {
                const float u = sweepCurveAt(blk);
                const float cutHz = 180.0f * std::pow(36.0f, u); // 180 Hz -> 6480 Hz -> 180 Hz
                const float res   = 0.15f + 0.65f * u;
                zdf.processBlock(L.data() + blk * kBlock, R.data() + blk * kBlock, kBlock, cutHz, res, fm, 0.0f);
            }
            const auto zm = analyzeZipper(L);
            worstZdfPk  = std::max(worstZdfPk,  zm.peakRatio);
            worstZdfRms = std::max(worstZdfRms, zm.rmsRatio);
            if (!zm.finite || zm.peakRatio > 1.25 || zm.rmsRatio > 1.25) zdfOk = false;
        }

        check(grimeOk && ottOk && macroOk && zdfOk,
              "T14g: Zero zipper noise across 256-sample block sweeps (Grime 5 modes, OTT, Macro-Grime chain, ZDF 6 modes)",
              "grimePk/Rms=" + fmt(worstGrimePk, 2) + "/" + fmt(worstGrimeRms, 2)
                  + ", ottPk/Rms=" + fmt(ottZm.peakRatio, 2) + "/" + fmt(ottZm.rmsRatio, 2)
                  + ", macroPk/Rms=" + fmt(worstMacroPk, 2) + "/" + fmt(worstMacroRms, 2)
                  + ", zdfPk/Rms=" + fmt(worstZdfPk, 2) + "/" + fmt(worstZdfRms, 2));
    }
}

} // namespace

int main() {
    std::cout << "=== BRAUN HX-64 DSP Unit Tests (Tier 1 & 2) ===\n";
    testLutAndHarmonics();
    testMonoLockedSubCoherence();
    testNyquistAliasRejection();
    testModalManifoldsAndMaterials();
    testSpectralFilters();
    testWobbleMseg();
    testPercEngine();
    testGrooveSequencer();
    testGrimeFxChain();
    testRawStereoSamplerAndCombiner();
    testPhase3AudioQualityAnd32BarSeq();
    testFourBassSlotsFoleySwingAndStuckNotes();
    testWave141QualityOverhaul();
    testWave155MusicalityAndSampleOverhaul();

    std::cout << "\nSummary: " << gPassed << " passed, " << gFailed << " failed.\n";
    return (gFailed == 0) ? 0 : 1;
}
