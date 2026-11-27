#pragma once

#include "DspMath.h"
#include "Hx64Types.h"

#include <array>
#include <cstdint>

namespace braun::hx64 {

/**
 * PercEngine: General-Primitive 4-Lane Micro-Percussion & Heavy Electronic Drum Synthesizer.
 *
 * Architecture (zero heap allocations, real-time safe, sample-rate invariant 44.1-192 kHz):
 * - 4 lanes (0:Kick, 1:Snare/Rim, 2:Hat/Metal, 3:Foley/Modal) x 2 overlapping voices = 8 voices.
 * - ALL 4 lanes share one unified, open-ended PercSynthVoice primitive:
 *     1. 16-Partial Harmonic-to-Modal Additive Body (geodesic ratio morph across self-contained
 *        Membrane / Chladni / StiffBeam / MetalHat / Sample-Modal tables + Nyquist smoothstep).
 *     2. Fast Exponential Pitch-Drop Curve (0..+48 st, 4..200 ms) for seismic kicks, 200 Hz crack
 *        snares, rubbery 808s, and microhouse bleeps.
 *     3. Composable 3-Layer Exciter: Hunt-Crossley non-linear impact pulse + stereo TPT-filtered
 *        noise / multi-tap clap burst + extracted Sample Slot A/B attack transient playback.
 *     4. Per-Voice Stereo TPT Zavalishin SVF (LP/BP/HP morph) + per-voice saturation + click-free
 *        voice-steal de-clicking.
 * - Per-trigger parameter locks: velocity, pitchLockSemi [-24..+24], timbreLock [-1..+1],
 *   morphLock (<0 follows global morphAb, [0..1] overrides Slot A/B morph).
 * - Perc Bus Finishing: percGrimeDrive (parallel transient-smash + asymmetric soft clip) and
 *   percRoomMix (4-tap Householder stereo room slap using FixedDelayLine, zero allocs).
 * - Emits clean per-sample [0..1] kick envelope (kickEnvOut) for master Kick->Bass sidechain ducking.
 */
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

class PercEngine {
public:
    static constexpr size_t kVoicesPerLane = 2;
    static constexpr size_t kTotalVoices   = kNumPercLanes * kVoicesPerLane;

    PercEngine() noexcept;

    void prepare(double sampleRate, int maxBlockSize = 512) noexcept;
    void reset() noexcept;

    // Trigger a percussion lane with optional per-step parameter locks.
    // morphLock < 0 follows params.morphAb; [0..1] overrides Slot A/B morph for this hit.
    void triggerLane(int lane,
                     float velocity,
                     float pitchLockSemi = 0.0f,
                     float timbreLock = 0.0f,
                     float morphLock = -1.0f) noexcept;

    // Trigger with immediate explicit parameter binding (optional convenience overload).
    void triggerLaneImmediate(int lane,
                              float velocity,
                              const Hx64Parameters& params,
                              const SpectralSampleData* slotA = nullptr,
                              const SpectralSampleData* slotB = nullptr,
                              float pitchLockSemi = 0.0f,
                              float timbreLock = 0.0f,
                              float morphLock = -1.0f) noexcept;

    // Renders stereo percussion output into outL/outR (overwrites buffers) and writes
    // a clean [0..1] per-sample kick envelope to kickEnvOut (if non-null).
    void processBlock(float* outL,
                      float* outR,
                      float* kickEnvOut,
                      int numSamples,
                      const Hx64Parameters& params,
                      const SpectralSampleData* slotA = nullptr,
                      const SpectralSampleData* slotB = nullptr) noexcept;

    // Lock-free telemetry for UI pad LEDs & voice count
    [[nodiscard]] std::array<float, kNumPercLanes> getLaneActivity() const noexcept {
        return mLaneActivity;
    }
    [[nodiscard]] int getActiveVoiceCount() const noexcept;

private:
    enum class PercModalTable : int {
        Membrane    = 0,
        Chladni     = 1,
        StiffBeam   = 2,
        MetalHat    = 3,
        WoodClave   = 4,
        GlassClink  = 5,
        MetalSpring = 6
    };

    // Zero-Delay-Feedback TPT State-Variable Filter (unconditionally stable to 0.46 * fs)
    struct TptSvf {
        float g   { 0.1f };
        float k   { 1.0f };
        float a1  { 1.0f };
        float a2  { 0.0f };
        float a3  { 0.0f };
        float ic1 { 0.0f };
        float ic2 { 0.0f };

        void reset() noexcept {
            ic1 = 0.0f;
            ic2 = 0.0f;
        }

        void setParams(float sampleRate, float cutoffHz, float q) noexcept {
            const float fs = (isFinite(sampleRate) && sampleRate > 100.0f) ? sampleRate : 48000.0f;
            const float fc = safeClamp(cutoffHz, 20.0f, fs * 0.46f, 1000.0f);
            const float cleanQ = safeClamp(q, 0.5f, 8.0f, 0.7071f);
            g  = std::tan(kPi * (fc / fs));
            k  = 1.0f / cleanQ;
            a1 = 1.0f / (1.0f + g * (g + k));
            a2 = g * a1;
            a3 = g * a2;
        }

        inline void process(float x, float& lp, float& bp, float& hp) noexcept {
            const float v3 = x - ic2;
            const float v1 = a1 * ic1 + a2 * v3;
            const float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = flushDenormal(2.0f * v1 - ic1);
            ic2 = flushDenormal(2.0f * v2 - ic2);
            lp  = v2;
            bp  = v1;
            hp  = x - k * v1 - v2;
        }
    };

    struct PercSynthVoice {
        // Lifecycle & pending-trigger state
        bool     active          { false };
        bool     needsParamBind  { false };
        int      lane            { 0 };
        uint64_t triggerStamp    { 0 };
        float    pendingVel      { 0.0f };
        float    pendingPitchLock{ 0.0f };
        float    pendingTimbreLock{ 0.0f };
        float    pendingMorphLock{ -1.0f };

        // Click-free voice-stealing residual tail
        float lastOutL    { 0.0f };
        float lastOutR    { 0.0f };
        float declickL    { 0.0f };
        float declickR    { 0.0f };
        float declickCoeff{ 0.96f };

        // 16-Partial Harmonic-to-Modal Additive Body
        float baseFreqHz      { 50.0f };
        float bodyGain        { 1.0f };
        float voiceDrive      { 0.0f };
        float voiceLevel      { 1.0f };
        float stereoWidth     { 0.2f };
        bool  monoFundamental { true };
        std::array<float, kNumPercPartials> modePhase {};
        std::array<float, kNumPercPartials> modeRatio {};
        std::array<float, kNumPercPartials> modeAmpL  {};
        std::array<float, kNumPercPartials> modeAmpR  {};
        std::array<float, kNumPercPartials> modeEnv   {};
        std::array<float, kNumPercPartials> modeDecay {};

        // Fast Exponential Pitch-Drop Curve (0..+48 st, 4..200 ms)
        float pitchDropSemi  { 0.0f };
        float pitchDropCoeff { 0.999f };

        // Exciter Layer A: Hunt-Crossley Non-Linear Impact Pulse
        bool  hcInContact    { false };
        int   hcSampleCount  { 0 };
        int   hcMaxSamples   { 256 };
        float hcPos          { 0.0f };
        float hcVel          { 0.0f };
        float hcAcc          { 0.0f };
        float hcStiffness    { 1.0e6f };
        float hcExponent     { 2.0f };
        float hcDamping      { 25.0f };
        float hcGain         { 0.0f };
        float hcNormScale    { 0.008f };

        // Exciter Layer B: Shaped Stereo Filtered Noise / Multi-Tap Clap Burst
        float noiseEnv       { 0.0f };
        float noiseDecay     { 0.995f };
        float noiseLevel     { 0.0f };
        float noiseLpWeight  { 0.0f };
        float noiseBpWeight  { 1.0f };
        float noiseHpWeight  { 0.0f };
        TptSvf noiseSvfL {};
        TptSvf noiseSvfR {};

        int   clapTapCount   { 0 };
        int   clapNextTap    { 0 };
        int   clapSamplePos  { 0 };
        std::array<int, 4> clapTapOffsets {};
        float clapBurstEnv   { 0.0f };
        float clapBurstDecay { 0.99f };
        float clapTailLevel  { 0.0f };

        // Exciter Layer C: Sample Slot A/B Extracted Attack Transient Playback
        float transientPos   { 0.0f };
        float transientInc   { 1.0f };
        float transientMix   { 0.0f };
        float transientMorph { 0.0f };
        bool  transientActive{ false };

        // Exciter Layer D: Multi-Grain Stereo Foley Exciter (0 heap allocs, up to 8 micro-grains)
        static constexpr size_t kMaxFoleyGrains = 8;
        int   grainCount     { 0 };
        int   grainNextIdx   { 0 };
        int   grainSamplePos { 0 };
        std::array<int,   kMaxFoleyGrains> grainOffsets {};
        std::array<float, kMaxFoleyGrains> grainGains   {};
        std::array<float, kMaxFoleyGrains> grainPanL    {};
        std::array<float, kMaxFoleyGrains> grainPanR    {};
        float grainEnvL      { 0.0f };
        float grainEnvR      { 0.0f };
        float grainDecay     { 0.94f };
        float grainHpPrevL   { 0.0f };
        float grainHpPrevR   { 0.0f };
        float grainLpStateL  { 0.0f };
        float grainLpStateR  { 0.0f };
        float grainLpCoeff   { 0.55f };
        float grainToneMix   { 0.50f }; // 0 = bright crisp HP crackle, 1 = warm woody LP tap

        // Organic hit-to-hit stereo placement (unity on Lanes 0..2, organic wander on Lane 3 Foley)
        float voicePanL      { 1.0f };
        float voicePanR      { 1.0f };

        // Per-Voice Tone Filter (TPT SVF)
        TptSvf toneSvfL {};
        TptSvf toneSvfR {};
        float toneLpWeight { 1.0f };
        float toneBpWeight { 0.0f };
        float toneHpWeight { 0.0f };

        // Micro-fade-in (0.25 ms) to guarantee zero attack clicks
        float attackRamp { 0.0f };
        float attackInc  { 0.1f };

        void reset() noexcept;
    };

    void bindVoice(PercSynthVoice& voice,
                   const Hx64Parameters& params,
                   const SpectralSampleData* slotA,
                   const SpectralSampleData* slotB) noexcept;

    void processVoiceSample(PercSynthVoice& voice,
                            float& outL,
                            float& outR,
                            const SpectralSampleData* slotA,
                            const SpectralSampleData* slotB) noexcept;

    void processRoomSlap(float inL, float inR, float roomMix, float& outL, float& outR) noexcept;

    [[nodiscard]] static const std::array<float, kNumPercPartials>& getModalTable(PercModalTable table) noexcept;

    double   mSampleRate    { 48000.0 };
    uint64_t mTriggerSerial { 0 };
    FastPRNG mPrng          { 0x64C10A5B93E71D2FULL };

    std::array<PercSynthVoice, kTotalVoices> mVoices {};
    Hx64Parameters mCachedParams {};

    // Per-lane smoothed gains & master level
    std::array<OnePoleSmoother, kNumPercLanes> mLaneGainSmoother {};
    OnePoleSmoother mMasterGainSmoother {};
    OnePoleSmoother mGrimeDriveSmoother {};
    OnePoleSmoother mRoomMixSmoother {};

    // Kick -> Bass Sidechain Envelope Generator
    float mKickEnv         { 0.0f };
    float mKickEnvTarget   { 0.0f };
    int   mKickHoldSamples { 0 };
    float mKickAttCoeff    { 0.05f };

    // Perc Bus Parallel Transient Smash followers & RMS loudness-neutral auto-gain
    float mBusFastEnv       { 0.0f };
    float mBusSlowEnv       { 0.0f };
    float mBusFastCoeff     { 0.02f };
    float mBusSlowCoeff     { 0.001f };
    float mBusDryRmsSq      { 0.0f };
    float mBusWetRmsSq      { 0.0f };
    float mBusAutoGain      { 1.0f };
    float mBusRmsCoeff      { 0.0006f };
    float mBusAutoGainCoeff { 0.0005f };

    // Perc Bus Tight Metallic / Short Stereo Room Slap (4-tap Householder FDN, zero allocs)
    static constexpr size_t kRoomTaps = 4;
    std::array<FixedDelayLine<8192>, kRoomTaps> mRoomDelays {};
    std::array<OnePoleLowpass, kRoomTaps>       mRoomDampLp {};
    OnePoleHighpass mRoomInHpL {};
    OnePoleHighpass mRoomInHpR {};
    std::array<float, kRoomTaps> mRoomDelaySamples { 446.0f, 658.0f, 869.0f, 1147.0f };

    // Close-Mic Stereo Micro-Early-Reflections on Lane 3 Foley (3.1 ms L / 5.7 ms R, zero allocs)
    FixedDelayLine<1024> mFoleyErDelayL {};
    FixedDelayLine<1024> mFoleyErDelayR {};
    OnePoleLowpass       mFoleyErDampL  {};
    OnePoleLowpass       mFoleyErDampR  {};
    float                mFoleyErSamplesL { 148.8f };
    float                mFoleyErSamplesR { 273.6f };

    // Telemetry
    std::array<float, kNumPercLanes> mLaneActivity {};
    float mActivityDecayCoeff { 0.9997f };
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace braun::hx64
