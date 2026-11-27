#include "Hx64Engine.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <new>

namespace braun::hx64 {

namespace {

inline RateDivision sanitizeRateDivIndex(int idx, RateDivision fallback) noexcept {
    if (idx < 0 || idx >= kNumRateDivisions) {
        return fallback;
    }
    return static_cast<RateDivision>(idx);
}

inline void applyWobbleDest(WobbleDest dest,
                            float wobbleVal01,
                            float depth01,
                            bool isOneShot,
                            const Hx64Parameters& eff,
                            BassModInputs& mod,
                            float& zdfCutoffModOct) noexcept {
    const float v = safeClamp(wobbleVal01, 0.0f, 1.0f, 0.0f);
    const float d = safeClamp(depth01, 0.0f, 1.0f, 0.0f);
    if (d <= 1.0e-5f) {
        return;
    }

    switch (dest) {
        case WobbleDest::SpecCutoff: {
            if (isOneShot) {
                // 1-shot pluck opens up from base cutoff and settles back down cleanly
                mod.specCutoffOffsetOct += v * d * 4.8f;
            } else {
                // Looping wobble sweeps both below (deep sub closure) and above base cutoff
                mod.specCutoffOffsetOct += (v - 0.35f) * d * 5.2f;
            }
            break;
        }
        case WobbleDest::FormantVowel: {
            const float baseV = safeClamp(eff.formantVowel, 0.0f, 1.0f, 0.0f);
            mod.formantVowelOffset += isOneShot ? (v * d * 0.85f) : ((v - baseV) * d);
            break;
        }
        case WobbleDest::MorphAB: {
            const float baseM = safeClamp(eff.morphAb, 0.0f, 1.0f, 0.0f);
            mod.morphAbOffset += isOneShot ? (v * d) : ((v - baseM) * d);
            break;
        }
        case WobbleDest::FramePos: {
            const float baseF = safeClamp(eff.framePosition, 0.0f, 1.0f, 0.0f);
            mod.framePosOffset += isOneShot ? (v * d) : ((v - baseF) * d);
            break;
        }
        case WobbleDest::SpectralFm: {
            const float baseFm = safeClamp(eff.spectralFmDepth, 0.0f, 1.0f, 0.0f);
            mod.spectralFmOffset += isOneShot ? (v * d) : ((v - baseFm) * d);
            break;
        }
        case WobbleDest::ZdfCutoff: {
            if (isOneShot) {
                zdfCutoffModOct += v * d * 4.5f;
            } else {
                zdfCutoffModOct += (v - 0.40f) * d * 4.8f;
            }
            break;
        }
        case WobbleDest::ModalWarp: {
            const float baseW = safeClamp(eff.modalWarp, 0.0f, 1.0f, 0.0f);
            mod.modalWarpOffset += isOneShot ? (v * d) : ((v - baseW) * d);
            break;
        }
        case WobbleDest::BassLevel: {
            mod.bassLevelScale *= (1.0f - d) + d * v;
            break;
        }
        default:
            break;
    }
}

[[nodiscard]] inline float computeSpecCutoffWobbleOct(WobbleDest dest,
                                                      float wobbleVal01,
                                                      float depth01,
                                                      bool isOneShot) noexcept {
    if (dest != WobbleDest::SpecCutoff) {
        return 0.0f;
    }
    const float v = safeClamp(wobbleVal01, 0.0f, 1.0f, 0.0f);
    const float d = safeClamp(depth01, 0.0f, 1.0f, 0.0f);
    if (d <= 1.0e-5f) {
        return 0.0f;
    }
    return isOneShot ? (v * d * 4.8f) : ((v - 0.35f) * d * 5.2f);
}

// Automatically bridges Wobble 1/2 targeting SpecCutoff into the downstream ZDF filter
// when RAW sample playback is active and routed through FX (bit-identical no-op when rawBlend == 0).
inline void applyRawWobbleZdfBridge(Hx64Parameters& busFxEff,
                                    const RawSampleConfig& rawCfg,
                                    bool anyRawValid,
                                    const WobbleMseg& wob1,
                                    const WobbleMseg& wob2,
                                    float wob1Val,
                                    float wob2Val,
                                    float& ioZdfCutoffModOct) noexcept {
    const float rawActiveBlend = (anyRawValid && rawCfg.fxSend > 0.02f)
        ? safeClamp(rawCfg.rawBlend, 0.0f, 1.0f, 0.0f)
        : 0.0f;
    if (rawActiveBlend <= 0.02f) {
        return;
    }

    const bool wob1Spec = (busFxEff.wobble1Dest == WobbleDest::SpecCutoff
                           && safeClamp(busFxEff.wobble1Depth, 0.0f, 1.0f, 0.0f) > 1.0e-5f);
    const bool wob2Spec = (busFxEff.wobble2Dest == WobbleDest::SpecCutoff
                           && safeClamp(busFxEff.wobble2Depth, 0.0f, 1.0f, 0.0f) > 1.0e-5f);
    if (!wob1Spec && !wob2Spec) {
        return;
    }

    const float bridgedOct =
        computeSpecCutoffWobbleOct(busFxEff.wobble1Dest, wob1Val, busFxEff.wobble1Depth, wob1.isOneShot())
      + computeSpecCutoffWobbleOct(busFxEff.wobble2Dest, wob2Val, busFxEff.wobble2Depth, wob2.isOneShot());

    ioZdfCutoffModOct = safeClamp(ioZdfCutoffModOct + bridgedOct * rawActiveBlend, -8.0f, 8.0f, 0.0f);

    if (rawActiveBlend > 0.05f) {
        if (busFxEff.zdfCutoff > 3800.0f) {
            const float targetZdf = std::clamp(busFxEff.specCutoff * 1.6f, 320.0f, 3200.0f);
            busFxEff.zdfCutoff = linearInterpolate(busFxEff.zdfCutoff, targetZdf, rawActiveBlend);
        }
        busFxEff.zdfResonance = std::max(busFxEff.zdfResonance, 0.36f * rawActiveBlend);
    }
}

} // namespace

Hx64Engine::Hx64Engine() {
    // Initialize triple-buffer mirrors to clean defaults matching preset 0
    const auto& initPreset = getFactoryPreset(0);
    mParams = initPreset.params;
    mBassEngine.setVoiceAndChordMode(mParams.bassVoiceMode, mParams.bassChordMode);

    MsegCurveData c1 = WobbleMseg::makePresetCurve(mParams.wobble1Shape);
    c1.oneShot = initPreset.wobble1OneShot;
    MsegCurveData c2 = WobbleMseg::makePresetCurve(mParams.wobble2Shape);
    c2.oneShot = initPreset.wobble2OneShot;

    mPendingMseg[0].resetAll(c1);
    mPendingMseg[1].resetAll(c2);
    mWobble1.setCurve(c1);
    mWobble2.setCurve(c2);
    mLastWobbleShape[0] = mParams.wobble1Shape;
    mLastWobbleShape[1] = mParams.wobble2Shape;
    mLastParamRateDiv[0] = mParams.wobble1RateDiv;
    mLastParamRateDiv[1] = mParams.wobble2RateDiv;

    mSequencer.clearPattern(1);
    mPendingPattern.resetAll(mSequencer.getPattern());

    const auto unityMask = detail::makeUnityPartialMask();
    mCustomPartialMask = unityMask;
    mPendingPartialMask.resetAll(unityMask);

    const RawSampleConfig defaultRawCfg {};
    mRawSampleConfig = defaultRawCfg;
    mPendingRawConfig.resetAll(defaultRawCfg);

    for (size_t s = 0; s < kNumBassSlots; ++s) {
        mSlotFx[s] = std::make_unique<GrimeFxChain>();
        mSlotWobble1[s].setCurve(c1);
        mSlotWobble2[s].setCurve(c2);
        mSlotFxTailSamples[s] = 0;
    }
    {
        auto emptyCap = std::make_unique<CapturedSlotBankPayload>();
        mPendingCapturedPatches.resetAll(*emptyCap);
    }
    mCapturedActiveMask.fill(false);
    mCapturedRevs.fill(0u);
    syncBassSlotModes();

    VisualizerFrame emptyVis {};
    mVisualizerBuffer.resetAll(emptyVis);
}

void Hx64Engine::prepare(double sampleRate, int maxBlockSize) {
    mSampleRate = (isFinite(sampleRate) && sampleRate >= 8000.0 && sampleRate <= 384000.0)
        ? sampleRate
        : 48000.0;
    mMaxBlockSize = std::clamp(maxBlockSize, 16, static_cast<int>(kMaxBlockSize));

    mBassEngine.prepare(mSampleRate, mMaxBlockSize);
    mPercEngine.prepare(mSampleRate, mMaxBlockSize);
    mWobble1.prepare(mSampleRate);
    mWobble2.prepare(mSampleRate);
    mLorenz.prepare(mSampleRate);
    mSequencer.prepare(mSampleRate);
    mGrimeFx.prepare(mSampleRate, mMaxBlockSize);
    for (size_t s = 0; s < kNumBassSlots; ++s) {
        if (mSlotFx[s] != nullptr) {
            mSlotFx[s]->prepare(mSampleRate, mMaxBlockSize);
        }
        mSlotWobble1[s].prepare(mSampleRate);
        mSlotWobble2[s].prepare(mSampleRate);
    }

    reset();
}

void Hx64Engine::reset() noexcept {
    mBassEngine.reset();
    mBassEngine.setVoiceAndChordMode(mParams.bassVoiceMode, mParams.bassChordMode);
    syncBassSlotModes();
    mPercEngine.reset();
    mWobble1.reset();
    mWobble2.reset();
    mLorenz.reset();
    mSequencer.reset();
    mGrimeFx.reset();
    for (size_t s = 0; s < kNumBassSlots; ++s) {
        if (mSlotFx[s] != nullptr) {
            mSlotFx[s]->reset();
        }
        mSlotWobble1[s].reset();
        mSlotWobble2[s].reset();
        mSlotFxTailSamples[s] = 0;
    }

    mQueueWriteHead.store(0, std::memory_order_release);
    mQueueReadHead.store(0, std::memory_order_release);

    mRateOverrideActive = { false, false };
    mSeqRateLock = -1;
    mSlotSeqRateLock.fill(-1);
    mWasSeqPlaying = false;
    mSeqStartBarMirror.store(mSequencer.getStartBar(), std::memory_order_release);
    mSeqLoopBarMirror.store(mSequencer.isLoopSingleBar(), std::memory_order_release);

    mScopeRingL.fill(0.0f);
    mScopeRingR.fill(0.0f);
    mScopeWritePos = 0;
    mOutputRmsL    = 0.0f;
    mOutputRmsR    = 0.0f;

    VisualizerFrame emptyVis {};
    mVisualizerBuffer.publishWaitFree(emptyVis);
}

void Hx64Engine::setParameters(const Hx64Parameters& params) noexcept {
    mParams = params;
    mBassEngine.setVoiceAndChordMode(mParams.bassVoiceMode, mParams.bassChordMode);
    syncBassSlotModes();
}

void Hx64Engine::flushPendingEventsAndControl() noexcept {
    syncPendingControlState();
    mBassEngine.setVoiceAndChordMode(mParams.bassVoiceMode, mParams.bassChordMode);
    syncBassSlotModes();
    drainEventQueue();
}

bool Hx64Engine::enqueueEvent(const EngineEvent& ev) noexcept {
    const size_t write = mQueueWriteHead.load(std::memory_order_relaxed);
    const size_t next  = (write + 1u) & kEventQueueMask;
    if (next == mQueueReadHead.load(std::memory_order_acquire)) {
        return false; // Queue full
    }
    mEventQueue[write] = ev;
    mQueueWriteHead.store(next, std::memory_order_release);
    return true;
}

bool Hx64Engine::enqueueNoteOn(int midi, float vel, bool legatoGlide) noexcept {
    EngineEvent ev {};
    ev.type   = EngineEvent::Type::NoteOn;
    ev.intA   = std::clamp(midi, 0, 127);
    ev.intB   = legatoGlide ? 1 : 0;
    ev.floatA = safeClamp(vel, 0.0f, 1.0f, 0.85f);
    return enqueueEvent(ev);
}

bool Hx64Engine::enqueueNoteOff(int midi) noexcept {
    EngineEvent ev {};
    ev.type = EngineEvent::Type::NoteOff;
    ev.intA = std::clamp(midi, 0, 127);
    return enqueueEvent(ev);
}

bool Hx64Engine::enqueueAllNotesOff() noexcept {
    EngineEvent ev {};
    ev.type = EngineEvent::Type::AllNotesOff;
    return enqueueEvent(ev);
}

bool Hx64Engine::enqueuePercTrigger(int lane,
                                    float vel,
                                    float pitchLock,
                                    float timbreLock,
                                    float morphLock) noexcept {
    EngineEvent ev {};
    ev.type   = EngineEvent::Type::PercTrigger;
    ev.intA   = std::clamp(lane, 0, static_cast<int>(kNumPercLanes) - 1);
    ev.floatA = safeClamp(vel, 0.0f, 1.0f, 0.90f);
    ev.floatB = safeClamp(pitchLock, -24.0f, 24.0f, 0.0f);
    ev.floatC = safeClamp(timbreLock, -1.0f, 1.0f, 0.0f);
    ev.floatD = isFinite(morphLock) ? ((morphLock < 0.0f) ? -1.0f : std::clamp(morphLock, 0.0f, 1.0f)) : -1.0f;
    return enqueueEvent(ev);
}

bool Hx64Engine::enqueuePitchBend(float semitones) noexcept {
    EngineEvent ev {};
    ev.type   = EngineEvent::Type::PitchBend;
    ev.floatA = safeClamp(semitones, -24.0f, 24.0f, 0.0f);
    return enqueueEvent(ev);
}

bool Hx64Engine::enqueueWobbleRateSwitch(int wobbleIdx, RateDivision rateDiv) noexcept {
    EngineEvent ev {};
    ev.type = EngineEvent::Type::WobbleRateSwitch;
    ev.intA = (wobbleIdx == 1) ? 1 : 0;
    ev.intB = static_cast<int>(rateDiv);
    return enqueueEvent(ev);
}

bool Hx64Engine::enqueueSeqSelectBar(int barIdx, bool seekIfPlaying) noexcept {
    const int clampedBar = std::clamp(barIdx, 0, static_cast<int>(kMaxSeqBars) - 1);
    mSeqStartBarMirror.store(clampedBar, std::memory_order_release);
    EngineEvent ev {};
    ev.type = EngineEvent::Type::SeqSelectBar;
    ev.intA = clampedBar;
    ev.intB = seekIfPlaying ? 1 : 0;
    return enqueueEvent(ev);
}

bool Hx64Engine::enqueueSeqLoopBar(bool enabled) noexcept {
    mSeqLoopBarMirror.store(enabled, std::memory_order_release);
    EngineEvent ev {};
    ev.type = EngineEvent::Type::SeqLoopBar;
    ev.intA = enabled ? 1 : 0;
    return enqueueEvent(ev);
}

void Hx64Engine::handleNoteOn(int midi, float vel, bool legatoGlide, int bassSlot) noexcept {
    mBassEngine.noteOn(midi, vel, legatoGlide, bassSlot);
    // Retrigger 1-shot MSEG envelopes cleanly on note-on (isolated per captured slot!)
    if (bassSlot >= 0 && bassSlot < static_cast<int>(kNumBassSlots)
        && mCapturedPatches[static_cast<size_t>(bassSlot)].active) {
        const size_t s = static_cast<size_t>(bassSlot);
        if (mSlotWobble1[s].isOneShot()) {
            mSlotWobble1[s].trigger();
        }
        if (mSlotWobble2[s].isOneShot()) {
            mSlotWobble2[s].trigger();
        }
        return;
    }
    if (mWobble1.isOneShot()) {
        mWobble1.trigger();
    }
    if (mWobble2.isOneShot()) {
        mWobble2.trigger();
    }
}

void Hx64Engine::handleNoteOff(int midi, int bassSlot) noexcept {
    mBassEngine.noteOff(midi, bassSlot);
}

void Hx64Engine::handleAllNotesOff() noexcept {
    mBassEngine.allNotesOff();
}

void Hx64Engine::handlePercTrigger(int lane,
                                   float vel,
                                   float pitchLock,
                                   float timbreLock,
                                   float morphLock) noexcept {
    mPercEngine.triggerLane(lane, vel, pitchLock, timbreLock, morphLock);
}

void Hx64Engine::handlePitchBend(float semitones) noexcept {
    mBassEngine.setPitchBend(semitones);
}

void Hx64Engine::handleWobbleRateSwitch(int wobbleIdx, RateDivision rateDiv) noexcept {
    const size_t idx = (wobbleIdx == 1) ? 1u : 0u;
    mRateOverride[idx] = rateDiv;
    mRateOverrideActive[idx] = true;
    if (idx == 0u) {
        mSeqRateLock = -1;
    }
}

void Hx64Engine::setMsegCurve(int wobbleIdx, const MsegCurveData& curve) noexcept {
    const size_t idx = (wobbleIdx == 1) ? 1u : 0u;
    mPendingMseg[idx].publish(WobbleMseg::sanitizeCurve(curve));
}

void Hx64Engine::setGroovePattern(const GroovePattern& pattern) noexcept {
    const int maxBar = std::max(0, std::clamp(pattern.numBars, 1, static_cast<int>(kMaxSeqBars)) - 1);
    const int curStart = mSeqStartBarMirror.load(std::memory_order_relaxed);
    if (curStart > maxBar) {
        mSeqStartBarMirror.store(maxBar, std::memory_order_release);
    }
    mPendingPattern.publish(pattern);
}

void Hx64Engine::clearGroovePattern(int numBars) noexcept {
    const int clampedBars = std::clamp(numBars, 1, static_cast<int>(kMaxSeqBars));
    const int maxBar = std::max(0, clampedBars - 1);
    const int curStart = mSeqStartBarMirror.load(std::memory_order_relaxed);
    if (curStart > maxBar) {
        mSeqStartBarMirror.store(maxBar, std::memory_order_release);
    }
    // Heap-allocate 115 KB GroovePattern cleanly (zero stack copy, non-RT only)
    const std::unique_ptr<GroovePattern> emptyPat(new (std::nothrow) GroovePattern());
    if (emptyPat != nullptr) {
        GrooveSequencer::initEmptyPattern(*emptyPat, clampedBars);
        mPendingPattern.publish(*emptyPat);
    }
}

void Hx64Engine::setPartialMask(const std::array<float, kNumBassPartials>& mask) noexcept {
    std::array<float, kNumBassPartials> clean {};
    for (size_t k = 0; k < kNumBassPartials; ++k) {
        clean[k] = safeClamp(mask[k], 0.0f, 2.0f, 1.0f);
    }
    mPendingPartialMask.publish(clean);
}

void Hx64Engine::applyFactoryPreset(size_t index, bool preserveTransport) noexcept {
    const PresetDefinition& preset = getFactoryPreset(index);
    const bool prevPower   = mParams.powerState;
    const bool prevPlaying = mParams.seqPlaying;

    mParams = preset.params;
    if (preserveTransport) {
        mParams.powerState = prevPower;
        mParams.seqPlaying = prevPlaying;
    }
    mBassEngine.setVoiceAndChordMode(mParams.bassVoiceMode, mParams.bassChordMode);
    syncBassSlotModes();

    MsegCurveData c1 = WobbleMseg::makePresetCurve(preset.params.wobble1Shape);
    c1.oneShot  = preset.wobble1OneShot;
    c1.isCustom = false;
    setMsegCurve(0, c1);

    MsegCurveData c2 = WobbleMseg::makePresetCurve(preset.params.wobble2Shape);
    c2.oneShot  = preset.wobble2OneShot;
    c2.isCustom = false;
    setMsegCurve(1, c2);

    // Patches are strictly sound patches only — NEVER overwrite GroovePattern or CapturedSlotPatches!
    setPartialMask(preset.params.partialMask);
    setRawSampleConfig(RawSampleConfig {});
}

void Hx64Engine::setRawSampleConfig(const RawSampleConfig& cfg) noexcept {
    RawSampleConfig clean {};
    clean.rawBlend    = safeClamp(cfg.rawBlend, 0.0f, 1.0f, 0.0f);
    const int modeIdx = static_cast<int>(cfg.combineMode);
    clean.combineMode = (modeIdx >= 0 && modeIdx < kNumSampleCombineModes)
        ? cfg.combineMode
        : SampleCombineMode::Crossfade;
    clean.fxSend      = safeClamp(cfg.fxSend, 0.0f, 1.0f, 1.0f);
    clean.loopEnabled = cfg.loopEnabled;
    clean.keyTrack    = cfg.keyTrack;
    clean.gainA       = safeClamp(cfg.gainA, 0.0f, 2.0f, 1.0f);
    clean.gainB       = safeClamp(cfg.gainB, 0.0f, 2.0f, 1.0f);
    clean.tuneA       = safeClamp(cfg.tuneA, -24.0f, 24.0f, 0.0f);
    clean.tuneB       = safeClamp(cfg.tuneB, -24.0f, 24.0f, 0.0f);
    clean.swapRoles   = cfg.swapRoles;
    clean.loopB       = cfg.loopB;
    clean.keyTrackB   = cfg.keyTrackB;
    clean.vocFocus    = safeClamp(cfg.vocFocus, 0.0f, 1.0f, 0.65f);
    clean.vocShift    = safeClamp(cfg.vocShift, -12.0f, 12.0f, 0.0f);
    clean.vocGrit     = safeClamp(cfg.vocGrit, 0.0f, 1.0f, 0.25f);
    mPendingRawConfig.publish(clean);
}

void Hx64Engine::setCapturedSlotPatch(int slot, const CapturedSlotPatch& patch) noexcept {
    if (slot < 0 || slot >= static_cast<int>(kNumBassSlots)) {
        return;
    }
    const size_t s = static_cast<size_t>(slot);
    mPendingCapturedPatches.modifyAndPublish([&](CapturedSlotBankPayload& payload) noexcept {
        CapturedSlotPatch& dst = payload.bank[s];
        dst = patch;
        dst.name[dst.name.size() - 1u] = '\0';
        dst.msegs[0] = WobbleMseg::sanitizeCurve(patch.msegs[0]);
        dst.msegs[1] = WobbleMseg::sanitizeCurve(patch.msegs[1]);

        dst.rawCfg.rawBlend = safeClamp(patch.rawCfg.rawBlend, 0.0f, 1.0f, 0.0f);
        const int modeIdx   = static_cast<int>(patch.rawCfg.combineMode);
        dst.rawCfg.combineMode = (modeIdx >= 0 && modeIdx < kNumSampleCombineModes)
            ? patch.rawCfg.combineMode
            : SampleCombineMode::Crossfade;
        dst.rawCfg.fxSend   = safeClamp(patch.rawCfg.fxSend, 0.0f, 1.0f, 1.0f);
        dst.rawCfg.gainA    = safeClamp(patch.rawCfg.gainA, 0.0f, 2.0f, 1.0f);
        dst.rawCfg.gainB    = safeClamp(patch.rawCfg.gainB, 0.0f, 2.0f, 1.0f);
        dst.rawCfg.tuneA    = safeClamp(patch.rawCfg.tuneA, -24.0f, 24.0f, 0.0f);
        dst.rawCfg.tuneB    = safeClamp(patch.rawCfg.tuneB, -24.0f, 24.0f, 0.0f);
        dst.rawCfg.vocFocus = safeClamp(patch.rawCfg.vocFocus, 0.0f, 1.0f, 0.65f);
        dst.rawCfg.vocShift = safeClamp(patch.rawCfg.vocShift, -12.0f, 12.0f, 0.0f);
        dst.rawCfg.vocGrit  = safeClamp(patch.rawCfg.vocGrit, 0.0f, 1.0f, 0.25f);
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            dst.params.partialMask[k] = safeClamp(patch.params.partialMask[k], 0.0f, 2.0f, 1.0f);
        }
        ++payload.revs[s];
    });
}

void Hx64Engine::clearCapturedSlotPatch(int slot) noexcept {
    if (slot < 0 || slot >= static_cast<int>(kNumBassSlots)) {
        return;
    }
    const size_t s = static_cast<size_t>(slot);
    mPendingCapturedPatches.modifyAndPublish([s](CapturedSlotBankPayload& payload) noexcept {
        payload.bank[s] = CapturedSlotPatch {};
        ++payload.revs[s];
    });
}

void Hx64Engine::clearAllCapturedSlotPatches() noexcept {
    mPendingCapturedPatches.modifyAndPublish([](CapturedSlotBankPayload& payload) noexcept {
        for (size_t s = 0; s < kNumBassSlots; ++s) {
            payload.bank[s] = CapturedSlotPatch {};
            ++payload.revs[s];
        }
    });
}

void Hx64Engine::copyCapturedSlotPatchesSnapshot(CapturedSlotPatchBank& out) const noexcept {
    // Non-RT mirror read via heap-safe copy (no large stack temp!)
    const std::unique_ptr<CapturedSlotBankPayload> tmp(new (std::nothrow) CapturedSlotBankPayload());
    if (tmp != nullptr) {
        mPendingCapturedPatches.copyMirror(*tmp);
        out = tmp->bank;
    }
}

RawSampleConfig Hx64Engine::getRawSampleConfigSnapshot() const noexcept {
    return mPendingRawConfig.readMirror();
}

MsegCurveData Hx64Engine::getMsegCurveSnapshot(int wobbleIdx) const noexcept {
    const size_t idx = (wobbleIdx == 1) ? 1u : 0u;
    return mPendingMseg[idx].readMirror();
}

GroovePattern Hx64Engine::getGroovePatternSnapshot() const noexcept {
    return mPendingPattern.readMirror();
}

void Hx64Engine::copyGroovePatternSnapshot(GroovePattern& out) const noexcept {
    mPendingPattern.copyMirror(out);
}

std::array<float, kNumBassPartials> Hx64Engine::getPartialMaskSnapshot() const noexcept {
    return mPendingPartialMask.readMirror();
}

void Hx64Engine::drainEventQueue() noexcept {
    size_t read = mQueueReadHead.load(std::memory_order_relaxed);
    const size_t write = mQueueWriteHead.load(std::memory_order_acquire);

    while (read != write) {
        const EngineEvent ev = mEventQueue[read];
        read = (read + 1u) & kEventQueueMask;

        switch (ev.type) {
            case EngineEvent::Type::NoteOn:
                handleNoteOn(ev.intA, ev.floatA, ev.intB != 0);
                break;
            case EngineEvent::Type::NoteOff:
                handleNoteOff(ev.intA);
                break;
            case EngineEvent::Type::AllNotesOff:
                handleAllNotesOff();
                break;
            case EngineEvent::Type::PercTrigger:
                handlePercTrigger(ev.intA, ev.floatA, ev.floatB, ev.floatC, ev.floatD);
                break;
            case EngineEvent::Type::PitchBend:
                handlePitchBend(ev.floatA);
                break;
            case EngineEvent::Type::WobbleRateSwitch:
                handleWobbleRateSwitch(ev.intA, sanitizeRateDivIndex(ev.intB, RateDivision::Div1_8));
                break;
            case EngineEvent::Type::SeqSelectBar:
                mSequencer.setStartBar(ev.intA, ev.intB != 0);
                mSeqStartBarMirror.store(mSequencer.getStartBar(), std::memory_order_release);
                break;
            case EngineEvent::Type::SeqLoopBar:
                mSequencer.setLoopSingleBar(ev.intA != 0);
                mSeqLoopBarMirror.store(mSequencer.isLoopSingleBar(), std::memory_order_release);
                break;
            default:
                break;
        }
    }

    mQueueReadHead.store(read, std::memory_order_release);
}

void Hx64Engine::syncBassSlotModes() noexcept {
    const auto& tones = mSequencer.getPattern().bassTones;
    std::array<BassVoiceMode, kNumBassSlots> voiceModes {};
    std::array<BassChordMode, kNumBassSlots> chordModes {};
    std::array<bool, kNumBassSlots>          useChordStack {};
    for (size_t s = 0; s < kNumBassSlots; ++s) {
        const bool captured = mCapturedPatches[s].active;
        voiceModes[s]    = captured ? mCapturedPatches[s].params.bassVoiceMode : mParams.bassVoiceMode;
        chordModes[s]    = captured ? mCapturedPatches[s].params.bassChordMode : mParams.bassChordMode;
        useChordStack[s] = (tones[s].spectrumOverride < 0);
    }
    mBassEngine.setSlotModes(voiceModes, chordModes, useChordStack);
}

void Hx64Engine::syncPendingControlState() noexcept {
    MsegCurveData pendingCurve {};
    if (mPendingMseg[0].consumeIfDirty(pendingCurve)) {
        mWobble1.setCurve(pendingCurve);
    }
    if (mPendingMseg[1].consumeIfDirty(pendingCurve)) {
        mWobble2.setCurve(pendingCurve);
    }

    bool slotModesDirty = false;
    if (const GroovePattern* pendingPat = mPendingPattern.acquireIfDirty()) {
        mSequencer.setPattern(*pendingPat);
        mSeqStartBarMirror.store(mSequencer.getStartBar(), std::memory_order_release);
        slotModesDirty = true;
    }

    std::array<float, kNumBassPartials> pendingMask {};
    if (mPendingPartialMask.consumeIfDirty(pendingMask)) {
        mCustomPartialMask = pendingMask;
        mUseCustomPartialMask = true;
    }

    RawSampleConfig pendingRawCfg {};
    if (mPendingRawConfig.consumeIfDirty(pendingRawCfg)) {
        mRawSampleConfig = pendingRawCfg;
    }

    if (const CapturedSlotBankPayload* pendingCap = mPendingCapturedPatches.acquireIfDirty()) {
        for (size_t s = 0; s < kNumBassSlots; ++s) {
            if (pendingCap->revs[s] != mCapturedRevs[s]) {
                const bool wasActive = mCapturedPatches[s].active;
                mCapturedPatches[s]    = pendingCap->bank[s];
                mCapturedRevs[s]       = pendingCap->revs[s];
                mCapturedActiveMask[s] = mCapturedPatches[s].active;
                slotModesDirty = true;

                if (mCapturedPatches[s].active) {
                    mSlotWobble1[s].setCurve(mCapturedPatches[s].msegs[0]);
                    mSlotWobble2[s].setCurve(mCapturedPatches[s].msegs[1]);
                    if (!wasActive) {
                        if (mSlotFx[s] != nullptr) {
                            mSlotFx[s]->reset();
                        }
                        mSlotFxTailSamples[s] = 0;
                    }
                } else {
                    mSlotFxTailSamples[s] = 0;
                    if (wasActive && mSlotFx[s] != nullptr) {
                        mSlotFx[s]->reset();
                    }
                }
            }
        }
    }

    if (slotModesDirty) {
        syncBassSlotModes();
    }
}

void Hx64Engine::routeModulationForWobbles(const Hx64Parameters& eff,
                                           const WobbleMseg& wob1,
                                           const WobbleMseg& wob2,
                                           float wob1Val,
                                           float wob2Val,
                                           BassModInputs& outBassMod,
                                           float& outZdfCutoffModOct) const noexcept {
    outBassMod = BassModInputs {};
    outZdfCutoffModOct = 0.0f;

    // 1. Wobble MSEG 1 & 2 routing
    applyWobbleDest(eff.wobble1Dest, wob1Val, eff.wobble1Depth, wob1.isOneShot(),
                    eff, outBassMod, outZdfCutoffModOct);
    applyWobbleDest(eff.wobble2Dest, wob2Val, eff.wobble2Depth, wob2.isOneShot(),
                    eff, outBassMod, outZdfCutoffModOct);

    // 2. 3D Chaotic Lorenz Attractor routing (read-only normalized chaos scaled by bus's own lorenzDepth)
    const float lDepth = safeClamp(eff.lorenzDepth, 0.0f, 1.0f, 0.20f);
    const float lx = mLorenz.getNormX() * lDepth; // [-depth, +depth]
    const float ly = mLorenz.getNormY() * lDepth; // [-depth, +depth]
    const float lz = mLorenz.getNormZ() * lDepth; // [0, +depth]

    switch (eff.lorenzDest) {
        case LorenzDest::MorphAndFrame:
            outBassMod.morphAbOffset  += lx * 0.50f;
            outBassMod.framePosOffset += ly * 0.45f;
            outBassMod.panOffset      += lx * 0.25f;
            break;

        case LorenzDest::FormantAndShift:
            outBassMod.formantVowelOffset += lx * 0.45f;
            outBassMod.formantShiftSemi   += ly * 8.0f;
            outBassMod.panOffset          += lx * 0.20f;
            break;

        case LorenzDest::ModalAndDetune:
            outBassMod.modalWarpOffset     += lz * 0.65f;
            outBassMod.partialDetuneOffset += std::abs(lx) * 0.45f;
            outBassMod.panOffset           += ly * 0.35f;
            break;

        case LorenzDest::SpecFmAndBlur:
            outBassMod.spectralFmOffset   += lz * 0.60f;
            outBassMod.spectralBlurOffset += std::abs(ly) * 0.55f;
            outBassMod.panOffset          += lx * 0.25f;
            break;

        case LorenzDest::CutoffAndRes:
            outBassMod.specCutoffOffsetOct += lx * 2.2f;
            outZdfCutoffModOct             += lx * 2.0f;
            outBassMod.specResOffset       += ly * 0.30f;
            break;

        default:
            break;
    }

    // Clamp final modulation ranges for rock-solid numerical bounds
    outBassMod.specCutoffOffsetOct = safeClamp(outBassMod.specCutoffOffsetOct, -8.0f, 8.0f, 0.0f);
    outBassMod.formantVowelOffset  = safeClamp(outBassMod.formantVowelOffset, -1.0f, 1.0f, 0.0f);
    outBassMod.formantShiftSemi    = safeClamp(outBassMod.formantShiftSemi, -12.0f, 12.0f, 0.0f);
    outBassMod.morphAbOffset       = safeClamp(outBassMod.morphAbOffset, -1.0f, 1.0f, 0.0f);
    outBassMod.framePosOffset      = safeClamp(outBassMod.framePosOffset, -1.0f, 1.0f, 0.0f);
    outBassMod.spectralFmOffset    = safeClamp(outBassMod.spectralFmOffset, -1.0f, 1.0f, 0.0f);
    outBassMod.modalWarpOffset     = safeClamp(outBassMod.modalWarpOffset, -1.0f, 1.0f, 0.0f);
    outBassMod.panOffset           = safeClamp(outBassMod.panOffset, -1.0f, 1.0f, 0.0f);
    outBassMod.specResOffset       = safeClamp(outBassMod.specResOffset, -1.0f, 1.0f, 0.0f);
    outBassMod.spectralBlurOffset  = safeClamp(outBassMod.spectralBlurOffset, -1.0f, 1.0f, 0.0f);
    outBassMod.partialDetuneOffset = safeClamp(outBassMod.partialDetuneOffset, -1.0f, 1.0f, 0.0f);
    outBassMod.bassLevelScale      = safeClamp(outBassMod.bassLevelScale, 0.0f, 2.0f, 1.0f);
    outZdfCutoffModOct             = safeClamp(outZdfCutoffModOct, -8.0f, 8.0f, 0.0f);
}

void Hx64Engine::routeModulation(const Hx64Parameters& eff,
                                 float wob1Val,
                                 float wob2Val,
                                 BassModInputs& outBassMod,
                                 float& outZdfCutoffModOct) const noexcept {
    routeModulationForWobbles(eff, mWobble1, mWobble2, wob1Val, wob2Val, outBassMod, outZdfCutoffModOct);
}

void Hx64Engine::processChunk(float* outL,
                              float* outR,
                              int chunkLen,
                              const Hx64Parameters& eff,
                              bool hostPlaying,
                              double hostPpq,
                              const SpectralSampleData* slotA,
                              const SpectralSampleData* slotB,
                              const RawSampleBuffer* rawA,
                              const RawSampleBuffer* rawB) noexcept {
    // 1. Run sample-accurate GrooveSequencer for this chunk
    const int numEvents = mSequencer.processBlock(
        mSeqEventsBuf.data(),
        static_cast<int>(kMaxSeqEventsPerChunk),
        chunkLen,
        eff.seqPlaying,
        eff.masterBpm,
        eff.masterSwing,
        hostPlaying,
        hostPpq);

    // Sync looping MSEGs to DAW host PPQ when hosted (main + captured slot buses)
    if (hostPlaying) {
        if (!mWobble1.isOneShot()) {
            mWobble1.syncToHostPpq(hostPpq, true, false);
        }
        if (!mWobble2.isOneShot()) {
            mWobble2.syncToHostPpq(hostPpq, true, false);
        }
        for (size_t s = 0; s < kNumBassSlots; ++s) {
            if (mCapturedActiveMask[s]) {
                if (!mSlotWobble1[s].isOneShot()) {
                    mSlotWobble1[s].syncToHostPpq(hostPpq, true, false);
                }
                if (!mSlotWobble2[s].isOneShot()) {
                    mSlotWobble2[s].syncToHostPpq(hostPpq, true, false);
                }
            }
        }
    }

    const bool anyRawValid = (rawA != nullptr && rawA->valid && rawA->numFrames > 0)
                          || (rawB != nullptr && rawB->valid && rawB->numFrames > 0);

    int evIdx = 0;
    int pos   = 0;

    while (pos < chunkLen) {
        // Dispatch all sample-accurate sequencer events landing at exact offset `pos`
        while (evIdx < numEvents && mSeqEventsBuf[static_cast<size_t>(evIdx)].sampleOffset <= pos) {
            const SeqEvent& ev = mSeqEventsBuf[static_cast<size_t>(evIdx)];
            switch (ev.type) {
                case SeqEventType::PercTrigger:
                    mPercEngine.triggerLane(ev.lane, ev.vel, ev.pitchLock, ev.timbreLock, ev.morphLock);
                    break;

                case SeqEventType::BassNoteOn: {
                    if (ev.bassSlot >= 0 && ev.bassSlot < static_cast<int>(kNumBassSlots)) {
                        const size_t s = static_cast<size_t>(ev.bassSlot);
                        mSlotSeqRateLock[s] = ev.rateLock;
                        if (!mCapturedActiveMask[s] && (ev.bassSlot == 0 || ev.rateLock >= 0)) {
                            mSeqRateLock = ev.rateLock;
                        }
                    } else {
                        mSeqRateLock = ev.rateLock;
                    }
                    const float accentVel = std::clamp(ev.vel * (ev.accent ? 1.15f : 1.0f), 0.05f, 1.0f);
                    handleNoteOn(ev.midiNote, accentVel, ev.glide, ev.bassSlot);
                    break;
                }

                case SeqEventType::BassNoteOff:
                    handleNoteOff(ev.midiNote, ev.bassSlot);
                    break;

                case SeqEventType::BassRateLock: {
                    if (ev.bassSlot >= 0 && ev.bassSlot < static_cast<int>(kNumBassSlots)) {
                        const size_t s = static_cast<size_t>(ev.bassSlot);
                        mSlotSeqRateLock[s] = ev.rateLock;
                        if (!mCapturedActiveMask[s]) {
                            mSeqRateLock = ev.rateLock;
                        }
                    } else {
                        mSeqRateLock = ev.rateLock;
                    }
                    break;
                }

                default:
                    break;
            }
            ++evIdx;
        }

        // Determine next split point: next sequencer event OR kModSubBlockSize (64 samples)
        int nextPos = std::min(chunkLen, pos + static_cast<int>(kModSubBlockSize));
        if (evIdx < numEvents) {
            const int nextEvOff = std::clamp(mSeqEventsBuf[static_cast<size_t>(evIdx)].sampleOffset, pos, chunkLen);
            if (nextEvOff > pos) {
                nextPos = std::min(nextPos, nextEvOff);
            }
        }

        const int sliceLen = nextPos - pos;
        if (sliceLen <= 0) {
            break;
        }

        // Resolve live wobble rate divisions (sequencer per-step rateLock > UI hotkey override > APVTS param)
        const RateDivision rate1 = (mSeqRateLock >= 0 && eff.seqPlaying)
            ? sanitizeRateDivIndex(mSeqRateLock, eff.wobble1RateDiv)
            : (mRateOverrideActive[0] ? mRateOverride[0] : eff.wobble1RateDiv);
        const RateDivision rate2 = mRateOverrideActive[1] ? mRateOverride[1] : eff.wobble2RateDiv;

        mWobble1.setRate(rate1, eff.masterBpm, eff.wobble1FreeHz);
        mWobble1.setSwing(eff.masterSwing);
        mWobble2.setRate(rate2, eff.masterBpm, eff.wobble1FreeHz);
        mWobble2.setSwing(eff.masterSwing);
        mLorenz.setParams(eff.lorenzRate, eff.lorenzChaos, eff.lorenzDepth);

        // Only advance MSEGs & Lorenz when playback or audio voices are active;
        // hold steady at rest when completely idle so the UI playhead never free-spins.
        const bool modActive = eff.seqPlaying
                            || hostPlaying
                            || (mBassEngine.getActiveVoiceCount() > 0)
                            || (mPercEngine.getActiveVoiceCount() > 0);

        float wob1Val = mWobble1.getCurrentValue();
        float wob2Val = mWobble2.getCurrentValue();
        if (modActive) {
            // Evaluate wobble MSEGs at slice start (so 1-shot triggers peak immediately at sample 0),
            // then advance through the rest of the sub-slice cleanly.
            wob1Val = mWobble1.processSample();
            wob2Val = mWobble2.processSample();
            if (sliceLen > 1) {
                mWobble1.advanceSamples(sliceLen - 1);
                mWobble2.advanceSamples(sliceLen - 1);
            }
            mLorenz.stepBlock(sliceLen);
        }

        BassModInputs bassMod {};
        float zdfCutoffModOct = 0.0f;
        routeModulation(eff, wob1Val, wob2Val, bassMod, zdfCutoffModOct);

        float* const percL   = mPercBufL.data() + pos;
        float* const percR   = mPercBufR.data() + pos;
        float* const kickEnv = mKickEnvBuf.data() + pos;
        float* const bassL   = mBassBufL.data() + pos;
        float* const bassR   = mBassBufR.data() + pos;
        float* const dryRawL = mDryRawBufL.data() + pos;
        float* const dryRawR = mDryRawBufR.data() + pos;

        // Part A: 4-Lane Micro-Percussion -> stereo perc bus + kick sidechain envelope
        mPercEngine.processBlock(percL, percR, kickEnv, sliceLen, eff, slotA, slotB);

        // Part B (Main Bus): Live keyboard + all uncaptured FOLLOW PATCH slots
        mBassEngine.processBlock(bassL, bassR, sliceLen, eff, bassMod, slotA, slotB,
                                 dryRawL, dryRawR, &mRawSampleConfig, rawA, rawB,
                                 &mSequencer.getPattern().bassTones, -1, &mCapturedActiveMask);

        // Main Bus FX: ZDF Wasp Filter -> Sub-Bypass LR4 + 4x Grime -> 3-Band OTT -> Multi-Mode Space
        // Automatically bridge SpecCutoff wobbles into ZDF when raw sample audio is active on FX bus
        Hx64Parameters mainFxEff = eff;
        applyRawWobbleZdfBridge(mainFxEff, mRawSampleConfig, anyRawValid,
                                mWobble1, mWobble2, wob1Val, wob2Val, zdfCutoffModOct);
        mGrimeFx.processBassChain(bassL, bassR, sliceLen, mainFxEff, zdfCutoffModOct);

        // Sum clean dry-bypass raw sample audio for Main Bus (completely bypasses ZDF/Grime/OTT/Space!)
        if (mRawSampleConfig.fxSend < 0.999999f) {
            for (int i = 0; i < sliceLen; ++i) {
                bassL[i] = flushDenormal(bassL[i] + dryRawL[i]);
                bassR[i] = flushDenormal(bassR[i] + dryRawR[i]);
            }
        }

        // Part B (Independent Captured Slot Buses B1..B4): own patch params, Wobble MSEGs, RawConfig & GrimeFxChain!
        const int maxTailSamples = static_cast<int>(mSampleRate * 5.0);
        for (size_t s = 0; s < kNumBassSlots; ++s) {
            if (!mCapturedActiveMask[s]) {
                continue;
            }
            const int slotIdx = static_cast<int>(s);
            if (mBassEngine.hasActiveVoicesForSlot(slotIdx)) {
                mSlotFxTailSamples[s] = maxTailSamples;
            }

            if (mSlotFxTailSamples[s] > 0) {
                Hx64Parameters slotEff = applyMacrosToParams(mCapturedPatches[s].params);
                slotEff.powerState  = eff.powerState;
                slotEff.masterBpm   = eff.masterBpm;
                slotEff.masterSwing = eff.masterSwing;

                const RateDivision slotRate1 = (mSlotSeqRateLock[s] >= 0 && eff.seqPlaying)
                    ? sanitizeRateDivIndex(mSlotSeqRateLock[s], slotEff.wobble1RateDiv)
                    : slotEff.wobble1RateDiv;
                mSlotWobble1[s].setRate(slotRate1, slotEff.masterBpm, slotEff.wobble1FreeHz);
                mSlotWobble1[s].setSwing(slotEff.masterSwing);
                mSlotWobble2[s].setRate(slotEff.wobble2RateDiv, slotEff.masterBpm, slotEff.wobble1FreeHz);
                mSlotWobble2[s].setSwing(slotEff.masterSwing);

                const float slotWob1Val = mSlotWobble1[s].processSample();
                const float slotWob2Val = mSlotWobble2[s].processSample();
                if (sliceLen > 1) {
                    mSlotWobble1[s].advanceSamples(sliceLen - 1);
                    mSlotWobble2[s].advanceSamples(sliceLen - 1);
                }

                BassModInputs slotBassMod {};
                float slotZdfModOct = 0.0f;
                routeModulationForWobbles(slotEff, mSlotWobble1[s], mSlotWobble2[s],
                                          slotWob1Val, slotWob2Val, slotBassMod, slotZdfModOct);

                float* const slotL    = mSlotBassBufL.data() + pos;
                float* const slotR    = mSlotBassBufR.data() + pos;
                float* const slotDryL = mSlotDryRawBufL.data() + pos;
                float* const slotDryR = mSlotDryRawBufR.data() + pos;

                mBassEngine.processBlock(slotL, slotR, sliceLen, slotEff, slotBassMod, slotA, slotB,
                                         slotDryL, slotDryR, &mCapturedPatches[s].rawCfg, rawA, rawB,
                                         &mSequencer.getPattern().bassTones, slotIdx, &mCapturedActiveMask);

                if (mSlotFx[s] != nullptr) {
                    applyRawWobbleZdfBridge(slotEff, mCapturedPatches[s].rawCfg, anyRawValid,
                                            mSlotWobble1[s], mSlotWobble2[s], slotWob1Val, slotWob2Val, slotZdfModOct);
                    mSlotFx[s]->processBassChain(slotL, slotR, sliceLen, slotEff, slotZdfModOct);
                }

                if (mCapturedPatches[s].rawCfg.fxSend < 0.999999f) {
                    for (int i = 0; i < sliceLen; ++i) {
                        slotL[i] = flushDenormal(slotL[i] + slotDryL[i]);
                        slotR[i] = flushDenormal(slotR[i] + slotDryR[i]);
                    }
                }

                for (int i = 0; i < sliceLen; ++i) {
                    bassL[i] = flushDenormal(bassL[i] + slotL[i]);
                    bassR[i] = flushDenormal(bassR[i] + slotR[i]);
                }

                mSlotFxTailSamples[s] = std::max(0, mSlotFxTailSamples[s] - sliceLen);
            } else if (modActive) {
                // Keep looping captured wobbles phase-locked to the bar grid even before slot's first note
                const auto& capP = mCapturedPatches[s].params;
                if (!mSlotWobble1[s].isOneShot()) {
                    const RateDivision slotRate1 = (mSlotSeqRateLock[s] >= 0 && eff.seqPlaying)
                        ? sanitizeRateDivIndex(mSlotSeqRateLock[s], capP.wobble1RateDiv)
                        : capP.wobble1RateDiv;
                    mSlotWobble1[s].setRate(slotRate1, eff.masterBpm, capP.wobble1FreeHz);
                    mSlotWobble1[s].setSwing(eff.masterSwing);
                    mSlotWobble1[s].advanceSamples(sliceLen);
                }
                if (!mSlotWobble2[s].isOneShot()) {
                    mSlotWobble2[s].setRate(capP.wobble2RateDiv, eff.masterBpm, capP.wobble1FreeHz);
                    mSlotWobble2[s].setSwing(eff.masterSwing);
                    mSlotWobble2[s].advanceSamples(sliceLen);
                }
            }
        }

        // Kick -> Combined Bass Bus Sidechain Ducker (glues live + all captured slots seamlessly!)
        mGrimeFx.processKickDuck(bassL, bassR, kickEnv, sliceLen, eff.kickDuckAmount);

        // Master Sum (Combined Bass + Perc) -> 15 Hz DC Blocker -> Smoothed Trim -> Hermite True-Peak Limiter
        mGrimeFx.processMaster(bassL, bassR, percL, percR, outL + pos, outR + pos, sliceLen, eff);

        pos = nextPos;
    }

    // Drain any trailing events positioned exactly at chunkLen boundary
    while (evIdx < numEvents) {
        const SeqEvent& ev = mSeqEventsBuf[static_cast<size_t>(evIdx)];
        if (ev.type == SeqEventType::BassNoteOff) {
            handleNoteOff(ev.midiNote, ev.bassSlot);
        }
        ++evIdx;
    }
}

void Hx64Engine::processBlock(float* outL,
                              float* outR,
                              int numSamples,
                              bool hostPlaying,
                              double hostPpq,
                              double hostBpm) noexcept {
    if (outL == nullptr || outR == nullptr || numSamples <= 0) {
        return;
    }

    // Strictly ONE hardware FTZ/DAZ guard at the top of processBlock
    ScopedNoDenormals noDenormals;

    // 1. Sync non-RT triple-buffered state (MSEG curves, GroovePattern, PartialMask)
    syncPendingControlState();

    // 2. Sync APVTS parameter changes to voice mode / MSEG preset shape / rate overrides
    mBassEngine.setVoiceAndChordMode(mParams.bassVoiceMode, mParams.bassChordMode);

    if (mParams.wobble1Shape != mLastWobbleShape[0]) {
        mLastWobbleShape[0] = mParams.wobble1Shape;
        mWobble1.setPreset(mParams.wobble1Shape, true);
    }
    if (mParams.wobble2Shape != mLastWobbleShape[1]) {
        mLastWobbleShape[1] = mParams.wobble2Shape;
        mWobble2.setPreset(mParams.wobble2Shape, true);
    }
    if (mParams.wobble1RateDiv != mLastParamRateDiv[0]) {
        mLastParamRateDiv[0] = mParams.wobble1RateDiv;
        mRateOverrideActive[0] = false;
    }
    if (mParams.wobble2RateDiv != mLastParamRateDiv[1]) {
        mLastParamRateDiv[1] = mParams.wobble2RateDiv;
        mRateOverrideActive[1] = false;
    }

    // 3. Drain lock-free SPSC UI/MIDI event queue
    drainEventQueue();

    // 4. Wait-free acquire of Slot A and Slot B analyzed + raw stereo PCM sample payloads
    const SpectralSampleData* slotA = &mSampleSlots[0].acquireForAudio();
    const SpectralSampleData* slotB = &mSampleSlots[1].acquireForAudio();
    const RawSampleBuffer*    rawA  = &mRawSampleSlots[0].acquireForAudio();
    const RawSampleBuffer*    rawB  = &mRawSampleSlots[1].acquireForAudio();

    // 5. Resolve performance macros around 0.5 neutral center
    Hx64Parameters baseParams = mParams;
    if (mUseCustomPartialMask) {
        baseParams.partialMask = mCustomPartialMask;
    }
    Hx64Parameters eff = applyMacrosToParams(baseParams);
    if (hostPlaying && isFinite(hostBpm) && hostBpm >= 20.0 && hostBpm <= 300.0) {
        eff.masterBpm = static_cast<float>(hostBpm);
    }
    eff.masterBpm = safeClamp(eff.masterBpm, 20.0f, 300.0f, 140.0f);

    if (!eff.seqPlaying) {
        mSeqRateLock = -1;
        mSlotSeqRateLock.fill(-1);
    }

    // 6. Power-off standby silence fast path (strict zero pops, decays telemetry cleanly)
    if (!eff.powerState) {
        mWasSeqPlaying = false;
        std::fill_n(outL, numSamples, 0.0f);
        std::fill_n(outR, numSamples, 0.0f);
        mOutputRmsL = flushDenormal(mOutputRmsL * 0.85f);
        mOutputRmsR = flushDenormal(mOutputRmsR * 0.85f);

        VisualizerFrame vis {};
        vis.outputRmsL     = mOutputRmsL;
        vis.outputRmsR     = mOutputRmsR;
        vis.wobble1Value   = mWobble1.getCurrentValue();
        vis.wobble1Phase   = mWobble1.getCurrentPhase();
        vis.wobble2Value   = mWobble2.getCurrentValue();
        vis.wobble2Phase   = mWobble2.getCurrentPhase();
        vis.lorenzNormX    = mLorenz.getNormX();
        vis.lorenzNormY    = mLorenz.getNormY();
        vis.lorenzNormZ    = mLorenz.getNormZ();
        vis.currentSeqStep = mSequencer.getCurrentStep();
        vis.seqPlaying     = false;
        mVisualizerBuffer.publishWaitFree(vis);
        return;
    }

    // Reset wobble phases cleanly to beat 1 on the rising edge of Standalone Play
    if (!mWasSeqPlaying && eff.seqPlaying && !hostPlaying) {
        mWobble1.reset();
        mWobble2.reset();
        for (size_t s = 0; s < kNumBassSlots; ++s) {
            mSlotWobble1[s].reset();
            mSlotWobble2[s].reset();
        }
    }
    mWasSeqPlaying = eff.seqPlaying;

    // 7. Process block in <= kMaxBlockSize (2048) chunks (zero dynamic allocation for ANY block size)
    int offset = 0;
    while (offset < numSamples) {
        const int chunkLen = std::min(static_cast<int>(kMaxBlockSize), numSamples - offset);
        const double chunkPpq = hostPlaying
            ? (hostPpq + (static_cast<double>(offset) / mSampleRate) * (static_cast<double>(eff.masterBpm) / 60.0))
            : 0.0;

        processChunk(outL + offset, outR + offset, chunkLen, eff, hostPlaying, chunkPpq, slotA, slotB, rawA, rawB);
        offset += chunkLen;
    }

    // 8. Update 256-sample scope ring, output RMS meters & lock-free 60 FPS VisualizerFrame
    double sumSqL = 0.0;
    double sumSqR = 0.0;
    const int scopeStride = std::max(1, numSamples / static_cast<int>(kScopeBufferSize));

    for (int i = 0; i < numSamples; ++i) {
        const float l = flushDenormal(outL[i]);
        const float r = flushDenormal(outR[i]);
        sumSqL += static_cast<double>(l) * static_cast<double>(l);
        sumSqR += static_cast<double>(r) * static_cast<double>(r);

        if ((i % scopeStride) == 0) {
            mScopeRingL[mScopeWritePos] = l;
            mScopeRingR[mScopeWritePos] = r;
            mScopeWritePos = (mScopeWritePos + 1u) & (kScopeBufferSize - 1u);
        }
    }

    const float blockRmsL = static_cast<float>(std::sqrt(sumSqL / static_cast<double>(numSamples)));
    const float blockRmsR = static_cast<float>(std::sqrt(sumSqR / static_cast<double>(numSamples)));
    const float rmsAlpha  = 1.0f - std::exp(-static_cast<float>(numSamples) / (static_cast<float>(mSampleRate) * 0.035f));
    mOutputRmsL = flushDenormal(mOutputRmsL + rmsAlpha * (blockRmsL - mOutputRmsL));
    mOutputRmsR = flushDenormal(mOutputRmsR + rmsAlpha * (blockRmsR - mOutputRmsR));

    VisualizerFrame vis {};
    mBassEngine.getPartialEnergies(vis.partialEnergyL, vis.partialEnergyR);

    for (size_t i = 0; i < kScopeBufferSize; ++i) {
        const size_t idx = (mScopeWritePos + i) & (kScopeBufferSize - 1u);
        vis.scopeL[i] = mScopeRingL[idx];
        vis.scopeR[i] = mScopeRingR[idx];
    }

    vis.percActivity       = mPercEngine.getLaneActivity();
    vis.wobble1Value       = mWobble1.getCurrentValue();
    vis.wobble1Phase       = mWobble1.getCurrentPhase();
    vis.wobble2Value       = mWobble2.getCurrentValue();
    vis.wobble2Phase       = mWobble2.getCurrentPhase();
    vis.lorenzNormX        = mLorenz.getNormX();
    vis.lorenzNormY        = mLorenz.getNormY();
    vis.lorenzNormZ        = mLorenz.getNormZ();
    vis.duckGainReduction  = mGrimeFx.getDuckGainReduction();
    vis.ottGainReductionDb = mGrimeFx.getOttGainReductionDb();
    vis.outputRmsL         = mOutputRmsL;
    vis.outputRmsR         = mOutputRmsR;
    vis.currentSeqStep     = mSequencer.getCurrentStep();
    vis.seqPlaying         = eff.seqPlaying;
    vis.activeBassVoices   = mBassEngine.getActiveVoiceCount();
    vis.activeMidiNote     = mBassEngine.getActiveMidiNote();

    mVisualizerBuffer.publishWaitFree(vis);
}

VisualizerFrame Hx64Engine::getVisualizerFrame() const noexcept {
    return mVisualizerBuffer.readLatest();
}

void Hx64Engine::renderLoopOffline(int bars,
                                   double sampleRate,
                                   std::vector<float>& outL,
                                   std::vector<float>& outR) const {
    const int cleanBars = std::clamp(bars, 1, 16);
    const double cleanSr = (isFinite(sampleRate) && sampleRate >= 8000.0 && sampleRate <= 384000.0)
        ? sampleRate
        : 48000.0;

    // Heap-allocate isolated offline engine snapshot (non-RT thread ONLY!)
    auto offline = std::make_unique<Hx64Engine>();
    offline->prepare(cleanSr, 512);

    Hx64Parameters offlineParams = mParams;
    offlineParams.powerState = true;
    offlineParams.seqPlaying = true;
    offlineParams.masterBpm  = safeClamp(offlineParams.masterBpm, 40.0f, 240.0f, 140.0f);
    offline->setParameters(offlineParams);

    offline->setMsegCurve(0, getMsegCurveSnapshot(0));
    offline->setMsegCurve(1, getMsegCurveSnapshot(1));
    offline->setRawSampleConfig(getRawSampleConfigSnapshot());
    {
        auto patCopy = std::make_unique<GroovePattern>();
        copyGroovePatternSnapshot(*patCopy);
        offline->setGroovePattern(*patCopy);
    }
    {
        auto capCopy = std::make_unique<CapturedSlotPatchBank>();
        copyCapturedSlotPatchesSnapshot(*capCopy);
        for (int s = 0; s < static_cast<int>(kNumBassSlots); ++s) {
            if ((*capCopy)[static_cast<size_t>(s)].active) {
                offline->setCapturedSlotPatch(s, (*capCopy)[static_cast<size_t>(s)]);
            }
        }
    }
    if (mUseCustomPartialMask) {
        offline->setPartialMask(getPartialMaskSnapshot());
    }

    // Copy published Slot A and Slot B sample data safely without touching live audio read buffers
    auto sampleCopy = std::make_unique<SpectralSampleData>();
    for (int s = 0; s < static_cast<int>(kNumSampleSlots); ++s) {
        mSampleSlots[static_cast<size_t>(s)].copyPublished(*sampleCopy);
        if (sampleCopy->valid) {
            offline->getSampleSlot(s).publish(*sampleCopy);
        }
    }

    const double beatsTotal   = static_cast<double>(cleanBars) * 4.0;
    const double durationSec  = beatsTotal * (60.0 / static_cast<double>(offlineParams.masterBpm));
    const size_t totalSamples = static_cast<size_t>(std::max<long long>(1LL, std::llround(durationSec * cleanSr)));

    outL.assign(totalSamples, 0.0f);
    outR.assign(totalSamples, 0.0f);

    constexpr int kOfflineBlock = 256;
    size_t offset = 0;
    while (offset < totalSamples) {
        const int n = static_cast<int>(std::min(static_cast<size_t>(kOfflineBlock), totalSamples - offset));
        offline->processBlock(outL.data() + offset, outR.data() + offset, n, false, 0.0, 0.0);
        offset += static_cast<size_t>(n);
    }
}

} // namespace braun::hx64
