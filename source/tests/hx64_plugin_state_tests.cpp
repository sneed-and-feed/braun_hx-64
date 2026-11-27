// ============================================================================
// BRAUN HX-64 Plugin State, APVTS, Presets, Standby & RT Safety Test Suite
//
// Opaque-box verification against BRAUN_HX64AudioProcessor:
//   P01: 88 APVTS parameters, metadata table parity, ranges & atomic pointers
//   P02: 24 factory programs, names, APVTS updates & transport preservation
//   P03: Full binary/XML getStateInformation / setStateInformation roundtrip
//        (APVTS + Wobble 1/2 MSEGs + polymetric/p-locked GroovePattern +
//         partialMask[64] + GZIP+Base64 analyzed Slot A & B samples + names)
//   P04: Corrupted / truncated / malformed XML & binary graceful fallback
//   P05: Standalone Standby cold-boot silence & lock-free MIDI Note-On wake
//   P06: Strictly 0 heap allocations inside processBlock (stereo, mono, MIDI,
//        host playhead sync, sequencer playback, arbitrary block sizes)
// ============================================================================
#include "PluginProcessor.h"
#include "Parameters.h"
#include "DspMath.h"
#include "Hx64Presets.h"
#include "Hx64Types.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <thread>
#include <vector>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

// ============================================================================
// Global operator new / delete Overload for Thread-Local Zero-Alloc Auditing
// ============================================================================
namespace {
thread_local bool   gTrackAllocs = false;
thread_local size_t gAllocCount  = 0;

inline void onAlloc() noexcept {
    if (gTrackAllocs) {
        ++gAllocCount;
    }
}

void* allocAligned(std::size_t size, std::size_t alignment) noexcept {
    const std::size_t safeSize = (size == 0) ? 1 : size;
#if defined(_MSC_VER)
    return _aligned_malloc(safeSize, alignment);
#else
    void* ptr = nullptr;
    if (posix_memalign(&ptr, std::max(alignment, sizeof(void*)), safeSize) != 0) {
        return nullptr;
    }
    return ptr;
#endif
}

void freeAligned(void* ptr) noexcept {
    if (ptr == nullptr) return;
#if defined(_MSC_VER)
    _aligned_free(ptr);
#else
    std::free(ptr);
#endif
}

struct ScopedZeroAllocAudit {
    ScopedZeroAllocAudit() noexcept {
        gAllocCount = 0;
        gTrackAllocs = true;
    }
    ~ScopedZeroAllocAudit() noexcept {
        gTrackAllocs = false;
    }
    [[nodiscard]] size_t count() const noexcept { return gAllocCount; }
};
} // namespace

void* operator new(std::size_t size) {
    onAlloc();
    if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    onAlloc();
    if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc();
}
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    onAlloc();
    return std::malloc(size == 0 ? 1 : size);
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    onAlloc();
    return std::malloc(size == 0 ? 1 : size);
}
void* operator new(std::size_t size, std::align_val_t al) {
    onAlloc();
    if (void* p = allocAligned(size, static_cast<std::size_t>(al))) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size, std::align_val_t al) {
    onAlloc();
    if (void* p = allocAligned(size, static_cast<std::size_t>(al))) return p;
    throw std::bad_alloc();
}
void* operator new(std::size_t size, std::align_val_t al, const std::nothrow_t&) noexcept {
    onAlloc();
    return allocAligned(size, static_cast<std::size_t>(al));
}
void* operator new[](std::size_t size, std::align_val_t al, const std::nothrow_t&) noexcept {
    onAlloc();
    return allocAligned(size, static_cast<std::size_t>(al));
}

void operator delete(void* ptr) noexcept { std::free(ptr); }
void operator delete[](void* ptr) noexcept { std::free(ptr); }
void operator delete(void* ptr, std::size_t) noexcept { std::free(ptr); }
void operator delete[](void* ptr, std::size_t) noexcept { std::free(ptr); }
void operator delete(void* ptr, const std::nothrow_t&) noexcept { std::free(ptr); }
void operator delete[](void* ptr, const std::nothrow_t&) noexcept { std::free(ptr); }
void operator delete(void* ptr, std::align_val_t) noexcept { freeAligned(ptr); }
void operator delete[](void* ptr, std::align_val_t) noexcept { freeAligned(ptr); }
void operator delete(void* ptr, std::size_t, std::align_val_t) noexcept { freeAligned(ptr); }
void operator delete[](void* ptr, std::size_t, std::align_val_t) noexcept { freeAligned(ptr); }
void operator delete(void* ptr, std::align_val_t, const std::nothrow_t&) noexcept { freeAligned(ptr); }
void operator delete[](void* ptr, std::align_val_t, const std::nothrow_t&) noexcept { freeAligned(ptr); }

// ============================================================================
// Test Framework & Helpers
// ============================================================================
namespace {

using namespace braun::hx64;

int gPassCount = 0;
int gFailCount = 0;

void check(bool cond, const char* testId, const std::string& detail) {
    if (cond) {
        ++gPassCount;
        std::cout << "[PASS] " << testId << ": " << detail << "\n";
    } else {
        ++gFailCount;
        std::cerr << "[FAIL] " << testId << ": " << detail << "\n";
    }
}

struct ScopedWrapperTypeGuard {
    explicit ScopedWrapperTypeGuard(juce::AudioProcessor::WrapperType wt) {
        juce::AudioProcessor::setTypeOfNextNewPlugin(wt);
    }
    ~ScopedWrapperTypeGuard() {
        juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Undefined);
    }
};

struct BufferHealth {
    size_t nonFinite { 0 };
    size_t denormals { 0 };
    float  maxAbs    { 0.0f };
    double sumSq     { 0.0 };
    size_t count     { 0 };

    void inspect(const juce::AudioBuffer<float>& buf) noexcept {
        for (int ch = 0; ch < buf.getNumChannels(); ++ch) {
            const float* ptr = buf.getReadPointer(ch);
            for (int i = 0; i < buf.getNumSamples(); ++i) {
                const float v = ptr[i];
                if (!std::isfinite(v)) {
                    ++nonFinite;
                    continue;
                }
                const float a = std::fabs(v);
                if (a > 0.0f && a < std::numeric_limits<float>::min()) {
                    ++denormals;
                }
                if (a > maxAbs) {
                    maxAbs = a;
                }
                sumSq += static_cast<double>(v) * static_cast<double>(v);
                ++count;
            }
        }
    }

    [[nodiscard]] double rms() const noexcept {
        return (count > 0) ? std::sqrt(sumSq / static_cast<double>(count)) : 0.0;
    }
};

void setApvtsPlainValue(juce::AudioProcessorValueTreeState& apvts,
                        const juce::String& paramId,
                        float plainValue) {
    if (auto* p = apvts.getParameter(paramId)) {
        p->setValueNotifyingHost(std::clamp(p->convertTo0to1(plainValue), 0.0f, 1.0f));
    }
}

float getApvtsPlainValue(const juce::AudioProcessorValueTreeState& apvts,
                         const juce::String& paramId) {
    if (const auto* raw = apvts.getRawParameterValue(paramId)) {
        return raw->load(std::memory_order_relaxed);
    }
    return std::numeric_limits<float>::quiet_NaN();
}

// Synthesize an in-memory 16-bit stereo WAV encoded as Base64 for SampleAnalyzer testing
juce::String makeSyntheticWavBase64(double sampleRate,
                                    int numSamples,
                                    bool modalStrike) {
    juce::AudioBuffer<float> buf(2, numSamples);
    float* outL = buf.getWritePointer(0);
    float* outR = buf.getWritePointer(1);

    constexpr double kTwoPiD = 6.28318530717958647692;
    if (!modalStrike) {
        // Harmonic tone with pitch glide + stereo pan tilt (110 Hz -> 132 Hz)
        double phase = 0.0;
        for (int i = 0; i < numSamples; ++i) {
            const double t = static_cast<double>(i) / sampleRate;
            const double env = std::min(1.0, t / 0.005) * std::exp(-t * 2.5);
            const double f0 = 110.0 + 22.0 * (static_cast<double>(i) / static_cast<double>(numSamples));
            phase += kTwoPiD * f0 / sampleRate;
            double s = 0.0;
            for (int h = 1; h <= 8; ++h) {
                s += (0.5 / static_cast<double>(h)) * std::sin(phase * static_cast<double>(h));
            }
            const double click = (i < 16) ? (0.4 * std::exp(-static_cast<double>(i) * 0.35)) : 0.0;
            outL[i] = static_cast<float>(std::clamp((s * env + click) * 0.85, -0.95, 0.95));
            outR[i] = static_cast<float>(std::clamp((s * env + click) * 0.55, -0.95, 0.95));
        }
    } else {
        // Inharmonic modal strike (Chladni-like modes)
        constexpr std::array<double, 6> kRatios { 1.0, 1.593, 2.136, 2.653, 3.182, 3.891 };
        for (int i = 0; i < numSamples; ++i) {
            const double t = static_cast<double>(i) / sampleRate;
            double sL = 0.0;
            double sR = 0.0;
            for (size_t m = 0; m < kRatios.size(); ++m) {
                const double f = 220.0 * kRatios[m];
                const double amp = 0.35 / static_cast<double>(m + 1);
                const double env = std::exp(-t * (4.0 + 2.5 * static_cast<double>(m)));
                const double val = amp * env * std::sin(kTwoPiD * f * t);
                sL += val * ((m % 2 == 0) ? 0.9 : 0.6);
                sR += val * ((m % 2 == 0) ? 0.6 : 0.9);
            }
            outL[i] = static_cast<float>(std::clamp(sL, -0.95, 0.95));
            outR[i] = static_cast<float>(std::clamp(sR, -0.95, 0.95));
        }
    }

    juce::MemoryBlock wavBytes;
    {
        auto memStream = std::make_unique<juce::MemoryOutputStream>(wavBytes, false);
        juce::WavAudioFormat wavFormat;
        std::unique_ptr<juce::AudioFormatWriter> writer(
            wavFormat.createWriterFor(memStream.get(), sampleRate, 2, 16, {}, 0));
        if (writer != nullptr) {
            memStream.release(); // writer now owns stream
            writer->writeFromAudioSampleBuffer(buf, 0, numSamples);
        }
    }
    return juce::Base64::toBase64(wavBytes.getData(), wavBytes.getSize());
}

// Stack-only AudioPlayHead mock for testing zero-allocation host transport sync
class MockHostPlayHead final : public juce::AudioPlayHead {
public:
    double bpm         { 138.0 };
    double ppqPosition { 0.0 };
    bool   isPlaying   { true };

    juce::Optional<PositionInfo> getPosition() const override {
        PositionInfo info;
        info.setBpm(bpm);
        info.setPpqPosition(ppqPosition);
        info.setIsPlaying(isPlaying);
        return info;
    }
};

// ============================================================================
// P01: 88 APVTS Parameters, Metadata Parity, Ranges & Atomic Pointers
// ============================================================================
void testApvtsParameters() {
    BRAUN_HX64AudioProcessor proc;
    const auto& table = getParameterMetadataTable();
    auto& apvts = proc.getAPVTS();

    const int numProcessorParams = proc.getParameters().size();
    bool allFound = true;
    bool allRangesMatch = true;
    std::string firstMismatch;

    for (const auto& meta : table) {
        const juce::String id(meta.apvtsId);
        auto* param = apvts.getParameter(id);
        auto* raw   = apvts.getRawParameterValue(id);
        if (param == nullptr || raw == nullptr) {
            allFound = false;
            if (firstMismatch.empty()) {
                firstMismatch = std::string("missing param: ") + meta.apvtsId;
            }
            continue;
        }
        const auto range = param->getNormalisableRange();
        const float minDiff = std::fabs(range.start - meta.minVal);
        const float maxDiff = std::fabs(range.end - meta.maxVal);
        if (minDiff > 1e-3f || maxDiff > 1e-3f) {
            allRangesMatch = false;
            if (firstMismatch.empty()) {
                firstMismatch = std::string("range mismatch on ") + meta.apvtsId
                    + " got=[" + std::to_string(range.start) + "," + std::to_string(range.end)
                    + "] expected=[" + std::to_string(meta.minVal) + "," + std::to_string(meta.maxVal) + "]";
            }
        }
    }

    // Verify key atomic pointers and snapshot conversion produce finite values
    const auto& ptrs = proc.getAtomicPointers();
    const bool corePtrsNonNull = (ptrs.powerState != nullptr)
        && (ptrs.masterBpm != nullptr)
        && (ptrs.macroWobble != nullptr)
        && (ptrs.bassLevel != nullptr)
        && (ptrs.specCutoff != nullptr)
        && (ptrs.wobble1RateDiv != nullptr)
        && (ptrs.zdfCutoff != nullptr)
        && (ptrs.grimeDrive != nullptr)
        && (ptrs.kickPitch != nullptr)
        && (ptrs.foleyLevel != nullptr);

    const auto snap = ptrs.loadSnapshot().toDspParams();
    const bool snapValid = std::isfinite(snap.masterBpm) && snap.masterBpm >= 60.0f && snap.masterBpm <= 200.0f;

    check(table.size() == 88 && numProcessorParams == 88 && allFound && allRangesMatch && corePtrsNonNull && snapValid,
          "P01",
          "table=" + std::to_string(table.size())
              + ", processorParams=" + std::to_string(numProcessorParams)
              + ", allFound=" + (allFound ? "true" : "false")
              + ", rangesMatch=" + (allRangesMatch ? "true" : "false")
              + (firstMismatch.empty() ? "" : (" (" + firstMismatch + ")")));
}

// ============================================================================
// P02: 24 Factory Programs — Patches-Only (Preserves Tempo, Swing, Transport & Pattern)
// ============================================================================
void testFactoryPrograms() {
    BRAUN_HX64AudioProcessor proc;
    auto& apvts = proc.getAPVTS();

    const int numProgs = proc.getNumPrograms();
    bool namesOk = (numProgs == 24);
    bool paramsApplyOk = true;
    bool seqAndTransportPreservedOk = true;
    std::string detailErr;

    // Set custom BPM, Swing, transport, and a custom GroovePattern before browsing all 24 patches
    setApvtsPlainValue(apvts, "master_bpm",   126.5f);
    setApvtsPlainValue(apvts, "master_swing", 0.37f);
    setApvtsPlainValue(apvts, "seq_playing",  1.0f);
    proc.setPower(true);
    proc.updateSeqStep(false, 0, 5, true, 0.91f);
    proc.updateSeqStep(true,  1, 3, true, 0.88f, 55, false, true, -1, 0, 0, 0, 1.0f, false);

    auto patSnap = std::make_unique<GroovePattern>();
    for (int i = 0; i < numProgs; ++i) {
        const auto& expectedPreset = getFactoryPreset(static_cast<size_t>(i));
        const juce::String name = proc.getProgramName(i);
        if (name.isEmpty() || name != juce::String(expectedPreset.name)) {
            namesOk = false;
            if (detailErr.empty()) {
                detailErr = "name mismatch idx=" + std::to_string(i);
            }
        }

        proc.setCurrentProgram(i);
        if (proc.getCurrentProgram() != i) {
            paramsApplyOk = false;
        }

        const float specGot  = getApvtsPlainValue(apvts, "base_spectrum");
        const float kickGot  = getApvtsPlainValue(apvts, "kick_pitch");
        const float grimeGot = getApvtsPlainValue(apvts, "grime_drive");
        if (std::fabs(specGot - static_cast<float>(expectedPreset.params.baseSpectrum)) > 0.1f
            || std::fabs(kickGot - expectedPreset.params.kickPitch) > 0.25f
            || std::fabs(grimeGot - expectedPreset.params.grimeDrive) > 0.02f) {
            paramsApplyOk = false;
            if (detailErr.empty()) {
                detailErr = "param mismatch idx=" + std::to_string(i)
                    + " spec=" + std::to_string(specGot) + "/" + std::to_string(static_cast<int>(expectedPreset.params.baseSpectrum));
            }
        }

        const float bpmGot   = getApvtsPlainValue(apvts, "master_bpm");
        const float swingGot = getApvtsPlainValue(apvts, "master_swing");
        proc.copyGroovePattern(*patSnap);
        if (std::fabs(bpmGot - 126.5f) > 0.1f
            || std::fabs(swingGot - 0.37f) > 1e-3f
            || getApvtsPlainValue(apvts, "seq_playing") < 0.5f
            || !proc.isPower()
            || !patSnap->percLanes[0][5].active
            || !patSnap->bassSlots[1][3].gate
            || patSnap->bassSlots[1][3].midiNote != 55) {
            seqAndTransportPreservedOk = false;
            if (detailErr.empty()) {
                detailErr = "preserved state mutated at idx=" + std::to_string(i)
                    + " bpm=" + std::to_string(bpmGot) + " swing=" + std::to_string(swingGot);
            }
        }
    }

    // Out-of-bounds indices must safely no-op
    const int lastValid = proc.getCurrentProgram();
    proc.setCurrentProgram(-1);
    proc.setCurrentProgram(999);
    const bool oobSafe = (proc.getCurrentProgram() == lastValid);

    check(numProgs == 24 && namesOk && paramsApplyOk && seqAndTransportPreservedOk && oobSafe,
          "P02",
          "numPrograms=" + std::to_string(numProgs)
              + ", namesOk=" + (namesOk ? "true" : "false")
              + ", soundParamsApply=" + (paramsApplyOk ? "true" : "false")
              + ", tempoSwingPatternPreserved=" + (seqAndTransportPreservedOk ? "true" : "false")
              + ", oobSafe=" + (oobSafe ? "true" : "false")
              + (detailErr.empty() ? "" : (" (" + detailErr + ")")));
}

// ============================================================================
// P03: Full Binary/XML getStateInformation / setStateInformation Roundtrip
// ============================================================================
void testFullStateRoundtrip() {
    auto procA = std::make_unique<BRAUN_HX64AudioProcessor>();
    procA->prepareToPlay(48000.0, 256);
    procA->setCurrentProgram(11); // 12 DUB TECHNO MIN9 STAB

    // 1. Mutate APVTS parameters across all 7 decks
    auto& apvtsA = procA->getAPVTS();
    setApvtsPlainValue(apvtsA, "master_bpm",       133.5f);
    setApvtsPlainValue(apvtsA, "master_swing",     0.42f);
    setApvtsPlainValue(apvtsA, "kick_duck_amount", 0.77f);
    setApvtsPlainValue(apvtsA, "master_trim_db",   -3.2f);
    setApvtsPlainValue(apvtsA, "macro_wobble",     0.81f);
    setApvtsPlainValue(apvtsA, "macro_grime",      0.64f);
    setApvtsPlainValue(apvtsA, "bass_voice_mode",  1.0f); // Poly8
    setApvtsPlainValue(apvtsA, "bass_chord_mode",  4.0f); // Minor9th
    setApvtsPlainValue(apvtsA, "base_spectrum",    6.0f); // MorphAB
    setApvtsPlainValue(apvtsA, "sub_level",        0.63f);
    setApvtsPlainValue(apvtsA, "modal_warp",       0.59f);
    setApvtsPlainValue(apvtsA, "spec_cutoff",      2450.0f);
    setApvtsPlainValue(apvtsA, "formant_vowel",    0.73f);
    setApvtsPlainValue(apvtsA, "wobble1_rate_div", 10.0f); // 1/8T
    setApvtsPlainValue(apvtsA, "zdf_cutoff",       4100.0f);
    setApvtsPlainValue(apvtsA, "grime_drive",      0.68f);
    setApvtsPlainValue(apvtsA, "ott_smash",        0.55f);
    setApvtsPlainValue(apvtsA, "kick_pitch",       57.5f);
    setApvtsPlainValue(apvtsA, "foley_modal",      0.91f);

    // 2. Custom Wobble 1 & 2 MSEGs
    MsegCurveData mseg0;
    mseg0.oneShot  = true;
    mseg0.isCustom = true;
    mseg0.numNodes = 5;
    mseg0.nodes[0] = { 0.00f, 0.15f, -0.75f };
    mseg0.nodes[1] = { 0.22f, 0.95f,  0.62f };
    mseg0.nodes[2] = { 0.51f, 0.38f, -0.35f };
    mseg0.nodes[3] = { 0.80f, 0.82f,  0.80f };
    mseg0.nodes[4] = { 1.00f, 0.05f,  0.00f };
    procA->setMsegCurve(0, mseg0);

    MsegCurveData mseg1;
    mseg1.oneShot  = false;
    mseg1.isCustom = true;
    mseg1.numNodes = 4;
    mseg1.nodes[0] = { 0.00f, 0.85f,  0.40f };
    mseg1.nodes[1] = { 0.35f, 0.10f, -0.55f };
    mseg1.nodes[2] = { 0.70f, 0.72f,  0.25f };
    mseg1.nodes[3] = { 1.00f, 0.85f,  0.00f };
    procA->setMsegCurve(1, mseg1);

    // 3. Polymetric & Parameter-Locked 4-Bass-Slot GroovePattern (heap-allocated!)
    auto pat = GrooveSequencer::makeEmptyPatternHeap(1);
    pat->lengthSteps    = 16;
    pat->bassSlotLength = { 13, 11, 7, 15 };
    pat->percLaneLength = { 16, 11, 13, 7 };
    pat->defaultBpm     = 133.5f;
    pat->defaultSwing   = 0.42f;
    pat->name.fill('\0');
    const char* patLabel = "POLY_VERIFY_TEST";
    std::memcpy(pat->name.data(), patLabel, std::strlen(patLabel));

    pat->percLanes[0][3] = { true, 0.92f, -0.12f, 0.85f,  +5.5f, -0.40f,  0.25f };
    pat->percLanes[1][5] = { true, 0.76f,  0.18f, 0.90f,  -7.0f,  0.65f,  0.60f };
    pat->percLanes[2][9] = { true, 0.64f, -0.20f, 0.75f, +12.0f, -0.80f,  0.15f };
    pat->percLanes[3][2] = { true, 0.88f,  0.08f, 0.95f,  +3.5f,  0.90f,  0.80f };
    pat->bassSlots[0][4]  = { true,  43, 0.88f, true,  true,  11, false };
    pat->bassSlots[0][5]  = { false, 43, 0.88f, false, false, -1, true  };
    pat->bassSlots[1][10] = { true,  48, 0.72f, false, true,   8, false };
    pat->bassSlots[2][2]  = { true,  55, 0.81f, true,  false, -1, false };
    pat->bassSlots[3][6]  = { true,  60, 0.94f, false, true,  10, false };

    pat->bassTones[0] = { true,  false,  7, -12, 1.15f, -0.15f, -0.75f,  0.12f, 1.45f, 0.90f, 0.05f, 0.02f };
    pat->bassTones[1] = { false, false,  2,  +5, 0.78f, -0.55f,  0.65f, -0.15f, 0.60f, 0.30f, 0.20f, 0.15f };
    pat->bassTones[2] = { true,  true,   3, +12, 0.92f, +0.62f,  1.25f,  0.30f, 0.38f, 0.05f, 0.45f, 0.22f };
    pat->bassTones[3] = { true,  false,  8,  -7, 1.35f, +0.25f, -1.50f,  0.08f, 2.10f, 0.50f, 0.65f, 0.40f };
    procA->setGroovePattern(*pat);

    // 4. Custom 64-Partial Harmonic Mask
    std::array<float, kNumBassPartials> maskA {};
    for (size_t k = 0; k < kNumBassPartials; ++k) {
        maskA[k] = 0.05f + 0.90f * static_cast<float>(k % 7u) / 6.0f;
    }
    procA->setPartialMask(maskA);

    // 5. Real SampleAnalyzer-analyzed Slot A (harmonic) & Slot B (modal) via Base64 bridge
    const uint64_t compA0 = procA->getSlotCompletionCount(0);
    const uint64_t compB0 = procA->getSlotCompletionCount(1);
    const juce::String wavB64A = makeSyntheticWavBase64(48000.0, 12000, false);
    const juce::String wavB64B = makeSyntheticWavBase64(48000.0, 12000, true);

    const bool enqA = procA->requestSampleLoadFromBase64(0, "test_slot_a_vowel.wav", wavB64A, false);
    const bool enqB = procA->requestSampleLoadFromBase64(1, "test_slot_b_modal.wav", wavB64B, true);

    auto waitSlot = [&](int slot, uint64_t before) -> bool {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (std::chrono::steady_clock::now() < deadline) {
            if (procA->getSlotCompletionCount(slot) > before) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    };

    const bool doneA = enqA && waitSlot(0, compA0);
    const bool doneB = enqB && waitSlot(1, compB0);

    SpectralSampleData slotAOrig;
    SpectralSampleData slotBOrig;
    juce::String nameAOrig;
    juce::String nameBOrig;
    procA->getSampleSlotData(0, slotAOrig, nameAOrig);
    procA->getSampleSlotData(1, slotBOrig, nameBOrig);

    // Serialize full plugin state
    juce::MemoryBlock stateBlob;
    procA->getStateInformation(stateBlob);

    // Restore into a completely fresh processor instance
    auto procB = std::make_unique<BRAUN_HX64AudioProcessor>();
    procB->prepareToPlay(48000.0, 256);
    procB->setStateInformation(stateBlob.getData(), static_cast<int>(stateBlob.getSize()));

    // Compare APVTS (all 88 parameters)
    const auto& table = getParameterMetadataTable();
    bool apvtsMatch = (procB->getCurrentProgram() == procA->getCurrentProgram());
    float maxApvtsDiff = 0.0f;
    for (const auto& meta : table) {
        const float va = getApvtsPlainValue(apvtsA, meta.apvtsId);
        const float vb = getApvtsPlainValue(procB->getAPVTS(), meta.apvtsId);
        const float d = std::fabs(va - vb);
        if (d > maxApvtsDiff) maxApvtsDiff = d;
        if (!std::isfinite(d) || d > 1e-2f) {
            apvtsMatch = false;
        }
    }

    // Compare MSEGs
    auto msegEqual = [](const MsegCurveData& a, const MsegCurveData& b) -> bool {
        if (a.oneShot != b.oneShot || a.isCustom != b.isCustom || a.numNodes != b.numNodes) {
            return false;
        }
        for (int i = 0; i < a.numNodes; ++i) {
            const auto& na = a.nodes[static_cast<size_t>(i)];
            const auto& nb = b.nodes[static_cast<size_t>(i)];
            if (std::fabs(na.time - nb.time) > 1e-4f
                || std::fabs(na.value - nb.value) > 1e-4f
                || std::fabs(na.curveTension - nb.curveTension) > 1e-4f) {
                return false;
            }
        }
        return true;
    };
    const bool msegMatch = msegEqual(mseg0, procB->getMsegCurve(0))
                        && msegEqual(mseg1, procB->getMsegCurve(1));

    // Compare GroovePattern (4 polymetric bass slots + BassSlotTone[0..3] + perc p-locks)
    auto patB = std::make_unique<GroovePattern>();
    procB->copyGroovePattern(*patB);
    bool patMatch = (patB->lengthSteps == pat->lengthSteps)
                 && (patB->bassSlotLength == pat->bassSlotLength)
                 && (patB->percLaneLength == pat->percLaneLength)
                 && (std::fabs(patB->defaultBpm - pat->defaultBpm) < 1e-3f)
                 && (std::fabs(patB->defaultSwing - pat->defaultSwing) < 1e-4f)
                 && (std::strcmp(patB->name.data(), pat->name.data()) == 0);

    auto percStepEq = [](const PercStep& a, const PercStep& b) -> bool {
        return a.active == b.active
            && std::fabs(a.velocity - b.velocity) < 1e-3f
            && std::fabs(a.microTiming - b.microTiming) < 1e-3f
            && std::fabs(a.probability - b.probability) < 1e-3f
            && std::fabs(a.pitchLockSemi - b.pitchLockSemi) < 1e-3f
            && std::fabs(a.timbreLock - b.timbreLock) < 1e-3f
            && std::fabs(a.morphLock - b.morphLock) < 1e-3f;
    };
    auto bassToneEq = [](const BassSlotTone& a, const BassSlotTone& b) -> bool {
        return a.enabled == b.enabled
            && a.solo == b.solo
            && a.spectrumOverride == b.spectrumOverride
            && a.transposeSemi == b.transposeSemi
            && std::fabs(a.level - b.level) < 1e-3f
            && std::fabs(a.pan - b.pan) < 1e-3f
            && std::fabs(a.cutoffOffsetOct - b.cutoffOffsetOct) < 1e-3f
            && std::fabs(a.resOffset - b.resOffset) < 1e-3f
            && std::fabs(a.decayScale - b.decayScale) < 1e-3f
            && std::fabs(a.subBlend - b.subBlend) < 1e-3f
            && std::fabs(a.fmOffset - b.fmOffset) < 1e-3f
            && std::fabs(a.modalOffset - b.modalOffset) < 1e-3f;
    };
    for (size_t bs = 0; bs < kNumBassSlots; ++bs) {
        if (!bassToneEq(pat->bassTones[bs], patB->bassTones[bs])) {
            patMatch = false;
        }
    }
    patMatch = patMatch
        && percStepEq(pat->percLanes[0][3], patB->percLanes[0][3])
        && percStepEq(pat->percLanes[1][5], patB->percLanes[1][5])
        && percStepEq(pat->percLanes[2][9], patB->percLanes[2][9])
        && percStepEq(pat->percLanes[3][2], patB->percLanes[3][2])
        && patB->bassSlots[0][4].gate == pat->bassSlots[0][4].gate
        && patB->bassSlots[0][4].midiNote == pat->bassSlots[0][4].midiNote
        && patB->bassSlots[0][4].slide == pat->bassSlots[0][4].slide
        && patB->bassSlots[0][4].accent == pat->bassSlots[0][4].accent
        && patB->bassSlots[0][4].wobbleRateLock == pat->bassSlots[0][4].wobbleRateLock
        && patB->bassSlots[0][5].tie
        && patB->bassSlots[1][10].gate && patB->bassSlots[1][10].midiNote == 48 && patB->bassSlots[1][10].wobbleRateLock == 8
        && patB->bassSlots[2][2].gate  && patB->bassSlots[2][2].midiNote == 55 && patB->bassSlots[2][2].slide
        && patB->bassSlots[3][6].gate  && patB->bassSlots[3][6].midiNote == 60 && patB->bassSlots[3][6].wobbleRateLock == 10;

    // Compare partialMask[64]
    const auto maskB = procB->getPartialMask();
    float maxMaskDiff = 0.0f;
    for (size_t k = 0; k < kNumBassPartials; ++k) {
        maxMaskDiff = std::max(maxMaskDiff, std::fabs(maskA[k] - maskB[k]));
    }
    const bool maskMatch = (maxMaskDiff < 1e-3f);

    // Compare restored Slot A & Slot B analyzed SpectralSampleData + filenames
    SpectralSampleData slotARestored;
    SpectralSampleData slotBRestored;
    juce::String nameARestored;
    juce::String nameBRestored;
    procB->getSampleSlotData(0, slotARestored, nameARestored);
    procB->getSampleSlotData(1, slotBRestored, nameBRestored);

    auto sampleEq = [](const SpectralSampleData& a, const SpectralSampleData& b) -> bool {
        if (!a.valid || !b.valid) return false;
        if (std::fabs(a.detectedF0Hz - b.detectedF0Hz) > 1e-3f) return false;
        if (std::fabs(a.harmonicityScore - b.harmonicityScore) > 1e-3f) return false;
        if (a.transientLength != b.transientLength) return false;
        if (a.isModalMode != b.isModalMode) return false;
        for (size_t f = 0; f < 4; ++f) {
            for (size_t k = 0; k < kNumBassPartials; ++k) {
                if (std::fabs(a.ampL[f][k] - b.ampL[f][k]) > 1e-5f
                    || std::fabs(a.ampR[f][k] - b.ampR[f][k]) > 1e-5f
                    || std::fabs(a.freqRatio[f][k] - b.freqRatio[f][k]) > 1e-5f) {
                    return false;
                }
            }
        }
        return true;
    };

    const bool samplesMatch = doneA && doneB
        && sampleEq(slotAOrig, slotARestored)
        && sampleEq(slotBOrig, slotBRestored)
        && (nameARestored == "test_slot_a_vowel.wav")
        && (nameBRestored == "test_slot_b_modal.wav");

    // Render audio from restored procB using MorphAB + restored sample slots
    juce::AudioBuffer<float> audio(2, 256);
    BufferHealth health;
    for (int blk = 0; blk < 12; ++blk) {
        juce::MidiBuffer midi;
        if (blk == 0) {
            midi.addEvent(juce::MidiMessage::noteOn(1, 41, static_cast<uint8_t>(115)), 0);
        }
        audio.clear();
        procB->processBlock(audio, midi);
        health.inspect(audio);
    }
    const bool audioAlive = (health.nonFinite == 0 && health.denormals == 0 && health.maxAbs > 0.01f && health.maxAbs <= 0.99f);

    check(stateBlob.getSize() > 1000 && apvtsMatch && msegMatch && patMatch && maskMatch && samplesMatch && audioAlive,
          "P03",
          "blobBytes=" + std::to_string(stateBlob.getSize())
              + ", apvts=" + (apvtsMatch ? "ok" : "FAIL") + "(maxDiff=" + std::to_string(maxApvtsDiff) + ")"
              + ", mseg=" + (msegMatch ? "ok" : "FAIL")
              + ", groove=" + (patMatch ? "ok" : "FAIL")
              + ", mask=" + (maskMatch ? "ok" : "FAIL")
              + ", samplesAB=" + (samplesMatch ? "ok" : "FAIL")
              + "(f0A=" + std::to_string(slotARestored.detectedF0Hz) + "Hz,modalB=" + (slotBRestored.isModalMode ? "true" : "false") + ")"
              + ", audioPeak=" + std::to_string(health.maxAbs));
}

// ============================================================================
// P04: Corrupted / Truncated / Malformed State Graceful Fallback
// ============================================================================
void testCorruptedStateFallback() {
    BRAUN_HX64AudioProcessor proc;
    proc.prepareToPlay(48000.0, 256);

    // Snapshot valid state first
    juce::MemoryBlock validBlob;
    proc.getStateInformation(validBlob);

    // 1. Null / zero-length / negative-length
    proc.setStateInformation(nullptr, 0);
    proc.setStateInformation(nullptr, 128);
    const char dummy[] = "not_binary_xml";
    proc.setStateInformation(dummy, 0);
    proc.setStateInformation(dummy, -10);

    // 2. Garbage bytes & truncated valid binary XML
    const std::array<uint8_t, 64> garbage {
        0xDE, 0xAD, 0xBE, 0xEF, 0x00, 0xFF, 0x13, 0x37, 0x42, 0x99
    };
    proc.setStateInformation(garbage.data(), static_cast<int>(garbage.size()));
    proc.setStateInformation(validBlob.getData(), static_cast<int>(validBlob.getSize() / 2));

    // 3. Valid binary XML with wrong root tag
    {
        juce::XmlElement wrongRoot("UNRELATED_PLUGIN_STATE");
        wrongRoot.setAttribute("foo", 123);
        juce::MemoryBlock wrongBlob;
        juce::AudioProcessor::copyXmlToBinary(wrongRoot, wrongBlob);
        proc.setStateInformation(wrongBlob.getData(), static_cast<int>(wrongBlob.getSize()));
    }

    // 4. Valid <BRAUN_HX64_STATE> with corrupted sample payload + out-of-range attributes
    {
        juce::XmlElement badState("BRAUN_HX64_STATE");
        badState.setAttribute("version", 1);
        badState.setAttribute("currentProgram", 9999);
        badState.setAttribute("isPoweredOn", 1);

        auto* msegEl = badState.createNewChildElement("MSEG");
        msegEl->setAttribute("index", 0);
        msegEl->setAttribute("numNodes", 999);
        auto* n0 = msegEl->createNewChildElement("NODE");
        n0->setAttribute("time", -99.0);
        n0->setAttribute("value", 99.0);
        n0->setAttribute("tension", 99.0);
        auto* n1 = msegEl->createNewChildElement("NODE");
        n1->setAttribute("time", 1.0);
        n1->setAttribute("value", 0.5);
        n1->setAttribute("tension", -99.0);

        auto* patEl = badState.createNewChildElement("GROOVE_PATTERN");
        patEl->setAttribute("lengthSteps", -5);
        patEl->setAttribute("bassLength", 999);
        patEl->setAttribute("laneLen0", 0);
        patEl->setAttribute("defaultBpm", -100.0);
        auto* badSlotEl = patEl->createNewChildElement("BASS_SLOT");
        badSlotEl->setAttribute("index", 0);
        badSlotEl->setAttribute("len", 9999);
        badSlotEl->setAttribute("spectrum", 99);
        badSlotEl->setAttribute("transpose", 999);
        badSlotEl->setAttribute("level", -5.0);
        badSlotEl->setAttribute("pan", 9.0);
        badSlotEl->setAttribute("cutoff", -99.0);
        badSlotEl->setAttribute("res", 9.0);
        badSlotEl->setAttribute("decay", 99.0);
        badSlotEl->setAttribute("sub", -2.0);
        badSlotEl->setAttribute("fm", 5.0);
        badSlotEl->setAttribute("modal", -1.0);

        auto* maskEl = badState.createNewChildElement("PARTIAL_MASK");
        maskEl->setAttribute("values", "not,enough,tokens");

        auto* slotEl = badState.createNewChildElement("SAMPLE_SLOT");
        slotEl->setAttribute("index", 0);
        slotEl->setAttribute("valid", 1);
        slotEl->setAttribute("fileName", "corrupted.wav");
        slotEl->addTextElement("!!!CORRUPTED_NOT_GZIP_BASE64!!!");

        juce::MemoryBlock badBlob;
        juce::AudioProcessor::copyXmlToBinary(badState, badBlob);
        proc.setStateInformation(badBlob.getData(), static_cast<int>(badBlob.getSize()));
    }

    // Verify corrupted sample slot cleanly cleared & parameters clamped (heap-allocated GroovePattern!)
    SpectralSampleData restoredSlot0;
    juce::String slot0Name;
    proc.getSampleSlotData(0, restoredSlot0, slot0Name);
    auto pat = std::make_unique<GroovePattern>();
    proc.copyGroovePattern(*pat);
    const auto& bt0 = pat->bassTones[0];
    const bool clampedOk = (proc.getCurrentProgram() >= 0 && proc.getCurrentProgram() < proc.getNumPrograms())
        && !restoredSlot0.valid
        && pat->bassSlotLength[0] >= 1 && pat->bassSlotLength[0] <= static_cast<int>(kNumSeqSteps)
        && pat->percLaneLength[0] >= 1 && pat->percLaneLength[0] <= static_cast<int>(kNumSeqSteps)
        && bt0.spectrumOverride >= -1 && bt0.spectrumOverride <= 8
        && bt0.transposeSemi >= -24 && bt0.transposeSemi <= 24
        && bt0.level >= 0.0f && bt0.level <= 1.5f
        && bt0.pan >= -1.0f && bt0.pan <= 1.0f
        && bt0.decayScale >= 0.15f && bt0.decayScale <= 3.0f;

    // Verify audio processing remains completely clean after malformed state loads
    juce::AudioBuffer<float> buf(2, 256);
    BufferHealth health;
    for (int b = 0; b < 8; ++b) {
        juce::MidiBuffer midi;
        if (b == 0) {
            midi.addEvent(juce::MidiMessage::noteOn(1, 36, static_cast<uint8_t>(100)), 0);
        }
        buf.clear();
        proc.processBlock(buf, midi);
        health.inspect(buf);
    }

    check(clampedOk && health.nonFinite == 0 && health.denormals == 0 && health.maxAbs <= 0.99f,
          "P04",
          "clampedOk=" + std::string(clampedOk ? "true" : "false")
              + ", corruptedSlotValid=" + (restoredSlot0.valid ? "true" : "false")
              + ", nonFinite=" + std::to_string(health.nonFinite)
              + ", maxAbs=" + std::to_string(health.maxAbs));
}

// ============================================================================
// P05: Standalone Standby Cold-Boot Silence & Lock-Free MIDI Wake
// ============================================================================
void testStandaloneStandbyAndMidiWake() {
    // Prepare a powered-ON + seqPlaying-ON state blob from a normal plugin instance
    juce::MemoryBlock hotStateBlob;
    {
        BRAUN_HX64AudioProcessor donor;
        donor.setPower(true);
        setApvtsPlainValue(donor.getAPVTS(), "seq_playing", 1.0f);
        donor.getStateInformation(hotStateBlob);
    }

    std::unique_ptr<BRAUN_HX64AudioProcessor> standaloneProc;
    {
        ScopedWrapperTypeGuard guard(juce::AudioProcessor::wrapperType_Standalone);
        standaloneProc = std::make_unique<BRAUN_HX64AudioProcessor>();
    }

    const bool isStandaloneWrapper = (standaloneProc->wrapperType == juce::AudioProcessor::wrapperType_Standalone);
    const bool coldBootPowerOff = !standaloneProc->isPower();

    standaloneProc->prepareToPlay(48000.0, 256);

    // First setStateInformation in Standalone (simulating .settings reload) MUST keep Standby safe
    standaloneProc->setStateInformation(hotStateBlob.getData(), static_cast<int>(hotStateBlob.getSize()));
    const bool stillStandbyAfterSettings = !standaloneProc->isPower()
        && (getApvtsPlainValue(standaloneProc->getAPVTS(), "seq_playing") < 0.5f);

    // Render 8 silent standby blocks
    juce::AudioBuffer<float> buf(2, 256);
    BufferHealth standbyHealth;
    for (int b = 0; b < 8; ++b) {
        juce::MidiBuffer emptyMidi;
        buf.clear();
        standaloneProc->processBlock(buf, emptyMidi);
        standbyHealth.inspect(buf);
    }
    const bool strictSilence = (standbyHealth.maxAbs == 0.0f && standbyHealth.nonFinite == 0);

    // Send MIDI Note-On -> must wake power lock-free inside processBlock and produce audio
    BufferHealth wakeHealth;
    for (int b = 0; b < 12; ++b) {
        juce::MidiBuffer midi;
        if (b == 0) {
            midi.addEvent(juce::MidiMessage::noteOn(1, 36, static_cast<uint8_t>(118)), 0);
        }
        buf.clear();
        standaloneProc->processBlock(buf, midi);
        wakeHealth.inspect(buf);
    }
    const bool wokePower = standaloneProc->isPower();
    const bool wokeAudio = (wakeHealth.nonFinite == 0 && wakeHealth.denormals == 0
                            && wakeHealth.maxAbs > 0.02f && wakeHealth.maxAbs <= 0.99f);

    // Verify manual Standby off returns to clean silence, and UI perc trigger wakes back up
    standaloneProc->setPower(false);
    juce::MidiBuffer emptyMidi;
    buf.clear();
    standaloneProc->processBlock(buf, emptyMidi);
    BufferHealth reStandby;
    reStandby.inspect(buf);

    standaloneProc->triggerPercLane(0, 0.95f);
    const bool wokeFromPerc = standaloneProc->isPower();

    check(isStandaloneWrapper && coldBootPowerOff && stillStandbyAfterSettings
              && strictSilence && wokePower && wokeAudio
              && reStandby.maxAbs == 0.0f && wokeFromPerc,
          "P05",
          "wrapperStandalone=" + std::string(isStandaloneWrapper ? "true" : "false")
              + ", coldBootOff=" + (coldBootPowerOff ? "true" : "false")
              + ", settingsGuard=" + (stillStandbyAfterSettings ? "true" : "false")
              + ", standbyMax=" + std::to_string(standbyHealth.maxAbs)
              + ", wokePower=" + (wokePower ? "true" : "false")
              + ", wokePeak=" + std::to_string(wakeHealth.maxAbs)
              + ", percWake=" + (wokeFromPerc ? "true" : "false"));
}

// ============================================================================
// P06: Strictly Zero Heap Allocations inside PluginProcessor::processBlock
// ============================================================================
void testZeroAllocProcessBlock() {
    BRAUN_HX64AudioProcessor proc;
    proc.setCurrentProgram(0); // 01 FILTHY WOBBLE SUB
    proc.setPower(true);
    setApvtsPlainValue(proc.getAPVTS(), "seq_playing", 1.0f);
    setApvtsPlainValue(proc.getAPVTS(), "master_swing", 0.55f);
    {
        auto rtPat = GrooveSequencer::makeEmptyPatternHeap(1);
        for (int s = 0; s < 16; s += 4) {
            rtPat->percLanes[0][static_cast<size_t>(s)].active = true;
            rtPat->percLanes[2][static_cast<size_t>((s + 2) % 16)].active = true;
        }
        for (size_t bs = 0; bs < kNumBassSlots; ++bs) {
            rtPat->bassSlots[bs][0] = { true, static_cast<int>(36 + bs * 5), 0.90f, false, true, -1, false };
            rtPat->bassSlots[bs][1] = { false, static_cast<int>(36 + bs * 5), 0.90f, false, false, -1, true };
            rtPat->bassSlots[bs][8] = { true, static_cast<int>(41 + bs * 5), 0.85f, false, false, -1, false };
        }
        proc.setGroovePattern(*rtPat);
    }
    proc.prepareToPlay(48000.0, 512);

    MockHostPlayHead playHead;
    proc.setPlayHead(&playHead);

    // Pre-allocate all audio buffers and MIDI buffers OUTSIDE the zero-alloc region
    juce::AudioBuffer<float> stereo64(2, 64);
    juce::AudioBuffer<float> stereo256(2, 256);
    juce::AudioBuffer<float> stereo512(2, 512);
    juce::AudioBuffer<float> stereo2048(2, 2048);
    juce::AudioBuffer<float> mono256(1, 256);

    std::array<juce::MidiBuffer, 8> midis;
    midis[0].addEvent(juce::MidiMessage::noteOn(1, 41, static_cast<uint8_t>(110)), 0);
    midis[1].addEvent(juce::MidiMessage::pitchWheel(1, 12000), 16);
    midis[1].addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 32); // Sustain down
    midis[2].addEvent(juce::MidiMessage::noteOff(1, 41), 8);               // Held by sustain
    midis[3].addEvent(juce::MidiMessage::controllerEvent(1, 64, 0), 24);   // Sustain up -> releases note 41
    midis[4].addEvent(juce::MidiMessage::noteOn(1, 48, static_cast<uint8_t>(100)), 4);
    midis[5].addEvent(juce::MidiMessage::controllerEvent(1, 123, 0), 32);  // All notes off
    // midis[6], midis[7] empty

    // Warm up 2 blocks before starting strict zero-alloc audit
    {
        juce::MidiBuffer warmMidi;
        stereo256.clear();
        proc.processBlock(stereo256, warmMidi);
        stereo256.clear();
        proc.processBlock(stereo256, warmMidi);
    }

    BufferHealth health;
    size_t allocsStereo = 0;
    size_t allocsMono   = 0;
    size_t allocsLarge  = 0;

    // 1. Stereo blocks with MIDI NoteOn/Off, PitchBend, Sustain CC64, AllNotesOff CC123, Host PlayHead
    {
        ScopedZeroAllocAudit audit;
        for (size_t i = 0; i < midis.size(); ++i) {
            playHead.ppqPosition = static_cast<double>(i) * 0.25;
            stereo256.clear();
            proc.processBlock(stereo256, midis[i]);
            health.inspect(stereo256);
        }
        // Additional 20 blocks at 64 & 512 samples
        for (int b = 0; b < 10; ++b) {
            playHead.ppqPosition += 0.1;
            stereo64.clear();
            proc.processBlock(stereo64, midis[6]);
            health.inspect(stereo64);

            playHead.ppqPosition += 0.2;
            stereo512.clear();
            proc.processBlock(stereo512, midis[7]);
            health.inspect(stereo512);
        }
        allocsStereo = audit.count();
    }

    // 2. Mono bus fallback path inside processBlock (stack-only 512-sample chunking)
    {
        ScopedZeroAllocAudit audit;
        for (int b = 0; b < 8; ++b) {
            playHead.ppqPosition += 0.15;
            mono256.clear();
            proc.processBlock(mono256, midis[6]);
            health.inspect(mono256);
        }
        allocsMono = audit.count();
    }

    // 3. Large 2048-sample host buffer
    {
        ScopedZeroAllocAudit audit;
        for (int b = 0; b < 4; ++b) {
            playHead.ppqPosition += 0.5;
            stereo2048.clear();
            proc.processBlock(stereo2048, midis[7]);
            health.inspect(stereo2048);
        }
        allocsLarge = audit.count();
    }

    proc.setPlayHead(nullptr);

    const size_t totalAllocs = allocsStereo + allocsMono + allocsLarge;
    check(totalAllocs == 0 && health.nonFinite == 0 && health.denormals == 0 && health.maxAbs > 0.02f && health.maxAbs <= 0.99f,
          "P06",
          "allocsStereo=" + std::to_string(allocsStereo)
              + ", allocsMono=" + std::to_string(allocsMono)
              + ", allocsLarge2048=" + std::to_string(allocsLarge)
              + ", nonFinite=" + std::to_string(health.nonFinite)
              + ", denormals=" + std::to_string(health.denormals)
              + ", peak=" + std::to_string(health.maxAbs));
}

// ============================================================================
// P07: Sample Lab Live Reanalysis, Drawable Curves & Edit Params XML Persistence
// ============================================================================
void testSampleEditingCurvesAndXmlPersistence() {
    constexpr double kSr = 48000.0;
    constexpr int kSamples = 48000; // 1.0 s stitched two-tone (110 Hz / 220 Hz)

    juce::AudioBuffer<float> twoTone(2, kSamples);
    constexpr double kTwoPiD = 6.28318530717958647692;
    for (int i = 0; i < kSamples; ++i) {
        const double t = static_cast<double>(i) / kSr;
        const double f0 = (i < kSamples / 2) ? 110.0 : 220.0;
        double s = 0.0;
        for (int h = 1; h <= 6; ++h) {
            s += (0.42 / static_cast<double>(h)) * std::sin(kTwoPiD * f0 * static_cast<double>(h) * t);
        }
        twoTone.setSample(0, i, static_cast<float>(s));
        twoTone.setSample(1, i, static_cast<float>(s * 0.8));
    }

    juce::MemoryBlock wavBytes;
    {
        auto memStream = std::make_unique<juce::MemoryOutputStream>(wavBytes, false);
        juce::WavAudioFormat wavFormat;
        std::unique_ptr<juce::AudioFormatWriter> writer(
            wavFormat.createWriterFor(memStream.get(), kSr, 2, 16, {}, 0));
        if (writer != nullptr) {
            memStream.release();
            writer->writeFromAudioSampleBuffer(twoTone, 0, kSamples);
        }
    }
    const juce::String wavB64 = juce::Base64::toBase64(wavBytes.getData(), wavBytes.getSize());

    auto proc1 = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc1->prepareToPlay(kSr, 256);

    auto waitSlotBump = [](BRAUN_HX64AudioProcessor& p, int slot, uint64_t before) -> bool {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (std::chrono::steady_clock::now() < deadline) {
            if (p.getSlotCompletionCount(slot) > before) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    };

    // 1. Initial load into Slot A (Harmonic mode)
    const uint64_t c0 = proc1->getSlotCompletionCount(0);
    const bool loadOk = proc1->requestSampleLoadFromBase64(0, "two_tone_edit.wav", wavB64, false)
                     && waitSlotBump(*proc1, 0, c0);

    // 2. Live reanalyze Slot A without reopening file: Modal mode, 65 ms transient, [0.55..0.98] trim
    const uint64_t c1 = proc1->getSlotCompletionCount(0);
    const bool reanOk = proc1->reanalyzeSampleSlot(0, true, 65.0f, 0.55f, 0.98f)
                     && waitSlotBump(*proc1, 0, c1);

    const auto edit1 = proc1->getSampleSlotEditParams(0);
    SpectralSampleData data1;
    juce::String name1;
    proc1->getSampleSlotData(0, data1, name1);

    const bool reanParamsOk = edit1.modalMode
        && std::fabs(edit1.transientMs - 65.0f) < 0.1f
        && std::fabs(edit1.trimStart - 0.55f) < 1e-3f
        && std::fabs(edit1.trimEnd - 0.98f) < 1e-3f
        && edit1.durationSec > 0.9f
        && data1.valid && data1.isModalMode
        && std::abs(data1.transientLength - static_cast<int>(std::lround(0.065 * kSr))) <= 8;

    // 3. Draw custom pitch & amp curves into Slot A
    std::array<float, 64> customPitch {};
    std::array<float, 64> customAmp {};
    for (size_t i = 0; i < 64; ++i) {
        const float u = static_cast<float>(i) / 63.0f;
        customPitch[i] = -12.0f + 24.0f * u; // -12 st .. +12 st linear ramp
        customAmp[i]   = 0.20f + 0.75f * (1.0f - u);
    }
    const bool curveUpdated = proc1->updateSampleCurves(0, customPitch, customAmp);

    // 4. Serialize state and restore into fresh proc2 -> verify edit params + drawn curves persisted
    juce::MemoryBlock stateBlob;
    proc1->getStateInformation(stateBlob);

    auto proc2 = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc2->prepareToPlay(kSr, 256);
    proc2->setStateInformation(stateBlob.getData(), static_cast<int>(stateBlob.getSize()));

    const auto edit2 = proc2->getSampleSlotEditParams(0);
    SpectralSampleData data2;
    juce::String name2;
    proc2->getSampleSlotData(0, data2, name2);

    bool curvesMatch = data2.valid && (name2 == "two_tone_edit.wav");
    float maxCurveErr = 0.0f;
    for (size_t i = 0; i < 64; ++i) {
        const float ep = std::fabs(data2.pitchCurveSemi[i] - customPitch[i]);
        const float ea = std::fabs(data2.ampCurve[i] - customAmp[i]);
        maxCurveErr = std::max(maxCurveErr, std::max(ep, ea));
        if (ep > 1e-3f || ea > 1e-3f) {
            curvesMatch = false;
        }
    }

    const bool editRestoredOk = edit2.modalMode == edit1.modalMode
        && std::fabs(edit2.transientMs - 65.0f) < 0.1f
        && std::fabs(edit2.trimStart - 0.55f) < 1e-3f
        && std::fabs(edit2.trimEnd - 0.98f) < 1e-3f
        && edit2.durationSec > 0.9f
        && data2.isModalMode;

    check(loadOk && reanOk && reanParamsOk && curveUpdated && editRestoredOk && curvesMatch,
          "P07",
          "load=" + std::string(loadOk ? "ok" : "FAIL")
              + ", reanalyze=" + std::string(reanOk && reanParamsOk ? "ok" : "FAIL")
              + "(modal=" + (edit2.modalMode ? "true" : "false")
              + ",transMs=" + std::to_string(edit2.transientMs)
              + ",trim=[" + std::to_string(edit2.trimStart) + "," + std::to_string(edit2.trimEnd) + "])"
              + ", curvesPersist=" + std::string(curvesMatch ? "ok" : "FAIL")
              + "(maxErr=" + std::to_string(maxCurveErr) + ")");
}

// ============================================================================
// P08: Slot B Solo Playback (Slot A Empty) in MorphAB & SampleA + Ping-Pong
// ============================================================================
void testSlotBSoloPlayback() {
    constexpr double kSr = 48000.0;
    auto proc = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc->prepareToPlay(kSr, 256);
    proc->setCurrentProgram(23); // 24 CALIBRATED LAB INIT (clean uncolored signal path)
    proc->setPower(true);
    proc->clearSampleSlot(0); // Ensure Slot A is strictly empty

    // Load harmonic WAV into Slot B ONLY
    const uint64_t compB0 = proc->getSlotCompletionCount(1);
    const juce::String wavB64 = makeSyntheticWavBase64(kSr, 14400, false);
    const bool enqB = proc->requestSampleLoadFromBase64(1, "solo_b.wav", wavB64, false);
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (proc->getSlotCompletionCount(1) <= compB0 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    SpectralSampleData dataA, dataB;
    juce::String nameA, nameB;
    proc->getSampleSlotData(0, dataA, nameA);
    proc->getSampleSlotData(1, dataB, nameB);
    const bool slotBOnlyValid = enqB && !dataA.valid && dataB.valid;

    auto& apvts = proc->getAPVTS();
    setApvtsPlainValue(apvts, "seq_playing", 0.0f);
    setApvtsPlainValue(apvts, "sub_level", 0.0f); // Mute sub so ONLY Slot B resynthesis is measured
    setApvtsPlainValue(apvts, "bass_level", 0.90f);
    setApvtsPlainValue(apvts, "frame_speed", 1.25f);
    setApvtsPlainValue(apvts, "spec_cutoff", 12000.0f);
    setApvtsPlainValue(apvts, "zdf_cutoff", 16000.0f);

    // 1. BaseSpectrum = MorphAB (6), morph_ab = 1.0 -> pure Slot B playback + sustained ping-pong scan
    setApvtsPlainValue(apvts, "base_spectrum", 6.0f);
    setApvtsPlainValue(apvts, "morph_ab", 1.0f);

    juce::AudioBuffer<float> audio(2, 256);
    BufferHealth morphEarlyHealth;
    BufferHealth morphLateHealth;
    constexpr int kTotalBlocks = 520; // ~2.77 s @ 48 kHz (> 2 s so ping-pong rebound is exercised)
    for (int blk = 0; blk < kTotalBlocks; ++blk) {
        juce::MidiBuffer midi;
        if (blk == 0) {
            midi.addEvent(juce::MidiMessage::noteOn(1, 48, static_cast<uint8_t>(115)), 0);
        }
        audio.clear();
        proc->processBlock(audio, midi);
        if (blk < 32) {
            morphEarlyHealth.inspect(audio);
        } else if (blk >= kTotalBlocks - 48) {
            morphLateHealth.inspect(audio);
        }
    }
    // Release note cleanly
    {
        juce::MidiBuffer offMidi;
        offMidi.addEvent(juce::MidiMessage::noteOff(1, 48), 0);
        audio.clear();
        proc->processBlock(audio, offMidi);
    }

    // 2. BaseSpectrum = SampleA (5) while Slot A is empty -> graceful fallback to Slot B
    proc->reset();
    setApvtsPlainValue(apvts, "base_spectrum", 5.0f);
    BufferHealth sampleAFallbackHealth;
    for (int blk = 0; blk < 32; ++blk) {
        juce::MidiBuffer midi;
        if (blk == 0) {
            midi.addEvent(juce::MidiMessage::noteOn(1, 48, static_cast<uint8_t>(115)), 0);
        }
        audio.clear();
        proc->processBlock(audio, midi);
        sampleAFallbackHealth.inspect(audio);
    }

    const bool morphOk = (morphEarlyHealth.nonFinite == 0 && morphEarlyHealth.denormals == 0
                          && morphLateHealth.nonFinite == 0 && morphLateHealth.denormals == 0
                          && morphEarlyHealth.rms() > 0.03 && morphLateHealth.rms() > 0.015);
    const bool sampleAOk = (sampleAFallbackHealth.nonFinite == 0 && sampleAFallbackHealth.denormals == 0
                            && sampleAFallbackHealth.rms() > 0.03);

    check(slotBOnlyValid && morphOk && sampleAOk,
          "P08",
          "slotBOnly=" + std::string(slotBOnlyValid ? "true" : "false")
              + ", morphEarlyRms=" + std::to_string(morphEarlyHealth.rms())
              + ", morphLatePingPongRms=" + std::to_string(morphLateHealth.rms())
              + ", sampleAFallbackRms=" + std::to_string(sampleAFallbackHealth.rms()));
}

// ============================================================================
// P09: <RAW_SAMPLE_CONFIG> XML Roundtrip, Preset Reset & Zero-Alloc Raw Playback
// ============================================================================
void testRawSampleConfigXmlAndZeroAlloc() {
    constexpr double kSr = 48000.0;
    auto proc1 = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc1->prepareToPlay(kSr, 256);

    RawSampleConfig cfgIn;
    cfgIn.rawBlend    = 0.78f;
    cfgIn.combineMode = SampleCombineMode::Vocode;
    cfgIn.fxSend      = 0.22f;
    cfgIn.loopEnabled = true;
    cfgIn.keyTrack    = false;
    cfgIn.gainA       = 1.65f;
    cfgIn.gainB       = 0.45f;
    cfgIn.tuneA       = 7.0f;
    cfgIn.tuneB       = -5.0f;
    cfgIn.swapRoles   = true;
    proc1->setRawSampleConfig(cfgIn);

    const auto cfgDirect = proc1->getRawSampleConfig();
    const bool directMatch = std::fabs(cfgDirect.rawBlend - 0.78f) < 1e-4f
                          && cfgDirect.combineMode == SampleCombineMode::Vocode
                          && std::fabs(cfgDirect.fxSend - 0.22f) < 1e-4f
                          && cfgDirect.loopEnabled
                          && !cfgDirect.keyTrack
                          && std::fabs(cfgDirect.gainA - 1.65f) < 1e-4f
                          && std::fabs(cfgDirect.gainB - 0.45f) < 1e-4f
                          && std::fabs(cfgDirect.tuneA - 7.0f) < 1e-4f
                          && std::fabs(cfgDirect.tuneB - (-5.0f)) < 1e-4f
                          && cfgDirect.swapRoles;

    juce::MemoryBlock stateBlob;
    proc1->getStateInformation(stateBlob);

    auto proc2 = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc2->prepareToPlay(kSr, 256);
    proc2->setStateInformation(stateBlob.getData(), static_cast<int>(stateBlob.getSize()));

    const auto cfgRestored = proc2->getRawSampleConfig();
    const bool xmlMatch = std::fabs(cfgRestored.rawBlend - 0.78f) < 1e-3f
                       && cfgRestored.combineMode == SampleCombineMode::Vocode
                       && std::fabs(cfgRestored.fxSend - 0.22f) < 1e-3f
                       && cfgRestored.loopEnabled
                       && !cfgRestored.keyTrack
                       && std::fabs(cfgRestored.gainA - 1.65f) < 1e-3f
                       && std::fabs(cfgRestored.gainB - 0.45f) < 1e-3f
                       && std::fabs(cfgRestored.tuneA - 7.0f) < 1e-3f
                       && std::fabs(cfgRestored.tuneB - (-5.0f)) < 1e-3f
                       && cfgRestored.swapRoles;

    // setCurrentProgram() MUST reset rawBlend=0.0 and fxSend=1.0 cleanly
    proc2->setCurrentProgram(0);
    const auto cfgAfterPreset = proc2->getRawSampleConfig();
    const bool presetResetOk = std::fabs(cfgAfterPreset.rawBlend - 0.0f) < 1e-4f
                            && std::fabs(cfgAfterPreset.fxSend - 1.0f) < 1e-4f;

    // Load real audio into Slot A & Slot B, enable RAW CLEAN Layer mode, verify 0 RT heap allocs in processBlock
    const uint64_t compA0 = proc2->getSlotCompletionCount(0);
    const uint64_t compB0 = proc2->getSlotCompletionCount(1);
    const juce::String wavA = makeSyntheticWavBase64(kSr, 12000, false);
    const juce::String wavB = makeSyntheticWavBase64(kSr, 12000, true);
    const bool enqOk = proc2->requestSampleLoadFromBase64(0, "raw_a.wav", wavA, false)
                    && proc2->requestSampleLoadFromBase64(1, "raw_b.wav", wavB, false);
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while ((proc2->getSlotCompletionCount(0) <= compA0 || proc2->getSlotCompletionCount(1) <= compB0)
               && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    RawSampleConfig liveCfg;
    liveCfg.rawBlend    = 1.0f;
    liveCfg.combineMode = SampleCombineMode::Layer;
    liveCfg.fxSend      = 0.0f;
    liveCfg.loopEnabled = true;
    liveCfg.keyTrack    = false;
    proc2->setRawSampleConfig(liveCfg);
    proc2->setPower(true);
    setApvtsPlainValue(proc2->getAPVTS(), "seq_playing", 0.0f);
    setApvtsPlainValue(proc2->getAPVTS(), "morph_ab", 0.5f);

    juce::AudioBuffer<float> buf(2, 256);
    std::array<juce::MidiBuffer, 6> midis;
    midis[0].addEvent(juce::MidiMessage::noteOn(1, 60, static_cast<uint8_t>(115)), 0);
    midis[4].addEvent(juce::MidiMessage::noteOff(1, 60), 0);

    // Warm up 1 block outside audit
    {
        juce::MidiBuffer warm;
        buf.clear();
        proc2->processBlock(buf, warm);
    }

    BufferHealth rawRtHealth;
    size_t rawRtAllocs = 0;
    {
        ScopedZeroAllocAudit audit;
        for (size_t i = 0; i < midis.size(); ++i) {
            buf.clear();
            proc2->processBlock(buf, midis[i]);
            rawRtHealth.inspect(buf);
        }
        rawRtAllocs = audit.count();
    }

    const bool rtAudioOk = enqOk && rawRtAllocs == 0
                        && rawRtHealth.nonFinite == 0 && rawRtHealth.denormals == 0
                        && rawRtHealth.rms() > 0.05 && rawRtHealth.maxAbs <= 0.9885f;

    check(directMatch && xmlMatch && presetResetOk && rtAudioOk,
          "P09",
          "direct=" + std::string(directMatch ? "ok" : "FAIL")
              + ", xmlRoundtrip10=" + std::string(xmlMatch ? "ok" : "FAIL")
              + ", presetReset=" + std::string(presetResetOk ? "ok" : "FAIL")
              + "(raw=" + std::to_string(cfgAfterPreset.rawBlend) + ",fx=" + std::to_string(cfgAfterPreset.fxSend) + ")"
              + ", rawRtAllocs=" + std::to_string(rawRtAllocs)
              + ", rms=" + std::to_string(rawRtHealth.rms()));
}

// ============================================================================
// P10: Patches-Only Preservation, 4-Bass-Slot XML + Legacy Fallback & Stuck-Note Switch
// ============================================================================
void testSequencerLock() {
    auto proc1 = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc1->prepareToPlay(48000.0, 256);

    // 1. Fresh boot starts with a clean blank 1-bar pattern (no starter presets!)
    auto patBoot = std::make_unique<GroovePattern>();
    proc1->copyGroovePattern(*patBoot);
    int bootActive = 0;
    for (size_t s = 0; s < kNumSeqSteps; ++s) {
        for (size_t l = 0; l < kNumPercLanes; ++l) {
            if (patBoot->percLanes[l][s].active) ++bootActive;
        }
        for (size_t bs = 0; bs < kNumBassSlots; ++bs) {
            if (patBoot->bassSlots[bs][s].gate || patBoot->bassSlots[bs][s].tie) ++bootActive;
        }
    }
    const bool cleanBoot = (patBoot->numBars == 1) && (patBoot->lengthSteps == 16) && (bootActive == 0);

    // 2. Paint multi-slot pattern + BassSlotTone + custom BPM/Swing -> switching presets preserves ALL of them!
    setApvtsPlainValue(proc1->getAPVTS(), "master_bpm",   122.0f);
    setApvtsPlainValue(proc1->getAPVTS(), "master_swing", 0.28f);
    proc1->updateSeqStep(true, 0, 0, true, 0.92f, 48, false, true,  -1, 0, 0, 0, 1.0f, false);
    proc1->updateSeqStep(true, 1, 4, true, 0.85f, 51, true,  false, -1, 0, 0, 0, 1.0f, false);
    proc1->updateSeqStep(true, 2, 8, true, 0.88f, 55, false, true,  -1, 0, 0, 0, 1.0f, false);
    proc1->updateSeqStep(true, 3, 2, true, 0.90f, 60, false, false, -1, 0, 0, 0, 1.0f, false);

    BassSlotTone tone2 {};
    tone2.enabled          = true;
    tone2.solo             = false;
    tone2.spectrumOverride = 7; // Pure Sub Sine
    tone2.transposeSemi    = -12;
    tone2.level            = 1.18f;
    tone2.pan              = -0.42f;
    tone2.cutoffOffsetOct  = 1.25f;
    tone2.resOffset        = 0.18f;
    tone2.decayScale       = 0.55f;
    tone2.subBlend         = 0.70f;
    tone2.fmOffset         = 0.30f;
    tone2.modalOffset      = 0.12f;
    proc1->updateBassSlotTone(2, tone2);
    // Polymetric slot 1 length via -(slot + 1) convention (lane=-2 -> slot 1) & clearSlot on slot 3
    proc1->executeSeqCommand("laneLength", 0, -2, 0, 11, 0);
    proc1->executeSeqCommand("clearSlot",  0,  3, 0,  0, 0);

    proc1->setCurrentProgram(0);
    proc1->setCurrentProgram(11);
    const auto& preset11Params = getFactoryPreset(11).params;
    auto patAfterPreset = std::make_unique<GroovePattern>();
    proc1->copyGroovePattern(*patAfterPreset);
    const float bpmAfterPreset   = getApvtsPlainValue(proc1->getAPVTS(), "master_bpm");
    const float swingAfterPreset = getApvtsPlainValue(proc1->getAPVTS(), "master_swing");
    const float grimeAfterPreset = getApvtsPlainValue(proc1->getAPVTS(), "grime_drive");

    const bool patchesOnlyPreserved = patAfterPreset->bassSlots[0][0].gate && (patAfterPreset->bassSlots[0][0].midiNote == 48)
                                   && patAfterPreset->bassSlots[1][4].gate && (patAfterPreset->bassSlots[1][4].midiNote == 51)
                                   && patAfterPreset->bassSlots[2][8].gate && (patAfterPreset->bassSlots[2][8].midiNote == 55)
                                   && !patAfterPreset->bassSlots[3][2].gate // cleared by clearSlot!
                                   && (patAfterPreset->bassSlotLength[1] == 11)
                                   && (patAfterPreset->bassTones[2].spectrumOverride == 7)
                                   && (patAfterPreset->bassTones[2].transposeSemi == -12)
                                   && (std::fabs(bpmAfterPreset - 122.0f) < 0.1f)
                                   && (std::fabs(swingAfterPreset - 0.28f) < 1e-3f)
                                   && (std::fabs(grimeAfterPreset - preset11Params.grimeDrive) < 0.02f);

    // 3. 4-Bass-Slot + BassSlotTone XML roundtrip into fresh proc2
    juce::MemoryBlock stateBlob;
    proc1->getStateInformation(stateBlob);
    auto proc2 = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc2->prepareToPlay(48000.0, 256);
    proc2->setStateInformation(stateBlob.getData(), static_cast<int>(stateBlob.getSize()));
    auto patXml = std::make_unique<GroovePattern>();
    proc2->copyGroovePattern(*patXml);
    const bool fourSlotXmlOk = patXml->bassSlots[0][0].gate && (patXml->bassSlots[0][0].midiNote == 48)
                            && patXml->bassSlots[1][4].gate && (patXml->bassSlots[1][4].midiNote == 51)
                            && patXml->bassSlots[2][8].gate && (patXml->bassSlots[2][8].midiNote == 55)
                            && !patXml->bassSlots[3][2].gate
                            && (patXml->bassSlotLength[1] == 11)
                            && (patXml->bassTones[2].spectrumOverride == 7)
                            && (patXml->bassTones[2].transposeSemi == -12)
                            && (std::fabs(patXml->bassTones[2].pan - (-0.42f)) < 1e-3f)
                            && (std::fabs(patXml->bassTones[2].decayScale - 0.55f) < 1e-3f);

    // 4. Legacy single-slot XML fallback (NO <BASS_SLOT> tags & NO slot attribute on <BASS_STEP>)
    bool legacyFallbackOk = false;
    {
        juce::XmlElement legacyRoot("BRAUN_HX64_STATE");
        legacyRoot.setAttribute("version", 1);
        legacyRoot.setAttribute("currentProgram", 0);
        legacyRoot.setAttribute("isPoweredOn", 1);
        auto* patEl = legacyRoot.createNewChildElement("GROOVE_PATTERN");
        patEl->setAttribute("numBars", 1);
        patEl->setAttribute("lengthSteps", 16);
        patEl->setAttribute("bassLength", 12);
        patEl->setAttribute("laneLen0", 16);
        patEl->setAttribute("laneLen1", 16);
        patEl->setAttribute("laneLen2", 16);
        patEl->setAttribute("laneLen3", 16);
        auto* bsEl = patEl->createNewChildElement("BASS_STEP");
        bsEl->setAttribute("step", 0);
        bsEl->setAttribute("gate", 1);
        bsEl->setAttribute("note", 48);
        bsEl->setAttribute("vel", 0.90);
        bsEl->setAttribute("slide", 0);
        bsEl->setAttribute("accent", 1);
        bsEl->setAttribute("rateLock", -1);

        juce::MemoryBlock legacyBlob;
        juce::AudioProcessor::copyXmlToBinary(legacyRoot, legacyBlob);
        auto procLegacy = std::make_unique<BRAUN_HX64AudioProcessor>();
        procLegacy->prepareToPlay(48000.0, 256);
        procLegacy->setStateInformation(legacyBlob.getData(), static_cast<int>(legacyBlob.getSize()));

        auto patLeg = std::make_unique<GroovePattern>();
        procLegacy->copyGroovePattern(*patLeg);
        const auto defTones = detail::makeDefaultBassTones();
        legacyFallbackOk = (patLeg->bassSlotLength[0] == 12)
                        && patLeg->bassSlots[0][0].gate
                        && (patLeg->bassSlots[0][0].midiNote == 48)
                        && patLeg->bassSlots[0][0].accent
                        && (patLeg->bassTones[0].spectrumOverride == defTones[0].spectrumOverride)
                        && (patLeg->bassTones[1].spectrumOverride == defTones[1].spectrumOverride)
                        && (patLeg->bassTones[2].spectrumOverride == defTones[2].spectrumOverride)
                        && (patLeg->bassTones[3].spectrumOverride == defTones[3].spectrumOverride);
    }

    // 5. Stuck-Note Release on Preset Switch: hold live MIDI note -> setCurrentProgram() -> 0 active voices!
    proc2->setPower(true);
    setApvtsPlainValue(proc2->getAPVTS(), "seq_playing", 0.0f);
    juce::AudioBuffer<float> audio(2, 256);
    {
        juce::MidiBuffer onMidi;
        onMidi.addEvent(juce::MidiMessage::noteOn(1, 48, static_cast<uint8_t>(112)), 0);
        audio.clear();
        proc2->processBlock(audio, onMidi);
        juce::MidiBuffer empty;
        for (int b = 0; b < 3; ++b) {
            audio.clear();
            proc2->processBlock(audio, empty);
        }
    }
    const int voicesHeld = proc2->getDspEngine().getBassEngine().getActiveVoiceCount();
    proc2->setCurrentProgram(5); // Must call triggerAllNotesOff()!
    setApvtsPlainValue(proc2->getAPVTS(), "bass_release", 0.01f); // Fast drain if gate was cleanly released
    {
        juce::MidiBuffer empty;
        for (int b = 0; b < 24; ++b) {
            audio.clear();
            proc2->processBlock(audio, empty);
        }
    }
    const int voicesAfterPresetSwitch = proc2->getDspEngine().getBassEngine().getActiveVoiceCount();
    const bool stuckReleaseOk = (voicesHeld > 0) && (voicesAfterPresetSwitch == 0);

    check(cleanBoot && patchesOnlyPreserved && fourSlotXmlOk && legacyFallbackOk && stuckReleaseOk,
          "P10",
          "cleanBoot=" + std::string(cleanBoot ? "ok" : "FAIL")
              + ", patchesOnly=" + std::string(patchesOnlyPreserved ? "ok" : "FAIL")
              + ", 4slotXml=" + std::string(fourSlotXmlOk ? "ok" : "FAIL")
              + ", legacyXml=" + std::string(legacyFallbackOk ? "ok" : "FAIL")
              + ", presetSwitchRelease=" + std::to_string(voicesHeld) + "->" + std::to_string(voicesAfterPresetSwitch));
}

// ============================================================================
// P11: 32-Bar Sequencer Commands (4 Bass Slots), Sparse XML Tie & 15-Field RawConfig
// ============================================================================
void testMultiBarCommandsSparseXmlAnd15FieldRawConfig() {
    auto proc1 = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc1->prepareToPlay(48000.0, 256);

    // 1. setBars(4) -> paint steps across slots 0 & 2 -> dupBars (8 bars) -> copyBar -> clearBar
    proc1->executeSeqCommand("clear", 0, 0, 4, 16, 0);
    proc1->executeSeqCommand("setBars", 4, 0, 4, 16, 0);
    auto pat4 = std::make_unique<GroovePattern>();
    proc1->copyGroovePattern(*pat4);
    const bool setBars4Ok = (pat4->numBars == 4 && pat4->lengthSteps == 64
                             && pat4->bassSlotLength[0] == 64 && pat4->bassSlotLength[2] == 64);

    // Paint Bar 0 perc step 2 + bass slot 0 step 14..15 tie + bass slot 2 step 12 gate
    proc1->updateSeqStep(false, 0, 2, true, 0.88f);
    proc1->updateSeqStep(true,  0, 14, true,  0.92f, 51, false, true,  -1, 0.0f, 0.0f, 0.0f, 1.0f, false);
    proc1->updateSeqStep(true,  0, 15, false, 0.92f, 51, false, false, -1, 0.0f, 0.0f, 0.0f, 1.0f, true);
    proc1->updateSeqStep(true,  2, 12, true,  0.86f, 60, false, true,  -1, 0.0f, 0.0f, 0.0f, 1.0f, false);

    // dupBars -> 8 bars (128 steps); Bar 0 copied cleanly to Bar 4 (steps 64..79) across ALL 4 bass slots
    proc1->executeSeqCommand("dupBars", 0, 0, 4, 16, 0);
    auto pat8 = std::make_unique<GroovePattern>();
    proc1->copyGroovePattern(*pat8);
    const bool dupBars8Ok = (pat8->numBars == 8 && pat8->lengthSteps == 128
                             && pat8->bassSlotLength[0] == 128 && pat8->bassSlotLength[2] == 128)
                         && pat8->percLanes[0][66].active
                         && pat8->bassSlots[0][78].gate && (pat8->bassSlots[0][78].midiNote == 51)
                         && pat8->bassSlots[0][79].tie
                         && pat8->bassSlots[2][76].gate && (pat8->bassSlots[2][76].midiNote == 60);

    // Paint held-out bass note spanning Bar 3 -> Bar 4 boundary (step 63 gate -> steps 64..66 tie)
    proc1->updateSeqStep(true, 0, 63, true,  0.95f, 55, false, false, -1, 0.0f, 0.0f, 0.0f, 1.0f, false);
    proc1->updateSeqStep(true, 0, 64, false, 0.95f, 55, false, false, -1, 0.0f, 0.0f, 0.0f, 1.0f, true);
    proc1->updateSeqStep(true, 0, 65, false, 0.95f, 55, false, false, -1, 0.0f, 0.0f, 0.0f, 1.0f, true);
    proc1->updateSeqStep(true, 0, 66, false, 0.95f, 55, false, false, -1, 0.0f, 0.0f, 0.0f, 1.0f, true);

    // copyBar: Bar 4 (steps 64..79) -> Bar 6 (steps 96..111), then clearBar: Bar 6
    proc1->executeSeqCommand("copyBar", 0, 4, 0, 6, 0);
    auto patCopied = std::make_unique<GroovePattern>();
    proc1->copyGroovePattern(*patCopied);
    const bool copyBarOk = patCopied->percLanes[0][98].active
                        && patCopied->bassSlots[0][96].tie && patCopied->bassSlots[0][110].gate
                        && patCopied->bassSlots[2][108].gate;

    proc1->executeSeqCommand("clearBar", 0, 6, 0, 0, 0);
    auto patCleared = std::make_unique<GroovePattern>();
    proc1->copyGroovePattern(*patCleared);
    const bool clearBarOk = !patCleared->percLanes[0][98].active
                         && !patCleared->bassSlots[0][96].tie && !patCleared->bassSlots[0][110].gate
                         && !patCleared->bassSlots[2][108].gate;

    // 2. Configure ALL 15 RawSampleConfig fields
    RawSampleConfig cfg15;
    cfg15.rawBlend    = 0.88f;
    cfg15.combineMode = SampleCombineMode::Vocode;
    cfg15.fxSend      = 0.12f;
    cfg15.loopEnabled = true;
    cfg15.loopB       = true;
    cfg15.keyTrack    = false;
    cfg15.keyTrackB   = true;
    cfg15.gainA       = 1.45f;
    cfg15.gainB       = 0.72f;
    cfg15.tuneA       = -3.0f;
    cfg15.tuneB       = 9.0f;
    cfg15.swapRoles   = true;
    cfg15.vocFocus    = 0.82f;
    cfg15.vocShift    = -4.5f;
    cfg15.vocGrit     = 0.58f;
    proc1->setRawSampleConfig(cfg15);

    // 3. Full binary/XML roundtrip into fresh proc2
    juce::MemoryBlock blob;
    proc1->getStateInformation(blob);

    auto proc2 = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc2->prepareToPlay(48000.0, 256);
    proc2->setStateInformation(blob.getData(), static_cast<int>(blob.getSize()));

    auto patRestored = std::make_unique<GroovePattern>();
    proc2->copyGroovePattern(*patRestored);
    const bool sparseXmlPatOk = (patRestored->numBars == 8 && patRestored->lengthSteps == 128)
                             && patRestored->percLanes[0][2].active && patRestored->percLanes[0][66].active
                             && !patRestored->percLanes[0][98].active
                             && patRestored->bassSlots[0][63].gate && (patRestored->bassSlots[0][63].midiNote == 55)
                             && patRestored->bassSlots[0][64].tie && patRestored->bassSlots[0][65].tie && patRestored->bassSlots[0][66].tie
                             && !patRestored->bassSlots[0][67].tie
                             && patRestored->bassSlots[2][76].gate && (patRestored->bassSlots[2][76].midiNote == 60);

    const auto c2 = proc2->getRawSampleConfig();
    const bool raw15Ok = std::fabs(c2.rawBlend - 0.88f) < 1e-3f
                      && c2.combineMode == SampleCombineMode::Vocode
                      && std::fabs(c2.fxSend - 0.12f) < 1e-3f
                      && c2.loopEnabled && c2.loopB
                      && !c2.keyTrack && c2.keyTrackB
                      && std::fabs(c2.gainA - 1.45f) < 1e-3f
                      && std::fabs(c2.gainB - 0.72f) < 1e-3f
                      && std::fabs(c2.tuneA - (-3.0f)) < 1e-3f
                      && std::fabs(c2.tuneB - 9.0f) < 1e-3f
                      && c2.swapRoles
                      && std::fabs(c2.vocFocus - 0.82f) < 1e-3f
                      && std::fabs(c2.vocShift - (-4.5f)) < 1e-3f
                      && std::fabs(c2.vocGrit - 0.58f) < 1e-3f;

    check(setBars4Ok && dupBars8Ok && copyBarOk && clearBarOk && sparseXmlPatOk && raw15Ok,
          "P11",
          "setBars4=" + std::string(setBars4Ok ? "ok" : "FAIL")
              + ", dupBars8=" + std::string(dupBars8Ok ? "ok" : "FAIL")
              + ", copyBar=" + std::string(copyBarOk ? "ok" : "FAIL")
              + ", clearBar=" + std::string(clearBarOk ? "ok" : "FAIL")
              + ", sparseXmlTie=" + std::string(sparseXmlPatOk ? "ok" : "FAIL")
              + ", raw15Fields=" + std::string(raw15Ok ? "ok" : "FAIL"));
}

// ============================================================================
// P12: Sequencer DEL BAR (4 Bass Slots + orphan-tie), Patches-Only Reload & Blank INIT
// ============================================================================
void testDeleteBarAndResetCommands() {
    auto proc = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc->prepareToPlay(48000.0, 256);

    // 1. deleteBar on a 4-bar pattern with distinct bars, Bar 1->2 held tie on slots 0 & 2, and shorter polymetric lanes
    proc->executeSeqCommand("clear", 0, 0, 4, 16, 0);
    proc->executeSeqCommand("setBars", 4, 0, 4, 16, 0);
    // Keep Lane 2 perc polymetric shorter (13) and Bass Slot 1 shorter (11)
    proc->executeSeqCommand("laneLength", 0,  2, 4, 13, 0);
    proc->executeSeqCommand("laneLength", 0, -2, 0, 11, 0);

    // Paint distinct perc & bass markers in Bar 0..3 across slots 0 & 2
    proc->updateSeqStep(false, 0,  0, true,  0.90f);
    proc->updateSeqStep(true,  0,  0, true,  0.90f, 48, false, false, -1, 0, 0, 0, 1.0f, false); // Bar 0: 48
    proc->updateSeqStep(false, 0, 16, true,  0.85f);
    proc->updateSeqStep(true,  0, 31, true,  0.90f, 50, false, false, -1, 0, 0, 0, 1.0f, false); // Bar 1 end: 50
    proc->updateSeqStep(true,  0, 32, false, 0.90f, 50, false, false, -1, 0, 0, 0, 1.0f, true);  // Bar 2 start: tie from Bar 1
    proc->updateSeqStep(true,  2, 31, true,  0.88f, 60, false, false, -1, 0, 0, 0, 1.0f, false); // Slot 2 Bar 1 end
    proc->updateSeqStep(true,  2, 32, false, 0.88f, 60, false, false, -1, 0, 0, 0, 1.0f, true);  // Slot 2 Bar 2 orphan tie!
    proc->updateSeqStep(false, 1, 34, true,  0.80f);
    proc->updateSeqStep(true,  0, 34, true,  0.90f, 53, false, false, -1, 0, 0, 0, 1.0f, false); // Bar 2: 53
    proc->updateSeqStep(false, 0, 48, true,  0.95f);
    proc->updateSeqStep(true,  0, 48, true,  0.90f, 55, false, false, -1, 0, 0, 0, 1.0f, false); // Bar 3: 55
    proc->updateSeqStep(true,  2, 48, true,  0.85f, 67, false, false, -1, 0, 0, 0, 1.0f, false); // Slot 2 Bar 3: 67

    // Delete Bar 1 (lane = 1)
    proc->executeSeqCommand("deleteBar", 0, 1, 0, 0, 0);
    auto patDel = std::make_unique<GroovePattern>();
    proc->copyGroovePattern(*patDel);

    bool trailingZeroed = true;
    for (size_t s = 48; s < 64; ++s) {
        for (size_t bs = 0; bs < kNumBassSlots; ++bs) {
            if (patDel->bassSlots[bs][s].gate || patDel->bassSlots[bs][s].tie) trailingZeroed = false;
        }
        for (size_t l = 0; l < kNumPercLanes; ++l) {
            if (patDel->percLanes[l][s].active) trailingZeroed = false;
        }
    }

    const bool delBar4To3Ok = (patDel->numBars == 3)
                           && (patDel->lengthSteps == 48)
                           && (patDel->bassSlotLength[0] == 48)
                           && (patDel->bassSlotLength[1] == 11) // shorter polymetric bass slot preserved!
                           && (patDel->percLaneLength[0] == 48)
                           && (patDel->percLaneLength[2] == 13) // shorter polymetric perc lane preserved!
                           && patDel->bassSlots[0][0].gate && (patDel->bassSlots[0][0].midiNote == 48)
                           && !patDel->bassSlots[0][16].tie     // orphan tie cleared on slot 0!
                           && !patDel->bassSlots[2][16].tie     // orphan tie cleared on slot 2!
                           && patDel->percLanes[1][18].active   // old Bar 2 step 34 -> Bar 1 step 18
                           && patDel->bassSlots[0][18].gate && (patDel->bassSlots[0][18].midiNote == 53)
                           && patDel->percLanes[0][32].active   // old Bar 3 step 48 -> Bar 2 step 32
                           && patDel->bassSlots[0][32].gate && (patDel->bassSlots[0][32].midiNote == 55)
                           && patDel->bassSlots[2][32].gate && (patDel->bassSlots[2][32].midiNote == 67)
                           && trailingZeroed;

    // Deleting on a 1-bar pattern must safely clear Bar 0 without dropping numBars < 1
    proc->executeSeqCommand("setBars", 1, 0, 4, 16, 0);
    proc->updateSeqStep(false, 0, 0, true, 0.90f);
    proc->updateSeqStep(true,  0, 0, true, 0.90f, 48);
    proc->updateSeqStep(true,  3, 0, true, 0.85f, 60);
    proc->executeSeqCommand("deleteBar", 0, 0, 0, 0, 0);
    auto patDel1 = std::make_unique<GroovePattern>();
    proc->copyGroovePattern(*patDel1);
    const bool delBar1Ok = (patDel1->numBars == 1) && (patDel1->lengthSteps == 16)
                        && !patDel1->percLanes[0][0].active
                        && !patDel1->bassSlots[0][0].gate && !patDel1->bassSlots[3][0].gate;

    // 2. Patches-only resetToCurrentPreset(): reloads sound patch while PRESERVING pattern, BPM, swing & transport!
    proc->setCurrentProgram(11); // 12 DUB TECHNO MIN9 STAB
    proc->setPower(true);
    setApvtsPlainValue(proc->getAPVTS(), "seq_playing",  1.0f);
    setApvtsPlainValue(proc->getAPVTS(), "master_bpm",   177.0f);
    setApvtsPlainValue(proc->getAPVTS(), "master_swing", 0.33f);
    setApvtsPlainValue(proc->getAPVTS(), "grime_drive",  0.95f);
    proc->executeSeqCommand("setBars", 2, 0, 4, 16, 0);
    proc->updateSeqStep(true, 0, 0, true, 0.90f, 48);
    proc->updateSeqStep(true, 2, 5, true, 0.88f, 60);

    proc->resetToCurrentPreset();
    const auto& preset11 = getFactoryPreset(11);
    auto patReloaded = std::make_unique<GroovePattern>();
    proc->copyGroovePattern(*patReloaded);
    const bool reloadPresetOk = (proc->getCurrentProgram() == 11)
                             && (std::fabs(getApvtsPlainValue(proc->getAPVTS(), "grime_drive") - preset11.params.grimeDrive) < 0.02f)
                             && (std::fabs(getApvtsPlainValue(proc->getAPVTS(), "master_bpm") - 177.0f) < 0.1f)
                             && (std::fabs(getApvtsPlainValue(proc->getAPVTS(), "master_swing") - 0.33f) < 1e-3f)
                             && (patReloaded->numBars == 2)
                             && patReloaded->bassSlots[0][0].gate && (patReloaded->bassSlots[0][0].midiNote == 48)
                             && patReloaded->bassSlots[2][5].gate && (patReloaded->bassSlots[2][5].midiNote == 60)
                             && proc->isPower()
                             && (getApvtsPlainValue(proc->getAPVTS(), "seq_playing") > 0.5f);

    // 3. resetToBlankInit(): clears Sample Slots A/B, resets GroovePattern to blank 1-bar, resets BPM=140 / Swing=0, loads Init 23
    const uint64_t compA0 = proc->getSlotCompletionCount(0);
    const juce::String wavB64 = makeSyntheticWavBase64(48000.0, 12000, false);
    const bool enqA = proc->requestSampleLoadFromBase64(0, "init_clear_test.wav", wavB64, false);
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (proc->getSlotCompletionCount(0) <= compA0 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    RawSampleConfig dirtyRaw;
    dirtyRaw.rawBlend    = 0.92f;
    dirtyRaw.fxSend      = 0.10f;
    dirtyRaw.combineMode = SampleCombineMode::Vocode;
    proc->setRawSampleConfig(dirtyRaw);

    proc->resetToBlankInit();
    auto patInit = std::make_unique<GroovePattern>();
    proc->copyGroovePattern(*patInit);
    const auto rawInit = proc->getRawSampleConfig();
    int initActiveSteps = 0;
    for (size_t s = 0; s < kNumSeqSteps; ++s) {
        for (size_t bs = 0; bs < kNumBassSlots; ++bs) {
            if (patInit->bassSlots[bs][s].gate || patInit->bassSlots[bs][s].tie) ++initActiveSteps;
        }
        for (size_t l = 0; l < kNumPercLanes; ++l) {
            if (patInit->percLanes[l][s].active) ++initActiveSteps;
        }
    }
    const bool slotsCleared = !proc->getDspEngine().getSampleSlot(0).hasValidData()
                           && !proc->getDspEngine().getSampleSlot(1).hasValidData()
                           && !proc->getDspEngine().getRawSampleSlot(0).hasValidData()
                           && !proc->getDspEngine().getRawSampleSlot(1).hasValidData();
    const bool blankInitOk = enqA && slotsCleared
                          && (proc->getCurrentProgram() == static_cast<int>(kNumFactoryPresets) - 1)
                          && (patInit->numBars == 1)
                          && (patInit->lengthSteps == 16)
                          && (initActiveSteps == 0)
                          && (std::fabs(getApvtsPlainValue(proc->getAPVTS(), "master_bpm") - 140.0f) < 0.1f)
                          && (std::fabs(getApvtsPlainValue(proc->getAPVTS(), "master_swing") - 0.0f) < 1e-3f)
                          && (std::fabs(rawInit.rawBlend - 0.0f) < 1e-4f)
                          && (std::fabs(rawInit.fxSend - 1.0f) < 1e-4f);

    check(delBar4To3Ok && delBar1Ok && reloadPresetOk && blankInitOk,
          "P12",
          "delBar4->3=" + std::string(delBar4To3Ok ? "ok" : "FAIL")
              + ", delBar1Safe=" + std::string(delBar1Ok ? "ok" : "FAIL")
              + ", reloadPresetPatchesOnly=" + std::string(reloadPresetOk ? "ok" : "FAIL")
              + ", blankInit=" + std::string(blankInitOk ? "ok" : "FAIL")
              + "(prog=" + std::to_string(proc->getCurrentProgram())
              + ",bars=" + std::to_string(patInit->numBars)
              + ",steps=" + std::to_string(initActiveSteps) + ")");
}

// ============================================================================
// P13: Per-Slot CAPTURE PATCH, XML Roundtrip, Corrupted Fallback, Clear/INIT & 0 RT Allocs
// ============================================================================
void testCapturedSlotPatchesPersistenceAndZeroAlloc() {
    auto proc1 = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc1->prepareToPlay(48000.0, 256);

    // 1. Load Preset 11 (12 DUB TECHNO MIN9 STAB), dirty bassTones[0], then capture to B1 (slot 0)
    proc1->setCurrentProgram(11);
    BassSlotTone dirtyTone {};
    dirtyTone.enabled          = true;
    dirtyTone.solo             = false;
    dirtyTone.spectrumOverride = 3;
    dirtyTone.transposeSemi    = 7;
    dirtyTone.level            = 0.65f;
    dirtyTone.pan              = 0.50f;
    dirtyTone.cutoffOffsetOct  = 1.2f;
    dirtyTone.resOffset        = 0.25f;
    dirtyTone.decayScale       = 0.40f;
    dirtyTone.subBlend         = 0.20f;
    dirtyTone.fmOffset         = 0.45f;
    dirtyTone.modalOffset      = 0.30f;
    proc1->updateBassSlotTone(0, dirtyTone);

    proc1->captureCurrentPatchToBassSlot(0);

    auto pat1 = std::make_unique<GroovePattern>();
    proc1->copyGroovePattern(*pat1);
    auto cap1 = std::make_unique<CapturedSlotPatchBank>();
    proc1->copyCapturedSlotPatches(*cap1);

    const auto& bt0 = pat1->bassTones[0];
    const bool toneNeutralized = bt0.enabled && !bt0.solo
                              && (bt0.spectrumOverride == -1)
                              && (bt0.transposeSemi == 0)
                              && (std::fabs(bt0.level - 1.0f) < 1e-4f)
                              && (std::fabs(bt0.pan) < 1e-4f)
                              && (std::fabs(bt0.cutoffOffsetOct) < 1e-4f)
                              && (std::fabs(bt0.resOffset) < 1e-4f)
                              && (std::fabs(bt0.decayScale - 1.0f) < 1e-4f)
                              && (std::fabs(bt0.subBlend - 1.0f) < 1e-4f)
                              && (std::fabs(bt0.fmOffset) < 1e-4f)
                              && (std::fabs(bt0.modalOffset) < 1e-4f);
    const bool cap0Ok = (*cap1)[0].active
                     && (std::strcmp((*cap1)[0].name.data(), "12 DUB TECHNO MIN9 STAB") == 0)
                     && ((*cap1)[0].params.bassVoiceMode == BassVoiceMode::Poly8)
                     && ((*cap1)[0].params.bassChordMode == BassChordMode::Minor9th)
                     && ((*cap1)[0].params.spaceMode == SpaceMode::DubEchoSync);

    // 2. Switch to Preset 0 (01 FILTHY WOBBLE SUB) -> verify captured[0] preserved -> capture into B2 (slot 1)
    proc1->setCurrentProgram(0);
    proc1->copyCapturedSlotPatches(*cap1);
    const bool cap0PreservedOnSwitch = (*cap1)[0].active
                                    && (std::strcmp((*cap1)[0].name.data(), "12 DUB TECHNO MIN9 STAB") == 0);

    proc1->captureCurrentPatchToBassSlot(1);
    proc1->copyCapturedSlotPatches(*cap1);
    const bool cap1Ok = (*cap1)[1].active
                     && (std::strcmp((*cap1)[1].name.data(), "01 FILTHY WOBBLE SUB") == 0)
                     && ((*cap1)[1].params.bassVoiceMode == BassVoiceMode::MonoLegato);

    // Switch live patch to a 3rd preset (Preset 14) before saving state
    proc1->setCurrentProgram(14);
    proc1->updateSeqStep(true, 0, 0, true, 0.90f, 48, false, true,  -1, 0, 0, 0, 1.0f, false);
    proc1->updateSeqStep(true, 0, 1, false, 0.90f, 48, false, false, -1, 0, 0, 0, 1.0f, true);
    proc1->updateSeqStep(true, 1, 0, true, 0.92f, 36, false, true,  -1, 0, 0, 0, 1.0f, false);
    proc1->updateSeqStep(true, 1, 2, true, 0.88f, 39, true,  false, -1, 0, 0, 0, 1.0f, false);

    // 3. Full getStateInformation / setStateInformation roundtrip into fresh proc2
    juce::MemoryBlock stateBlob;
    proc1->getStateInformation(stateBlob);

    auto proc2 = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc2->prepareToPlay(48000.0, 256);
    proc2->setStateInformation(stateBlob.getData(), static_cast<int>(stateBlob.getSize()));

    auto cap2 = std::make_unique<CapturedSlotPatchBank>();
    proc2->copyCapturedSlotPatches(*cap2);
    const bool xmlRoundtripOk = (*cap2)[0].active && (*cap2)[1].active
                             && !(*cap2)[2].active && !(*cap2)[3].active
                             && (std::strcmp((*cap2)[0].name.data(), "12 DUB TECHNO MIN9 STAB") == 0)
                             && ((*cap2)[0].params.bassChordMode == BassChordMode::Minor9th)
                             && ((*cap2)[0].params.spaceMode == SpaceMode::DubEchoSync)
                             && ((*cap2)[0].msegs[0].numNodes == (*cap1)[0].msegs[0].numNodes)
                             && ((*cap2)[0].msegs[0].oneShot == (*cap1)[0].msegs[0].oneShot)
                             && (std::strcmp((*cap2)[1].name.data(), "01 FILTHY WOBBLE SUB") == 0)
                             && ((*cap2)[1].params.bassVoiceMode == BassVoiceMode::MonoLegato)
                             && ((*cap2)[1].msegs[0].numNodes == (*cap1)[1].msegs[0].numNodes);

    // 4. Corrupted <CAPTURED_BASS_PATCH> blob safely skipped without crash
    bool corruptSkippedOk = false;
    {
        juce::XmlElement badState("BRAUN_HX64_STATE");
        badState.setAttribute("version", 1);
        badState.setAttribute("currentProgram", 0);
        badState.setAttribute("isPoweredOn", 1);
        auto* badCap0 = badState.createNewChildElement("CAPTURED_BASS_PATCH");
        badCap0->setAttribute("slot", 0);
        badCap0->setAttribute("active", 1);
        badCap0->setAttribute("name", "CORRUPTED_SLOT");
        badCap0->addTextElement("!!!NOT_VALID_GZIP_BASE64!!!");
        auto* badCapOob = badState.createNewChildElement("CAPTURED_BASS_PATCH");
        badCapOob->setAttribute("slot", 99);
        badCapOob->setAttribute("active", 1);
        badCapOob->setAttribute("name", "OOB_SLOT");
        badCapOob->addTextElement("AAAA");

        juce::MemoryBlock badBlob;
        juce::AudioProcessor::copyXmlToBinary(badState, badBlob);
        auto procCorrupt = std::make_unique<BRAUN_HX64AudioProcessor>();
        procCorrupt->prepareToPlay(48000.0, 256);
        procCorrupt->setStateInformation(badBlob.getData(), static_cast<int>(badBlob.getSize()));
        auto capCorrupt = std::make_unique<CapturedSlotPatchBank>();
        procCorrupt->copyCapturedSlotPatches(*capCorrupt);
        corruptSkippedOk = !(*capCorrupt)[0].active && !(*capCorrupt)[1].active
                        && !(*capCorrupt)[2].active && !(*capCorrupt)[3].active;
    }

    // 5. Strictly 0 RT heap allocations inside processBlock with 2 captured slots + live MIDI concurrently
    proc2->setPower(true);
    setApvtsPlainValue(proc2->getAPVTS(), "seq_playing", 1.0f);
    juce::AudioBuffer<float> audio(2, 256);
    juce::MidiBuffer midiOn;
    midiOn.addEvent(juce::MidiMessage::noteOn(1, 55, static_cast<uint8_t>(110)), 0);
    juce::MidiBuffer midiEmpty;

    // Warm up 2 blocks outside audit
    audio.clear();
    proc2->processBlock(audio, midiOn);
    audio.clear();
    proc2->processBlock(audio, midiEmpty);

    BufferHealth rtHealth;
    size_t rtAllocs = 0;
    {
        ScopedZeroAllocAudit audit;
        for (int b = 0; b < 24; ++b) {
            audio.clear();
            proc2->processBlock(audio, midiEmpty);
            rtHealth.inspect(audio);
        }
        rtAllocs = audit.count();
    }
    const bool rtZeroAllocOk = (rtAllocs == 0)
                            && (rtHealth.nonFinite == 0)
                            && (rtHealth.denormals == 0)
                            && (rtHealth.maxAbs > 0.05f)
                            && (rtHealth.maxAbs <= 0.9885f);

    // 6. clearCapturedBassSlotToFollowLive(0) clears B1 only; resetToBlankInit() clears all 4 slots
    proc2->clearCapturedBassSlotToFollowLive(0);
    proc2->copyCapturedSlotPatches(*cap2);
    const bool clearOneOk = !(*cap2)[0].active && (*cap2)[1].active;

    proc2->resetToBlankInit();
    proc2->copyCapturedSlotPatches(*cap2);
    const bool initClearsAllOk = !(*cap2)[0].active && !(*cap2)[1].active
                              && !(*cap2)[2].active && !(*cap2)[3].active;

    check(toneNeutralized && cap0Ok && cap0PreservedOnSwitch && cap1Ok
              && xmlRoundtripOk && corruptSkippedOk && rtZeroAllocOk && clearOneOk && initClearsAllOk,
          "P13",
          "neutral=" + std::string(toneNeutralized ? "ok" : "FAIL")
              + ", capB1/B2=" + std::string(cap0Ok && cap0PreservedOnSwitch && cap1Ok ? "ok" : "FAIL")
              + ", xml=" + std::string(xmlRoundtripOk ? "ok" : "FAIL")
              + ", corruptSkip=" + std::string(corruptSkippedOk ? "ok" : "FAIL")
              + ", rtAllocs=" + std::to_string(rtAllocs)
              + "(peak=" + std::to_string(rtHealth.maxAbs) + ")"
              + ", clearOne/Init=" + std::string(clearOneOk && initClearsAllOk ? "ok" : "FAIL"));
}

// ============================================================================
// P14: Sequencer selectBar / loopBar Commands, XML Persistence, Clear/INIT Reset & sub_octave APVTS Round-Trip
// ============================================================================
void testSeqSelectBarLoopBarAndSubOctave() {
    auto proc1 = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc1->prepareToPlay(48000.0, 256);

    // 1. Expand to 4 bars, select Bar 2 & enable LOOP BAR
    proc1->executeSeqCommand("setBars",   4, 0, 4, 16, 0);
    proc1->executeSeqCommand("selectBar", 0, 2, 0,  0, 0);
    proc1->executeSeqCommand("loopBar",   0, 0, 1,  0, 0);
    const bool directSetOk = (proc1->getSeqStartBar() == 2) && proc1->isSeqLoopSingleBar();

    // 2. Toggle sub_octave APVTS choice parameter (0 -> 1 = SubMinusOne)
    setApvtsPlainValue(proc1->getAPVTS(), "sub_octave", 1.0f);
    const float subOctRaw1 = getApvtsPlainValue(proc1->getAPVTS(), "sub_octave");
    const auto  subOctEnum1 = proc1->getAtomicPointers().loadSnapshot().toDspParams().subOctave;
    const bool  subOctSetOk = (std::fabs(subOctRaw1 - 1.0f) < 1e-4f)
                           && (subOctEnum1 == SubOctaveMode::SubMinusOne);

    // 3. Full binary/XML round-trip into fresh proc2
    juce::MemoryBlock blob;
    proc1->getStateInformation(blob);

    auto proc2 = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc2->prepareToPlay(48000.0, 256);
    proc2->setStateInformation(blob.getData(), static_cast<int>(blob.getSize()));

    const bool xmlRoundtripOk = (proc2->getSeqStartBar() == 2)
                             && proc2->isSeqLoopSingleBar()
                             && (std::fabs(getApvtsPlainValue(proc2->getAPVTS(), "sub_octave") - 1.0f) < 1e-4f)
                             && (proc2->getAtomicPointers().loadSnapshot().toDspParams().subOctave == SubOctaveMode::SubMinusOne);

    // Toggle sub_octave back to 0 -> verify exact 1 -> 0 round-trip
    setApvtsPlainValue(proc2->getAPVTS(), "sub_octave", 0.0f);
    const bool subOctBackOk = (std::fabs(getApvtsPlainValue(proc2->getAPVTS(), "sub_octave") - 0.0f) < 1e-4f)
                           && (proc2->getAtomicPointers().loadSnapshot().toDspParams().subOctave == SubOctaveMode::SameOctave);

    // 4. executeSeqCommand("clear") resets startBar=0 and loopSingleBar=false
    proc2->executeSeqCommand("clear", 0, 0, 4, 16, 0);
    const bool clearResetOk = (proc2->getSeqStartBar() == 0) && !proc2->isSeqLoopSingleBar();

    // 5. resetToBlankInit() also resets startBar=0 and loopSingleBar=false
    proc2->executeSeqCommand("setBars",   4, 0, 4, 16, 0);
    proc2->executeSeqCommand("selectBar", 0, 3, 0,  0, 0);
    proc2->executeSeqCommand("loopBar",   0, 0, 1,  0, 0);
    const bool rearmedOk = (proc2->getSeqStartBar() == 3) && proc2->isSeqLoopSingleBar();
    proc2->resetToBlankInit();
    const bool initResetOk = rearmedOk && (proc2->getSeqStartBar() == 0) && !proc2->isSeqLoopSingleBar();

    check(directSetOk && subOctSetOk && xmlRoundtripOk && subOctBackOk && clearResetOk && initResetOk,
          "P14",
          "direct=" + std::string(directSetOk ? "ok" : "FAIL")
              + ", subOct(1->0)=" + std::string(subOctSetOk && subOctBackOk ? "ok" : "FAIL")
              + ", xml=" + std::string(xmlRoundtripOk ? "ok" : "FAIL")
              + ", clearReset=" + std::string(clearResetOk ? "ok" : "FAIL")
              + ", initReset=" + std::string(initResetOk ? "ok" : "FAIL"));
}

// ============================================================================
// P15: Final-Bar Safe Append copyBar, 32-Bar No-Op Guard & Initial Sample RAW+FX Auto-Route
// ============================================================================
void testSafeCopyBarAppendAndRawFxAutoRoute() {
    // 1. copyBar on final bar (Bar 1 -> dst 2 on a 2-bar pattern) appends Bar 3, preserves Bar 1, copies Bar 2 -> 3 & selects Bar 3
    auto proc = std::make_unique<BRAUN_HX64AudioProcessor>();
    proc->prepareToPlay(48000.0, 256);
    proc->executeSeqCommand("clear",   0, 0, 4, 16, 0);
    proc->executeSeqCommand("setBars", 2, 0, 4, 16, 0);

    // Distinct Bar 0 (steps 0..15) and Bar 1 (steps 16..31)
    proc->updateSeqStep(false, 0,  0, true, 0.90f);
    proc->updateSeqStep(true,  0,  0, true, 0.92f, 36, false, true,  -1, 0, 0, 0, 1.0f, false);
    proc->updateSeqStep(false, 1, 18, true, 0.86f);
    proc->updateSeqStep(true,  0, 16, true, 0.88f, 48, false, false, -1, 0, 0, 0, 1.0f, false);
    proc->updateSeqStep(true,  2, 20, true, 0.85f, 60, false, true,  -1, 0, 0, 0, 1.0f, false);

    proc->executeSeqCommand("copyBar", 0, 1, 0, 2, 0);
    auto pat3 = std::make_unique<GroovePattern>();
    proc->copyGroovePattern(*pat3);
    const bool appendBar3Ok = (pat3->numBars == 3)
                           && (pat3->lengthSteps == 48)
                           && (pat3->bassSlotLength[0] == 48)
                           && (pat3->percLaneLength[0] == 48)
                           && pat3->percLanes[0][0].active
                           && pat3->bassSlots[0][0].gate && (pat3->bassSlots[0][0].midiNote == 36)
                           && !pat3->percLanes[1][2].active
                           && pat3->percLanes[1][34].active
                           && pat3->bassSlots[0][32].gate && (pat3->bassSlots[0][32].midiNote == 48)
                           && pat3->bassSlots[2][36].gate && (pat3->bassSlots[2][36].midiNote == 60)
                           && (proc->getSeqStartBar() == 2);

    // 2. At 32 bars, copyBar(31 -> 0) MUST be a safe no-op leaving Bar 1 untouched!
    proc->executeSeqCommand("setBars", 32, 0, 4, 16, 0);
    proc->updateSeqStep(true, 0, 496, true, 0.95f, 67, false, true, -1, 0, 0, 0, 1.0f, false); // Bar 32 step 0
    proc->executeSeqCommand("copyBar", 0, 31, 0, 0, 0);
    auto pat32 = std::make_unique<GroovePattern>();
    proc->copyGroovePattern(*pat32);
    const bool guard32Ok = (pat32->numBars == 32)
                        && (pat32->lengthSteps == 512)
                        && pat32->bassSlots[0][0].gate && (pat32->bassSlots[0][0].midiNote == 36)
                        && pat32->bassSlots[0][496].gate && (pat32->bassSlots[0][496].midiNote == 67);

    // 3. Initial sample drop auto-route defaults to RAW + FX (rawBlend == 1.0f, fxSend == 1.0f, loopEnabled == true)
    auto procAuto = std::make_unique<BRAUN_HX64AudioProcessor>();
    procAuto->prepareToPlay(48000.0, 256);
    const uint64_t c0 = procAuto->getSlotCompletionCount(0);
    const juce::String wavB64 = makeSyntheticWavBase64(48000.0, 12000, false);
    const bool enqOk = procAuto->requestSampleLoadFromBase64(0, "autoroute_rawfx.wav", wavB64, false);
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (procAuto->getSlotCompletionCount(0) <= c0 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    // Pump the JUCE message loop so the 30 Hz BRAUN_HX64AudioProcessor::timerCallback() processes initial auto-route
    juce::Timer::callAfterDelay(200, []() {
        if (auto* mm = juce::MessageManager::getInstanceWithoutCreating()) {
            mm->stopDispatchLoop();
        }
    });
    juce::MessageManager::getInstance()->runDispatchLoop();
    const auto autoCfg = procAuto->getRawSampleConfig();
    const bool autoRawFxOk = enqOk
                          && (std::fabs(autoCfg.rawBlend - 1.0f) < 1e-4f)
                          && (std::fabs(autoCfg.fxSend   - 1.0f) < 1e-4f)
                          && autoCfg.loopEnabled
                          && autoCfg.loopB;

    check(appendBar3Ok && guard32Ok && autoRawFxOk,
          "P15",
          "appendBar3=" + std::string(appendBar3Ok ? "ok" : "FAIL")
              + "(bars=" + std::to_string(pat3->numBars) + ",sel=" + std::to_string(proc->getSeqStartBar()) + ")"
              + ", guard32=" + std::string(guard32Ok ? "ok" : "FAIL")
              + ", autoRawFx=" + std::string(autoRawFxOk ? "ok" : "FAIL")
              + "(raw=" + std::to_string(autoCfg.rawBlend) + ",fx=" + std::to_string(autoCfg.fxSend)
              + ",loop=" + (autoCfg.loopEnabled ? "1" : "0") + ")");
}

} // namespace

int main() {
    juce::ScopedJuceInitialiser_GUI juceInit;

    std::cout << "=== BRAUN HX-64 Plugin State, APVTS & RT Safety Test Suite ===\n";

    testApvtsParameters();
    testFactoryPrograms();
    testFullStateRoundtrip();
    testCorruptedStateFallback();
    testStandaloneStandbyAndMidiWake();
    testZeroAllocProcessBlock();
    testSampleEditingCurvesAndXmlPersistence();
    testSlotBSoloPlayback();
    testRawSampleConfigXmlAndZeroAlloc();
    testSequencerLock();
    testMultiBarCommandsSparseXmlAnd15FieldRawConfig();
    testDeleteBarAndResetCommands();
    testCapturedSlotPatchesPersistenceAndZeroAlloc();
    testSeqSelectBarLoopBarAndSubOctave();
    testSafeCopyBarAppendAndRawFxAutoRoute();

    std::cout << "=== SUMMARY: " << gPassCount << " passed, " << gFailCount << " failed ===\n";
    return (gFailCount == 0) ? 0 : 1;
}
