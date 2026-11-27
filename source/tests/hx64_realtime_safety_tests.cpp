// ============================================================================
// BRAUN HX-64 Real-Time Safety, Zero-Alloc, Multi-Rate & Poison Immunity Suite
// ============================================================================
#include "BassEngine.h"
#include "DspMath.h"
#include "GrimeFxChain.h"
#include "GrooveSequencer.h"
#include "Hx64Engine.h"
#include "Hx64Presets.h"
#include "Hx64Types.h"
#include "LorenzAttractor.h"
#include "PercEngine.h"
#include "WobbleMseg.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <vector>

#if defined(_MSC_VER)
#include <malloc.h>
#endif

// ============================================================================
// Global operator new / delete Overload for Strict Zero-Allocation Verification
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

[[nodiscard]] bool isSubnormalFloat(float x) noexcept {
    uint32_t bits = 0;
    std::memcpy(&bits, &x, sizeof(float));
    const uint32_t exp = (bits >> 23) & 0xFFu;
    const uint32_t mant = bits & 0x7FFFFFu;
    return (exp == 0u && mant != 0u);
}

struct SignalHealth {
    uint64_t nonFiniteCount { 0 };
    uint64_t denormalCount  { 0 };
    float    maxAbs         { 0.0f };

    void inspect(const float* buf, int n) noexcept {
        for (int i = 0; i < n; ++i) {
            const float x = buf[i];
            if (!isFinite(x)) {
                ++nonFiniteCount;
            } else {
                if (isSubnormalFloat(x)) {
                    ++denormalCount;
                }
                maxAbs = std::max(maxAbs, std::abs(x));
            }
        }
    }
};

std::unique_ptr<SpectralSampleData> makeValidTestSample(float baseScale, bool modal) {
    auto s = std::make_unique<SpectralSampleData>();
    s->clear();
    s->valid = true;
    s->isModalMode = modal;
    s->detectedF0Hz = 110.0f;
    s->sourceSampleRate = 48000.0;
    s->transientLength = 256;
    for (int i = 0; i < 256; ++i) {
        s->transientL[static_cast<size_t>(i)] = baseScale * 0.4f * std::exp(-static_cast<float>(i) * 0.02f);
        s->transientR[static_cast<size_t>(i)] = baseScale * 0.35f * std::exp(-static_cast<float>(i) * 0.02f);
    }
    for (size_t f = 0; f < kNumSpectralFrames; ++f) {
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            s->ampL[f][k] = baseScale / static_cast<float>(k + 1);
            s->ampR[f][k] = baseScale / static_cast<float>(k + 1);
            s->freqRatio[f][k] = modal ? (1.0f + 0.72f * static_cast<float>(k)) : static_cast<float>(k + 1);
        }
    }
    return s;
}

// ============================================================================
// RT01: Strictly Zero Heap Allocations Across All 6 DSP Modules
// ============================================================================
void testZeroHeapAllocations() {
    // First self-verify our allocator trap actually fires when heap allocation happens
    {
        size_t sanityAllocs = 0;
        {
            ScopedZeroAllocAudit audit;
            volatile int* p = new int(42);
            sanityAllocs = audit.count();
            delete p;
        }
        check(sanityAllocs >= 1, "RT00: Global operator new hook verified active",
              "detected=" + std::to_string(sanityAllocs));
    }

    constexpr double kSr = 48000.0;
    constexpr int kBlock = 256;

    auto sampleA = makeValidTestSample(0.8f, false);
    auto sampleB = makeValidTestSample(0.6f, true);

    // Pre-allocate all DSP objects & buffers BEFORE enabling zero-alloc audit
    auto bass   = std::make_unique<BassEngine>();
    auto perc   = std::make_unique<PercEngine>();
    auto seq    = std::make_unique<GrooveSequencer>();
    auto fx     = std::make_unique<GrimeFxChain>();
    auto wobble = std::make_unique<WobbleMseg>();
    auto lorenz = std::make_unique<LorenzAttractor>();

    bass->prepare(kSr, kBlock);
    perc->prepare(kSr, kBlock);
    seq->prepare(kSr);
    fx->prepare(kSr, kBlock);
    wobble->prepare(kSr);
    lorenz->prepare(kSr);

    std::vector<float> bL(kBlock, 0.0f), bR(kBlock, 0.0f);
    std::vector<float> pL(kBlock, 0.0f), pR(kBlock, 0.0f), kEnv(kBlock, 0.0f);
    std::vector<float> mL(kBlock, 0.0f), mR(kBlock, 0.0f), wBuf(kBlock, 0.0f);
    std::array<SeqEvent, 64> evs {};

    Hx64Parameters params {};
    params.bassVoiceMode    = BassVoiceMode::Poly8;
    params.bassChordMode    = BassChordMode::Minor9th;
    params.baseSpectrum     = BaseSpectrumType::MorphAB;
    params.modalWarp        = 0.45f;
    params.spectralFmDepth  = 0.35f;
    params.spectralBlur     = 0.30f;
    params.grimeDrive       = 0.65f;
    params.grimeSubBypass   = true;
    params.ottSmash         = 0.55f;
    params.chorusMix        = 0.45f;
    params.kickDuckAmount   = 0.65f;
    params.percGrimeDrive   = 0.40f;
    params.percRoomMix      = 0.35f;
    params.limiterEnable    = true;

    // Pre-allocate 4-slot heap GroovePattern BEFORE enabling zero-alloc audit
    auto rtPat = GrooveSequencer::makeEmptyPatternHeap(2);
    rtPat->percLaneLength = { 16, 16, 13, 11 };
    rtPat->bassSlotLength = { 16, 13, 11, 15 };
    for (int s = 0; s < 16; s += 4) {
        rtPat->percLanes[0][static_cast<size_t>(s)].active = true;
        rtPat->percLanes[1][static_cast<size_t>((s + 2) % 16)].active = true;
    }
    rtPat->percLanes[3][3].active = true;
    rtPat->percLanes[3][7].active = true;
    for (size_t bs = 0; bs < kNumBassSlots; ++bs) {
        rtPat->bassSlots[bs][0] = { true, static_cast<int>(36 + bs * 5), 0.90f, false, true, -1, false };
        rtPat->bassSlots[bs][1] = { false, static_cast<int>(36 + bs * 5), 0.90f, false, false, -1, true };
        rtPat->bassSlots[bs][4] = { true, static_cast<int>(39 + bs * 5), 0.85f, true, false, -1, false };
        rtPat->bassSlots[bs][8] = { true, static_cast<int>(41 + bs * 5), 0.88f, false, false, -1, false };
    }

    size_t allocBass = 0, allocPerc = 0, allocSeq = 0, allocFx = 0, allocWob = 0, allocLor = 0;

    // 1. GrooveSequencer (4 perc lanes + 4 polymetric bass slots + swing humanization + Euclidean fill)
    {
        ScopedZeroAllocAudit audit;
        for (int iter = 0; iter < 8; ++iter) {
            GrooveSequencer::fillEuclidean(*rtPat, 2, 5 + (iter % 4), 13, iter % 5);
            seq->setPattern(*rtPat);
            for (int blk = 0; blk < 20; ++blk) {
                (void)seq->processBlock(evs.data(), 64, kBlock, true, 140.0f, 0.55f, (blk % 2 == 0), blk * 0.01);
            }
        }
        allocSeq = audit.count();
    }

    // 2. WobbleMseg (all 8 presets + swing + rate switching + oneShot)
    {
        ScopedZeroAllocAudit audit;
        for (int pr = 0; pr < kNumWobbleShapePresets; ++pr) {
            wobble->setPreset(static_cast<WobbleShapePreset>(pr));
            wobble->setRate(static_cast<RateDivision>(pr % kNumRateDivisions), 140.0f, 3.0f);
            wobble->setSwing(0.55f);
            wobble->setOneShot((pr & 1) != 0);
            wobble->trigger();
            for (int blk = 0; blk < 16; ++blk) {
                wobble->processBlock(wBuf.data(), kBlock);
            }
        }
        allocWob = audit.count();
    }

    // 3. LorenzAttractor
    {
        ScopedZeroAllocAudit audit;
        for (int blk = 0; blk < 64; ++blk) {
            lorenz->setParams(0.5f + 0.1f * static_cast<float>(blk % 10),
                              static_cast<float>(blk % 11) * 0.1f, 0.7f);
            lorenz->stepBlock(kBlock);
        }
        allocLor = audit.count();
    }

    // 4. BassEngine (heavy Poly8 + Minor9th + 4 bass slots with BassSlotTone overrides + voice stealing)
    {
        ScopedZeroAllocAudit audit;
        BassModInputs mod {};
        for (int blk = 0; blk < 120; ++blk) {
            params.specFilterMode   = static_cast<SpectralFilterMode>(blk % kNumSpectralFilterModes);
            params.stereoSpreadMode = static_cast<StereoSpreadMode>(blk % kNumStereoSpreadModes);
            params.manifoldType     = static_cast<ManifoldType>(blk % kNumManifoldTypes);
            params.modalMaterial    = static_cast<MaterialType>(blk % kNumMaterialTypes);
            if (blk % 3 == 0) {
                const int slot = (blk % 15 == 0) ? -1 : ((blk / 3) % static_cast<int>(kNumBassSlots));
                bass->noteOn(30 + (blk % 24), 0.9f, (blk % 6 == 0), slot);
            }
            if (blk % 5 == 0) {
                const int slot = (blk % 10 == 0) ? -1 : ((blk / 5) % static_cast<int>(kNumBassSlots));
                bass->noteOff(30 + ((blk + 12) % 24), slot);
            }
            bass->processBlock(bL.data(), bR.data(), kBlock, params, mod, sampleA.get(), sampleB.get(),
                               nullptr, nullptr, nullptr, nullptr, nullptr, &rtPat->bassTones);
        }
        allocBass = audit.count();
    }

    // 5. PercEngine (all 4 lanes + voice stealing + sample transients + room + grime)
    {
        ScopedZeroAllocAudit audit;
        for (int blk = 0; blk < 120; ++blk) {
            perc->triggerLane(blk % 4, 0.9f, static_cast<float>((blk % 7) - 3) * 2.0f,
                              static_cast<float>((blk % 5) - 2) * 0.4f, 0.5f);
            perc->processBlock(pL.data(), pR.data(), kEnv.data(), kBlock, params, sampleA.get(), sampleB.get());
        }
        allocPerc = audit.count();
    }

    // 6. GrimeFxChain (all ZDF modes, Grime modes, Space modes incl. DubEchoSync, OTT, KickDuck, Master)
    {
        ScopedZeroAllocAudit audit;
        for (int blk = 0; blk < 120; ++blk) {
            params.zdfFilterMode  = static_cast<ZdfFilterMode>(blk % kNumZdfFilterModes);
            params.grimeMode      = static_cast<GrimeMode>(blk % kNumGrimeModes);
            params.spaceMode      = static_cast<SpaceMode>(blk % kNumSpaceModes);
            params.grimeSubBypass = ((blk & 1) == 0);
            fx->processBassChain(bL.data(), bR.data(), kBlock, params, 0.25f);
            fx->processKickDuck(bL.data(), bR.data(), kEnv.data(), kBlock, 0.7f);
            fx->processMaster(bL.data(), bR.data(), pL.data(), pR.data(), mL.data(), mR.data(), kBlock, params);
        }
        allocFx = audit.count();
    }

    check(allocBass == 0 && allocPerc == 0 && allocSeq == 0 && allocFx == 0 && allocWob == 0 && allocLor == 0,
          "RT01: Strictly 0 heap allocations during steady-state processBlock across all 6 DSP modules",
          "Bass=" + std::to_string(allocBass) + ", Perc=" + std::to_string(allocPerc)
              + ", Seq=" + std::to_string(allocSeq) + ", Fx=" + std::to_string(allocFx)
              + ", Wob=" + std::to_string(allocWob) + ", Lor=" + std::to_string(allocLor));
}

// ============================================================================
// RT02: Multi-Rate (44.1..192 kHz) x Variable Block Sizes (1..2048) Matrix
// ============================================================================
void testMultiRateAndBlockSizes() {
    const std::array<double, 5> sampleRates {{ 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 }};
    const std::array<int, 6>    blockSizes  {{ 1, 16, 64, 256, 512, 2048 }};

    auto bass   = std::make_unique<BassEngine>();
    auto perc   = std::make_unique<PercEngine>();
    auto seq    = std::make_unique<GrooveSequencer>();
    auto fx     = std::make_unique<GrimeFxChain>();
    auto wobble = std::make_unique<WobbleMseg>();
    auto lorenz = std::make_unique<LorenzAttractor>();

    std::vector<float> bL(2048), bR(2048), pL(2048), pR(2048), kEnv(2048), mL(2048), mR(2048), wBuf(2048);
    std::array<SeqEvent, 128> evs {};

    size_t totalAllocs = 0;
    SignalHealth masterHealth {};
    SignalHealth envHealth {};
    int configsTested = 0;

    auto multiPat = GrooveSequencer::makeEmptyPatternHeap(1);
    multiPat->percLaneLength = { 16, 16, 13, 11 };
    multiPat->bassSlotLength = { 16, 13, 11, 15 };
    for (int s = 0; s < 16; s += 4) {
        multiPat->percLanes[0][static_cast<size_t>(s)].active = true;
        multiPat->percLanes[1][static_cast<size_t>((s + 2) % 16)].active = true;
        multiPat->percLanes[2][static_cast<size_t>(s % 13)].active = true;
        multiPat->percLanes[3][static_cast<size_t>((s + 1) % 11)].active = true;
    }
    for (size_t bs = 0; bs < kNumBassSlots; ++bs) {
        multiPat->bassSlots[bs][0] = { true, static_cast<int>(36 + bs * 4), 0.90f, false, true, -1, false };
        multiPat->bassSlots[bs][1] = { false, static_cast<int>(36 + bs * 4), 0.90f, false, false, -1, true };
        multiPat->bassSlots[bs][6] = { true, static_cast<int>(41 + bs * 4), 0.85f, true, false, -1, false };
    }

    for (double sr : sampleRates) {
        bass->prepare(sr, 2048);
        perc->prepare(sr, 2048);
        seq->prepare(sr);
        fx->prepare(sr, 2048);
        wobble->prepare(sr);
        lorenz->prepare(sr);

        seq->setPattern(*multiPat);
        wobble->setPreset(WobbleShapePreset::Sharkfin);
        wobble->setRate(RateDivision::Div1_8, 140.0f);
        wobble->setSwing(0.40f);
        lorenz->setParams(1.2f, 0.65f, 0.5f);

        Hx64Parameters params {};
        params.baseSpectrum   = BaseSpectrumType::Reese;
        params.grimeDrive     = 0.55f;
        params.grimeSubBypass = true;
        params.ottSmash       = 0.45f;
        params.spaceMode      = SpaceMode::DubEchoSync;
        params.chorusMix      = 0.30f;
        params.percGrimeDrive = 0.30f;
        params.percRoomMix    = 0.20f;
        params.limiterEnable  = true;

        for (int bs : blockSizes) {
            ++configsTested;
            const int numBlocks = std::max(8, std::min(64, 2048 / bs));

            ScopedZeroAllocAudit audit;
            for (int blk = 0; blk < numBlocks; ++blk) {
                const int cnt = seq->processBlock(evs.data(), 128, bs, true, 140.0f, 0.40f);
                for (int i = 0; i < cnt; ++i) {
                    const auto& ev = evs[static_cast<size_t>(i)];
                    if (ev.type == SeqEventType::PercTrigger) {
                        perc->triggerLane(ev.lane, ev.vel, ev.pitchLock, ev.timbreLock, ev.morphLock);
                    } else if (ev.type == SeqEventType::BassNoteOn) {
                        bass->noteOn(ev.midiNote, ev.vel, ev.glide, ev.bassSlot);
                    } else if (ev.type == SeqEventType::BassNoteOff) {
                        bass->noteOff(ev.midiNote, ev.bassSlot);
                    }
                }
                wobble->processBlock(wBuf.data(), bs);
                lorenz->stepBlock(bs);

                BassModInputs mod {};
                mod.specCutoffOffsetOct = (wBuf[0] - 0.5f) * 3.0f;
                mod.formantVowelOffset  = lorenz->getModX();
                mod.modalWarpOffset     = lorenz->getModZ() * 0.5f;

                bass->processBlock(bL.data(), bR.data(), bs, params, mod, nullptr, nullptr,
                                   nullptr, nullptr, nullptr, nullptr, nullptr, &multiPat->bassTones);
                perc->processBlock(pL.data(), pR.data(), kEnv.data(), bs, params, nullptr, nullptr);
                fx->processBassChain(bL.data(), bR.data(), bs, params, (wBuf[0] - 0.5f) * 2.0f);
                fx->processKickDuck(bL.data(), bR.data(), kEnv.data(), bs, params.kickDuckAmount);
                fx->processMaster(bL.data(), bR.data(), pL.data(), pR.data(), mL.data(), mR.data(), bs, params);

                masterHealth.inspect(mL.data(), bs);
                masterHealth.inspect(mR.data(), bs);
                envHealth.inspect(kEnv.data(), bs);
            }
            totalAllocs += audit.count();
        }
    }

    const uint64_t totalNonFinite = masterHealth.nonFiniteCount + envHealth.nonFiniteCount;
    const uint64_t totalDenorms   = masterHealth.denormalCount  + envHealth.denormalCount;
    check(totalAllocs == 0 && totalNonFinite == 0 && totalDenorms == 0
              && masterHealth.maxAbs <= 0.9881f && envHealth.maxAbs <= 1.0001f,
          "RT02: Multi-rate (44.1-192 kHz) x variable block sizes (1-2048) zero-alloc, finite, denormal-free",
          "configs=" + std::to_string(configsTested) + "/30, allocs=" + std::to_string(totalAllocs)
              + ", nonFinite=" + std::to_string(totalNonFinite)
              + ", denormals=" + std::to_string(totalDenorms)
              + ", masterPeak=" + std::to_string(masterHealth.maxAbs));
}

// ============================================================================
// RT03: Adversarial NaN / +Inf / -Inf / Subnormal Poison Input Immunity
// ============================================================================
void testPoisonInputImmunity() {
    const float qNaN = std::numeric_limits<float>::quiet_NaN();
    const float pInf = std::numeric_limits<float>::infinity();
    const float nInf = -std::numeric_limits<float>::infinity();
    const float subN = 1.0e-40f; // IEEE-754 float32 subnormal

    constexpr double kSr = 48000.0;
    constexpr int kBlock = 256;

    auto bass   = std::make_unique<BassEngine>();
    auto perc   = std::make_unique<PercEngine>();
    auto seq    = std::make_unique<GrooveSequencer>();
    auto fx     = std::make_unique<GrimeFxChain>();
    auto wobble = std::make_unique<WobbleMseg>();
    auto lorenz = std::make_unique<LorenzAttractor>();

    bass->prepare(kSr, kBlock);
    perc->prepare(kSr, kBlock);
    seq->prepare(kSr);
    fx->prepare(kSr, kBlock);
    wobble->prepare(kSr);
    lorenz->prepare(kSr);

    // Poisoned sample payload
    auto poisonSample = std::make_unique<SpectralSampleData>();
    poisonSample->clear();
    poisonSample->valid = true;
    poisonSample->isModalMode = true;
    poisonSample->detectedF0Hz = qNaN;
    poisonSample->sourceSampleRate = pInf;
    poisonSample->transientLength = 256;
    for (int i = 0; i < 256; ++i) {
        poisonSample->transientL[static_cast<size_t>(i)] = (i % 3 == 0) ? qNaN : ((i % 3 == 1) ? pInf : subN);
        poisonSample->transientR[static_cast<size_t>(i)] = nInf;
    }
    for (size_t f = 0; f < kNumSpectralFrames; ++f) {
        for (size_t k = 0; k < kNumBassPartials; ++k) {
            poisonSample->ampL[f][k] = (k % 2 == 0) ? qNaN : pInf;
            poisonSample->ampR[f][k] = nInf;
            poisonSample->freqRatio[f][k] = (k % 3 == 0) ? qNaN : ((k % 3 == 1) ? -5.0f : pInf);
        }
    }
    poisonSample->modalDecayRates.fill(qNaN);
    poisonSample->pitchCurveSemi.fill(pInf);
    poisonSample->ampCurve.fill(qNaN);

    // Poisoned parameters
    Hx64Parameters poisonParams {};
    poisonParams.masterBpm       = qNaN;
    poisonParams.masterSwing     = pInf;
    poisonParams.kickDuckAmount  = qNaN;
    poisonParams.masterTrimDb    = pInf;
    poisonParams.bassLevel       = qNaN;
    poisonParams.bassGlideMs     = nInf;
    poisonParams.baseSpectrum    = BaseSpectrumType::MorphAB;
    poisonParams.subLevel        = pInf;
    poisonParams.framePosition   = qNaN;
    poisonParams.frameSpeed      = pInf;
    poisonParams.morphAb         = qNaN;
    poisonParams.pitchCurveAmt   = pInf;
    poisonParams.ampCurveAmt     = qNaN;
    poisonParams.transientMix    = pInf;
    poisonParams.modalWarp       = qNaN;
    poisonParams.harmonicStretch = nInf;
    poisonParams.oddEvenTilt     = qNaN;
    poisonParams.stereoWidth     = pInf;
    poisonParams.partialDetune   = qNaN;
    poisonParams.specCutoff      = qNaN;
    poisonParams.specResonance   = pInf;
    poisonParams.formantVowel    = qNaN;
    poisonParams.formantShift    = nInf;
    poisonParams.spectralFmDepth = pInf;
    poisonParams.spectralBlur    = qNaN;
    poisonParams.bassAttack      = qNaN;
    poisonParams.bassDecay       = nInf;
    poisonParams.bassSustain     = pInf;
    poisonParams.bassRelease     = qNaN;
    poisonParams.zdfCutoff       = qNaN;
    poisonParams.zdfResonance    = pInf;
    poisonParams.grimeDrive      = qNaN;
    poisonParams.grimeTone       = nInf;
    poisonParams.ottSmash        = pInf;
    poisonParams.chorusMix       = qNaN;
    poisonParams.percMasterLevel = pInf;
    poisonParams.percGrimeDrive  = qNaN;
    poisonParams.percRoomMix     = pInf;
    poisonParams.kickPitch       = qNaN;
    poisonParams.kickDecay       = nInf;
    poisonParams.kickPunch       = pInf;
    poisonParams.snarePitch      = qNaN;
    poisonParams.hatPitch        = pInf;
    poisonParams.foleyPitch      = qNaN;
    poisonParams.partialMask.fill(qNaN);

    BassModInputs poisonMod {};
    poisonMod.specCutoffOffsetOct = qNaN;
    poisonMod.formantVowelOffset  = pInf;
    poisonMod.formantShiftSemi    = nInf;
    poisonMod.morphAbOffset       = qNaN;
    poisonMod.framePosOffset      = pInf;
    poisonMod.spectralFmOffset    = nInf;
    poisonMod.modalWarpOffset     = qNaN;
    poisonMod.panOffset           = pInf;
    poisonMod.specResOffset       = qNaN;
    poisonMod.spectralBlurOffset  = pInf;
    poisonMod.partialDetuneOffset = nInf;
    poisonMod.bassLevelScale      = qNaN;

    // Poison WobbleMseg & LorenzAttractor & GrooveSequencer
    MsegCurveData badCurve {};
    badCurve.numNodes = 4;
    badCurve.nodes[0] = { qNaN, pInf, nInf };
    badCurve.nodes[1] = { subN, qNaN, pInf };
    badCurve.nodes[2] = { pInf, subN, qNaN };
    badCurve.nodes[3] = { nInf, qNaN, subN };
    wobble->setCustomCurve(badCurve);
    wobble->setRate(RateDivision::FreeHz, qNaN, pInf);
    wobble->setSwing(qNaN);
    wobble->setPhaseOffset(static_cast<double>(qNaN));
    wobble->syncToHostPpq(static_cast<double>(pInf), true, true);

    lorenz->setParams(qNaN, pInf, nInf);

    auto badPat = GrooveSequencer::makeEmptyPatternHeap(1);
    badPat->percLanes[0][0].active = true;
    badPat->percLanes[0][0].velocity = qNaN;
    badPat->percLanes[0][0].microTiming = pInf;
    badPat->percLanes[0][0].pitchLockSemi = nInf;
    badPat->percLanes[0][0].timbreLock = qNaN;
    badPat->percLanes[0][0].morphLock = pInf;
    badPat->bassSlots[0][0] = { true, 36, qNaN, false, true, 99, false };
    for (size_t s = 0; s < kNumBassSlots; ++s) {
        badPat->bassTones[s].spectrumOverride = 999;
        badPat->bassTones[s].level            = qNaN;
        badPat->bassTones[s].pan              = pInf;
        badPat->bassTones[s].cutoffOffsetOct  = nInf;
        badPat->bassTones[s].decayScale       = qNaN;
    }
    seq->setPattern(*badPat);

    std::vector<float> bL(kBlock), bR(kBlock), pL(kBlock), pR(kBlock), kEnv(kBlock), mL(kBlock), mR(kBlock), wBuf(kBlock);
    std::array<SeqEvent, 64> evs {};
    SignalHealth health {};

    bass->setPitchBend(qNaN);
    bass->noteOn(36, qNaN, false, 0);
    perc->triggerLane(0, pInf, qNaN, nInf, pInf);
    perc->triggerLane(3, subN, pInf, qNaN, subN);

    for (int blk = 0; blk < 20; ++blk) {
        (void)seq->processBlock(evs.data(), 64, kBlock, true, qNaN, pInf, true, static_cast<double>(qNaN));
        wobble->processBlock(wBuf.data(), kBlock);
        lorenz->stepBlock(kBlock);
        health.inspect(wBuf.data(), kBlock);

        // Verify Lorenz normalized outputs finite & not denormal
        const std::array<float, 3> lorOut {{ lorenz->getNormX(), lorenz->getNormY(), lorenz->getNormZ() }};
        health.inspect(lorOut.data(), 3);

        bass->processBlock(bL.data(), bR.data(), kBlock, poisonParams, poisonMod, poisonSample.get(), poisonSample.get(),
                           nullptr, nullptr, nullptr, nullptr, nullptr, &badPat->bassTones);
        perc->processBlock(pL.data(), pR.data(), kEnv.data(), kBlock, poisonParams, poisonSample.get(), poisonSample.get());

        // Inspect BassEngine & PercEngine outputs BEFORE poisoning inputs for GrimeFxChain
        health.inspect(bL.data(), kBlock);
        health.inspect(bR.data(), kBlock);
        health.inspect(pL.data(), kBlock);
        health.inspect(pR.data(), kBlock);
        health.inspect(kEnv.data(), kBlock);

        // Now inject direct NaN / Inf / subnormal spikes into GrimeFxChain audio inputs!
        for (int i = 0; i < kBlock; ++i) {
            if (i % 16 == 0) { bL[static_cast<size_t>(i)] = qNaN; bR[static_cast<size_t>(i)] = pInf; }
            if (i % 16 == 1) { bL[static_cast<size_t>(i)] = nInf; bR[static_cast<size_t>(i)] = subN; }
            if (i % 16 == 2) { kEnv[static_cast<size_t>(i)] = qNaN; pL[static_cast<size_t>(i)] = pInf; }
            if (i % 16 == 3) { kEnv[static_cast<size_t>(i)] = subN; pR[static_cast<size_t>(i)] = subN; }
        }

        poisonParams.zdfFilterMode  = static_cast<ZdfFilterMode>(blk % kNumZdfFilterModes);
        poisonParams.grimeMode      = static_cast<GrimeMode>(blk % kNumGrimeModes);
        poisonParams.spaceMode      = static_cast<SpaceMode>(blk % kNumSpaceModes);
        poisonParams.grimeSubBypass = ((blk & 1) == 0);
        fx->processBassChain(bL.data(), bR.data(), kBlock, poisonParams, qNaN);
        fx->processKickDuck(bL.data(), bR.data(), kEnv.data(), kBlock, qNaN);
        fx->processMaster(bL.data(), bR.data(), pL.data(), pR.data(), mL.data(), mR.data(), kBlock, poisonParams);

        health.inspect(bL.data(), kBlock);
        health.inspect(bR.data(), kBlock);
        health.inspect(mL.data(), kBlock);
        health.inspect(mR.data(), kBlock);
    }

    // Verify clean recovery with normal inputs after poison storm (no latched NaN filter states!)
    Hx64Parameters cleanParams {};
    cleanParams.limiterEnable = true;
    BassModInputs cleanMod {};
    bass->noteOn(40, 0.9f, false);
    perc->triggerLane(0, 0.9f);
    SignalHealth recovHealth {};
    double recovEnergy = 0.0;
    for (int blk = 0; blk < 16; ++blk) {
        bass->processBlock(bL.data(), bR.data(), kBlock, cleanParams, cleanMod, nullptr, nullptr);
        perc->processBlock(pL.data(), pR.data(), kEnv.data(), kBlock, cleanParams, nullptr, nullptr);
        fx->processBassChain(bL.data(), bR.data(), kBlock, cleanParams, 0.0f);
        fx->processKickDuck(bL.data(), bR.data(), kEnv.data(), kBlock, cleanParams.kickDuckAmount);
        fx->processMaster(bL.data(), bR.data(), pL.data(), pR.data(), mL.data(), mR.data(), kBlock, cleanParams);
        recovHealth.inspect(mL.data(), kBlock);
        recovHealth.inspect(mR.data(), kBlock);
        for (int i = 0; i < kBlock; ++i) {
            recovEnergy += static_cast<double>(mL[static_cast<size_t>(i)]) * mL[static_cast<size_t>(i)];
        }
    }

    check(health.nonFiniteCount == 0 && health.denormalCount == 0
              && recovHealth.nonFiniteCount == 0 && recovHealth.denormalCount == 0
              && recovEnergy > 0.1,
          "RT03: Full NaN/+Inf/-Inf/Subnormal poison immunity & clean post-poison recovery",
          "poisonNonFinite=" + std::to_string(health.nonFiniteCount)
              + ", poisonDenorm=" + std::to_string(health.denormalCount)
              + ", recovNonFinite=" + std::to_string(recovHealth.nonFiniteCount)
              + ", recovEnergy=" + std::to_string(recovEnergy));
}

// ============================================================================
// RT04: Full Hx64Engine Zero-Alloc, Block-Size Chunking (1..8192) & 24 Presets
// ============================================================================
void testFullHx64EngineSafety() {
    auto engine = std::make_unique<Hx64Engine>();
    engine->prepare(48000.0, 512);

    std::vector<float> outL(8192, 0.0f);
    std::vector<float> outR(8192, 0.0f);

    // 1. Zero allocations across arbitrary block sizes 1..8192 + SPSC events + telemetry
    const std::array<int, 8> blockSizes {{ 1, 16, 64, 256, 512, 2048, 4096, 8192 }};
    size_t engineAllocs = 0;
    SignalHealth health {};

    engine->applyFactoryPreset(0, false);
    auto p0 = engine->getParameters();
    p0.powerState  = true;
    p0.seqPlaying  = true;
    p0.masterSwing = 0.55f;
    engine->setParameters(p0);

    // Populate a rich 4-perc-lane + 4-bass-slot pattern on heap for full RT04a & RT04c coverage
    auto fullPat = GrooveSequencer::makeEmptyPatternHeap(2);
    for (int s = 0; s < 32; s += 4) {
        fullPat->percLanes[0][static_cast<size_t>(s)].active = true;
        fullPat->percLanes[1][static_cast<size_t>((s + 2) % 32)].active = true;
        fullPat->percLanes[2][static_cast<size_t>((s + 1) % 32)].active = true;
        fullPat->percLanes[3][static_cast<size_t>((s + 3) % 32)].active = true;
    }
    for (size_t bs = 0; bs < kNumBassSlots; ++bs) {
        fullPat->bassSlots[bs][0]  = { true,  static_cast<int>(36 + bs * 4), 0.90f, false, true,  -1, false };
        fullPat->bassSlots[bs][1]  = { false, static_cast<int>(36 + bs * 4), 0.90f, false, false, -1, true };
        fullPat->bassSlots[bs][8]  = { true,  static_cast<int>(39 + bs * 4), 0.85f, true,  false, -1, false };
        fullPat->bassSlots[bs][16] = { true,  static_cast<int>(41 + bs * 4), 0.88f, false, false, -1, false };
        fullPat->bassSlots[bs][17] = { false, static_cast<int>(41 + bs * 4), 0.88f, false, false, -1, true };
    }
    engine->setGroovePattern(*fullPat);

    {
        ScopedZeroAllocAudit audit;
        for (int bs : blockSizes) {
            (void)engine->enqueueNoteOn(36, 0.9f, false);
            (void)engine->enqueuePercTrigger(0, 0.9f);
            (void)engine->enqueueWobbleRateSwitch(0, RateDivision::Div1_8T);
            engine->processBlock(outL.data(), outR.data(), bs, true, 0.25, 140.0);
            health.inspect(outL.data(), bs);
            health.inspect(outR.data(), bs);
            const auto vis = engine->getVisualizerFrame();
            if (!isFinite(vis.outputRmsL) || !isFinite(vis.outputRmsR) || !isFinite(vis.wobble1Value)) {
                ++health.nonFiniteCount;
            }
            (void)engine->enqueueNoteOff(36);
        }
        engineAllocs = audit.count();
    }

    check(engineAllocs == 0 && health.nonFiniteCount == 0 && health.denormalCount == 0 && health.maxAbs <= 0.9881f,
          "RT04a: Full Hx64Engine processBlock (1..8192 samples) strictly 0 allocs, finite, denormal-free, <=0.988",
          "allocs=" + std::to_string(engineAllocs) + ", nonFinite=" + std::to_string(health.nonFiniteCount)
              + ", denorm=" + std::to_string(health.denormalCount) + ", peak=" + std::to_string(health.maxAbs));

    // 2. All 24 factory presets render cleanly, audibly, zero allocs, zero denormals, <= 0.988 peak
    size_t presetAllocs = 0;
    int activePresets = 0;
    SignalHealth presetHealth {};
    for (size_t idx = 0; idx < kNumFactoryPresets; ++idx) {
        engine->reset();
        engine->applyFactoryPreset(idx, false);
        auto p = engine->getParameters();
        p.powerState = true;
        p.seqPlaying = true;
        engine->setParameters(p);
        // Trigger a bass note too (for Preset 24 init / empty starter pattern 7)
        engine->handleNoteOn(36, 0.9f, false);
        engine->handlePercTrigger(0, 0.9f);

        double energy = 0.0;
        {
            ScopedZeroAllocAudit audit;
            for (int blk = 0; blk < 24; ++blk) {
                engine->processBlock(outL.data(), outR.data(), 256, false, 0.0, 0.0);
                presetHealth.inspect(outL.data(), 256);
                presetHealth.inspect(outR.data(), 256);
                for (int i = 0; i < 256; ++i) {
                    energy += static_cast<double>(outL[static_cast<size_t>(i)]) * outL[static_cast<size_t>(i)]
                            + static_cast<double>(outR[static_cast<size_t>(i)]) * outR[static_cast<size_t>(i)];
                }
            }
            presetAllocs += audit.count();
        }
        if (energy > 1e-4) ++activePresets;
    }

    check(presetAllocs == 0 && activePresets == static_cast<int>(kNumFactoryPresets)
              && presetHealth.nonFiniteCount == 0 && presetHealth.denormalCount == 0
              && presetHealth.maxAbs <= 0.9881f,
          "RT04b: All 24 factory presets via Hx64Engine strictly 0 allocs, audible, finite, denormal-free, <=0.988",
          "active=" + std::to_string(activePresets) + "/24, allocs=" + std::to_string(presetAllocs)
              + ", peak=" + std::to_string(presetHealth.maxAbs));

    // 3. Offline 2-bar loop export verification (patches are patches-only, so install active GroovePattern!)
    engine->reset();
    engine->applyFactoryPreset(0, false);
    engine->setGroovePattern(*fullPat);
    std::vector<float> loopL, loopR;
    engine->renderLoopOffline(2, 48000.0, loopL, loopR);
    SignalHealth loopHealth {};
    loopHealth.inspect(loopL.data(), static_cast<int>(loopL.size()));
    loopHealth.inspect(loopR.data(), static_cast<int>(loopR.size()));
    const size_t expectedSamples = static_cast<size_t>(std::llround(8.0 * (60.0 / static_cast<double>(engine->getParameters().masterBpm)) * 48000.0));
    check(loopL.size() == expectedSamples && loopR.size() == expectedSamples
              && loopHealth.nonFiniteCount == 0 && loopHealth.denormalCount == 0
              && loopHealth.maxAbs > 0.1f && loopHealth.maxAbs <= 0.9881f,
          "RT04c: Hx64Engine::renderLoopOffline produces exact bar length, audible, finite, <=0.988",
          "samples=" + std::to_string(loopL.size()) + " (exp " + std::to_string(expectedSamples)
              + "), peak=" + std::to_string(loopHealth.maxAbs));

    // 4. Regression check: Idle wobble/Lorenz phase stays strictly frozen when !seqPlaying && activeVoices == 0,
    //    wakes on live note, re-freezes after release, and resets cleanly to beat 1 on PLAY rising edge.
    engine->reset();
    engine->applyFactoryPreset(0, false); // 01 FILTHY WOBBLE SUB (140 BPM, 1/8 wobble1, 1/4 wobble2)
    auto idleParams = engine->getParameters();
    idleParams.powerState  = true;
    idleParams.seqPlaying  = false;
    idleParams.bassRelease = 0.02f; // fast release so voice returns cleanly to idle
    engine->setParameters(idleParams);

    engine->processBlock(outL.data(), outR.data(), 256, false, 0.0, 0.0);
    const auto visIdle0 = engine->getVisualizerFrame();
    for (int blk = 0; blk < 16; ++blk) {
        engine->processBlock(outL.data(), outR.data(), 256, false, 0.0, 0.0);
    }
    const auto visIdle1 = engine->getVisualizerFrame();
    const bool idleFrozenAtBoot = (visIdle1.wobble1Phase == visIdle0.wobble1Phase)
                               && (visIdle1.wobble2Phase == visIdle0.wobble2Phase)
                               && (visIdle1.lorenzNormX == visIdle0.lorenzNormX)
                               && (visIdle1.activeBassVoices == 0);

    // Live note wakes wobbles and advances phase well past 0.35
    engine->handleNoteOn(41, 0.9f, false);
    for (int blk = 0; blk < 18; ++blk) {
        engine->processBlock(outL.data(), outR.data(), 256, false, 0.0, 0.0);
    }
    const auto visActive = engine->getVisualizerFrame();
    const bool noteWokeWobble = (visActive.wobble1Phase > 0.25f) && (visActive.activeBassVoices > 0);

    // Release note and drain until all voices finish; then confirm phase freezes strictly still
    engine->handleNoteOff(41);
    for (int blk = 0; blk < 60; ++blk) {
        engine->processBlock(outL.data(), outR.data(), 256, false, 0.0, 0.0);
    }
    const auto visPostRel0 = engine->getVisualizerFrame();
    for (int blk = 0; blk < 12; ++blk) {
        engine->processBlock(outL.data(), outR.data(), 256, false, 0.0, 0.0);
    }
    const auto visPostRel1 = engine->getVisualizerFrame();
    const bool reFrozenAfterRelease = (visPostRel0.activeBassVoices == 0)
                                   && (visPostRel1.wobble1Phase == visPostRel0.wobble1Phase)
                                   && (visPostRel1.wobble2Phase == visPostRel0.wobble2Phase);

    // Ensure phase is parked mid-cycle before PLAY rising edge (push slightly if it landed near 0)
    if (visPostRel1.wobble1Phase < 0.2f || visPostRel1.wobble1Phase > 0.8f) {
        engine->handleNoteOn(41, 0.9f, false);
        for (int blk = 0; blk < 10; ++blk) {
            engine->processBlock(outL.data(), outR.data(), 256, false, 0.0, 0.0);
        }
        engine->handleNoteOff(41);
        for (int blk = 0; blk < 40; ++blk) {
            engine->processBlock(outL.data(), outR.data(), 256, false, 0.0, 0.0);
        }
    }
    const float phaseBeforePlay = engine->getVisualizerFrame().wobble1Phase;

    // PLAY rising edge (!mWasSeqPlaying && eff.seqPlaying && !hostPlaying) resets wobbles to beat 1
    idleParams.seqPlaying = true;
    engine->setParameters(idleParams);
    engine->processBlock(outL.data(), outR.data(), 64, false, 0.0, 0.0);
    const auto visPlayStart = engine->getVisualizerFrame();
    // 64 samples @ 48 kHz, 140 BPM, 1/8 note (214.28 ms) -> ~0.0062 cycle from 0.0
    const bool playResetToBeat1 = (visPlayStart.wobble1Phase >= 0.0f && visPlayStart.wobble1Phase < 0.05f)
                               && (visPlayStart.wobble2Phase >= 0.0f && visPlayStart.wobble2Phase < 0.05f);

    check(idleFrozenAtBoot && noteWokeWobble && reFrozenAfterRelease && playResetToBeat1,
          "RT04d: Hx64Engine idle wobble/Lorenz phase strictly frozen, wakes on note, re-freezes, PLAY resets beat 1",
          "idleBoot=" + std::string(idleFrozenAtBoot ? "ok" : "FAIL")
              + ", noteWoke=" + std::string(noteWokeWobble ? "ok" : "FAIL")
              + "(ph=" + std::to_string(visActive.wobble1Phase) + ")"
              + ", reFrozen=" + std::string(reFrozenAfterRelease ? "ok" : "FAIL")
              + ", beforePlayPh=" + std::to_string(phaseBeforePlay)
              + ", playStartPh1=" + std::to_string(visPlayStart.wobble1Phase)
              + ", playStartPh2=" + std::to_string(visPlayStart.wobble2Phase));

    // 5. Raw stereo sampler + 4-mode A/B combiner + DRY/FX bypass + Poly8 voice stealing: strictly 0 RT allocs
    {
        auto makeRawBuf = [](double sr, int n, double fL, double fR, float f0) {
            RawSampleBuffer buf;
            buf.valid = true;
            buf.sampleRate = sr;
            buf.numFrames = n;
            buf.detectedF0Hz = f0;
            buf.left.resize(static_cast<size_t>(n));
            buf.right.resize(static_cast<size_t>(n));
            constexpr double kTwoPiD = 6.28318530717958647692;
            for (int i = 0; i < n; ++i) {
                const double t = static_cast<double>(i) / sr;
                buf.left[static_cast<size_t>(i)]  = static_cast<float>(0.75 * std::sin(kTwoPiD * fL * t));
                buf.right[static_cast<size_t>(i)] = static_cast<float>(0.75 * std::sin(kTwoPiD * fR * t));
            }
            return buf;
        };

        engine->reset();
        engine->applyFactoryPreset(0, false);
        engine->getRawSampleSlot(0).publish(makeRawBuf(48000.0, 12000, 220.0, 225.0, 220.0f));
        engine->getRawSampleSlot(1).publish(makeRawBuf(48000.0, 12000, 330.0, 335.0, 330.0f));

        auto p = engine->getParameters();
        p.powerState    = true;
        p.seqPlaying    = true;
        p.masterSwing   = 0.55f;
        p.bassVoiceMode = BassVoiceMode::Poly8;
        p.bassChordMode = BassChordMode::Minor9th;
        p.morphAb       = 0.65f;
        p.grimeDrive    = 0.85f; // Exercise auto-gain-compensated Grime under RT zero-alloc audit
        p.ottSmash      = 0.70f;
        engine->setParameters(p);

        // Configure a heap-allocated 32-bar (512-step) pattern exercising all 4 bass slots + 4 perc lanes + masterSwing=0.55
        auto pat32 = GrooveSequencer::makeEmptyPatternHeap(32);
        pat32->numBars        = 32;
        pat32->lengthSteps    = 512;
        pat32->bassSlotLength = { 512, 384, 256, 128 };
        pat32->percLaneLength = { 512, 512, 512, 512 };
        pat32->percLanes[0][0].active  = true;
        pat32->percLanes[1][4].active  = true;
        pat32->percLanes[2][2].active  = true;
        pat32->percLanes[3][6].active  = true;
        for (size_t bs = 0; bs < kNumBassSlots; ++bs) {
            const int noteA = 36 + static_cast<int>(bs) * 5;
            const int noteB = 39 + static_cast<int>(bs) * 5;
            pat32->bassSlots[bs][0]  = { true,  noteA, 0.90f, false, true,  -1, false };
            pat32->bassSlots[bs][1]  = { false, noteA, 0.90f, false, false, -1, true };
            pat32->bassSlots[bs][2]  = { false, noteA, 0.90f, false, false, -1, true };
            pat32->bassSlots[bs][15] = { true,  noteB, 0.90f, false, false, -1, false };
            pat32->bassSlots[bs][16] = { false, noteB, 0.90f, false, false, -1, true }; // crosses bar 0->1
        }
        engine->setGroovePattern(*pat32);

        // Warm up once before zero-alloc audit
        engine->processBlock(outL.data(), outR.data(), 256, false, 0.0, 0.0);

        SignalHealth rawHealth {};
        size_t rawAllocs = 0;
        {
            ScopedZeroAllocAudit audit;
            constexpr std::array<SampleCombineMode, 6> kModes {
                SampleCombineMode::Crossfade,
                SampleCombineMode::Layer,
                SampleCombineMode::Splice,
                SampleCombineMode::RingMod,
                SampleCombineMode::Vocode,
                SampleCombineMode::CrossFm
            };
            constexpr std::array<float, 3> kFxSends { 0.0f, 0.35f, 1.0f };
            for (size_t mi = 0; mi < kModes.size(); ++mi) {
                RawSampleConfig cfg;
                cfg.rawBlend    = 1.0f;
                cfg.combineMode = kModes[mi];
                cfg.fxSend      = kFxSends[mi % kFxSends.size()];
                cfg.loopEnabled = ((mi % 2u) == 0u);
                cfg.loopB       = true;
                cfg.keyTrack    = ((mi % 2u) == 1u);
                cfg.keyTrackB   = true;
                cfg.gainA       = 1.25f;
                cfg.gainB       = 0.85f;
                cfg.tuneA       = (mi == 4u) ? 5.0f : 0.0f;
                cfg.tuneB       = (mi == 5u) ? -7.0f : 0.0f;
                cfg.swapRoles   = (mi >= 4u);
                cfg.vocFocus    = 0.85f;
                cfg.vocShift    = 4.0f;
                cfg.vocGrit     = 0.60f;
                engine->setRawSampleConfig(cfg);

                // Trigger 10 Minor9th chords alongside 32-bar sequencer + 4th-order Pro Vocode + auto-gain Grime
                for (int n = 0; n < 10; ++n) {
                    engine->handleNoteOn(36 + n * 2, 0.9f, false);
                    engine->processBlock(outL.data(), outR.data(), 256, false, 0.0, 0.0);
                    rawHealth.inspect(outL.data(), 256);
                    rawHealth.inspect(outR.data(), 256);
                }
                engine->handleAllNotesOff();
                engine->processBlock(outL.data(), outR.data(), 256, false, 0.0, 0.0);
                rawHealth.inspect(outL.data(), 256);
                rawHealth.inspect(outR.data(), 256);
            }
            rawAllocs = audit.count();
        }

        check(rawAllocs == 0 && rawHealth.nonFiniteCount == 0 && rawHealth.denormalCount == 0
                  && rawHealth.maxAbs > 0.05f && rawHealth.maxAbs <= 0.9885f,
              "RT04e: 32-bar held-note seq + 4th-order Pro Vocode + all 6 modes + auto-gain Grime + Poly8 stealing = 0 allocs",
              "allocs=" + std::to_string(rawAllocs) + ", nonFinite=" + std::to_string(rawHealth.nonFiniteCount)
                  + ", denorm=" + std::to_string(rawHealth.denormalCount) + ", peak=" + std::to_string(rawHealth.maxAbs));
    }
}

} // namespace

int main() {
    std::cout << "=== BRAUN HX-64 Real-Time Safety & Hardening Tests ===\n";
    testZeroHeapAllocations();
    testMultiRateAndBlockSizes();
    testPoisonInputImmunity();
    testFullHx64EngineSafety();

    std::cout << "\nSummary: " << gPassed << " passed, " << gFailed << " failed.\n";
    return (gFailed == 0) ? 0 : 1;
}
