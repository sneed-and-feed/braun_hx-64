#pragma once

#include "AdditivePartialBank64.h"
#include "DspMath.h"
#include "Hx64Types.h"
#include "ModalManifolds.h"
#include "SpectralFilters.h"

#include <array>
#include <cstdint>

namespace braun::hx64 {

// ============================================================================
// Real-Time Modulation Input Bus for BassEngine
// Fed per-block (or per-sub-block) from Wobble MSEGs, Lorenz Attractor & Macros.
// ============================================================================
struct BassModInputs {
    float specCutoffOffsetOct { 0.0f }; // Octaves offset added to specCutoff (e.g. [-6, +6])
    float formantVowelOffset  { 0.0f }; // Additive offset to formantVowel [-1, +1]
    float formantShiftSemi    { 0.0f }; // Additive semitone shift to formantShift [-12, +12]
    float morphAbOffset       { 0.0f }; // Additive offset to morphAb [-1, +1]
    float framePosOffset      { 0.0f }; // Additive offset to framePosition [-1, +1]
    float spectralFmOffset    { 0.0f }; // Additive offset to spectralFmDepth [-1, +1]
    float modalWarpOffset     { 0.0f }; // Additive offset to modalWarp [-1, +1]
    float panOffset           { 0.0f }; // Stereo pan/angle offset [-1, +1]

    // Extended modulation lanes (neutral defaults for full Lorenz/Wobble matrix support)
    float specResOffset       { 0.0f }; // Additive offset to specResonance [-1, +1]
    float spectralBlurOffset  { 0.0f }; // Additive offset to spectralBlur [-1, +1]
    float partialDetuneOffset { 0.0f }; // Additive offset to partialDetune [-1, +1]
    float bassLevelScale      { 1.0f }; // Multiplicative gain mod [0, 2] (WobbleDest::BassLevel)
};

// ============================================================================
// BassEngine
// Open-ended 64-partial stereo additive & modal synthesizer supporting both
// filthy mono-gliding dubstep/neuro wobbles and 8-voice polyphonic microhouse /
// tech-house stabs, chords, and Ultra-style sample resynthesis & A<->B morphing.
// Strictly zero heap allocations in audio paths.
// ============================================================================
class BassEngine {
public:
    static constexpr size_t kMaxStealFadeSlots = 4;
    static constexpr size_t kMaxHeldNotes      = 16;

    BassEngine() noexcept = default;

    void prepare(double sampleRate, int maxBlockSize) noexcept;
    void reset() noexcept;

    void noteOn(int midi, float vel, bool legatoGlide = false, int bassSlot = -1) noexcept;
    void noteOff(int midi, int bassSlot = -1) noexcept;
    void allNotesOff() noexcept;
    void setPitchBend(float semitones) noexcept;

    // Optional pre-noteOn configuration helper (also updated automatically from params in processBlock)
    void setVoiceAndChordMode(BassVoiceMode voiceMode, BassChordMode chordMode) noexcept;
    void setSlotModes(const std::array<BassVoiceMode, kNumBassSlots>& voiceModes,
                      const std::array<BassChordMode, kNumBassSlots>& chordModes,
                      const std::array<bool, kNumBassSlots>& useChordStack) noexcept;

    // Renders stereo bass output into outL and outR (overwrites buffers).
    // slotA and slotB may be nullptr or invalid; safe fallback is automatic.
    // Optional trailing parameters enable stereo raw PCM playback, A/B combine modes,
    // clean dry-bypass routing (dryRawOutL/R bypasses GrimeFxChain), per-slot BassSlotTone overrides,
    // and per-bus filtering:
    //   busFilter == -2 (default): render ALL voices & steal slots (backward compatible).
    //   busFilter == -1:           render live keyboard + uncaptured sequencer slots.
    //   busFilter in [0..3]:       render ONLY voices & steal slots belonging to sequencer slot busFilter.
    void processBlock(float* outL,
                      float* outR,
                      int numSamples,
                      const Hx64Parameters& params,
                      const BassModInputs& mod,
                      const SpectralSampleData* slotA,
                      const SpectralSampleData* slotB,
                      float* dryRawOutL = nullptr,
                      float* dryRawOutR = nullptr,
                      const RawSampleConfig* rawCfg = nullptr,
                      const RawSampleBuffer* rawA = nullptr,
                      const RawSampleBuffer* rawB = nullptr,
                      const std::array<BassSlotTone, kNumBassSlots>* slotTones = nullptr,
                      int busFilter = -2,
                      const std::array<bool, kNumBassSlots>* capturedMask = nullptr) noexcept;

    // Copies smoothed 64-partial stereo energies for 60 FPS UI telemetry.
    void getPartialEnergies(std::array<float, kNumBassPartials>& outL,
                            std::array<float, kNumBassPartials>& outR) const noexcept;

    [[nodiscard]] int  getActiveVoiceCount() const noexcept;
    [[nodiscard]] int  getActiveMidiNote() const noexcept;
    [[nodiscard]] bool hasActiveVoicesForSlot(int slot) const noexcept;

private:
    enum class EnvStage : int {
        Idle    = 0,
        Attack  = 1,
        Decay   = 2,
        Sustain = 3,
        Release = 4
    };

    struct BassVoice {
        AdditivePartialBank64 bank {};

        bool     active             { false };
        bool     gate               { false };
        int      bassSlot           { -1 };   // -1 = live keyboard/MIDI; 0..3 = sequencer bass slot B1..B4
        int      midiNote           { 36 };
        int      rootMidiNote       { 36 };
        int      chordIntervalSemi  { 0 };
        float    chordVoiceScale    { 1.0f };
        float    velocity           { 0.9f };
        uint64_t ageOrder           { 0 };

        float    currentMidiPitch   { 36.0f };
        float    targetMidiPitch    { 36.0f };
        double   noteElapsedSec     { 0.0 };

        // Per-voice ADSR state
        EnvStage envStage           { EnvStage::Idle };
        float    envLevel           { 0.0f };
        float    releaseStartLevel  { 0.0f };

        // 5 ms Hann de-click fade-in on voice stealing
        int      stealFadeInPos     { 0 };
        int      stealFadeInLen     { 0 };

        // Stereo Attack Transient state (sample PCM or dual-layer tactile synthetic exciter)
        double   transientReadPos   { 0.0 };
        bool     transientActive    { false };
        float    synthKnockPhase    { 0.0f };
        float    synthKnockEnv      { 0.0f };
        float    synthSnapPhaseA    { 0.0f };
        float    synthSnapPhaseB    { 0.0f };
        float    synthSnapEnv       { 0.0f };
        uint32_t synthSnapRng       { 0x9E3779B9u };
        int      synthTransientSamp { 0 };

        // Raw Stereo PCM Playback & A/B Combiner State (zero heap allocations)
        double   rawPosA            { 0.0 };
        double   rawPosB            { 0.0 };
        bool     rawPosInitialized  { false };
        float    lastRawFrameAnchor { 0.0f };
        bool     rawDoneA           { false };
        bool     rawDoneB           { false };
        bool     spliceInB          { false };
        double   spliceXfadePos     { 0.0 };
        float    crossFmLpL         { 0.0f };
        float    crossFmLpR         { 0.0f };
        float    lastRawBlend       { 0.0f };
        float    lastFxSend         { 1.0f };
        float    lastMorphAb        { 0.0f };
        float    lastShiftedMidi    { 36.0f };

        void reset() noexcept {
            bank.reset();
            active             = false;
            gate               = false;
            bassSlot           = -1;
            midiNote           = 36;
            rootMidiNote       = 36;
            chordIntervalSemi  = 0;
            chordVoiceScale    = 1.0f;
            velocity           = 0.9f;
            ageOrder           = 0;
            currentMidiPitch   = 36.0f;
            targetMidiPitch    = 36.0f;
            noteElapsedSec     = 0.0;
            envStage           = EnvStage::Idle;
            envLevel           = 0.0f;
            releaseStartLevel  = 0.0f;
            stealFadeInPos     = 0;
            stealFadeInLen     = 0;
            transientReadPos   = 0.0;
            transientActive    = false;
            synthKnockPhase    = 0.0f;
            synthKnockEnv      = 0.0f;
            synthSnapPhaseA    = 0.0f;
            synthSnapPhaseB    = 0.0f;
            synthSnapEnv       = 0.0f;
            synthSnapRng       = 0x9E3779B9u;
            synthTransientSamp = 0;
            rawPosA            = 0.0;
            rawPosB            = 0.0;
            rawPosInitialized  = false;
            lastRawFrameAnchor = 0.0f;
            rawDoneA           = false;
            rawDoneB           = false;
            spliceInB          = false;
            spliceXfadePos     = 0.0;
            crossFmLpL         = 0.0f;
            crossFmLpR         = 0.0f;
            lastRawBlend       = 0.0f;
            lastFxSend         = 1.0f;
            lastMorphAb        = 0.0f;
            lastShiftedMidi    = 36.0f;
        }
    };

    // Dedicated 5 ms Hann crossfade-out slot for click-free LRU voice stealing
    struct StealFadeSlot {
        AdditivePartialBank64 bank {};
        bool  active        { false };
        int   bassSlot      { -1 };
        float startGain     { 0.0f };
        int   fadePos       { 0 };
        int   fadeLen       { 0 };

        // Continuing raw stereo sample state for click-free 5 ms Hann crossfade on stolen raw voices
        double rawPosA      { 0.0 };
        double rawPosB      { 0.0 };
        bool   rawDoneA     { false };
        bool   rawDoneB     { false };
        bool   spliceInB    { false };
        double spliceXfadePos { 0.0 };
        float  crossFmLpL   { 0.0f };
        float  crossFmLpR   { 0.0f };
        float  midiPitch    { 48.0f };
        float  morphAb      { 0.0f };
        float  rawBlend     { 0.0f };
        float  fxSend       { 1.0f };

        void reset() noexcept {
            bank.reset();
            active         = false;
            bassSlot       = -1;
            startGain      = 0.0f;
            fadePos        = 0;
            fadeLen        = 0;
            rawPosA        = 0.0;
            rawPosB        = 0.0;
            rawDoneA       = false;
            rawDoneB       = false;
            spliceInB      = false;
            spliceXfadePos = 0.0;
            crossFmLpL     = 0.0f;
            crossFmLpR     = 0.0f;
            midiPitch      = 48.0f;
            morphAb        = 0.0f;
            rawBlend       = 0.0f;
            fxSend         = 1.0f;
        }
    };

    // Precomputed per-block ADSR coefficients (hoists all std::exp() out of per-sample inner loops!)
    struct AdsrCoeffs {
        float attackStep   { 0.004f };
        float decayCoeff   { 0.0003f };
        float sustainLevel { 0.85f };
        float sustainCoeff { 0.0014f };
        float releaseCoeff { 0.0008f };
    };

    // Zero-allocation Cascaded 4th-Order 24-Band Stereo TPT Spectral Vocoder (65 Hz .. 13500 Hz)
    // Two cascaded 2nd-order TPT BP stages per band (Q = 3.2/stage -> sharp -12 dB/oct skirts),
    // 8-sample decimated contrast/shift/formant-normalized band gains, and 3.2 kHz HF throat rasp pass.
    // Precomputes all tan()/exp() coefficients in prepare(); strictly zero trig or allocs in audio path.
    class StereoVocoder24 {
    public:
        static constexpr size_t kNumBands        = 24;
        static constexpr float  kBandQ           = 2.8f;
        static constexpr float  kBandK           = 1.0f / kBandQ;
        static constexpr int    kGainUpdateStride = 8;

        void prepare(double sampleRate) noexcept;
        void reset() noexcept;

        void processSubBlock(const float* modL,
                             const float* modR,
                             const float* carL,
                             const float* carR,
                             float* outL,
                             float* outR,
                             int subLen,
                             float morph01,
                             float vocFocus,
                             float vocShift,
                             float vocGrit) noexcept;

    private:
        void updateBandGains(float vocFocus, float vocShift) noexcept;

        std::array<float, kNumBands> mA1 {};
        std::array<float, kNumBands> mA2 {};
        std::array<float, kNumBands> mA3 {};
        std::array<float, kNumBands> mWarmWeight {};

        // Cascaded 4th-order TPT SVF states (Stage 1 & Stage 2) for stereo Modulator & Carrier banks
        std::array<float, kNumBands> mMod1Ic1L {};
        std::array<float, kNumBands> mMod1Ic2L {};
        std::array<float, kNumBands> mMod1Ic1R {};
        std::array<float, kNumBands> mMod1Ic2R {};
        std::array<float, kNumBands> mMod2Ic1L {};
        std::array<float, kNumBands> mMod2Ic2L {};
        std::array<float, kNumBands> mMod2Ic1R {};
        std::array<float, kNumBands> mMod2Ic2R {};

        std::array<float, kNumBands> mCar1Ic1L {};
        std::array<float, kNumBands> mCar1Ic2L {};
        std::array<float, kNumBands> mCar1Ic1R {};
        std::array<float, kNumBands> mCar1Ic2R {};
        std::array<float, kNumBands> mCar2Ic1L {};
        std::array<float, kNumBands> mCar2Ic2L {};
        std::array<float, kNumBands> mCar2Ic1R {};
        std::array<float, kNumBands> mCar2Ic2R {};

        // Rectified envelope followers & 8-sample decimated band gains
        std::array<float, kNumBands> mEnvModL {};
        std::array<float, kNumBands> mEnvModR {};
        std::array<float, kNumBands> mEnvCarL {};
        std::array<float, kNumBands> mEnvCarR {};
        std::array<float, kNumBands> mBandGainL {};
        std::array<float, kNumBands> mBandGainR {};

        // 1-pole ~3.2 kHz HPF for Modulator unvoiced throat rasp / sibilance pass (vocGrit)
        float mGritHpAlpha  { 0.70f };
        float mGritPrevInL  { 0.0f };
        float mGritPrevInR  { 0.0f };
        float mGritHpOutL   { 0.0f };
        float mGritHpOutR   { 0.0f };

        int   mGainUpdateCounter { 0 };
        float mModAttackCoeff    { 0.005f };
        float mModReleaseCoeff   { 0.001f };
        float mCarEnvCoeff       { 0.002f };
    };

    static int getChordIntervals(BassChordMode mode, std::array<int, 5>& outIntervals) noexcept;

    int  allocatePolyVoiceIndex(bool forLive = true, int requestingSlot = -1) noexcept;
    void pushStealFadeOut(const BassVoice& stolen) noexcept;
    void triggerVoiceFresh(BassVoice& voice,
                           int rootMidi,
                           int noteMidi,
                           int intervalSemi,
                           float chordScale,
                           float vel,
                           bool wasStolen,
                           int bassSlot = -1) noexcept;

    void pushHeldNote(int midi, float vel) noexcept;
    void removeHeldNote(int midi) noexcept;

    void renderVoiceSubBlock(BassVoice& voice,
                             float* accumL,
                             float* accumR,
                             float* dryAccumL,
                             float* dryAccumR,
                             float* vocModAccumL,
                             float* vocModAccumR,
                             float* vocCarAccumL,
                             float* vocCarAccumR,
                             int subLen,
                             const Hx64Parameters& params,
                             const AdsrCoeffs& adsr,
                             const BassModInputs& mod,
                             const SpectralSampleData* slotA,
                             const SpectralSampleData* slotB,
                             const RawSampleConfig& rawCfg,
                             float effectiveRawBlend,
                             const RawSampleBuffer* rawA,
                             const RawSampleBuffer* rawB,
                             const std::array<BassSlotTone, kNumBassSlots>* slotTones,
                             bool singleSlotSynthVocode = false) noexcept;

    void renderStealSlotSubBlock(StealFadeSlot& slot,
                                 float* accumL,
                                 float* accumR,
                                 float* dryAccumL,
                                 float* dryAccumR,
                                 float* vocModAccumL,
                                 float* vocModAccumR,
                                 float* vocCarAccumL,
                                 float* vocCarAccumR,
                                 int subLen,
                                 const RawSampleConfig& rawCfg,
                                 const RawSampleBuffer* rawA,
                                 const RawSampleBuffer* rawB,
                                 bool singleSlotSynthVocode = false) noexcept;

    void stepSingleSlotVocodeRaw(double& posA,
                                 double& posB,
                                 bool& doneA,
                                 bool& doneB,
                                 double voiceMidi,
                                 const RawSampleConfig& cfg,
                                 const RawSampleBuffer* rawA,
                                 const RawSampleBuffer* rawB,
                                 float& outL,
                                 float& outR) const noexcept;

    void stepCombinedRawSample(double& posA,
                               double& posB,
                               bool& doneA,
                               bool& doneB,
                               bool& spliceInB,
                               double& spliceXfadePos,
                               float& crossFmLpL,
                               float& crossFmLpR,
                               double voiceMidi,
                               float morph01,
                               const RawSampleConfig& cfg,
                               const RawSampleBuffer* rawA,
                               const RawSampleBuffer* rawB,
                               float& outL,
                               float& outR) const noexcept;

    void stepVocodeStreams(double& posA,
                           double& posB,
                           bool& doneA,
                           bool& doneB,
                           double voiceMidi,
                           const RawSampleConfig& cfg,
                           const RawSampleBuffer* rawA,
                           const RawSampleBuffer* rawB,
                           float& outModL,
                           float& outModR,
                           float& outCarL,
                           float& outCarR) const noexcept;

    void buildBaseSpectrumAndRatios(const BassVoice& voice,
                                    BaseSpectrumType voiceBaseSpectrum,
                                    bool voicePureSubSine,
                                    float framePos,
                                    float effectiveMorph,
                                    float effectiveModalWarp,
                                    const Hx64Parameters& params,
                                    const RawSampleConfig& rawCfg,
                                    const SpectralSampleData* slotA,
                                    const SpectralSampleData* slotB,
                                    float* outRatios64,
                                    float* outAmpL64,
                                    float* outAmpR64,
                                    float& outExtraReeseDetune,
                                    float& outExtraSpectralFm) const noexcept;

    float evaluateTransientStereo(BassVoice& voice,
                                  BaseSpectrumType voiceBaseSpectrum,
                                  const Hx64Parameters& params,
                                  float effectiveMorph,
                                  const SpectralSampleData* slotA,
                                  const SpectralSampleData* slotB,
                                  float& outL,
                                  float& outR) const noexcept;

    float advanceAdsrSample(BassVoice& voice, const AdsrCoeffs& adsr) const noexcept;

    double mSampleRate       { 48000.0 };
    float  mSampleRateF      { 48000.0f };
    float  mInvSampleRateF   { 1.0f / 48000.0f };
    float  mCrossFmLpAlpha     { 0.42f };   // ~4.2 kHz 1-pole LPF on CrossFm modulator
    float  mAdsrSustainCoeff   { 0.0014f }; // Precomputed 15 ms sustain smoother coeff
    float  mKnockDecayCoeff    { 0.9972f }; // ~7.5 ms tau -> ~11 ms punchy body knock decay
    float  mSnapDecayCoeff     { 0.9926f }; // ~2.8 ms tau -> ~6 ms crisp pick/stick snap decay
    int    mTransFadeStartSamp { 960 };     // 20 ms @ 48 kHz
    int    mTransMaxSamp       { 1152 };    // 24 ms @ 48 kHz (strictly 0.0 within < 26 ms)
    int    mHannFadeSamples    { 240 };     // 5 ms @ 48 kHz

    BassVoiceMode mCachedVoiceMode { BassVoiceMode::MonoLegato };
    BassChordMode mCachedChordMode { BassChordMode::Single };
    float         mCachedGlideMs   { 25.0f };

    // Independent per-slot voice/chord modes for sequencer slots B1..B4 (updated by Hx64Engine::syncBassSlotModes)
    std::array<BassVoiceMode, kNumBassSlots> mSlotVoiceMode {
        BassVoiceMode::MonoLegato, BassVoiceMode::MonoLegato,
        BassVoiceMode::MonoLegato, BassVoiceMode::MonoLegato
    };
    std::array<BassChordMode, kNumBassSlots> mSlotChordMode {
        BassChordMode::Single, BassChordMode::Single,
        BassChordMode::Single, BassChordMode::Single
    };
    std::array<bool, kNumBassSlots> mSlotUseChordStack { true, false, false, false };

    float    mPitchBendSemi    { 0.0f };
    uint64_t mNoteAgeCounter   { 0 };
    int      mLastActiveMidi   { -1 };

    OnePoleSmoother mLevelSmoother {};
    OnePoleSmoother mDryLevelSmoother {};
    OnePoleSmoother mPitchBendSmoother {};
    std::array<OnePoleSmoother, kNumBassSlots> mSlotLevelSmoothers {};
    std::array<OnePoleSmoother, kNumBassSlots> mSlotDryLevelSmoothers {};

    float           mLastRawBlend { 0.0f };
    float           mLastFxSend   { 1.0f };
    float           mLastMorphAb  { 0.0f };

    // Held-note stack for clean last-note-priority MonoLegato glide
    std::array<int, kMaxHeldNotes>   mHeldNotes {};
    std::array<float, kMaxHeldNotes> mHeldVels {};
    int mHeldCount { 0 };

    std::array<BassVoice, kMaxBassVoices>         mVoices {};
    std::array<StealFadeSlot, kMaxStealFadeSlots> mStealSlots {};
    StereoVocoder24                               mVocoder {};
    std::array<StereoVocoder24, kNumBassSlots>    mSlotVocoders {};

    std::array<float, kNumBassPartials> mPartialEnergyL {};
    std::array<float, kNumBassPartials> mPartialEnergyR {};
};

} // namespace braun::hx64
