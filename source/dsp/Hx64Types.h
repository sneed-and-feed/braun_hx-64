#pragma once

#include "DspMath.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace braun::hx64 {

// ============================================================================
// Core Compile-Time Architecture Constants
// ============================================================================
inline constexpr size_t kNumBassPartials     = 64;
inline constexpr size_t kNumPercPartials     = 16;
inline constexpr size_t kNumSpectralFrames   = 64;
inline constexpr size_t kNumCurvePoints      = 64;
inline constexpr size_t kNumWaveformBins     = 128;
inline constexpr size_t kMaxTransientSamples = 4096;   // ~85 ms @ 48 kHz
inline constexpr size_t kMaxRawSampleFrames  = 480000; // 10 s @ 48 kHz
inline constexpr size_t kMaxBassVoices       = 16;
inline constexpr size_t kNumBassSlots        = 4;    // 4 independent sequenced bass slots (B1..B4)
inline constexpr size_t kNumPercLanes        = 4;    // 0:Kick, 1:Snare/Rim, 2:Hat/Metal, 3:Foley/Modal
inline constexpr size_t kStepsPerBar         = 16;
inline constexpr size_t kMaxSeqBars          = 32;
inline constexpr size_t kNumSeqSteps         = kMaxSeqBars * kStepsPerBar; // 512
inline constexpr size_t kMaxMsegNodes        = 16;
inline constexpr size_t kScopeBufferSize     = 256;
inline constexpr size_t kNumSampleSlots      = 2;    // Slot A (0) and Slot B (1)
inline constexpr size_t kEventQueueCapacity  = 256;

// ============================================================================
// Strongly-Typed Parameter Choice Enums
// ============================================================================
enum class ScaleType : int {
    Chromatic       = 0,
    Minor           = 1,
    Phrygian        = 2,
    Dorian          = 3,
    HarmonicMinor   = 4,
    MinorPentatonic = 5,
    Major           = 6,
    Lydian          = 7,
    WholeTone       = 8,
    Diminished      = 9
};
inline constexpr int kNumScaleTypes = 10;

enum class BassVoiceMode : int {
    MonoLegato = 0,
    Poly8      = 1
};
inline constexpr int kNumBassVoiceModes = 2;

enum class BassChordMode : int {
    Single   = 0,
    Octave   = 1,
    Power5th = 2,
    Minor7th = 3,
    Minor9th = 4
};
inline constexpr int kNumBassChordModes = 5;

enum class BaseSpectrumType : int {
    Saw     = 0,
    Square  = 1,
    Reese   = 2,
    Pulse   = 3,
    FmBell  = 4,
    SampleA = 5,
    MorphAB = 6
};
inline constexpr int kNumBaseSpectrumTypes = 7;

enum class SubOctaveMode : int {
    SameOctave  = 0, // 0 oct (fundamental)
    SubMinusOne = 1  // -1 oct dedicated pure sine sub
};
inline constexpr int kNumSubOctaveModes = 2;

enum class ManifoldType : int {
    ChladniPlate = 0,
    StiffBeam    = 1,
    VocalFormant = 2,
    PoincareHorn = 3,
    DiffusePlate = 4,
    SampleModal  = 5
};
inline constexpr int kNumManifoldTypes = 6;

enum class MaterialType : int {
    Wood        = 0,
    Glass       = 1,
    Steel       = 2,
    Brass       = 3,
    Nylon       = 4,
    MicroGlitch = 5
};
inline constexpr int kNumMaterialTypes = 6;

enum class StereoSpreadMode : int {
    Mono        = 0,
    GoldenAngle = 1,
    OddEven     = 2,
    ReeseDetune = 3
};
inline constexpr int kNumStereoSpreadModes = 4;

enum class SpectralFilterMode : int {
    LP24         = 0,
    LP96Brick    = 1,
    BandPass     = 2,
    VowelFormant = 3,
    Comb         = 4,
    Phaser       = 5
};
inline constexpr int kNumSpectralFilterModes = 6;

enum class SpectralFmRatio : int {
    Half    = 0, // 0.5x
    One     = 1, // 1.0x
    OneHalf = 2, // 1.5x
    Two     = 3, // 2.0x
    Three   = 4, // 3.0x
    Four    = 5, // 4.0x
    Phi     = 6, // 1.618034x (Golden Ratio)
    Inharm  = 7  // 2.718282x (Metallic Inharmonic)
};
inline constexpr int kNumSpectralFmRatios = 8;

[[nodiscard]] inline constexpr float spectralFmRatioValue(SpectralFmRatio ratio) noexcept {
    switch (ratio) {
        case SpectralFmRatio::Half:    return 0.5f;
        case SpectralFmRatio::One:     return 1.0f;
        case SpectralFmRatio::OneHalf: return 1.5f;
        case SpectralFmRatio::Two:     return 2.0f;
        case SpectralFmRatio::Three:   return 3.0f;
        case SpectralFmRatio::Four:    return 4.0f;
        case SpectralFmRatio::Phi:     return kPhi;
        case SpectralFmRatio::Inharm:  return 2.7182818f;
        default:                       return 2.0f;
    }
}

enum class WobbleShapePreset : int {
    SineWub    = 0,
    Sharkfin   = 1,
    SawDrop    = 2,
    TripletWob = 3,
    RiddimChop = 4,
    NeuroSwell = 5,
    Stutter    = 6,
    Pluck      = 7
};
inline constexpr int kNumWobbleShapePresets = 8;

enum class RateDivision : int {
    Div4_1   = 0,  // 4 bars  (0.0625 cycles/beat)
    Div2_1   = 1,  // 2 bars  (0.125 cycles/beat)
    Div1_1   = 2,  // 1 bar   (0.25 cycles/beat)
    Div1_2   = 3,  // 1/2     (0.5 cycles/beat)
    Div1_2T  = 4,  // 1/2T    (0.75 cycles/beat)
    Div1_4   = 5,  // 1/4     (1.0 cycle/beat)
    Div1_4D  = 6,  // 1/4D    (0.6667 cycles/beat)
    Div1_4T  = 7,  // 1/4T    (1.5 cycles/beat)
    Div1_8   = 8,  // 1/8     (2.0 cycles/beat)
    Div1_8D  = 9,  // 1/8D    (1.3333 cycles/beat)
    Div1_8T  = 10, // 1/8T    (3.0 cycles/beat)
    Div1_16  = 11, // 1/16    (4.0 cycles/beat)
    Div1_16T = 12, // 1/16T   (6.0 cycles/beat)
    Div1_32  = 13, // 1/32    (8.0 cycles/beat)
    Div1_64  = 14, // 1/64    (16.0 cycles/beat)
    FreeHz   = 15  // Unsynced Free Hz
};
inline constexpr int kNumRateDivisions = 16;

// Returns MSEG cycles per quarter-note beat (0.0 for FreeHz)
[[nodiscard]] inline constexpr double rateDivisionCyclesPerBeat(RateDivision div) noexcept {
    switch (div) {
        case RateDivision::Div4_1:   return 0.0625;
        case RateDivision::Div2_1:   return 0.125;
        case RateDivision::Div1_1:   return 0.25;
        case RateDivision::Div1_2:   return 0.5;
        case RateDivision::Div1_2T:  return 0.75;
        case RateDivision::Div1_4:   return 1.0;
        case RateDivision::Div1_4D:  return 2.0 / 3.0;
        case RateDivision::Div1_4T:  return 1.5;
        case RateDivision::Div1_8:   return 2.0;
        case RateDivision::Div1_8D:  return 4.0 / 3.0;
        case RateDivision::Div1_8T:  return 3.0;
        case RateDivision::Div1_16:  return 4.0;
        case RateDivision::Div1_16T: return 6.0;
        case RateDivision::Div1_32:  return 8.0;
        case RateDivision::Div1_64:  return 16.0;
        case RateDivision::FreeHz:   return 0.0;
        default:                     return 2.0;
    }
}

enum class WobbleDest : int {
    SpecCutoff   = 0,
    FormantVowel = 1,
    MorphAB      = 2,
    FramePos     = 3,
    SpectralFm   = 4,
    ZdfCutoff    = 5,
    ModalWarp    = 6,
    BassLevel    = 7
};
inline constexpr int kNumWobbleDests = 8;

enum class LorenzDest : int {
    MorphAndFrame   = 0,
    FormantAndShift = 1,
    ModalAndDetune  = 2,
    SpecFmAndBlur   = 3,
    CutoffAndRes    = 4
};
inline constexpr int kNumLorenzDests = 5;

enum class ZdfFilterMode : int {
    LP12        = 0,
    LP24Fat     = 1,
    LpNotch     = 2,
    DoubleNotch = 3,
    BP24        = 4,
    HP24        = 5
};
inline constexpr int kNumZdfFilterModes = 6;

enum class GrimeMode : int {
    TubeAsym   = 0,
    Wavefold   = 1,
    HardScream = 2,
    OctaveFuzz = 3,
    BitSrr     = 4
};
inline constexpr int kNumGrimeModes = 5;

enum class SpaceMode : int {
    DimensionChorus = 0,
    DubEchoSync     = 1,
    MetallicSlap    = 2
};
inline constexpr int kNumSpaceModes = 3;

// ============================================================================
// Analyzed Sample Payload (Cache-Aligned, Immutable Once Published)
// ============================================================================
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

struct alignas(32) SpectralSampleData {
    bool   valid            { false };
    bool   isModalMode      { false };
    float  detectedF0Hz     { 110.0f };
    float  harmonicityScore { 1.0f };
    double sourceSampleRate { 48000.0 };

    // Extracted attack transient (stereo PCM, raised-cosine faded tail)
    int transientLength { 0 };
    std::array<float, kMaxTransientSamples> transientL {};
    std::array<float, kMaxTransientSamples> transientR {};

    // Time-evolving stereo partial tables: [frame][partial]
    std::array<std::array<float, kNumBassPartials>, kNumSpectralFrames> ampL {};
    std::array<std::array<float, kNumBassPartials>, kNumSpectralFrames> ampR {};
    std::array<std::array<float, kNumBassPartials>, kNumSpectralFrames> freqRatio {};
    std::array<float, kNumBassPartials> modalDecayRates {}; // per-partial damping alpha_k (1/s)

    // Ultra-style extracted pitch (semitone delta relative to detectedF0Hz) & amplitude (0..1) curves
    std::array<float, kNumCurvePoints> pitchCurveSemi {};
    std::array<float, kNumCurvePoints> ampCurve {};

    // Normalized [0..1] full untrimmed audio file peak waveform envelope for WYSIWYG Sample Lab display
    std::array<float, kNumWaveformBins> waveformPreview {};

    // Fixed-size UTF-8 display label (zero heap allocation)
    std::array<char, 64> sampleName {};

    void clear() noexcept {
        valid = false;
        isModalMode = false;
        detectedF0Hz = 110.0f;
        harmonicityScore = 1.0f;
        sourceSampleRate = 48000.0;
        transientLength = 0;
        transientL.fill(0.0f);
        transientR.fill(0.0f);
        for (size_t f = 0; f < kNumSpectralFrames; ++f) {
            ampL[f].fill(0.0f);
            ampR[f].fill(0.0f);
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                freqRatio[f][k] = static_cast<float>(k + 1);
            }
        }
        modalDecayRates.fill(2.0f);
        pitchCurveSemi.fill(0.0f);
        ampCurve.fill(1.0f);
        waveformPreview.fill(0.0f);
        sampleName.fill('\0');
    }
};

// ============================================================================
// LockFreeSampleSlot: Wait-Free Atomic Reader / Non-RT Publisher for Slot A/B
// Uses a pre-allocated triple-buffer backing store (allocated once in ctor,
// strictly 0 allocations and 0 locks on the audio thread) plus a producer-side
// mirror for thread-safe UI inspection and DAW state serialization.
// ============================================================================
class LockFreeSampleSlot {
public:
    LockFreeSampleSlot()
        : mBuffers(std::make_unique<std::array<SpectralSampleData, 3>>()),
          mSerializationMirror(std::make_unique<SpectralSampleData>()) {
        for (auto& buf : *mBuffers) {
            buf.clear();
        }
        mSerializationMirror->clear();
    }

    LockFreeSampleSlot(const LockFreeSampleSlot&) = delete;
    LockFreeSampleSlot& operator=(const LockFreeSampleSlot&) = delete;

    // Non-RT thread (background SampleAnalyzer or state loader):
    // Publishes a new immutable SpectralSampleData payload atomically.
    void publish(const SpectralSampleData& data) {
        const std::lock_guard<std::mutex> lock(mProducerMutex);
        (*mBuffers)[mWriteIdx] = data;
        *mSerializationMirror = data;

        const uint32_t prev = mMiddleState.exchange(mWriteIdx | kDirtyBit, std::memory_order_acq_rel);
        mWriteIdx = prev & kIndexMask;
        mHasValidData.store(data.valid, std::memory_order_release);
        mGeneration.fetch_add(1, std::memory_order_release);
    }

    // Non-RT thread: clears the slot to an empty/invalid payload.
    void clear() {
        SpectralSampleData empty;
        empty.clear();
        publish(empty);
    }

    // Real-time audio thread ONLY: strictly wait-free, zero allocations, zero locks.
    // Call once per processBlock (or whenever refreshing) to obtain the latest published buffer.
    [[nodiscard]] const SpectralSampleData& acquireForAudio() noexcept {
        const uint32_t mid = mMiddleState.load(std::memory_order_relaxed);
        if ((mid & kDirtyBit) != 0u) {
            const uint32_t prev = mMiddleState.exchange(mReadIdx, std::memory_order_acq_rel);
            mReadIdx = prev & kIndexMask;
        }
        return (*mBuffers)[mReadIdx];
    }

    // Real-time audio thread ONLY: returns the currently pinned audio buffer without swapping.
    [[nodiscard]] const SpectralSampleData& currentForAudio() const noexcept {
        return (*mBuffers)[mReadIdx];
    }

    // Non-RT thread (UI / getStateInformation): copies latest published data safely
    // without touching the audio thread's active read buffer.
    void copyPublished(SpectralSampleData& out) const {
        const std::lock_guard<std::mutex> lock(mProducerMutex);
        out = *mSerializationMirror;
    }

    [[nodiscard]] bool hasValidData() const noexcept {
        return mHasValidData.load(std::memory_order_acquire);
    }

    [[nodiscard]] uint64_t getGeneration() const noexcept {
        return mGeneration.load(std::memory_order_acquire);
    }

private:
    static constexpr uint32_t kIndexMask = 0x3u;
    static constexpr uint32_t kDirtyBit  = 0x4u;

    std::unique_ptr<std::array<SpectralSampleData, 3>> mBuffers;
    std::unique_ptr<SpectralSampleData> mSerializationMirror;
    mutable std::mutex mProducerMutex;

    uint32_t mWriteIdx { 1u };
    alignas(64) std::atomic<uint32_t> mMiddleState { 2u };
    alignas(64) uint32_t mReadIdx { 0u };

    std::atomic<bool>     mHasValidData { false };
    std::atomic<uint64_t> mGeneration   { 0u };
};

// ============================================================================
// Raw Stereo Sample Playback, A/B Combiner & Clean Dry Bypass Structures
// ============================================================================
enum class SampleCombineMode : int {
    Crossfade = 0, // Constant-power A <-> B blend via morph_ab
    Layer     = 1, // Simultaneous A + B stack balanced via morph_ab
    Splice    = 2, // Slot A attack/body transitioning into Slot B tail at morph_ab split
    RingMod   = 3, // Stereo ring-mod / AM fusion of A & B scaled by morph_ab
    Vocode    = 4, // Cross-synthesis vocoder: Modulator spectral envelope shapes Carrier
    CrossFm   = 5  // Cross-phase/frequency modulation between Modulator & Carrier
};
inline constexpr int kNumSampleCombineModes = 6;

struct RawSampleConfig {
    float             rawBlend    { 0.0f };  // 0 = pure additive resynth, 1 = pure raw stereo audio
    SampleCombineMode combineMode { SampleCombineMode::Crossfade };
    float             fxSend      { 1.0f };  // 0 = clean dry bypass (straight to limiter), 1 = full ZDF/Grime/OTT/Space
    bool              loopEnabled { false }; // Slot A loop
    bool              keyTrack    { true };  // Slot A key-track (false = exact 1:1 original pitch/speed)
    float             gainA       { 1.0f };  // [0.0, 2.0] per-slot A volume trim
    float             gainB       { 1.0f };  // [0.0, 2.0] per-slot B volume trim
    float             tuneA       { 0.0f };  // [-24.0, +24.0] per-slot A semitone tuning
    float             tuneB       { 0.0f };  // [-24.0, +24.0] per-slot B semitone tuning
    bool              swapRoles   { false }; // swaps Modulator<->Carrier in Vocode / CrossFm / Splice
    bool              loopB       { false }; // Slot B loop
    bool              keyTrackB   { true };  // Slot B key-track
    float             vocFocus    { 0.65f }; // [0.0, 1.0] spectral formant contrast
    float             vocShift    { 0.0f };  // [-12.0, +12.0] vocoder formant band shift
    float             vocGrit     { 0.25f }; // [0.0, 1.0] modulator HF throat rasp/sibilance
};

struct RawSampleBuffer {
    bool               valid        { false };
    double             sampleRate   { 48000.0 };
    int                numFrames    { 0 };
    float              detectedF0Hz { 130.81f };
    std::vector<float> left;
    std::vector<float> right;

    void clear() {
        valid        = false;
        sampleRate   = 48000.0;
        numFrames    = 0;
        detectedF0Hz = 130.81f;
        left.clear();
        right.clear();
    }
};

// ============================================================================
// LockFreeRawSampleSlot: Wait-Free Triple-Buffered Raw Stereo PCM Slot (A/B)
// Worker thread writes & resizes inactive slot off audio thread then publishes
// atomically; audio thread calls acquireForAudio() / currentForAudio() with
// strictly 0 heap allocations and 0 locks.
// ============================================================================
class LockFreeRawSampleSlot {
public:
    LockFreeRawSampleSlot() {
        for (auto& slot : mSlots) {
            slot.clear();
        }
    }

    LockFreeRawSampleSlot(const LockFreeRawSampleSlot&) = delete;
    LockFreeRawSampleSlot& operator=(const LockFreeRawSampleSlot&) = delete;

    // Non-RT thread: publishes a new immutable RawSampleBuffer payload atomically.
    void publish(RawSampleBuffer&& data) {
        const std::lock_guard<std::mutex> lock(mProducerMutex);
        const bool isValid = data.valid && data.numFrames > 0
                             && data.left.size() >= static_cast<size_t>(data.numFrames)
                             && data.right.size() >= static_cast<size_t>(data.numFrames);
        mSlots[mWriteIdx] = std::move(data);
        mSlots[mWriteIdx].valid = isValid;

        const uint32_t prev = mMiddleState.exchange(mWriteIdx | kDirtyBit, std::memory_order_acq_rel);
        mWriteIdx = prev & kIndexMask;
        mHasValidData.store(isValid, std::memory_order_release);
        mGeneration.fetch_add(1, std::memory_order_release);
    }

    void publish(const RawSampleBuffer& data) {
        RawSampleBuffer copy = data;
        publish(std::move(copy));
    }

    // Non-RT thread: clears the slot to an empty/invalid payload.
    void clear() {
        RawSampleBuffer empty;
        empty.clear();
        publish(std::move(empty));
    }

    // Real-time audio thread ONLY: strictly wait-free, zero allocations, zero locks.
    [[nodiscard]] const RawSampleBuffer& acquireForAudio() noexcept {
        const uint32_t mid = mMiddleState.load(std::memory_order_relaxed);
        if ((mid & kDirtyBit) != 0u) {
            const uint32_t prev = mMiddleState.exchange(mReadIdx, std::memory_order_acq_rel);
            mReadIdx = prev & kIndexMask;
        }
        return mSlots[mReadIdx];
    }

    // Real-time audio thread ONLY: returns currently pinned audio buffer without swapping.
    [[nodiscard]] const RawSampleBuffer& currentForAudio() const noexcept {
        return mSlots[mReadIdx];
    }

    [[nodiscard]] bool hasValidData() const noexcept {
        return mHasValidData.load(std::memory_order_acquire);
    }

    [[nodiscard]] uint64_t getGeneration() const noexcept {
        return mGeneration.load(std::memory_order_acquire);
    }

private:
    static constexpr uint32_t kIndexMask = 0x3u;
    static constexpr uint32_t kDirtyBit  = 0x4u;

    std::array<RawSampleBuffer, 3> mSlots {};
    mutable std::mutex mProducerMutex;

    uint32_t mWriteIdx { 1u };
    alignas(64) std::atomic<uint32_t> mMiddleState { 2u };
    alignas(64) uint32_t mReadIdx { 0u };

    std::atomic<bool>     mHasValidData { false };
    std::atomic<uint64_t> mGeneration   { 0u };
};

// ============================================================================
// MSEG Modulation Curve Structures
// ============================================================================
struct MsegNode {
    float time         { 0.0f }; // Normalized cycle position [0.0, 1.0]
    float value        { 0.0f }; // Output amplitude [0.0, 1.0]
    float curveTension { 0.0f }; // Segment curve tension [-1.0, +1.0], 0 = linear
};

struct MsegCurveData {
    int numNodes { 3 };
    std::array<MsegNode, kMaxMsegNodes> nodes {{
        { 0.0f, 0.0f, 0.0f },
        { 0.5f, 1.0f, 0.0f },
        { 1.0f, 0.0f, 0.0f }
    }};
    bool isCustom { false };
    bool oneShot  { false }; // false = looping wobble LFO, true = 1-shot triggered envelope
};

// ============================================================================
// Dual-Part 16-Step Polymetric & Parameter-Locked Groove Sequencer Structures
// ============================================================================
enum class SeqEventType : int {
    PercTrigger  = 0,
    BassNoteOn   = 1,
    BassNoteOff  = 2,
    BassRateLock = 3
};

struct PercStep {
    bool  active        { false };
    float velocity      { 0.85f }; // [0.0, 1.0]
    float microTiming   { 0.0f };  // [-0.25, +0.25] fraction of one 16th-note step
    float probability   { 1.0f };  // [0.0, 1.0]
    float pitchLockSemi { 0.0f };  // [-24.0, +24.0] per-step semitone pitch lock
    float timbreLock    { 0.0f };  // [-1.0, +1.0] per-step modal/exciter timbre offset
    float morphLock     { -1.0f }; // < 0 = follow global; [0.0, 1.0] = per-step sample morph override
};

struct BassStep {
    bool  gate           { false };
    int   midiNote       { 36 };    // C2 default bass note
    float velocity       { 0.90f }; // [0.0, 1.0]
    bool  slide          { false }; // Legato pitch glide
    bool  accent         { false }; // Accent emphasis
    int   wobbleRateLock { -1 };    // -1 = unlocked (global), >= 0 = RateDivision enum index
    bool  tie            { false }; // Held-out note continuation across steps & bar lines
};

struct BassSlotTone {
    bool  enabled          { true };  // Slot active (not muted)
    bool  solo             { false }; // Slot solo flag
    int   spectrumOverride { -1 };    // -1=Follow Patch; 0..6=Saw/Square/Reese/Pulse/FmBell/SampleA/MorphAB; 7=Pure Sub Sine; 8=Raw A/B
    int   transposeSemi    { 0 };     // [-24, +24]
    float level            { 1.0f };  // [0.0, 1.5]
    float pan              { 0.0f };  // [-1.0, +1.0]
    float cutoffOffsetOct  { 0.0f };  // [-4.0, +4.0]
    float resOffset        { 0.0f };  // [-0.5, +0.5]
    float decayScale       { 1.0f };  // [0.15, 3.0]
    float subBlend         { 1.0f };  // [0.0, 1.0]
    float fmOffset         { 0.0f };  // [0.0, 1.0]
    float modalOffset      { 0.0f };  // [0.0, 1.0]
};

namespace detail {
constexpr std::array<BassSlotTone, kNumBassSlots> makeDefaultBassTones() noexcept {
    return {{
        // Slot 0 (B1 MAIN): follows patch tone cleanly
        { true, false, -1,  0, 1.00f,  0.00f, 0.00f, 0.00f, 1.00f, 1.00f, 0.00f, 0.00f },
        // Slot 1 (B2 REESE): warm left-panned Reese layer
        { true, false,  2,  0, 0.88f, -0.24f, 0.45f, 0.05f, 0.85f, 0.25f, 0.00f, 0.00f },
        // Slot 2 (B3 ACID): bright +12st right-panned Pulse acid counterline
        { true, false,  3, 12, 0.82f,  0.28f, 0.80f, 0.22f, 0.42f, 0.00f, 0.00f, 0.00f },
        // Slot 3 (B4 FM STAB): crisp +12st FM bell/modal stab layer
        { true, false,  4, 12, 0.78f, -0.12f, 1.10f, 0.10f, 0.35f, 0.00f, 0.35f, 0.08f }
    }};
}
} // namespace detail

struct GroovePattern {
    std::array<std::array<PercStep, kNumSeqSteps>, kNumPercLanes> percLanes {};
    std::array<std::array<BassStep, kNumSeqSteps>, kNumBassSlots> bassSlots {};
    std::array<int, kNumPercLanes> percLaneLength { 16, 16, 16, 16 }; // 1..512 polymetric perc lengths
    std::array<int, kNumBassSlots> bassSlotLength { 16, 16, 16, 16 }; // 1..512 polymetric bass slot lengths
    std::array<BassSlotTone, kNumBassSlots> bassTones { detail::makeDefaultBassTones() };
    int   numBars      { 1 };                                         // 1..32 bars
    int   lengthSteps  { static_cast<int>(kStepsPerBar) };            // default 16 (1 bar)
    float defaultBpm   { 140.0f };
    float defaultSwing { 0.0f };
    std::array<char, 40> name {};
};

// ============================================================================
// 60 FPS Lock-Free UI Telemetry Frame
// ============================================================================
struct VisualizerFrame {
    std::array<float, kNumBassPartials> partialEnergyL {};
    std::array<float, kNumBassPartials> partialEnergyR {};
    std::array<float, kScopeBufferSize> scopeL {};
    std::array<float, kScopeBufferSize> scopeR {};
    std::array<float, kNumPercLanes>    percActivity {};
    float wobble1Value       { 0.0f };
    float wobble1Phase       { 0.0f };
    float wobble2Value       { 0.0f };
    float wobble2Phase       { 0.0f };
    float lorenzNormX        { 0.0f };
    float lorenzNormY        { 0.0f };
    float lorenzNormZ        { 0.0f };
    float duckGainReduction  { 0.0f };
    float ottGainReductionDb { 0.0f };
    float outputRmsL         { 0.0f };
    float outputRmsR         { 0.0f };
    int   currentSeqStep     { 0 };
    bool  seqPlaying         { false };
    int   activeBassVoices   { 0 };
    int   activeMidiNote     { -1 };
};

// ============================================================================
// Complete POD DSP Parameter Block (All 86 APVTS Parameters + Custom Mask)
// ============================================================================
namespace detail {
constexpr std::array<float, kNumBassPartials> makeUnityPartialMask() noexcept {
    std::array<float, kNumBassPartials> mask {};
    for (size_t i = 0; i < kNumBassPartials; ++i) {
        mask[i] = 1.0f;
    }
    return mask;
}
} // namespace detail

struct alignas(64) Hx64Parameters {
    // Deck 00: Global / Groove Clock (9 params)
    bool      powerState     { true };
    float     masterBpm      { 140.0f };
    float     masterSwing    { 0.0f };
    bool      seqPlaying     { false };
    ScaleType scaleType      { ScaleType::Minor };
    int       rootNote       { 0 }; // 0=C .. 11=B
    float     kickDuckAmount { 0.35f };
    float     masterTrimDb   { 0.0f };
    bool      limiterEnable  { true };

    // Deck 01: Performance Macros (4 params)
    float macroWobble  { 0.50f };
    float macroGrime   { 0.30f };
    float macroFormant { 0.25f };
    float macroModal   { 0.15f };

    // Deck 02: Part B — 64-Partial Additive & Modal Core (21 params)
    float            bassLevel        { 0.80f };
    BassVoiceMode    bassVoiceMode    { BassVoiceMode::MonoLegato };
    BassChordMode    bassChordMode    { BassChordMode::Single };
    float            bassGlideMs      { 25.0f };
    BaseSpectrumType baseSpectrum     { BaseSpectrumType::Saw };
    bool             subLockEnable    { true };
    float            subLevel         { 0.70f };
    SubOctaveMode    subOctave        { SubOctaveMode::SameOctave };
    float            framePosition    { 0.0f };
    float            frameSpeed       { 1.0f };
    float            morphAb          { 0.0f };
    float            pitchCurveAmt    { 0.50f };
    float            ampCurveAmt      { 0.50f };
    float            transientMix     { 0.35f };
    float            modalWarp        { 0.0f };
    ManifoldType     manifoldType     { ManifoldType::ChladniPlate };
    float            harmonicStretch  { 1.0f };
    float            oddEvenTilt      { 0.0f };
    StereoSpreadMode stereoSpreadMode { StereoSpreadMode::GoldenAngle };
    float            stereoWidth      { 0.65f };
    float            partialDetune    { 0.15f };

    // Deck 03: Part B — Spectral Sculptor (8 params)
    SpectralFilterMode specFilterMode  { SpectralFilterMode::LP24 };
    float              specCutoff      { 1600.0f };
    float              specResonance   { 0.30f };
    float              formantVowel    { 0.0f };
    float              formantShift    { 0.0f };
    float              spectralFmDepth { 0.0f };
    SpectralFmRatio    spectralFmRatio { SpectralFmRatio::Two };
    float              spectralBlur    { 0.0f };

    // Deck 04: Modulation & Wobble Hub (17 params)
    WobbleShapePreset wobble1Shape   { WobbleShapePreset::SineWub };
    RateDivision      wobble1RateDiv { RateDivision::Div1_8 };
    float             wobble1FreeHz  { 2.0f };
    float             wobble1Depth   { 0.60f };
    WobbleDest        wobble1Dest    { WobbleDest::SpecCutoff };
    WobbleShapePreset wobble2Shape   { WobbleShapePreset::Sharkfin };
    RateDivision      wobble2RateDiv { RateDivision::Div1_4 };
    float             wobble2Depth   { 0.25f };
    WobbleDest        wobble2Dest    { WobbleDest::FormantVowel };
    float             lorenzRate     { 0.60f };
    float             lorenzChaos    { 0.50f };
    float             lorenzDepth    { 0.20f };
    LorenzDest        lorenzDest     { LorenzDest::MorphAndFrame };
    float             bassAttack     { 0.005f };
    float             bassDecay      { 0.35f };
    float             bassSustain    { 0.85f };
    float             bassRelease    { 0.12f };

    // Deck 05: Part B — Grime, Space & Dynamics Chain (10 params)
    ZdfFilterMode zdfFilterMode  { ZdfFilterMode::LP24Fat };
    float         zdfCutoff      { 12000.0f };
    float         zdfResonance   { 0.20f };
    GrimeMode     grimeMode      { GrimeMode::TubeAsym };
    float         grimeDrive     { 0.25f };
    float         grimeTone      { 0.55f };
    bool          grimeSubBypass { true };
    float         ottSmash       { 0.30f };
    SpaceMode     spaceMode      { SpaceMode::DimensionChorus };
    float         chorusMix      { 0.20f }; // Shared Space Mix (APVTS ID: chorus_mix)

    // Deck 06: Part A — Micro-Percussion Engine (19 params)
    float percMasterLevel { 0.80f };
    float percGrimeDrive  { 0.20f };
    float percRoomMix     { 0.15f };
    float kickPitch       { 50.0f };
    float kickDecay       { 0.32f };
    float kickPunch       { 0.70f };
    float kickLevel       { 0.90f };
    float snarePitch      { 210.0f };
    float snareDecay      { 0.18f };
    float snareSnap       { 0.65f };
    float snareLevel      { 0.80f };
    float hatPitch        { 7500.0f };
    float hatDecay        { 0.06f };
    float hatMetal        { 0.60f };
    float hatLevel        { 0.65f };
    float foleyPitch      { 520.0f };
    float foleyDecay      { 0.22f };
    float foleyModal      { 0.50f };
    float foleyLevel      { 0.70f };

    // Auxiliary non-APVTS DSP state (custom drawn harmonic mask & modal material)
    MaterialType modalMaterial { MaterialType::Steel };
    std::array<float, kNumBassPartials> partialMask { detail::makeUnityPartialMask() };
};

// ============================================================================
// Captured Per-Slot Sound Patch Snapshot (B1..B4 Independent Patch + FX + MSEGs)
// ============================================================================
struct CapturedSlotPatch {
    bool                         active { false };
    std::array<char, 40>         name {};
    Hx64Parameters               params {};
    RawSampleConfig              rawCfg {};
    std::array<MsegCurveData, 2> msegs {};
};
using CapturedSlotPatchBank = std::array<CapturedSlotPatch, kNumBassSlots>;

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace braun::hx64
