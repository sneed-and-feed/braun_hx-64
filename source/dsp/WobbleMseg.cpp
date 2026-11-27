#include "WobbleMseg.h"

#include <algorithm>
#include <cmath>

namespace braun::hx64 {

namespace {

[[nodiscard]] inline float applyTension(float u, float tension) noexcept {
    const float t = safeClamp(u, 0.0f, 1.0f, 0.0f);
    const float c = safeClamp(tension, -1.0f, 1.0f, 0.0f);
    if (std::abs(c) < 1.0e-4f) {
        return t;
    }
    // Smooth, C-infinity antisymmetric exponential shaping:
    // c > 0 -> convex (fast initial transition easing into target)
    // c < 0 -> concave (slow start accelerating into target)
    const float k = c * 5.0f;
    const float denom = 1.0f - std::exp(-k);
    if (std::abs(denom) < 1.0e-7f) {
        return t;
    }
    const float shaped = (1.0f - std::exp(-k * t)) / denom;
    return safeClamp(shaped, 0.0f, 1.0f, t);
}

} // namespace

WobbleMseg::WobbleMseg() noexcept {
    mCurve = makePresetCurve(WobbleShapePreset::SineWub);
    updatePhaseIncrement();
    mCurrentValue = evaluateCurve(mCurve, 0.0f);
}

void WobbleMseg::prepare(double sampleRate) noexcept {
    mSampleRate = (isFinite(sampleRate) && sampleRate > 100.0) ? sampleRate : 48000.0;
    updatePhaseIncrement();
    reset();
}

void WobbleMseg::reset() noexcept {
    mPhase = 0.0;
    mFinished = false;
    mHostSynced = false;
    mWasHostPlaying = false;
    mCurrentHostPpq = 0.0;
    mHostPhaseOffset = 0.0;
    const double evalPhase = mCurve.oneShot ? mPhase : wrap01(mPhase + mPhaseOffset);
    mCurrentValue = flushDenormal(evaluateCurve(mCurve, static_cast<float>(applySwingPhase(evalPhase))));
}

void WobbleMseg::setPreset(WobbleShapePreset preset, bool preserveOneShot) noexcept {
    const bool prevOneShot = mCurve.oneShot;
    mActivePreset = preset;
    mCurve = makePresetCurve(preset);
    mCurve.isCustom = false;
    if (preserveOneShot) {
        mCurve.oneShot = prevOneShot;
    }
    const double evalPhase = mCurve.oneShot ? std::clamp(mPhase, 0.0, 1.0) : wrap01(mPhase + mPhaseOffset);
    mCurrentValue = flushDenormal(evaluateCurve(mCurve, static_cast<float>(applySwingPhase(evalPhase))));
}

void WobbleMseg::setCustomCurve(const MsegCurveData& curve) noexcept {
    mCurve = sanitizeCurve(curve);
    mCurve.isCustom = true;
    const double evalPhase = mCurve.oneShot ? std::clamp(mPhase, 0.0, 1.0) : wrap01(mPhase + mPhaseOffset);
    mCurrentValue = flushDenormal(evaluateCurve(mCurve, static_cast<float>(applySwingPhase(evalPhase))));
}

void WobbleMseg::setCurve(const MsegCurveData& curve) noexcept {
    mCurve = sanitizeCurve(curve);
    const double evalPhase = mCurve.oneShot ? std::clamp(mPhase, 0.0, 1.0) : wrap01(mPhase + mPhaseOffset);
    mCurrentValue = flushDenormal(evaluateCurve(mCurve, static_cast<float>(applySwingPhase(evalPhase))));
}

void WobbleMseg::setOneShot(bool oneShot) noexcept {
    if (mCurve.oneShot == oneShot) {
        return;
    }
    mCurve.oneShot = oneShot;
    if (!oneShot) {
        mFinished = false;
        mPhase = wrap01(mPhase);
    } else if (mPhase >= 1.0) {
        mPhase = 1.0;
        mFinished = true;
    }
}

void WobbleMseg::setRate(RateDivision division, float bpm, float freeHz) noexcept {
    const float cleanBpm = safeClamp(bpm, 20.0f, 400.0f, 140.0f);
    const float cleanFreeHz = safeClamp(freeHz, 0.01f, 60.0f, 2.0f);
    const bool divisionChanged = (division != mRateDiv);

    if (divisionChanged && mHostSynced && !mCurve.oneShot && division != RateDivision::FreeHz) {
        // Phase-continuous live rate switching under DAW host sync:
        // preserve instantaneous phase exactly while changing cycle slope.
        const double newCpb = rateDivisionCyclesPerBeat(division);
        mHostPhaseOffset = wrap01(mPhase - mCurrentHostPpq * newCpb);
    }

    mRateDiv = division;
    mBpm = cleanBpm;
    mFreeHz = cleanFreeHz;
    updatePhaseIncrement();
}

void WobbleMseg::setSwing(float swing01) noexcept {
    mSwing = safeClamp(swing01, 0.0f, 0.75f, 0.0f);
    const double evalPhase = mCurve.oneShot ? std::clamp(mPhase, 0.0, 1.0) : wrap01(mPhase + mPhaseOffset);
    mCurrentValue = flushDenormal(evaluateCurve(mCurve, static_cast<float>(applySwingPhase(evalPhase))));
}

void WobbleMseg::setPhaseOffset(double offset01) noexcept {
    mPhaseOffset = isFinite(offset01) ? wrap01(offset01) : 0.0;
}

void WobbleMseg::trigger() noexcept {
    mPhase = 0.0;
    mFinished = false;
    mHostPhaseOffset = 0.0;
    const double evalPhase = mCurve.oneShot ? 0.0 : wrap01(mPhaseOffset);
    mCurrentValue = flushDenormal(evaluateCurve(mCurve, static_cast<float>(applySwingPhase(evalPhase))));
}

void WobbleMseg::syncToHostPpq(double hostPpq, bool hostPlaying, bool forceSnap) noexcept {
    if (!hostPlaying || !isFinite(hostPpq) || mRateDiv == RateDivision::FreeHz || mCurve.oneShot) {
        mHostSynced = false;
        mWasHostPlaying = hostPlaying;
        return;
    }

    const double cpb = rateDivisionCyclesPerBeat(mRateDiv);
    if (cpb <= 0.0) {
        mHostSynced = false;
        mWasHostPlaying = hostPlaying;
        return;
    }

    if (forceSnap || !mWasHostPlaying || !mHostSynced) {
        mHostPhaseOffset = 0.0;
        mPhase = wrap01(hostPpq * cpb);
    } else {
        const double deltaBeats = hostPpq - mCurrentHostPpq;
        // Detect DAW loop wrap or timeline jump -> snap cleanly back to beat grid
        if (deltaBeats < -1.0e-4 || deltaBeats > 0.5) {
            mHostPhaseOffset = 0.0;
        }
        mPhase = wrap01(hostPpq * cpb + mHostPhaseOffset);
    }

    mCurrentHostPpq = hostPpq;
    mHostSynced = true;
    mWasHostPlaying = true;
    mFinished = false;
    mCurrentValue = flushDenormal(evaluateCurve(
        mCurve, static_cast<float>(applySwingPhase(wrap01(mPhase + mPhaseOffset)))));
}

float WobbleMseg::processSample() noexcept {
    const double evalPhase = mCurve.oneShot
        ? std::clamp(mPhase, 0.0, 1.0)
        : wrap01(mPhase + mPhaseOffset);

    mCurrentValue = flushDenormal(evaluateCurve(mCurve, static_cast<float>(applySwingPhase(evalPhase))));

    if (mCurve.oneShot) {
        if (!mFinished) {
            mPhase += mPhaseInc;
            if (mPhase >= 1.0) {
                mPhase = 1.0;
                mFinished = true;
            }
        }
    } else {
        mPhase += mPhaseInc;
        if (mPhase >= 1.0 || mPhase < 0.0) {
            mPhase -= std::floor(mPhase);
        }
        if (mHostSynced) {
            mCurrentHostPpq += (static_cast<double>(mBpm) / 60.0) / mSampleRate;
        }
    }

    return mCurrentValue;
}

void WobbleMseg::processBlock(float* outValues, int numSamples) noexcept {
    if (outValues == nullptr || numSamples <= 0) {
        return;
    }
    for (int i = 0; i < numSamples; ++i) {
        outValues[i] = processSample();
    }
}

void WobbleMseg::advanceSamples(int numSamples) noexcept {
    if (numSamples <= 0) {
        return;
    }
    const double delta = mPhaseInc * static_cast<double>(numSamples);
    if (mCurve.oneShot) {
        if (!mFinished) {
            mPhase += delta;
            if (mPhase >= 1.0) {
                mPhase = 1.0;
                mFinished = true;
            }
        }
        mCurrentValue = flushDenormal(evaluateCurve(mCurve, static_cast<float>(applySwingPhase(mPhase))));
    } else {
        mPhase = wrap01(mPhase + delta);
        if (mHostSynced) {
            mCurrentHostPpq += (static_cast<double>(mBpm) / 60.0) * (static_cast<double>(numSamples) / mSampleRate);
        }
        mCurrentValue = flushDenormal(evaluateCurve(
            mCurve, static_cast<float>(applySwingPhase(wrap01(mPhase + mPhaseOffset)))));
    }
}

double WobbleMseg::applySwingPhase(double u) const noexcept {
    const double cleanU = isFinite(u) ? std::clamp(u, 0.0, 1.0) : 0.0;
    if (mSwing <= 1.0e-4f || mCurve.oneShot || mRateDiv == RateDivision::FreeHz) {
        return cleanU;
    }
    // Piecewise-linear swing warp: 0.50 at 0%, 0.667 triplet at 50%, 0.75 dotted 3:1 at 75%
    const double mid = 0.5 + static_cast<double>(mSwing) * (1.0 / 3.0);
    if (cleanU < mid) {
        return 0.5 * (cleanU / mid);
    }
    return 0.5 + 0.5 * ((cleanU - mid) / (1.0 - mid));
}

void WobbleMseg::updatePhaseIncrement() noexcept {
    double cyclesPerSec = 0.0;
    if (mRateDiv == RateDivision::FreeHz) {
        cyclesPerSec = static_cast<double>(mFreeHz);
    } else {
        const double beatsPerSec = static_cast<double>(mBpm) / 60.0;
        cyclesPerSec = beatsPerSec * rateDivisionCyclesPerBeat(mRateDiv);
    }
    const double inc = cyclesPerSec / mSampleRate;
    mPhaseInc = (isFinite(inc) && inc >= 0.0) ? std::clamp(inc, 0.0, 0.45) : 0.0;
}

double WobbleMseg::wrap01(double value) noexcept {
    if (!isFinite(value)) [[unlikely]] {
        return 0.0;
    }
    double w = value - std::floor(value);
    if (w >= 1.0 || w < 0.0) {
        w = 0.0;
    }
    return w;
}

MsegCurveData WobbleMseg::sanitizeCurve(const MsegCurveData& curve) noexcept {
    MsegCurveData clean = curve;
    clean.numNodes = std::clamp(clean.numNodes, 2, static_cast<int>(kMaxMsegNodes));

    for (int i = 0; i < clean.numNodes; ++i) {
        auto& n = clean.nodes[static_cast<size_t>(i)];
        n.time         = safeClamp(n.time, 0.0f, 1.0f, 0.0f);
        n.value        = safeClamp(n.value, 0.0f, 1.0f, 0.0f);
        n.curveTension = safeClamp(n.curveTension, -1.0f, 1.0f, 0.0f);
    }

    // Stable insertion sort by node time (zero heap allocations, <= 16 elements)
    for (int i = 1; i < clean.numNodes; ++i) {
        const MsegNode key = clean.nodes[static_cast<size_t>(i)];
        int j = i - 1;
        while (j >= 0 && clean.nodes[static_cast<size_t>(j)].time > key.time) {
            clean.nodes[static_cast<size_t>(j + 1)] = clean.nodes[static_cast<size_t>(j)];
            --j;
        }
        clean.nodes[static_cast<size_t>(j + 1)] = key;
    }

    return clean;
}

float WobbleMseg::evaluateCurve(const MsegCurveData& curve, float phase01) noexcept {
    const int n = std::clamp(curve.numNodes, 0, static_cast<int>(kMaxMsegNodes));
    if (n <= 0) {
        return 0.0f;
    }
    if (n == 1) {
        return safeClamp(curve.nodes[0].value, 0.0f, 1.0f, 0.0f);
    }

    const float t = safeClamp(phase01, 0.0f, 1.0f, 0.0f);

    if (t <= curve.nodes[0].time) {
        return safeClamp(curve.nodes[0].value, 0.0f, 1.0f, 0.0f);
    }
    if (t >= curve.nodes[static_cast<size_t>(n - 1)].time) {
        return safeClamp(curve.nodes[static_cast<size_t>(n - 1)].value, 0.0f, 1.0f, 0.0f);
    }

    // Find active segment [seg, seg + 1] where nodes[seg].time <= t < nodes[seg + 1].time
    int seg = 0;
    for (int i = 0; i < n - 1; ++i) {
        if (curve.nodes[static_cast<size_t>(i)].time <= t) {
            seg = i;
        } else {
            break;
        }
    }

    const MsegNode& a = curve.nodes[static_cast<size_t>(seg)];
    const MsegNode& b = curve.nodes[static_cast<size_t>(seg + 1)];
    const float dt = b.time - a.time;
    if (dt < 1.0e-6f) {
        return safeClamp(b.value, 0.0f, 1.0f, 0.0f);
    }

    const float u = (t - a.time) / dt;
    const float shaped = applyTension(u, a.curveTension);
    const float val = a.value + (b.value - a.value) * shaped;
    return safeClamp(val, 0.0f, 1.0f, 0.0f);
}

MsegCurveData WobbleMseg::makePresetCurve(WobbleShapePreset preset) noexcept {
    MsegCurveData c {};
    c.isCustom = false;
    c.oneShot = false;

    auto setNodes = [&](std::initializer_list<MsegNode> list) {
        int idx = 0;
        for (const auto& node : list) {
            if (idx >= static_cast<int>(kMaxMsegNodes)) {
                break;
            }
            c.nodes[static_cast<size_t>(idx++)] = node;
        }
        c.numNodes = idx;
    };

    switch (preset) {
        case WobbleShapePreset::SineWub:
            // Smooth rounded dubstep cosine/sine bell wobble
            setNodes({
                { 0.00f, 0.00f, -0.42f },
                { 0.25f, 0.50f,  0.42f },
                { 0.50f, 1.00f, -0.42f },
                { 0.75f, 0.50f,  0.42f },
                { 1.00f, 0.00f,  0.00f }
            });
            break;

        case WobbleShapePreset::Sharkfin:
            // Fast snarling attack followed by scooped exponential tail
            setNodes({
                { 0.00f, 0.00f,  0.35f },
                { 0.14f, 1.00f,  0.52f },
                { 0.55f, 0.22f,  0.35f },
                { 1.00f, 0.00f,  0.00f }
            });
            break;

        case WobbleShapePreset::SawDrop:
            // Classic punchy anti-click downward saw wobble
            setNodes({
                { 0.00f, 0.00f,  0.20f },
                { 0.02f, 1.00f,  0.22f },
                { 0.96f, 0.02f,  0.10f },
                { 1.00f, 0.00f,  0.00f }
            });
            break;

        case WobbleShapePreset::TripletWob:
            // 3-pulse undulating triplet wobble inside a single cycle
            setNodes({
                { 0.000f, 0.00f,  0.15f },
                { 0.167f, 0.94f,  0.25f },
                { 0.333f, 0.08f,  0.15f },
                { 0.500f, 1.00f,  0.25f },
                { 0.667f, 0.06f,  0.15f },
                { 0.833f, 0.86f,  0.30f },
                { 1.000f, 0.00f,  0.00f }
            });
            break;

        case WobbleShapePreset::RiddimChop:
            // Aggressive high-plateaud quarter chop with rhythmic ghost bounce
            setNodes({
                { 0.00f, 0.00f,  0.50f },
                { 0.04f, 1.00f, -0.25f },
                { 0.42f, 0.88f,  0.40f },
                { 0.52f, 0.04f,  0.00f },
                { 0.58f, 0.04f,  0.35f },
                { 0.68f, 0.42f,  0.45f },
                { 0.82f, 0.00f,  0.00f },
                { 1.00f, 0.00f,  0.00f }
            });
            break;

        case WobbleShapePreset::NeuroSwell:
            // Reverse-suction neurofunk exponential swell into sharp cutoff snap
            setNodes({
                { 0.00f, 0.02f, -0.62f },
                { 0.68f, 0.78f, -0.30f },
                { 0.86f, 1.00f,  0.45f },
                { 0.98f, 0.04f,  0.00f },
                { 1.00f, 0.00f,  0.00f }
            });
            break;

        case WobbleShapePreset::Stutter:
            // Escalating 4-pulse rhythmic stutter gate (13 nodes)
            setNodes({
                { 0.00f, 0.00f,  0.40f },
                { 0.03f, 0.64f,  0.30f },
                { 0.21f, 0.02f,  0.00f },
                { 0.25f, 0.02f,  0.40f },
                { 0.28f, 0.78f,  0.30f },
                { 0.46f, 0.02f,  0.00f },
                { 0.50f, 0.02f,  0.40f },
                { 0.53f, 0.90f,  0.30f },
                { 0.71f, 0.02f,  0.00f },
                { 0.75f, 0.02f,  0.40f },
                { 0.78f, 1.00f,  0.35f },
                { 0.96f, 0.00f,  0.00f },
                { 1.00f, 0.00f,  0.00f }
            });
            break;

        case WobbleShapePreset::Pluck:
            // Surgical transient pluck (ideal for 1/16 tech-house & 1-shot envelopes)
            setNodes({
                { 0.000f, 0.00f,  0.40f },
                { 0.010f, 1.00f,  0.68f },
                { 0.180f, 0.26f,  0.55f },
                { 0.550f, 0.04f,  0.30f },
                { 1.000f, 0.00f,  0.00f }
            });
            break;

        default:
            return makePresetCurve(WobbleShapePreset::SineWub);
    }

    return sanitizeCurve(c);
}

} // namespace braun::hx64
