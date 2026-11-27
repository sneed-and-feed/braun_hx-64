#include "SpectralFilters.h"

#include <algorithm>
#include <cmath>

namespace braun::hx64 {

namespace {

// Calibrated 3-peak vocal & electronic talking growl formant table:
// 0: A ("ah"), 1: E ("eh"), 2: I ("ee"), 3: O ("oh"),
// 4: U ("oo"), 5: YOI, 6: WUB, 7: MONSTER
constexpr std::array<FormantPreset, SpectralFilters::kNumFormantVowels> kFormantTable {{
    // 0: A (Peterson & Barney adult vocal tract)
    { { 730.0f, 1090.0f, 2440.0f }, {  85.0f, 115.0f, 175.0f }, { 1.00f, 0.85f, 0.55f } },
    // 1: E
    { { 530.0f, 1840.0f, 2480.0f }, {  75.0f, 125.0f, 185.0f }, { 1.00f, 0.90f, 0.65f } },
    // 2: I
    { { 270.0f, 2290.0f, 3010.0f }, {  60.0f, 135.0f, 200.0f }, { 1.00f, 0.88f, 0.72f } },
    // 3: O
    { { 570.0f,  840.0f, 2410.0f }, {  75.0f,  95.0f, 170.0f }, { 1.00f, 0.82f, 0.48f } },
    // 4: U
    { { 300.0f,  870.0f, 2240.0f }, {  60.0f,  95.0f, 160.0f }, { 1.00f, 0.76f, 0.42f } },
    // 5: YOI (lush talking dubstep/riddim vowel with widened musical formant bandwidths)
    { { 420.0f, 1650.0f, 2950.0f }, {  78.0f, 148.0f, 232.0f }, { 1.05f, 1.08f, 0.82f } },
    // 6: WUB (warm chest-rattling low-throat vowel)
    { { 210.0f,  620.0f, 1850.0f }, {  74.0f, 120.0f, 205.0f }, { 1.12f, 0.96f, 0.56f } },
    // 7: MONSTER (wide neuro/growl formant spread without nasal whistling)
    { { 340.0f, 1220.0f, 3450.0f }, {  72.0f, 136.0f, 260.0f }, { 1.08f, 1.12f, 0.92f } }
}};

// Fast helper: 3-tap energy-preserving spectral smoothing pass
void applyBlurPass(float* amp64, float alpha, bool preserveSub) noexcept {
    alignas(32) std::array<float, kNumBassPartials> tmp {};
    const float center = 1.0f - 2.0f * alpha;
    const float edge   = 1.0f - alpha;

    tmp[0] = preserveSub ? amp64[0] : (edge * amp64[0] + alpha * amp64[1]);
    for (size_t k = 1; k < kNumBassPartials - 1; ++k) {
        tmp[k] = alpha * amp64[k - 1] + center * amp64[k] + alpha * amp64[k + 1];
    }
    tmp[kNumBassPartials - 1] = edge * amp64[kNumBassPartials - 1]
                              + alpha * amp64[kNumBassPartials - 2];

    for (size_t k = 0; k < kNumBassPartials; ++k) {
        amp64[k] = flushDenormal(tmp[k]);
    }
}

} // namespace

void SpectralFilters::computeFormantPeaks(float formantVowel,
                                          float formantShiftSemi,
                                          std::array<float, 3>& outFreqHz,
                                          std::array<float, 3>& outBwHz,
                                          std::array<float, 3>& outGain) noexcept {
    const float v = safeClamp(formantVowel, 0.0f, 1.0f, 0.0f);
    const float shiftSemi = safeClamp(formantShiftSemi, -12.0f, 12.0f, 0.0f);
    const float shiftRatio = semitonesToRatio(shiftSemi);

    const float scaled = v * static_cast<float>(kNumFormantVowels - 1);
    const size_t idx0 = static_cast<size_t>(scaled);
    const size_t idx1 = std::min(idx0 + 1, kNumFormantVowels - 1);
    const float frac = scaled - static_cast<float>(idx0);

    const auto& p0 = kFormantTable[idx0];
    const auto& p1 = kFormantTable[idx1];

    for (size_t i = 0; i < 3; ++i) {
        // Log-frequency geodesic interpolation across vowel presets keeps pitch perception smooth
        const float fInterp = std::exp(linearInterpolate(std::log(p0.freqHz[i]),
                                                         std::log(p1.freqHz[i]),
                                                         frac));
        const float bwInterp = std::exp(linearInterpolate(std::log(p0.bwHz[i]),
                                                          std::log(p1.bwHz[i]),
                                                          frac));
        outFreqHz[i] = safeClamp(fInterp * shiftRatio, 60.0f, 16000.0f, 500.0f);
        outBwHz[i]   = safeClamp(bwInterp * std::sqrt(shiftRatio), 25.0f, 2500.0f, 100.0f);
        outGain[i]   = safeClamp(linearInterpolate(p0.gain[i], p1.gain[i], frac), 0.1f, 2.0f, 1.0f);
    }
}

float SpectralFilters::evaluateFilterGain(SpectralFilterMode mode,
                                          float freqHz,
                                          float cutoffHz,
                                          float resonance,
                                          const std::array<float, 3>& formantFreqHz,
                                          const std::array<float, 3>& formantBwHz,
                                          const std::array<float, 3>& formantGain) noexcept {
    const float f   = safeClamp(freqHz, 5.0f, 48000.0f, 100.0f);
    const float fc  = safeClamp(cutoffHz, 20.0f, 20000.0f, 1600.0f);
    const float res = safeClamp(resonance, 0.0f, 1.0f, 0.30f);

    float gain = 1.0f;

    switch (mode) {
        case SpectralFilterMode::LP24: {
            // Smooth 24 dB/oct (4th-order Butterworth magnitude) + Gaussian resonant peak at fc
            const float u = f / fc;
            float base = 0.0f;
            if (u < 16.0f) {
                const float u2 = u * u;
                const float u4 = u2 * u2;
                const float u8 = u4 * u4;
                base = 1.0f / std::sqrt(1.0f + u8);
            }
            const float logDist = std::log2(u);
            const float sigma   = 0.42f - 0.28f * res; // narrows from 0.42 -> 0.14 octaves
            const float bellArg = logDist / sigma;
            const float bell    = (bellArg * bellArg < 32.0f)
                                  ? std::exp(-0.5f * bellArg * bellArg)
                                  : 0.0f;
            const float resBoost = (2.4f * res * res + 0.35f * res) * bell;
            gain = base + resBoost;
            break;
        }

        case SpectralFilterMode::LP96Brick: {
            // Razor-steep 96 dB/oct (16th-order brickwall) + surgical resonant peak
            const float u = f / fc;
            float base = 0.0f;
            if (u < 3.0f) {
                const float u2  = u * u;
                const float u4  = u2 * u2;
                const float u8  = u4 * u4;
                const float u16 = u8 * u8;
                const float u32 = u16 * u16;
                base = 1.0f / std::sqrt(1.0f + u32);
            }
            const float logDist = std::log2(u);
            const float sigma   = 0.24f - 0.16f * res; // tight 0.24 -> 0.08 octaves
            const float bellArg = logDist / sigma;
            const float bell    = (bellArg * bellArg < 32.0f)
                                  ? std::exp(-0.5f * bellArg * bellArg)
                                  : 0.0f;
            const float resBoost = (2.8f * res * res + 0.40f * res) * bell;
            gain = base + resBoost;
            break;
        }

        case SpectralFilterMode::BandPass: {
            // Tunable log-frequency Gaussian bandpass with resonance sharpening and gain makeup
            const float logDist = std::log2(f / fc);
            const float sigma   = 1.35f - 1.08f * res; // wide 1.35 oct -> surgical 0.27 oct
            const float arg     = logDist / sigma;
            const float bell    = (arg * arg < 36.0f) ? std::exp(-0.5f * arg * arg) : 0.0f;
            gain = (1.0f + 1.65f * res) * bell;
            break;
        }

        case SpectralFilterMode::VowelFormant: {
            // 3-peak Gaussian formant mask across calibrated A,E,I,O,U,YOI,WUB,MONSTER table
            // Higher resonance sharpens formant Q and deepens inter-formant notches.
            const float qScale   = 1.25f - 0.72f * res; // BW multiplier: 1.25 (soft) -> 0.53 (sharp vocal)
            const float peakGain = 0.90f + 0.85f * res;
            float formantSum = 0.0f;

            const float minSigmaOct = 0.20f - 0.11f * res; // Smooth multi-harmonic formant width: 0.20 -> 0.09 oct

            for (size_t i = 0; i < 3; ++i) {
                const float fk  = formantFreqHz[i];
                const float bwk = std::max(24.0f, formantBwHz[i] * qScale);
                // Convert linear Hz bandwidth to log-frequency Gaussian width so 3-6 adjacent harmonics share each peak smoothly
                const float sigmaOct = std::max(minSigmaOct, bwk / (fk * 0.92f));
                const float distOct  = std::log2(f / fk);
                const float arg      = distOct / sigmaOct;
                if (arg * arg < 36.0f) {
                    formantSum += formantGain[i] * std::exp(-0.5f * arg * arg);
                }
            }

            // Warm inter-formant body floor prevents thin/hollow vocal valleys at musical resonances
            const float floorLevel = 0.24f * (1.0f - 0.85f * res);
            float vocalResp = floorLevel + peakGain * formantSum;

            // Gentle upper-spectrum ceiling tied to 3*fc:
            // At default fc=1600 Hz, ceiling=4800 Hz preserves F1/F2/F3 within <0.1 dB;
            // pulling fc down toward 100 Hz smoothly closes the growl into a deep sub wub.
            const float ceilingHz = fc * 3.0f;
            const float uCeil = f / ceilingHz;
            if (uCeil > 0.5f) {
                float ceilGain = 0.0f;
                if (uCeil < 16.0f) {
                    const float u2 = uCeil * uCeil;
                    const float u4 = u2 * u2;
                    const float u8 = u4 * u4;
                    ceilGain = 1.0f / std::sqrt(1.0f + u8);
                }
                vocalResp *= ceilGain;
            }
            gain = vocalResp;
            break;
        }

        case SpectralFilterMode::Comb: {
            // Linear-frequency periodic sinusoidal comb (peaks at n * fc, notches at (n + 0.5) * fc)
            const float combSpacing = std::max(25.0f, fc * 0.5f);
            const float phaseCycles = f / combSpacing;
            const float cosVal = AlignedSinLut::cosNorm(phaseCycles);
            const float ridge  = 0.5f + 0.5f * cosVal; // [0, 1]
            const float depth  = 0.30f + 0.68f * res;
            // Sharpen peaks as resonance increases
            const float shaped = (res > 0.01f)
                ? std::pow(std::max(0.0f, ridge), 1.0f + 2.4f * res)
                : ridge;
            const float baseComb = (1.0f - depth) + depth * shaped * (1.0f + 1.35f * res);
            gain = baseComb;
            break;
        }

        case SpectralFilterMode::Phaser: {
            // Log-frequency (octave-periodic) allpass-style phaser notches & resonant ridges
            const float octPos = std::log2(f / fc);
            // 1.5 cycles per octave creates classic sweeping multi-stage stereo phaser notches
            const float cosVal = AlignedSinLut::cosNorm(octPos * 1.5f);
            const float ridge  = 0.5f + 0.5f * cosVal; // [0, 1]
            const float depth  = 0.30f + 0.68f * res;
            const float notch  = (1.0f - depth) + depth * (ridge * ridge);
            const float boost  = 1.0f + 0.95f * res * ridge;
            gain = notch * boost;
            break;
        }

        default: {
            gain = 1.0f;
            break;
        }
    }

    return safeClamp(gain, 0.0f, 3.5f, 1.0f);
}

void SpectralFilters::applyInPlace(float* ampL64,
                                   float* ampR64,
                                   const float* freqHz64,
                                   const SpectralFilterParams& params,
                                   const float* partialMask64) noexcept {
    if (ampL64 == nullptr || ampR64 == nullptr || freqHz64 == nullptr) {
        return;
    }

    const float cutoff    = safeClamp(params.cutoffHz, 20.0f, 20000.0f, 1600.0f);
    const float resonance = safeClamp(params.resonance, 0.0f, 1.0f, 0.30f);
    const float tilt      = safeClamp(params.oddEvenTilt, -1.0f, 1.0f, 0.0f);
    const float blur      = safeClamp(params.spectralBlur, 0.0f, 1.0f, 0.0f);

    std::array<float, 3> formantFreqHz { 730.0f, 1090.0f, 2440.0f };
    std::array<float, 3> formantBwHz   {  85.0f,  115.0f,  175.0f };
    std::array<float, 3> formantGain   {  1.00f,   0.85f,   0.55f };

    if (params.mode == SpectralFilterMode::VowelFormant) {
        computeFormantPeaks(params.formantVowel,
                            params.formantShift,
                            formantFreqHz,
                            formantBwHz,
                            formantGain);
    }

    // Odd/Even harmonic tilt gains:
    //   tilt < 0: favor ODD harmonics (k = 0, 2, 4... -> 1st, 3rd, 5th...)
    //   tilt > 0: favor EVEN harmonics (k = 1, 3, 5... -> 2nd, 4th, 6th...), keeping k = 0 audible
    const float oddUpperGain = (tilt > 0.0f) ? (1.0f - tilt) : (1.0f - 0.30f * tilt);
    const float evenGain     = (tilt < 0.0f) ? (1.0f + tilt) : (1.0f + 0.30f * tilt);
    const float fundTiltGain = (tilt > 0.0f) ? (1.0f - 0.30f * tilt) : 1.0f;

    for (size_t k = 0; k < kNumBassPartials; ++k) {
        const float tiltGain = (k == 0)
            ? fundTiltGain
            : (((k & 1u) == 0u) ? oddUpperGain : evenGain);

        float filterGain = evaluateFilterGain(params.mode,
                                              freqHz64[k],
                                              cutoff,
                                              resonance,
                                              formantFreqHz,
                                              formantBwHz,
                                              formantGain);

        // Preserve warm fundamental body on vocal/formant basslines when sub-lock is active
        if (k == 0 && params.mode == SpectralFilterMode::VowelFormant && params.preserveSub) {
            filterGain = std::max(filterGain, 0.65f);
        }

        const float maskGain = (partialMask64 != nullptr)
            ? safeClamp(partialMask64[k], 0.0f, 2.0f, 1.0f)
            : 1.0f;

        const float totalGain = tiltGain * filterGain * maskGain;

        ampL64[k] = flushDenormal(safeClamp(ampL64[k] * totalGain, 0.0f, 8.0f, 0.0f));
        ampR64[k] = flushDenormal(safeClamp(ampR64[k] * totalGain, 0.0f, 8.0f, 0.0f));
    }

    // 3-tap adjacent partial energy blur (two smooth passes for lush harmonic smearing at high blur)
    if (blur > 1.0e-4f) {
        const float alpha1 = 0.3333f * blur;
        applyBlurPass(ampL64, alpha1, params.preserveSub);
        applyBlurPass(ampR64, alpha1, params.preserveSub);

        if (blur > 0.35f) {
            const float alpha2 = 0.28f * ((blur - 0.35f) / 0.65f);
            applyBlurPass(ampL64, alpha2, params.preserveSub);
            applyBlurPass(ampR64, alpha2, params.preserveSub);
        }
    }
}

} // namespace braun::hx64
