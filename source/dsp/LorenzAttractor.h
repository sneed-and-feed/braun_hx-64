#pragma once

#include "DspMath.h"

namespace braun::hx64 {

/**
 * LorenzAttractor: 3D Double-Precision RK4 Chaotic Strange Attractor Modulator.
 *
 * Equations:
 *   dx/dt = sigma * (y - x)
 *   dy/dt = x * (rho - z) - y
 *   dz/dt = x * y - beta * z
 *
 * Parameters:
 *   sigma = 10.0
 *   rho   in [16.0, 42.0] mapped smoothly from chaos [0.0, 1.0] (28.0..29.0 at mid chaos)
 *   beta  = 8.0 / 3.0
 *
 * Hardening:
 * - Full IEEE-754 double-precision RK4 prevents float32 ULP stagnation at 192 kHz & slow rates.
 * - Sample-rate invariant integration step size with unconditional RK4 stability cap.
 * - Radius blowup guard (r^2 > 14400.0 or non-finite -> canonical re-seed) + origin escape guard.
 * - Normalized outputs guaranteed finite and bounded: normX [-1..1], normY [-1..1], normZ [0..1].
 */
class LorenzAttractor {
public:
    static constexpr double kSigma    = 10.0;
    static constexpr double kBeta     = 8.0 / 3.0;
    static constexpr double kRhoMin   = 16.0;
    static constexpr double kRhoMax   = 42.0;
    static constexpr double kMaxRadiusSq = 14400.0; // ||u|| > 120.0

    LorenzAttractor() noexcept = default;

    void prepare(double sampleRate) noexcept;
    void reset() noexcept;

    void setRateHz(float rateHz) noexcept;
    void setChaos(float chaos01) noexcept;
    void setDepth(float depth01) noexcept;
    void setParams(float rateHz, float chaos01, float depth01) noexcept;

    // Advances the chaotic attractor state by 1 sample (or N samples)
    void step() noexcept;
    void stepBlock(int numSamples) noexcept;

    // Raw attractor coordinates
    [[nodiscard]] float getX() const noexcept { return static_cast<float>(mX); }
    [[nodiscard]] float getY() const noexcept { return static_cast<float>(mY); }
    [[nodiscard]] float getZ() const noexcept { return static_cast<float>(mZ); }
    [[nodiscard]] double getRho() const noexcept { return mRho; }

    // Bounded normalized outputs: normX [-1..1], normY [-1..1], normZ [0..1]
    [[nodiscard]] float getNormX() const noexcept { return mNormX; }
    [[nodiscard]] float getNormY() const noexcept { return mNormY; }
    [[nodiscard]] float getNormZ() const noexcept { return mNormZ; }

    // Convenience aliases matching telemetry conventions
    [[nodiscard]] float getNormalizedX() const noexcept { return mNormX; }
    [[nodiscard]] float getNormalizedY() const noexcept { return mNormY; }
    [[nodiscard]] float getNormalizedZ() const noexcept { return mNormZ; }

    // Depth-scaled modulation signals
    [[nodiscard]] float getModX() const noexcept { return mNormX * mDepth; }
    [[nodiscard]] float getModY() const noexcept { return mNormY * mDepth; }
    [[nodiscard]] float getModZ() const noexcept { return mNormZ * mDepth; }
    [[nodiscard]] float getDepth() const noexcept { return mDepth; }

private:
    struct StateDeriv {
        double dx { 0.0 };
        double dy { 0.0 };
        double dz { 0.0 };
    };

    [[nodiscard]] inline StateDeriv evaluateDeriv(double x, double y, double z) const noexcept {
        return {
            kSigma * (y - x),
            x * (mRho - z) - y,
            x * y - kBeta * z
        };
    }

    void updateStepSize() noexcept;
    void updateNormalizedOutputs() noexcept;

    double mSampleRate { 48000.0 };
    float  mRateHz     { 0.60f };
    float  mChaos      { 0.50f };
    float  mDepth      { 0.20f };
    double mRho        { 29.0 };
    double mDt         { 0.000125 };

    // Double-precision physical state
    double mX { 0.10 };
    double mY { 0.0 };
    double mZ { 0.0 };

    // Normalized telemetry & modulation outputs
    float mNormX { 0.0f };
    float mNormY { 0.0f };
    float mNormZ { 0.0f };
};

} // namespace braun::hx64
