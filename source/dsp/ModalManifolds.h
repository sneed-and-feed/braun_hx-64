#pragma once

#include "DspMath.h"
#include "Hx64Types.h"

#include <array>

namespace braun::hx64 {

// ============================================================================
// Physical Acoustic Material Profile for 64-Partial Modal Synthesis
// ============================================================================
struct MaterialProfile {
    float stiffnessB    { 0.0005f }; // Dispersion stiffness B in sqrt(1 + B * k_eff^2)
    float clusterDetune { 0.0f };    // Quasi-periodic beating detune amplitude
    float eta0          { 0.0040f }; // Baseline internal material loss factor
    float eta1          { 0.0150f }; // Frequency-dependent loss scaling
    float lossExponent  { 1.00f };   // Frequency loss power-law exponent mu
    float glitchAmount  { 0.0f };    // MicroGlitch rhythmic harmonic comb intensity
    std::array<float, kNumBassPartials> partialWeights {};
};

// ============================================================================
// ModalManifolds
// Analytically extends all 5 physical acoustic manifolds (Chladni Plate,
// Stiff Euler-Bernoulli Beam, Vocal Tract Formants, Poincare Hyperbolic Horn,
// Diffuse EMT Plate) across all 64 partials, plus 6 material damping profiles
// (Wood, Glass, Steel, Brass, Nylon, MicroGlitch) and geodesic log-ratio
// warping from harmonic integers (k + 1) to physical or extracted sample modes.
// ============================================================================
class ModalManifolds {
public:
    // Returns precomputed, strictly monotonic 64-partial ratios for a built-in manifold.
    // For ManifoldType::SampleModal, returns ChladniPlate as a safe fallback table.
    [[nodiscard]] static const std::array<float, kNumBassPartials>&
    getManifoldRatios(ManifoldType type) noexcept;

    // Returns precomputed physical damping, stiffness, and 64-partial weight profile.
    [[nodiscard]] static const MaterialProfile&
    getMaterialProfile(MaterialType material) noexcept;

    // Computes geodesic log-ratio warped ratios for all 64 partials:
    //   r_k(w) = exp((1 - w) * ln(k + 1) + w * ln(r_modal_k))
    // followed by harmonicStretch scaling anchored around partial 0:
    //   r_stretched_k = max(0.25, 1.0 + (r_k(w) - 1.0) * harmonicStretch)
    //
    // When lockFundamental is true, outRatios64[0] is guaranteed to be 1.0f.
    // When type == ManifoldType::SampleModal and sampleData != nullptr && sampleData->valid,
    // modal target ratios are read with frame interpolation from sampleData->freqRatio.
    static void computeWarpedRatios(ManifoldType type,
                                    MaterialType material,
                                    float modalWarp,
                                    float harmonicStretch,
                                    bool lockFundamental,
                                    const SpectralSampleData* sampleData,
                                    float normalizedFramePos,
                                    float* outRatios64) noexcept;

    // Computes per-partial amplitude weights blending unity (modalWarp == 0)
    // smoothly into the selected material's acoustic overtone weighting (modalWarp == 1).
    static void computeMaterialWeights(MaterialType material,
                                       float modalWarp,
                                       float* outWeights64) noexcept;

    // Computes physical per-partial exponential decay rate alpha_k (1/s) at freqHz.
    [[nodiscard]] static float computeModalDecayRate(MaterialType material,
                                                     float freqHz) noexcept;
};

} // namespace braun::hx64
