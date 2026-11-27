#include "ModalManifolds.h"

#include <algorithm>
#include <cmath>

namespace braun::hx64 {

namespace {

// Pitch-coherent physical modal manifolds:
// All 5 manifolds preserve a rock-solid harmonic pitch core on k = 0, 1, 2, 3 (1, 2, 3, 4)
// so raising MODAL WRP stays strictly in-key while unfolding distinct, musical acoustic
// overtone characters across k = 4..63. Strictly monotonic with r[0] == 1.0f.
constexpr std::array<float, 16> kBaseChladni16 = {
    1.0000f,  2.0000f,  3.0000f,  4.0000f,
    5.0600f,  5.9400f,  7.1200f,  8.1500f,
    9.2800f, 10.2200f, 11.4600f, 12.6400f,
    13.8500f, 15.1200f, 16.4500f, 17.8000f
};

constexpr std::array<float, 16> kBaseStiffBeam16 = {
    1.0000f,  2.0000f,  3.0000f,  4.0200f,
    5.1400f,  6.3800f,  7.7800f,  9.3200f,
    11.0200f, 12.8800f, 14.9000f, 17.0800f,
    19.4200f, 21.9200f, 24.5800f, 27.4000f
};

constexpr std::array<float, 16> kBaseVocalFormant16 = {
    1.0000f,  2.0000f,  3.0000f,  4.0000f,
    5.0200f,  6.0500f,  7.1000f,  8.1600f,
    9.2400f, 10.3400f, 11.4600f, 12.6000f,
    13.7600f, 14.9400f, 16.1400f, 17.3600f
};

constexpr std::array<float, 16> kBasePoincareHorn16 = {
    1.0000f,  2.0000f,  3.0000f,  4.0000f,
    4.9200f,  5.8400f,  6.7600f,  7.6800f,
    8.6000f,  9.5200f, 10.4400f, 11.3600f,
    12.2800f, 13.2000f, 14.1200f, 15.0400f
};

constexpr std::array<float, 16> kBaseDiffusePlate16 = {
    1.0000f,  2.0000f,  3.0000f,  4.0000f,
    4.5000f,  5.0000f,  6.0000f,  6.7500f,
    7.5000f,  8.0000f,  9.0000f, 10.1250f,
    11.2500f, 12.0000f, 13.5000f, 15.0000f
};

std::array<float, kNumBassPartials> buildChladni64() noexcept {
    std::array<float, kNumBassPartials> r {};
    for (size_t k = 0; k < 16; ++k) {
        r[k] = kBaseChladni16[k];
    }
    // Tuned steelpan / vibraphone plate Weyl 2D metallic continuation with subtle nodal shimmer.
    // Smoothly continues r[15] = 17.8000 with strictly positive monotonic step.
    for (size_t k = 16; k < kNumBassPartials; ++k) {
        const double d = static_cast<double>(k - 15);
        const double cluster = 0.14 * std::sin(1.61803398875 * static_cast<double>(k))
                             - 0.14 * std::sin(1.61803398875 * 15.0);
        const double val = 17.8000 + 1.38 * d + 0.0065 * d * d + cluster;
        r[k] = static_cast<float>(std::max(val, static_cast<double>(r[k - 1]) + 0.35));
    }
    return r;
}

std::array<float, kNumBassPartials> buildStiffBeam64() noexcept {
    std::array<float, kNumBassPartials> r {};
    for (size_t k = 0; k < 16; ++k) {
        r[k] = kBaseStiffBeam16[k];
    }
    // Undercut marimba / Rhodes tine Euler-Bernoulli stretched bell continuation:
    // matches k=14->15 slope (+2.82) smoothly with gentle dispersion moderation at high modes.
    double prev = static_cast<double>(r[15]);
    double step = 2.82;
    for (size_t k = 16; k < kNumBassPartials; ++k) {
        const double d = static_cast<double>(k - 15);
        const double accel = 0.16 / (1.0 + 0.045 * d);
        step += accel;
        prev += step;
        r[k] = static_cast<float>(prev);
    }
    return r;
}

std::array<float, kNumBassPartials> buildVocalFormant64() noexcept {
    std::array<float, kNumBassPartials> r {};
    for (size_t k = 0; k < 16; ++k) {
        r[k] = kBaseVocalFormant16[k];
    }
    // Warm resonant vocal/acoustic tract gentle dispersion continuation from r[15] = 17.3600
    for (size_t k = 16; k < kNumBassPartials; ++k) {
        const double d = static_cast<double>(k - 15);
        const double ripple = 0.05 * std::sin(0.85 * d);
        const double val = 17.3600 + 1.24 * d + 0.0032 * d * d + ripple;
        r[k] = static_cast<float>(std::max(val, static_cast<double>(r[k - 1]) + 0.35));
    }
    return r;
}

std::array<float, kNumBassPartials> buildPoincareHorn64() noexcept {
    std::array<float, kNumBassPartials> r {};
    for (size_t k = 0; k < 16; ++k) {
        r[k] = kBasePoincareHorn16[k];
    }
    // Flared brass / exponential horn gently compressed upper overtones from r[15] = 15.0400
    double prev = static_cast<double>(r[15]);
    for (size_t k = 16; k < kNumBassPartials; ++k) {
        const double d = static_cast<double>(k - 15);
        const double step = 0.76 + 0.16 / (1.0 + 0.03 * d);
        prev += step;
        r[k] = static_cast<float>(prev);
    }
    return r;
}

std::array<float, kNumBassPartials> buildDiffusePlate64() noexcept {
    std::array<float, kNumBassPartials> r {};
    for (size_t k = 0; k < 16; ++k) {
        r[k] = kBaseDiffusePlate16[k];
    }
    // Lush EMT shimmer plate: Pythagorean / just-intonation octave/fifth/ninth intervals
    // on k=0..15 transitioning with C1 log-slope continuity into dense plate shimmer modes.
    double logRatio = std::log(static_cast<double>(r[15]));
    const double baseLogStep = std::log(15.0 / 13.5);
    for (size_t k = 16; k < kNumBassPartials; ++k) {
        const double d = static_cast<double>(k - 15);
        logRatio += baseLogStep / (1.0 + 0.045 * d);
        r[k] = static_cast<float>(std::exp(logRatio));
    }
    return r;
}

MaterialProfile buildMaterialProfile(MaterialType material) noexcept {
    MaterialProfile p {};
    switch (material) {
        case MaterialType::Wood: {
            p.stiffnessB    = 0.0005f;
            p.clusterDetune = 0.0f;
            p.eta0          = 0.0080f;
            p.eta1          = 0.0350f;
            p.lossExponent  = 1.40f;
            p.glitchAmount  = 0.0f;
            static constexpr std::array<float, 16> w16 = {
                1.50f, 1.50f, 1.50f, 1.50f, 1.00f, 0.75f, 0.55f, 0.40f,
                0.30f, 0.22f, 0.16f, 0.12f, 0.09f, 0.07f, 0.05f, 0.04f
            };
            for (size_t k = 0; k < 16; ++k) {
                p.partialWeights[k] = w16[k];
            }
            for (size_t k = 16; k < kNumBassPartials; ++k) {
                const float d = static_cast<float>(k - 15);
                p.partialWeights[k] = std::max(0.004f, 0.04f * std::exp(-0.14f * d));
            }
            break;
        }
        case MaterialType::Glass: {
            p.stiffnessB    = 0.0002f;
            p.clusterDetune = 0.0f;
            p.eta0          = 0.0012f;
            p.eta1          = 0.0030f;
            p.lossExponent  = 0.80f;
            p.glitchAmount  = 0.0f;
            static constexpr std::array<float, 16> w16 = {
                0.85f, 0.90f, 0.95f, 1.00f, 1.00f, 1.35f, 1.38f, 1.41f,
                1.44f, 1.47f, 1.50f, 1.53f, 1.56f, 1.59f, 1.62f, 1.65f
            };
            for (size_t k = 0; k < 16; ++k) {
                p.partialWeights[k] = w16[k];
            }
            // Crystalline shimmer stays bright in upper mid partials, gently tapering toward 63
            for (size_t k = 16; k < kNumBassPartials; ++k) {
                const float d = static_cast<float>(k - 15);
                p.partialWeights[k] = 0.65f + 1.00f * std::exp(-0.025f * d);
            }
            break;
        }
        case MaterialType::Steel: {
            p.stiffnessB    = 0.0180f;
            p.clusterDetune = 0.0f;
            p.eta0          = 0.0004f;
            p.eta1          = 0.0010f;
            p.lossExponent  = 0.60f;
            p.glitchAmount  = 0.0f;
            static constexpr std::array<float, 16> w16 = {
                1.00f, 1.35f, 1.35f, 1.35f, 1.35f, 1.35f, 1.35f, 1.15f,
                1.00f, 0.90f, 0.85f, 0.80f, 0.80f, 0.80f, 0.80f, 0.80f
            };
            for (size_t k = 0; k < 16; ++k) {
                p.partialWeights[k] = w16[k];
            }
            for (size_t k = 16; k < kNumBassPartials; ++k) {
                const float d = static_cast<float>(k - 15);
                p.partialWeights[k] = 0.45f + 0.35f * std::exp(-0.020f * d);
            }
            break;
        }
        case MaterialType::Brass: {
            p.stiffnessB    = 0.0080f;
            p.clusterDetune = 0.0180f;
            p.eta0          = 0.0018f;
            p.eta1          = 0.0080f;
            p.lossExponent  = 1.00f;
            p.glitchAmount  = 0.0f;
            static constexpr std::array<float, 16> w16 = {
                1.35f, 1.35f, 1.35f, 1.35f, 1.35f, 1.20f, 1.20f, 1.20f,
                1.20f, 1.20f, 1.20f, 1.05f, 0.95f, 0.85f, 0.75f, 0.70f
            };
            for (size_t k = 0; k < 16; ++k) {
                p.partialWeights[k] = w16[k];
            }
            for (size_t k = 16; k < kNumBassPartials; ++k) {
                const float d = static_cast<float>(k - 15);
                p.partialWeights[k] = 0.18f + 0.52f * std::exp(-0.055f * d);
            }
            break;
        }
        case MaterialType::Nylon: {
            p.stiffnessB    = 0.0010f;
            p.clusterDetune = 0.0f;
            p.eta0          = 0.0350f;
            p.eta1          = 0.0900f;
            p.lossExponent  = 1.80f;
            p.glitchAmount  = 0.0f;
            static constexpr std::array<float, 16> w16 = {
                1.40f, 1.00f, 0.70f, 0.45f, 0.30f, 0.20f, 0.14f, 0.10f,
                0.07f, 0.05f, 0.04f, 0.03f, 0.02f, 0.02f, 0.01f, 0.01f
            };
            for (size_t k = 0; k < 16; ++k) {
                p.partialWeights[k] = w16[k];
            }
            for (size_t k = 16; k < kNumBassPartials; ++k) {
                const float d = static_cast<float>(k - 15);
                p.partialWeights[k] = std::max(0.001f, 0.01f * std::exp(-0.22f * d));
            }
            break;
        }
        case MaterialType::MicroGlitch: {
            p.stiffnessB    = 0.0045f;
            p.clusterDetune = 0.0340f;
            p.eta0          = 0.0022f;
            p.eta1          = 0.0045f;
            p.lossExponent  = 0.55f;
            p.glitchAmount  = 1.0f;
            // Deterministic golden-ratio / sparse metallic micro-click profile:
            // rock-solid fundamental at k=0 with razor-sharp notched harmonic bursts above.
            p.partialWeights[0] = 1.15f;
            for (size_t k = 1; k < kNumBassPartials; ++k) {
                const float kf = static_cast<float>(k);
                const float combA = 0.5f + 0.5f * std::cos(kf * kGoldenAngleRad);
                const float combB = 0.5f + 0.5f * std::sin(kf * 2.13f + 0.7f);
                const float spike = (combA > 0.62f) ? (1.15f + 0.45f * combB) : (0.12f + 0.20f * combA);
                const float tilt  = 0.55f + 0.45f * std::exp(-0.018f * kf);
                p.partialWeights[k] = spike * tilt;
            }
            break;
        }
        default: {
            p.partialWeights.fill(1.0f);
            break;
        }
    }
    return p;
}

const std::array<float, kNumBassPartials>& getLogHarmonicTable() noexcept {
    static const std::array<float, kNumBassPartials> kLogHarmonic = []() {
        std::array<float, kNumBassPartials> t {};
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            t[k] = std::log(static_cast<float>(k + 1));
        }
        return t;
    }();
    return kLogHarmonic;
}

} // namespace

const std::array<float, kNumBassPartials>&
ModalManifolds::getManifoldRatios(ManifoldType type) noexcept {
    static const std::array<float, kNumBassPartials> kChladni64      = buildChladni64();
    static const std::array<float, kNumBassPartials> kStiffBeam64    = buildStiffBeam64();
    static const std::array<float, kNumBassPartials> kVocalFormant64 = buildVocalFormant64();
    static const std::array<float, kNumBassPartials> kPoincareHorn64 = buildPoincareHorn64();
    static const std::array<float, kNumBassPartials> kDiffusePlate64 = buildDiffusePlate64();

    switch (type) {
        case ManifoldType::ChladniPlate: return kChladni64;
        case ManifoldType::StiffBeam:    return kStiffBeam64;
        case ManifoldType::VocalFormant: return kVocalFormant64;
        case ManifoldType::PoincareHorn: return kPoincareHorn64;
        case ManifoldType::DiffusePlate: return kDiffusePlate64;
        case ManifoldType::SampleModal:
        default:                         return kChladni64;
    }
}

const MaterialProfile&
ModalManifolds::getMaterialProfile(MaterialType material) noexcept {
    static const MaterialProfile kWood        = buildMaterialProfile(MaterialType::Wood);
    static const MaterialProfile kGlass       = buildMaterialProfile(MaterialType::Glass);
    static const MaterialProfile kSteel       = buildMaterialProfile(MaterialType::Steel);
    static const MaterialProfile kBrass       = buildMaterialProfile(MaterialType::Brass);
    static const MaterialProfile kNylon       = buildMaterialProfile(MaterialType::Nylon);
    static const MaterialProfile kMicroGlitch = buildMaterialProfile(MaterialType::MicroGlitch);

    switch (material) {
        case MaterialType::Wood:        return kWood;
        case MaterialType::Glass:       return kGlass;
        case MaterialType::Steel:       return kSteel;
        case MaterialType::Brass:       return kBrass;
        case MaterialType::Nylon:       return kNylon;
        case MaterialType::MicroGlitch: return kMicroGlitch;
        default:                        return kSteel;
    }
}

void ModalManifolds::computeWarpedRatios(ManifoldType type,
                                         MaterialType material,
                                         float modalWarp,
                                         float harmonicStretch,
                                         bool lockFundamental,
                                         const SpectralSampleData* sampleData,
                                         float normalizedFramePos,
                                         float* outRatios64) noexcept {
    if (outRatios64 == nullptr) {
        return;
    }

    const float w       = safeClamp(modalWarp, 0.0f, 1.0f, 0.0f);
    const float stretch = safeClamp(harmonicStretch, 0.25f, 4.0f, 1.0f);
    const float fPos    = safeClamp(normalizedFramePos, 0.0f, 1.0f, 0.0f);

    const bool useSampleModal = (type == ManifoldType::SampleModal
                                 && sampleData != nullptr
                                 && sampleData->valid);

    // Fast path: pure harmonic series with zero modal warp
    if (w <= 1.0e-6f) {
        outRatios64[0] = 1.0f;
        if (std::abs(stretch - 1.0f) <= 1.0e-6f) {
            for (size_t k = 1; k < kNumBassPartials; ++k) {
                outRatios64[k] = static_cast<float>(k + 1);
            }
        } else {
            for (size_t k = 1; k < kNumBassPartials; ++k) {
                const float h = static_cast<float>(k + 1);
                outRatios64[k] = std::max(0.25f, 1.0f + (h - 1.0f) * stretch);
            }
        }
        return;
    }

    const auto& logHarmonic = getLogHarmonicTable();
    const auto& baseRatios  = getManifoldRatios(type);
    const auto& mat         = getMaterialProfile(material);

    // Frame indices for SampleModal ratio lookup
    const float scaledFrame = fPos * static_cast<float>(kNumSpectralFrames - 1);
    const size_t frame0 = static_cast<size_t>(scaledFrame);
    const size_t frame1 = std::min(frame0 + 1, kNumSpectralFrames - 1);
    const float frameFrac = scaledFrame - static_cast<float>(frame0);

    const float oneMinusW = 1.0f - w;
    float prevModalRatio = 0.0f;

    for (size_t k = 0; k < kNumBassPartials; ++k) {
        if (k == 0 && lockFundamental) {
            outRatios64[0] = 1.0f;
            prevModalRatio = 1.0f;
            continue;
        }

        float modalRatio = baseRatios[k];
        if (useSampleModal) {
            const float r0 = safeClamp(sampleData->freqRatio[frame0][k], 0.125f, 512.0f, static_cast<float>(k + 1));
            const float r1 = safeClamp(sampleData->freqRatio[frame1][k], 0.125f, 512.0f, static_cast<float>(k + 1));
            // Geodesic log interpolation between adjacent spectral frames
            modalRatio = std::exp(linearInterpolate(std::log(r0), std::log(r1), frameFrac));
        } else {
            // Apply physical material stiffness dispersion & cluster beating smoothly gated above the
            // 4-partial harmonic pitch core (k=0..3) so fundamental/octave/twelfth/double-octave stay
            // strictly in-tune even on Steel/Brass/MicroGlitch at modalWarp = 1.0.
            const float matCoreRamp = (k <= 3u) ? 0.0f : std::min(1.0f, static_cast<float>(k - 3u) / 3.0f);
            const float kf = static_cast<float>(k);
            const float kEffSq = (kf * kf) / (1.0f + 0.0025f * kf * kf);
            const float dispersion = std::sqrt(1.0f + (mat.stiffnessB * matCoreRamp) * kEffSq);
            const float beating = 1.0f + (mat.clusterDetune * matCoreRamp) * std::sin(kf * (kPi / 2.5f));
            modalRatio = std::max(0.125f, modalRatio * dispersion * beating);
            if (k > 0u && prevModalRatio > 0.0f) {
                modalRatio = std::max(modalRatio, prevModalRatio * 1.001f);
            }
            prevModalRatio = modalRatio;
        }

        // Geodesic log-ratio interpolation: r_k(w) = exp((1 - w) * ln(k + 1) + w * ln(r_modal_k))
        const float safeModal = safeClamp(modalRatio, 0.125f, 1024.0f, static_cast<float>(k + 1));
        const float warped = std::exp(oneMinusW * logHarmonic[k] + w * std::log(safeModal));

        // Harmonic stretch anchored around partial 0 (ratio 1.0)
        const float stretched = (k == 0)
            ? warped
            : std::max(0.25f, 1.0f + (warped - 1.0f) * stretch);

        outRatios64[k] = safeClamp(stretched, 0.125f, 1024.0f, static_cast<float>(k + 1));
    }
}

void ModalManifolds::computeMaterialWeights(MaterialType material,
                                            float modalWarp,
                                            float* outWeights64) noexcept {
    if (outWeights64 == nullptr) {
        return;
    }

    const float w = safeClamp(modalWarp, 0.0f, 1.0f, 0.0f);
    if (w <= 1.0e-6f) {
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            outWeights64[k] = 1.0f;
        }
        return;
    }

    const auto& mat = getMaterialProfile(material);
    const float oneMinusW = 1.0f - w;
    for (size_t k = 0; k < kNumBassPartials; ++k) {
        outWeights64[k] = safeClamp(oneMinusW + w * mat.partialWeights[k], 0.001f, 2.0f, 1.0f);
    }
}

float ModalManifolds::computeModalDecayRate(MaterialType material,
                                            float freqHz) noexcept {
    const auto& mat = getMaterialProfile(material);
    const float f = safeClamp(freqHz, 20.0f, 24000.0f, 220.0f);
    const float fKhz = f * 0.001f;
    const float eta = mat.eta0 + mat.eta1 * std::pow(fKhz, mat.lossExponent);
    // Physical exponential decay rate alpha = pi * f * eta (1/s), bounded for real-time stability
    const float alpha = kPi * f * eta;
    return safeClamp(alpha, 0.05f, 200.0f, 2.0f);
}

} // namespace braun::hx64
