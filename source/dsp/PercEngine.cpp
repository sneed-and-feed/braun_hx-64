#include "PercEngine.h"

#include <algorithm>
#include <cmath>

namespace braun::hx64 {

namespace {

// Self-contained 16-mode acoustic ratio tables (keeps PercEngine 100% independent of ModalManifolds.h)
constexpr std::array<float, kNumPercPartials> kMembraneRatios {{
    1.000f, 1.593f, 2.136f, 2.295f, 2.653f, 2.917f, 3.155f, 3.500f,
    3.600f, 3.652f, 4.059f, 4.154f, 4.479f, 4.601f, 4.903f, 5.131f
}};

constexpr std::array<float, kNumPercPartials> kChladniRatios {{
    1.000f, 1.414f, 1.732f, 2.000f, 2.236f, 2.582f, 2.828f, 3.000f,
    3.162f, 3.464f, 3.606f, 3.873f, 4.123f, 4.359f, 4.583f, 4.899f
}};

constexpr std::array<float, kNumPercPartials> kStiffBeamRatios {{
    1.000f, 2.756f, 4.380f, 5.404f, 6.820f, 8.150f, 9.540f, 10.920f,
    12.280f, 13.710f, 15.100f, 16.520f, 17.950f, 19.380f, 20.850f, 22.300f
}};

constexpr std::array<float, kNumPercPartials> kMetalHatRatios {{
    1.000f, 1.342f, 1.618f, 1.924f, 2.187f, 2.493f, 2.811f, 3.147f,
    3.532f, 3.889f, 4.276f, 4.719f, 5.183f, 5.691f, 6.238f, 6.847f
}};

// Physical Foley Archetype Modal Tables (Lane 3)
constexpr std::array<float, kNumPercPartials> kWoodClaveRatios {{
    1.000f, 2.756f, 5.404f, 8.933f, 11.420f, 13.344f, 15.860f, 18.638f,
    21.100f, 23.850f, 26.200f, 28.400f, 29.750f, 30.800f, 31.400f, 31.900f
}};

constexpr std::array<float, kNumPercPartials> kGlassClinkRatios {{
    1.0000f, 1.0042f, 2.3180f, 2.3275f, 3.8420f, 3.8570f, 5.5120f, 7.3650f,
    9.4100f, 11.680f, 14.120f, 16.850f, 19.720f, 22.840f, 26.150f, 29.600f
}};

constexpr std::array<float, kNumPercPartials> kMetalSpringRatios {{
    1.0000f, 1.5860f, 2.1360f, 2.7560f, 3.4920f, 4.1850f, 5.1040f, 6.2310f,
    7.4820f, 8.9100f, 10.520f, 12.340f, 14.380f, 16.650f, 19.180f, 21.950f
}};

constexpr float kLn2Over12 = 0.057762265046662109f;

[[nodiscard]] inline float geodesicRatio(float harmonicRatio, float modalRatio, float warp) noexcept {
    const float h = std::max(0.25f, harmonicRatio);
    const float m = std::max(0.25f, modalRatio);
    const float w = safeClamp(warp, 0.0f, 1.0f, 0.0f);
    if (w <= 1.0e-5f) {
        return h;
    }
    if (w >= 1.0f - 1.0e-5f) {
        return m;
    }
    return std::exp((1.0f - w) * std::log(h) + w * std::log(m));
}

[[nodiscard]] inline float softSaturate(float x, float drive) noexcept {
    if (drive <= 1.0e-4f) {
        return x;
    }
    const float g = 1.0f + drive * 4.5f;
    const float norm = 1.0f / std::tanh(g);
    const float loudnessComp = 1.0f / (1.0f + 0.48f * drive);
    return std::tanh(x * g) * norm * loudnessComp;
}

[[nodiscard]] inline float softCeiling(float x) noexcept {
    constexpr float kThresh = 0.92f;
    const float ax = std::abs(x);
    if (ax <= kThresh) {
        return x;
    }
    const float sgn = (x >= 0.0f) ? 1.0f : -1.0f;
    const float excess = ax - kThresh;
    return sgn * (kThresh + 0.075f * (excess / (0.075f + excess)));
}

[[nodiscard]] inline float readTransientLinear(const std::array<float, kMaxTransientSamples>& buf,
                                               int length,
                                               float pos) noexcept {
    if (length <= 1 || pos < 0.0f) {
        return 0.0f;
    }
    const int i0 = static_cast<int>(pos);
    if (i0 >= length - 1) {
        return 0.0f;
    }
    const float frac = pos - static_cast<float>(i0);
    return buf[static_cast<size_t>(i0)] + frac * (buf[static_cast<size_t>(i0 + 1)] - buf[static_cast<size_t>(i0)]);
}

} // namespace

void PercEngine::PercSynthVoice::reset() noexcept {
    active = false;
    needsParamBind = false;
    pendingVel = 0.0f;
    pendingPitchLock = 0.0f;
    pendingTimbreLock = 0.0f;
    pendingMorphLock = -1.0f;
    lastOutL = 0.0f;
    lastOutR = 0.0f;
    declickL = 0.0f;
    declickR = 0.0f;

    modePhase.fill(0.0f);
    modeRatio.fill(1.0f);
    modeAmpL.fill(0.0f);
    modeAmpR.fill(0.0f);
    modeEnv.fill(0.0f);
    modeDecay.fill(0.995f);

    pitchDropSemi = 0.0f;
    pitchDropCoeff = 0.999f;

    hcInContact = false;
    hcSampleCount = 0;
    hcPos = 0.0f;
    hcVel = 0.0f;
    hcAcc = 0.0f;
    hcGain = 0.0f;

    noiseEnv = 0.0f;
    noiseLevel = 0.0f;
    noiseSvfL.reset();
    noiseSvfR.reset();

    clapTapCount = 0;
    clapNextTap = 0;
    clapSamplePos = 0;
    clapTapOffsets.fill(0);
    clapBurstEnv = 0.0f;
    clapTailLevel = 0.0f;

    transientPos = 0.0f;
    transientInc = 1.0f;
    transientMix = 0.0f;
    transientMorph = 0.0f;
    transientActive = false;

    grainCount = 0;
    grainNextIdx = 0;
    grainSamplePos = 0;
    grainOffsets.fill(0);
    grainGains.fill(0.0f);
    grainPanL.fill(1.0f);
    grainPanR.fill(1.0f);
    grainEnvL = 0.0f;
    grainEnvR = 0.0f;
    grainDecay = 0.94f;
    grainHpPrevL = 0.0f;
    grainHpPrevR = 0.0f;
    grainLpStateL = 0.0f;
    grainLpStateR = 0.0f;
    grainLpCoeff = 0.55f;
    grainToneMix = 0.50f;

    voicePanL = 1.0f;
    voicePanR = 1.0f;

    toneSvfL.reset();
    toneSvfR.reset();

    attackRamp = 1.0f;
}

PercEngine::PercEngine() noexcept {
    prepare(48000.0, 512);
}

void PercEngine::prepare(double sampleRate, int /*maxBlockSize*/) noexcept {
    mSampleRate = (isFinite(sampleRate) && sampleRate > 100.0) ? sampleRate : 48000.0;
    const float fs = static_cast<float>(mSampleRate);

    for (auto& sm : mLaneGainSmoother) {
        sm.setSampleRate(fs);
        sm.setTimeConstant(0.008f);
    }
    mMasterGainSmoother.setSampleRate(fs);
    mMasterGainSmoother.setTimeConstant(0.008f);
    mGrimeDriveSmoother.setSampleRate(fs);
    mGrimeDriveSmoother.setTimeConstant(0.012f);
    mRoomMixSmoother.setSampleRate(fs);
    mRoomMixSmoother.setTimeConstant(0.015f);

    // Kick ducking envelope attack (~0.6 ms)
    mKickAttCoeff = 1.0f - std::exp(-1.0f / (fs * 0.0006f));

    // Parallel transient-smash followers (1.5 ms fast, 28 ms slow) & RMS auto-gain (30 ms / 35 ms)
    mBusFastCoeff     = 1.0f - std::exp(-1.0f / (fs * 0.0015f));
    mBusSlowCoeff     = 1.0f - std::exp(-1.0f / (fs * 0.028f));
    mBusRmsCoeff      = 1.0f - std::exp(-1.0f / (fs * 0.030f));
    mBusAutoGainCoeff = 1.0f - std::exp(-1.0f / (fs * 0.035f));

    // Tight metallic/short stereo room slap delay times (prime-spaced ms)
    constexpr std::array<float, kRoomTaps> kRoomDelayMs {{ 9.31f, 13.73f, 18.17f, 23.93f }};
    constexpr std::array<float, kRoomTaps> kRoomDampHz  {{ 6800.0f, 6100.0f, 5400.0f, 4900.0f }};
    for (size_t i = 0; i < kRoomTaps; ++i) {
        mRoomDelaySamples[i] = std::clamp(kRoomDelayMs[i] * 0.001f * fs, 16.0f, 8180.0f);
        mRoomDampLp[i].setCutoff(fs, kRoomDampHz[i]);
    }
    mRoomInHpL.setCutoff(fs, 180.0f);
    mRoomInHpR.setCutoff(fs, 180.0f);

    // Close-Mic Stereo Micro-Early-Reflections on Lane 3 Foley (3.1 ms L / 5.7 ms R)
    mFoleyErSamplesL = std::clamp(0.0031f * fs, 4.0f, 1016.0f);
    mFoleyErSamplesR = std::clamp(0.0057f * fs, 4.0f, 1016.0f);
    mFoleyErDampL.setCutoff(fs, 6800.0f);
    mFoleyErDampR.setCutoff(fs, 6200.0f);

    // Pad LED activity decay (~85 ms)
    mActivityDecayCoeff = std::exp(-1.0f / (fs * 0.085f));

    reset();
}

void PercEngine::reset() noexcept {
    for (size_t i = 0; i < kTotalVoices; ++i) {
        mVoices[i].reset();
        mVoices[i].lane = static_cast<int>(i / kVoicesPerLane);
    }

    mLaneGainSmoother[0].snapTo(mCachedParams.kickLevel);
    mLaneGainSmoother[1].snapTo(mCachedParams.snareLevel);
    mLaneGainSmoother[2].snapTo(mCachedParams.hatLevel);
    mLaneGainSmoother[3].snapTo(mCachedParams.foleyLevel);
    mMasterGainSmoother.snapTo(mCachedParams.percMasterLevel);
    mGrimeDriveSmoother.snapTo(mCachedParams.percGrimeDrive);
    mRoomMixSmoother.snapTo(mCachedParams.percRoomMix);

    mKickEnv = 0.0f;
    mKickEnvTarget = 0.0f;
    mKickHoldSamples = 0;

    mBusFastEnv = 0.0f;
    mBusSlowEnv = 0.0f;
    mBusDryRmsSq = 0.0f;
    mBusWetRmsSq = 0.0f;
    mBusAutoGain = 1.0f;

    for (size_t i = 0; i < kRoomTaps; ++i) {
        mRoomDelays[i].reset();
        mRoomDampLp[i].reset();
    }
    mRoomInHpL.reset();
    mRoomInHpR.reset();

    mFoleyErDelayL.reset();
    mFoleyErDelayR.reset();
    mFoleyErDampL.reset();
    mFoleyErDampR.reset();

    mLaneActivity.fill(0.0f);
}

const std::array<float, kNumPercPartials>& PercEngine::getModalTable(PercModalTable table) noexcept {
    switch (table) {
        case PercModalTable::Membrane:    return kMembraneRatios;
        case PercModalTable::Chladni:     return kChladniRatios;
        case PercModalTable::StiffBeam:   return kStiffBeamRatios;
        case PercModalTable::MetalHat:    return kMetalHatRatios;
        case PercModalTable::WoodClave:   return kWoodClaveRatios;
        case PercModalTable::GlassClink:  return kGlassClinkRatios;
        case PercModalTable::MetalSpring: return kMetalSpringRatios;
        default:                          return kMembraneRatios;
    }
}

void PercEngine::triggerLane(int lane,
                             float velocity,
                             float pitchLockSemi,
                             float timbreLock,
                             float morphLock) noexcept {
    if (lane < 0 || lane >= static_cast<int>(kNumPercLanes)) {
        return;
    }

    const float vel = safeClamp(velocity, 0.01f, 1.0f, 0.85f);
    const size_t baseIdx = static_cast<size_t>(lane) * kVoicesPerLane;

    // Pick inactive voice in this lane; if both active, steal oldest with click-free tail fade
    size_t chosenIdx = baseIdx;
    if (!mVoices[baseIdx].active) {
        chosenIdx = baseIdx;
    } else if (!mVoices[baseIdx + 1].active) {
        chosenIdx = baseIdx + 1;
    } else {
        chosenIdx = (mVoices[baseIdx].triggerStamp <= mVoices[baseIdx + 1].triggerStamp)
            ? baseIdx
            : (baseIdx + 1);
    }

    PercSynthVoice& v = mVoices[chosenIdx];
    const float prevL = v.active ? v.lastOutL : 0.0f;
    const float prevR = v.active ? v.lastOutR : 0.0f;

    v.reset();
    v.active = true;
    v.needsParamBind = true;
    v.lane = lane;
    v.triggerStamp = ++mTriggerSerial;
    v.pendingVel = vel;
    v.pendingPitchLock = safeClamp(pitchLockSemi, -24.0f, 24.0f, 0.0f);
    v.pendingTimbreLock = safeClamp(timbreLock, -1.0f, 1.0f, 0.0f);
    v.pendingMorphLock = (isFinite(morphLock) && morphLock >= 0.0f)
        ? std::clamp(morphLock, 0.0f, 1.0f)
        : -1.0f;

    // Preserve previous sample into fast 0.6 ms de-click decay tail
    v.declickL = flushDenormal(prevL);
    v.declickR = flushDenormal(prevR);
    v.declickCoeff = std::exp(-1.0f / (static_cast<float>(mSampleRate) * 0.0006f));

    // Immediately fire kick sidechain trigger target for lane 0
    if (lane == 0) {
        mKickEnvTarget = std::clamp(0.45f + 0.55f * vel, 0.0f, 1.0f);
        mKickHoldSamples = std::max(1, static_cast<int>(mSampleRate * 0.008));
    }

    // Immediate UI pad activity spike
    mLaneActivity[static_cast<size_t>(lane)] = std::max(mLaneActivity[static_cast<size_t>(lane)], vel);
}

void PercEngine::triggerLaneImmediate(int lane,
                                      float velocity,
                                      const Hx64Parameters& params,
                                      const SpectralSampleData* slotA,
                                      const SpectralSampleData* slotB,
                                      float pitchLockSemi,
                                      float timbreLock,
                                      float morphLock) noexcept {
    mCachedParams = params;
    triggerLane(lane, velocity, pitchLockSemi, timbreLock, morphLock);
    const size_t baseIdx = static_cast<size_t>(std::clamp(lane, 0, static_cast<int>(kNumPercLanes - 1))) * kVoicesPerLane;
    for (size_t i = 0; i < kVoicesPerLane; ++i) {
        if (mVoices[baseIdx + i].needsParamBind) {
            bindVoice(mVoices[baseIdx + i], params, slotA, slotB);
        }
    }
}

void PercEngine::bindVoice(PercSynthVoice& v,
                           const Hx64Parameters& params,
                           const SpectralSampleData* slotA,
                           const SpectralSampleData* slotB) noexcept {
    v.needsParamBind = false;

    const float fs = static_cast<float>(mSampleRate);
    const float vel = v.pendingVel;
    const float pitchRatio = semitonesToRatio(v.pendingPitchLock);
    const float timbre = v.pendingTimbreLock;

    const bool hasA = (slotA != nullptr && slotA->valid);
    const bool hasB = (slotB != nullptr && slotB->valid);
    const bool hasAnySample = hasA || hasB;
    const float effectiveMorph = (v.pendingMorphLock >= 0.0f)
        ? v.pendingMorphLock
        : safeClamp(params.morphAb, 0.0f, 1.0f, 0.0f);

    // Micro anti-click ramp (~0.25 ms, ultra-fast for crisp transients)
    v.attackRamp = 0.0f;
    v.attackInc = 1.0f / std::max(1.0f, fs * 0.00025f);

    // Unified general-primitive voice parameters derived from lane defaults + Deck 06 params + locks
    float pitchHz        = 50.0f;
    float decaySec       = 0.30f;
    float modalWarp      = 0.0f;
    PercModalTable table = PercModalTable::Membrane;
    float dampSlope      = 1.2f;
    float upperRollOff   = 1.2f;
    float pitchDropSemi  = 0.0f;
    float pitchSweepSec  = 0.025f;
    float hcHardness     = 0.5f;
    float hcLevel        = 0.0f;
    float noiseLevel     = 0.0f;
    float noiseDecaySec  = 0.10f;
    float noiseCutoffHz  = 2400.0f;
    float noiseQ         = 1.0f;
    float noiseLpW       = 0.0f;
    float noiseBpW       = 1.0f;
    float noiseHpW       = 0.0f;
    int   clapTaps       = 0;
    float toneCutoffHz   = 12000.0f;
    float toneQ          = 0.75f;
    float toneLpW        = 1.0f;
    float toneBpW        = 0.0f;
    float toneHpW        = 0.0f;
    float bodyGain       = 1.0f;
    float voiceDrive     = 0.0f;
    float stereoWidth    = 0.15f;
    bool  monoFund       = true;
    float sampleTransMix = 0.0f;
    float sampleModalMix = 0.0f;

    // Lane 3 5-archetype physical foley morph state
    bool  useFoleyBlend = false;
    float wWood  = 0.0f;
    float wCrack = 0.0f;
    float wDrop  = 0.0f;
    float wGlass = 0.0f;
    float wMetal = 0.0f;

    v.voicePanL = 1.0f;
    v.voicePanR = 1.0f;
    v.grainCount = 0;
    v.grainNextIdx = 0;
    v.grainSamplePos = 0;
    v.grainEnvL = 0.0f;
    v.grainEnvR = 0.0f;
    v.grainHpPrevL = 0.0f;
    v.grainHpPrevR = 0.0f;
    v.grainLpStateL = 0.0f;
    v.grainLpStateR = 0.0f;

    switch (v.lane) {
        case 0: { // KICK: Seismic dubstep sub kick <-> rubbery 808 / microhouse click kick
            const float punch = safeClamp(params.kickPunch, 0.0f, 1.0f, 0.70f);
            pitchHz       = safeClamp(params.kickPitch, 30.0f, 120.0f, 50.0f) * pitchRatio;
            decaySec      = safeClamp(params.kickDecay, 0.05f, 1.50f, 0.32f);
            table         = PercModalTable::Membrane;
            modalWarp     = std::clamp(0.04f + 0.45f * std::max(0.0f, timbre), 0.0f, 0.75f);
            dampSlope     = 3.8f - 1.6f * std::max(0.0f, timbre); // Upper modes fade fast -> clean sub tail
            upperRollOff  = 2.3f - 0.8f * punch;
            pitchDropSemi = std::clamp(8.0f + punch * 34.0f + timbre * 8.0f, 0.0f, 48.0f);
            pitchSweepSec = std::clamp(0.048f - punch * 0.030f, 0.008f, 0.080f);
            hcHardness    = std::clamp(0.35f + punch * 0.55f + timbre * 0.20f, 0.05f, 1.0f);
            hcLevel       = (0.20f + 0.55f * punch) * vel;
            noiseLevel    = (0.04f + 0.14f * punch) * vel;
            noiseDecaySec = 0.008f + 0.012f * punch;
            noiseCutoffHz = std::clamp(1800.0f + punch * 3200.0f + timbre * 1200.0f, 600.0f, 8000.0f);
            noiseQ        = 1.2f;
            noiseBpW      = 0.75f;
            noiseHpW      = 0.25f;
            toneCutoffHz  = std::clamp(3200.0f + punch * 9000.0f + timbre * 3000.0f, 350.0f, 16000.0f);
            toneQ         = 0.72f;
            toneLpW       = 1.0f;
            bodyGain      = 1.05f;
            voiceDrive    = 0.12f + 0.38f * punch;
            stereoWidth   = 0.08f * std::max(0.0f, timbre);
            monoFund      = true;
            sampleTransMix = (v.pendingMorphLock >= 0.0f && hasAnySample) ? 0.40f : 0.0f;
            break;
        }

        case 1: { // SNARE / RIM: 200 Hz dubstep crack snare & multi-tap clap <-> woody microhouse rimshot
            const float snap = safeClamp(params.snareSnap, 0.0f, 1.0f, 0.65f);
            pitchHz       = safeClamp(params.snarePitch, 100.0f, 600.0f, 210.0f) * pitchRatio;
            decaySec      = safeClamp(params.snareDecay, 0.02f, 0.80f, 0.18f);
            table         = (timbre < -0.15f) ? PercModalTable::StiffBeam : PercModalTable::Membrane;
            modalWarp     = std::clamp(0.55f + 0.30f * snap - 0.20f * timbre, 0.15f, 1.0f);
            dampSlope     = 1.6f;
            upperRollOff  = 1.15f - 0.35f * snap;
            pitchDropSemi = std::clamp(6.0f + snap * 20.0f, 0.0f, 36.0f);
            pitchSweepSec = std::clamp(0.014f - snap * 0.006f, 0.005f, 0.030f);
            hcHardness    = std::clamp(0.55f + snap * 0.40f, 0.1f, 1.0f);
            hcLevel       = (0.35f + 0.45f * snap) * vel;
            noiseLevel    = std::clamp((0.20f + 0.85f * snap + 0.35f * timbre), 0.05f, 1.15f) * vel;
            noiseDecaySec = std::clamp(decaySec * (0.85f + 0.35f * snap), 0.015f, 0.90f);
            noiseCutoffHz = std::clamp(1600.0f + snap * 2600.0f + timbre * 1400.0f, 500.0f, 9500.0f);
            noiseQ        = 1.15f + 0.45f * (1.0f - snap);
            noiseBpW      = 0.65f;
            noiseHpW      = 0.35f;
            // Activate 4-tap micro-spaced clap burst when snap/timbre pushes into clap/heavy snare territory
            clapTaps      = (snap + timbre * 0.5f > 0.72f) ? 4 : 0;
            toneCutoffHz  = std::clamp(6500.0f + snap * 8500.0f + timbre * 2500.0f, 1200.0f, 18000.0f);
            toneQ         = 0.85f;
            toneLpW       = 0.88f;
            toneBpW       = 0.12f;
            bodyGain      = 0.82f - 0.18f * std::max(0.0f, timbre);
            voiceDrive    = 0.18f + 0.35f * snap;
            stereoWidth   = 0.32f + 0.25f * std::max(0.0f, timbre);
            monoFund      = true;
            sampleTransMix = (v.pendingMorphLock >= 0.0f && hasAnySample) ? 0.50f : 0.0f;
            break;
        }

        case 2: { // HAT / METAL: 5 ms surgical microhouse click <-> dense metallic 909 shimmer hat
            const float metal = safeClamp(params.hatMetal, 0.0f, 1.0f, 0.60f);
            pitchHz       = safeClamp(params.hatPitch, 2000.0f, 14000.0f, 7500.0f) * pitchRatio;
            // Timbre lock opens or tightens hat decay dynamically per step!
            const float decayScale = std::pow(2.0f, timbre * 1.15f);
            decaySec      = std::clamp(safeClamp(params.hatDecay, 0.005f, 0.50f, 0.06f) * decayScale, 0.004f, 0.75f);
            table         = PercModalTable::MetalHat;
            modalWarp     = std::clamp(0.45f + 0.55f * metal, 0.25f, 1.0f);
            dampSlope     = 0.55f;
            upperRollOff  = 0.35f;
            pitchDropSemi = 1.5f * (1.0f - metal);
            pitchSweepSec = 0.005f;
            hcHardness    = 0.92f;
            hcLevel       = 0.18f * vel;
            noiseLevel    = (0.85f - 0.35f * metal) * vel;
            noiseDecaySec = decaySec;
            noiseCutoffHz = std::clamp(pitchHz * 0.85f, 1800.0f, fs * 0.42f);
            noiseQ        = 1.1f + 0.8f * metal;
            noiseBpW      = 0.30f;
            noiseHpW      = 0.70f;
            // High-pass sheen removes low mud cleanly
            toneCutoffHz  = std::clamp(pitchHz * (0.48f + 0.18f * timbre), 900.0f, fs * 0.42f);
            toneQ         = 0.80f;
            toneLpW       = 0.0f;
            toneBpW       = 0.25f;
            toneHpW       = 0.75f;
            bodyGain      = 0.25f + 0.75f * metal;
            voiceDrive    = 0.08f + 0.22f * metal;
            stereoWidth   = 0.48f;
            monoFund      = false;
            sampleTransMix = (v.pendingMorphLock >= 0.0f && hasAnySample) ? 0.35f : 0.0f;
            break;
        }

        case 3:
        default: { // FOLEY / MODAL: 5-Archetype Physical Foley Engine (WOOD / CRACKLE / DROP / GLASS / METAL)
            const float modalParam = safeClamp(params.foleyModal, 0.0f, 1.0f, 0.50f);
            const float effModal   = std::clamp(modalParam + 0.40f * timbre, 0.0f, 1.0f);
            const float baseDecay  = safeClamp(params.foleyDecay, 0.01f, 1.50f, 0.22f);

            // Smooth piecewise linear weights across the 5 archetype centers (0.10 / 0.31 / 0.53 / 0.74 / 0.92)
            useFoleyBlend = true;
            if (effModal <= 0.10f) {
                wWood = 1.0f;
            } else if (effModal <= 0.31f) {
                const float t = (effModal - 0.10f) / 0.21f;
                wWood = 1.0f - t;
                wCrack = t;
            } else if (effModal <= 0.53f) {
                const float t = (effModal - 0.31f) / 0.22f;
                wCrack = 1.0f - t;
                wDrop = t;
            } else if (effModal <= 0.74f) {
                const float t = (effModal - 0.53f) / 0.21f;
                wDrop = 1.0f - t;
                wGlass = t;
            } else if (effModal <= 0.92f) {
                const float t = (effModal - 0.74f) / 0.18f;
                wGlass = 1.0f - t;
                wMetal = t;
            } else {
                wMetal = 1.0f;
            }

            // Organic Hit-to-Hit PRNG Micro-Variation: ±18 cents pitch life + ±0.26 stereo pan wander
            // Register scaling lifts GLASS (~1380 Hz) & METAL (~910 Hz) into crystal/steel ringing range
            const float microPitchSemi = mPrng.nextSignedFloat() * 0.18f;
            const float registerScale  = 1.0f + 1.65f * wGlass + 0.75f * wMetal;
            pitchHz = safeClamp(params.foleyPitch, 80.0f, 4000.0f, 520.0f)
                    * pitchRatio
                    * registerScale
                    * semitonesToRatio(microPitchSemi);

            const float panWander = mPrng.nextSignedFloat() * 0.26f;
            v.voicePanL = std::sqrt(std::clamp(0.5f * (1.0f - panWander), 0.10f, 0.90f)) * kSqrt2;
            v.voicePanR = std::sqrt(std::clamp(0.5f * (1.0f + panWander), 0.10f, 0.90f)) * kSqrt2;

            // Blended physical body & exciter parameters across the 5 archetypes
            decaySec = std::clamp(
                baseDecay * (0.72f * wWood + 0.38f * wCrack + 0.68f * wDrop + 1.24f * wGlass + 1.20f * wMetal),
                0.012f, 1.75f
            );
            modalWarp    = 0.94f * (wWood + wGlass + wMetal) + 0.55f * wCrack + 0.16f * wDrop;
            dampSlope    = 2.15f * wWood + 2.85f * wCrack + 4.30f * wDrop + 0.30f * wGlass + 0.28f * wMetal;
            upperRollOff = 1.12f * wWood + 1.35f * wCrack + 2.65f * wDrop + 0.52f * wGlass + 0.55f * wMetal;
            bodyGain     = 1.02f * wWood + 0.34f * wCrack + 1.12f * wDrop + 1.05f * wGlass + 1.02f * wMetal;

            // Signed exponential pitch sweep:
            //   WOOD/CRACKLE: crisp downward attack settle; GLASS: exact 0.0 st (rigid crystal);
            //   METAL: subtle 0.35 st 3 ms strike settle; WATER/DROP: authentic Minnaert UPWARD chirp!
            const float dropChirpSemi = -(8.5f + 6.0f * vel);
            pitchDropSemi = 2.8f * wWood + 1.5f * wCrack + dropChirpSemi * wDrop + 0.0f * wGlass + 0.35f * wMetal;
            const float dropSweepSec = std::clamp(0.014f + 0.024f * std::min(1.0f, baseDecay * 2.4f), 0.012f, 0.040f);
            pitchSweepSec = 0.008f * wWood + 0.010f * wCrack + dropSweepSec * wDrop + 0.004f * wGlass + 0.003f * wMetal;

            // Hunt-Crossley non-linear physical mallet/strike contact (tiny crisp tick on Glass/Metal, zero thud)
            hcHardness = std::clamp(0.74f * wWood + 0.60f * wCrack + 0.25f * wDrop + 0.96f * wGlass + 0.92f * wMetal, 0.10f, 1.0f);
            hcLevel    = (0.46f * wWood + 0.18f * wCrack + 0.08f * wDrop + 0.07f * wGlass + 0.11f * wMetal) * vel;

            // Shaped stereo noise: crisp 4 ms 8.5 kHz glass sparkle & 8 ms 7.5 kHz steel attack air (zero buzz)
            noiseLevel = (0.14f * wWood + 0.72f * wCrack + 0.34f * wDrop + 0.06f * wGlass + 0.09f * wMetal) * vel;
            noiseDecaySec = std::clamp(
                0.010f * wWood
                + std::clamp(baseDecay * 0.30f, 0.014f, 0.085f) * wCrack
                + 0.022f * wDrop
                + 0.004f * wGlass
                + 0.008f * wMetal,
                0.004f, 0.18f
            );
            noiseCutoffHz = std::clamp(
                pitchHz * (2.6f * wWood + 4.8f * wCrack + 3.6f * wDrop) + 8500.0f * wGlass + 7500.0f * wMetal,
                900.0f, fs * 0.43f
            );
            noiseQ   = 1.4f * wWood + 1.35f * wCrack + 2.4f * wDrop + 1.2f * wGlass + 1.3f * wMetal;
            noiseBpW = 0.78f * wWood + 0.55f * wCrack + 0.86f * wDrop + 0.15f * wGlass + 0.25f * wMetal;
            noiseHpW = 0.22f * wWood + 0.45f * wCrack + 0.14f * wDrop + 0.85f * wGlass + 0.75f * wMetal;

            // Per-voice cavity / brilliance Tone TPT SVF
            const float woodCavityHz = std::clamp(pitchHz * 2.15f, 420.0f, 4800.0f);
            toneCutoffHz = std::clamp(
                woodCavityHz * wWood + 9800.0f * wCrack + std::clamp(pitchHz * 4.5f, 1800.0f, 9000.0f) * wDrop
                + 3800.0f * wGlass + 4200.0f * wMetal,
                400.0f, fs * 0.44f
            );
            toneQ   = 1.55f * wWood + 0.85f * wCrack + 1.15f * wDrop + 0.72f * wGlass + 0.78f * wMetal;
            toneLpW = 0.72f * wWood + 0.65f * wCrack + 0.86f * wDrop + 0.65f * wGlass + 0.72f * wMetal;
            toneBpW = 0.28f * wWood + 0.22f * wCrack + 0.14f * wDrop + 0.00f * wGlass + 0.06f * wMetal;
            toneHpW = 0.00f * wWood + 0.13f * wCrack + 0.00f * wDrop + 0.35f * wGlass + 0.22f * wMetal;

            // Pure crystal clarity on Glass (0.0 drive) & buzz-free silvery ring on Metal (0.03 drive)
            voiceDrive  = 0.14f * wWood + 0.22f * wCrack + 0.06f * wDrop + 0.00f * wGlass + 0.03f * wMetal;
            stereoWidth = 0.42f * wWood + 0.74f * wCrack + 0.52f * wDrop + 0.68f * wGlass + 0.76f * wMetal;
            monoFund    = false;

            // Configure Per-Voice Multi-Grain Stereo Foley Exciter (0 heap allocs)
            auto addGrain = [&](float timeMs, float gain, float pan) noexcept {
                if (v.grainCount >= static_cast<int>(PercSynthVoice::kMaxFoleyGrains)) {
                    return;
                }
                const int idx = v.grainCount++;
                const float clampedMs = std::max(0.0f, timeMs);
                v.grainOffsets[static_cast<size_t>(idx)] = static_cast<int>(clampedMs * 0.001f * fs);
                v.grainGains[static_cast<size_t>(idx)]   = gain * vel;
                const float p = std::clamp(pan, -0.92f, 0.92f);
                v.grainPanL[static_cast<size_t>(idx)] = std::sqrt(0.5f * (1.0f - p)) * kSqrt2;
                v.grainPanR[static_cast<size_t>(idx)] = std::sqrt(0.5f * (1.0f + p)) * kSqrt2;
            };

            if (effModal < 0.20f) {
                // WOOD / CLAVE / RIM: crisp 2-tap woody stick flam (0.0 ms + 0.9 ms ± jitter)
                const float flamMs = 0.90f + mPrng.nextSignedFloat() * 0.18f;
                const float p0 = mPrng.nextSignedFloat() * 0.22f;
                addGrain(0.0f,   0.42f, p0);
                addGrain(flamMs, 0.28f, -p0 * 0.8f);
                v.grainDecay   = std::exp(-1.0f / std::max(1.0f, 0.0011f * fs));
                v.grainLpCoeff = 0.44f;
                v.grainToneMix = 0.68f;
            } else if (effModal < 0.42f) {
                // VINYL / PAPER / CRACKLE: 5-8 stochastic stereo Poisson micro-grains across 0.4..16 ms
                const int nGrains = 5 + static_cast<int>(mPrng.nextU64() & 3ULL); // 5..8
                float cursorMs = 0.35f;
                for (int g = 0; g < nGrains; ++g) {
                    const float stepMs = 0.45f + mPrng.nextFloat() * 2.35f;
                    cursorMs = std::min(16.0f, cursorMs + (g == 0 ? 0.0f : stepMs));
                    const float gAmp = 0.28f + 0.44f * mPrng.nextFloat();
                    const float gPan = mPrng.nextSignedFloat() * 0.86f;
                    addGrain(cursorMs, gAmp, gPan);
                }
                v.grainDecay   = std::exp(-1.0f / std::max(1.0f, 0.00038f * fs));
                v.grainLpCoeff = 0.80f;
                v.grainToneMix = 0.12f;
            } else if (effModal < 0.64f) {
                // WATER / BUBBLE / DROP: wet 3-tap stereo droplet bounce
                const float dir = (mPrng.nextSignedFloat() >= 0.0f) ? 1.0f : -1.0f;
                addGrain(0.0f,                                   0.34f,  0.18f * dir);
                addGrain(5.6f + mPrng.nextSignedFloat() * 1.1f,  0.24f, -0.46f * dir);
                addGrain(13.4f + mPrng.nextSignedFloat() * 2.2f, 0.15f,  0.54f * dir);
                v.grainDecay   = std::exp(-1.0f / std::max(1.0f, 0.0017f * fs));
                v.grainLpCoeff = 0.38f;
                v.grainToneMix = 0.54f;
            } else if (effModal < 0.84f) {
                // GLASS / CERAMIC CLINK: crisp 2-tap 0.0 ms + 2.8 ms high-passed glass-clink grain
                const float bounceMs = 2.80f + mPrng.nextSignedFloat() * 0.25f;
                const float dir = (mPrng.nextSignedFloat() >= 0.0f) ? 1.0f : -1.0f;
                addGrain(0.0f,     0.32f, -0.22f * dir);
                addGrain(bounceMs, 0.22f,  0.34f * dir);
                v.grainDecay   = std::exp(-1.0f / std::max(1.0f, 0.00035f * fs));
                v.grainLpCoeff = 0.84f;
                v.grainToneMix = 0.06f;
            } else {
                // PURE RINGING METAL: razor-sharp 2-tap steel strike (0.0 ms + 1.8 ms striker bounce, zero buzz!)
                const float bounceMs = 1.80f + mPrng.nextSignedFloat() * 0.20f;
                const float dir = (mPrng.nextSignedFloat() >= 0.0f) ? 1.0f : -1.0f;
                addGrain(0.0f,     0.36f, -0.20f * dir);
                addGrain(bounceMs, 0.20f,  0.32f * dir);
                v.grainDecay   = std::exp(-1.0f / std::max(1.0f, 0.00045f * fs));
                v.grainLpCoeff = 0.82f;
                v.grainToneMix = 0.08f;
            }

            // Insertion-sort grain offsets ascending (<= 8 taps, zero allocs)
            for (int i = 1; i < v.grainCount; ++i) {
                const int   keyOff  = v.grainOffsets[static_cast<size_t>(i)];
                const float keyGain = v.grainGains[static_cast<size_t>(i)];
                const float keyPL   = v.grainPanL[static_cast<size_t>(i)];
                const float keyPR   = v.grainPanR[static_cast<size_t>(i)];
                int j = i - 1;
                while (j >= 0 && v.grainOffsets[static_cast<size_t>(j)] > keyOff) {
                    v.grainOffsets[static_cast<size_t>(j + 1)] = v.grainOffsets[static_cast<size_t>(j)];
                    v.grainGains[static_cast<size_t>(j + 1)]   = v.grainGains[static_cast<size_t>(j)];
                    v.grainPanL[static_cast<size_t>(j + 1)]    = v.grainPanL[static_cast<size_t>(j)];
                    v.grainPanR[static_cast<size_t>(j + 1)]    = v.grainPanR[static_cast<size_t>(j)];
                    --j;
                }
                v.grainOffsets[static_cast<size_t>(j + 1)] = keyOff;
                v.grainGains[static_cast<size_t>(j + 1)]   = keyGain;
                v.grainPanL[static_cast<size_t>(j + 1)]    = keyPL;
                v.grainPanR[static_cast<size_t>(j + 1)]    = keyPR;
            }

            sampleTransMix = hasAnySample ? std::clamp(0.40f + 0.45f * params.transientMix, 0.15f, 0.90f) : 0.0f;
            sampleModalMix = hasAnySample ? std::clamp(0.55f + 0.45f * effModal, 0.0f, 1.0f) : 0.0f;
            break;
        }
    }

    // Clamp base pitch safely inside audible range
    v.baseFreqHz = std::clamp(pitchHz, 24.0f, fs * 0.42f);
    v.bodyGain = bodyGain;
    v.voiceDrive = voiceDrive;
    v.voiceLevel = vel;
    v.stereoWidth = stereoWidth;
    v.monoFundamental = monoFund;

    // Fast Exponential Pitch-Drop Curve
    v.pitchDropSemi = pitchDropSemi;
    v.pitchDropCoeff = std::exp(-1.0f / std::max(1.0f, pitchSweepSec * fs));

    // Configure 16-Partial Harmonic-to-Modal Body
    const auto& modalTbl = getModalTable(table);
    float energyNormSq = 0.0f;

    for (size_t k = 0; k < kNumPercPartials; ++k) {
        const float harmonicR = static_cast<float>(k + 1);
        float targetModalR = modalTbl[k];
        if (useFoleyBlend) {
            float logR = 0.0f;
            if (wWood  > 1.0e-5f) logR += wWood  * std::log(kWoodClaveRatios[k]);
            if (wCrack > 1.0e-5f) logR += wCrack * std::log(kMembraneRatios[k]);
            if (wDrop  > 1.0e-5f) logR += wDrop  * std::log(kMembraneRatios[k]);
            if (wGlass > 1.0e-5f) logR += wGlass * std::log(kGlassClinkRatios[k]);
            if (wMetal > 1.0e-5f) logR += wMetal * std::log(kMetalSpringRatios[k]);
            targetModalR = std::exp(logR);
        }
        float sampleDecayRate = -1.0f;
        float sampleWeightL = 1.0f;
        float sampleWeightR = 1.0f;

        if (sampleModalMix > 1.0e-4f && hasAnySample) {
            float rSample = targetModalR;
            float dSample = 1.0f / std::max(0.01f, decaySec);
            float aL = 0.0f;
            float aR = 0.0f;

            if (hasA && hasB) {
                const float wA = 1.0f - effectiveMorph;
                const float wB = effectiveMorph;
                const float rA = std::max(0.25f, slotA->freqRatio[0][k]);
                const float rB = std::max(0.25f, slotB->freqRatio[0][k]);
                rSample = geodesicRatio(rA, rB, wB);
                dSample = wA * std::max(0.2f, slotA->modalDecayRates[k])
                        + wB * std::max(0.2f, slotB->modalDecayRates[k]);
                aL = wA * slotA->ampL[0][k] + wB * slotB->ampL[0][k];
                aR = wA * slotA->ampR[0][k] + wB * slotB->ampR[0][k];
            } else if (hasA) {
                rSample = std::max(0.25f, slotA->freqRatio[0][k]);
                dSample = std::max(0.2f, slotA->modalDecayRates[k]);
                aL = slotA->ampL[0][k];
                aR = slotA->ampR[0][k];
            } else if (hasB) {
                rSample = std::max(0.25f, slotB->freqRatio[0][k]);
                dSample = std::max(0.2f, slotB->modalDecayRates[k]);
                aL = slotB->ampL[0][k];
                aR = slotB->ampR[0][k];
            }

            targetModalR = geodesicRatio(targetModalR, rSample, sampleModalMix);
            sampleDecayRate = dSample;
            const float maxSampleAmp = std::max(aL, aR);
            if (maxSampleAmp > 1.0e-4f) {
                sampleWeightL = std::clamp(0.35f + 1.4f * aL, 0.1f, 2.0f);
                sampleWeightR = std::clamp(0.35f + 1.4f * aR, 0.1f, 2.0f);
            }
        }

        // Keep fundamental k=0 locked to 1.0x pitch
        const float r = (k == 0) ? 1.0f : geodesicRatio(harmonicR, targetModalR, modalWarp);
        v.modeRatio[k] = std::clamp(r, 0.25f, 32.0f);

        // Spectral rolloff weighting
        const float kWeight = (k == 0)
            ? 1.0f
            : (1.0f / std::pow(static_cast<float>(k + 1), upperRollOff));

        // Stereo golden-angle distribution on upper modes; fundamental mono when monoFund is true
        float panL = 1.0f;
        float panR = 1.0f;
        if (!(k == 0 && monoFund) && stereoWidth > 1.0e-4f) {
            const float angle = static_cast<float>(k) * kGoldenAngleRad;
            const float pan = std::sin(angle) * stereoWidth; // [-stereoWidth, +stereoWidth]
            panL = std::sqrt(std::clamp(0.5f * (1.0f - pan), 0.05f, 1.0f)) * kSqrt2;
            panR = std::sqrt(std::clamp(0.5f * (1.0f + pan), 0.05f, 1.0f)) * kSqrt2;
        }

        v.modeAmpL[k] = kWeight * panL * sampleWeightL;
        v.modeAmpR[k] = kWeight * panR * sampleWeightR;
        energyNormSq += 0.5f * (v.modeAmpL[k] * v.modeAmpL[k] + v.modeAmpR[k] * v.modeAmpR[k]);

        // Phase initialization: k=0 phase-locked to 0.0 for massive sub punch; upper metallic modes randomized
        v.modePhase[k] = (k == 0 || v.lane == 0) ? 0.0f : mPrng.nextFloat();

        // Frequency-dependent material damping per mode
        float modeTau = decaySec / (1.0f + dampSlope * std::max(0.0f, v.modeRatio[k] - 1.0f));
        if (sampleDecayRate > 0.0f && sampleModalMix > 1.0e-4f) {
            const float sampleTau = std::clamp(1.0f / sampleDecayRate, 0.005f, 2.5f);
            modeTau = linearInterpolate(modeTau, sampleTau, sampleModalMix * 0.65f);
        }
        modeTau = std::clamp(modeTau, 0.003f, 2.5f);
        v.modeDecay[k] = std::exp(-1.0f / (modeTau * fs));
        v.modeEnv[k] = vel;
    }

    // Normalize body partial sum to consistent loudness headroom
    const float invNorm = (energyNormSq > 1.0e-6f) ? (1.0f / std::sqrt(energyNormSq)) : 1.0f;
    for (size_t k = 0; k < kNumPercPartials; ++k) {
        v.modeAmpL[k] *= invNorm;
        v.modeAmpR[k] *= invNorm;
    }

    // Configure Exciter Layer A: Hunt-Crossley Non-Linear Impact Pulse
    v.hcGain = hcLevel;
    if (hcLevel > 1.0e-4f) {
        v.hcStiffness = 1.0e5f * std::pow(10.0f, hcHardness * 2.1f);
        v.hcExponent  = 2.35f - hcHardness * 0.80f;
        v.hcDamping   = 28.0f * (1.0f - hcHardness * 0.35f);
        v.hcPos       = 0.00005f;
        v.hcVel       = (1.4f + 2.2f * vel);
        v.hcAcc       = 0.0f;
        v.hcSampleCount = 0;
        v.hcMaxSamples  = std::max(16, static_cast<int>(fs * 0.012f));
        v.hcNormScale   = 0.012f / (1.0f + hcHardness * 3.0f);
        v.hcInContact   = true;
    } else {
        v.hcInContact = false;
    }

    // Configure Exciter Layer B: Stereo Filtered Noise / Multi-Tap Clap Burst
    v.noiseLevel = noiseLevel;
    v.noiseDecay = std::exp(-1.0f / std::max(1.0f, noiseDecaySec * fs));
    v.noiseLpWeight = noiseLpW;
    v.noiseBpWeight = noiseBpW;
    v.noiseHpWeight = noiseHpW;
    v.noiseSvfL.reset();
    v.noiseSvfR.reset();
    v.noiseSvfL.setParams(fs, noiseCutoffHz, noiseQ);
    v.noiseSvfR.setParams(fs, std::clamp(noiseCutoffHz * 1.04f, 40.0f, fs * 0.45f), noiseQ);

    v.clapTapCount = clapTaps;
    v.clapSamplePos = 0;
    v.clapNextTap = 0;
    v.clapBurstDecay = std::exp(-1.0f / std::max(1.0f, 0.0075f * fs));
    if (clapTaps > 0) {
        constexpr std::array<float, 4> kBaseTapMs {{ 0.0f, 8.8f, 18.6f, 29.5f }};
        for (int t = 0; t < clapTaps; ++t) {
            const float jitterMs = (t == 0) ? 0.0f : (mPrng.nextSignedFloat() * 1.1f);
            v.clapTapOffsets[static_cast<size_t>(t)] = std::max(0, static_cast<int>((kBaseTapMs[static_cast<size_t>(t)] + jitterMs) * 0.001f * fs));
        }
        v.noiseEnv = 0.0f;
        v.clapBurstEnv = 0.0f;
        v.clapTailLevel = noiseLevel;
    } else {
        v.noiseEnv = noiseLevel;
        v.clapBurstEnv = 0.0f;
        v.clapTailLevel = 0.0f;
    }

    // Configure Exciter Layer C: Sample Slot A/B Extracted Attack Transient Playback
    v.transientMix = sampleTransMix;
    v.transientMorph = effectiveMorph;
    v.transientPos = 0.0f;
    v.transientActive = false;
    if (sampleTransMix > 1.0e-4f && hasAnySample) {
        const double srcSr = hasA ? slotA->sourceSampleRate : slotB->sourceSampleRate;
        const int maxLen = std::max(hasA ? slotA->transientLength : 0, hasB ? slotB->transientLength : 0);
        if (maxLen > 1 && isFinite(srcSr) && srcSr > 100.0) {
            v.transientInc = std::clamp(static_cast<float>(srcSr / mSampleRate) * pitchRatio, 0.25f, 4.0f);
            v.transientActive = true;
        }
    }

    // Per-Voice Tone Filter (TPT SVF)
    v.toneLpWeight = toneLpW;
    v.toneBpWeight = toneBpW;
    v.toneHpWeight = toneHpW;
    v.toneSvfL.reset();
    v.toneSvfR.reset();
    v.toneSvfL.setParams(fs, toneCutoffHz, toneQ);
    v.toneSvfR.setParams(fs, toneCutoffHz, toneQ);
}

void PercEngine::processVoiceSample(PercSynthVoice& v,
                                    float& outL,
                                    float& outR,
                                    const SpectralSampleData* slotA,
                                    const SpectralSampleData* slotB) noexcept {
    const float fs = static_cast<float>(mSampleRate);
    const float nyqStart = fs * 0.44f;
    const float nyqEnd   = fs * 0.485f;
    const float invFs    = 1.0f / fs;

    // 1. Fast Signed Exponential Pitch Sweep (positive = kick/snare drop, negative = Minnaert bubble chirp UP!)
    float pitchMult = 1.0f;
    if (std::abs(v.pitchDropSemi) > 0.005f) {
        pitchMult = std::exp(v.pitchDropSemi * kLn2Over12);
        v.pitchDropSemi = flushDenormal(v.pitchDropSemi * v.pitchDropCoeff);
    } else {
        v.pitchDropSemi = 0.0f;
    }
    const float instBaseHz = v.baseFreqHz * pitchMult;

    // 2. 16-Partial Harmonic-to-Modal Additive Body
    float bodyL = 0.0f;
    float bodyR = 0.0f;
    float maxModeEnv = 0.0f;

    for (size_t k = 0; k < kNumPercPartials; ++k) {
        const float env = v.modeEnv[k];
        if (env <= 1.0e-5f) {
            v.modeEnv[k] = 0.0f;
            continue;
        }
        maxModeEnv = std::max(maxModeEnv, env);

        const float freqHz = instBaseHz * v.modeRatio[k];
        if (freqHz < nyqEnd) {
            float nyqGuard = 1.0f;
            if (freqHz > nyqStart) {
                nyqGuard = smoothstep(nyqEnd, nyqStart, freqHz);
            }

            const float s = AlignedSinLut::sinNormUnit(v.modePhase[k]) * env * nyqGuard;
            bodyL += s * v.modeAmpL[k];
            bodyR += s * v.modeAmpR[k];

            float nextPhase = v.modePhase[k] + freqHz * invFs;
            nextPhase -= std::floor(nextPhase);
            v.modePhase[k] = nextPhase;
        }

        v.modeEnv[k] = flushDenormal(env * v.modeDecay[k]);
    }

    bodyL *= v.bodyGain;
    bodyR *= v.bodyGain;

    // 3. Exciter Layer A: Sub-stepped Hunt-Crossley Non-Linear Impact Pulse
    float hcOut = 0.0f;
    if (v.hcInContact) {
        constexpr float kHammerMass = 0.008f;
        const int subSteps = (fs < 80000.0f) ? 2 : 1;
        const float dt = invFs / static_cast<float>(subSteps);

        float forceAccum = 0.0f;
        for (int s = 0; s < subSteps; ++s) {
            const float xNext = v.hcPos + v.hcVel * dt + 0.5f * v.hcAcc * dt * dt;
            if (isFinite(xNext) && xNext > 0.0f && xNext < 0.05f) {
                const float xDot = (xNext - v.hcPos) / dt;
                const float xPow = std::pow(xNext, v.hcExponent);
                const float fNext = std::max(0.0f, v.hcStiffness * xPow + v.hcDamping * xPow * xDot);
                const float aNext = -fNext / kHammerMass;
                v.hcVel += 0.5f * (v.hcAcc + aNext) * dt;
                v.hcPos = xNext;
                v.hcAcc = aNext;
                forceAccum += fNext;
            } else {
                v.hcInContact = false;
                v.hcPos = 0.0f;
                v.hcVel = 0.0f;
                v.hcAcc = 0.0f;
                break;
            }
        }

        if (++v.hcSampleCount >= v.hcMaxSamples) {
            v.hcInContact = false;
        }

        const float avgForce = forceAccum / static_cast<float>(subSteps);
        hcOut = std::tanh(avgForce * v.hcNormScale) * v.hcGain;
    }

    // 4. Exciter Layer B: Stereo Filtered Noise / Multi-Tap Clap Burst
    if (v.clapTapCount > 0 && v.clapNextTap < v.clapTapCount) {
        if (v.clapSamplePos >= v.clapTapOffsets[static_cast<size_t>(v.clapNextTap)]) {
            if (v.clapNextTap == v.clapTapCount - 1) {
                v.noiseEnv = v.clapTailLevel;
                v.clapBurstEnv = v.clapTailLevel * 0.90f;
            } else {
                v.clapBurstEnv = v.clapTailLevel * (0.68f + 0.08f * static_cast<float>(v.clapNextTap));
            }
            ++v.clapNextTap;
        }
        ++v.clapSamplePos;
    }

    float noiseL = 0.0f;
    float noiseR = 0.0f;
    const float totalNoiseEnv = v.noiseEnv + v.clapBurstEnv;
    if (totalNoiseEnv > 1.0e-5f) {
        const float rawL = mPrng.nextSignedFloat();
        const float rawR = mPrng.nextSignedFloat();
        float lpL = 0.0f, bpL = 0.0f, hpL = 0.0f;
        float lpR = 0.0f, bpR = 0.0f, hpR = 0.0f;
        v.noiseSvfL.process(rawL, lpL, bpL, hpL);
        v.noiseSvfR.process(rawR, lpR, bpR, hpR);
        noiseL = (v.noiseLpWeight * lpL + v.noiseBpWeight * bpL + v.noiseHpWeight * hpL) * totalNoiseEnv;
        noiseR = (v.noiseLpWeight * lpR + v.noiseBpWeight * bpR + v.noiseHpWeight * hpR) * totalNoiseEnv;

        v.noiseEnv     = flushDenormal(v.noiseEnv * v.noiseDecay);
        v.clapBurstEnv = flushDenormal(v.clapBurstEnv * v.clapBurstDecay);
    } else {
        v.noiseEnv = 0.0f;
        v.clapBurstEnv = 0.0f;
    }

    // 5. Exciter Layer C: Sample Slot A/B Extracted Attack Transient Playback
    float transL = 0.0f;
    float transR = 0.0f;
    if (v.transientActive) {
        const bool hasA = (slotA != nullptr && slotA->valid && slotA->transientLength > 1);
        const bool hasB = (slotB != nullptr && slotB->valid && slotB->transientLength > 1);

        if (hasA || hasB) {
            const float aL = hasA ? readTransientLinear(slotA->transientL, slotA->transientLength, v.transientPos) : 0.0f;
            const float aR = hasA ? readTransientLinear(slotA->transientR, slotA->transientLength, v.transientPos) : 0.0f;
            const float bL = hasB ? readTransientLinear(slotB->transientL, slotB->transientLength, v.transientPos) : 0.0f;
            const float bR = hasB ? readTransientLinear(slotB->transientR, slotB->transientLength, v.transientPos) : 0.0f;

            float mixL = 0.0f;
            float mixR = 0.0f;
            if (hasA && hasB) {
                mixL = linearInterpolate(aL, bL, v.transientMorph);
                mixR = linearInterpolate(aR, bR, v.transientMorph);
            } else if (hasA) {
                mixL = aL;
                mixR = aR;
            } else {
                mixL = bL;
                mixR = bR;
            }

            transL = mixL * v.transientMix * v.voiceLevel;
            transR = mixR * v.transientMix * v.voiceLevel;

            v.transientPos += v.transientInc;
            const int maxLen = std::max(hasA ? slotA->transientLength : 0, hasB ? slotB->transientLength : 0);
            if (v.transientPos >= static_cast<float>(maxLen - 1)) {
                v.transientActive = false;
            }
        } else {
            v.transientActive = false;
        }
    }

    // 5b. Exciter Layer D: Multi-Grain Stereo Foley Exciter (0 heap allocs)
    if (v.grainCount > 0 && v.grainNextIdx < v.grainCount) {
        while (v.grainNextIdx < v.grainCount
               && v.grainSamplePos >= v.grainOffsets[static_cast<size_t>(v.grainNextIdx)]) {
            const size_t gi = static_cast<size_t>(v.grainNextIdx);
            const float g = v.grainGains[gi];
            v.grainEnvL += g * v.grainPanL[gi];
            v.grainEnvR += g * v.grainPanR[gi];
            ++v.grainNextIdx;
        }
        ++v.grainSamplePos;
    }

    float grainL = 0.0f;
    float grainR = 0.0f;
    const float grainEnvMax = std::max(std::abs(v.grainEnvL), std::abs(v.grainEnvR));
    if (grainEnvMax > 1.0e-5f) {
        // Strictly zero-mean bipolar stochastic grain excitation (eliminates 200 Hz DC buzzer)
        const float exciteL = mPrng.nextSignedFloat() * v.grainEnvL;
        const float exciteR = mPrng.nextSignedFloat() * v.grainEnvR;

        v.grainLpStateL = flushDenormal(v.grainLpStateL + v.grainLpCoeff * (exciteL - v.grainLpStateL));
        v.grainLpStateR = flushDenormal(v.grainLpStateR + v.grainLpCoeff * (exciteR - v.grainLpStateR));
        const float hpL = exciteL - v.grainHpPrevL;
        const float hpR = exciteR - v.grainHpPrevR;
        v.grainHpPrevL = flushDenormal(exciteL);
        v.grainHpPrevR = flushDenormal(exciteR);

        grainL = linearInterpolate(hpL, v.grainLpStateL, v.grainToneMix);
        grainR = linearInterpolate(hpR, v.grainLpStateR, v.grainToneMix);

        v.grainEnvL = flushDenormal(v.grainEnvL * v.grainDecay);
        v.grainEnvR = flushDenormal(v.grainEnvR * v.grainDecay);
    } else {
        v.grainEnvL = 0.0f;
        v.grainEnvR = 0.0f;
    }

    // 6. Sum Body + Exciters -> Per-Voice Tone TPT SVF -> Per-Voice Saturation -> Voice Pan
    float sumL = bodyL + hcOut + noiseL + transL + grainL;
    float sumR = bodyR + hcOut + noiseR + transR + grainR;

    float lpL = 0.0f, bpL = 0.0f, hpL = 0.0f;
    float lpR = 0.0f, bpR = 0.0f, hpR = 0.0f;
    v.toneSvfL.process(sumL, lpL, bpL, hpL);
    v.toneSvfR.process(sumR, lpR, bpR, hpR);

    float filtL = v.toneLpWeight * lpL + v.toneBpWeight * bpL + v.toneHpWeight * hpL;
    float filtR = v.toneLpWeight * lpR + v.toneBpWeight * bpR + v.toneHpWeight * hpR;

    filtL = softSaturate(filtL, v.voiceDrive) * v.voicePanL;
    filtR = softSaturate(filtR, v.voiceDrive) * v.voicePanR;

    // Apply micro attack ramp + voice-stealing declick residual
    if (v.attackRamp < 1.0f) {
        v.attackRamp = std::min(1.0f, v.attackRamp + v.attackInc);
        filtL *= v.attackRamp;
        filtR *= v.attackRamp;
    }

    const float finalL = flushDenormal(filtL + v.declickL);
    const float finalR = flushDenormal(filtR + v.declickR);
    v.declickL = flushDenormal(v.declickL * v.declickCoeff);
    v.declickR = flushDenormal(v.declickR * v.declickCoeff);
    v.lastOutL = finalL;
    v.lastOutR = finalR;

    outL = finalL;
    outR = finalR;

    // Deactivate voice cleanly once all sound sources have decayed below -100 dB
    const bool clapPending  = (v.clapTapCount > 0 && v.clapNextTap < v.clapTapCount);
    const bool grainPending = (v.grainCount > 0 && v.grainNextIdx < v.grainCount);
    if (maxModeEnv <= 1.0e-5f
        && totalNoiseEnv <= 1.0e-5f
        && grainEnvMax <= 1.0e-5f
        && !v.hcInContact
        && !v.transientActive
        && !clapPending
        && !grainPending
        && std::abs(v.declickL) <= 1.0e-5f
        && std::abs(v.declickR) <= 1.0e-5f) {
        v.active = false;
    }
}

void PercEngine::processRoomSlap(float inL, float inR, float roomMix, float& outL, float& outR) noexcept {
    // High-pass input to room so kick sub stays tight, mono, and phase-clean
    const float hpL = mRoomInHpL.process(inL);
    const float hpR = mRoomInHpR.process(inR);

    std::array<float, kRoomTaps> taps {};
    for (size_t i = 0; i < kRoomTaps; ++i) {
        taps[i] = mRoomDampLp[i].process(mRoomDelays[i].readLinear(mRoomDelaySamples[i]));
    }

    // 4x4 Householder orthogonal feedback matrix (spectral radius == fb < 1 -> guaranteed stable)
    constexpr float kFb = 0.42f;
    const float tapSum = taps[0] + taps[1] + taps[2] + taps[3];
    const float householder = 0.5f * tapSum;

    const std::array<float, kRoomTaps> inj {{ hpL, hpR, hpL * 0.7f - hpR * 0.3f, hpR * 0.7f - hpL * 0.3f }};
    for (size_t i = 0; i < kRoomTaps; ++i) {
        const float fbVal = (taps[i] - householder) * kFb + inj[i] * 0.65f;
        mRoomDelays[i].write(flushDenormal(fbVal));
    }

    const float wetL = (taps[0] - taps[2]) * 0.65f;
    const float wetR = (taps[1] - taps[3]) * 0.65f;
    const float wetGain = roomMix * 0.55f;

    outL = inL + wetL * wetGain;
    outR = inR + wetR * wetGain;
}

void PercEngine::processBlock(float* outL,
                              float* outR,
                              float* kickEnvOut,
                              int numSamples,
                              const Hx64Parameters& params,
                              const SpectralSampleData* slotA,
                              const SpectralSampleData* slotB) noexcept {
    if (outL == nullptr || outR == nullptr || numSamples <= 0) {
        return;
    }

    mCachedParams = params;

    // Bind any newly triggered voices using the fresh block parameters & sample slots
    for (auto& voice : mVoices) {
        if (voice.active && voice.needsParamBind) {
            bindVoice(voice, params, slotA, slotB);
        }
    }

    mLaneGainSmoother[0].setTarget(safeClamp(params.kickLevel,       0.0f, 1.5f, 0.90f));
    mLaneGainSmoother[1].setTarget(safeClamp(params.snareLevel,      0.0f, 1.5f, 0.80f));
    mLaneGainSmoother[2].setTarget(safeClamp(params.hatLevel,        0.0f, 1.5f, 0.65f));
    mLaneGainSmoother[3].setTarget(safeClamp(params.foleyLevel,      0.0f, 1.5f, 0.70f));
    mMasterGainSmoother.setTarget(safeClamp(params.percMasterLevel,  0.0f, 1.5f, 0.80f));
    mGrimeDriveSmoother.setTarget(safeClamp(params.percGrimeDrive,   0.0f, 1.0f, 0.20f));
    mRoomMixSmoother.setTarget(safeClamp(params.percRoomMix,         0.0f, 1.0f, 0.15f));

    const float kickRelTau = std::clamp(safeClamp(params.kickDecay, 0.05f, 1.5f, 0.32f) * 0.62f, 0.035f, 0.24f);
    const float kickRelCoeff = std::exp(-1.0f / (static_cast<float>(mSampleRate) * kickRelTau));

    for (int i = 0; i < numSamples; ++i) {
        std::array<float, kNumPercLanes> laneL {};
        std::array<float, kNumPercLanes> laneR {};

        for (auto& voice : mVoices) {
            if (!voice.active) {
                continue;
            }
            float vL = 0.0f;
            float vR = 0.0f;
            processVoiceSample(voice, vL, vR, slotA, slotB);
            const size_t lIdx = static_cast<size_t>(voice.lane);
            laneL[lIdx] += vL;
            laneR[lIdx] += vR;
        }

        // Close-Mic Stereo Micro-Early-Reflections on Lane 3 Foley (3.1 ms L / 5.7 ms R, ~22% wet)
        {
            const float dryFL = laneL[3];
            const float dryFR = laneR[3];
            const float tapL  = mFoleyErDampL.process(mFoleyErDelayL.readLinear(mFoleyErSamplesL));
            const float tapR  = mFoleyErDampR.process(mFoleyErDelayR.readLinear(mFoleyErSamplesR));
            mFoleyErDelayL.write(flushDenormal(dryFL));
            mFoleyErDelayR.write(flushDenormal(dryFR));
            const float erL = tapL * 0.78f + tapR * 0.22f;
            const float erR = tapR * 0.78f + tapL * 0.22f;
            laneL[3] = flushDenormal(dryFL + erL * 0.22f);
            laneR[3] = flushDenormal(dryFR + erR * 0.22f);
        }

        // Apply per-lane smoothed levels and track pad activity telemetry
        float busL = 0.0f;
        float busR = 0.0f;
        for (size_t l = 0; l < kNumPercLanes; ++l) {
            const float g = mLaneGainSmoother[l].next();
            const float sL = laneL[l] * g;
            const float sR = laneR[l] * g;
            busL += sL;
            busR += sR;

            const float peak = std::max(std::abs(sL), std::abs(sR));
            mLaneActivity[l] = flushDenormal(std::max(peak, mLaneActivity[l] * mActivityDecayCoeff));
            mLaneActivity[l] = std::min(1.0f, mLaneActivity[l]);
        }

        // Clean Kick -> Bass Sidechain Envelope [0..1]
        const float kickInstant = std::clamp(std::max(std::abs(laneL[0]), std::abs(laneR[0])), 0.0f, 1.0f);
        if (mKickHoldSamples > 0) {
            --mKickHoldSamples;
            mKickEnv += mKickAttCoeff * (mKickEnvTarget - mKickEnv);
        } else {
            mKickEnvTarget = 0.0f;
            mKickEnv = std::max(kickInstant * 0.90f, mKickEnv * kickRelCoeff);
        }
        mKickEnv = flushDenormal(std::clamp(mKickEnv, 0.0f, 1.0f));
        if (kickEnvOut != nullptr) {
            kickEnvOut[i] = mKickEnv;
        }

        // Master Perc Bus Level
        const float masterGain = mMasterGainSmoother.next();
        busL *= masterGain;
        busR *= masterGain;

        // Perc Bus Finishing 1: Parallel Transient-Smash + Asymmetric Soft-Clip (percGrimeDrive)
        const float grime = mGrimeDriveSmoother.next();
        const float busAbs = 0.5f * (std::abs(busL) + std::abs(busR));
        mBusFastEnv = flushDenormal(mBusFastEnv + mBusFastCoeff * (busAbs - mBusFastEnv));
        mBusSlowEnv = flushDenormal(mBusSlowEnv + mBusSlowCoeff * (busAbs - mBusSlowEnv));

        // Track post-ceiling clean reference power for loudness-neutral stereo RMS matching
        const float refL = softCeiling(isFinite(busL) ? busL : 0.0f);
        const float refR = softCeiling(isFinite(busR) ? busR : 0.0f);
        const float dryPwr = 0.5f * (refL * refL + refR * refR);
        mBusDryRmsSq = flushDenormal(mBusDryRmsSq + mBusRmsCoeff * (dryPwr - mBusDryRmsSq));

        if (grime > 1.0e-4f) {
            const float transBoost = std::clamp((mBusFastEnv - mBusSlowEnv) * 4.0f, 0.0f, 1.5f);
            const float drive = 1.0f + grime * (5.2f + 3.8f * transBoost);
            const float invTanh = 1.0f / std::tanh(drive);
            const float bias = 0.05f * grime;
            const float dcComp = std::tanh(bias * drive) * invTanh;

            // Analytical pre-scale brings hit-1 transient near unity; stereo-linked RMS
            // auto-gain then locks wet bus loudness cleanly to the dry bus across both
            // quiet minimal kits and hot club beats without pumping during gaps.
            const float preScale = 1.0f / (1.0f + 0.50f * grime);
            const float satL = (std::tanh((busL + bias) * drive) * invTanh - dcComp) * preScale;
            const float satR = (std::tanh((busR + bias) * drive) * invTanh - dcComp) * preScale;

            const float wetMix = 0.85f * grime;
            const float uncompL = busL * (1.0f - wetMix) + satL * wetMix;
            const float uncompR = busR * (1.0f - wetMix) + satR * wetMix;

            const float wetPwr = 0.5f * (uncompL * uncompL + uncompR * uncompR);
            mBusWetRmsSq = flushDenormal(mBusWetRmsSq + mBusRmsCoeff * (wetPwr - mBusWetRmsSq));

            if (mBusDryRmsSq > 1.0e-6f && mBusWetRmsSq > 1.0e-6f) {
                const float ratio = std::sqrt((mBusDryRmsSq + 1.0e-7f) / (mBusWetRmsSq + 1.0e-7f));
                const float engage = std::min(1.0f, grime * 6.0f);
                const float targetGain = std::clamp(1.0f + engage * (ratio - 1.0f), 0.25f, 1.85f);
                mBusAutoGain = flushDenormal(mBusAutoGain + mBusAutoGainCoeff * (targetGain - mBusAutoGain));
            }

            busL = uncompL * mBusAutoGain;
            busR = uncompR * mBusAutoGain;
        } else {
            mBusWetRmsSq = mBusDryRmsSq;
            mBusAutoGain = flushDenormal(mBusAutoGain + mBusAutoGainCoeff * (1.0f - mBusAutoGain));
        }

        // Perc Bus Finishing 2: Tight Metallic / Short Stereo Room Slap (percRoomMix)
        const float roomMix = mRoomMixSmoother.next();
        if (roomMix > 1.0e-4f) {
            float roomL = 0.0f;
            float roomR = 0.0f;
            processRoomSlap(busL, busR, roomMix, roomL, roomR);
            busL = roomL;
            busR = roomR;
        } else {
            // Keep room delay lines silently flushed while bypassed
            float dummyL = 0.0f;
            float dummyR = 0.0f;
            processRoomSlap(0.0f, 0.0f, 0.0f, dummyL, dummyR);
        }

        // Strict finite & peak headroom protection
        outL[i] = flushDenormal(softCeiling(isFinite(busL) ? busL : 0.0f));
        outR[i] = flushDenormal(softCeiling(isFinite(busR) ? busR : 0.0f));
    }
}

int PercEngine::getActiveVoiceCount() const noexcept {
    int count = 0;
    for (const auto& v : mVoices) {
        if (v.active) {
            ++count;
        }
    }
    return count;
}

} // namespace braun::hx64
