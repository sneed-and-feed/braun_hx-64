#pragma once

#include "Parameters.h"
#include "PluginProcessor.h"
#include "LookAndFeel/NeoBraunLookAndFeel.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_data_structures/juce_data_structures.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class BRAUN_HX64AudioProcessorEditor : public juce::AudioProcessorEditor,
                                       private juce::AudioProcessorValueTreeState::Listener,
                                       private juce::Timer
{
public:
    explicit BRAUN_HX64AudioProcessorEditor(BRAUN_HX64AudioProcessor& processor);
    ~BRAUN_HX64AudioProcessorEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void parentHierarchyChanged() override;
    void mouseDown(const juce::MouseEvent& e) override;

    // Native vs WebView2 GUI mode switching & persistence
    [[nodiscard]] bool isNativeModeActive() const noexcept { return useNativeUI; }
    void setNativeMode(bool native);
    static juce::File getSettingsFile();
    static bool loadPersistedNativeUIPreference();
    static void savePersistedNativeUIPreference(bool native);

    // Native UI control slots
    struct KnobSlot {
        juce::String paramId;
        juce::Slider slider;
        juce::Label nameLabel;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    struct ToggleSlot {
        juce::String paramId;
        juce::ToggleButton button;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> attachment;
    };

    struct ComboSlot {
        juce::String paramId;
        juce::Label label;
        juce::ComboBox comboBox;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> attachment;
    };

private:
    // APVTS listener & 30 Hz UI timer
    void parameterChanged(const juce::String& parameterID, float newValue) override;
    void timerCallback() override;

    void registerParameterListeners();
    void unregisterParameterListeners();
    void ensureHwndStyles();
    void showParameterContextMenu(const juce::String& paramId, juce::Point<int> screenPos);

#if JUCE_WEB_BROWSER
    static juce::WebBrowserComponent::Options createWebOptions(BRAUN_HX64AudioProcessorEditor& editor);
    std::optional<juce::WebBrowserComponent::Resource> getResource(const juce::String& url);

    // 14 Outgoing WebView2 -> C++ Event Handlers
    void handleParamChangeFromWeb(const juce::var& data);
    void handleNoteEventFromWeb(const juce::var& data);
    void handlePercTriggerFromWeb(const juce::var& data);
    void handleWobbleRateSwitchFromWeb(const juce::var& data);
    void handleMsegUpdateFromWeb(const juce::var& data);
    void handlePartialMaskUpdateFromWeb(const juce::var& data);
    void handleSeqStepUpdateFromWeb(const juce::var& data);
    void handleSeqCommandFromWeb(const juce::var& data);
    void handleBassSlotToneFromWeb(const juce::var& data);
    void handleBassSlotCaptureFromWeb(const juce::var& data);
    void handleOpenSampleDialogFromWeb(const juce::var& data);
    void handleLoadSampleBase64FromWeb(const juce::var& data);
    void handleReanalyzeSampleSlotFromWeb(const juce::var& data);
    void handleClearSampleSlotFromWeb(const juce::var& data);
    void handleUpdateSampleCurvesFromWeb(const juce::var& data);
    void handleRawSampleConfigFromWeb(const juce::var& data);
    void handleStartRecordingFromWeb();
    void handleStopRecordingFromWeb();
    void handleExportLoopFromWeb(const juce::var& data);
    void handleShowContextMenuFromWeb(const juce::var& data);

    // 7 Incoming C++ -> WebView2 Event Senders
    void sendParameterUpdateToWeb(const juce::String& apvtsId, float newValue);
    void sendPresetListToWeb();
    void sendTelemetryToWeb();
    void sendSampleSlotStateToWeb(int slot);
    void sendSeqStateToWeb();
    void sendMsegStateToWeb(int wobbleIdx);
    void sendRecordingStateToWeb();
    void sendRawSampleConfigToWeb();
    void syncAllStateToWeb();
#endif

    // Pure-JUCE Neo-Braun Native Fallback UI
    void setupNativeControls();
    void updateNativeControlVisibility();
    void layoutNativeControls();
    void drawNativeChassis(juce::Graphics& g, juce::Rectangle<int> bounds);
    void drawNativeSpectrumDisplay(juce::Graphics& g, juce::Rectangle<int> area);
    KnobSlot* addNativeKnob(const juce::String& paramId, const juce::String& label, juce::Colour accent);
    ToggleSlot* addNativeToggle(const juce::String& paramId, const juce::String& label);
    ComboSlot* addNativeCombo(const juce::String& paramId, const juce::String& label, const juce::StringArray& choices);

    BRAUN_HX64AudioProcessor& processorRef;
    braun::hx64::NeoBraunLookAndFeel neoBraunLookAndFeel;
    bool useNativeUI { false };

#if JUCE_WEB_BROWSER
    std::unique_ptr<juce::WebBrowserComponent> webComponent;
    std::unique_ptr<juce::FileChooser> activeFileChooser;
    bool initialSyncDone { false };
    uint32_t mLastSyncedEpoch { 0 };
    std::array<uint64_t, braun::hx64::kNumSampleSlots> mLastSlotCompletions { 0, 0 };
    bool mLastRecordingFlag { false };
    bool mLastExportingFlag { false };

    // Coalescing dirty buffers for all 88 APVTS parameters
    std::array<std::atomic<float>, braun::hx64::kNumApvtsParameters> pendingParamValues {};
    std::array<std::atomic<bool>, braun::hx64::kNumApvtsParameters> paramDirty {};
    std::atomic<int> mSuppressEchoParamIndex { -1 };

    // 30 Hz -> 2 Hz idle telemetry throttle counters
    int silentFrameCounter { 0 };
    int silentTelemetryCounter { 0 };
#endif

    bool hwndStylesConfigured { false };
    int hwndCheckCounter { 0 };
    braun::hx64::VisualizerFrame latestTelemetryFrame {};
    juce::Rectangle<int> nativeSpectrumBounds {};

    // Native fallback header & audition widgets
    juce::TextButton powerButton;
    juce::TextButton playButton;
    juce::TextButton prevPresetBtn;
    juce::ComboBox presetComboBox;
    juce::TextButton nextPresetBtn;
    juce::TextButton recordButton;
    juce::TextButton exportLoopButton;
#if JUCE_WEB_BROWSER
    juce::TextButton viewModeButton;
#endif
    std::array<juce::TextButton, braun::hx64::kNumPercLanes> percTrigButtons;

    std::vector<std::unique_ptr<KnobSlot>> nativeKnobs;
    std::vector<std::unique_ptr<ToggleSlot>> nativeToggles;
    std::vector<std::unique_ptr<ComboSlot>> nativeCombos;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BRAUN_HX64AudioProcessorEditor)
};
