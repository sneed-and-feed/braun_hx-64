#include <juce_core/system/juce_TargetPlatform.h>

#if JucePlugin_Build_Standalone

#include "StandaloneAudioGuard.h"

#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

namespace braun::hx64::standalone {

class Hx64StandalonePluginHolder final : public juce::StandalonePluginHolder {
public:
    Hx64StandalonePluginHolder(juce::PropertySet* settingsToUse,
                               bool takeOwnershipOfSettings,
                               const juce::String& preferredDefaultDeviceName,
                               const juce::AudioDeviceManager::AudioDeviceSetup* preferredSetupOptions,
                               const juce::Array<PluginInOuts>& channels,
                               bool shouldAutoOpenMidiDevices)
        // Pass {0, 0} dummy channel config and nullptr settings to base constructor so JUCE's
        // base init() performs a zero-channel no-op without opening raw uncompensated WASAPI devices.
        : juce::StandalonePluginHolder(nullptr,
                                       false,
                                       preferredDefaultDeviceName,
                                       preferredSetupOptions,
                                       juce::Array<PluginInOuts>{ PluginInOuts{ 0, 0 } },
                                       shouldAutoOpenMidiDevices) {
        stopPlaying();

        // Restore real channel configuration & feedback-loop protection flag
        channelConfiguration = channels;
        processorHasPotentialFeedbackLoop = (getNumInputChannels() > 0 && getNumOutputChannels() > 0);

        // Wrap separate-clock Windows audio device types (WASAPI Shared/LowLatency/Exclusive & DirectSound)
        // with lock-free Hermite drift-compensated duplex bridges before opening any hardware device.
        installDriftCompensatedDeviceTypes(deviceManager);

        // Attach persistent user settings and open the configured audio/MIDI devices exactly once
        settings.set(settingsToUse, takeOwnershipOfSettings);

        const int inChannels = getNumInputChannels();
        const bool audioInputRequired = (inChannels > 0);

        auto finishBoot = [this, preferredDefaultDeviceName](bool enableInput) {
            reloadAudioDeviceState(enableInput, preferredDefaultDeviceName, options.get());
            reloadPluginState();
            startPlaying();

            mRecoveryController = std::make_unique<StandaloneAudioRecoveryController>(
                deviceManager,
                [this] {
                    if (processor != nullptr) {
                        processor->reset();
                    }
                });
        };

        if (audioInputRequired
            && juce::RuntimePermissions::isRequired(juce::RuntimePermissions::recordAudio)
            && !juce::RuntimePermissions::isGranted(juce::RuntimePermissions::recordAudio)) {
            juce::RuntimePermissions::request(juce::RuntimePermissions::recordAudio, finishBoot);
        } else {
            finishBoot(audioInputRequired);
        }
    }

    ~Hx64StandalonePluginHolder() override {
        mRecoveryController.reset();
    }

private:
    WindowsAudioProcessGuard mProcessGuard;
    std::unique_ptr<StandaloneAudioRecoveryController> mRecoveryController;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Hx64StandalonePluginHolder)
};

class Hx64StandaloneFilterApp final : public juce::JUCEApplication {
public:
    Hx64StandaloneFilterApp() {
        juce::PropertiesFile::Options opts;
        opts.applicationName     = juce::CharPointer_UTF8(JucePlugin_Name);
        opts.filenameSuffix      = ".settings";
        opts.osxLibrarySubFolder = "Application Support";
#if JUCE_LINUX || JUCE_BSD
        opts.folderName          = "~/.config";
#else
        opts.folderName          = "";
#endif
        mAppProperties.setStorageParameters(opts);
    }

    const juce::String getApplicationName() override { return juce::CharPointer_UTF8(JucePlugin_Name); }
    const juce::String getApplicationVersion() override { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override { return true; }
    void anotherInstanceStarted(const juce::String&) override {}

    std::unique_ptr<juce::StandalonePluginHolder> createPluginHolder() {
        constexpr bool autoOpenMidi = true;

#ifdef JucePlugin_PreferredChannelConfigurations
        constexpr juce::StandalonePluginHolder::PluginInOuts channels[] { JucePlugin_PreferredChannelConfigurations };
        const juce::Array<juce::StandalonePluginHolder::PluginInOuts> channelConfig(channels, juce::numElementsInArray(channels));
#else
        const juce::Array<juce::StandalonePluginHolder::PluginInOuts> channelConfig;
#endif

        juce::AudioDeviceManager::AudioDeviceSetup defaultSetup {};
        defaultSetup.sampleRate = 48000.0;
        defaultSetup.bufferSize = 512;

        return std::make_unique<Hx64StandalonePluginHolder>(mAppProperties.getUserSettings(),
                                                            false,
                                                            juce::String{},
                                                            &defaultSetup,
                                                            channelConfig,
                                                            autoOpenMidi);
    }

    juce::StandaloneFilterWindow* createWindow() {
        if (juce::Desktop::getInstance().getDisplays().displays.isEmpty()) {
            jassertfalse;
            return nullptr;
        }

        return new juce::StandaloneFilterWindow(
            getApplicationName(),
            juce::LookAndFeel::getDefaultLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId),
            createPluginHolder());
    }

    static void fitWindowToPrimaryWorkArea(juce::StandaloneFilterWindow& window) {
        const auto* primaryDisplay = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        if (primaryDisplay == nullptr || primaryDisplay->userArea.isEmpty()) {
            return;
        }

        const auto workArea = primaryDisplay->userArea;
        const juce::BorderSize<int> frame =
            (window.getPeer() != nullptr) ? window.getPeer()->getFrameSize() : juce::BorderSize<int>{};

        const int maxW = std::max(320, workArea.getWidth() - frame.getLeftAndRight());
        const int maxH = std::max(240, workArea.getHeight() - frame.getTopAndBottom());

        if (auto* constrainer = window.getConstrainer()) {
            const int safeMinW = std::clamp(constrainer->getMinimumWidth(), std::min(320, maxW), maxW);
            const int safeMinH = std::clamp(constrainer->getMinimumHeight(), std::min(240, maxH), maxH);
            constrainer->setMinimumSize(safeMinW, safeMinH);
        }

        const auto curBounds = window.getBounds();
        const int targetW = std::clamp(curBounds.getWidth(), std::min(320, maxW), maxW);
        const int targetH = std::clamp(curBounds.getHeight(), std::min(240, maxH), maxH);

        const int x = workArea.getX() + frame.getLeft() + std::max(0, (maxW - targetW) / 2);
        const int y = workArea.getY() + frame.getTop() + std::max(0, (maxH - targetH) / 2);
        window.setBounds(x, y, targetW, targetH);
    }

    void initialise(const juce::String&) override {
        mMainWindow.reset(createWindow());
        if (mMainWindow != nullptr) {
#if JUCE_STANDALONE_FILTER_WINDOW_USE_KIOSK_MODE
            juce::Desktop::getInstance().setKioskModeComponent(mMainWindow.get(), false);
#else
            fitWindowToPrimaryWorkArea(*mMainWindow);
#endif
            mMainWindow->setVisible(true);
        } else {
            mHeadlessPluginHolder = createPluginHolder();
        }
    }

    void shutdown() override {
        mHeadlessPluginHolder.reset();
        mMainWindow.reset();
        mAppProperties.saveIfNeeded();
    }

    void systemRequestedQuit() override {
        if (mHeadlessPluginHolder != nullptr) {
            mHeadlessPluginHolder->savePluginState();
        }
        if (mMainWindow != nullptr && mMainWindow->pluginHolder != nullptr) {
            mMainWindow->pluginHolder->savePluginState();
        }

        if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents()) {
            juce::Timer::callAfterDelay(100, []() {
                if (auto* app = juce::JUCEApplicationBase::getInstance()) {
                    app->systemRequestedQuit();
                }
            });
        } else {
            quit();
        }
    }

private:
    juce::ApplicationProperties mAppProperties;
    std::unique_ptr<juce::StandaloneFilterWindow> mMainWindow;
    std::unique_ptr<juce::StandalonePluginHolder> mHeadlessPluginHolder;
};

} // namespace braun::hx64::standalone

JUCE_CREATE_APPLICATION_DEFINE(braun::hx64::standalone::Hx64StandaloneFilterApp)

#endif // JucePlugin_Build_Standalone
