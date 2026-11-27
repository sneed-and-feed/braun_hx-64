#include "PluginProcessor.h"

#if __has_include("PluginEditor.h")
#include "PluginEditor.h"
#define HX64_HAS_PLUGIN_EDITOR 1
#else
#define HX64_HAS_PLUGIN_EDITOR 0
#endif

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr uint32_t kSampleBlobMagic   = 0x34365848u; // "HX64"
constexpr uint32_t kSampleBlobVersion = 1u;

struct SerializedSampleHeader {
    uint32_t magic   { kSampleBlobMagic };
    uint32_t version { kSampleBlobVersion };
    uint32_t payloadSize { static_cast<uint32_t>(sizeof(braun::hx64::SpectralSampleData)) };
};

juce::String compressAndEncodeSample(const braun::hx64::SpectralSampleData& sample) {
    juce::MemoryBlock compressed;
    {
        juce::MemoryOutputStream memOut(compressed, false);
        juce::GZIPCompressorOutputStream gzip(&memOut, 5);
        SerializedSampleHeader hdr;
        gzip.write(&hdr, sizeof(hdr));
        gzip.write(&sample, sizeof(sample));
        gzip.flush();
    }
    return juce::Base64::toBase64(compressed.getData(), compressed.getSize());
}

bool decodeAndDecompressSample(const juce::String& b64, braun::hx64::SpectralSampleData& outSample) {
    outSample.clear();
    if (b64.isEmpty()) {
        return false;
    }

    juce::MemoryOutputStream decoded;
    if (!juce::Base64::convertFromBase64(decoded, b64) || decoded.getDataSize() < 16) {
        return false;
    }

    juce::MemoryInputStream compIn(decoded.getData(), decoded.getDataSize(), false);
    juce::GZIPDecompressorInputStream gunzip(&compIn, false);

    SerializedSampleHeader hdr {};
    if (gunzip.read(&hdr, sizeof(hdr)) != static_cast<int>(sizeof(hdr))) {
        return false;
    }
    if (hdr.magic != kSampleBlobMagic
        || hdr.version != kSampleBlobVersion
        || hdr.payloadSize != sizeof(braun::hx64::SpectralSampleData)) {
        return false;
    }

    auto tmp = std::make_unique<braun::hx64::SpectralSampleData>();
    tmp->clear();
    if (gunzip.read(tmp.get(), sizeof(*tmp)) != static_cast<int>(sizeof(*tmp))) {
        return false;
    }

    // Sanitize restored scalar bounds against corrupted blobs
    tmp->detectedF0Hz = braun::hx64::safeClamp(tmp->detectedF0Hz, 20.0f, 4000.0f, 110.0f);
    tmp->harmonicityScore = braun::hx64::safeClamp(tmp->harmonicityScore, 0.0f, 1.0f, 1.0f);
    tmp->sourceSampleRate = (braun::hx64::isFinite(tmp->sourceSampleRate) && tmp->sourceSampleRate >= 8000.0 && tmp->sourceSampleRate <= 384000.0)
                                ? tmp->sourceSampleRate
                                : 48000.0;
    tmp->transientLength = std::clamp(tmp->transientLength, 0, static_cast<int>(braun::hx64::kMaxTransientSamples));
    for (float& w : tmp->waveformPreview) {
        w = braun::hx64::safeClamp(w, 0.0f, 1.0f, 0.0f);
    }
    tmp->sampleName[tmp->sampleName.size() - 1] = '\0';

    outSample = *tmp;
    return outSample.valid;
}

constexpr uint32_t kCapturedPatchBlobMagic   = 0x50435848u; // "HXCP"
constexpr uint32_t kCapturedPatchBlobVersion = 1u;

struct SerializedCapturedPatchHeader {
    uint32_t magic       { kCapturedPatchBlobMagic };
    uint32_t version     { kCapturedPatchBlobVersion };
    uint32_t payloadSize { static_cast<uint32_t>(sizeof(braun::hx64::CapturedSlotPatch)) };
};

void copyUtf8FixedName(std::array<char, 40>& dst, const juce::String& src) noexcept {
    dst.fill('\0');
    const char* utf8 = src.toRawUTF8();
    if (utf8 == nullptr) {
        return;
    }
    size_t i = 0;
    for (; i + 1 < dst.size() && utf8[i] != '\0'; ++i) {
        dst[i] = utf8[i];
    }
    dst[i] = '\0';
}

void sanitizeCapturedPatch(braun::hx64::CapturedSlotPatch& cap) noexcept {
    using namespace braun::hx64;

    cap.name[cap.name.size() - 1] = '\0';
    cap.msegs[0] = WobbleMseg::sanitizeCurve(cap.msegs[0]);
    cap.msegs[1] = WobbleMseg::sanitizeCurve(cap.msegs[1]);

    // Sanitize RawSampleConfig (all 15 fields)
    auto& rc = cap.rawCfg;
    rc.rawBlend = safeClamp(rc.rawBlend, 0.0f, 1.0f, 0.0f);
    rc.combineMode = static_cast<SampleCombineMode>(
        std::clamp(static_cast<int>(rc.combineMode), 0, kNumSampleCombineModes - 1));
    rc.fxSend    = safeClamp(rc.fxSend, 0.0f, 1.0f, 1.0f);
    rc.gainA     = safeClamp(rc.gainA, 0.0f, 2.0f, 1.0f);
    rc.gainB     = safeClamp(rc.gainB, 0.0f, 2.0f, 1.0f);
    rc.tuneA     = safeClamp(rc.tuneA, -24.0f, 24.0f, 0.0f);
    rc.tuneB     = safeClamp(rc.tuneB, -24.0f, 24.0f, 0.0f);
    rc.vocFocus  = safeClamp(rc.vocFocus, 0.0f, 1.0f, 0.65f);
    rc.vocShift  = safeClamp(rc.vocShift, -12.0f, 12.0f, 0.0f);
    rc.vocGrit   = safeClamp(rc.vocGrit, 0.0f, 1.0f, 0.25f);

    // Sanitize Hx64Parameters bounds & enum ranges against corrupted blobs
    auto& p = cap.params;
    p.powerState       = true;
    p.masterBpm        = safeClamp(p.masterBpm, 60.0f, 200.0f, 140.0f);
    p.masterSwing      = safeClamp(p.masterSwing, 0.0f, 0.75f, 0.0f);
    p.scaleType        = static_cast<ScaleType>(std::clamp(static_cast<int>(p.scaleType), 0, kNumScaleTypes - 1));
    p.rootNote         = std::clamp(p.rootNote, 0, 11);
    p.kickDuckAmount   = safeClamp(p.kickDuckAmount, 0.0f, 1.0f, 0.5f);
    p.masterTrimDb     = safeClamp(p.masterTrimDb, -24.0f, 12.0f, 0.0f);
    p.macroWobble      = safeClamp(p.macroWobble, 0.0f, 1.0f, 0.5f);
    p.macroGrime       = safeClamp(p.macroGrime, 0.0f, 1.0f, 0.5f);
    p.macroFormant     = safeClamp(p.macroFormant, 0.0f, 1.0f, 0.5f);
    p.macroModal       = safeClamp(p.macroModal, 0.0f, 1.0f, 0.5f);
    p.bassLevel        = safeClamp(p.bassLevel, 0.0f, 1.0f, 0.85f);
    p.bassVoiceMode    = static_cast<BassVoiceMode>(std::clamp(static_cast<int>(p.bassVoiceMode), 0, kNumBassVoiceModes - 1));
    p.bassChordMode    = static_cast<BassChordMode>(std::clamp(static_cast<int>(p.bassChordMode), 0, kNumBassChordModes - 1));
    p.bassGlideMs      = safeClamp(p.bassGlideMs, 0.0f, 250.0f, 25.0f);
    p.baseSpectrum     = static_cast<BaseSpectrumType>(std::clamp(static_cast<int>(p.baseSpectrum), 0, kNumBaseSpectrumTypes - 1));
    p.subLevel         = safeClamp(p.subLevel, 0.0f, 1.0f, 0.75f);
    p.subOctave        = static_cast<SubOctaveMode>(std::clamp(static_cast<int>(p.subOctave), 0, kNumSubOctaveModes - 1));
    p.framePosition    = safeClamp(p.framePosition, 0.0f, 1.0f, 0.0f);
    p.frameSpeed       = safeClamp(p.frameSpeed, 0.0f, 4.0f, 0.5f);
    p.morphAb          = safeClamp(p.morphAb, 0.0f, 1.0f, 0.0f);
    p.pitchCurveAmt    = safeClamp(p.pitchCurveAmt, 0.0f, 1.0f, 0.0f);
    p.ampCurveAmt      = safeClamp(p.ampCurveAmt, 0.0f, 1.0f, 0.2f);
    p.transientMix     = safeClamp(p.transientMix, 0.0f, 1.0f, 0.35f);
    p.modalWarp        = safeClamp(p.modalWarp, 0.0f, 1.0f, 0.0f);
    p.manifoldType     = static_cast<ManifoldType>(std::clamp(static_cast<int>(p.manifoldType), 0, kNumManifoldTypes - 1));
    p.harmonicStretch  = safeClamp(p.harmonicStretch, 0.5f, 2.0f, 1.0f);
    p.oddEvenTilt      = safeClamp(p.oddEvenTilt, -1.0f, 1.0f, 0.0f);
    p.stereoSpreadMode = static_cast<StereoSpreadMode>(std::clamp(static_cast<int>(p.stereoSpreadMode), 0, kNumStereoSpreadModes - 1));
    p.stereoWidth      = safeClamp(p.stereoWidth, 0.0f, 1.0f, 0.5f);
    p.partialDetune    = safeClamp(p.partialDetune, 0.0f, 50.0f, 0.0f);
    p.specFilterMode   = static_cast<SpectralFilterMode>(std::clamp(static_cast<int>(p.specFilterMode), 0, kNumSpectralFilterModes - 1));
    p.specCutoff       = safeClamp(p.specCutoff, 20.0f, 20000.0f, 1200.0f);
    p.specResonance    = safeClamp(p.specResonance, 0.0f, 0.95f, 0.25f);
    p.formantVowel     = safeClamp(p.formantVowel, 0.0f, 1.0f, 0.0f);
    p.formantShift     = safeClamp(p.formantShift, -12.0f, 12.0f, 0.0f);
    p.spectralFmDepth  = safeClamp(p.spectralFmDepth, 0.0f, 1.0f, 0.0f);
    p.spectralFmRatio  = static_cast<SpectralFmRatio>(std::clamp(static_cast<int>(p.spectralFmRatio), 0, kNumSpectralFmRatios - 1));
    p.spectralBlur     = safeClamp(p.spectralBlur, 0.0f, 1.0f, 0.0f);
    p.wobble1Shape     = static_cast<WobbleShapePreset>(std::clamp(static_cast<int>(p.wobble1Shape), 0, kNumWobbleShapePresets - 1));
    p.wobble1RateDiv   = static_cast<RateDivision>(std::clamp(static_cast<int>(p.wobble1RateDiv), 0, kNumRateDivisions - 1));
    p.wobble1FreeHz    = safeClamp(p.wobble1FreeHz, 0.05f, 40.0f, 2.0f);
    p.wobble1Depth     = safeClamp(p.wobble1Depth, 0.0f, 1.0f, 0.5f);
    p.wobble1Dest      = static_cast<WobbleDest>(std::clamp(static_cast<int>(p.wobble1Dest), 0, kNumWobbleDests - 1));
    p.wobble2Shape     = static_cast<WobbleShapePreset>(std::clamp(static_cast<int>(p.wobble2Shape), 0, kNumWobbleShapePresets - 1));
    p.wobble2RateDiv   = static_cast<RateDivision>(std::clamp(static_cast<int>(p.wobble2RateDiv), 0, kNumRateDivisions - 1));
    p.wobble2Depth     = safeClamp(p.wobble2Depth, 0.0f, 1.0f, 0.0f);
    p.wobble2Dest      = static_cast<WobbleDest>(std::clamp(static_cast<int>(p.wobble2Dest), 0, kNumWobbleDests - 1));
    p.lorenzRate       = safeClamp(p.lorenzRate, 0.05f, 20.0f, 1.2f);
    p.lorenzChaos      = safeClamp(p.lorenzChaos, 0.0f, 1.0f, 0.45f);
    p.lorenzDepth      = safeClamp(p.lorenzDepth, 0.0f, 1.0f, 0.0f);
    p.lorenzDest       = static_cast<LorenzDest>(std::clamp(static_cast<int>(p.lorenzDest), 0, kNumLorenzDests - 1));
    p.bassAttack       = safeClamp(p.bassAttack, 0.001f, 2.0f, 0.005f);
    p.bassDecay        = safeClamp(p.bassDecay, 0.005f, 5.0f, 0.35f);
    p.bassSustain      = safeClamp(p.bassSustain, 0.0f, 1.0f, 0.85f);
    p.bassRelease      = safeClamp(p.bassRelease, 0.005f, 5.0f, 0.12f);
    p.zdfFilterMode    = static_cast<ZdfFilterMode>(std::clamp(static_cast<int>(p.zdfFilterMode), 0, kNumZdfFilterModes - 1));
    p.zdfCutoff        = safeClamp(p.zdfCutoff, 20.0f, 20000.0f, 12000.0f);
    p.zdfResonance     = safeClamp(p.zdfResonance, 0.0f, 0.95f, 0.2f);
    p.grimeMode        = static_cast<GrimeMode>(std::clamp(static_cast<int>(p.grimeMode), 0, kNumGrimeModes - 1));
    p.grimeDrive       = safeClamp(p.grimeDrive, 0.0f, 1.0f, 0.25f);
    p.grimeTone        = safeClamp(p.grimeTone, 0.0f, 1.0f, 0.55f);
    p.ottSmash         = safeClamp(p.ottSmash, 0.0f, 1.0f, 0.3f);
    p.spaceMode        = static_cast<SpaceMode>(std::clamp(static_cast<int>(p.spaceMode), 0, kNumSpaceModes - 1));
    p.chorusMix        = safeClamp(p.chorusMix, 0.0f, 1.0f, 0.2f);
    p.modalMaterial    = static_cast<MaterialType>(std::clamp(static_cast<int>(p.modalMaterial), 0, kNumMaterialTypes - 1));
    for (float& m : p.partialMask) {
        m = safeClamp(m, 0.0f, 1.0f, 1.0f);
    }
}

juce::String compressAndEncodeCapturedPatch(const braun::hx64::CapturedSlotPatch& patch) {
    juce::MemoryBlock compressed;
    {
        juce::MemoryOutputStream memOut(compressed, false);
        juce::GZIPCompressorOutputStream gzip(&memOut, 5);
        SerializedCapturedPatchHeader hdr;
        gzip.write(&hdr, sizeof(hdr));
        gzip.write(&patch, sizeof(patch));
        gzip.flush();
    }
    return juce::Base64::toBase64(compressed.getData(), compressed.getSize());
}

bool decodeAndDecompressCapturedPatch(const juce::String& b64, braun::hx64::CapturedSlotPatch& outPatch) {
    outPatch = braun::hx64::CapturedSlotPatch {};
    if (b64.isEmpty()) {
        return false;
    }

    juce::MemoryOutputStream decoded;
    if (!juce::Base64::convertFromBase64(decoded, b64) || decoded.getDataSize() < 16) {
        return false;
    }

    juce::MemoryInputStream compIn(decoded.getData(), decoded.getDataSize(), false);
    juce::GZIPDecompressorInputStream gunzip(&compIn, false);

    SerializedCapturedPatchHeader hdr {};
    if (gunzip.read(&hdr, sizeof(hdr)) != static_cast<int>(sizeof(hdr))) {
        return false;
    }
    if (hdr.magic != kCapturedPatchBlobMagic
        || hdr.version != kCapturedPatchBlobVersion
        || hdr.payloadSize != sizeof(braun::hx64::CapturedSlotPatch)) {
        return false;
    }

    auto tmp = std::make_unique<braun::hx64::CapturedSlotPatch>();
    if (gunzip.read(tmp.get(), sizeof(*tmp)) != static_cast<int>(sizeof(*tmp))) {
        return false;
    }

    sanitizeCapturedPatch(*tmp);
    outPatch = *tmp;
    return outPatch.active;
}

} // namespace

// ============================================================================
// LoopExportWorker
// ============================================================================
void BRAUN_HX64AudioProcessor::LoopExportWorker::triggerExport(int bars, double sr) {
    {
        const std::lock_guard<std::mutex> lock(mJobMutex);
        mPendingBars = std::clamp(bars, 1, 16);
        mPendingSampleRate = (sr >= 8000.0 && sr <= 384000.0) ? sr : 48000.0;
        mHasJob = true;
    }
    owner.mLoopExportRunning.store(true, std::memory_order_release);
    if (!isThreadRunning()) {
        startThread(juce::Thread::Priority::normal);
    }
    notify();
}

void BRAUN_HX64AudioProcessor::LoopExportWorker::run() {
    while (!threadShouldExit()) {
        int bars = 4;
        double sr = 48000.0;
        bool hasJob = false;
        {
            const std::lock_guard<std::mutex> lock(mJobMutex);
            if (mHasJob) {
                bars = mPendingBars;
                sr = mPendingSampleRate;
                mHasJob = false;
                hasJob = true;
            }
        }

        if (!hasJob) {
            owner.mLoopExportRunning.store(false, std::memory_order_release);
            wait(250);
            continue;
        }

        owner.mLoopExportRunning.store(true, std::memory_order_release);
        std::vector<float> outL;
        std::vector<float> outR;
        owner.hx64Engine.renderLoopOffline(bars, sr, outL, outR);

        if (!threadShouldExit() && !outL.empty() && outL.size() == outR.size()) {
            const auto dir = BRAUN_HX64AudioProcessor::getRecordingsDirectory();
            if (dir.isDirectory() || dir.createDirectory().wasOk()) {
                const int bpmInt = static_cast<int>(std::lround(
                    braun::hx64::safeClamp(owner.hx64Engine.getParameters().masterBpm, 60.0f, 200.0f, 140.0f)));
                const juce::String timestamp = juce::Time::getCurrentTime().formatted("%Y-%m-%d-%H-%M-%S");
                const juce::File wavFile = dir.getNonexistentChildFile(
                    "braun-hx64-loop-" + juce::String(bpmInt) + "bpm-" + timestamp, ".wav");

                if (auto stream = wavFile.createOutputStream()) {
                    juce::WavAudioFormat wavFormat;
                    std::unique_ptr<juce::AudioFormatWriter> writer(
                        wavFormat.createWriterFor(stream.get(), sr, 2, 16, {}, 0));
                    if (writer != nullptr) {
                        stream.release();
                        const int totalSamples = static_cast<int>(outL.size());
                        const float* chans[2] = { outL.data(), outR.data() };
                        if (writer->writeFromFloatArrays(chans, 2, totalSamples)) {
                            const juce::ScopedLock sl(owner.mLoopExportLock);
                            owner.mLastExportedLoopFile = wavFile;
                            owner.mLoopExportDirty.store(true, std::memory_order_release);
                        }
                    }
                }
            }
        }
    }
    owner.mLoopExportRunning.store(false, std::memory_order_release);
}

// ============================================================================
// BRAUN_HX64AudioProcessor Lifecycle
// ============================================================================
BRAUN_HX64AudioProcessor::BRAUN_HX64AudioProcessor()
    : AudioProcessor(BusesProperties()
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "Parameters", braun::hx64::createParameterLayout()),
      hx64EnginePtr(std::make_unique<braun::hx64::Hx64Engine>()),
      hx64Engine(*hx64EnginePtr),
      mLoopExportWorker(*this)
{
    for (auto& ep : mManualSlotEpoch) {
        ep.store(0, std::memory_order_relaxed);
    }
    for (auto& flag : mPendingInitialAutoRoute) {
        flag.store(false, std::memory_order_relaxed);
    }

    atomicPointers.initialize(apvts);
    recorderThread.startThread();

    // Initialize Preset 0 (01 FILTHY WOBBLE SUB) cleanly without starting sequencer automatically
    setCurrentProgram(0);
    hx64Engine.reset();

    // Safe Standalone cold-boot Standby guard: boot silent, wake automatically on Play/Note/Pad
    if (wrapperType == wrapperType_Standalone) {
        setPower(false);
    }

    startTimerHz(30);
}

BRAUN_HX64AudioProcessor::~BRAUN_HX64AudioProcessor()
{
    stopTimer();
    mLoopExportWorker.signalThreadShouldExit();
    mLoopExportWorker.notify();
    if (mLoopExportWorker.isThreadRunning()) {
        mLoopExportWorker.stopThread(4000);
    }
    mSampleLoader.stopLoader();
    stopRecording();
    recorderThread.stopThread(2000);
}

void BRAUN_HX64AudioProcessor::timerCallback()
{
    if (mPendingPowerWakeNotify.exchange(false, std::memory_order_acq_rel)) {
        setPower(true);
    }

    auto setParamRaw = [this](const juce::ParameterID& pid, float rawVal) {
        if (auto* param = apvts.getParameter(pid.getParamID())) {
            param->setValueNotifyingHost(std::clamp(param->convertTo0to1(rawVal), 0.0f, 1.0f));
        }
    };

    // Watch AsyncSampleLoader completions on the message thread:
    // sync cached duration and auto-route newly loaded samples so they play immediately!
    for (int slot = 0; slot < static_cast<int>(braun::hx64::kNumSampleSlots); ++slot) {
        const size_t idx = static_cast<size_t>(slot);
        const uint64_t doneCount = mSampleLoader.getSlotCompletionCount(slot);
        if (doneCount == mLastObservedLoaderCompletions[idx]) {
            continue;
        }
        mLastObservedLoaderCompletions[idx] = doneCount;

        const juce::String loaderErr = mSampleLoader.getSlotLastError(slot);
        const float durSec = mSampleLoader.getSlotDurationSec(slot);
        {
            const std::lock_guard<std::mutex> lock(mSlotMetaMutex);
            if (loaderErr.isNotEmpty()) {
                // Decode failed: restore prior valid slot metadata/source so existing sound stays intact
                if (mSlotRollback[idx].valid) {
                    mSlotFileNames[idx]  = mSlotRollback[idx].fileName;
                    mSlotEditParams[idx] = mSlotRollback[idx].editParams;
                    mSlotSources[idx]    = std::move(mSlotRollback[idx].source);
                }
                mSlotRollback[idx].clear();
            } else {
                if (durSec > 0.0f) {
                    mSlotEditParams[idx].durationSec = durSec;
                }
                mSlotLocalErrors[idx].clear();
                mSlotRollback[idx].clear();
            }
        }

        const bool isInitialLoad = mPendingInitialAutoRoute[idx].exchange(false, std::memory_order_acq_rel);
        const bool slotValid = hx64Engine.getSampleSlot(slot).hasValidData();
        if (slotValid && loaderErr.isEmpty()) {
            if (!isPower()) {
                setPower(true);
            }

            if (isInitialLoad) {
                const bool hasA = hx64Engine.getSampleSlot(0).hasValidData();
                const bool hasB = hx64Engine.getSampleSlot(1).hasValidData();

                if (slot == 0 && !hasB) {
                    setParamRaw(braun::hx64::ParamIDs::baseSpectrum,
                                static_cast<float>(static_cast<int>(braun::hx64::BaseSpectrumType::SampleA)));
                } else if (slot == 1 && !hasA) {
                    setParamRaw(braun::hx64::ParamIDs::baseSpectrum,
                                static_cast<float>(static_cast<int>(braun::hx64::BaseSpectrumType::MorphAB)));
                    setParamRaw(braun::hx64::ParamIDs::morphAb, 1.0f);
                } else if (hasA && hasB) {
                    setParamRaw(braun::hx64::ParamIDs::baseSpectrum,
                                static_cast<float>(static_cast<int>(braun::hx64::BaseSpectrumType::MorphAB)));
                    const float curMorph = (atomicPointers.morphAb != nullptr)
                                               ? atomicPointers.morphAb->load(std::memory_order_relaxed)
                                               : 0.0f;
                    if ((slot == 1 && curMorph < 0.05f) || (slot == 0 && curMorph > 0.95f)) {
                        setParamRaw(braun::hx64::ParamIDs::morphAb, 0.5f);
                    }
                }

                const float curTrans = (atomicPointers.transientMix != nullptr)
                                           ? atomicPointers.transientMix->load(std::memory_order_relaxed)
                                           : 0.0f;
                if (curTrans < 0.25f) {
                    setParamRaw(braun::hx64::ParamIDs::transientMix, 0.45f);
                }

                const float curSpeed = (atomicPointers.frameSpeed != nullptr)
                                           ? atomicPointers.frameSpeed->load(std::memory_order_relaxed)
                                           : 0.0f;
                if (curSpeed < 0.1f) {
                    setParamRaw(braun::hx64::ParamIDs::frameSpeed, 0.85f);
                }

                // Keep uploaded audio in tune without YIN pitch-curve warble unless user raises it
                setParamRaw(braun::hx64::ParamIDs::pitchCurveAmt, 0.0f);
                setParamRaw(braun::hx64::ParamIDs::ampCurveAmt,   0.15f);

                // Default initial sample load to RAW + FX (100% raw playback routed through Wobble/ZDF/Grime/OTT/Space);
                // when both slots A & B are populated and untouched, default to Layer so both sound immediately
                auto rawCfg = hx64Engine.getRawSampleConfigSnapshot();
                if (!mUserTouchedRawConfig.load(std::memory_order_acquire)) {
                    bool rawChanged = false;
                    if (rawCfg.rawBlend < 0.05f) {
                        rawCfg.rawBlend    = 1.0f;
                        rawCfg.fxSend      = 1.0f;
                        rawCfg.loopEnabled = true;
                        rawCfg.loopB       = true;
                        rawChanged = true;
                    }
                    if (hasA && hasB && rawCfg.combineMode == braun::hx64::SampleCombineMode::Crossfade) {
                        rawCfg.combineMode = braun::hx64::SampleCombineMode::Layer;
                        rawChanged = true;
                    }
                    if (rawChanged) {
                        hx64Engine.setRawSampleConfig(rawCfg);
                    }
                }
            }
        }
        mStateSyncEpoch.fetch_add(1, std::memory_order_release);
    }
}

const juce::String BRAUN_HX64AudioProcessor::getName() const { return JucePlugin_Name; }
bool BRAUN_HX64AudioProcessor::acceptsMidi() const           { return true; }
bool BRAUN_HX64AudioProcessor::producesMidi() const          { return false; }
bool BRAUN_HX64AudioProcessor::isMidiEffect() const          { return false; }
double BRAUN_HX64AudioProcessor::getTailLengthSeconds() const { return 6.0; }

int BRAUN_HX64AudioProcessor::getNumPrograms()
{
    return static_cast<int>(braun::hx64::kNumFactoryPresets);
}

int BRAUN_HX64AudioProcessor::getCurrentProgram()
{
    return mCurrentProgram;
}

const juce::String BRAUN_HX64AudioProcessor::getProgramName(int index)
{
    if (index >= 0 && index < static_cast<int>(braun::hx64::kNumFactoryPresets)) {
        return juce::String(braun::hx64::getFactoryPreset(static_cast<size_t>(index)).name);
    }
    return "01 FILTHY WOBBLE SUB";
}

void BRAUN_HX64AudioProcessor::changeProgramName(int, const juce::String&) {}

void BRAUN_HX64AudioProcessor::applyParametersToApvts(const braun::hx64::Hx64Parameters& p,
                                                      bool preserveTransport,
                                                      bool preserveSeqTempo)
{
    auto setFloat = [this](const juce::ParameterID& pid, float val) {
        if (auto* param = apvts.getParameter(pid.getParamID())) {
            param->setValueNotifyingHost(std::clamp(param->convertTo0to1(val), 0.0f, 1.0f));
        }
    };
    auto setChoice = [this](const juce::ParameterID& pid, int idx) {
        if (auto* param = apvts.getParameter(pid.getParamID())) {
            param->setValueNotifyingHost(std::clamp(param->convertTo0to1(static_cast<float>(idx)), 0.0f, 1.0f));
        }
    };
    auto setBool = [this](const juce::ParameterID& pid, bool val) {
        if (auto* param = apvts.getParameter(pid.getParamID())) {
            param->setValueNotifyingHost(val ? 1.0f : 0.0f);
        }
    };

    using namespace braun::hx64;

    // Deck 00
    if (!preserveTransport) {
        setBool(ParamIDs::powerState, p.powerState);
        setBool(ParamIDs::seqPlaying, p.seqPlaying);
    }
    if (!preserveSeqTempo) {
        setFloat(ParamIDs::masterBpm,   p.masterBpm);
        setFloat(ParamIDs::masterSwing, p.masterSwing);
    }
    setChoice(ParamIDs::scaleType,     static_cast<int>(p.scaleType));
    setChoice(ParamIDs::rootNote,      std::clamp(p.rootNote, 0, 11));
    setFloat(ParamIDs::kickDuckAmount, p.kickDuckAmount);
    setFloat(ParamIDs::masterTrimDb,   p.masterTrimDb);
    setBool(ParamIDs::limiterEnable,   p.limiterEnable);

    // Deck 01
    setFloat(ParamIDs::macroWobble,  p.macroWobble);
    setFloat(ParamIDs::macroGrime,   p.macroGrime);
    setFloat(ParamIDs::macroFormant, p.macroFormant);
    setFloat(ParamIDs::macroModal,   p.macroModal);

    // Deck 02
    setFloat(ParamIDs::bassLevel,         p.bassLevel);
    setChoice(ParamIDs::bassVoiceMode,    static_cast<int>(p.bassVoiceMode));
    setChoice(ParamIDs::bassChordMode,    static_cast<int>(p.bassChordMode));
    setFloat(ParamIDs::bassGlideMs,       p.bassGlideMs);
    setChoice(ParamIDs::baseSpectrum,     static_cast<int>(p.baseSpectrum));
    setBool(ParamIDs::subLockEnable,      p.subLockEnable);
    setFloat(ParamIDs::subLevel,          p.subLevel);
    setChoice(ParamIDs::subOctave,        static_cast<int>(p.subOctave));
    setFloat(ParamIDs::framePosition,     p.framePosition);
    setFloat(ParamIDs::frameSpeed,        p.frameSpeed);
    setFloat(ParamIDs::morphAb,           p.morphAb);
    setFloat(ParamIDs::pitchCurveAmt,     p.pitchCurveAmt);
    setFloat(ParamIDs::ampCurveAmt,       p.ampCurveAmt);
    setFloat(ParamIDs::transientMix,      p.transientMix);
    setFloat(ParamIDs::modalWarp,         p.modalWarp);
    setChoice(ParamIDs::manifoldType,     static_cast<int>(p.manifoldType));
    setFloat(ParamIDs::harmonicStretch,   p.harmonicStretch);
    setFloat(ParamIDs::oddEvenTilt,       p.oddEvenTilt);
    setChoice(ParamIDs::stereoSpreadMode, static_cast<int>(p.stereoSpreadMode));
    setFloat(ParamIDs::stereoWidth,       p.stereoWidth);
    setFloat(ParamIDs::partialDetune,     p.partialDetune);

    // Deck 03
    setChoice(ParamIDs::specFilterMode,  static_cast<int>(p.specFilterMode));
    setFloat(ParamIDs::specCutoff,       p.specCutoff);
    setFloat(ParamIDs::specResonance,    p.specResonance);
    setFloat(ParamIDs::formantVowel,     p.formantVowel);
    setFloat(ParamIDs::formantShift,     p.formantShift);
    setFloat(ParamIDs::spectralFmDepth,  p.spectralFmDepth);
    setChoice(ParamIDs::spectralFmRatio, static_cast<int>(p.spectralFmRatio));
    setFloat(ParamIDs::spectralBlur,     p.spectralBlur);

    // Deck 04
    setChoice(ParamIDs::wobble1Shape,   static_cast<int>(p.wobble1Shape));
    setChoice(ParamIDs::wobble1RateDiv, static_cast<int>(p.wobble1RateDiv));
    setFloat(ParamIDs::wobble1FreeHz,   p.wobble1FreeHz);
    setFloat(ParamIDs::wobble1Depth,    p.wobble1Depth);
    setChoice(ParamIDs::wobble1Dest,    static_cast<int>(p.wobble1Dest));
    setChoice(ParamIDs::wobble2Shape,   static_cast<int>(p.wobble2Shape));
    setChoice(ParamIDs::wobble2RateDiv, static_cast<int>(p.wobble2RateDiv));
    setFloat(ParamIDs::wobble2Depth,    p.wobble2Depth);
    setChoice(ParamIDs::wobble2Dest,    static_cast<int>(p.wobble2Dest));
    setFloat(ParamIDs::lorenzRate,      p.lorenzRate);
    setFloat(ParamIDs::lorenzChaos,     p.lorenzChaos);
    setFloat(ParamIDs::lorenzDepth,     p.lorenzDepth);
    setChoice(ParamIDs::lorenzDest,     static_cast<int>(p.lorenzDest));
    setFloat(ParamIDs::bassAttack,      p.bassAttack);
    setFloat(ParamIDs::bassDecay,       p.bassDecay);
    setFloat(ParamIDs::bassSustain,     p.bassSustain);
    setFloat(ParamIDs::bassRelease,     p.bassRelease);

    // Deck 05
    setChoice(ParamIDs::zdfFilterMode, static_cast<int>(p.zdfFilterMode));
    setFloat(ParamIDs::zdfCutoff,      p.zdfCutoff);
    setFloat(ParamIDs::zdfResonance,   p.zdfResonance);
    setChoice(ParamIDs::grimeMode,     static_cast<int>(p.grimeMode));
    setFloat(ParamIDs::grimeDrive,     p.grimeDrive);
    setFloat(ParamIDs::grimeTone,      p.grimeTone);
    setBool(ParamIDs::grimeSubBypass,  p.grimeSubBypass);
    setFloat(ParamIDs::ottSmash,       p.ottSmash);
    setChoice(ParamIDs::spaceMode,     static_cast<int>(p.spaceMode));
    setFloat(ParamIDs::chorusMix,      p.chorusMix);

    // Deck 06
    setFloat(ParamIDs::percMasterLevel, p.percMasterLevel);
    setFloat(ParamIDs::percGrimeDrive,  p.percGrimeDrive);
    setFloat(ParamIDs::percRoomMix,     p.percRoomMix);
    setFloat(ParamIDs::kickPitch,       p.kickPitch);
    setFloat(ParamIDs::kickDecay,       p.kickDecay);
    setFloat(ParamIDs::kickPunch,       p.kickPunch);
    setFloat(ParamIDs::kickLevel,       p.kickLevel);
    setFloat(ParamIDs::snarePitch,      p.snarePitch);
    setFloat(ParamIDs::snareDecay,      p.snareDecay);
    setFloat(ParamIDs::snareSnap,       p.snareSnap);
    setFloat(ParamIDs::snareLevel,      p.snareLevel);
    setFloat(ParamIDs::hatPitch,        p.hatPitch);
    setFloat(ParamIDs::hatDecay,        p.hatDecay);
    setFloat(ParamIDs::hatMetal,        p.hatMetal);
    setFloat(ParamIDs::hatLevel,        p.hatLevel);
    setFloat(ParamIDs::foleyPitch,      p.foleyPitch);
    setFloat(ParamIDs::foleyDecay,      p.foleyDecay);
    setFloat(ParamIDs::foleyModal,      p.foleyModal);
    setFloat(ParamIDs::foleyLevel,      p.foleyLevel);
}

void BRAUN_HX64AudioProcessor::setCurrentProgram(int index)
{
    if (index < 0 || index >= getNumPrograms()) {
        return;
    }

    mCurrentProgram = index;
    const auto& preset = braun::hx64::getFactoryPreset(static_cast<size_t>(index));

    // Release any held notes before changing voice/chord/synth parameters so presets never stick
    // (skip while in Standalone Standby so browsing presets never wakes hasPendingEvents())
    if (isPoweredOn.load(std::memory_order_relaxed)) {
        triggerAllNotesOff();
    }

    // Patches are strictly sound patches: preserve power/play transport, master BPM, master Swing, and sequencer pattern
    applyParametersToApvts(preset.params, true, true);

    auto c1 = braun::hx64::WobbleMseg::makePresetCurve(preset.params.wobble1Shape);
    c1.oneShot = preset.wobble1OneShot;
    hx64Engine.setMsegCurve(0, c1);

    auto c2 = braun::hx64::WobbleMseg::makePresetCurve(preset.params.wobble2Shape);
    c2.oneShot = preset.wobble2OneShot;
    hx64Engine.setMsegCurve(1, c2);

    hx64Engine.setPartialMask(preset.params.partialMask);

    // Reset raw sample config on factory preset load so all 24 synth presets play 100% unaltered
    braun::hx64::RawSampleConfig defaultRawCfg {};
    hx64Engine.setRawSampleConfig(defaultRawCfg);
    mUserTouchedRawConfig.store(false, std::memory_order_release);

    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

void BRAUN_HX64AudioProcessor::resetToCurrentPreset()
{
    setCurrentProgram(std::clamp(mCurrentProgram, 0, getNumPrograms() - 1));
}

void BRAUN_HX64AudioProcessor::resetToBlankInit()
{
    clearSampleSlot(0);
    clearSampleSlot(1);
    if (isPoweredOn.load(std::memory_order_relaxed)) {
        triggerAllNotesOff();
    }
    hx64Engine.clearAllCapturedSlotPatches();
    hx64Engine.clearGroovePattern(1);
    hx64Engine.enqueueSeqLoopBar(false);
    hx64Engine.enqueueSeqSelectBar(0, true);

    const int initIdx = static_cast<int>(braun::hx64::kNumFactoryPresets) - 1;
    mCurrentProgram = initIdx;
    const auto& initPreset = braun::hx64::getFactoryPreset(static_cast<size_t>(initIdx));

    // Reset all sound params + BPM (140) & Swing (0%) while preserving power/play transport state
    applyParametersToApvts(initPreset.params, true, false);

    auto c1 = braun::hx64::WobbleMseg::makePresetCurve(initPreset.params.wobble1Shape);
    c1.oneShot = initPreset.wobble1OneShot;
    hx64Engine.setMsegCurve(0, c1);

    auto c2 = braun::hx64::WobbleMseg::makePresetCurve(initPreset.params.wobble2Shape);
    c2.oneShot = initPreset.wobble2OneShot;
    hx64Engine.setMsegCurve(1, c2);

    hx64Engine.setPartialMask(initPreset.params.partialMask);

    braun::hx64::RawSampleConfig defaultRawCfg {};
    hx64Engine.setRawSampleConfig(defaultRawCfg);
    mUserTouchedRawConfig.store(false, std::memory_order_release);

    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

void BRAUN_HX64AudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    mSustainPedalActive = false;
    mSustainedNotes.fill(false);

    hx64Engine.prepare(sampleRate, samplesPerBlock);
    auto dspParams = atomicPointers.loadSnapshot().toDspParams();
    dspParams.modalMaterial = braun::hx64::getFactoryPreset(static_cast<size_t>(mCurrentProgram)).params.modalMaterial;
    dspParams.powerState = isPoweredOn.load(std::memory_order_relaxed);
    hx64Engine.setParameters(dspParams);
    hx64Engine.reset();

    mPendingEngineReset.store(false, std::memory_order_release);
}

void BRAUN_HX64AudioProcessor::releaseResources()
{
    hx64Engine.reset();
}

void BRAUN_HX64AudioProcessor::reset()
{
    mSustainPedalActive = false;
    mSustainedNotes.fill(false);
    mPendingEngineReset.store(true, std::memory_order_release);
    hx64Engine.reset();
}

bool BRAUN_HX64AudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto& mainOutput = layouts.getMainOutputChannelSet();
    const auto& mainInput  = layouts.getMainInputChannelSet();

    if (mainOutput != juce::AudioChannelSet::stereo()
        && mainOutput != juce::AudioChannelSet::mono()) {
        return false;
    }

    if (!mainInput.isDisabled()) {
        return false;
    }

    return true;
}

void BRAUN_HX64AudioProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                            juce::MidiBuffer& midiMessages)
{
    // Mandatory real-time invariant: hardware FTZ/DAZ activated strictly once per block
    juce::ScopedNoDenormals noDenormals;

    const int numSamples  = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();
    if (numSamples <= 0 || numChannels <= 0) {
        midiMessages.clear();
        return;
    }

    // 1. Edge-triggered sync of APVTS power_state parameter (from host automation or UI)
    if (atomicPointers.powerState != nullptr
        && !mPendingPowerWakeNotify.load(std::memory_order_acquire)) {
        const bool paramPower = (atomicPointers.powerState->load(std::memory_order_relaxed) > 0.5f);
        const bool lastObs    = mLastObservedParamPower.load(std::memory_order_relaxed);
        if (paramPower != lastObs) {
            mLastObservedParamPower.store(paramPower, std::memory_order_relaxed);
            isPoweredOn.store(paramPower, std::memory_order_relaxed);
            if (!paramPower) {
                mPendingEngineReset.store(true, std::memory_order_release);
            }
        }
    }

    if (mPendingEngineReset.exchange(false, std::memory_order_acq_rel)) {
        mSustainPedalActive = false;
        mSustainedNotes.fill(false);
        hx64Engine.reset();
    }

    // 2. Standalone Cold-Boot Standby Guard:
    //    Outputs clean silence when powered down; wakes lock-free on MIDI Note-On,
    //    Sequencer Play, or queued UI keyboard/pad trigger.
    if (!isPoweredOn.load(std::memory_order_relaxed)) {
        bool hasWakeEvent = hx64Engine.hasPendingEvents();
        if (!hasWakeEvent && atomicPointers.seqPlaying != nullptr
            && atomicPointers.seqPlaying->load(std::memory_order_relaxed) > 0.5f) {
            hasWakeEvent = true;
        }
        if (!hasWakeEvent) {
            for (const auto metadata : midiMessages) {
                if (metadata.numBytes >= 3) {
                    const auto* raw = metadata.data;
                    if ((raw[0] & 0xF0u) == 0x90u && (raw[2] & 0x7Fu) > 0u) {
                        hasWakeEvent = true;
                        break;
                    }
                }
            }
        }

        if (hasWakeEvent) {
            isPoweredOn.store(true, std::memory_order_relaxed);
            mPendingPowerWakeNotify.store(true, std::memory_order_release);
        } else {
            buffer.clear();
            midiMessages.clear();
            return;
        }
    }

    // 3. Wait-free APVTS atomic snapshot -> engine parameters (0 heap allocations)
    const auto snapshot = atomicPointers.loadSnapshot();
    auto dspParams = snapshot.toDspParams();
    dspParams.modalMaterial = braun::hx64::getFactoryPreset(static_cast<size_t>(mCurrentProgram)).params.modalMaterial;
    dspParams.powerState = isPoweredOn.load(std::memory_order_relaxed);
    hx64Engine.setParameters(dspParams);
    // Flush queued UI/preset events (e.g. AllNotesOff) & mode switches BEFORE sample-0 incoming DAW MIDI
    hx64Engine.flushPendingEventsAndControl();

    // 4. Extract DAW host transport / BPM / PPQ safely (stack-only std::optional)
    bool   hostPlaying = false;
    double hostPpq     = 0.0;
    double hostBpm     = 0.0;
    if (auto* ph = getPlayHead()) {
        if (const auto pos = ph->getPosition()) {
            hostPlaying = pos->getIsPlaying();
            hostPpq     = pos->getPpqPosition().orFallback(0.0);
            hostBpm     = pos->getBpm().orFallback(0.0);
        }
    }

    const double sr = (getSampleRate() > 1000.0) ? getSampleRate() : 48000.0;
    const double effBpm = (hostPlaying && hostBpm >= 20.0 && hostBpm <= 300.0)
                              ? hostBpm
                              : static_cast<double>(dspParams.masterBpm);
    const double beatsPerSample = effBpm / (60.0 * sr);

    float* outL = buffer.getWritePointer(0);
    float* outR = (numChannels > 1) ? buffer.getWritePointer(1) : nullptr;

    auto renderSlice = [&](int startSample, int sliceLen) noexcept {
        if (sliceLen <= 0) {
            return;
        }
        const double slicePpq = hostPlaying ? (hostPpq + static_cast<double>(startSample) * beatsPerSample) : 0.0;
        if (outR != nullptr) {
            hx64Engine.processBlock(outL + startSample, outR + startSample, sliceLen,
                                    hostPlaying, slicePpq, hostBpm);
        } else {
            // Mono bus fallback: fixed stack chunk rendering -> stereo sum to mono (0 heap allocs)
            constexpr int kMonoChunk = 512;
            float tmpL[kMonoChunk];
            float tmpR[kMonoChunk];
            int done = 0;
            while (done < sliceLen) {
                const int n = std::min(kMonoChunk, sliceLen - done);
                const double subPpq = hostPlaying
                                          ? (slicePpq + static_cast<double>(done) * beatsPerSample)
                                          : 0.0;
                hx64Engine.processBlock(tmpL, tmpR, n, hostPlaying, subPpq, hostBpm);
                for (int i = 0; i < n; ++i) {
                    outL[startSample + done + i] = braun::hx64::flushDenormal(0.5f * (tmpL[i] + tmpR[i]));
                }
                done += n;
            }
        }
    };

    // 5. Sample-accurate MIDI dispatch split cleanly across the audio block
    int cursor = 0;
    for (const auto metadata : midiMessages) {
        const int evPos = std::clamp(metadata.samplePosition, cursor, numSamples);
        if (evPos > cursor) {
            renderSlice(cursor, evPos - cursor);
            cursor = evPos;
        }

        if (metadata.numBytes >= 3) {
            const auto* raw = metadata.data;
            const uint8_t status = raw[0] & 0xF0u;
            const uint8_t data1  = raw[1] & 0x7Fu;
            const uint8_t data2  = raw[2] & 0x7Fu;

            if (status == 0x90u && data2 > 0u) {
                mSustainedNotes[data1] = false;
                hx64Engine.handleNoteOn(static_cast<int>(data1), static_cast<float>(data2) / 127.0f, false);
            } else if (status == 0x80u || (status == 0x90u && data2 == 0u)) {
                if (mSustainPedalActive) {
                    mSustainedNotes[data1] = true;
                } else {
                    hx64Engine.handleNoteOff(static_cast<int>(data1));
                }
            } else if (status == 0xE0u) {
                const int bend14 = static_cast<int>(data1) | (static_cast<int>(data2) << 7);
                const float bendNorm = std::clamp(static_cast<float>(bend14 - 8192) / 8192.0f, -1.0f, 1.0f);
                hx64Engine.handlePitchBend(bendNorm * 2.0f);
            } else if (status == 0xB0u) {
                if (data1 == 64u) {
                    const bool pedalDown = (data2 >= 64u);
                    if (mSustainPedalActive && !pedalDown) {
                        for (size_t n = 0; n < mSustainedNotes.size(); ++n) {
                            if (mSustainedNotes[n]) {
                                mSustainedNotes[n] = false;
                                hx64Engine.handleNoteOff(static_cast<int>(n));
                            }
                        }
                    }
                    mSustainPedalActive = pedalDown;
                } else if (data1 == 120u || data1 == 123u) {
                    mSustainPedalActive = false;
                    mSustainedNotes.fill(false);
                    hx64Engine.handleAllNotesOff();
                    if (data1 == 120u) {
                        hx64Engine.reset();
                    }
                }
            }
        }
    }

    if (cursor < numSamples) {
        renderSlice(cursor, numSamples - cursor);
    }

    // Clear any auxiliary output channels beyond stereo
    for (int ch = 2; ch < numChannels; ++ch) {
        buffer.clear(ch, 0, numSamples);
    }

    // 6. Lock-free Master WAV Recorder write
    if (activeWriter.load(std::memory_order_acquire) != nullptr) {
        activeWriterWorkers.fetch_add(1, std::memory_order_acquire);
        if (auto* writer = activeWriter.load(std::memory_order_acquire)) {
            const float* recChans[2] = { outL, (outR != nullptr) ? outR : outL };
            writer->write(recChans, numSamples);
        }
        activeWriterWorkers.fetch_sub(1, std::memory_order_release);
    }

    midiMessages.clear();
}

// ============================================================================
// Power, Interactive Triggers & UI Mutation / Query API
// ============================================================================
void BRAUN_HX64AudioProcessor::setPower(bool powered) noexcept
{
    const bool prev = isPoweredOn.exchange(powered, std::memory_order_relaxed);
    mLastObservedParamPower.store(powered, std::memory_order_relaxed);
    mPendingPowerWakeNotify.store(false, std::memory_order_release);
    if (!powered && prev) {
        mPendingEngineReset.store(true, std::memory_order_release);
    }
    if (auto* p = apvts.getParameter(braun::hx64::ParamIDs::powerState.getParamID())) {
        if (auto* pBool = dynamic_cast<juce::AudioParameterBool*>(p)) {
            *pBool = powered;
        } else {
            p->setValueNotifyingHost(powered ? 1.0f : 0.0f);
        }
    }
    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

void BRAUN_HX64AudioProcessor::triggerNoteOn(int midi, float vel, bool legatoGlide) noexcept
{
    if (!isPoweredOn.load(std::memory_order_relaxed)) {
        setPower(true);
    }
    (void)hx64Engine.enqueueNoteOn(midi, vel, legatoGlide);
}

void BRAUN_HX64AudioProcessor::triggerNoteOff(int midi) noexcept
{
    (void)hx64Engine.enqueueNoteOff(midi);
}

void BRAUN_HX64AudioProcessor::triggerAllNotesOff() noexcept
{
    (void)hx64Engine.enqueueAllNotesOff();
}

void BRAUN_HX64AudioProcessor::triggerPercLane(int lane,
                                               float vel,
                                               float pitchLock,
                                               float timbreLock,
                                               float morphLock) noexcept
{
    if (!isPoweredOn.load(std::memory_order_relaxed)) {
        setPower(true);
    }
    (void)hx64Engine.enqueuePercTrigger(lane, vel, pitchLock, timbreLock, morphLock);
}

void BRAUN_HX64AudioProcessor::switchWobbleRate(int wobbleIdx, int rateDiv)
{
    const int idx = (wobbleIdx == 1) ? 1 : 0;
    const int clampedDiv = std::clamp(rateDiv, 0, braun::hx64::kNumRateDivisions - 1);
    const auto divEnum = static_cast<braun::hx64::RateDivision>(clampedDiv);

    (void)hx64Engine.enqueueWobbleRateSwitch(idx, divEnum);

    const auto& pid = (idx == 0) ? braun::hx64::ParamIDs::wobble1RateDiv
                                 : braun::hx64::ParamIDs::wobble2RateDiv;
    if (auto* param = apvts.getParameter(pid.getParamID())) {
        param->setValueNotifyingHost(
            std::clamp(param->convertTo0to1(static_cast<float>(clampedDiv)), 0.0f, 1.0f));
    }
    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

void BRAUN_HX64AudioProcessor::setMsegCurve(int wobbleIdx, const braun::hx64::MsegCurveData& curve)
{
    hx64Engine.setMsegCurve(wobbleIdx, curve);
    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

braun::hx64::MsegCurveData BRAUN_HX64AudioProcessor::getMsegCurve(int wobbleIdx) const noexcept
{
    return hx64Engine.getMsegCurveSnapshot(wobbleIdx);
}

void BRAUN_HX64AudioProcessor::setPartialMask(const std::array<float, braun::hx64::kNumBassPartials>& mask)
{
    hx64Engine.setPartialMask(mask);
    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

std::array<float, braun::hx64::kNumBassPartials> BRAUN_HX64AudioProcessor::getPartialMask() const noexcept
{
    return hx64Engine.getPartialMaskSnapshot();
}

void BRAUN_HX64AudioProcessor::setGroovePattern(const braun::hx64::GroovePattern& pattern)
{
    hx64Engine.setGroovePattern(pattern);
    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

braun::hx64::GroovePattern BRAUN_HX64AudioProcessor::getGroovePattern() const noexcept
{
    return hx64Engine.getGroovePatternSnapshot();
}

void BRAUN_HX64AudioProcessor::updatePercStep(int lane, int step, const braun::hx64::PercStep& stepData)
{
    if (lane < 0 || lane >= static_cast<int>(braun::hx64::kNumPercLanes)
        || step < 0 || step >= static_cast<int>(braun::hx64::kNumSeqSteps)) {
        return;
    }
    auto pat = std::make_unique<braun::hx64::GroovePattern>();
    hx64Engine.copyGroovePatternSnapshot(*pat);
    pat->percLanes[static_cast<size_t>(lane)][static_cast<size_t>(step)] = stepData;
    hx64Engine.setGroovePattern(*pat);
}

void BRAUN_HX64AudioProcessor::updateBassStep(int step, const braun::hx64::BassStep& stepData, int bassSlot)
{
    if (step < 0 || step >= static_cast<int>(braun::hx64::kNumSeqSteps)) {
        return;
    }
    const size_t slotIdx = static_cast<size_t>(std::clamp(bassSlot, 0, static_cast<int>(braun::hx64::kNumBassSlots) - 1));
    auto pat = std::make_unique<braun::hx64::GroovePattern>();
    hx64Engine.copyGroovePatternSnapshot(*pat);
    pat->bassSlots[slotIdx][static_cast<size_t>(step)] = stepData;
    hx64Engine.setGroovePattern(*pat);
}

void BRAUN_HX64AudioProcessor::updateBassSlotTone(int slot, const braun::hx64::BassSlotTone& tone)
{
    const size_t slotIdx = static_cast<size_t>(std::clamp(slot, 0, static_cast<int>(braun::hx64::kNumBassSlots) - 1));
    braun::hx64::BassSlotTone clean {};
    clean.enabled          = tone.enabled;
    clean.solo             = tone.solo;
    clean.spectrumOverride = std::clamp(tone.spectrumOverride, -1, 8);
    clean.transposeSemi    = std::clamp(tone.transposeSemi, -24, 24);
    clean.level            = braun::hx64::safeClamp(tone.level, 0.0f, 1.5f, 1.0f);
    clean.pan              = braun::hx64::safeClamp(tone.pan, -1.0f, 1.0f, 0.0f);
    clean.cutoffOffsetOct  = braun::hx64::safeClamp(tone.cutoffOffsetOct, -4.0f, 4.0f, 0.0f);
    clean.resOffset        = braun::hx64::safeClamp(tone.resOffset, -0.5f, 0.5f, 0.0f);
    clean.decayScale       = braun::hx64::safeClamp(tone.decayScale, 0.15f, 3.0f, 1.0f);
    clean.subBlend         = braun::hx64::safeClamp(tone.subBlend, 0.0f, 1.0f, 1.0f);
    clean.fmOffset         = braun::hx64::safeClamp(tone.fmOffset, 0.0f, 1.0f, 0.0f);
    clean.modalOffset      = braun::hx64::safeClamp(tone.modalOffset, 0.0f, 1.0f, 0.0f);

    auto pat = std::make_unique<braun::hx64::GroovePattern>();
    hx64Engine.copyGroovePatternSnapshot(*pat);
    pat->bassTones[slotIdx] = clean;
    hx64Engine.setGroovePattern(*pat);
    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

void BRAUN_HX64AudioProcessor::captureCurrentPatchToBassSlot(int slot)
{
    const int clampedSlot = std::clamp(slot, 0, static_cast<int>(braun::hx64::kNumBassSlots) - 1);
    const size_t slotIdx  = static_cast<size_t>(clampedSlot);

    auto cap = std::make_unique<braun::hx64::CapturedSlotPatch>();
    cap->active = true;
    const int progIdx = std::clamp(mCurrentProgram, 0, getNumPrograms() - 1);
    copyUtf8FixedName(cap->name, getProgramName(progIdx));

    cap->params = atomicPointers.loadSnapshot().toDspParams();
    cap->params.modalMaterial = braun::hx64::getFactoryPreset(static_cast<size_t>(progIdx)).params.modalMaterial;
    cap->params.partialMask   = hx64Engine.getPartialMaskSnapshot();
    cap->params.powerState    = true;
    cap->rawCfg   = hx64Engine.getRawSampleConfigSnapshot();
    cap->msegs[0] = hx64Engine.getMsegCurveSnapshot(0);
    cap->msegs[1] = hx64Engine.getMsegCurveSnapshot(1);

    hx64Engine.setCapturedSlotPatch(clampedSlot, *cap);

    // Neutralize bassTones[slot] to exact FOLLOW PATCH (preserving enabled & solo)
    // so the captured slot matches the keyboard sound 1:1
    auto pat = std::make_unique<braun::hx64::GroovePattern>();
    hx64Engine.copyGroovePatternSnapshot(*pat);
    auto& tone = pat->bassTones[slotIdx];
    const bool prevEnabled = tone.enabled;
    const bool prevSolo    = tone.solo;
    tone = braun::hx64::BassSlotTone {};
    tone.enabled = prevEnabled;
    tone.solo    = prevSolo;
    hx64Engine.setGroovePattern(*pat);

    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

void BRAUN_HX64AudioProcessor::clearCapturedBassSlotToFollowLive(int slot)
{
    const int clampedSlot = std::clamp(slot, 0, static_cast<int>(braun::hx64::kNumBassSlots) - 1);
    const size_t slotIdx  = static_cast<size_t>(clampedSlot);

    hx64Engine.clearCapturedSlotPatch(clampedSlot);

    auto pat = std::make_unique<braun::hx64::GroovePattern>();
    hx64Engine.copyGroovePatternSnapshot(*pat);
    auto& tone = pat->bassTones[slotIdx];
    const bool prevEnabled = tone.enabled;
    const bool prevSolo    = tone.solo;
    tone = braun::hx64::BassSlotTone {};
    tone.enabled = prevEnabled;
    tone.solo    = prevSolo;
    hx64Engine.setGroovePattern(*pat);

    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

void BRAUN_HX64AudioProcessor::updateSeqStep(bool isBass,
                                             int lane,
                                             int step,
                                             bool active,
                                             float velocity,
                                             int midiNote,
                                             bool glide,
                                             bool accent,
                                             int rateLock,
                                             float pitchLockSemi,
                                             float timbreLock,
                                             float microTiming,
                                             float probability,
                                             bool tie)
{
    if (step < 0 || step >= static_cast<int>(braun::hx64::kNumSeqSteps)) {
        return;
    }
    auto pat = std::make_unique<braun::hx64::GroovePattern>();
    hx64Engine.copyGroovePatternSnapshot(*pat);
    if (isBass) {
        const size_t slotIdx = static_cast<size_t>(std::clamp(lane, 0, static_cast<int>(braun::hx64::kNumBassSlots) - 1));
        auto& bs = pat->bassSlots[slotIdx][static_cast<size_t>(step)];
        bs.gate = active;
        bs.midiNote = std::clamp(midiNote, 12, 108);
        bs.velocity = braun::hx64::safeClamp(velocity, 0.0f, 1.0f, 0.9f);
        bs.slide = glide;
        bs.accent = accent;
        bs.wobbleRateLock = (rateLock >= 0 && rateLock < braun::hx64::kNumRateDivisions) ? rateLock : -1;
        bs.tie = tie;
    } else if (lane >= 0 && lane < static_cast<int>(braun::hx64::kNumPercLanes)) {
        auto& ps = pat->percLanes[static_cast<size_t>(lane)][static_cast<size_t>(step)];
        ps.active = active;
        ps.velocity = braun::hx64::safeClamp(velocity, 0.0f, 1.0f, 0.85f);
        ps.pitchLockSemi = braun::hx64::safeClamp(pitchLockSemi, -24.0f, 24.0f, 0.0f);
        ps.timbreLock = braun::hx64::safeClamp(timbreLock, -1.0f, 1.0f, 0.0f);
        ps.microTiming = braun::hx64::safeClamp(microTiming, -0.25f, 0.25f, 0.0f);
        ps.probability = braun::hx64::safeClamp(probability, 0.0f, 1.0f, 1.0f);
    }
    hx64Engine.setGroovePattern(*pat);
}

void BRAUN_HX64AudioProcessor::executeSeqCommand(const juce::String& action,
                                                 int patternIdx,
                                                 int lane,
                                                 int pulses,
                                                 int steps,
                                                 int rotation)
{
    const juce::String cmd = action.trim().toLowerCase();
    auto loadHeapPattern = [this]() {
        auto p = std::make_unique<braun::hx64::GroovePattern>();
        hx64Engine.copyGroovePatternSnapshot(*p);
        return p;
    };

    if (cmd == "clear" || cmd == "reset") {
        hx64Engine.clearGroovePattern(1);
        hx64Engine.enqueueSeqLoopBar(false);
        hx64Engine.enqueueSeqSelectBar(0, true);
    } else if (cmd == "selectbar") {
        auto pat = loadHeapPattern();
        const int maxBar = std::max(0, std::clamp(pat->numBars, 1, static_cast<int>(braun::hx64::kMaxSeqBars)) - 1);
        hx64Engine.enqueueSeqSelectBar(std::clamp(lane, 0, maxBar), true);
    } else if (cmd == "loopbar") {
        const bool enabled = (pulses != 0);
        hx64Engine.enqueueSeqLoopBar(enabled);
    } else if (cmd == "clearslot") {
        auto pat = loadHeapPattern();
        const size_t slotIdx = static_cast<size_t>(std::clamp(lane, 0, static_cast<int>(braun::hx64::kNumBassSlots) - 1));
        for (size_t s = 0; s < braun::hx64::kNumSeqSteps; ++s) {
            pat->bassSlots[slotIdx][s] = braun::hx64::BassStep {};
        }
        hx64Engine.setGroovePattern(*pat);
    } else if (cmd == "euclidean") {
        auto pat = loadHeapPattern();
        const int clampedLane = std::clamp(lane, 0, static_cast<int>(braun::hx64::kNumPercLanes) - 1);
        const int clampedSteps = std::clamp(steps, 1, static_cast<int>(braun::hx64::kNumSeqSteps));
        pat->percLaneLength[static_cast<size_t>(clampedLane)] = clampedSteps;
        braun::hx64::GrooveSequencer::fillEuclidean(*pat, clampedLane, pulses, clampedSteps, rotation);
        hx64Engine.setGroovePattern(*pat);
    } else if (cmd == "lanelength" || cmd == "setlanelength") {
        auto pat = loadHeapPattern();
        const int clampedLen = std::clamp(steps, 1, static_cast<int>(braun::hx64::kNumSeqSteps));
        if (lane < 0) {
            const size_t slotIdx = static_cast<size_t>(
                std::clamp((-lane) - 1, 0, static_cast<int>(braun::hx64::kNumBassSlots) - 1));
            pat->bassSlotLength[slotIdx] = clampedLen;
        } else if (lane < static_cast<int>(braun::hx64::kNumPercLanes)) {
            pat->percLaneLength[static_cast<size_t>(lane)] = clampedLen;
        }
        hx64Engine.setGroovePattern(*pat);
    } else if (cmd == "basslength") {
        auto pat = loadHeapPattern();
        const size_t slotIdx = static_cast<size_t>(std::clamp(lane, 0, static_cast<int>(braun::hx64::kNumBassSlots) - 1));
        pat->bassSlotLength[slotIdx] = std::clamp(steps, 1, static_cast<int>(braun::hx64::kNumSeqSteps));
        hx64Engine.setGroovePattern(*pat);
    } else if (cmd == "setbars") {
        auto pat = loadHeapPattern();
        const int oldLen = std::clamp(pat->lengthSteps, 1, static_cast<int>(braun::hx64::kNumSeqSteps));
        const int newBars = std::clamp(patternIdx, 1, static_cast<int>(braun::hx64::kMaxSeqBars));
        const int newLen = newBars * static_cast<int>(braun::hx64::kStepsPerBar);
        pat->numBars = newBars;
        pat->lengthSteps = newLen;
        for (size_t bs = 0; bs < braun::hx64::kNumBassSlots; ++bs) {
            if (pat->bassSlotLength[bs] == oldLen || pat->bassSlotLength[bs] > newLen) {
                pat->bassSlotLength[bs] = newLen;
            }
        }
        for (size_t l = 0; l < braun::hx64::kNumPercLanes; ++l) {
            if (pat->percLaneLength[l] == oldLen || pat->percLaneLength[l] > newLen) {
                pat->percLaneLength[l] = newLen;
            }
        }
        hx64Engine.setGroovePattern(*pat);
    } else if (cmd == "dupbars") {
        auto pat = loadHeapPattern();
        const int oldBars = std::clamp(pat->numBars, 1, static_cast<int>(braun::hx64::kMaxSeqBars));
        const int oldLen = std::clamp(pat->lengthSteps, static_cast<int>(braun::hx64::kStepsPerBar),
                                      static_cast<int>(braun::hx64::kNumSeqSteps));
        const int newBars = std::min(oldBars * 2, static_cast<int>(braun::hx64::kMaxSeqBars));
        const int srcSteps = oldBars * static_cast<int>(braun::hx64::kStepsPerBar);
        const int newLen = newBars * static_cast<int>(braun::hx64::kStepsPerBar);
        if (newBars > oldBars) {
            const int copyCount = std::min(srcSteps, newLen - srcSteps);
            for (int i = 0; i < copyCount; ++i) {
                const size_t srcIdx = static_cast<size_t>(i);
                const size_t dstIdx = static_cast<size_t>(srcSteps + i);
                for (size_t bs = 0; bs < braun::hx64::kNumBassSlots; ++bs) {
                    pat->bassSlots[bs][dstIdx] = pat->bassSlots[bs][srcIdx];
                }
                for (size_t l = 0; l < braun::hx64::kNumPercLanes; ++l) {
                    pat->percLanes[l][dstIdx] = pat->percLanes[l][srcIdx];
                }
            }
            for (size_t bs = 0; bs < braun::hx64::kNumBassSlots; ++bs) {
                if (pat->bassSlotLength[bs] == oldLen || pat->bassSlotLength[bs] == srcSteps) {
                    pat->bassSlotLength[bs] = newLen;
                }
            }
            for (size_t l = 0; l < braun::hx64::kNumPercLanes; ++l) {
                if (pat->percLaneLength[l] == oldLen || pat->percLaneLength[l] == srcSteps) {
                    pat->percLaneLength[l] = newLen;
                }
            }
            pat->numBars = newBars;
            pat->lengthSteps = newLen;
            hx64Engine.setGroovePattern(*pat);
        }
    } else if (cmd == "copybar") {
        auto pat = loadHeapPattern();
        const int maxBars = static_cast<int>(braun::hx64::kMaxSeqBars);
        const int curBars = std::clamp(pat->numBars, 1, maxBars);
        const int oldLen  = curBars * static_cast<int>(braun::hx64::kStepsPerBar);
        const int prevLen = std::clamp(pat->lengthSteps,
                                       static_cast<int>(braun::hx64::kStepsPerBar),
                                       static_cast<int>(braun::hx64::kNumSeqSteps));
        const int srcBar  = std::clamp(lane, 0, curBars - 1);
        const int dstBar  = steps;

        // Guard against wrapping final bar onto Bar 0 at max length or out-of-range destination
        if ((srcBar >= maxBars - 1 && dstBar == 0) || dstBar < 0 || dstBar >= maxBars) {
            // Safe no-op
        } else if (dstBar == curBars && curBars < maxBars) {
            const int newBars = curBars + 1;
            const int newLen  = newBars * static_cast<int>(braun::hx64::kStepsPerBar);
            pat->numBars      = newBars;
            pat->lengthSteps  = newLen;
            for (size_t bs = 0; bs < braun::hx64::kNumBassSlots; ++bs) {
                if (pat->bassSlotLength[bs] == oldLen || pat->bassSlotLength[bs] == prevLen) {
                    pat->bassSlotLength[bs] = newLen;
                }
            }
            for (size_t l = 0; l < braun::hx64::kNumPercLanes; ++l) {
                if (pat->percLaneLength[l] == oldLen || pat->percLaneLength[l] == prevLen) {
                    pat->percLaneLength[l] = newLen;
                }
            }
            const size_t srcBase = static_cast<size_t>(srcBar) * braun::hx64::kStepsPerBar;
            const size_t dstBase = static_cast<size_t>(dstBar) * braun::hx64::kStepsPerBar;
            for (size_t i = 0; i < braun::hx64::kStepsPerBar; ++i) {
                for (size_t bs = 0; bs < braun::hx64::kNumBassSlots; ++bs) {
                    pat->bassSlots[bs][dstBase + i] = pat->bassSlots[bs][srcBase + i];
                }
                for (size_t l = 0; l < braun::hx64::kNumPercLanes; ++l) {
                    pat->percLanes[l][dstBase + i] = pat->percLanes[l][srcBase + i];
                }
            }
            hx64Engine.setGroovePattern(*pat);
            hx64Engine.enqueueSeqSelectBar(dstBar, false);
        } else if (dstBar < curBars && srcBar != dstBar) {
            const size_t srcBase = static_cast<size_t>(srcBar) * braun::hx64::kStepsPerBar;
            const size_t dstBase = static_cast<size_t>(dstBar) * braun::hx64::kStepsPerBar;
            for (size_t i = 0; i < braun::hx64::kStepsPerBar; ++i) {
                for (size_t bs = 0; bs < braun::hx64::kNumBassSlots; ++bs) {
                    pat->bassSlots[bs][dstBase + i] = pat->bassSlots[bs][srcBase + i];
                }
                for (size_t l = 0; l < braun::hx64::kNumPercLanes; ++l) {
                    pat->percLanes[l][dstBase + i] = pat->percLanes[l][srcBase + i];
                }
            }
            hx64Engine.setGroovePattern(*pat);
            hx64Engine.enqueueSeqSelectBar(dstBar, false);
        }
    } else if (cmd == "clearbar") {
        auto pat = loadHeapPattern();
        const int barIdx = std::clamp(lane, 0, static_cast<int>(braun::hx64::kMaxSeqBars) - 1);
        const size_t base = static_cast<size_t>(barIdx) * braun::hx64::kStepsPerBar;
        for (size_t i = 0; i < braun::hx64::kStepsPerBar; ++i) {
            for (size_t bs = 0; bs < braun::hx64::kNumBassSlots; ++bs) {
                pat->bassSlots[bs][base + i] = braun::hx64::BassStep {};
            }
            for (size_t l = 0; l < braun::hx64::kNumPercLanes; ++l) {
                pat->percLanes[l][base + i] = braun::hx64::PercStep {};
            }
        }
        hx64Engine.setGroovePattern(*pat);
    } else if (cmd == "deletebar" || cmd == "delbar" || cmd == "removebar") {
        auto pat = loadHeapPattern();
        const int curBars = std::clamp(pat->numBars, 1, static_cast<int>(braun::hx64::kMaxSeqBars));
        const int barIdx = std::clamp(lane, 0, curBars - 1);
        if (curBars > 1) {
            const int oldLen = curBars * static_cast<int>(braun::hx64::kStepsPerBar);
            const int newBars = curBars - 1;
            const int newLen = newBars * static_cast<int>(braun::hx64::kStepsPerBar);
            const int startStep = barIdx * static_cast<int>(braun::hx64::kStepsPerBar);

            for (int s = startStep; s < newLen; ++s) {
                const size_t dst = static_cast<size_t>(s);
                const size_t src = static_cast<size_t>(s + static_cast<int>(braun::hx64::kStepsPerBar));
                for (size_t bs = 0; bs < braun::hx64::kNumBassSlots; ++bs) {
                    pat->bassSlots[bs][dst] = pat->bassSlots[bs][src];
                }
                for (size_t l = 0; l < braun::hx64::kNumPercLanes; ++l) {
                    pat->percLanes[l][dst] = pat->percLanes[l][src];
                }
            }
            for (int s = newLen; s < oldLen; ++s) {
                const size_t idx = static_cast<size_t>(s);
                for (size_t bs = 0; bs < braun::hx64::kNumBassSlots; ++bs) {
                    pat->bassSlots[bs][idx] = braun::hx64::BassStep {};
                }
                for (size_t l = 0; l < braun::hx64::kNumPercLanes; ++l) {
                    pat->percLanes[l][idx] = braun::hx64::PercStep {};
                }
            }

            // Guard against orphan held-note ties at the deleted bar stitch boundary across all 4 bass slots
            if (startStep < newLen) {
                for (size_t bs = 0; bs < braun::hx64::kNumBassSlots; ++bs) {
                    auto& slotSteps = pat->bassSlots[bs];
                    const bool prevActive = (startStep > 0)
                                            && (slotSteps[static_cast<size_t>(startStep - 1)].gate
                                                || slotSteps[static_cast<size_t>(startStep - 1)].tie);
                    if (!prevActive) {
                        slotSteps[static_cast<size_t>(startStep)].tie = false;
                        for (int s = startStep + 1;
                             s < newLen && !slotSteps[static_cast<size_t>(s)].gate
                                 && slotSteps[static_cast<size_t>(s)].tie;
                             ++s) {
                            slotSteps[static_cast<size_t>(s)].tie = false;
                        }
                    }
                }
            }

            pat->numBars = newBars;
            pat->lengthSteps = newLen;
            for (size_t bs = 0; bs < braun::hx64::kNumBassSlots; ++bs) {
                if (pat->bassSlotLength[bs] == oldLen) {
                    pat->bassSlotLength[bs] = newLen;
                } else {
                    pat->bassSlotLength[bs] = std::clamp(pat->bassSlotLength[bs], 1, newLen);
                }
            }
            for (size_t l = 0; l < braun::hx64::kNumPercLanes; ++l) {
                if (pat->percLaneLength[l] == oldLen) {
                    pat->percLaneLength[l] = newLen;
                } else {
                    pat->percLaneLength[l] = std::clamp(pat->percLaneLength[l], 1, newLen);
                }
            }
        } else {
            // Never drop below 1 bar: safely clear Bar 0's 16 steps across all lanes & bass slots
            for (size_t i = 0; i < braun::hx64::kStepsPerBar; ++i) {
                for (size_t bs = 0; bs < braun::hx64::kNumBassSlots; ++bs) {
                    pat->bassSlots[bs][i] = braun::hx64::BassStep {};
                }
                for (size_t l = 0; l < braun::hx64::kNumPercLanes; ++l) {
                    pat->percLanes[l][i] = braun::hx64::PercStep {};
                }
            }
        }
        hx64Engine.setGroovePattern(*pat);
    }
    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

// ============================================================================
// Sample Analyzer Bridge
// ============================================================================
bool BRAUN_HX64AudioProcessor::requestSampleLoadFromFile(int slot,
                                                         const juce::File& file,
                                                         bool modalMode)
{
    const int idx = (slot == 1) ? 1 : 0;
    const size_t uIdx = static_cast<size_t>(idx);
    if (!file.existsAsFile()) {
        {
            const std::lock_guard<std::mutex> lock(mSlotMetaMutex);
            mSlotLocalErrors[uIdx] = "Audio file not found";
        }
        mManualSlotEpoch[uIdx].fetch_add(1, std::memory_order_release);
        return false;
    }

    SampleSlotEditParams edit {};
    edit.modalMode   = modalMode;
    edit.transientMs = 25.0f;
    edit.trimStart   = 0.0f;
    edit.trimEnd     = 1.0f;
    edit.durationSec = 0.0f;

    {
        const std::lock_guard<std::mutex> lock(mSlotMetaMutex);
        if (hx64Engine.getSampleSlot(idx).hasValidData()) {
            mSlotRollback[uIdx].valid      = true;
            mSlotRollback[uIdx].fileName   = mSlotFileNames[uIdx];
            mSlotRollback[uIdx].editParams = mSlotEditParams[uIdx];
            mSlotRollback[uIdx].source     = std::move(mSlotSources[uIdx]);
        } else {
            mSlotRollback[uIdx].clear();
        }
        mSlotFileNames[uIdx]   = file.getFileName();
        mSlotLocalErrors[uIdx].clear();
        mSlotEditParams[uIdx]  = edit;
        mSlotSources[uIdx].clear();
        mSlotSources[uIdx].hasFile  = true;
        mSlotSources[uIdx].file     = file;
        mSlotSources[uIdx].nameHint = file.getFileNameWithoutExtension();
    }
    mPendingInitialAutoRoute[uIdx].store(true, std::memory_order_release);
    return mSampleLoader.enqueueFile(
        idx, &hx64Engine.getSampleSlot(idx), file, modalMode,
        edit.transientMs, edit.trimStart, edit.trimEnd, &hx64Engine.getRawSampleSlot(idx));
}

bool BRAUN_HX64AudioProcessor::requestSampleLoadFromBase64(int slot,
                                                           const juce::String& fileName,
                                                           const juce::String& base64,
                                                           bool modalMode)
{
    const int idx = (slot == 1) ? 1 : 0;
    const size_t uIdx = static_cast<size_t>(idx);
    if (base64.isEmpty()) {
        {
            const std::lock_guard<std::mutex> lock(mSlotMetaMutex);
            mSlotLocalErrors[uIdx] = "Empty audio upload payload";
        }
        mManualSlotEpoch[uIdx].fetch_add(1, std::memory_order_release);
        return false;
    }

    juce::String cleanB64 = base64.trim();
    const int commaPos = cleanB64.indexOf(",");
    if (commaPos >= 0 && cleanB64.substring(0, commaPos).containsIgnoreCase("base64")) {
        cleanB64 = cleanB64.substring(commaPos + 1);
    }

    juce::MemoryOutputStream decoded;
    if (!juce::Base64::convertFromBase64(decoded, cleanB64) || decoded.getDataSize() < 16) {
        {
            const std::lock_guard<std::mutex> lock(mSlotMetaMutex);
            mSlotLocalErrors[uIdx] = "Unsupported or empty audio file (use WAV/FLAC/MP3/AIFF/OGG)";
        }
        mManualSlotEpoch[uIdx].fetch_add(1, std::memory_order_release);
        return false;
    }

    const juce::String label = fileName.isNotEmpty() ? fileName : ("Slot " + juce::String(idx == 0 ? "A" : "B"));
    SampleSlotEditParams edit {};
    edit.modalMode   = modalMode;
    edit.transientMs = 25.0f;
    edit.trimStart   = 0.0f;
    edit.trimEnd     = 1.0f;
    edit.durationSec = 0.0f;

    {
        const std::lock_guard<std::mutex> lock(mSlotMetaMutex);
        if (hx64Engine.getSampleSlot(idx).hasValidData()) {
            mSlotRollback[uIdx].valid      = true;
            mSlotRollback[uIdx].fileName   = mSlotFileNames[uIdx];
            mSlotRollback[uIdx].editParams = mSlotEditParams[uIdx];
            mSlotRollback[uIdx].source     = std::move(mSlotSources[uIdx]);
        } else {
            mSlotRollback[uIdx].clear();
        }
        mSlotFileNames[uIdx]   = label;
        mSlotLocalErrors[uIdx].clear();
        mSlotEditParams[uIdx]  = edit;
        mSlotSources[uIdx].clear();
        mSlotSources[uIdx].nameHint = label;
        if (decoded.getDataSize() <= kMaxCachedSampleBytes) {
            const auto* bytes = static_cast<const uint8_t*>(decoded.getData());
            mSlotSources[uIdx].memoryBytes.assign(bytes, bytes + decoded.getDataSize());
            mSlotSources[uIdx].hasMemory = true;
        }
    }
    mPendingInitialAutoRoute[uIdx].store(true, std::memory_order_release);
    return mSampleLoader.enqueueMemory(
        idx, &hx64Engine.getSampleSlot(idx),
        decoded.getData(), decoded.getDataSize(), label,
        modalMode, edit.transientMs, edit.trimStart, edit.trimEnd,
        &hx64Engine.getRawSampleSlot(idx));
}

bool BRAUN_HX64AudioProcessor::reanalyzeSampleSlot(int slot,
                                                   bool modalMode,
                                                   float transientMs,
                                                   float trimStart,
                                                   float trimEnd)
{
    const int idx = (slot == 1) ? 1 : 0;
    const size_t uIdx = static_cast<size_t>(idx);

    const float clampedTrans = braun::hx64::safeClamp(transientMs, 5.0f, 80.0f, 25.0f);
    float clampedStart = braun::hx64::safeClamp(trimStart, 0.0f, 0.99f, 0.0f);
    float clampedEnd   = braun::hx64::safeClamp(trimEnd, 0.01f, 1.0f, 1.0f);
    if (clampedEnd <= clampedStart + 0.005f) {
        clampedEnd = std::min(1.0f, clampedStart + 0.01f);
        if (clampedStart >= clampedEnd) {
            clampedStart = std::max(0.0f, clampedEnd - 0.01f);
        }
    }

    bool useFile = false;
    juce::File cachedFile;
    bool useMemory = false;
    std::vector<uint8_t> cachedBytes;
    juce::String cachedName;

    {
        const std::lock_guard<std::mutex> lock(mSlotMetaMutex);
        mSlotEditParams[uIdx].modalMode   = modalMode;
        mSlotEditParams[uIdx].transientMs = clampedTrans;
        mSlotEditParams[uIdx].trimStart   = clampedStart;
        mSlotEditParams[uIdx].trimEnd     = clampedEnd;
        mSlotLocalErrors[uIdx].clear();

        if (mSlotSources[uIdx].hasFile && mSlotSources[uIdx].file.existsAsFile()) {
            useFile    = true;
            cachedFile = mSlotSources[uIdx].file;
        } else if (mSlotSources[uIdx].hasMemory && !mSlotSources[uIdx].memoryBytes.empty()) {
            useMemory   = true;
            cachedBytes = mSlotSources[uIdx].memoryBytes;
            cachedName  = mSlotSources[uIdx].nameHint;
        }
    }

    mPendingInitialAutoRoute[uIdx].store(false, std::memory_order_release);

    if (useFile) {
        return mSampleLoader.enqueueFile(
            idx, &hx64Engine.getSampleSlot(idx), cachedFile,
            modalMode, clampedTrans, clampedStart, clampedEnd,
            &hx64Engine.getRawSampleSlot(idx));
    }
    if (useMemory) {
        return mSampleLoader.enqueueMemory(
            idx, &hx64Engine.getSampleSlot(idx),
            cachedBytes.data(), cachedBytes.size(), cachedName,
            modalMode, clampedTrans, clampedStart, clampedEnd,
            &hx64Engine.getRawSampleSlot(idx));
    }
    return false;
}

bool BRAUN_HX64AudioProcessor::updateSampleCurves(int slot,
                                                  const std::array<float, 64>& pitchCurveSemi,
                                                  const std::array<float, 64>& ampCurve)
{
    const int idx = (slot == 1) ? 1 : 0;
    const size_t uIdx = static_cast<size_t>(idx);

    auto sample = std::make_unique<braun::hx64::SpectralSampleData>();
    hx64Engine.getSampleSlot(idx).copyPublished(*sample);
    if (!sample->valid) {
        return false;
    }

    for (size_t i = 0; i < braun::hx64::kNumCurvePoints; ++i) {
        sample->pitchCurveSemi[i] = braun::hx64::safeClamp(pitchCurveSemi[i], -24.0f, 24.0f, 0.0f);
        sample->ampCurve[i]       = braun::hx64::safeClamp(ampCurve[i], 0.0f, 1.0f, 1.0f);
    }

    hx64Engine.getSampleSlot(idx).publish(*sample);
    mManualSlotEpoch[uIdx].fetch_add(1, std::memory_order_release);
    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
    return true;
}

void BRAUN_HX64AudioProcessor::clearSampleSlot(int slot)
{
    const int idx = (slot == 1) ? 1 : 0;
    const size_t uIdx = static_cast<size_t>(idx);
    hx64Engine.getSampleSlot(idx).clear();
    hx64Engine.getRawSampleSlot(idx).clear();
    mSampleLoader.clearSlotMeta(idx);
    mPendingInitialAutoRoute[uIdx].store(false, std::memory_order_release);
    {
        const std::lock_guard<std::mutex> lock(mSlotMetaMutex);
        mSlotFileNames[uIdx].clear();
        mSlotLocalErrors[uIdx].clear();
        mSlotEditParams[uIdx] = SampleSlotEditParams {};
        mSlotSources[uIdx].clear();
        mSlotRollback[uIdx].clear();
    }
    mManualSlotEpoch[uIdx].fetch_add(1, std::memory_order_release);
    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

uint64_t BRAUN_HX64AudioProcessor::getSlotCompletionCount(int slot) const noexcept
{
    const int idx = (slot == 1) ? 1 : 0;
    return mSampleLoader.getSlotCompletionCount(idx)
         + mManualSlotEpoch[static_cast<size_t>(idx)].load(std::memory_order_acquire);
}

juce::String BRAUN_HX64AudioProcessor::getSampleSlotError(int slot) const
{
    const int idx = (slot == 1) ? 1 : 0;
    const size_t uIdx = static_cast<size_t>(idx);
    {
        const std::lock_guard<std::mutex> lock(mSlotMetaMutex);
        if (mSlotLocalErrors[uIdx].isNotEmpty()) {
            return mSlotLocalErrors[uIdx];
        }
    }
    return mSampleLoader.getSlotLastError(idx);
}

BRAUN_HX64AudioProcessor::SampleSlotEditParams BRAUN_HX64AudioProcessor::getSampleSlotEditParams(int slot) const
{
    const int idx = (slot == 1) ? 1 : 0;
    const size_t uIdx = static_cast<size_t>(idx);
    SampleSlotEditParams out {};
    {
        const std::lock_guard<std::mutex> lock(mSlotMetaMutex);
        out = mSlotEditParams[uIdx];
    }
    const float loaderDur = mSampleLoader.getSlotDurationSec(idx);
    if (loaderDur > 0.0f) {
        out.durationSec = loaderDur;
    }
    return out;
}

void BRAUN_HX64AudioProcessor::getSampleSlotData(int slot,
                                                 braun::hx64::SpectralSampleData& out,
                                                 juce::String& outName) const
{
    const int idx = (slot == 1) ? 1 : 0;
    hx64Engine.getSampleSlot(idx).copyPublished(out);
    {
        const std::lock_guard<std::mutex> lock(mSlotMetaMutex);
        outName = mSlotFileNames[static_cast<size_t>(idx)];
    }
    if (outName.isEmpty() && out.valid && out.sampleName[0] != '\0') {
        outName = juce::String::fromUTF8(out.sampleName.data());
    }
}

void BRAUN_HX64AudioProcessor::setRawSampleConfig(const braun::hx64::RawSampleConfig& cfg)
{
    braun::hx64::RawSampleConfig clean {};
    clean.rawBlend = braun::hx64::safeClamp(cfg.rawBlend, 0.0f, 1.0f, 0.0f);
    const int modeInt = std::clamp(static_cast<int>(cfg.combineMode), 0, braun::hx64::kNumSampleCombineModes - 1);
    clean.combineMode = static_cast<braun::hx64::SampleCombineMode>(modeInt);
    clean.fxSend      = braun::hx64::safeClamp(cfg.fxSend, 0.0f, 1.0f, 1.0f);
    clean.loopEnabled = cfg.loopEnabled;
    clean.keyTrack    = cfg.keyTrack;
    clean.gainA       = braun::hx64::safeClamp(cfg.gainA, 0.0f, 2.0f, 1.0f);
    clean.gainB       = braun::hx64::safeClamp(cfg.gainB, 0.0f, 2.0f, 1.0f);
    clean.tuneA       = braun::hx64::safeClamp(cfg.tuneA, -24.0f, 24.0f, 0.0f);
    clean.tuneB       = braun::hx64::safeClamp(cfg.tuneB, -24.0f, 24.0f, 0.0f);
    clean.swapRoles   = cfg.swapRoles;
    clean.loopB       = cfg.loopB;
    clean.keyTrackB   = cfg.keyTrackB;
    clean.vocFocus    = braun::hx64::safeClamp(cfg.vocFocus, 0.0f, 1.0f, 0.65f);
    clean.vocShift    = braun::hx64::safeClamp(cfg.vocShift, -12.0f, 12.0f, 0.0f);
    clean.vocGrit     = braun::hx64::safeClamp(cfg.vocGrit, 0.0f, 1.0f, 0.25f);

    hx64Engine.setRawSampleConfig(clean);
    mUserTouchedRawConfig.store(true, std::memory_order_release);
    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

braun::hx64::RawSampleConfig BRAUN_HX64AudioProcessor::getRawSampleConfig() const
{
    return hx64Engine.getRawSampleConfigSnapshot();
}

braun::hx64::VisualizerFrame BRAUN_HX64AudioProcessor::getVisualizerFrame() const noexcept
{
    return hx64Engine.getVisualizerFrame();
}

// ============================================================================
// WAV Master Recorder & 4-Bar Loop Exporter
// ============================================================================
juce::File BRAUN_HX64AudioProcessor::getRecordingsDirectory()
{
    auto musicDir = juce::File::getSpecialLocation(juce::File::SpecialLocationType::userMusicDirectory);
    if (!musicDir.isDirectory() && !musicDir.createDirectory().wasOk()) {
        musicDir = juce::File::getSpecialLocation(juce::File::SpecialLocationType::userDocumentsDirectory);
        if (!musicDir.isDirectory() && !musicDir.createDirectory().wasOk()) {
            musicDir = juce::File::getSpecialLocation(juce::File::SpecialLocationType::userHomeDirectory);
        }
    }
    return musicDir.getChildFile("Braun HX-64 Recordings");
}

void BRAUN_HX64AudioProcessor::startRecording()
{
    const juce::ScopedLock sl(recorderLock);
    if (activeWriter.load(std::memory_order_relaxed) != nullptr || threadedWriter != nullptr) {
        return;
    }

    const double sr = (getSampleRate() > 1000.0) ? getSampleRate() : 48000.0;
    const auto dir = getRecordingsDirectory();
    if (!dir.exists() && dir.createDirectory().failed()) {
        return;
    }

    const juce::String timestamp = juce::Time::getCurrentTime().formatted("%Y-%m-%d-%H-%M-%S");
    const juce::File wavFile = dir.getNonexistentChildFile("braun-hx64-" + timestamp, ".wav");

    if (auto stream = wavFile.createOutputStream()) {
        juce::WavAudioFormat wavFormat;
        if (auto* rawWriter = wavFormat.createWriterFor(stream.get(), sr, 2, 16, {}, 0)) {
            stream.release();
            lastRecordedFile = wavFile;
            threadedWriter = std::make_unique<juce::AudioFormatWriter::ThreadedWriter>(rawWriter, recorderThread, 131072);
            activeWriter.store(threadedWriter.get(), std::memory_order_release);
        }
    }
}

void BRAUN_HX64AudioProcessor::stopRecording()
{
    const juce::ScopedLock sl(recorderLock);
    if (activeWriter.load(std::memory_order_relaxed) == nullptr && threadedWriter == nullptr) {
        return;
    }

    {
        const juce::ScopedLock slCb(getCallbackLock());
        activeWriter.store(nullptr, std::memory_order_release);
    }

    while (activeWriterWorkers.load(std::memory_order_acquire) > 0) {
        juce::Thread::yield();
    }

    threadedWriter.reset();
    recordingSavedDirty.store(true, std::memory_order_release);
}

bool BRAUN_HX64AudioProcessor::isRecording() const noexcept
{
    return activeWriter.load(std::memory_order_relaxed) != nullptr;
}

bool BRAUN_HX64AudioProcessor::consumeRecordingSavedDirty() noexcept
{
    return recordingSavedDirty.exchange(false, std::memory_order_acq_rel);
}

juce::File BRAUN_HX64AudioProcessor::getLastRecordedFile() const
{
    const juce::ScopedLock sl(recorderLock);
    return lastRecordedFile;
}

void BRAUN_HX64AudioProcessor::exportLoopWav(int bars)
{
    const double sr = (getSampleRate() > 1000.0) ? getSampleRate() : 48000.0;
    mLoopExportWorker.triggerExport(bars, sr);
}

bool BRAUN_HX64AudioProcessor::consumeLoopExportDirty() noexcept
{
    return mLoopExportDirty.exchange(false, std::memory_order_acq_rel);
}

juce::File BRAUN_HX64AudioProcessor::getLastExportedLoopFile() const
{
    const juce::ScopedLock sl(mLoopExportLock);
    return mLastExportedLoopFile;
}

// ============================================================================
// Editor Creation
// ============================================================================
bool BRAUN_HX64AudioProcessor::hasEditor() const { return true; }

juce::AudioProcessorEditor* BRAUN_HX64AudioProcessor::createEditor()
{
#if HX64_HAS_PLUGIN_EDITOR
    return new BRAUN_HX64AudioProcessorEditor(*this);
#else
    return new juce::GenericAudioProcessorEditor(*this);
#endif
}

// ============================================================================
// Full DAW State Recall (<BRAUN_HX64_STATE version="1">)
// ============================================================================
void BRAUN_HX64AudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    juce::XmlElement root("BRAUN_HX64_STATE");
    root.setAttribute("version", 1);
    root.setAttribute("currentProgram", mCurrentProgram);
    root.setAttribute("isPoweredOn", isPoweredOn.load(std::memory_order_relaxed) ? 1 : 0);

    // 1. APVTS Parameter Tree
    if (auto apvtsXml = apvts.copyState().createXml()) {
        root.addChildElement(apvtsXml.release());
    }

    // 2. Wobble 1 & Wobble 2 MSEG Curves
    for (int w = 0; w < 2; ++w) {
        const auto curve = hx64Engine.getMsegCurveSnapshot(w);
        auto* msegEl = root.createNewChildElement("MSEG");
        msegEl->setAttribute("index", w);
        msegEl->setAttribute("oneShot", curve.oneShot ? 1 : 0);
        msegEl->setAttribute("isCustom", curve.isCustom ? 1 : 0);
        const int count = std::clamp(curve.numNodes, 2, static_cast<int>(braun::hx64::kMaxMsegNodes));
        msegEl->setAttribute("numNodes", count);
        for (int n = 0; n < count; ++n) {
            auto* nodeEl = msegEl->createNewChildElement("NODE");
            nodeEl->setAttribute("time", static_cast<double>(curve.nodes[static_cast<size_t>(n)].time));
            nodeEl->setAttribute("value", static_cast<double>(curve.nodes[static_cast<size_t>(n)].value));
            nodeEl->setAttribute("tension", static_cast<double>(curve.nodes[static_cast<size_t>(n)].curveTension));
        }
    }

    // 3. Active Polymetric & Parameter-Locked GroovePattern (sparse up to 32 bars / 512 steps, 4 bass slots)
    {
        auto pat = std::make_unique<braun::hx64::GroovePattern>();
        hx64Engine.copyGroovePatternSnapshot(*pat);
        auto* patEl = root.createNewChildElement("GROOVE_PATTERN");
        patEl->setAttribute("numBars", pat->numBars);
        patEl->setAttribute("lengthSteps", pat->lengthSteps);
        patEl->setAttribute("seqStartBar", getSeqStartBar());
        patEl->setAttribute("seqLoopBar", isSeqLoopSingleBar() ? 1 : 0);
        patEl->setAttribute("bassLength", pat->bassSlotLength[0]);
        patEl->setAttribute("defaultBpm", static_cast<double>(pat->defaultBpm));
        patEl->setAttribute("defaultSwing", static_cast<double>(pat->defaultSwing));
        patEl->setAttribute("name", juce::String::fromUTF8(pat->name.data()));
        for (size_t lane = 0; lane < braun::hx64::kNumPercLanes; ++lane) {
            patEl->setAttribute("laneLen" + juce::String(static_cast<int>(lane)), pat->percLaneLength[lane]);
        }

        for (size_t bs = 0; bs < braun::hx64::kNumBassSlots; ++bs) {
            const auto& t = pat->bassTones[bs];
            auto* slotEl = patEl->createNewChildElement("BASS_SLOT");
            slotEl->setAttribute("index", static_cast<int>(bs));
            slotEl->setAttribute("len", pat->bassSlotLength[bs]);
            slotEl->setAttribute("enabled", t.enabled ? 1 : 0);
            slotEl->setAttribute("solo", t.solo ? 1 : 0);
            slotEl->setAttribute("spectrum", t.spectrumOverride);
            slotEl->setAttribute("transpose", t.transposeSemi);
            slotEl->setAttribute("level", static_cast<double>(t.level));
            slotEl->setAttribute("pan", static_cast<double>(t.pan));
            slotEl->setAttribute("cutoff", static_cast<double>(t.cutoffOffsetOct));
            slotEl->setAttribute("res", static_cast<double>(t.resOffset));
            slotEl->setAttribute("decay", static_cast<double>(t.decayScale));
            slotEl->setAttribute("sub", static_cast<double>(t.subBlend));
            slotEl->setAttribute("fm", static_cast<double>(t.fmOffset));
            slotEl->setAttribute("modal", static_cast<double>(t.modalOffset));
        }

        for (size_t lane = 0; lane < braun::hx64::kNumPercLanes; ++lane) {
            for (size_t s = 0; s < braun::hx64::kNumSeqSteps; ++s) {
                const auto& ps = pat->percLanes[lane][s];
                const bool hasNonDefault = ps.active
                                           || std::abs(ps.pitchLockSemi) > 1.0e-4f
                                           || std::abs(ps.timbreLock) > 1.0e-4f
                                           || ps.morphLock >= 0.0f
                                           || std::abs(ps.microTiming) > 1.0e-4f
                                           || ps.probability < 0.999f;
                if (!hasNonDefault) {
                    continue;
                }
                auto* el = patEl->createNewChildElement("PERC_STEP");
                el->setAttribute("lane", static_cast<int>(lane));
                el->setAttribute("step", static_cast<int>(s));
                el->setAttribute("active", ps.active ? 1 : 0);
                el->setAttribute("vel", static_cast<double>(ps.velocity));
                el->setAttribute("micro", static_cast<double>(ps.microTiming));
                el->setAttribute("prob", static_cast<double>(ps.probability));
                el->setAttribute("pitch", static_cast<double>(ps.pitchLockSemi));
                el->setAttribute("timbre", static_cast<double>(ps.timbreLock));
                el->setAttribute("morph", static_cast<double>(ps.morphLock));
            }
        }
        for (size_t slot = 0; slot < braun::hx64::kNumBassSlots; ++slot) {
            for (size_t s = 0; s < braun::hx64::kNumSeqSteps; ++s) {
                const auto& bs = pat->bassSlots[slot][s];
                if (!bs.gate && !bs.tie) {
                    continue;
                }
                auto* el = patEl->createNewChildElement("BASS_STEP");
                el->setAttribute("slot", static_cast<int>(slot));
                el->setAttribute("step", static_cast<int>(s));
                el->setAttribute("gate", bs.gate ? 1 : 0);
                el->setAttribute("tie", bs.tie ? 1 : 0);
                el->setAttribute("note", bs.midiNote);
                el->setAttribute("vel", static_cast<double>(bs.velocity));
                el->setAttribute("slide", bs.slide ? 1 : 0);
                el->setAttribute("accent", bs.accent ? 1 : 0);
                el->setAttribute("rateLock", bs.wobbleRateLock);
            }
        }
    }

    // 4. Custom 64-Partial Harmonic Mask
    {
        const auto mask = hx64Engine.getPartialMaskSnapshot();
        juce::StringArray vals;
        vals.ensureStorageAllocated(static_cast<int>(braun::hx64::kNumBassPartials));
        for (float v : mask) {
            vals.add(juce::String(braun::hx64::safeClamp(v, 0.0f, 1.0f, 1.0f), 4));
        }
        auto* maskEl = root.createNewChildElement("PARTIAL_MASK");
        maskEl->setAttribute("values", vals.joinIntoString(","));
    }

    // 5. Embedded Analyzed Sample Slots A (0) & B (1)
    {
        auto sample = std::make_unique<braun::hx64::SpectralSampleData>();
        for (int slot = 0; slot < static_cast<int>(braun::hx64::kNumSampleSlots); ++slot) {
            sample->clear();
            juce::String slotName;
            getSampleSlotData(slot, *sample, slotName);
            const auto edit = getSampleSlotEditParams(slot);

            auto* slotEl = root.createNewChildElement("SAMPLE_SLOT");
            slotEl->setAttribute("index", slot);
            slotEl->setAttribute("fileName", slotName);
            slotEl->setAttribute("valid", sample->valid ? 1 : 0);
            slotEl->setAttribute("modalMode", edit.modalMode ? 1 : 0);
            slotEl->setAttribute("transientMs", static_cast<double>(edit.transientMs));
            slotEl->setAttribute("trimStart", static_cast<double>(edit.trimStart));
            slotEl->setAttribute("trimEnd", static_cast<double>(edit.trimEnd));
            slotEl->setAttribute("durationSec", static_cast<double>(edit.durationSec));
            if (sample->valid) {
                slotEl->addTextElement(compressAndEncodeSample(*sample));
            }
        }
    }

    // 6. Raw Stereo Sample Playback, A/B Combiner & Clean Dry Bypass Config
    {
        const auto rawCfg = hx64Engine.getRawSampleConfigSnapshot();
        auto* rawEl = root.createNewChildElement("RAW_SAMPLE_CONFIG");
        rawEl->setAttribute("rawBlend", static_cast<double>(rawCfg.rawBlend));
        rawEl->setAttribute("combineMode", static_cast<int>(rawCfg.combineMode));
        rawEl->setAttribute("fxSend", static_cast<double>(rawCfg.fxSend));
        rawEl->setAttribute("loopEnabled", rawCfg.loopEnabled ? 1 : 0);
        rawEl->setAttribute("keyTrack", rawCfg.keyTrack ? 1 : 0);
        rawEl->setAttribute("gainA", static_cast<double>(rawCfg.gainA));
        rawEl->setAttribute("gainB", static_cast<double>(rawCfg.gainB));
        rawEl->setAttribute("tuneA", static_cast<double>(rawCfg.tuneA));
        rawEl->setAttribute("tuneB", static_cast<double>(rawCfg.tuneB));
        rawEl->setAttribute("swapRoles", rawCfg.swapRoles ? 1 : 0);
        rawEl->setAttribute("loopB", rawCfg.loopB ? 1 : 0);
        rawEl->setAttribute("keyTrackB", rawCfg.keyTrackB ? 1 : 0);
        rawEl->setAttribute("vocFocus", static_cast<double>(rawCfg.vocFocus));
        rawEl->setAttribute("vocShift", static_cast<double>(rawCfg.vocShift));
        rawEl->setAttribute("vocGrit", static_cast<double>(rawCfg.vocGrit));
    }

    // 7. Captured Per-Slot Bass Patches (B1..B4 independent full synth + FX + MSEG snapshots)
    {
        auto capBank = std::make_unique<braun::hx64::CapturedSlotPatchBank>();
        copyCapturedSlotPatches(*capBank);
        for (size_t s = 0; s < braun::hx64::kNumBassSlots; ++s) {
            const auto& cap = (*capBank)[s];
            if (!cap.active) {
                continue;
            }
            auto* capEl = root.createNewChildElement("CAPTURED_BASS_PATCH");
            capEl->setAttribute("slot", static_cast<int>(s));
            capEl->setAttribute("active", 1);
            capEl->setAttribute("name", juce::String::fromUTF8(cap.name.data()));
            capEl->addTextElement(compressAndEncodeCapturedPatch(cap));
        }
    }

    copyXmlToBinary(root, destData);
}

void BRAUN_HX64AudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0) {
        return;
    }

    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
    if (xml == nullptr) {
        return;
    }

    // Support both canonical <BRAUN_HX64_STATE version="1"> and raw APVTS fallback XML
    bool restoredPower = true;
    if (xml->hasTagName("BRAUN_HX64_STATE")) {
        mCurrentProgram = std::clamp(xml->getIntAttribute("currentProgram", 0), 0, getNumPrograms() - 1);
        restoredPower   = (xml->getIntAttribute("isPoweredOn", 1) != 0);

        if (auto* apvtsEl = xml->getChildByName(apvts.state.getType())) {
            const auto vt = juce::ValueTree::fromXml(*apvtsEl);
            if (vt.isValid()) {
                apvts.replaceState(vt);
            }
        }

        // Restore MSEGs
        for (auto* msegEl = xml->getChildByName("MSEG"); msegEl != nullptr; msegEl = msegEl->getNextElementWithTagName("MSEG")) {
            const int idx = msegEl->getIntAttribute("index", -1);
            if (idx != 0 && idx != 1) {
                continue;
            }
            braun::hx64::MsegCurveData curve;
            curve.oneShot  = (msegEl->getIntAttribute("oneShot", 0) != 0);
            curve.isCustom = (msegEl->getIntAttribute("isCustom", 0) != 0);
            int nodeCount = 0;
            for (auto* nodeEl = msegEl->getChildByName("NODE");
                 nodeEl != nullptr && nodeCount < static_cast<int>(braun::hx64::kMaxMsegNodes);
                 nodeEl = nodeEl->getNextElementWithTagName("NODE")) {
                auto& node = curve.nodes[static_cast<size_t>(nodeCount)];
                node.time = braun::hx64::safeClamp(static_cast<float>(nodeEl->getDoubleAttribute("time", 0.0)), 0.0f, 1.0f, 0.0f);
                node.value = braun::hx64::safeClamp(static_cast<float>(nodeEl->getDoubleAttribute("value", 0.0)), 0.0f, 1.0f, 0.0f);
                node.curveTension = braun::hx64::safeClamp(static_cast<float>(nodeEl->getDoubleAttribute("tension", 0.0)), -1.0f, 1.0f, 0.0f);
                ++nodeCount;
            }
            if (nodeCount >= 2) {
                curve.numNodes = nodeCount;
                hx64Engine.setMsegCurve(idx, curve);
            }
        }

        // Restore GroovePattern (supports both multi-slot 32-bar/512-step and legacy single-slot XML)
        if (auto* patEl = xml->getChildByName("GROOVE_PATTERN")) {
            auto pat = std::make_unique<braun::hx64::GroovePattern>();
            pat->lengthSteps  = std::clamp(patEl->getIntAttribute("lengthSteps", 16), 1, static_cast<int>(braun::hx64::kNumSeqSteps));
            const int inferredBars = std::max(1, (pat->lengthSteps + static_cast<int>(braun::hx64::kStepsPerBar) - 1)
                                                     / static_cast<int>(braun::hx64::kStepsPerBar));
            pat->numBars      = std::clamp(patEl->getIntAttribute("numBars", inferredBars), 1, static_cast<int>(braun::hx64::kMaxSeqBars));
            const int legacyBassLen = std::clamp(patEl->getIntAttribute("bassLength", pat->lengthSteps), 1, static_cast<int>(braun::hx64::kNumSeqSteps));
            pat->bassSlotLength.fill(pat->lengthSteps);
            pat->bassSlotLength[0] = legacyBassLen;
            pat->bassTones    = braun::hx64::detail::makeDefaultBassTones();
            pat->defaultBpm   = braun::hx64::safeClamp(static_cast<float>(patEl->getDoubleAttribute("defaultBpm", 140.0)), 60.0f, 200.0f, 140.0f);
            pat->defaultSwing = braun::hx64::safeClamp(static_cast<float>(patEl->getDoubleAttribute("defaultSwing", 0.0)), 0.0f, 0.75f, 0.0f);

            const juce::String patName = patEl->getStringAttribute("name", "");
            pat->name.fill('\0');
            const char* utf8Name = patName.toRawUTF8();
            if (utf8Name != nullptr) {
                size_t ci = 0;
                for (; ci + 1 < pat->name.size() && utf8Name[ci] != '\0'; ++ci) {
                    pat->name[ci] = utf8Name[ci];
                }
                pat->name[ci] = '\0';
            }

            for (size_t lane = 0; lane < braun::hx64::kNumPercLanes; ++lane) {
                pat->percLaneLength[lane] = std::clamp(
                    patEl->getIntAttribute("laneLen" + juce::String(static_cast<int>(lane)), pat->lengthSteps),
                    1, static_cast<int>(braun::hx64::kNumSeqSteps));
            }

            const auto defTones = braun::hx64::detail::makeDefaultBassTones();
            for (auto* slotEl = patEl->getChildByName("BASS_SLOT"); slotEl != nullptr; slotEl = slotEl->getNextElementWithTagName("BASS_SLOT")) {
                const int idx = slotEl->getIntAttribute("index", -1);
                if (idx < 0 || idx >= static_cast<int>(braun::hx64::kNumBassSlots)) {
                    continue;
                }
                const size_t uIdx = static_cast<size_t>(idx);
                const auto& defT = defTones[uIdx];
                pat->bassSlotLength[uIdx] = std::clamp(
                    slotEl->getIntAttribute("len", pat->bassSlotLength[uIdx]),
                    1, static_cast<int>(braun::hx64::kNumSeqSteps));
                auto& t = pat->bassTones[uIdx];
                t.enabled          = (slotEl->getIntAttribute("enabled", defT.enabled ? 1 : 0) != 0);
                t.solo             = (slotEl->getIntAttribute("solo", defT.solo ? 1 : 0) != 0);
                t.spectrumOverride = std::clamp(slotEl->getIntAttribute("spectrum", defT.spectrumOverride), -1, 8);
                t.transposeSemi    = std::clamp(slotEl->getIntAttribute("transpose", defT.transposeSemi), -24, 24);
                t.level            = braun::hx64::safeClamp(static_cast<float>(slotEl->getDoubleAttribute("level", defT.level)), 0.0f, 1.5f, defT.level);
                t.pan              = braun::hx64::safeClamp(static_cast<float>(slotEl->getDoubleAttribute("pan", defT.pan)), -1.0f, 1.0f, defT.pan);
                t.cutoffOffsetOct  = braun::hx64::safeClamp(static_cast<float>(slotEl->getDoubleAttribute("cutoff", defT.cutoffOffsetOct)), -4.0f, 4.0f, defT.cutoffOffsetOct);
                t.resOffset        = braun::hx64::safeClamp(static_cast<float>(slotEl->getDoubleAttribute("res", defT.resOffset)), -0.5f, 0.5f, defT.resOffset);
                t.decayScale       = braun::hx64::safeClamp(static_cast<float>(slotEl->getDoubleAttribute("decay", defT.decayScale)), 0.15f, 3.0f, defT.decayScale);
                t.subBlend         = braun::hx64::safeClamp(static_cast<float>(slotEl->getDoubleAttribute("sub", defT.subBlend)), 0.0f, 1.0f, defT.subBlend);
                t.fmOffset         = braun::hx64::safeClamp(static_cast<float>(slotEl->getDoubleAttribute("fm", defT.fmOffset)), 0.0f, 1.0f, defT.fmOffset);
                t.modalOffset      = braun::hx64::safeClamp(static_cast<float>(slotEl->getDoubleAttribute("modal", defT.modalOffset)), 0.0f, 1.0f, defT.modalOffset);
            }

            for (auto* el = patEl->getChildByName("PERC_STEP"); el != nullptr; el = el->getNextElementWithTagName("PERC_STEP")) {
                const int lane = el->getIntAttribute("lane", -1);
                const int step = el->getIntAttribute("step", -1);
                if (lane < 0 || lane >= static_cast<int>(braun::hx64::kNumPercLanes)
                    || step < 0 || step >= static_cast<int>(braun::hx64::kNumSeqSteps)) {
                    continue;
                }
                auto& ps = pat->percLanes[static_cast<size_t>(lane)][static_cast<size_t>(step)];
                ps.active        = (el->getIntAttribute("active", 0) != 0);
                ps.velocity      = braun::hx64::safeClamp(static_cast<float>(el->getDoubleAttribute("vel", 0.85)), 0.0f, 1.0f, 0.85f);
                ps.microTiming   = braun::hx64::safeClamp(static_cast<float>(el->getDoubleAttribute("micro", 0.0)), -0.25f, 0.25f, 0.0f);
                ps.probability   = braun::hx64::safeClamp(static_cast<float>(el->getDoubleAttribute("prob", 1.0)), 0.0f, 1.0f, 1.0f);
                ps.pitchLockSemi = braun::hx64::safeClamp(static_cast<float>(el->getDoubleAttribute("pitch", 0.0)), -24.0f, 24.0f, 0.0f);
                ps.timbreLock    = braun::hx64::safeClamp(static_cast<float>(el->getDoubleAttribute("timbre", 0.0)), -1.0f, 1.0f, 0.0f);
                ps.morphLock     = braun::hx64::safeClamp(static_cast<float>(el->getDoubleAttribute("morph", -1.0)), -1.0f, 1.0f, -1.0f);
            }

            for (auto* el = patEl->getChildByName("BASS_STEP"); el != nullptr; el = el->getNextElementWithTagName("BASS_STEP")) {
                const int slot = std::clamp(el->getIntAttribute("slot", 0), 0, static_cast<int>(braun::hx64::kNumBassSlots) - 1);
                const int step = el->getIntAttribute("step", -1);
                if (step < 0 || step >= static_cast<int>(braun::hx64::kNumSeqSteps)) {
                    continue;
                }
                auto& bs = pat->bassSlots[static_cast<size_t>(slot)][static_cast<size_t>(step)];
                bs.gate           = (el->getIntAttribute("gate", 0) != 0);
                bs.tie            = (el->getIntAttribute("tie", 0) != 0);
                bs.midiNote       = std::clamp(el->getIntAttribute("note", 36), 12, 108);
                bs.velocity       = braun::hx64::safeClamp(static_cast<float>(el->getDoubleAttribute("vel", 0.90)), 0.0f, 1.0f, 0.90f);
                bs.slide          = (el->getIntAttribute("slide", 0) != 0);
                bs.accent         = (el->getIntAttribute("accent", 0) != 0);
                const int rl      = el->getIntAttribute("rateLock", -1);
                bs.wobbleRateLock = (rl >= 0 && rl < braun::hx64::kNumRateDivisions) ? rl : -1;
            }
            hx64Engine.setGroovePattern(*pat);
            const int startBar = std::clamp(patEl->getIntAttribute("seqStartBar", 0),
                                            0, std::max(0, pat->numBars - 1));
            const bool loopBar = (patEl->getIntAttribute("seqLoopBar", 0) != 0);
            hx64Engine.enqueueSeqSelectBar(startBar, false);
            hx64Engine.enqueueSeqLoopBar(loopBar);
        }

        // Restore 64-Partial Mask
        if (auto* maskEl = xml->getChildByName("PARTIAL_MASK")) {
            juce::StringArray tokens;
            tokens.addTokens(maskEl->getStringAttribute("values"), ",", "");
            if (tokens.size() == static_cast<int>(braun::hx64::kNumBassPartials)) {
                std::array<float, braun::hx64::kNumBassPartials> mask {};
                for (size_t k = 0; k < braun::hx64::kNumBassPartials; ++k) {
                    mask[k] = braun::hx64::safeClamp(tokens[static_cast<int>(k)].getFloatValue(), 0.0f, 1.0f, 1.0f);
                }
                hx64Engine.setPartialMask(mask);
            }
        }

        // Restore Embedded Sample Slots A & B
        {
            auto restoredSample = std::make_unique<braun::hx64::SpectralSampleData>();
            for (auto* slotEl = xml->getChildByName("SAMPLE_SLOT"); slotEl != nullptr; slotEl = slotEl->getNextElementWithTagName("SAMPLE_SLOT")) {
                const int idx = slotEl->getIntAttribute("index", -1);
                if (idx != 0 && idx != 1) {
                    continue;
                }
                const bool isValid = (slotEl->getIntAttribute("valid", 0) != 0);
                const juce::String fileName = slotEl->getStringAttribute("fileName", "");
                if (isValid) {
                    restoredSample->clear();
                    if (decodeAndDecompressSample(slotEl->getAllSubText().trim(), *restoredSample)) {
                        const size_t uIdx = static_cast<size_t>(idx);
                        hx64Engine.getSampleSlot(idx).publish(*restoredSample);
                        hx64Engine.getRawSampleSlot(idx).clear();
                        mSampleLoader.clearSlotMeta(idx);
                        {
                            const std::lock_guard<std::mutex> lock(mSlotMetaMutex);
                            mSlotFileNames[uIdx] = fileName;
                            mSlotLocalErrors[uIdx].clear();
                            mSlotEditParams[uIdx].modalMode   = (slotEl->getIntAttribute("modalMode", restoredSample->isModalMode ? 1 : 0) != 0);
                            mSlotEditParams[uIdx].transientMs = braun::hx64::safeClamp(static_cast<float>(slotEl->getDoubleAttribute("transientMs", 25.0)), 5.0f, 80.0f, 25.0f);
                            mSlotEditParams[uIdx].trimStart   = braun::hx64::safeClamp(static_cast<float>(slotEl->getDoubleAttribute("trimStart", 0.0)), 0.0f, 0.99f, 0.0f);
                            mSlotEditParams[uIdx].trimEnd     = braun::hx64::safeClamp(static_cast<float>(slotEl->getDoubleAttribute("trimEnd", 1.0)), 0.01f, 1.0f, 1.0f);
                            mSlotEditParams[uIdx].durationSec = std::max(0.0f, static_cast<float>(slotEl->getDoubleAttribute("durationSec", 0.0)));
                        }
                        mManualSlotEpoch[uIdx].fetch_add(1, std::memory_order_release);
                    } else {
                        clearSampleSlot(idx);
                    }
                } else {
                    clearSampleSlot(idx);
                }
            }
        }

        // Restore Raw Stereo Sample Playback & A/B Combiner Config
        if (auto* rawEl = xml->getChildByName("RAW_SAMPLE_CONFIG")) {
            braun::hx64::RawSampleConfig rawCfg {};
            rawCfg.rawBlend = braun::hx64::safeClamp(static_cast<float>(rawEl->getDoubleAttribute("rawBlend", 0.0)), 0.0f, 1.0f, 0.0f);
            const int modeInt = std::clamp(rawEl->getIntAttribute("combineMode", 0), 0, braun::hx64::kNumSampleCombineModes - 1);
            rawCfg.combineMode = static_cast<braun::hx64::SampleCombineMode>(modeInt);
            rawCfg.fxSend      = braun::hx64::safeClamp(static_cast<float>(rawEl->getDoubleAttribute("fxSend", 1.0)), 0.0f, 1.0f, 1.0f);
            rawCfg.loopEnabled = (rawEl->getIntAttribute("loopEnabled", 0) != 0);
            rawCfg.keyTrack    = (rawEl->getIntAttribute("keyTrack", 1) != 0);
            rawCfg.gainA       = braun::hx64::safeClamp(static_cast<float>(rawEl->getDoubleAttribute("gainA", 1.0)), 0.0f, 2.0f, 1.0f);
            rawCfg.gainB       = braun::hx64::safeClamp(static_cast<float>(rawEl->getDoubleAttribute("gainB", 1.0)), 0.0f, 2.0f, 1.0f);
            rawCfg.tuneA       = braun::hx64::safeClamp(static_cast<float>(rawEl->getDoubleAttribute("tuneA", 0.0)), -24.0f, 24.0f, 0.0f);
            rawCfg.tuneB       = braun::hx64::safeClamp(static_cast<float>(rawEl->getDoubleAttribute("tuneB", 0.0)), -24.0f, 24.0f, 0.0f);
            rawCfg.swapRoles   = (rawEl->getIntAttribute("swapRoles", 0) != 0);
            rawCfg.loopB       = (rawEl->getIntAttribute("loopB", 0) != 0);
            rawCfg.keyTrackB   = (rawEl->getIntAttribute("keyTrackB", 1) != 0);
            rawCfg.vocFocus    = braun::hx64::safeClamp(static_cast<float>(rawEl->getDoubleAttribute("vocFocus", 0.65)), 0.0f, 1.0f, 0.65f);
            rawCfg.vocShift    = braun::hx64::safeClamp(static_cast<float>(rawEl->getDoubleAttribute("vocShift", 0.0)), -12.0f, 12.0f, 0.0f);
            rawCfg.vocGrit     = braun::hx64::safeClamp(static_cast<float>(rawEl->getDoubleAttribute("vocGrit", 0.25)), 0.0f, 1.0f, 0.25f);
            hx64Engine.setRawSampleConfig(rawCfg);
            const bool touched = (rawCfg.rawBlend > 0.01f || rawCfg.fxSend < 0.99f
                                  || rawCfg.combineMode != braun::hx64::SampleCombineMode::Crossfade
                                  || rawCfg.loopEnabled || !rawCfg.keyTrack
                                  || rawCfg.loopB || !rawCfg.keyTrackB
                                  || std::abs(rawCfg.gainA - 1.0f) > 1.0e-3f
                                  || std::abs(rawCfg.gainB - 1.0f) > 1.0e-3f
                                  || std::abs(rawCfg.tuneA) > 1.0e-3f
                                  || std::abs(rawCfg.tuneB) > 1.0e-3f
                                  || rawCfg.swapRoles
                                  || std::abs(rawCfg.vocFocus - 0.65f) > 1.0e-3f
                                  || std::abs(rawCfg.vocShift) > 1.0e-3f
                                  || std::abs(rawCfg.vocGrit - 0.25f) > 1.0e-3f);
            mUserTouchedRawConfig.store(touched, std::memory_order_release);
        } else {
            braun::hx64::RawSampleConfig defaultRawCfg {};
            hx64Engine.setRawSampleConfig(defaultRawCfg);
            mUserTouchedRawConfig.store(false, std::memory_order_release);
        }

        // Restore Captured Per-Slot Bass Patches (B1..B4)
        hx64Engine.clearAllCapturedSlotPatches();
        {
            auto restored = std::make_unique<braun::hx64::CapturedSlotPatch>();
            for (auto* capEl = xml->getChildByName("CAPTURED_BASS_PATCH");
                 capEl != nullptr;
                 capEl = capEl->getNextElementWithTagName("CAPTURED_BASS_PATCH")) {
                const int slot = capEl->getIntAttribute("slot", -1);
                const bool active = (capEl->getIntAttribute("active", 1) != 0);
                if (slot < 0 || slot >= static_cast<int>(braun::hx64::kNumBassSlots) || !active) {
                    continue;
                }
                if (decodeAndDecompressCapturedPatch(capEl->getAllSubText().trim(), *restored)) {
                    if (restored->name[0] == '\0') {
                        copyUtf8FixedName(restored->name, capEl->getStringAttribute("name", ""));
                    }
                    hx64Engine.setCapturedSlotPatch(slot, *restored);
                }
            }
        }
    } else if (xml->hasTagName(apvts.state.getType())) {
        hx64Engine.clearAllCapturedSlotPatches();
        hx64Engine.enqueueSeqLoopBar(false);
        hx64Engine.enqueueSeqSelectBar(0, false);
        const auto vt = juce::ValueTree::fromXml(*xml);
        if (vt.isValid()) {
            apvts.replaceState(vt);
        }
        if (atomicPointers.powerState != nullptr) {
            restoredPower = (atomicPointers.powerState->load(std::memory_order_relaxed) > 0.5f);
        }
    } else {
        return;
    }

    // Standalone cold-boot safety: never blast speakers on initial .settings load
    if (wrapperType == wrapperType_Standalone && !mInitialStandaloneStateLoaded) {
        mInitialStandaloneStateLoaded = true;
        restoredPower = false;
        if (auto* pSeq = apvts.getParameter(braun::hx64::ParamIDs::seqPlaying.getParamID())) {
            pSeq->setValueNotifyingHost(0.0f);
        }
        hx64Engine.reset();
    }

    setPower(restoredPower);
    mStateSyncEpoch.fetch_add(1, std::memory_order_release);
}

static_assert(sizeof(BRAUN_HX64AudioProcessor) < 8192,
              "BRAUN_HX64AudioProcessor must stay compact (< 8 KB) to prevent host/test stack overflow");

// ============================================================================
// JUCE Plugin Factory Export
// ============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new BRAUN_HX64AudioProcessor();
}
