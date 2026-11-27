#pragma once

#include "DspMath.h"
#include "Hx64Types.h"

#include <array>
#include <cstdint>
#include <memory>

namespace braun::hx64 {

// Fixed-layout POD event emitted into caller-supplied stack arrays (zero heap allocations)
struct SeqEvent {
    SeqEventType type         { SeqEventType::PercTrigger };
    int          sampleOffset { 0 };
    int          lane         { 0 };     // PercTrigger: 0..3
    int          bassSlot     { -1 };    // -1 for perc/global, 0..3 for BassNoteOn / BassNoteOff / BassRateLock
    int          midiNote     { 36 };    // BassNoteOn / BassNoteOff: 0..127
    float        vel          { 0.85f }; // [0.0, 1.0]
    float        pitchLock    { 0.0f };  // PercTrigger: semitones [-24..+24]
    float        timbreLock   { 0.0f };  // PercTrigger: [-1..+1]
    float        morphLock    { -1.0f }; // PercTrigger: <0 global, [0..1] override
    bool         glide        { false }; // BassNoteOn: legato slide
    bool         accent       { false }; // BassNoteOn: emphasis
    int          rateLock     { -1 };    // BassNoteOn / BassRateLock: -1 unlocked, >= 0 RateDivision index
};

/**
 * GrooveSequencer: Sample-Accurate Up-to-32-Bar (512-Step) Multi-Slot Polymetric Groove & Bass Sequencer.
 *
 * Features:
 * - Zero heap allocations in audio paths, real-time safe, deterministic XorShift64* probability engine.
 * - Up to 32 bars (512 steps) with independent polymetric lengths:
 *   4 percussion lanes (percLaneLength[0..3]) + 4 independent bass slots (bassSlotLength[0..3]) in [1..512].
 * - Per-slot mute/solo routing with clean Note-Off release whenever a slot is muted or un-soloed mid-note.
 * - True held-out bass notes (BassStep::tie) across steps and bar boundaries without re-triggering.
 * - Musical 16th-note swing (masterSwing [0..0.75] delaying odd 16th steps up to 75% MPC groove).
 * - Per-step micro-timing offsets ([-0.25, +0.25] of a 16th step) scheduled sample-accurately
 *   including negative pre-grid nudges without missing or double-firing steps.
 * - Stack-safe Bjorklund Euclidean rhythm generator (fillEuclidean, up to 64 steps) on fixed stack arrays.
 * - Syncs seamlessly to external DAW host transport (hostPlaying + hostPpq) OR autonomous internal
 *   master clock.
 */
class GrooveSequencer {
public:
    static constexpr size_t kMaxEuclideanSteps = 64;

    GrooveSequencer() noexcept;

    void prepare(double sampleRate) noexcept;
    void reset() noexcept;

    void setPattern(const GroovePattern& pattern) noexcept;
    [[nodiscard]] const GroovePattern& getPattern() const noexcept { return mPattern; }

    // Zero-stack-copy empty pattern initialization & reset helpers
    static void initEmptyPattern(GroovePattern& out, int numBars = 1) noexcept;
    [[nodiscard]] static std::unique_ptr<GroovePattern> makeEmptyPatternHeap(int numBars = 1);
    void clearPattern(int numBars = 1) noexcept;

    void setSeed(uint64_t seed) noexcept;

    // Manual playing-bar selection & single-bar loop controls (RT-safe, 0 allocs)
    void setStartBar(int barIdx, bool seekIfPlaying = true) noexcept;
    void setLoopSingleBar(bool enabled) noexcept;
    [[nodiscard]] int  getStartBar() const noexcept      { return mStartBar; }
    [[nodiscard]] bool isLoopSingleBar() const noexcept  { return mLoopSingleBar; }

    // Generates sample-accurate SeqEvents for the upcoming block into outEvents[0..maxEvents-1].
    // Returns the number of events written (sorted ascending by sampleOffset).
    [[nodiscard]] int processBlock(SeqEvent* outEvents,
                                   int maxEvents,
                                   int numSamples,
                                   bool playing,
                                   float bpm,
                                   float swing,
                                   bool hostSynced = false,
                                   double hostPpq = 0.0) noexcept;

    // Current step & bar playheads for 60 FPS UI telemetry
    [[nodiscard]] int    getCurrentStep() const noexcept      { return mCurrentGlobalStep; }
    [[nodiscard]] int    getCurrentBar() const noexcept       { return mCurrentGlobalStep / static_cast<int>(kStepsPerBar); }
    [[nodiscard]] int    getCurrentStepInBar() const noexcept { return mCurrentGlobalStep % static_cast<int>(kStepsPerBar); }
    [[nodiscard]] int    getCurrentLaneStep(int lane) const noexcept;
    [[nodiscard]] int    getCurrentBassStep(int slot = 0) const noexcept;
    [[nodiscard]] double getStepPosition() const noexcept     { return mStepPos; }

    // True Bjorklund Euclidean rhythm generator (zero allocations, updates percLaneLength[lane])
    static void fillEuclidean(GroovePattern& pattern,
                              int lane,
                              int pulses,
                              int steps,
                              int rotation = 0) noexcept;

    // Utility: snap any MIDI note cleanly to a musical scale & root note
    [[nodiscard]] static int quantizeMidiNoteToScale(int midiNote, ScaleType scale, int rootNote) noexcept;

private:
    static void sanitizePattern(GroovePattern& pattern) noexcept;
    static void sortEventsByOffset(SeqEvent* events, int count) noexcept;
    void clampStartBar() noexcept;

    double   mSampleRate        { 48000.0 };
    double   mStepPos           { 0.0 };
    bool     mWasPlaying        { false };
    double   mLastHostStepStart { -1.0 };

    int      mStartBar          { 0 };
    bool     mLoopSingleBar     { false };
    bool     mPendingSeek       { false };
    bool     mPendingLoopToggle { false };

    int64_t  mRawStepIndex      { 0 };
    int64_t  mGlobalStepIndex   { 0 };
    int      mCurrentGlobalStep { 0 };

    // Duplicate-trigger guards & per-slot bass articulation tracking
    std::array<int64_t, kNumPercLanes> mLastFiredPercStep  { -1, -1, -1, -1 };
    std::array<int64_t, kNumBassSlots> mLastFiredBassStep  { -1, -1, -1, -1 };
    std::array<int,     kNumBassSlots> mActiveBassNote     { -1, -1, -1, -1 };
    std::array<int64_t, kNumBassSlots> mActiveBassStep     { -1, -1, -1, -1 };
    std::array<int,     kNumBassSlots> mActiveBassRateLock { -1, -1, -1, -1 };

    GroovePattern mPattern {};
    FastPRNG      mPrng { 0xA4F912C83B7E5019ULL };
    uint64_t      mSeed { 0xA4F912C83B7E5019ULL };
};

} // namespace braun::hx64
