#pragma once

#include "BassEngine.h"
#include "DspMath.h"
#include "GrimeFxChain.h"
#include "GrooveSequencer.h"
#include "Hx64Presets.h"
#include "Hx64Types.h"
#include "LorenzAttractor.h"
#include "PercEngine.h"
#include "WobbleMseg.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace braun::hx64 {

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

// ============================================================================
// Lock-Free SPSC Event Payload for UI / MIDI -> Audio Thread Communication
// ============================================================================
struct EngineEvent {
    enum class Type : uint8_t {
        NoteOn           = 0,
        NoteOff          = 1,
        AllNotesOff      = 2,
        PercTrigger      = 3,
        PitchBend        = 4,
        WobbleRateSwitch = 5,
        SeqSelectBar     = 6,
        SeqLoopBar       = 7
    };

    Type  type   { Type::NoteOn };
    int   intA   { 0 };     // midiNote / perc lane / wobbleIdx (0 or 1)
    int   intB   { 0 };     // legatoGlide (0/1) / RateDivision index
    float floatA { 0.0f };  // velocity / pitchBendSemi
    float floatB { 0.0f };  // pitchLockSemi
    float floatC { 0.0f };  // timbreLock
    float floatD { -1.0f }; // morphLock (<0 = global morphAb)
};

// ============================================================================
// Hx64Engine: Master Real-Time Audio Coordinator for BRAUN HX-64
//
// Coordinates Part A (4-Lane Micro-Percussion), Part B (64-Partial Stereo
// Additive & Modal Bass Synth), Dual Tempo-Synced / 1-Shot Wobble MSEGs,
// 3D RK4 Lorenz Attractor, Sample-Accurate Polymetric Groove Sequencer,
// Wait-Free Sample Slot A/B Resynthesis, and Grime + OTT + Space + Sidechain
// + Hermite True-Peak Master Chain.
//
// Strict Guarantees:
// - ZERO heap allocations in processBlock (chunks arbitrary block sizes via
//   preallocated 2048-sample member buffers).
// - Exactly ONE ScopedNoDenormals per processBlock.
// - Lock-free / wait-free UI & Sample Slot handoffs.
// ============================================================================
class alignas(64) Hx64Engine {
public:
    static constexpr size_t kMaxBlockSize         = 2048;
    static constexpr size_t kModSubBlockSize      = 64;
    static constexpr size_t kEventQueueMask       = kEventQueueCapacity - 1;
    static constexpr size_t kMaxSeqEventsPerChunk = 256;

    Hx64Engine();
    ~Hx64Engine() noexcept = default;

    Hx64Engine(const Hx64Engine&) = delete;
    Hx64Engine& operator=(const Hx64Engine&) = delete;

    // Lifecycle
    void prepare(double sampleRate, int maxBlockSize = 512);
    void reset() noexcept;

    // Parameter block update (called on audio thread before processBlock, or off-thread when idle)
    void setParameters(const Hx64Parameters& params) noexcept;
    [[nodiscard]] const Hx64Parameters& getParameters() const noexcept { return mParams; }

    // Lock-free SPSC event queue pushes (callable safely from UI / message thread)
    bool enqueueNoteOn(int midi, float vel, bool legatoGlide = false) noexcept;
    bool enqueueNoteOff(int midi) noexcept;
    bool enqueueAllNotesOff() noexcept;
    bool enqueuePercTrigger(int lane,
                            float vel,
                            float pitchLock = 0.0f,
                            float timbreLock = 0.0f,
                            float morphLock = -1.0f) noexcept;
    bool enqueuePitchBend(float semitones) noexcept;
    bool enqueueWobbleRateSwitch(int wobbleIdx, RateDivision rateDiv) noexcept;
    bool enqueueSeqSelectBar(int barIdx, bool seekIfPlaying = true) noexcept;
    bool enqueueSeqLoopBar(bool enabled) noexcept;

    [[nodiscard]] int  getSeqStartBar() const noexcept     { return mSeqStartBarMirror.load(std::memory_order_acquire); }
    [[nodiscard]] bool isSeqLoopSingleBar() const noexcept { return mSeqLoopBarMirror.load(std::memory_order_acquire); }

    [[nodiscard]] bool hasPendingEvents() const noexcept {
        return mQueueReadHead.load(std::memory_order_acquire)
            != mQueueWriteHead.load(std::memory_order_acquire);
    }

    // Direct audio-thread event handlers (for sample-accurate MIDI dispatch inside audio callback)
    void flushPendingEventsAndControl() noexcept;
    void handleNoteOn(int midi, float vel, bool legatoGlide = false, int bassSlot = -1) noexcept;
    void handleNoteOff(int midi, int bassSlot = -1) noexcept;
    void handleAllNotesOff() noexcept;
    void handlePercTrigger(int lane,
                           float vel,
                           float pitchLock = 0.0f,
                           float timbreLock = 0.0f,
                           float morphLock = -1.0f) noexcept;
    void handlePitchBend(float semitones) noexcept;
    void handleWobbleRateSwitch(int wobbleIdx, RateDivision rateDiv) noexcept;

    // Thread-safe atomic / triple-buffered state setters (callable from UI / message / state threads)
    void setMsegCurve(int wobbleIdx, const MsegCurveData& curve) noexcept;
    void setGroovePattern(const GroovePattern& pattern) noexcept;
    void clearGroovePattern(int numBars = 1) noexcept;
    void setPartialMask(const std::array<float, kNumBassPartials>& mask) noexcept;
    void applyFactoryPreset(size_t index, bool preserveTransport = false) noexcept;
    void setRawSampleConfig(const RawSampleConfig& cfg) noexcept;
    void setCapturedSlotPatch(int slot, const CapturedSlotPatch& patch) noexcept;
    void clearCapturedSlotPatch(int slot) noexcept;
    void clearAllCapturedSlotPatches() noexcept;

    // Thread-safe mirrors for DAW state serialization & UI initial sync
    [[nodiscard]] MsegCurveData getMsegCurveSnapshot(int wobbleIdx) const noexcept;
    [[nodiscard]] GroovePattern getGroovePatternSnapshot() const noexcept;
    void copyGroovePatternSnapshot(GroovePattern& out) const noexcept;
    [[nodiscard]] std::array<float, kNumBassPartials> getPartialMaskSnapshot() const noexcept;
    [[nodiscard]] RawSampleConfig getRawSampleConfigSnapshot() const noexcept;
    void copyCapturedSlotPatchesSnapshot(CapturedSlotPatchBank& out) const noexcept;

    // Sample Slot A (0) / Slot B (1) wait-free accessors for AsyncSampleLoader & state recall
    [[nodiscard]] LockFreeSampleSlot& getSampleSlot(int slotIdx) noexcept {
        const size_t idx = (slotIdx == 1) ? 1u : 0u;
        return mSampleSlots[idx];
    }
    [[nodiscard]] const LockFreeSampleSlot& getSampleSlot(int slotIdx) const noexcept {
        const size_t idx = (slotIdx == 1) ? 1u : 0u;
        return mSampleSlots[idx];
    }

    // Raw Stereo PCM Sample Slot A (0) / Slot B (1) wait-free accessors
    [[nodiscard]] LockFreeRawSampleSlot& getRawSampleSlot(int slotIdx) noexcept {
        const size_t idx = (slotIdx == 1) ? 1u : 0u;
        return mRawSampleSlots[idx];
    }
    [[nodiscard]] const LockFreeRawSampleSlot& getRawSampleSlot(int slotIdx) const noexcept {
        const size_t idx = (slotIdx == 1) ? 1u : 0u;
        return mRawSampleSlots[idx];
    }

    // Hard real-time audio block processing (overwrites outL and outR)
    // Strictly ZERO heap allocations, 1 ScopedNoDenormals at entry, wait-free.
    void processBlock(float* outL,
                      float* outR,
                      int numSamples,
                      bool hostPlaying = false,
                      double hostPpq = 0.0,
                      double hostBpm = 0.0) noexcept;

    // Wait-free 60 FPS telemetry frame snapshot for WebView2 / Native UI
    [[nodiscard]] VisualizerFrame getVisualizerFrame() const noexcept;

    // Non-RT offline helper for EXPORT 4-BAR lossless WAV rendering.
    // Runs on an isolated snapshot copy so live audio never stutters.
    void renderLoopOffline(int bars,
                           double sampleRate,
                           std::vector<float>& outL,
                           std::vector<float>& outR) const;

    // Direct subsystem read-only inspection (useful for diagnostics & unit tests)
    [[nodiscard]] const BassEngine&      getBassEngine() const noexcept      { return mBassEngine; }
    [[nodiscard]] const PercEngine&      getPercEngine() const noexcept      { return mPercEngine; }
    [[nodiscard]] const GrooveSequencer& getGrooveSequencer() const noexcept { return mSequencer; }
    [[nodiscard]] const WobbleMseg&      getWobble1() const noexcept         { return mWobble1; }
    [[nodiscard]] const WobbleMseg&      getWobble2() const noexcept         { return mWobble2; }
    [[nodiscard]] const LorenzAttractor& getLorenz() const noexcept          { return mLorenz; }
    [[nodiscard]] const GrimeFxChain&    getGrimeFxChain() const noexcept    { return mGrimeFx; }

private:
    // Lock-free wait-free triple buffer (inline storage, zero heap allocations)
    template <typename T>
    class InlineTripleBuffer {
    public:
        InlineTripleBuffer() noexcept = default;

        void resetAll(const T& val) noexcept {
            const std::lock_guard<std::mutex> lock(mProducerMutex);
            mSlots[0] = val;
            mSlots[1] = val;
            mSlots[2] = val;
            mMirror   = val;
            mWriteIdx = 1u;
            mMiddleState.store(2u, std::memory_order_release);
            mReadIdx = 0u;
        }

        // Non-RT producer push (mutex guards concurrent UI/state writers; reader stays strictly wait-free)
        void publish(const T& val) noexcept {
            const std::lock_guard<std::mutex> lock(mProducerMutex);
            mSlots[mWriteIdx] = val;
            mMirror = val;
            const uint32_t prev = mMiddleState.exchange(mWriteIdx | kDirtyBit, std::memory_order_acq_rel);
            mWriteIdx = prev & kIndexMask;
        }

        // Single-producer wait-free push (used by audio thread -> UI telemetry, strictly zero locks!)
        void publishWaitFree(const T& val) noexcept {
            mSlots[mWriteIdx] = val;
            const uint32_t prev = mMiddleState.exchange(mWriteIdx | kDirtyBit, std::memory_order_acq_rel);
            mWriteIdx = prev & kIndexMask;
        }

        // Wait-free consumer acquire; returns true if new data was swapped in
        bool consumeIfDirty(T& out) const noexcept {
            const uint32_t mid = mMiddleState.load(std::memory_order_relaxed);
            if ((mid & kDirtyBit) != 0u) {
                const uint32_t prev = mMiddleState.exchange(mReadIdx, std::memory_order_acq_rel);
                mReadIdx = prev & kIndexMask;
                out = mSlots[mReadIdx];
                return true;
            }
            return false;
        }

        // Wait-free consumer read latest snapshot (always returns latest committed buffer)
        [[nodiscard]] T readLatest() const noexcept {
            const uint32_t mid = mMiddleState.load(std::memory_order_relaxed);
            if ((mid & kDirtyBit) != 0u) {
                const uint32_t prev = mMiddleState.exchange(mReadIdx, std::memory_order_acq_rel);
                mReadIdx = prev & kIndexMask;
            }
            return mSlots[mReadIdx];
        }

        // Non-RT mirror read for state serialization without racing the consumer
        [[nodiscard]] T readMirror() const noexcept {
            const std::lock_guard<std::mutex> lock(mProducerMutex);
            return mMirror;
        }

    private:
        static constexpr uint32_t kIndexMask = 0x3u;
        static constexpr uint32_t kDirtyBit  = 0x4u;

        std::array<T, 3> mSlots {};
        T                mMirror {};
        mutable std::mutex mProducerMutex;

        uint32_t                      mWriteIdx { 1u };
        alignas(64) mutable std::atomic<uint32_t> mMiddleState { 2u };
        alignas(64) mutable uint32_t  mReadIdx { 0u };
    };

    // Heap-backed wait-free triple buffer for large payloads (e.g. 72 KB 32-bar GroovePattern):
    // Allocates once in constructor; strictly 0 RT heap allocs, 0 RT stack copies, 0 locks on audio thread!
    template <typename T>
    class HeapTripleBuffer {
    public:
        HeapTripleBuffer()
            : mSlots(std::make_unique<std::array<T, 3>>()),
              mMirror(std::make_unique<T>()) {}

        HeapTripleBuffer(const HeapTripleBuffer&) = delete;
        HeapTripleBuffer& operator=(const HeapTripleBuffer&) = delete;

        void resetAll(const T& val) noexcept {
            const std::lock_guard<std::mutex> lock(mProducerMutex);
            (*mSlots)[0] = val;
            (*mSlots)[1] = val;
            (*mSlots)[2] = val;
            *mMirror     = val;
            mWriteIdx    = 1u;
            mMiddleState.store(2u, std::memory_order_release);
            mReadIdx     = 0u;
        }

        // Non-RT producer push (mutex guards concurrent UI/state writers; reader stays strictly wait-free)
        void publish(const T& val) noexcept {
            const std::lock_guard<std::mutex> lock(mProducerMutex);
            (*mSlots)[mWriteIdx] = val;
            *mMirror = val;
            const uint32_t prev = mMiddleState.exchange(mWriteIdx | kDirtyBit, std::memory_order_acq_rel);
            mWriteIdx = prev & kIndexMask;
        }

        // Non-RT atomic read-modify-write on mirror + wait-free publish (zero stack copies / zero allocs)
        template <typename Fn>
        void modifyAndPublish(Fn&& fn) noexcept {
            const std::lock_guard<std::mutex> lock(mProducerMutex);
            fn(*mMirror);
            (*mSlots)[mWriteIdx] = *mMirror;
            const uint32_t prev = mMiddleState.exchange(mWriteIdx | kDirtyBit, std::memory_order_acq_rel);
            mWriteIdx = prev & kIndexMask;
        }

        // Wait-free RT audio-thread acquire: returns nullptr if clean, or pointer to stable read slot if dirty.
        // Zero stack copies, zero heap allocations, single relaxed atomic load on the clean fast path!
        [[nodiscard]] const T* acquireIfDirty() const noexcept {
            const uint32_t mid = mMiddleState.load(std::memory_order_relaxed);
            if ((mid & kDirtyBit) != 0u) {
                const uint32_t prev = mMiddleState.exchange(mReadIdx, std::memory_order_acq_rel);
                mReadIdx = prev & kIndexMask;
                return &(*mSlots)[mReadIdx];
            }
            return nullptr;
        }

        // Non-RT zero-stack-copy mirror read into caller-supplied destination
        void copyMirror(T& out) const noexcept {
            const std::lock_guard<std::mutex> lock(mProducerMutex);
            out = *mMirror;
        }

        [[nodiscard]] T readMirror() const noexcept {
            const std::lock_guard<std::mutex> lock(mProducerMutex);
            return *mMirror;
        }

    private:
        static constexpr uint32_t kIndexMask = 0x3u;
        static constexpr uint32_t kDirtyBit  = 0x4u;

        std::unique_ptr<std::array<T, 3>> mSlots;
        std::unique_ptr<T>                mMirror;
        mutable std::mutex                mProducerMutex;

        uint32_t                                  mWriteIdx { 1u };
        alignas(64) mutable std::atomic<uint32_t> mMiddleState { 2u };
        alignas(64) mutable uint32_t              mReadIdx { 0u };
    };

    bool enqueueEvent(const EngineEvent& ev) noexcept;
    void drainEventQueue() noexcept;
    void syncPendingControlState() noexcept;
    void syncBassSlotModes() noexcept;
    void routeModulationForWobbles(const Hx64Parameters& eff,
                                   const WobbleMseg& wob1,
                                   const WobbleMseg& wob2,
                                   float wob1Val,
                                   float wob2Val,
                                   BassModInputs& outBassMod,
                                   float& outZdfCutoffModOct) const noexcept;
    void routeModulation(const Hx64Parameters& eff,
                         float wob1Val,
                         float wob2Val,
                         BassModInputs& outBassMod,
                         float& outZdfCutoffModOct) const noexcept;
    void processChunk(float* outL,
                      float* outR,
                      int chunkLen,
                      const Hx64Parameters& eff,
                      bool hostPlaying,
                      double hostPpq,
                      const SpectralSampleData* slotA,
                      const SpectralSampleData* slotB,
                      const RawSampleBuffer* rawA,
                      const RawSampleBuffer* rawB) noexcept;

    double mSampleRate   { 48000.0 };
    int    mMaxBlockSize { 512 };

    // Core DSP Subsystems
    BassEngine      mBassEngine;
    PercEngine      mPercEngine;
    WobbleMseg      mWobble1;
    WobbleMseg      mWobble2;
    LorenzAttractor mLorenz;
    GrooveSequencer mSequencer;
    GrimeFxChain    mGrimeFx;

    // Wait-free Sample Slots A (0) and B (1) (Additive + Raw Stereo PCM)
    std::array<LockFreeSampleSlot, kNumSampleSlots>    mSampleSlots {};
    std::array<LockFreeRawSampleSlot, kNumSampleSlots> mRawSampleSlots {};

    // Active audio-thread parameters & change tracking
    Hx64Parameters mParams {};
    RawSampleConfig mRawSampleConfig {};
    std::array<float, kNumBassPartials> mCustomPartialMask { detail::makeUnityPartialMask() };
    bool mUseCustomPartialMask { false };

    std::array<WobbleShapePreset, 2> mLastWobbleShape { WobbleShapePreset::SineWub, WobbleShapePreset::Sharkfin };
    std::array<RateDivision, 2>      mLastParamRateDiv { RateDivision::Div1_8, RateDivision::Div1_4 };
    std::array<RateDivision, 2>      mRateOverride { RateDivision::Div1_8, RateDivision::Div1_4 };
    std::array<bool, 2>              mRateOverrideActive { false, false };
    int                              mSeqRateLock { -1 };
    std::array<int, kNumBassSlots>   mSlotSeqRateLock { -1, -1, -1, -1 };
    bool                             mWasSeqPlaying { false };
    std::atomic<int>                 mSeqStartBarMirror { 0 };
    std::atomic<bool>                mSeqLoopBarMirror  { false };

    // Lock-free SPSC Event Queue (256 capacity)
    std::array<EngineEvent, kEventQueueCapacity> mEventQueue {};
    alignas(64) std::atomic<size_t> mQueueWriteHead { 0 };
    alignas(64) std::atomic<size_t> mQueueReadHead  { 0 };

    // Triple-buffered non-RT -> RT control updates
    std::array<InlineTripleBuffer<MsegCurveData>, 2>        mPendingMseg {};
    HeapTripleBuffer<GroovePattern>                         mPendingPattern {};
    InlineTripleBuffer<std::array<float, kNumBassPartials>> mPendingPartialMask {};
    InlineTripleBuffer<RawSampleConfig>                     mPendingRawConfig {};

    struct CapturedSlotBankPayload {
        CapturedSlotPatchBank                  bank {};
        std::array<uint32_t, kNumBassSlots>    revs {};
    };
    HeapTripleBuffer<CapturedSlotBankPayload>               mPendingCapturedPatches {};
    CapturedSlotPatchBank                                   mCapturedPatches {};
    std::array<uint32_t, kNumBassSlots>                     mCapturedRevs {};
    std::array<bool, kNumBassSlots>                         mCapturedActiveMask {};

    // Independent per-slot FX chains & Wobble MSEGs for captured patches (preallocated in ctor, 0 RT allocs)
    std::array<std::unique_ptr<GrimeFxChain>, kNumBassSlots> mSlotFx {};
    std::array<WobbleMseg, kNumBassSlots>                    mSlotWobble1 {};
    std::array<WobbleMseg, kNumBassSlots>                    mSlotWobble2 {};
    std::array<int, kNumBassSlots>                           mSlotFxTailSamples {};

    // Triple-buffered RT -> UI 60 FPS telemetry frame
    InlineTripleBuffer<VisualizerFrame> mVisualizerBuffer {};

    // Fixed preallocated scratch buffers (zero RT allocations for arbitrary block sizes)
    alignas(32) std::array<float, kMaxBlockSize> mBassBufL {};
    alignas(32) std::array<float, kMaxBlockSize> mBassBufR {};
    alignas(32) std::array<float, kMaxBlockSize> mDryRawBufL {};
    alignas(32) std::array<float, kMaxBlockSize> mDryRawBufR {};
    alignas(32) std::array<float, kMaxBlockSize> mSlotBassBufL {};
    alignas(32) std::array<float, kMaxBlockSize> mSlotBassBufR {};
    alignas(32) std::array<float, kMaxBlockSize> mSlotDryRawBufL {};
    alignas(32) std::array<float, kMaxBlockSize> mSlotDryRawBufR {};
    alignas(32) std::array<float, kMaxBlockSize> mPercBufL {};
    alignas(32) std::array<float, kMaxBlockSize> mPercBufR {};
    alignas(32) std::array<float, kMaxBlockSize> mKickEnvBuf {};
    std::array<SeqEvent, kMaxSeqEventsPerChunk>  mSeqEventsBuf {};

    // Scope history ring & smoothed output RMS meters
    std::array<float, kScopeBufferSize> mScopeRingL {};
    std::array<float, kScopeBufferSize> mScopeRingR {};
    size_t mScopeWritePos { 0 };
    float  mOutputRmsL    { 0.0f };
    float  mOutputRmsR    { 0.0f };
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace braun::hx64
