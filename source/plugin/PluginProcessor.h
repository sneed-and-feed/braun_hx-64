#pragma once

#include "Parameters.h"
#include "../dsp/DspMath.h"
#include "../dsp/Hx64Engine.h"
#include "../dsp/Hx64Presets.h"
#include "../dsp/Hx64Types.h"
#include "../dsp/SampleAnalyzer.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

class BRAUN_HX64AudioProcessor : public juce::AudioProcessor,
                                 private juce::Timer
{
public:
    struct SampleSlotEditParams {
        bool  modalMode   { false };
        float transientMs { 25.0f };
        float trimStart   { 0.0f };
        float trimEnd     { 1.0f };
        float durationSec { 0.0f };
    };

    BRAUN_HX64AudioProcessor();
    ~BRAUN_HX64AudioProcessor() override;

    // Hard real-time lifecycle
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    // Real-time audio callback: 0 heap allocations, 0 locks, single ScopedNoDenormals
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    // Factory programs (24 curated presets) & 1-click preset/init resets
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;
    void resetToCurrentPreset();
    void resetToBlankInit();

    // Full DAW state serialization (APVTS + MSEGs + GroovePattern + PartialMask + Sample Slots A/B)
    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Core accessors
    [[nodiscard]] juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }
    [[nodiscard]] const braun::hx64::Hx64AtomicPointers& getAtomicPointers() const noexcept { return atomicPointers; }
    [[nodiscard]] braun::hx64::Hx64Engine& getDspEngine() noexcept { return hx64Engine; }
    [[nodiscard]] const braun::hx64::Hx64Engine& getDspEngine() const noexcept { return hx64Engine; }

    // Power / Standby lifecycle (message-thread safe; audio thread wakes lock-free)
    void setPower(bool powered) noexcept;
    [[nodiscard]] bool isPower() const noexcept { return isPoweredOn.load(std::memory_order_relaxed); }

    // Interactive performance triggers (callable from WebView2 / Native UI thread)
    void triggerNoteOn(int midi, float vel, bool legatoGlide = false) noexcept;
    void triggerNoteOff(int midi) noexcept;
    void triggerAllNotesOff() noexcept;
    void triggerPercLane(int lane,
                         float vel,
                         float pitchLock = 0.0f,
                         float timbreLock = 0.0f,
                         float morphLock = -1.0f) noexcept;
    void switchWobbleRate(int wobbleIdx, int rateDiv);

    // MSEG curve & harmonic mask UI mutation / query API
    void setMsegCurve(int wobbleIdx, const braun::hx64::MsegCurveData& curve);
    [[nodiscard]] braun::hx64::MsegCurveData getMsegCurve(int wobbleIdx) const noexcept;

    void setPartialMask(const std::array<float, braun::hx64::kNumBassPartials>& mask);
    [[nodiscard]] std::array<float, braun::hx64::kNumBassPartials> getPartialMask() const noexcept;

    // Groove sequencer UI mutation / query API (4 perc lanes + 4 independent bass slots)
    void setGroovePattern(const braun::hx64::GroovePattern& pattern);
    [[nodiscard]] braun::hx64::GroovePattern getGroovePattern() const noexcept;
    void copyGroovePattern(braun::hx64::GroovePattern& out) const noexcept {
        hx64Engine.copyGroovePatternSnapshot(out);
    }
    void updatePercStep(int lane, int step, const braun::hx64::PercStep& stepData);
    void updateBassStep(int step, const braun::hx64::BassStep& stepData, int bassSlot = 0);
    void updateBassSlotTone(int slot, const braun::hx64::BassSlotTone& tone);
    void captureCurrentPatchToBassSlot(int slot);
    void clearCapturedBassSlotToFollowLive(int slot);
    void copyCapturedSlotPatches(braun::hx64::CapturedSlotPatchBank& out) const noexcept {
        hx64Engine.copyCapturedSlotPatchesSnapshot(out);
    }
    void updateSeqStep(bool isBass,
                       int lane,
                       int step,
                       bool active,
                       float velocity,
                       int midiNote = 36,
                       bool glide = false,
                       bool accent = false,
                       int rateLock = -1,
                       float pitchLockSemi = 0.0f,
                       float timbreLock = 0.0f,
                       float microTiming = 0.0f,
                       float probability = 1.0f,
                       bool tie = false);
    void executeSeqCommand(const juce::String& action,
                           int patternIdx = 0,
                           int lane = 0,
                           int pulses = 4,
                           int steps = 16,
                           int rotation = 0);
    [[nodiscard]] int  getSeqStartBar() const noexcept     { return hx64Engine.getSeqStartBar(); }
    [[nodiscard]] bool isSeqLoopSingleBar() const noexcept { return hx64Engine.isSeqLoopSingleBar(); }

    // C++ Sample-to-Additive Analyzer Bridge (Slot A = 0, Slot B = 1)
    bool requestSampleLoadFromFile(int slot, const juce::File& file, bool modalMode);
    bool requestSampleLoadFromBase64(int slot,
                                     const juce::String& fileName,
                                     const juce::String& base64,
                                     bool modalMode);
    bool reanalyzeSampleSlot(int slot,
                             bool modalMode,
                             float transientMs,
                             float trimStart,
                             float trimEnd);
    bool updateSampleCurves(int slot,
                            const std::array<float, 64>& pitchCurveSemi,
                            const std::array<float, 64>& ampCurve);
    void clearSampleSlot(int slot);
    [[nodiscard]] uint64_t getSlotCompletionCount(int slot) const noexcept;
    [[nodiscard]] bool isSampleAnalyzerBusy() const noexcept { return mSampleLoader.isBusy(); }
    [[nodiscard]] juce::String getSampleSlotError(int slot) const;
    [[nodiscard]] SampleSlotEditParams getSampleSlotEditParams(int slot) const;
    void getSampleSlotData(int slot,
                           braun::hx64::SpectralSampleData& out,
                           juce::String& outName) const;

    // Raw Stereo Sample Playback, A/B Combiner & Clean Dry Bypass Config
    void setRawSampleConfig(const braun::hx64::RawSampleConfig& cfg);
    [[nodiscard]] braun::hx64::RawSampleConfig getRawSampleConfig() const;

    // Telemetry & Sync Epoch
    [[nodiscard]] braun::hx64::VisualizerFrame getVisualizerFrame() const noexcept;
    [[nodiscard]] uint32_t getStateSyncEpoch() const noexcept {
        return mStateSyncEpoch.load(std::memory_order_acquire);
    }

    // Lock-free Master WAV Recorder
    void startRecording();
    void stopRecording();
    [[nodiscard]] bool isRecording() const noexcept;
    [[nodiscard]] bool consumeRecordingSavedDirty() noexcept;
    [[nodiscard]] juce::File getLastRecordedFile() const;

    // Off-audio-thread Tempo-Locked 4-Bar WAV Loop Exporter
    void exportLoopWav(int bars = 4);
    [[nodiscard]] bool isExportingLoop() const noexcept {
        return mLoopExportRunning.load(std::memory_order_acquire);
    }
    [[nodiscard]] bool consumeLoopExportDirty() noexcept;
    [[nodiscard]] juce::File getLastExportedLoopFile() const;

private:
    class LoopExportWorker final : public juce::Thread {
    public:
        explicit LoopExportWorker(BRAUN_HX64AudioProcessor& ownerIn)
            : juce::Thread("Braun HX-64 Loop Export Thread"), owner(ownerIn) {}
        void triggerExport(int bars, double sr);
        void run() override;

    private:
        BRAUN_HX64AudioProcessor& owner;
        std::mutex mJobMutex;
        int mPendingBars { 4 };
        double mPendingSampleRate { 48000.0 };
        bool mHasJob { false };
    };

    void timerCallback() override;
    void applyParametersToApvts(const braun::hx64::Hx64Parameters& p,
                                bool preserveTransport,
                                bool preserveSeqTempo = false);
    static juce::File getRecordingsDirectory();

    juce::AudioProcessorValueTreeState apvts;
    braun::hx64::Hx64AtomicPointers atomicPointers;
    // Heap-backed once in ctor so sizeof(BRAUN_HX64AudioProcessor) stays < 8 KB on Windows 1 MB stacks
    std::unique_ptr<braun::hx64::Hx64Engine> hx64EnginePtr;
    braun::hx64::Hx64Engine& hx64Engine;
    braun::hx64::AsyncSampleLoader mSampleLoader;

    std::atomic<bool> isPoweredOn             { true };
    std::atomic<bool> mLastObservedParamPower { true };
    std::atomic<bool> mPendingPowerWakeNotify { false };
    std::atomic<bool> mPendingEngineReset     { false };
    std::atomic<uint32_t> mStateSyncEpoch     { 1 };

    int  mCurrentProgram { 0 };
    bool mInitialStandaloneStateLoaded { false };

    // Audio-thread-only MIDI sustain pedal tracking (zero heap allocations)
    bool mSustainPedalActive { false };
    std::array<bool, 128> mSustainedNotes {};

    // Per-slot sample metadata, cached raw sources for live reanalysis & auto-route flags
    static constexpr size_t kMaxCachedSampleBytes = 20u * 1024u * 1024u;
    struct CachedSampleSource {
        bool                 hasFile   { false };
        juce::File           file;
        bool                 hasMemory { false };
        std::vector<uint8_t> memoryBytes;
        juce::String         nameHint;

        void clear() {
            hasFile = false;
            file = juce::File();
            hasMemory = false;
            memoryBytes.clear();
            memoryBytes.shrink_to_fit();
            nameHint.clear();
        }
    };

    struct SlotRollbackBackup {
        bool                 valid { false };
        juce::String         fileName;
        SampleSlotEditParams editParams {};
        CachedSampleSource   source {};

        void clear() {
            valid = false;
            fileName.clear();
            editParams = SampleSlotEditParams {};
            source.clear();
        }
    };

    mutable std::mutex mSlotMetaMutex;
    std::array<juce::String, braun::hx64::kNumSampleSlots> mSlotFileNames {};
    std::array<juce::String, braun::hx64::kNumSampleSlots> mSlotLocalErrors {};
    std::array<SampleSlotEditParams, braun::hx64::kNumSampleSlots> mSlotEditParams {};
    std::array<CachedSampleSource, braun::hx64::kNumSampleSlots> mSlotSources {};
    std::array<SlotRollbackBackup, braun::hx64::kNumSampleSlots> mSlotRollback {};
    std::array<std::atomic<uint64_t>, braun::hx64::kNumSampleSlots> mManualSlotEpoch {};
    std::array<std::atomic<bool>, braun::hx64::kNumSampleSlots> mPendingInitialAutoRoute {};
    std::array<uint64_t, braun::hx64::kNumSampleSlots> mLastObservedLoaderCompletions { 0, 0 };
    std::atomic<bool> mUserTouchedRawConfig { false };

    // Lock-free background WAV master recorder
    juce::TimeSliceThread recorderThread { "Braun HX-64 WAV Recorder Thread" };
    std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> threadedWriter;
    std::atomic<juce::AudioFormatWriter::ThreadedWriter*> activeWriter { nullptr };
    std::atomic<int> activeWriterWorkers { 0 };
    juce::File lastRecordedFile;
    std::atomic<bool> recordingSavedDirty { false };
    mutable juce::CriticalSection recorderLock;

    // Off-audio-thread 4-bar WAV loop exporter
    LoopExportWorker mLoopExportWorker;
    std::atomic<bool> mLoopExportRunning { false };
    std::atomic<bool> mLoopExportDirty   { false };
    juce::File mLastExportedLoopFile;
    mutable juce::CriticalSection mLoopExportLock;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BRAUN_HX64AudioProcessor)
};
