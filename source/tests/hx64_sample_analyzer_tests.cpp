// ============================================================================
// BRAUN HX-64 SampleAnalyzer, LockFreeSampleSlot & AsyncSampleLoader QA Suite
// ============================================================================
#include "BassEngine.h"
#include "DspMath.h"
#include "Hx64Types.h"
#include "PercEngine.h"
#include "SampleAnalyzer.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <new>
#include <string>
#include <thread>
#include <vector>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

// ============================================================================
// Thread-Local Heap Allocation Counter for Lock-Free Audio Reader Verification
// ============================================================================
namespace {
thread_local bool   gTrackThreadAllocs = false;
thread_local size_t gThreadAllocCount  = 0;

inline void recordAlloc() noexcept {
    if (gTrackThreadAllocs) {
        ++gThreadAllocCount;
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
} // namespace

void* operator new(std::size_t size) {
    recordAlloc();
    if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    recordAlloc();
    if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
    throw std::bad_alloc();
}
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    recordAlloc();
    return std::malloc(size == 0 ? 1 : size);
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    recordAlloc();
    return std::malloc(size == 0 ? 1 : size);
}
void* operator new(std::size_t size, std::align_val_t al) {
    recordAlloc();
    if (void* p = allocAligned(size, static_cast<std::size_t>(al))) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size, std::align_val_t al) {
    recordAlloc();
    if (void* p = allocAligned(size, static_cast<std::size_t>(al))) return p;
    throw std::bad_alloc();
}
void* operator new(std::size_t size, std::align_val_t al, const std::nothrow_t&) noexcept {
    recordAlloc();
    return allocAligned(size, static_cast<std::size_t>(al));
}
void* operator new[](std::size_t size, std::align_val_t al, const std::nothrow_t&) noexcept {
    recordAlloc();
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

using namespace braun::hx64;

namespace {

int gPassed = 0;
int gFailed = 0;

void check(bool cond, const std::string& name, const std::string& detail = "") {
    if (cond) {
        ++gPassed;
        std::cout << "[PASS] " << name;
        if (!detail.empty()) std::cout << " (" << detail << ")";
        std::cout << "\n";
    } else {
        ++gFailed;
        std::cerr << "[FAIL] " << name;
        if (!detail.empty()) std::cerr << " (" << detail << ")";
        std::cerr << "\n";
    }
}

std::string fmt(double v, int prec = 4) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", prec, v);
    return std::string(buf);
}

// ============================================================================
// Test A: Impulse Click Transient + Gliding Harmonic Vowel with Stereo Pan Offset
// ============================================================================
void testHarmonicGlideAndTransient() {
    constexpr double kSr = 48000.0;
    constexpr int kNumSamples = 48000; // 1.000 s
    constexpr double kFStart = 110.0;  // A2
    constexpr double kFEnd   = 165.0;  // E3 (+7.02 semitones linear-log glide)
    constexpr double kLrGainRatio = 2.0; // Left is +6.02 dB louder than Right
    const double kExpectedLrDb = 20.0 * std::log10(kLrGainRatio);

    std::vector<float> sigL(static_cast<size_t>(kNumSamples), 0.0f);
    std::vector<float> sigR(static_cast<size_t>(kNumSamples), 0.0f);
    std::vector<float> clickRefL(static_cast<size_t>(kNumSamples), 0.0f);
    std::vector<float> clickRefR(static_cast<size_t>(kNumSamples), 0.0f);

    // 1. Leading crisp impulse click transient in samples [0..600] (~12.5 ms)
    for (int i = 0; i < 600; ++i) {
        const double t = static_cast<double>(i) / kSr;
        const double env = std::exp(-t / 0.0022);
        const double burst = env * (0.65 * std::sin(kTwoPiDouble * 2800.0 * t)
                                  + 0.35 * std::sin(kTwoPiDouble * 6100.0 * t));
        clickRefL[static_cast<size_t>(i)] = static_cast<float>(0.90 * burst);
        clickRefR[static_cast<size_t>(i)] = static_cast<float>(0.90 * burst);
        sigL[static_cast<size_t>(i)] += clickRefL[static_cast<size_t>(i)];
        sigR[static_cast<size_t>(i)] += clickRefR[static_cast<size_t>(i)];
    }

    // 2. Smoothly gliding harmonic vowel (10 harmonics with vocal weights & fixed +6.02 dB L/R pan offset)
    const std::array<double, 10> harmWeights {{ 1.00, 0.72, 0.55, 0.88, 0.45, 0.62, 0.35, 0.28, 0.22, 0.18 }};
    double phase = 0.0;
    for (int i = 0; i < kNumSamples; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(kNumSamples - 1);
        const double f0 = kFStart * std::pow(kFEnd / kFStart, u);
        phase += f0 / kSr;
        phase -= std::floor(phase);

        // Smooth fade-in after click onset so click dominates leading 12 ms
        const double bodyEnv = (i < 480) ? (static_cast<double>(i) / 480.0) : 1.0;
        double body = 0.0;
        for (size_t k = 0; k < harmWeights.size(); ++k) {
            body += harmWeights[k] * std::sin(kTwoPiDouble * static_cast<double>(k + 1) * phase);
        }
        body *= 0.16 * bodyEnv;
        sigL[static_cast<size_t>(i)] += static_cast<float>(body);
        sigR[static_cast<size_t>(i)] += static_cast<float>(body / kLrGainRatio);
    }

    const SpectralSampleData data = SampleAnalyzer::analyzeRawStereo(
        sigL.data(), sigR.data(), kNumSamples, kSr, false, 25.0f, "GlideVowel");

    check(data.valid && !data.isModalMode && data.harmonicityScore > 0.75f,
          "SA01a: Gliding harmonic vowel valid & classified harmonic",
          "f0=" + fmt(data.detectedF0Hz, 2) + " Hz, harmScore=" + fmt(data.harmonicityScore, 3));

    // Verify transient capture > 85% (compare extracted transientL energy over first 600 samples against normalized source click)
    float peakSrc = 0.0f;
    for (int i = 0; i < kNumSamples; ++i) {
        peakSrc = std::max(peakSrc, std::max(std::abs(sigL[static_cast<size_t>(i)]), std::abs(sigR[static_cast<size_t>(i)])));
    }
    double refEnergy = 0.0;
    double capDot = 0.0;
    const int cmpLen = std::min(600, data.transientLength);
    for (int i = 0; i < cmpLen; ++i) {
        const double r = static_cast<double>(clickRefL[static_cast<size_t>(i)]) / static_cast<double>(peakSrc);
        const double c = static_cast<double>(data.transientL[static_cast<size_t>(i)]);
        refEnergy += r * r;
        capDot += r * c;
    }
    const double captureRatio = (refEnergy > 1e-12) ? (capDot / refEnergy) : 0.0;
    check(captureRatio > 0.85,
          "SA01b: Impulse click transient energy capture > 85%",
          "capture=" + fmt(captureRatio * 100.0, 2) + "%, transLen=" + std::to_string(data.transientLength));

    // Verify YIN pitch contour error <= 15 cents across interior voiced frames [6..57]
    double maxCentsErr = 0.0;
    double meanCentsErr = 0.0;
    int countedFrames = 0;
    const double frameHop = static_cast<double>(kNumSamples) / static_cast<double>(kNumCurvePoints);
    for (size_t f = 6; f <= 57; ++f) {
        const double centerSample = (static_cast<double>(f) + 0.5) * frameHop;
        const double u = centerSample / static_cast<double>(kNumSamples - 1);
        const double trueF0 = kFStart * std::pow(kFEnd / kFStart, u);
        const double estF0 = static_cast<double>(data.detectedF0Hz)
                           * std::pow(2.0, static_cast<double>(data.pitchCurveSemi[f]) / 12.0);
        const double centsErr = std::abs(1200.0 * std::log2(estF0 / trueF0));
        maxCentsErr = std::max(maxCentsErr, centsErr);
        meanCentsErr += centsErr;
        ++countedFrames;
    }
    meanCentsErr /= static_cast<double>(std::max(1, countedFrames));
    check(maxCentsErr <= 15.0,
          "SA01c: YIN pitch contour error strictly <= 15 cents across glide",
          "maxErr=" + fmt(maxCentsErr, 2) + " cents, meanErr=" + fmt(meanCentsErr, 2) + " cents");

    // Verify stereo L/R amplitude ratio accuracy <= 1.5 dB across active harmonics k=0..7 in interior frames [10..54]
    double maxLrErrDb = 0.0;
    double meanLrErrDb = 0.0;
    int lrCount = 0;
    for (size_t f = 10; f <= 54; ++f) {
        for (size_t k = 0; k < 8; ++k) {
            const double aL = static_cast<double>(data.ampL[f][k]);
            const double aR = static_cast<double>(data.ampR[f][k]);
            if (aL > 1e-4 && aR > 1e-4) {
                const double measDb = 20.0 * std::log10(aL / aR);
                const double errDb = std::abs(measDb - kExpectedLrDb);
                maxLrErrDb = std::max(maxLrErrDb, errDb);
                meanLrErrDb += errDb;
                ++lrCount;
            }
        }
    }
    meanLrErrDb /= static_cast<double>(std::max(1, lrCount));
    check(lrCount > 200 && maxLrErrDb <= 1.5,
          "SA01d: Stereo L/R partial amplitude ratio accuracy <= 1.5 dB",
          "maxErr=" + fmt(maxLrErrDb, 4) + " dB, meanErr=" + fmt(meanLrErrDb, 4) + " dB (target +6.02 dB)");
}

// ============================================================================
// Test B: Inharmonic 16-Mode Chladni Strike with Known Exponential Decays
// ============================================================================
void testModalChladniDecay() {
    constexpr double kSr = 48000.0;
    constexpr int kNumSamples = 64000; // 1.333 s
    constexpr double kF0 = 200.0;      // well-spaced modes (> 70 Hz apart, well above 18 Hz min spacing)

    const std::array<double, 16> chladniRatios {{
        1.0000, 1.5882, 2.0588, 2.7647,
        3.1765, 4.0588, 4.4118, 5.3529,
        5.8824, 6.7647, 7.4118, 8.5294,
        9.3529, 10.2941, 11.6471, 13.0000
    }};
    std::array<double, 16> trueAlpha {};
    for (size_t k = 0; k < 16; ++k) {
        // Distinct exponential decay rates from 1.8 /s to 12.3 /s
        trueAlpha[k] = 1.8 + 0.70 * static_cast<double>(k);
    }

    std::vector<float> sigL(static_cast<size_t>(kNumSamples), 0.0f);
    std::vector<float> sigR(static_cast<size_t>(kNumSamples), 0.0f);
    for (int i = 0; i < kNumSamples; ++i) {
        const double t = static_cast<double>(i) / kSr;
        double sumL = 0.0, sumR = 0.0;
        for (size_t k = 0; k < 16; ++k) {
            const double fk = kF0 * chladniRatios[k];
            const double env = std::exp(-trueAlpha[k] * t);
            const double s = env * std::sin(kTwoPiDouble * fk * t);
            const double pan = (k % 2 == 0) ? 0.75 : 0.35;
            sumL += s * pan;
            sumR += s * (1.0 - pan);
        }
        sigL[static_cast<size_t>(i)] = static_cast<float>(sumL * 0.12);
        sigR[static_cast<size_t>(i)] = static_cast<float>(sumR * 0.12);
    }

    const SpectralSampleData data = SampleAnalyzer::analyzeRawStereo(
        sigL.data(), sigR.data(), kNumSamples, kSr, true, 20.0f, "Chladni16");

    check(data.valid && data.isModalMode,
          "SA02a: Inharmonic 16-mode Chladni strike analyzed in Modal mode",
          "detectedBase=" + fmt(data.detectedF0Hz, 2) + " Hz (true 200.00 Hz)");

    // Match each of the 16 true modes to its closest extracted modal frequency & check ratio + OLS decay accuracy
    double maxRatioRelErr = 0.0;
    double maxDecayRelErr = 0.0;
    double meanDecayRelErr = 0.0;
    int matchedCount = 0;

    for (size_t m = 0; m < 16; ++m) {
        const double trueFreq = kF0 * chladniRatios[m];
        size_t bestIdx = 0;
        double bestFreqDiff = 1e9;
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            if (data.ampL[0][k] + data.ampR[0][k] < 1e-5f) continue;
            const double estFreq = static_cast<double>(data.detectedF0Hz) * static_cast<double>(data.freqRatio[0][k]);
            const double diff = std::abs(estFreq - trueFreq);
            if (diff < bestFreqDiff) {
                bestFreqDiff = diff;
                bestIdx = k;
            }
        }
        if (bestFreqDiff < 10.0) {
            ++matchedCount;
            const double estRatio = static_cast<double>(data.freqRatio[0][bestIdx]);
            maxRatioRelErr = std::max(maxRatioRelErr, std::abs(estRatio - chladniRatios[m]) / chladniRatios[m]);

            const double estAlpha = static_cast<double>(data.modalDecayRates[bestIdx]);
            const double decayErr = std::abs(estAlpha - trueAlpha[m]) / trueAlpha[m];
            maxDecayRelErr = std::max(maxDecayRelErr, decayErr);
            meanDecayRelErr += decayErr;
        }
    }
    meanDecayRelErr /= static_cast<double>(std::max(1, matchedCount));

    check(matchedCount == 16 && maxRatioRelErr < 0.015,
          "SA02b: All 16 Chladni modal frequencies recovered within 1.5%",
          "matched=" + std::to_string(matchedCount) + "/16, maxRatioErr=" + fmt(maxRatioRelErr * 100.0, 3) + "%");

    check(matchedCount == 16 && maxDecayRelErr < 0.10,
          "SA02c: Modal decay OLS regression accuracy < 10% across all 16 modes",
          "maxDecayErr=" + fmt(maxDecayRelErr * 100.0, 2) + "%, meanDecayErr=" + fmt(meanDecayRelErr * 100.0, 2) + "%");
}

// ============================================================================
// Test C: LockFreeSampleSlot Concurrent Writer/Reader Lock-Free Swap Stress
// ============================================================================
void testLockFreeSampleSlotConcurrency() {
    LockFreeSampleSlot slotA;
    LockFreeSampleSlot slotB;

    BassEngine bass;
    bass.prepare(48000.0, 256);
    PercEngine perc;
    perc.prepare(48000.0, 256);

    Hx64Parameters params {};
    params.baseSpectrum = BaseSpectrumType::MorphAB;
    params.morphAb      = 0.5f;
    params.transientMix = 0.5f;
    params.bassAttack   = 0.002f;
    params.bassSustain  = 1.0f;
    bass.noteOn(36, 0.9f, false);

    std::atomic<bool> stopWriter { false };
    std::atomic<uint64_t> publishedCount { 0 };

    // Background producer thread continuously publishing checksummed SpectralSampleData payloads
    std::thread writer([&]() {
        auto payload = std::make_unique<SpectralSampleData>();
        for (uint64_t iter = 1; iter <= 1200 && !stopWriter.load(std::memory_order_relaxed); ++iter) {
            payload->clear();
            payload->valid = true;
            payload->isModalMode = ((iter & 1u) != 0u);
            const float tag = 100.0f + static_cast<float>(iter % 500);
            payload->detectedF0Hz = tag;
            payload->harmonicityScore = static_cast<float>(iter % 100) * 0.01f;
            payload->transientLength = 128;
            for (int i = 0; i < 128; ++i) {
                payload->transientL[static_cast<size_t>(i)] = 0.25f * std::sin(static_cast<float>(i) * 0.1f);
                payload->transientR[static_cast<size_t>(i)] = 0.25f * std::cos(static_cast<float>(i) * 0.1f);
            }
            for (size_t f = 0; f < kNumSpectralFrames; ++f) {
                for (size_t k = 0; k < kNumBassPartials; ++k) {
                    payload->ampL[f][k] = 1.0f / static_cast<float>(k + 1);
                    payload->ampR[f][k] = 1.0f / static_cast<float>(k + 1);
                    payload->freqRatio[f][k] = static_cast<float>(k + 1);
                }
            }
            // Write matching sentinel at start & end of struct to detect any torn read
            payload->ampL[0][0] = tag * 0.001f;
            payload->ampR[kNumSpectralFrames - 1][kNumBassPartials - 1] = tag * 0.001f;
            payload->pitchCurveSemi[kNumCurvePoints - 1] = tag * 0.01f;

            if ((iter & 1u) == 0u) {
                slotA.publish(*payload);
            } else {
                slotB.publish(*payload);
            }
            publishedCount.fetch_add(1, std::memory_order_release);
        }
    });

    // Simulated real-time audio thread loop: strictly 0 heap allocations, 0 torn reads, 0 glitches
    std::array<float, 256> bL {}, bR {}, pL {}, pR {}, kEnv {};
    BassModInputs mod {};
    uint64_t tornReads = 0;
    uint64_t nonFiniteCount = 0;
    uint64_t genRegressions = 0;
    uint64_t lastGenA = 0;
    uint64_t lastGenB = 0;
    uint64_t audioBlocks = 0;

    gThreadAllocCount = 0;
    gTrackThreadAllocs = true;

    while (publishedCount.load(std::memory_order_acquire) < 1200 || audioBlocks < 800) {
        const SpectralSampleData& a = slotA.acquireForAudio();
        const SpectralSampleData& b = slotB.acquireForAudio();

        const uint64_t gA = slotA.getGeneration();
        const uint64_t gB = slotB.getGeneration();
        if (gA < lastGenA || gB < lastGenB) ++genRegressions;
        lastGenA = gA;
        lastGenB = gB;

        auto verifyCoherent = [&](const SpectralSampleData& d) {
            if (!d.valid) return;
            const float expectedAmp = d.detectedF0Hz * 0.001f;
            const float expectedPitch = d.detectedF0Hz * 0.01f;
            if (std::abs(d.ampL[0][0] - expectedAmp) > 1e-5f
                || std::abs(d.ampR[kNumSpectralFrames - 1][kNumBassPartials - 1] - expectedAmp) > 1e-5f
                || std::abs(d.pitchCurveSemi[kNumCurvePoints - 1] - expectedPitch) > 1e-5f) {
                ++tornReads;
            }
        };
        verifyCoherent(a);
        verifyCoherent(b);

        if ((audioBlocks % 32) == 0) {
            perc.triggerLane(3, 0.8f, 0.0f, 0.0f, 0.5f);
        }
        bass.processBlock(bL.data(), bR.data(), 256, params, mod, &a, &b);
        perc.processBlock(pL.data(), pR.data(), kEnv.data(), 256, params, &a, &b);

        for (int i = 0; i < 256; ++i) {
            if (!isFinite(bL[static_cast<size_t>(i)]) || !isFinite(bR[static_cast<size_t>(i)])
                || !isFinite(pL[static_cast<size_t>(i)]) || !isFinite(pR[static_cast<size_t>(i)])) {
                ++nonFiniteCount;
            }
        }
        ++audioBlocks;
        if (audioBlocks > 200000) break;
    }

    gTrackThreadAllocs = false;
    const size_t rtAllocs = gThreadAllocCount;
    stopWriter.store(true, std::memory_order_release);
    writer.join();

    check(rtAllocs == 0 && tornReads == 0 && nonFiniteCount == 0 && genRegressions == 0 && lastGenA >= 500 && lastGenB >= 500,
          "SA03: LockFreeSampleSlot concurrent writer/audio-reader swap (0 allocs, 0 torn reads, 0 glitches)",
          "rtAllocs=" + std::to_string(rtAllocs) + ", torn=" + std::to_string(tornReads)
              + ", genA=" + std::to_string(lastGenA) + ", genB=" + std::to_string(lastGenB)
              + ", blocks=" + std::to_string(audioBlocks));
}

// ============================================================================
// Test D: AsyncSampleLoader Background Completion (Memory WAV & Disk WAV)
// ============================================================================
void testAsyncSampleLoader() {
    constexpr double kSr = 48000.0;
    constexpr int kSamples = 24000;

    auto makeTestWavBytes = [](double f0Hz) {
        juce::AudioBuffer<float> buf(2, kSamples);
        for (int i = 0; i < kSamples; ++i) {
            const double t = static_cast<double>(i) / kSr;
            const float s = static_cast<float>(
                0.5 * std::sin(kTwoPiDouble * f0Hz * t)
                + 0.25 * std::sin(kTwoPiDouble * 2.0 * f0Hz * t)
                + 0.125 * std::sin(kTwoPiDouble * 3.0 * f0Hz * t));
            buf.setSample(0, i, s);
            buf.setSample(1, i, s * 0.7f);
        }
        juce::MemoryBlock block;
        {
            juce::WavAudioFormat wav;
            auto memOut = std::make_unique<juce::MemoryOutputStream>(block, false);
            auto writer = std::unique_ptr<juce::AudioFormatWriter>(
                wav.createWriterFor(memOut.get(), kSr, 2, 16, {}, 0));
            if (writer != nullptr) {
                memOut.release(); // writer takes ownership
                writer->writeFromAudioSampleBuffer(buf, 0, kSamples);
            }
        }
        return block;
    };

    const auto wavA = makeTestWavBytes(110.0);
    const auto wavB = makeTestWavBytes(220.0);

    // Write wavB to a temporary file on disk to test enqueueFile as well as enqueueMemory
    const juce::File tmpFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                   .getChildFile("hx64_qa_async_test.wav");
    const bool wroteDisk = tmpFile.replaceWithData(wavB.getData(), wavB.getSize());

    LockFreeSampleSlot slotA;
    LockFreeSampleSlot slotB;
    AsyncSampleLoader loader;

    const bool enqMem  = loader.enqueueMemory(0, &slotA, wavA.getData(), wavA.getSize(), "MemTone110", false, 20.0f);
    const bool enqFile = wroteDisk && loader.enqueueFile(1, &slotB, tmpFile, false, 20.0f);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (loader.getTotalCompletions() < 2 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    const uint64_t totalDone = loader.getTotalCompletions();
    const uint64_t slotADone = loader.getSlotCompletionCount(0);
    const uint64_t slotBDone = loader.getSlotCompletionCount(1);

    const SpectralSampleData& dataA = slotA.acquireForAudio();
    const SpectralSampleData& dataB = slotB.acquireForAudio();

    const double errACents = dataA.valid ? std::abs(1200.0 * std::log2(static_cast<double>(dataA.detectedF0Hz) / 110.0)) : 9999.0;
    const double errBCents = dataB.valid ? std::abs(1200.0 * std::log2(static_cast<double>(dataB.detectedF0Hz) / 220.0)) : 9999.0;

    loader.stopLoader();
    tmpFile.deleteFile();

    check(enqMem && enqFile && totalDone == 2 && slotADone == 1 && slotBDone == 1
              && slotA.hasValidData() && slotB.hasValidData()
              && errACents < 15.0 && errBCents < 15.0,
          "SA04: AsyncSampleLoader background completion for Memory WAV & Disk WAV",
          "done=" + std::to_string(totalDone)
              + ", f0A=" + fmt(dataA.detectedF0Hz, 2) + " Hz (err=" + fmt(errACents, 2) + "c)"
              + ", f0B=" + fmt(dataB.detectedF0Hz, 2) + " Hz (err=" + fmt(errBCents, 2) + "c)");
}

// ============================================================================
// Test E: Trim Slicing, 80 ms Transient Split, and Corrupt Audio Error Handling
// ============================================================================
void testTrimTransientAndErrorHandling() {
    constexpr double kSr = 48000.0;
    constexpr int kSamples = 48000; // 1.0 s

    // 1. Stitched two-tone stereo buffer: [0..0.5s] = 110 Hz, [0.5..1.0s] = 220 Hz
    std::vector<float> bufL(static_cast<size_t>(kSamples), 0.0f);
    std::vector<float> bufR(static_cast<size_t>(kSamples), 0.0f);
    for (int i = 0; i < kSamples; ++i) {
        const double t = static_cast<double>(i) / kSr;
        const double f0 = (i < kSamples / 2) ? 110.0 : 220.0;
        double s = 0.0;
        for (int h = 1; h <= 6; ++h) {
            s += (0.45 / static_cast<double>(h)) * std::sin(kTwoPiDouble * f0 * static_cast<double>(h) * t);
        }
        bufL[static_cast<size_t>(i)] = static_cast<float>(s);
        bufR[static_cast<size_t>(i)] = static_cast<float>(s * 0.85);
    }

    const SpectralSampleData firstHalf  = SampleAnalyzer::analyzeRawStereo(
        bufL.data(), bufR.data(), kSamples, kSr, false, 25.0f, "TwoToneA", 0.0f, 0.45f);
    const SpectralSampleData secondHalf = SampleAnalyzer::analyzeRawStereo(
        bufL.data(), bufR.data(), kSamples, kSr, false, 25.0f, "TwoToneB", 0.55f, 1.0f);

    const double err110Cents = firstHalf.valid
        ? std::abs(1200.0 * std::log2(static_cast<double>(firstHalf.detectedF0Hz) / 110.0))
        : 9999.0;
    const double err220Cents = secondHalf.valid
        ? std::abs(1200.0 * std::log2(static_cast<double>(secondHalf.detectedF0Hz) / 220.0))
        : 9999.0;

    check(firstHalf.valid && secondHalf.valid && err110Cents <= 15.0 && err220Cents <= 15.0,
          "SA05a: SampleAnalyzer trimStart/trimEnd slices distinct two-tone halves accurately",
          "f0_first=" + fmt(firstHalf.detectedF0Hz, 2) + " Hz (err=" + fmt(err110Cents, 2) + "c), "
              + "f0_second=" + fmt(secondHalf.detectedF0Hz, 2) + " Hz (err=" + fmt(err220Cents, 2) + "c)");

    // 2. Transient window up to 80 ms (3840 samples @ 48 kHz) and upper clamp above 80 ms
    const SpectralSampleData trans10 = SampleAnalyzer::analyzeRawStereo(
        bufL.data(), bufR.data(), kSamples, kSr, false, 10.0f, "Trans10", 0.0f, 1.0f);
    const SpectralSampleData trans80 = SampleAnalyzer::analyzeRawStereo(
        bufL.data(), bufR.data(), kSamples, kSr, false, 80.0f, "Trans80", 0.0f, 1.0f);
    const SpectralSampleData transClamped = SampleAnalyzer::analyzeRawStereo(
        bufL.data(), bufR.data(), kSamples, kSr, false, 150.0f, "TransClamp", 0.0f, 1.0f);

    const int expected80Samples = static_cast<int>(std::lround(0.080 * kSr)); // 3840
    check(trans10.valid && trans80.valid && transClamped.valid
              && trans10.transientLength < trans80.transientLength
              && std::abs(trans80.transientLength - expected80Samples) <= 4
              && transClamped.transientLength == trans80.transientLength
              && trans80.transientLength <= static_cast<int>(kMaxTransientSamples),
          "SA05b: SampleAnalyzer transientMs supports full 5..80 ms range & clamps > 80 ms",
          "len10ms=" + std::to_string(trans10.transientLength)
              + ", len80ms=" + std::to_string(trans80.transientLength)
              + ", len150msClamped=" + std::to_string(transClamped.transientLength));

    // 3. AsyncSampleLoader corrupt audio error reporting + completion bump without wiping valid slot
    juce::MemoryBlock validWav;
    {
        juce::AudioBuffer<float> ab(2, 24000);
        for (int i = 0; i < 24000; ++i) {
            const double t = static_cast<double>(i) / kSr;
            const float v = static_cast<float>(0.5 * std::sin(kTwoPiDouble * 110.0 * t)
                                               + 0.25 * std::sin(kTwoPiDouble * 220.0 * t));
            ab.setSample(0, i, v);
            ab.setSample(1, i, v * 0.9f);
        }
        juce::WavAudioFormat wav;
        auto memOut = std::make_unique<juce::MemoryOutputStream>(validWav, false);
        auto writer = std::unique_ptr<juce::AudioFormatWriter>(
            wav.createWriterFor(memOut.get(), kSr, 2, 16, {}, 0));
        if (writer != nullptr) {
            memOut.release();
            writer->writeFromAudioSampleBuffer(ab, 0, 24000);
        }
    }

    LockFreeSampleSlot slotA;
    AsyncSampleLoader loader;

    const bool enqGood = loader.enqueueMemory(0, &slotA, validWav.getData(), validWav.getSize(), "Good110.wav", false, 25.0f);
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
        while (loader.getSlotCompletionCount(0) < 1 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    const bool goodLoaded = enqGood && loader.getSlotCompletionCount(0) == 1
                         && slotA.hasValidData()
                         && loader.getSlotLastError(0).isEmpty()
                         && loader.getSlotDurationSec(0) > 0.45f;
    const float goodF0 = slotA.acquireForAudio().detectedF0Hz;

    // Now feed corrupt audio bytes into the SAME slot 0
    const char corruptBytes[] = "NOT_A_VALID_WAV_OR_FLAC_OR_MP3_STREAM_0123456789_CORRUPT";
    const bool enqBad = loader.enqueueMemory(0, &slotA, corruptBytes, sizeof(corruptBytes), "BadFile.xyz", false, 25.0f);
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
        while (loader.getSlotCompletionCount(0) < 2 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    const uint64_t compAfterBad = loader.getSlotCompletionCount(0);
    const juce::String errMsg   = loader.getSlotLastError(0);
    const SpectralSampleData& preserved = slotA.acquireForAudio();
    const bool slotPreserved = slotA.hasValidData() && preserved.valid
                            && std::abs(preserved.detectedF0Hz - goodF0) < 0.01f;

    loader.stopLoader();

    check(goodLoaded && enqBad && compAfterBad == 2 && errMsg.isNotEmpty() && slotPreserved,
          "SA05c: AsyncSampleLoader reports error & bumps completion on corrupt bytes without wiping valid slot",
          "comp=" + std::to_string(compAfterBad)
              + ", err=\"" + errMsg.toStdString() + "\""
              + ", preservedF0=" + fmt(preserved.detectedF0Hz, 2) + " Hz");
}

// ============================================================================
// Test F (SA06): Active-RMS Raw Loudness Normalization & Bit-Linear Sine Guard
// ============================================================================
void testRawLoudnessNormalizationAndSineLinearity() {
    constexpr double kSr = 48000.0;
    constexpr int kSamples = 24000; // 0.50 s

    // 1. High-crest stereo recording: brief peak ~1.0 transient + steady body RMS ~0.09
    std::vector<float> hiL(static_cast<size_t>(kSamples), 0.0f);
    std::vector<float> hiR(static_cast<size_t>(kSamples), 0.0f);
    for (int i = 0; i < kSamples; ++i) {
        const double t = static_cast<double>(i) / kSr;
        double body = 0.0;
        for (int h = 1; h <= 5; ++h) {
            body += (0.105 / static_cast<double>(h)) * std::sin(kTwoPiDouble * 165.0 * static_cast<double>(h) * t);
        }
        // Brief high-crest transient around sample 1000 reaching ~1.0
        const double dt = static_cast<double>(i - 1000);
        const double spike = (i >= 1000 && i < 1120)
            ? (0.94 * std::exp(-dt * 0.045) * std::cos(kTwoPiDouble * 1800.0 * dt / kSr))
            : 0.0;
        hiL[static_cast<size_t>(i)] = static_cast<float>(std::clamp(body + spike, -1.0, 1.0));
        hiR[static_cast<size_t>(i)] = static_cast<float>(std::clamp(body * 0.94 + spike * 0.92, -1.0, 1.0));
    }

    RawSampleBuffer rawHi;
    const SpectralSampleData specHi = SampleAnalyzer::analyzeRawStereo(
        hiL.data(), hiR.data(), kSamples, kSr, false, 25.0f, "HighCrest", 0.0f, 1.0f, &rawHi);

    bool hiFinite = rawHi.valid && rawHi.numFrames >= 20000;
    float hiPeak = 0.0f;
    double hiBodySq = 0.0;
    int hiBodyN = 0;
    for (int i = 0; i < rawHi.numFrames; ++i) {
        const float l = rawHi.left[static_cast<size_t>(i)];
        const float r = rawHi.right[static_cast<size_t>(i)];
        if (!isFinite(l) || !isFinite(r)) hiFinite = false;
        hiPeak = std::max(hiPeak, std::max(std::abs(l), std::abs(r)));
        if (i >= 6000 && i < std::min(rawHi.numFrames, 22000)) {
            hiBodySq += 0.5 * (static_cast<double>(l) * l + static_cast<double>(r) * r);
            ++hiBodyN;
        }
    }
    const double hiBodyRms = (hiBodyN > 0) ? std::sqrt(hiBodySq / static_cast<double>(hiBodyN)) : 0.0;

    // 2. Pure 440 Hz stereo sine (smooth 10 ms fade-in avoids artificial 20 Hz HPF step transient)
    //    -> must remain strictly bit-linear (peak in [0.885, 0.895], THD < -90 dB)
    std::vector<float> sinL(static_cast<size_t>(kSamples), 0.0f);
    std::vector<float> sinR(static_cast<size_t>(kSamples), 0.0f);
    for (int i = 0; i < kSamples; ++i) {
        const double fade = (i < 480) ? (0.5 - 0.5 * std::cos(kPiDouble * static_cast<double>(i) / 480.0)) : 1.0;
        const float s = static_cast<float>(0.5 * fade * std::sin(kTwoPiDouble * 440.0 * static_cast<double>(i) / kSr));
        sinL[static_cast<size_t>(i)] = s;
        sinR[static_cast<size_t>(i)] = s;
    }

    RawSampleBuffer rawSin;
    const SpectralSampleData specSin = SampleAnalyzer::analyzeRawStereo(
        sinL.data(), sinR.data(), kSamples, kSr, false, 25.0f, "Sine440", 0.0f, 1.0f, &rawSin);

    bool sinFinite = rawSin.valid && rawSin.numFrames >= 20000;
    float sinPeak = 0.0f;
    for (int i = 0; i < rawSin.numFrames; ++i) {
        const float l = rawSin.left[static_cast<size_t>(i)];
        const float r = rawSin.right[static_cast<size_t>(i)];
        if (!isFinite(l) || !isFinite(r)) sinFinite = false;
        sinPeak = std::max(sinPeak, std::max(std::abs(l), std::abs(r)));
    }

    // Exact Blackman-Harris single-frequency DFT at harmonics h=1..8 of 440 Hz
    auto bhToneMag = [&](const std::vector<float>& buf, int start, int len, double freqHz) {
        double re = 0.0, im = 0.0, wSum = 0.0;
        for (int n = 0; n < len; ++n) {
            const double phW = kTwoPiDouble * static_cast<double>(n) / static_cast<double>(len);
            const double w = 0.35875 - 0.48829 * std::cos(phW) + 0.14128 * std::cos(2.0 * phW) - 0.01168 * std::cos(3.0 * phW);
            const double x = static_cast<double>(buf[static_cast<size_t>(start + n)]) * w;
            const double phF = kTwoPiDouble * freqHz * static_cast<double>(n) / kSr;
            re += x * std::cos(phF);
            im -= x * std::sin(phF);
            wSum += w;
        }
        return (wSum > 0.0) ? (2.0 * std::hypot(re, im) / wSum) : 0.0;
    };

    const double sinFund = bhToneMag(rawSin.left, 4096, 8192, 440.0);
    double sinHarmSq = 0.0;
    for (int h = 2; h <= 8; ++h) {
        const double mh = bhToneMag(rawSin.left, 4096, 8192, 440.0 * static_cast<double>(h));
        sinHarmSq += mh * mh;
    }
    const double sinThdDb = 20.0 * std::log10(std::max(std::sqrt(sinHarmSq), 1e-12) / std::max(sinFund, 1e-12));

    const bool hiOk  = specHi.valid && hiFinite && hiBodyRms >= 0.22 && hiPeak <= 0.955f;
    const bool sinOk = specSin.valid && sinFinite && sinPeak >= 0.885f && sinPeak <= 0.895f && sinThdDb < -90.0;

    check(hiOk && sinOk,
          "SA06: Active-RMS raw normalization boosts high-crest body (>=0.22, <=0.955 pk) & keeps 440Hz sine bit-linear",
          "hiBodyRms=" + fmt(hiBodyRms, 4) + ", hiPeak=" + fmt(hiPeak, 4)
              + ", sinPeak=" + fmt(sinPeak, 5) + ", sinTHD=" + fmt(sinThdDb, 1) + " dB");
}

// ============================================================================
// Test G (SA07): Full-File 128-Bin waveformPreview Crop Invariance (Raw + WAV Mem/File)
// ============================================================================
void testWaveformPreviewCropInvariance() {
    constexpr double kSr = 48000.0;
    constexpr int kSamples = 48000; // 1.0 s

    // Asymmetric 4-section stereo signal so re-slicing waveformPreview to [0.25, 0.75] would diverge sharply:
    // [0.00..0.20s] loud 0.95, [0.20..0.50s] quiet 0.22, [0.50..0.75s] mid 0.58, [0.75..1.00s] bright 0.84
    std::vector<float> sigL(static_cast<size_t>(kSamples), 0.0f);
    std::vector<float> sigR(static_cast<size_t>(kSamples), 0.0f);
    juce::AudioBuffer<float> wavBuf(2, kSamples);
    for (int i = 0; i < kSamples; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(kSamples);
        const double t = static_cast<double>(i) / kSr;
        double gain = 0.22;
        if (u < 0.20)      gain = 0.95;
        else if (u < 0.50) gain = 0.22;
        else if (u < 0.75) gain = 0.58;
        else               gain = 0.84;
        const float sL = static_cast<float>(gain * std::sin(kTwoPiDouble * 180.0 * t));
        const float sR = static_cast<float>(gain * 0.92 * std::sin(kTwoPiDouble * 180.0 * t));
        sigL[static_cast<size_t>(i)] = sL;
        sigR[static_cast<size_t>(i)] = sR;
        wavBuf.setSample(0, i, sL);
        wavBuf.setSample(1, i, sR);
    }

    // 1. analyzeRawStereo: full [0.0, 1.0] vs cropped [0.25, 0.75]
    const SpectralSampleData fullRaw = SampleAnalyzer::analyzeRawStereo(
        sigL.data(), sigR.data(), kSamples, kSr, false, 25.0f, "WaveFull", 0.0f, 1.0f);
    const SpectralSampleData cropRaw = SampleAnalyzer::analyzeRawStereo(
        sigL.data(), sigR.data(), kSamples, kSr, false, 25.0f, "WaveCrop", 0.25f, 0.75f);

    float maxRawDiff = 0.0f;
    float minBin = 9.0f, maxBin = 0.0f;
    bool binsFinite = fullRaw.valid && cropRaw.valid;
    for (size_t b = 0; b < kNumWaveformBins; ++b) {
        const float a = fullRaw.waveformPreview[b];
        const float c = cropRaw.waveformPreview[b];
        if (!isFinite(a) || !isFinite(c) || a < 0.0f || a > 1.001f) binsFinite = false;
        minBin = std::min(minBin, a);
        maxBin = std::max(maxBin, a);
        maxRawDiff = std::max(maxRawDiff, std::abs(a - c));
    }

    // 2. Encode to 16-bit WAV in memory & temp disk file -> verify analyzeAudioMemory & analyzeAudioFile invariance
    juce::MemoryBlock wavBytes;
    {
        juce::WavAudioFormat wav;
        auto memOut = std::make_unique<juce::MemoryOutputStream>(wavBytes, false);
        auto writer = std::unique_ptr<juce::AudioFormatWriter>(
            wav.createWriterFor(memOut.get(), kSr, 2, 16, {}, 0));
        if (writer != nullptr) {
            memOut.release();
            writer->writeFromAudioSampleBuffer(wavBuf, 0, kSamples);
        }
    }
    const juce::File tmpWav = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                  .getChildFile("hx64_sa07_waveform_invariance.wav");
    const bool wroteWav = tmpWav.replaceWithData(wavBytes.getData(), wavBytes.getSize());

    const SpectralSampleData fullMem  = SampleAnalyzer::analyzeAudioMemory(
        wavBytes.getData(), wavBytes.getSize(), "WaveMemFull.wav", false, 25.0f, 0.0f, 1.0f);
    const SpectralSampleData cropMem  = SampleAnalyzer::analyzeAudioMemory(
        wavBytes.getData(), wavBytes.getSize(), "WaveMemCrop.wav", false, 25.0f, 0.25f, 0.75f);
    const SpectralSampleData cropFile = wroteWav
        ? SampleAnalyzer::analyzeAudioFile(tmpWav, false, 25.0f, 0.25f, 0.75f)
        : SpectralSampleData {};
    tmpWav.deleteFile();

    float maxMemDiff = 0.0f;
    float maxFileDiff = 0.0f;
    for (size_t b = 0; b < kNumWaveformBins; ++b) {
        maxMemDiff  = std::max(maxMemDiff,  std::abs(fullMem.waveformPreview[b] - cropMem.waveformPreview[b]));
        maxFileDiff = std::max(maxFileDiff, std::abs(fullMem.waveformPreview[b] - cropFile.waveformPreview[b]));
    }

    const bool rangeOk = (maxBin >= 0.95f) && (minBin < 0.35f);
    const bool invOk   = binsFinite && rangeOk && fullMem.valid && cropMem.valid && cropFile.valid
                      && (maxRawDiff < 1.0e-5f) && (maxMemDiff < 1.0e-3f) && (maxFileDiff < 1.0e-3f);
    check(invOk,
          "SA07: Full-file 128-bin waveformPreview stays invariant across full [0,1] vs cropped [0.25,0.75] (Raw + WAV Mem/File)",
          "bins=[" + fmt(minBin, 3) + ".." + fmt(maxBin, 3) + "], rawDiff=" + fmt(maxRawDiff, 6)
              + ", memDiff=" + fmt(maxMemDiff, 6) + ", fileDiff=" + fmt(maxFileDiff, 6));
}

} // namespace

int main() {
    std::cout << "=== BRAUN HX-64 Sample Analyzer & Lock-Free Loader Tests ===\n";
    testHarmonicGlideAndTransient();
    testModalChladniDecay();
    testLockFreeSampleSlotConcurrency();
    testAsyncSampleLoader();
    testTrimTransientAndErrorHandling();
    testRawLoudnessNormalizationAndSineLinearity();
    testWaveformPreviewCropInvariance();

    std::cout << "\nSummary: " << gPassed << " passed, " << gFailed << " failed.\n";
    return (gFailed == 0) ? 0 : 1;
}
