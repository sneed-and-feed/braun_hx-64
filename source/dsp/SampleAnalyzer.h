#pragma once

#include "DspMath.h"
#include "Hx64Types.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace braun::hx64 {

// ============================================================================
// SampleAnalyzer: Pure C++20 Offline Sample-to-Additive Resynthesis Engine
// Zero GUI dependencies; directly testable headless or via AsyncSampleLoader.
//
// 6-Stage Extraction Pipeline:
//   1. Stereo 20 Hz HPF DC removal, leading silence trim (> -48 dBFS), peak norm
//   2. Spectral flux onset detection + raised-cosine transient split -> transientL/R
//   3. FFT-accelerated YIN pitch contour tracker across 64 frames -> detectedF0Hz + pitchCurveSemi[64]
//   4. Stereo RMS envelope across 64 frames -> ampCurve[64]
//   5. 64-frame stereo 4096-pt 4-term Blackman-Harris FFT with log-parabolic peak
//      interpolation (Harmonic tracking OR Modal top-64 peaks + OLS log-decay)
//   6. Immutable SpectralSampleData output for wait-free LockFreeSampleSlot publish
// ============================================================================
class SampleAnalyzer {
public:
    static constexpr int    kFftOrder          = 12;
    static constexpr size_t kFftSize           = 1u << kFftOrder; // 4096
    static constexpr float  kMinTransientMs    = 5.0f;
    static constexpr float  kMaxTransientMs    = 80.0f;
    static constexpr float  kMinModalSpacingHz = 18.0f;

    // Directly unit-testable raw stereo float buffer entry point (headless, no file I/O)
    [[nodiscard]] static SpectralSampleData analyzeRawStereo(
        const float* inL,
        const float* inR,
        int numSamples,
        double sampleRate,
        bool forceModalMode = false,
        float transientMs = 25.0f,
        const char* nameHint = nullptr,
        float trimStart = 0.0f,
        float trimEnd = 1.0f,
        RawSampleBuffer* outRaw = nullptr);

    // Decodes WAV, AIFF, FLAC, OGG, or MP3 from disk via juce::AudioFormatManager
    [[nodiscard]] static SpectralSampleData analyzeAudioFile(
        const juce::File& file,
        bool forceModalMode = false,
        float transientMs = 25.0f,
        float trimStart = 0.0f,
        float trimEnd = 1.0f,
        float* outDurationSec = nullptr,
        RawSampleBuffer* outRaw = nullptr);

    // Decodes audio file bytes in memory (e.g. Base64 drag-and-drop payload from WebView2)
    [[nodiscard]] static SpectralSampleData analyzeAudioMemory(
        const void* data,
        size_t numBytes,
        const juce::String& nameHint,
        bool forceModalMode = false,
        float transientMs = 25.0f,
        float trimStart = 0.0f,
        float trimEnd = 1.0f,
        float* outDurationSec = nullptr,
        RawSampleBuffer* outRaw = nullptr);
};

// ============================================================================
// AsyncSampleLoader: Background Worker Thread for Non-Blocking Sample Analysis
// Accepts file or memory decode requests from the message/UI thread, analyzes
// asynchronously on a dedicated juce::Thread, and publishes immutable results
// wait-free into LockFreeSampleSlot (Slot A / Slot B) with zero audio locks.
// ============================================================================
class AsyncSampleLoader final : private juce::Thread {
public:
    static constexpr size_t kMaxPendingRequests = 4;

    AsyncSampleLoader();
    ~AsyncSampleLoader() override;

    AsyncSampleLoader(const AsyncSampleLoader&) = delete;
    AsyncSampleLoader& operator=(const AsyncSampleLoader&) = delete;

    // Enqueues an audio file for asynchronous analysis into targetSlot (slotIndex: 0=A, 1=B).
    // Returns false if targetSlot is null or file does not exist.
    bool enqueueFile(int slotIndex,
                     LockFreeSampleSlot* targetSlot,
                     const juce::File& file,
                     bool forceModalMode = false,
                     float transientMs = 25.0f,
                     float trimStart = 0.0f,
                     float trimEnd = 1.0f,
                     LockFreeRawSampleSlot* targetRawSlot = nullptr);

    // Enqueues raw audio file bytes (e.g. from drag-and-drop) for asynchronous analysis.
    bool enqueueMemory(int slotIndex,
                       LockFreeSampleSlot* targetSlot,
                       const void* data,
                       size_t numBytes,
                       const juce::String& nameHint,
                       bool forceModalMode = false,
                       float transientMs = 25.0f,
                       float trimStart = 0.0f,
                       float trimEnd = 1.0f,
                       LockFreeRawSampleSlot* targetRawSlot = nullptr);

    // Stops background thread cleanly (also called automatically by destructor).
    void stopLoader();

    // Clears cached error & duration metadata for a slot.
    void clearSlotMeta(int slotIndex);

    // Message-thread polling accessors (lock-free atomics / metadata mutex)
    [[nodiscard]] uint64_t getTotalCompletions() const noexcept {
        return mTotalCompletions.load(std::memory_order_acquire);
    }

    [[nodiscard]] uint64_t getSlotCompletionCount(int slotIndex) const noexcept {
        if (slotIndex < 0 || slotIndex >= static_cast<int>(kNumSampleSlots)) {
            return 0;
        }
        return mSlotCompletions[static_cast<size_t>(slotIndex)].load(std::memory_order_acquire);
    }

    [[nodiscard]] bool isBusy() const noexcept {
        return mBusy.load(std::memory_order_acquire);
    }

    [[nodiscard]] juce::String getSlotLastError(int slotIndex) const;
    [[nodiscard]] float getSlotDurationSec(int slotIndex) const noexcept;

private:
    struct Request {
        int                    slotIndex      { 0 };
        LockFreeSampleSlot*    targetSlot     { nullptr };
        LockFreeRawSampleSlot* targetRawSlot  { nullptr };
        bool                   isMemory       { false };
        bool                  forceModalMode { false };
        float                 transientMs    { 25.0f };
        float                 trimStart      { 0.0f };
        float                 trimEnd        { 1.0f };
        juce::File            file;
        juce::String          nameHint;
        std::vector<uint8_t>  memoryBytes;
    };

    void run() override;
    bool pushRequest(Request&& req);

    std::mutex            mQueueMutex;
    std::deque<Request>   mQueue;
    mutable std::mutex    mMetaMutex;
    std::array<juce::String, kNumSampleSlots> mSlotErrors {};
    std::array<std::atomic<float>, kNumSampleSlots> mSlotDurationsSec {};
    std::atomic<bool>     mBusy { false };
    std::atomic<uint64_t> mTotalCompletions { 0 };
    std::array<std::atomic<uint64_t>, kNumSampleSlots> mSlotCompletions {};
};

} // namespace braun::hx64
