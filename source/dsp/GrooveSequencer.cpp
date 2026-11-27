#include "GrooveSequencer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace braun::hx64 {

namespace {

inline void copyPatternName(std::array<char, 40>& dst, const char* src) noexcept {
    dst.fill('\0');
    if (src == nullptr) {
        return;
    }
    size_t i = 0;
    while (i + 1 < dst.size() && src[i] != '\0') {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

[[nodiscard]] inline int positiveMod(int64_t value, int modulus) noexcept {
    const int m = std::max(1, modulus);
    const int64_t r = value % static_cast<int64_t>(m);
    return static_cast<int>(r < 0 ? r + m : r);
}

[[nodiscard]] inline double calcSwingOffset(int64_t globalStep, double swing) noexcept {
    // Odd 16th-note subdivisions delayed up to 0.50 steps (75% MPC swing at swing=0.75)
    return ((globalStep & 1LL) != 0LL) ? (swing * (2.0 / 3.0)) : 0.0;
}

[[nodiscard]] inline double calcDeterministicJitter(int64_t globalStep, size_t lane, uint64_t seed) noexcept {
    // Stateless SplitMix64 hash -> block-size-invariant organic micro-timing in [-1.0, +1.0)
    uint64_t x = static_cast<uint64_t>(globalStep) * 0x9E3779B97F4A7C15ULL
               ^ (static_cast<uint64_t>(lane + 1u) * 0xBF58476D1CE4E5B9ULL)
               ^ seed;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    x = x ^ (x >> 31);
    const double u01 = static_cast<double>(x >> 11) * (1.0 / 9007199254740992.0);
    return u01 * 2.0 - 1.0;
}

[[nodiscard]] inline double calcBassStepTime(int64_t globalStep, size_t slot, double cleanSwing) noexcept {
    double t = static_cast<double>(globalStep) + calcSwingOffset(globalStep, cleanSwing);
    // Subtle laid-back 8th-note offbeat pocket on layered slots B2..B4 so layers groove around B1
    if (slot >= 1u && cleanSwing > 0.01 && (globalStep & 3LL) == 2LL) {
        t += 0.08 * cleanSwing;
    }
    return t;
}

[[nodiscard]] inline int mapStepToLaneIndex(int64_t n, int laneLen, int barStart, bool loopSingleBar) noexcept {
    if (loopSingleBar && laneLen > barStart) {
        const int localLen = std::min<int>(static_cast<int>(kStepsPerBar), laneLen - barStart);
        return barStart + positiveMod(n, localLen);
    }
    return positiveMod(n, laneLen);
}

inline void sanitizeBassSlotTone(BassSlotTone& t) noexcept {
    t.spectrumOverride = (t.spectrumOverride >= -1 && t.spectrumOverride <= 8) ? t.spectrumOverride : -1;
    t.transposeSemi    = std::clamp(t.transposeSemi, -24, 24);
    t.level            = safeClamp(t.level, 0.0f, 1.5f, 1.0f);
    t.pan              = safeClamp(t.pan, -1.0f, 1.0f, 0.0f);
    t.cutoffOffsetOct  = safeClamp(t.cutoffOffsetOct, -4.0f, 4.0f, 0.0f);
    t.resOffset        = safeClamp(t.resOffset, -0.5f, 0.5f, 0.0f);
    t.decayScale       = safeClamp(t.decayScale, 0.15f, 3.0f, 1.0f);
    t.subBlend         = safeClamp(t.subBlend, 0.0f, 1.0f, 1.0f);
    t.fmOffset         = safeClamp(t.fmOffset, 0.0f, 1.0f, 0.0f);
    t.modalOffset      = safeClamp(t.modalOffset, 0.0f, 1.0f, 0.0f);
}

} // namespace

GrooveSequencer::GrooveSequencer() noexcept {
    initEmptyPattern(mPattern, 1);
    reset();
}

void GrooveSequencer::initEmptyPattern(GroovePattern& out, int numBars) noexcept {
    const int bars = std::clamp(numBars, 1, static_cast<int>(kMaxSeqBars));
    const int steps = bars * static_cast<int>(kStepsPerBar);

    for (size_t l = 0; l < kNumPercLanes; ++l) {
        for (size_t s = 0; s < kNumSeqSteps; ++s) {
            out.percLanes[l][s] = PercStep {};
        }
        out.percLaneLength[l] = steps;
    }

    for (size_t slot = 0; slot < kNumBassSlots; ++slot) {
        for (size_t s = 0; s < kNumSeqSteps; ++s) {
            out.bassSlots[slot][s] = BassStep {};
        }
        out.bassSlotLength[slot] = steps;
    }

    out.bassTones    = detail::makeDefaultBassTones();
    out.numBars      = bars;
    out.lengthSteps  = steps;
    out.defaultBpm   = 140.0f;
    out.defaultSwing = 0.0f;
    copyPatternName(out.name, "INIT");
}

std::unique_ptr<GroovePattern> GrooveSequencer::makeEmptyPatternHeap(int numBars) {
    auto pat = std::make_unique<GroovePattern>();
    initEmptyPattern(*pat, numBars);
    return pat;
}

void GrooveSequencer::clearPattern(int numBars) noexcept {
    initEmptyPattern(mPattern, numBars);
    clampStartBar();
}

void GrooveSequencer::prepare(double sampleRate) noexcept {
    mSampleRate = (isFinite(sampleRate) && sampleRate > 100.0) ? sampleRate : 48000.0;
    reset();
}

void GrooveSequencer::clampStartBar() noexcept {
    const int maxBar = std::max(0, std::clamp(mPattern.numBars, 1, static_cast<int>(kMaxSeqBars)) - 1);
    mStartBar = std::clamp(mStartBar, 0, maxBar);
}

void GrooveSequencer::reset() noexcept {
    clampStartBar();
    const int barStart = mStartBar * static_cast<int>(kStepsPerBar);
    const int globalLen = std::clamp(mPattern.lengthSteps, 1, static_cast<int>(kNumSeqSteps));

    mStepPos           = mLoopSingleBar ? 0.0 : static_cast<double>(barStart);
    mWasPlaying        = false;
    mLastHostStepStart = -1.0;
    mPendingSeek       = false;
    mPendingLoopToggle = false;
    mRawStepIndex      = mLoopSingleBar ? 0LL : static_cast<int64_t>(barStart);
    mGlobalStepIndex   = static_cast<int64_t>(barStart);
    mCurrentGlobalStep = positiveMod(mGlobalStepIndex, globalLen);
    mLastFiredPercStep.fill(-1);
    mLastFiredBassStep.fill(-1);
    mActiveBassNote.fill(-1);
    mActiveBassStep.fill(-1);
    mActiveBassRateLock.fill(-1);
}

void GrooveSequencer::setPattern(const GroovePattern& pattern) noexcept {
    mPattern = pattern;
    sanitizePattern(mPattern);
    clampStartBar();
}

void GrooveSequencer::setSeed(uint64_t seed) noexcept {
    mSeed = (seed != 0ULL) ? seed : 0xA4F912C83B7E5019ULL;
    mPrng.setSeed(mSeed);
}

void GrooveSequencer::setStartBar(int barIdx, bool seekIfPlaying) noexcept {
    const int maxBar = std::max(0, std::clamp(mPattern.numBars, 1, static_cast<int>(kMaxSeqBars)) - 1);
    mStartBar = std::clamp(barIdx, 0, maxBar);

    if (!mWasPlaying) {
        const int barStart  = mStartBar * static_cast<int>(kStepsPerBar);
        const int globalLen = std::clamp(mPattern.lengthSteps, 1, static_cast<int>(kNumSeqSteps));
        mGlobalStepIndex    = static_cast<int64_t>(barStart);
        mRawStepIndex       = mLoopSingleBar ? 0LL : static_cast<int64_t>(barStart);
        mCurrentGlobalStep  = positiveMod(mGlobalStepIndex, globalLen);
        mStepPos            = mLoopSingleBar ? 0.0 : static_cast<double>(barStart);
    } else if (seekIfPlaying) {
        mPendingSeek = true;
    }
}

void GrooveSequencer::setLoopSingleBar(bool enabled) noexcept {
    if (enabled == mLoopSingleBar) {
        return;
    }
    mLoopSingleBar = enabled;
    clampStartBar();

    if (!mWasPlaying) {
        const int barStart  = mStartBar * static_cast<int>(kStepsPerBar);
        const int globalLen = std::clamp(mPattern.lengthSteps, 1, static_cast<int>(kNumSeqSteps));
        mGlobalStepIndex    = static_cast<int64_t>(barStart);
        mRawStepIndex       = mLoopSingleBar ? 0LL : static_cast<int64_t>(barStart);
        mCurrentGlobalStep  = positiveMod(mGlobalStepIndex, globalLen);
        mStepPos            = mLoopSingleBar ? 0.0 : static_cast<double>(barStart);
    } else {
        mPendingLoopToggle = true;
    }
}

void GrooveSequencer::sanitizePattern(GroovePattern& pattern) noexcept {
    pattern.lengthSteps = std::clamp(pattern.lengthSteps, 1, static_cast<int>(kNumSeqSteps));
    pattern.numBars     = std::clamp(
        std::max(pattern.numBars, (pattern.lengthSteps + static_cast<int>(kStepsPerBar) - 1) / static_cast<int>(kStepsPerBar)),
        1,
        static_cast<int>(kMaxSeqBars)
    );
    pattern.defaultBpm   = safeClamp(pattern.defaultBpm, 60.0f, 200.0f, 140.0f);
    pattern.defaultSwing = safeClamp(pattern.defaultSwing, 0.0f, 0.75f, 0.0f);

    for (size_t l = 0; l < kNumPercLanes; ++l) {
        pattern.percLaneLength[l] = std::clamp(pattern.percLaneLength[l], 1, static_cast<int>(kNumSeqSteps));
        for (size_t s = 0; s < kNumSeqSteps; ++s) {
            PercStep& ps = pattern.percLanes[l][s];
            ps.velocity      = safeClamp(ps.velocity, 0.0f, 1.0f, 0.85f);
            ps.microTiming   = safeClamp(ps.microTiming, -0.25f, 0.25f, 0.0f);
            ps.probability   = safeClamp(ps.probability, 0.0f, 1.0f, 1.0f);
            ps.pitchLockSemi = safeClamp(ps.pitchLockSemi, -24.0f, 24.0f, 0.0f);
            ps.timbreLock    = safeClamp(ps.timbreLock, -1.0f, 1.0f, 0.0f);
            ps.morphLock     = (isFinite(ps.morphLock) && ps.morphLock >= 0.0f)
                ? std::clamp(ps.morphLock, 0.0f, 1.0f)
                : -1.0f;
        }
    }

    for (size_t slot = 0; slot < kNumBassSlots; ++slot) {
        pattern.bassSlotLength[slot] = std::clamp(pattern.bassSlotLength[slot], 1, static_cast<int>(kNumSeqSteps));
        sanitizeBassSlotTone(pattern.bassTones[slot]);
        for (size_t s = 0; s < kNumSeqSteps; ++s) {
            BassStep& bs = pattern.bassSlots[slot][s];
            bs.midiNote       = std::clamp(bs.midiNote, 0, 127);
            bs.velocity       = safeClamp(bs.velocity, 0.0f, 1.0f, 0.90f);
            bs.wobbleRateLock = (bs.wobbleRateLock >= 0 && bs.wobbleRateLock < kNumRateDivisions)
                ? bs.wobbleRateLock
                : -1;
        }
    }
}

void GrooveSequencer::sortEventsByOffset(SeqEvent* events, int count) noexcept {
    // Stable insertion sort preserves intra-sample ordering (e.g., NoteOff before NoteOn)
    for (int i = 1; i < count; ++i) {
        const SeqEvent key = events[i];
        int j = i - 1;
        while (j >= 0 && events[j].sampleOffset > key.sampleOffset) {
            events[j + 1] = events[j];
            --j;
        }
        events[j + 1] = key;
    }
}

int GrooveSequencer::getCurrentLaneStep(int lane) const noexcept {
    if (lane < 0 || lane >= static_cast<int>(kNumPercLanes)) {
        return 0;
    }
    const int len = std::clamp(mPattern.percLaneLength[static_cast<size_t>(lane)], 1, static_cast<int>(kNumSeqSteps));
    const int barStart = mStartBar * static_cast<int>(kStepsPerBar);
    return mapStepToLaneIndex(mRawStepIndex, len, barStart, mLoopSingleBar);
}

int GrooveSequencer::getCurrentBassStep(int slot) const noexcept {
    const int s = std::clamp(slot, 0, static_cast<int>(kNumBassSlots) - 1);
    const int len = std::clamp(mPattern.bassSlotLength[static_cast<size_t>(s)], 1, static_cast<int>(kNumSeqSteps));
    const int barStart = mStartBar * static_cast<int>(kStepsPerBar);
    return mapStepToLaneIndex(mRawStepIndex, len, barStart, mLoopSingleBar);
}

int GrooveSequencer::processBlock(SeqEvent* outEvents,
                                  int maxEvents,
                                  int numSamples,
                                  bool playing,
                                  float bpm,
                                  float swing,
                                  bool hostSynced,
                                  double hostPpq) noexcept {
    if (outEvents == nullptr || maxEvents <= 0 || numSamples <= 0) {
        return 0;
    }

    int eventCount = 0;
    auto pushEvent = [&](const SeqEvent& ev) noexcept {
        if (eventCount < maxEvents) {
            outEvents[eventCount++] = ev;
        }
    };

    auto releaseSlotNote = [&](size_t slot, int sampleOffset) noexcept {
        if (mActiveBassNote[slot] >= 0) {
            SeqEvent off {};
            off.type         = SeqEventType::BassNoteOff;
            off.sampleOffset = sampleOffset;
            off.bassSlot     = static_cast<int>(slot);
            off.midiNote     = mActiveBassNote[slot];
            pushEvent(off);
            mActiveBassNote[slot]     = -1;
            mActiveBassStep[slot]     = -1;
            mActiveBassRateLock[slot] = -1;
        }
    };

    // Handle stop transition cleanly (release all ringing sequenced bass slots & reset rate locks)
    if (!playing) {
        if (mWasPlaying) {
            for (size_t s = 0; s < kNumBassSlots; ++s) {
                releaseSlotNote(s, 0);
            }
        }
        mActiveBassRateLock.fill(-1);
        mPendingSeek       = false;
        mPendingLoopToggle = false;
        mWasPlaying        = false;
        return eventCount;
    }

    clampStartBar();
    const int barStart = mStartBar * static_cast<int>(kStepsPerBar);

    // Handle fresh start edge
    if (!mWasPlaying) {
        mLastFiredPercStep.fill(-1);
        mLastFiredBassStep.fill(-1);
        mActiveBassNote.fill(-1);
        mActiveBassStep.fill(-1);
        mActiveBassRateLock.fill(-1);
        mPendingSeek       = false;
        mPendingLoopToggle = false;
        if (!hostSynced) {
            mStepPos = mLoopSingleBar ? 0.0 : static_cast<double>(barStart);
        }
        mLastHostStepStart = -1.0;
    } else if (!hostSynced && mPendingSeek) {
        // Manual playing-bar seek while running: release active notes cleanly & jump to selected bar
        for (size_t s = 0; s < kNumBassSlots; ++s) {
            releaseSlotNote(s, 0);
        }
        mLastFiredPercStep.fill(-1);
        mLastFiredBassStep.fill(-1);
        mStepPos           = mLoopSingleBar ? 0.0 : static_cast<double>(barStart);
        mPendingSeek       = false;
        mPendingLoopToggle = false;
    } else if (!hostSynced && mPendingLoopToggle) {
        // Live toggle of LOOP BAR while running: preserve intra-bar step offset with zero stuck notes
        const double intraBar  = std::fmod(std::max(0.0, mStepPos), static_cast<double>(kStepsPerBar));
        const double targetPos = mLoopSingleBar ? intraBar : (static_cast<double>(barStart) + intraBar);
        if (std::abs(targetPos - mStepPos) > 1.0e-9) {
            for (size_t s = 0; s < kNumBassSlots; ++s) {
                releaseSlotNote(s, 0);
            }
            mLastFiredPercStep.fill(-1);
            mLastFiredBassStep.fill(-1);
            mStepPos = targetPos;
        }
        mPendingLoopToggle = false;
    }

    const double cleanBpm   = static_cast<double>(safeClamp(bpm, 20.0f, 400.0f, 140.0f));
    const double cleanSwing = static_cast<double>(safeClamp(swing, 0.0f, 0.75f, 0.0f));

    // 4 sixteenth-note steps per quarter-note beat
    const double stepsPerSecond = (cleanBpm / 60.0) * 4.0;
    const double stepsPerSample = stepsPerSecond / mSampleRate;
    const double samplesPerStep = mSampleRate / std::max(1.0e-6, stepsPerSecond);
    const double blockSteps     = static_cast<double>(numSamples) * stepsPerSample;

    double startStep = mStepPos;
    if (hostSynced && isFinite(hostPpq) && hostPpq >= 0.0) {
        startStep = hostPpq * 4.0;
        // Detect DAW loop wrap or timeline seek jump
        if (mLastHostStepStart >= 0.0) {
            const double jump = startStep - mLastHostStepStart;
            if (jump < -1.0e-4 || jump > std::max(2.0, blockSteps * 4.0)) {
                mLastFiredPercStep.fill(-1);
                mLastFiredBassStep.fill(-1);
                for (size_t s = 0; s < kNumBassSlots; ++s) {
                    releaseSlotNote(s, 0);
                }
            }
        }
        mLastHostStepStart = startStep;
    }

    const double endStep = startStep + blockSteps;
    const int64_t nMin = std::max<int64_t>(0LL, static_cast<int64_t>(std::floor(startStep - 0.90)));
    const int64_t nMax = std::max<int64_t>(0LL, static_cast<int64_t>(std::ceil(endStep + 0.35)));

    // ------------------------------------------------------------------------
    // 1. Schedule 4 Polymetric Percussion Lanes
    // ------------------------------------------------------------------------
    for (size_t lane = 0; lane < kNumPercLanes; ++lane) {
        const int laneLen = std::clamp(mPattern.percLaneLength[lane], 1, static_cast<int>(kNumSeqSteps));

        for (int64_t n = nMin; n <= nMax; ++n) {
            const int stepIdx = mapStepToLaneIndex(n, laneLen, barStart, mLoopSingleBar);
            const PercStep& ps = mPattern.percLanes[lane][static_cast<size_t>(stepIdx)];
            if (!ps.active) {
                continue;
            }

            double fireTime = static_cast<double>(n)
                            + calcSwingOffset(n, cleanSwing)
                            + static_cast<double>(safeClamp(ps.microTiming, -0.25f, 0.25f, 0.0f));

            // Groove Humanization & Pocket on Hat/Foley when masterSwing > 1%
            // (Kick & Snare timing remain sample-exact to preserve locked grid & T08b)
            if (cleanSwing > 0.01 && (lane == 2u || lane == 3u)) {
                if ((n & 3LL) == 2LL) {
                    fireTime += 0.12 * cleanSwing;
                }
                if (std::abs(ps.microTiming) < 1.0e-5f) {
                    fireTime += calcDeterministicJitter(n, lane, mSeed) * (0.045 * cleanSwing);
                }
            }
            if (n == 0LL && fireTime < 0.0) {
                fireTime = 0.0;
            }

            if (fireTime >= startStep && fireTime < endStep) {
                if (n == mLastFiredPercStep[lane]) {
                    continue;
                }
                mLastFiredPercStep[lane] = n;

                if (ps.probability < 0.9999f && mPrng.nextFloat() > ps.probability) {
                    continue;
                }

                // Musical pocket velocity dynamics when masterSwing > 1%
                float finalVel = ps.velocity;
                if (cleanSwing > 0.01) {
                    const float swF = static_cast<float>(cleanSwing);
                    if (lane >= 1u && (n & 1LL) != 0LL) {
                        finalVel *= (1.0f - 0.20f * swF);
                    } else if ((n & 3LL) == 0LL) {
                        finalVel *= (1.0f + 0.08f * swF);
                    }
                    finalVel = std::clamp(finalVel, 0.05f, 1.0f);
                }

                const int offset = std::clamp(
                    static_cast<int>(std::llround((fireTime - startStep) * samplesPerStep)),
                    0,
                    numSamples - 1
                );

                SeqEvent ev {};
                ev.type         = SeqEventType::PercTrigger;
                ev.sampleOffset = offset;
                ev.lane         = static_cast<int>(lane);
                ev.bassSlot     = -1;
                ev.vel          = finalVel;
                ev.pitchLock    = ps.pitchLockSemi;
                ev.timbreLock   = ps.timbreLock;
                ev.morphLock    = ps.morphLock;
                pushEvent(ev);
            }
        }
    }

    // ------------------------------------------------------------------------
    // 2. Schedule 4 Independent Polymetric Bass Slots (Mute/Solo, Ties, Slides, Accents & Rate Locks)
    // ------------------------------------------------------------------------
    bool anySolo = false;
    for (size_t s = 0; s < kNumBassSlots; ++s) {
        if (mPattern.bassTones[s].solo) {
            anySolo = true;
            break;
        }
    }

    const int64_t bassMin = std::max<int64_t>(0LL, nMin - 1LL);

    for (size_t slot = 0; slot < kNumBassSlots; ++slot) {
        const BassSlotTone& tone = mPattern.bassTones[slot];
        const bool slotAudible = anySolo ? tone.solo : tone.enabled;

        if (!slotAudible) {
            // Immediately release any note held by a slot that was just muted or un-soloed
            releaseSlotNote(slot, 0);
            continue;
        }

        const int bassLen = std::clamp(mPattern.bassSlotLength[slot], 1, static_cast<int>(kNumSeqSteps));

        // Safety guard: if the currently held step was cleared live (e.g. CLR SLOT / clearPattern), release cleanly
        if (mActiveBassNote[slot] >= 0 && mActiveBassStep[slot] >= 0) {
            const int activeIdx = mapStepToLaneIndex(mActiveBassStep[slot], bassLen, barStart, mLoopSingleBar);
            const BassStep& activeBs = mPattern.bassSlots[slot][static_cast<size_t>(activeIdx)];
            if (!activeBs.gate && !activeBs.tie) {
                releaseSlotNote(slot, 0);
            }
        }

        for (int64_t n = bassMin; n <= nMax; ++n) {
            const int bIdx = mapStepToLaneIndex(n, bassLen, barStart, mLoopSingleBar);
            const BassStep& bs = mPattern.bassSlots[slot][static_cast<size_t>(bIdx)];
            if (!bs.gate && !bs.tie) {
                continue;
            }

            const double noteOnTime = calcBassStepTime(n, slot, cleanSwing);

            // Check step articulation inside [startStep, endStep)
            if (noteOnTime >= startStep && noteOnTime < endStep && n != mLastFiredBassStep[slot]) {
                mLastFiredBassStep[slot] = n;

                if (bs.tie && mActiveBassNote[slot] >= 0) {
                    // True held-out note continuation across steps & bar lines:
                    // ZERO BassNoteOff and ZERO BassNoteOn re-trigger!
                    mActiveBassStep[slot] = n;

                    // Mid-hold wobble rate lock switch on tied step (keeps active lock uninterrupted if < 0)
                    if (bs.wobbleRateLock >= 0 && bs.wobbleRateLock != mActiveBassRateLock[slot]) {
                        const int offset = std::clamp(
                            static_cast<int>(std::llround((noteOnTime - startStep) * samplesPerStep)),
                            0,
                            numSamples - 1
                        );
                        SeqEvent rl {};
                        rl.type         = SeqEventType::BassRateLock;
                        rl.sampleOffset = offset;
                        rl.bassSlot     = static_cast<int>(slot);
                        rl.midiNote     = mActiveBassNote[slot];
                        rl.rateLock     = bs.wobbleRateLock;
                        pushEvent(rl);
                        mActiveBassRateLock[slot] = bs.wobbleRateLock;
                    }
                } else if (bs.gate) {
                    const int offset = std::clamp(
                        static_cast<int>(std::llround((noteOnTime - startStep) * samplesPerStep)),
                        0,
                        numSamples - 1
                    );

                    const int prevNote   = mActiveBassNote[slot];
                    const int targetNote = std::clamp(bs.midiNote, 0, 127);
                    const bool doSlide   = bs.slide && (prevNote >= 0);

                    // Pure sustained slide-tie (same note, slide enabled, unchanged rate lock): extend gate without re-triggering
                    if (doSlide && prevNote == targetNote && bs.wobbleRateLock == mActiveBassRateLock[slot]) {
                        mActiveBassStep[slot] = n;
                    } else {
                        // Release previous note before NoteOn when non-sliding OR re-articulating same pitch for a new rateLock
                        if (prevNote >= 0 && (!doSlide || prevNote == targetNote)) {
                            SeqEvent off {};
                            off.type         = SeqEventType::BassNoteOff;
                            off.sampleOffset = offset;
                            off.bassSlot     = static_cast<int>(slot);
                            off.midiNote     = prevNote;
                            pushEvent(off);
                        }

                        SeqEvent on {};
                        on.type         = SeqEventType::BassNoteOn;
                        on.sampleOffset = offset;
                        on.bassSlot     = static_cast<int>(slot);
                        on.midiNote     = targetNote;
                        on.vel          = std::clamp(bs.velocity * (bs.accent ? 1.15f : 1.0f), 0.05f, 1.0f);
                        on.glide        = doSlide;
                        on.accent       = bs.accent;
                        on.rateLock     = bs.wobbleRateLock;
                        pushEvent(on);

                        // If legato sliding to a new pitch, release old pitch right after new NoteOn
                        // so both MonoLegato and Poly voice engines stay free of stuck notes
                        if (doSlide && prevNote != on.midiNote) {
                            SeqEvent offOld {};
                            offOld.type         = SeqEventType::BassNoteOff;
                            offOld.sampleOffset = offset;
                            offOld.bassSlot     = static_cast<int>(slot);
                            offOld.midiNote     = prevNote;
                            pushEvent(offOld);
                        }

                        mActiveBassNote[slot]     = on.midiNote;
                        mActiveBassStep[slot]     = n;
                        mActiveBassRateLock[slot] = bs.wobbleRateLock;
                    }
                }
                // Else: bs.tie && !bs.gate && mActiveBassNote[slot] < 0 -> orphan tie, skip cleanly
            }

            // Check gate Note-Off if next step does not continue via tie or legato slide
            const int nextIdx = mapStepToLaneIndex(n + 1LL, bassLen, barStart, mLoopSingleBar);
            const BassStep& nextBs = mPattern.bassSlots[slot][static_cast<size_t>(nextIdx)];
            const bool nextContinues = nextBs.tie || (nextBs.gate && nextBs.slide);

            if (!nextContinues && mActiveBassNote[slot] >= 0 && mActiveBassStep[slot] == n) {
                const double gateFraction = bs.accent ? 0.88 : 0.78;
                const double nextStepTime = calcBassStepTime(n + 1LL, slot, cleanSwing);
                const double noteOffTime  = noteOnTime + (nextStepTime - noteOnTime) * gateFraction;

                if (noteOffTime >= startStep && noteOffTime < endStep) {
                    const int offset = std::clamp(
                        static_cast<int>(std::llround((noteOffTime - startStep) * samplesPerStep)),
                        0,
                        numSamples - 1
                    );

                    releaseSlotNote(slot, offset);
                }
            }
        }
    }

    // Advance internal clock & update playhead telemetry
    mStepPos = endStep;
    const int64_t stepFloor = std::max<int64_t>(0LL, static_cast<int64_t>(std::floor(startStep)));
    mRawStepIndex = stepFloor;
    const int globalLen = std::clamp(mPattern.lengthSteps, 1, static_cast<int>(kNumSeqSteps));
    if (mLoopSingleBar) {
        mGlobalStepIndex = static_cast<int64_t>(barStart + positiveMod(stepFloor, static_cast<int>(kStepsPerBar)));
    } else {
        mGlobalStepIndex = stepFloor;
    }
    mCurrentGlobalStep = positiveMod(mGlobalStepIndex, globalLen);
    mWasPlaying = true;

    if (eventCount > 1) {
        sortEventsByOffset(outEvents, eventCount);
    }

    return eventCount;
}

void GrooveSequencer::fillEuclidean(GroovePattern& pattern,
                                    int lane,
                                    int pulses,
                                    int steps,
                                    int rotation) noexcept {
    if (lane < 0 || lane >= static_cast<int>(kNumPercLanes)) {
        return;
    }

    const int n = std::clamp(steps, 1, static_cast<int>(kMaxEuclideanSteps));
    const int k = std::clamp(pulses, 0, n);
    pattern.percLaneLength[static_cast<size_t>(lane)] = n;

    // Clear all steps across the full 512-step buffer first
    for (size_t s = 0; s < kNumSeqSteps; ++s) {
        pattern.percLanes[static_cast<size_t>(lane)][s].active = false;
    }

    if (k <= 0) {
        return;
    }

    // Stack-safe Bjorklund Euclidean buffer capped at kMaxEuclideanSteps (64)
    std::array<bool, kMaxEuclideanSteps> bits {};
    if (k >= n) {
        for (int i = 0; i < n; ++i) {
            bits[static_cast<size_t>(i)] = true;
        }
    } else {
        struct SeqBuf {
            std::array<uint8_t, kMaxEuclideanSteps> data {};
            int len { 0 };
        };

        std::array<SeqBuf, kMaxEuclideanSteps> groups {};
        for (int i = 0; i < n; ++i) {
            groups[static_cast<size_t>(i)].data[0] = (i < k) ? 1u : 0u;
            groups[static_cast<size_t>(i)].len = 1;
        }

        int numOnes = k;
        int numZeros = n - k;

        while (numZeros > 1) {
            const int pairs = std::min(numOnes, numZeros);
            for (int i = 0; i < pairs; ++i) {
                SeqBuf& dst = groups[static_cast<size_t>(i)];
                const SeqBuf& src = groups[static_cast<size_t>(numOnes + i)];
                for (int j = 0; j < src.len && dst.len < static_cast<int>(kMaxEuclideanSteps); ++j) {
                    dst.data[static_cast<size_t>(dst.len++)] = src.data[static_cast<size_t>(j)];
                }
            }

            if (numOnes > numZeros) {
                const int remCount = numOnes - pairs;
                numOnes = pairs;
                numZeros = remCount;
            } else {
                const int remCount = numZeros - pairs;
                for (int i = 0; i < remCount; ++i) {
                    groups[static_cast<size_t>(pairs + i)] = groups[static_cast<size_t>(numOnes + pairs + i)];
                }
                numOnes = pairs;
                numZeros = remCount;
            }
        }

        int writeIdx = 0;
        const int totalGroups = numOnes + numZeros;
        for (int g = 0; g < totalGroups && writeIdx < n; ++g) {
            const SeqBuf& seq = groups[static_cast<size_t>(g)];
            for (int j = 0; j < seq.len && writeIdx < n; ++j) {
                bits[static_cast<size_t>(writeIdx++)] = (seq.data[static_cast<size_t>(j)] != 0u);
            }
        }
    }

    const int rot = positiveMod(static_cast<int64_t>(rotation), n);
    for (int i = 0; i < n; ++i) {
        const int dstIdx = (i + rot) % n;
        PercStep& ps = pattern.percLanes[static_cast<size_t>(lane)][static_cast<size_t>(dstIdx)];
        ps.active = bits[static_cast<size_t>(i)];
        if (ps.active) {
            ps.velocity = (dstIdx == 0) ? 0.94f : 0.80f;
            ps.probability = 1.0f;
        }
    }
}

int GrooveSequencer::quantizeMidiNoteToScale(int midiNote, ScaleType scale, int rootNote) noexcept {
    const int clamped = std::clamp(midiNote, 0, 127);
    if (scale == ScaleType::Chromatic) {
        return clamped;
    }

    const int root = positiveMod(static_cast<int64_t>(rootNote), 12);
    // 12-bit scale pitch-class masks (bit k = semitone k above root)
    uint16_t mask = 0x0FFFu;
    switch (scale) {
        case ScaleType::Chromatic:       mask = 0x0FFFu; break;
        case ScaleType::Minor:           mask = (1u<<0)|(1u<<2)|(1u<<3)|(1u<<5)|(1u<<7)|(1u<<8)|(1u<<10); break;
        case ScaleType::Phrygian:        mask = (1u<<0)|(1u<<1)|(1u<<3)|(1u<<5)|(1u<<7)|(1u<<8)|(1u<<10); break;
        case ScaleType::Dorian:          mask = (1u<<0)|(1u<<2)|(1u<<3)|(1u<<5)|(1u<<7)|(1u<<9)|(1u<<10); break;
        case ScaleType::HarmonicMinor:   mask = (1u<<0)|(1u<<2)|(1u<<3)|(1u<<5)|(1u<<7)|(1u<<8)|(1u<<11); break;
        case ScaleType::MinorPentatonic: mask = (1u<<0)|(1u<<3)|(1u<<5)|(1u<<7)|(1u<<10); break;
        case ScaleType::Major:           mask = (1u<<0)|(1u<<2)|(1u<<4)|(1u<<5)|(1u<<7)|(1u<<9)|(1u<<11); break;
        case ScaleType::Lydian:          mask = (1u<<0)|(1u<<2)|(1u<<4)|(1u<<6)|(1u<<7)|(1u<<9)|(1u<<11); break;
        case ScaleType::WholeTone:       mask = (1u<<0)|(1u<<2)|(1u<<4)|(1u<<6)|(1u<<8)|(1u<<10); break;
        case ScaleType::Diminished:      mask = (1u<<0)|(1u<<2)|(1u<<3)|(1u<<5)|(1u<<6)|(1u<<8)|(1u<<9)|(1u<<11); break;
        default:                         mask = 0x0FFFu; break;
    }

    const int rel = positiveMod(static_cast<int64_t>(clamped - root), 12);
    if ((mask & (1u << rel)) != 0u) {
        return clamped;
    }

    // Search nearest scale tone (preferring downward resolution on ties)
    for (int dist = 1; dist <= 6; ++dist) {
        const int down = clamped - dist;
        if (down >= 0 && (mask & (1u << positiveMod(static_cast<int64_t>(down - root), 12))) != 0u) {
            return down;
        }
        const int up = clamped + dist;
        if (up <= 127 && (mask & (1u << positiveMod(static_cast<int64_t>(up - root), 12))) != 0u) {
            return up;
        }
    }
    return clamped;
}

} // namespace braun::hx64
