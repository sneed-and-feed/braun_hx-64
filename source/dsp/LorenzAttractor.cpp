#include "LorenzAttractor.h"

#include <algorithm>
#include <cmath>

namespace braun::hx64 {

void LorenzAttractor::prepare(double sampleRate) noexcept {
    mSampleRate = (isFinite(sampleRate) && sampleRate > 100.0) ? sampleRate : 48000.0;
    setChaos(mChaos);
    updateStepSize();
    reset();
}

void LorenzAttractor::reset() noexcept {
    // Canonical strange attractor initial seed off the unstable z-axis manifold
    mX = 0.10;
    mY = 0.0;
    mZ = 0.0;
    updateNormalizedOutputs();
}

void LorenzAttractor::setRateHz(float rateHz) noexcept {
    mRateHz = safeClamp(rateHz, 0.01f, 50.0f, 0.60f);
    updateStepSize();
}

void LorenzAttractor::setChaos(float chaos01) noexcept {
    mChaos = safeClamp(chaos01, 0.0f, 1.0f, 0.50f);
    // Smooth mapping into rho in [16.0, 42.0]:
    // chaos=0.0 -> rho=16.0 (damped spiral), chaos=0.5 -> rho=29.0 (canonical butterfly),
    // chaos=1.0 -> rho=42.0 (hyper-energetic strange attractor)
    mRho = kRhoMin + (kRhoMax - kRhoMin) * static_cast<double>(mChaos);
    updateNormalizedOutputs();
}

void LorenzAttractor::setDepth(float depth01) noexcept {
    mDepth = safeClamp(depth01, 0.0f, 1.0f, 0.20f);
}

void LorenzAttractor::setParams(float rateHz, float chaos01, float depth01) noexcept {
    mRateHz = safeClamp(rateHz, 0.01f, 50.0f, 0.60f);
    mChaos  = safeClamp(chaos01, 0.0f, 1.0f, 0.50f);
    mDepth  = safeClamp(depth01, 0.0f, 1.0f, 0.20f);
    mRho    = kRhoMin + (kRhoMax - kRhoMin) * static_cast<double>(mChaos);
    updateStepSize();
}

void LorenzAttractor::updateStepSize() noexcept {
    // Dimensionless time scaling invariant across 44.1 kHz .. 192 kHz+
    // Upper bound 0.015 ensures unconditional RK4 stability even at rho = 42.0
    const double rawDt = static_cast<double>(mRateHz) * (10.0 / mSampleRate);
    mDt = safeClamp(rawDt, 1.0e-9, 0.015, 0.000125);
}

void LorenzAttractor::step() noexcept {
    const double h = mDt;

    // Classical 4th-Order Runge-Kutta (RK4) in IEEE-754 double precision
    const StateDeriv k1 = evaluateDeriv(mX, mY, mZ);

    const double x2 = mX + 0.5 * h * k1.dx;
    const double y2 = mY + 0.5 * h * k1.dy;
    const double z2 = mZ + 0.5 * h * k1.dz;
    const StateDeriv k2 = evaluateDeriv(x2, y2, z2);

    const double x3 = mX + 0.5 * h * k2.dx;
    const double y3 = mY + 0.5 * h * k2.dy;
    const double z3 = mZ + 0.5 * h * k2.dz;
    const StateDeriv k3 = evaluateDeriv(x3, y3, z3);

    const double x4 = mX + h * k3.dx;
    const double y4 = mY + h * k3.dy;
    const double z4 = mZ + h * k3.dz;
    const StateDeriv k4 = evaluateDeriv(x4, y4, z4);

    mX = flushDenormal(mX + (h / 6.0) * (k1.dx + 2.0 * k2.dx + 2.0 * k3.dx + k4.dx));
    mY = flushDenormal(mY + (h / 6.0) * (k1.dy + 2.0 * k2.dy + 2.0 * k3.dy + k4.dy));
    mZ = flushDenormal(mZ + (h / 6.0) * (k1.dz + 2.0 * k2.dz + 2.0 * k3.dz + k4.dz));

    // Anti-blowup & degenerate origin safety guard: ||u|| > 120.0 (r^2 > 14400)
    const double r2 = mX * mX + mY * mY + mZ * mZ;
    if (!isFinite(r2) || r2 > kMaxRadiusSq || r2 < 1.0e-12) [[unlikely]] {
        mX = 0.10;
        mY = 0.0;
        mZ = 0.0;
    }

    updateNormalizedOutputs();
}

void LorenzAttractor::stepBlock(int numSamples) noexcept {
    if (numSamples <= 0) {
        return;
    }
    for (int i = 0; i < numSamples; ++i) {
        step();
    }
}

void LorenzAttractor::updateNormalizedOutputs() noexcept {
    // Scale attractor envelope gently with rho so [16..42] all map cleanly into [-1..1] & [0..1]
    const double rhoRatio = std::clamp(mRho / 28.0, 0.65, 1.50);
    const double invX = 1.0 / (20.0 * rhoRatio);
    const double invY = 1.0 / (28.0 * rhoRatio);
    const double invZ = 1.0 / (48.0 * rhoRatio);

    mNormX = flushDenormal(safeClamp(static_cast<float>(mX * invX), -1.0f, 1.0f, 0.0f));
    mNormY = flushDenormal(safeClamp(static_cast<float>(mY * invY), -1.0f, 1.0f, 0.0f));
    mNormZ = flushDenormal(safeClamp(static_cast<float>(mZ * invZ),  0.0f, 1.0f, 0.0f));
}

} // namespace braun::hx64
