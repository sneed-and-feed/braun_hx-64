#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "PluginEditor.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string_view>

#if JUCE_WINDOWS
#include <windows.h>
#endif

#if __has_include(<BinaryData.h>)
#include <BinaryData.h>
#define HX64_HAS_BINARY_DATA 1
#elif __has_include("BinaryData.h")
#include "BinaryData.h"
#define HX64_HAS_BINARY_DATA 1
#else
#define HX64_HAS_BINARY_DATA 0
#endif

namespace {

constexpr const char* kMinimalFallbackHtml = R"html(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<title>BRAUN HX-64 · Fallback Lab Console</title>
<style>
  body { margin: 0; background: #111215; color: #ECEBE4; font-family: "Segoe UI", sans-serif; display: flex; flex-direction: column; align-items: center; justify-content: center; height: 100vh; gap: 14px; }
  h1 { margin: 0; letter-spacing: 0.16em; font-size: 20px; }
  p { margin: 0; color: #8C8F99; font-size: 12px; }
  button { background: #EE592B; color: #FFF; border: none; padding: 8px 16px; border-radius: 3px; font-weight: 700; cursor: pointer; letter-spacing: 0.08em; }
</style>
</head>
<body>
  <h1>BRAUN HX-64</h1>
  <p>Web assets package not located on disk or embedded zip. Switch to the Native Neo-Braun UI below.</p>
  <button onclick="window.__JUCE__?.backend?.emitEvent('paramChange',{id:'toggleNativeUI',value:1})">SWITCH TO NATIVE UI</button>
</body>
</html>
)html";

[[nodiscard]] juce::String detectMimeType(const juce::String& path) {
    if (path.endsWithIgnoreCase(".html") || path.endsWithIgnoreCase(".htm")) return "text/html; charset=utf-8";
    if (path.endsWithIgnoreCase(".css"))  return "text/css; charset=utf-8";
    if (path.endsWithIgnoreCase(".js") || path.endsWithIgnoreCase(".mjs")) return "text/javascript; charset=utf-8";
    if (path.endsWithIgnoreCase(".json")) return "application/json; charset=utf-8";
    if (path.endsWithIgnoreCase(".svg"))  return "image/svg+xml";
    if (path.endsWithIgnoreCase(".png"))  return "image/png";
    if (path.endsWithIgnoreCase(".jpg") || path.endsWithIgnoreCase(".jpeg")) return "image/jpeg";
    if (path.endsWithIgnoreCase(".woff2")) return "font/woff2";
    if (path.endsWithIgnoreCase(".woff"))  return "font/woff";
    if (path.endsWithIgnoreCase(".ttf"))   return "font/ttf";
    if (path.endsWithIgnoreCase(".wasm"))  return "application/wasm";
    return "application/octet-stream";
}

} // namespace

// ============================================================================
// Persisted Native vs WebView2 Preference
// ============================================================================
juce::File BRAUN_HX64AudioProcessorEditor::getSettingsFile()
{
    const auto appData = juce::File::getSpecialLocation(juce::File::SpecialLocationType::userApplicationDataDirectory);
    return appData.getChildFile("Braun").getChildFile("HX64_settings.xml");
}

bool BRAUN_HX64AudioProcessorEditor::loadPersistedNativeUIPreference()
{
    const auto file = getSettingsFile();
    if (file.existsAsFile()) {
        if (const auto xml = juce::parseXML(file); xml != nullptr && xml->hasTagName("HX64_SETTINGS")) {
            return xml->getBoolAttribute("useNativeUI", false);
        }
    }
    return false;
}

void BRAUN_HX64AudioProcessorEditor::savePersistedNativeUIPreference(bool native)
{
    const auto file = getSettingsFile();
    file.getParentDirectory().createDirectory();
    juce::XmlElement xml("HX64_SETTINGS");
    xml.setAttribute("useNativeUI", native);
    xml.writeTo(file);
}

// ============================================================================
// Construction & Destruction
// ============================================================================
BRAUN_HX64AudioProcessorEditor::BRAUN_HX64AudioProcessorEditor(BRAUN_HX64AudioProcessor& processor)
    : AudioProcessorEditor(&processor),
      processorRef(processor)
{
    setLookAndFeel(&neoBraunLookAndFeel);
    setOpaque(true);

    setupNativeControls();

    const bool persistedNative = loadPersistedNativeUIPreference();

#if JUCE_WEB_BROWSER
    for (size_t i = 0; i < braun::hx64::kNumApvtsParameters; ++i) {
        pendingParamValues[i].store(0.0f, std::memory_order_relaxed);
        paramDirty[i].store(false, std::memory_order_relaxed);
    }

    webComponent = std::make_unique<juce::WebBrowserComponent>(createWebOptions(*this));
    webComponent->setOpaque(true);
    addAndMakeVisible(*webComponent);
    useNativeUI = persistedNative;
    webComponent->goToURL(juce::WebBrowserComponent::getResourceProviderRoot());
#else
    juce::ignoreUnused(persistedNative);
    useNativeUI = true;
#endif

    setNativeMode(useNativeUI);
    registerParameterListeners();

    juce::Rectangle<int> workArea(0, 0, 1280, 760);
    if (const auto* disp = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        disp != nullptr && !disp->userArea.isEmpty()) {
        workArea = disp->userArea;
    }
    const int initW = std::min(1400, std::max(760, workArea.getWidth() - 48));
    const int initH = std::min(860, std::max(540, workArea.getHeight() - 72));
    setSize(initW, initH);
    setResizable(true, true);
    setResizeLimits(720, 500, 2560, 1440);

    startTimerHz(30);
}

BRAUN_HX64AudioProcessorEditor::~BRAUN_HX64AudioProcessorEditor()
{
    stopTimer();
#if JUCE_WEB_BROWSER
    activeFileChooser.reset();
#endif
    unregisterParameterListeners();
    setLookAndFeel(nullptr);
}

void BRAUN_HX64AudioProcessorEditor::registerParameterListeners()
{
    for (const auto& meta : braun::hx64::getParameterMetadataTable()) {
        processorRef.getAPVTS().addParameterListener(meta.apvtsId, this);
    }
}

void BRAUN_HX64AudioProcessorEditor::unregisterParameterListeners()
{
    for (const auto& meta : braun::hx64::getParameterMetadataTable()) {
        processorRef.getAPVTS().removeParameterListener(meta.apvtsId, this);
    }
}

void BRAUN_HX64AudioProcessorEditor::parameterChanged(const juce::String& parameterID, float newValue)
{
#if JUCE_WEB_BROWSER
    const auto& table = braun::hx64::getParameterMetadataTable();
    for (size_t i = 0; i < table.size(); ++i) {
        if (parameterID == table[i].apvtsId) {
            if (mSuppressEchoParamIndex.load(std::memory_order_acquire) == static_cast<int>(i)) {
                break;
            }
            pendingParamValues[i].store(newValue, std::memory_order_relaxed);
            paramDirty[i].store(true, std::memory_order_release);
            break;
        }
    }
#else
    juce::ignoreUnused(parameterID, newValue);
#endif
}

// ============================================================================
// WebView2 Configuration, Resource Provider & IPC Bridge
// ============================================================================
#if JUCE_WEB_BROWSER
juce::WebBrowserComponent::Options BRAUN_HX64AudioProcessorEditor::createWebOptions(BRAUN_HX64AudioProcessorEditor& editor)
{
#if JUCE_WINDOWS
    _wputenv_s(
        L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS",
        L"--mute-audio "
        L"--disable-audio-output "
        L"--disable-web-midi "
        L"--disable-features=Translate,OptimizationHints,MediaRouter,InterestFeedContentSuggestions,CalculateNativeWinOcclusion"
    );
#endif

    // Inject all 88 APVTS values + currentProgram into window.__JUCE_INITIAL_PARAMS__
    juce::String initialParamsJson = "{\n";
    const auto& table = braun::hx64::getParameterMetadataTable();
    for (size_t i = 0; i < table.size(); ++i) {
        const auto& meta = table[i];
        float val = meta.defaultVal;
        if (std::string_view(meta.apvtsId) == "power_state") {
            val = editor.processorRef.isPower() ? 1.0f : 0.0f;
        } else if (auto* rawVal = editor.processorRef.getAPVTS().getRawParameterValue(meta.apvtsId)) {
            val = rawVal->load(std::memory_order_relaxed);
        }
        initialParamsJson += "  \"" + juce::String(meta.apvtsId) + "\": " + juce::String(val, 6) + ",\n";
    }
    initialParamsJson += "  \"currentProgram\": " + juce::String(editor.processorRef.getCurrentProgram()) + "\n";
    initialParamsJson += "}";

    const juce::String userScript =
        "window.__IS_JUCE__ = true;\n"
        "window.__JUCE_INITIAL_PARAMS__ = " + initialParamsJson + ";\n"
        "window.addEventListener('contextmenu', function(e) { if (!e.defaultPrevented) e.preventDefault(); }, false);";

    auto options = juce::WebBrowserComponent::Options{}
#if JUCE_WINDOWS
        .withBackend(juce::WebBrowserComponent::Options::Backend::webview2)
        .withWinWebView2Options(
            juce::WebBrowserComponent::Options::WinWebView2{}
                .withUserDataFolder(
                    juce::File::getSpecialLocation(juce::File::SpecialLocationType::tempDirectory)
                        .getChildFile("BraunHX64_WebView2"))
                .withBackgroundColour(braun::hx64::NeoBraunColours::chassis()))
#endif
        .withUserScript(userScript)
        .withNativeIntegrationEnabled()
        .withResourceProvider([&editor](const juce::String& url) {
            return editor.getResource(url);
        })
        .withEventListener("paramChange", [&editor](const juce::var& data) {
            editor.handleParamChangeFromWeb(data);
        })
        .withEventListener("noteEvent", [&editor](const juce::var& data) {
            editor.handleNoteEventFromWeb(data);
        })
        .withEventListener("percTrigger", [&editor](const juce::var& data) {
            editor.handlePercTriggerFromWeb(data);
        })
        .withEventListener("wobbleRateSwitch", [&editor](const juce::var& data) {
            editor.handleWobbleRateSwitchFromWeb(data);
        })
        .withEventListener("msegUpdate", [&editor](const juce::var& data) {
            editor.handleMsegUpdateFromWeb(data);
        })
        .withEventListener("partialMaskUpdate", [&editor](const juce::var& data) {
            editor.handlePartialMaskUpdateFromWeb(data);
        })
        .withEventListener("seqStepUpdate", [&editor](const juce::var& data) {
            editor.handleSeqStepUpdateFromWeb(data);
        })
        .withEventListener("seqCommand", [&editor](const juce::var& data) {
            editor.handleSeqCommandFromWeb(data);
        })
        .withEventListener("bassSlotTone", [&editor](const juce::var& data) {
            editor.handleBassSlotToneFromWeb(data);
        })
        .withEventListener("bassSlotCapture", [&editor](const juce::var& data) {
            editor.handleBassSlotCaptureFromWeb(data);
        })
        .withEventListener("openSampleDialog", [&editor](const juce::var& data) {
            editor.handleOpenSampleDialogFromWeb(data);
        })
        .withEventListener("loadSampleBase64", [&editor](const juce::var& data) {
            editor.handleLoadSampleBase64FromWeb(data);
        })
        .withEventListener("reanalyzeSampleSlot", [&editor](const juce::var& data) {
            editor.handleReanalyzeSampleSlotFromWeb(data);
        })
        .withEventListener("clearSampleSlot", [&editor](const juce::var& data) {
            editor.handleClearSampleSlotFromWeb(data);
        })
        .withEventListener("updateSampleCurves", [&editor](const juce::var& data) {
            editor.handleUpdateSampleCurvesFromWeb(data);
        })
        .withEventListener("rawSampleConfig", [&editor](const juce::var& data) {
            editor.handleRawSampleConfigFromWeb(data);
        })
        .withEventListener("startRecording", [&editor](const juce::var& /*data*/) {
            editor.handleStartRecordingFromWeb();
        })
        .withEventListener("stopRecording", [&editor](const juce::var& /*data*/) {
            editor.handleStopRecordingFromWeb();
        })
        .withEventListener("exportLoop", [&editor](const juce::var& data) {
            editor.handleExportLoopFromWeb(data);
        })
        .withEventListener("showContextMenu", [&editor](const juce::var& data) {
            editor.handleShowContextMenuFromWeb(data);
        });

    return options;
}

std::optional<juce::WebBrowserComponent::Resource> BRAUN_HX64AudioProcessorEditor::getResource(const juce::String& url)
{
    juce::String path = url;

    if (path.startsWithIgnoreCase("https://juce.backend/"))      path = path.substring(21);
    else if (path.startsWithIgnoreCase("http://juce.backend/"))  path = path.substring(20);
    else if (path.startsWithIgnoreCase("juce://juce.backend/"))  path = path.substring(20);
    else if (path.startsWithIgnoreCase("https://juce.backend"))  path = path.substring(20);
    else if (path.startsWithIgnoreCase("http://juce.backend"))   path = path.substring(19);
    else if (path.startsWithIgnoreCase("juce://juce.backend"))   path = path.substring(19);

    if (const int q = path.indexOfChar('?'); q >= 0) path = path.substring(0, q);
    if (const int h = path.indexOfChar('#'); h >= 0) path = path.substring(0, h);

    while (path.startsWithChar('/') || path.startsWithChar('\\') || path.startsWith("./")) {
        if (path.startsWith("./")) path = path.substring(2);
        else                       path = path.substring(1);
    }

    if (path.startsWithIgnoreCase("ui/")) {
        path = path.substring(3);
    }
    while (path.startsWithChar('/') || path.startsWithChar('\\')) {
        path = path.substring(1);
    }

    if (path.isEmpty()) {
        path = "index.html";
    }

    const juce::String decodedPath = juce::URL::removeEscapeChars(path);
    if (path.contains("..") || path.containsChar(':') ||
        decodedPath.contains("..") || decodedPath.containsChar(':')) {
        return std::nullopt;
    }

    const juce::String mimeType = detectMimeType(path);

    // 1. Check disk ui/ first for live development iteration
    auto checkDiskFile = [&](const juce::File& baseDir) -> std::optional<juce::WebBrowserComponent::Resource> {
        if (!baseDir.isDirectory()) return std::nullopt;
        const juce::File file = baseDir.getChildFile(path);
        if (file.isAChildOf(baseDir) && file.existsAsFile()) {
            juce::MemoryBlock mb;
            if (file.loadFileAsData(mb)) {
                std::vector<std::byte> bytes(mb.getSize());
                if (mb.getSize() > 0) {
                    std::memcpy(bytes.data(), mb.getData(), mb.getSize());
                }
                return juce::WebBrowserComponent::Resource { std::move(bytes), mimeType };
            }
        }
        return std::nullopt;
    };

    const juce::File cwd = juce::File::getCurrentWorkingDirectory();
    if (auto res = checkDiskFile(cwd.getChildFile("ui"))) return res;
    if (auto res = checkDiskFile(cwd.getChildFile("braun_hx-64/ui"))) return res;

    auto exeDir = juce::File::getSpecialLocation(juce::File::SpecialLocationType::currentExecutableFile).getParentDirectory();
    for (int depth = 0; depth < 6; ++depth) {
        if (auto res = checkDiskFile(exeDir.getChildFile("ui"))) return res;
        if (auto res = checkDiskFile(exeDir.getChildFile("braun_hx-64/ui"))) return res;
        exeDir = exeDir.getParentDirectory();
    }

    // 2. Unpack embedded BraunHx64WebAssets zip (BinaryData::web_assets_hx64_zip)
#if HX64_HAS_BINARY_DATA
    int zipSize = 0;
    const char* zipData = BinaryData::getNamedResource("web_assets_hx64_zip", zipSize);

    if (zipData != nullptr && zipSize > 0) {
        juce::MemoryInputStream memStream(zipData, static_cast<size_t>(zipSize), false);
        juce::ZipFile zip(memStream);

        juce::String normalizedPath = path.replaceCharacter('\\', '/');
        while (normalizedPath.startsWithChar('/') || normalizedPath.startsWith("./")) {
            if (normalizedPath.startsWith("./")) normalizedPath = normalizedPath.substring(2);
            else                                 normalizedPath = normalizedPath.substring(1);
        }
        if (normalizedPath.startsWithIgnoreCase("ui/")) {
            normalizedPath = normalizedPath.substring(3);
        }

        int entryIndex = zip.getIndexOfFileName(normalizedPath);
        if (entryIndex < 0) {
            for (int i = 0; i < zip.getNumEntries(); ++i) {
                if (const auto* entry = zip.getEntry(i); entry != nullptr) {
                    juce::String name = entry->filename.replaceCharacter('\\', '/');
                    while (name.startsWithChar('/') || name.startsWith("./")) {
                        if (name.startsWith("./")) name = name.substring(2);
                        else                       name = name.substring(1);
                    }
                    if (name.startsWithIgnoreCase("ui/")) {
                        name = name.substring(3);
                    }
                    if (name.equalsIgnoreCase(normalizedPath)) {
                        entryIndex = i;
                        break;
                    }
                }
            }
        }

        if (entryIndex >= 0) {
            if (const auto* entry = zip.getEntry(entryIndex); entry != nullptr) {
                if (std::unique_ptr<juce::InputStream> stream(zip.createStreamForEntry(*entry)); stream != nullptr) {
                    juce::MemoryBlock mb;
                    stream->readIntoMemoryBlock(mb, -1);
                    std::vector<std::byte> bytes(mb.getSize());
                    if (mb.getSize() > 0) {
                        std::memcpy(bytes.data(), mb.getData(), mb.getSize());
                    }
                    return juce::WebBrowserComponent::Resource { std::move(bytes), mimeType };
                }
            }
        }
    }
#endif

    // 3. Minimal Neo-Braun HTML fallback
    if (path.equalsIgnoreCase("index.html")) {
        const size_t len = std::strlen(kMinimalFallbackHtml);
        std::vector<std::byte> bytes(len);
        std::memcpy(bytes.data(), kMinimalFallbackHtml, len);
        return juce::WebBrowserComponent::Resource { std::move(bytes), mimeType };
    }

    return std::nullopt;
}

// ----------------------------------------------------------------------------
// 14 Outgoing WebView2 -> C++ Event Handlers
// ----------------------------------------------------------------------------
void BRAUN_HX64AudioProcessorEditor::handleParamChangeFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;

    const juce::String id = data.getProperty("id", "").toString();
    const float val = static_cast<float>(data.getProperty("value", 0.0));
    if (id.isEmpty()) return;

    if (id.equalsIgnoreCase("requestSync") || id.equalsIgnoreCase("requestState")) {
        syncAllStateToWeb();
        initialSyncDone = true;
        mLastSyncedEpoch = processorRef.getStateSyncEpoch();
        return;
    }

    if (id.equalsIgnoreCase("toggleNativeUI") ||
        id.equalsIgnoreCase("switchToNativeUI") ||
        id.equalsIgnoreCase("nativeUI") ||
        id.equalsIgnoreCase("switchUI")) {
        setNativeMode(true);
        return;
    }

    if (id == "currentProgram" || id == "preset") {
        processorRef.setCurrentProgram(static_cast<int>(std::round(val)));
        syncAllStateToWeb();
        mLastSyncedEpoch = processorRef.getStateSyncEpoch();
        return;
    }

    if (id == "resetPreset") {
        processorRef.resetToCurrentPreset();
        syncAllStateToWeb();
        mLastSyncedEpoch = processorRef.getStateSyncEpoch();
        return;
    }

    if (id == "resetInit") {
        processorRef.resetToBlankInit();
        syncAllStateToWeb();
        mLastSyncedEpoch = processorRef.getStateSyncEpoch();
        return;
    }

    if (id == "power_state" || id == "power" || id == "powerState") {
        processorRef.setPower(val > 0.5f);
        mLastSyncedEpoch = processorRef.getStateSyncEpoch();
        return;
    }

    const auto& table = braun::hx64::getParameterMetadataTable();
    for (size_t i = 0; i < table.size(); ++i) {
        const auto& meta = table[i];
        if (id == meta.apvtsId) {
            if (auto* param = processorRef.getAPVTS().getParameter(meta.apvtsId)) {
                float targetVal = val;
                if (meta.unit != nullptr && std::string_view(meta.unit) == "%"
                    && meta.maxVal <= 1.0f && targetVal > 1.0f) {
                    targetVal *= 0.01f;
                }
                const float clamped = std::clamp(targetVal, meta.minVal, meta.maxVal);
                const float norm = meta.isChoice
                                       ? param->convertTo0to1(std::round(clamped))
                                       : param->convertTo0to1(clamped);
                mSuppressEchoParamIndex.store(static_cast<int>(i), std::memory_order_release);
                param->setValueNotifyingHost(std::clamp(norm, 0.0f, 1.0f));
                mSuppressEchoParamIndex.store(-1, std::memory_order_release);
            }
            break;
        }
    }
}

void BRAUN_HX64AudioProcessorEditor::handleNoteEventFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;

    const juce::String type = data.getProperty("type", "").toString();
    if (type.equalsIgnoreCase("allNotesOff") || type.equalsIgnoreCase("panic")) {
        processorRef.triggerAllNotesOff();
        return;
    }

    const int midi = data.hasProperty("midi")
                         ? static_cast<int>(data.getProperty("midi", 36))
                         : static_cast<int>(data.getProperty("note", 36));
    const float velocity = static_cast<float>(data.getProperty("velocity", 0.9));

    const bool isOn = data.hasProperty("isOn")
                          ? static_cast<bool>(data.getProperty("isOn", false))
                          : (type.equalsIgnoreCase("on") || type.equalsIgnoreCase("noteOn"));

    if (isOn) {
        if (!processorRef.isPower()) {
            processorRef.setPower(true);
            sendParameterUpdateToWeb("power_state", 1.0f);
            mLastSyncedEpoch = processorRef.getStateSyncEpoch();
        }
        processorRef.triggerNoteOn(midi, std::clamp(velocity, 0.05f, 1.0f));
    } else {
        processorRef.triggerNoteOff(midi);
    }
}

void BRAUN_HX64AudioProcessorEditor::handlePercTriggerFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;

    const int lane = static_cast<int>(data.getProperty("lane", 0));
    const float vel = static_cast<float>(data.getProperty("velocity", 0.9));
    const float pitchLock = static_cast<float>(data.getProperty("pitchLock", 0.0));
    const float timbreLock = static_cast<float>(data.getProperty("timbreLock", 0.0));
    const float morphLock = static_cast<float>(data.getProperty("morphLock", -1.0));

    if (!processorRef.isPower()) {
        processorRef.setPower(true);
        sendParameterUpdateToWeb("power_state", 1.0f);
        mLastSyncedEpoch = processorRef.getStateSyncEpoch();
    }
    processorRef.triggerPercLane(lane, vel, pitchLock, timbreLock, morphLock);
}

void BRAUN_HX64AudioProcessorEditor::handleWobbleRateSwitchFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;

    const int wobbleIdx = data.hasProperty("wobbleIndex")
                              ? static_cast<int>(data.getProperty("wobbleIndex", 0))
                              : (data.hasProperty("msegIndex")
                                     ? static_cast<int>(data.getProperty("msegIndex", 0))
                                     : static_cast<int>(data.getProperty("index", 0)));
    const int rateDiv = static_cast<int>(data.getProperty("rateDiv", 8));
    processorRef.switchWobbleRate(wobbleIdx, rateDiv);
    mLastSyncedEpoch = processorRef.getStateSyncEpoch();
}

void BRAUN_HX64AudioProcessorEditor::handleMsegUpdateFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;

    const int wobbleIdx = data.hasProperty("wobbleIndex")
                              ? static_cast<int>(data.getProperty("wobbleIndex", 0))
                              : static_cast<int>(data.getProperty("index", 0));

    braun::hx64::MsegCurveData curve = processorRef.getMsegCurve(wobbleIdx);
    curve.isCustom = true;
    if (data.hasProperty("oneShot")) {
        curve.oneShot = static_cast<bool>(data.getProperty("oneShot", false));
    }

    const juce::var nodesVar = data.getProperty("nodes", juce::var());
    if (const auto* arr = nodesVar.getArray(); arr != nullptr && arr->size() >= 2) {
        const int count = std::min(static_cast<int>(braun::hx64::kMaxMsegNodes), arr->size());
        curve.numNodes = count;
        for (int i = 0; i < count; ++i) {
            const auto& n = (*arr)[i];
            if (n.isObject()) {
                auto& dst = curve.nodes[static_cast<size_t>(i)];
                dst.time = std::clamp(static_cast<float>(n.getProperty("time", 0.0)), 0.0f, 1.0f);
                dst.value = std::clamp(static_cast<float>(n.getProperty("value", 0.0)), 0.0f, 1.0f);
                const float tens = n.hasProperty("curveTension")
                                       ? static_cast<float>(n.getProperty("curveTension", 0.0))
                                       : static_cast<float>(n.getProperty("tension", 0.0));
                dst.curveTension = std::clamp(tens, -1.0f, 1.0f);
            }
        }
        std::sort(curve.nodes.begin(), curve.nodes.begin() + count,
                  [](const braun::hx64::MsegNode& a, const braun::hx64::MsegNode& b) {
                      return a.time < b.time;
                  });
        curve.nodes[0].time = 0.0f;
        curve.nodes[static_cast<size_t>(count - 1)].time = 1.0f;
    }

    processorRef.setMsegCurve(wobbleIdx, curve);
    mLastSyncedEpoch = processorRef.getStateSyncEpoch();
}

void BRAUN_HX64AudioProcessorEditor::handlePartialMaskUpdateFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;
    const juce::var maskVar = data.getProperty("mask", juce::var());
    if (const auto* arr = maskVar.getArray(); arr != nullptr && !arr->isEmpty()) {
        std::array<float, braun::hx64::kNumBassPartials> mask {};
        mask.fill(1.0f);
        const size_t n = std::min(braun::hx64::kNumBassPartials, static_cast<size_t>(arr->size()));
        for (size_t i = 0; i < n; ++i) {
            mask[i] = std::clamp(static_cast<float>((*arr)[static_cast<int>(i)]), 0.0f, 1.0f);
        }
        processorRef.setPartialMask(mask);
        mLastSyncedEpoch = processorRef.getStateSyncEpoch();
    }
}

void BRAUN_HX64AudioProcessorEditor::handleSeqStepUpdateFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;

    const juce::String part = data.getProperty("part", "perc").toString();
    const bool isBass = part.equalsIgnoreCase("bass") || static_cast<bool>(data.getProperty("isBass", false));
    const int lane = isBass
                         ? (data.hasProperty("bassSlot")
                                ? static_cast<int>(data.getProperty("bassSlot", 0))
                                : static_cast<int>(data.getProperty("lane", 0)))
                         : static_cast<int>(data.getProperty("lane", 0));
    const int step = std::clamp(static_cast<int>(data.getProperty("step", 0)),
                                0, static_cast<int>(braun::hx64::kNumSeqSteps) - 1);

    const bool active = data.hasProperty("gate")
                            ? static_cast<bool>(data.getProperty("gate", false))
                            : static_cast<bool>(data.getProperty("active", false));
    const float velocity = static_cast<float>(data.getProperty("velocity", isBass ? 0.9 : 0.85));
    const int midiNote = data.hasProperty("midiNote")
                             ? static_cast<int>(data.getProperty("midiNote", 36))
                             : static_cast<int>(data.getProperty("note", 36));
    const bool glide = data.hasProperty("slide")
                           ? static_cast<bool>(data.getProperty("slide", false))
                           : static_cast<bool>(data.getProperty("glide", false));
    const bool accent = static_cast<bool>(data.getProperty("accent", false));
    const int rateLock = data.hasProperty("wobbleRateLock")
                             ? static_cast<int>(data.getProperty("wobbleRateLock", -1))
                             : static_cast<int>(data.getProperty("rateLock", -1));
    const float pitchLockSemi = static_cast<float>(data.getProperty("pitchLockSemi", 0.0));
    const float timbreLock = static_cast<float>(data.getProperty("timbreLock", 0.0));
    const float microTiming = static_cast<float>(data.getProperty("microTiming", 0.0));
    const float probability = static_cast<float>(data.getProperty("probability", 1.0));
    const bool tie = static_cast<bool>(data.getProperty("tie", false));

    processorRef.updateSeqStep(isBass, lane, step, active, velocity, midiNote, glide, accent,
                               rateLock, pitchLockSemi, timbreLock, microTiming, probability, tie);
    mLastSyncedEpoch = processorRef.getStateSyncEpoch();
}

void BRAUN_HX64AudioProcessorEditor::handleSeqCommandFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;

    const juce::String action = data.hasProperty("action")
                                    ? data.getProperty("action", "").toString()
                                    : data.getProperty("command", "").toString();
    const juce::String part = data.getProperty("part", "").toString();
    const int patternIdx = data.hasProperty("bars")
                               ? static_cast<int>(data.getProperty("bars", 1))
                               : static_cast<int>(data.getProperty("patternIndex", 0));

    int lane = 0;
    if ((action.equalsIgnoreCase("laneLength") || action.equalsIgnoreCase("setLaneLength"))
        && part.equalsIgnoreCase("bass") && data.hasProperty("bassSlot")) {
        const int slot = std::clamp(static_cast<int>(data.getProperty("bassSlot", 0)),
                                    0, static_cast<int>(braun::hx64::kNumBassSlots) - 1);
        lane = -(slot + 1);
    } else if (action.equalsIgnoreCase("clearSlot")) {
        lane = data.hasProperty("bassSlot")
                   ? static_cast<int>(data.getProperty("bassSlot", 0))
                   : static_cast<int>(data.getProperty("lane", 0));
    } else if (data.hasProperty("srcBar")) {
        lane = static_cast<int>(data.getProperty("srcBar", 0));
    } else if (data.hasProperty("bar")) {
        lane = static_cast<int>(data.getProperty("bar", 0));
    } else {
        lane = static_cast<int>(data.getProperty("lane", 0));
    }

    int pulses = static_cast<int>(data.getProperty("pulses", 4));
    if (action.equalsIgnoreCase("loopBar")) {
        pulses = data.hasProperty("enabled")
                     ? (static_cast<bool>(data.getProperty("enabled", false)) ? 1 : 0)
                     : static_cast<int>(data.getProperty("pulses", 0));
    }
    const int steps = data.hasProperty("dstBar")
                          ? static_cast<int>(data.getProperty("dstBar", 0))
                          : (data.hasProperty("length")
                                 ? static_cast<int>(data.getProperty("length", 16))
                                 : static_cast<int>(data.getProperty("steps", 16)));
    const int rotation = static_cast<int>(data.getProperty("rotation", 0));

    processorRef.executeSeqCommand(action, patternIdx, lane, pulses, steps, rotation);
    sendSeqStateToWeb();
    mLastSyncedEpoch = processorRef.getStateSyncEpoch();
}

void BRAUN_HX64AudioProcessorEditor::handleBassSlotToneFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;

    const int slot = std::clamp(static_cast<int>(data.getProperty("slot", 0)),
                                0, static_cast<int>(braun::hx64::kNumBassSlots) - 1);
    auto pat = std::make_unique<braun::hx64::GroovePattern>();
    processorRef.copyGroovePattern(*pat);
    auto tone = pat->bassTones[static_cast<size_t>(slot)];

    if (data.hasProperty("enabled"))          tone.enabled          = static_cast<bool>(data.getProperty("enabled", tone.enabled));
    if (data.hasProperty("solo"))             tone.solo             = static_cast<bool>(data.getProperty("solo", tone.solo));
    if (data.hasProperty("spectrumOverride")) tone.spectrumOverride = static_cast<int>(data.getProperty("spectrumOverride", tone.spectrumOverride));
    if (data.hasProperty("transposeSemi"))    tone.transposeSemi    = static_cast<int>(data.getProperty("transposeSemi", tone.transposeSemi));
    if (data.hasProperty("level"))            tone.level            = static_cast<float>(data.getProperty("level", tone.level));
    if (data.hasProperty("pan"))              tone.pan              = static_cast<float>(data.getProperty("pan", tone.pan));
    if (data.hasProperty("cutoffOffsetOct"))  tone.cutoffOffsetOct  = static_cast<float>(data.getProperty("cutoffOffsetOct", tone.cutoffOffsetOct));
    if (data.hasProperty("resOffset"))        tone.resOffset        = static_cast<float>(data.getProperty("resOffset", tone.resOffset));
    if (data.hasProperty("decayScale"))       tone.decayScale       = static_cast<float>(data.getProperty("decayScale", tone.decayScale));
    if (data.hasProperty("subBlend"))         tone.subBlend         = static_cast<float>(data.getProperty("subBlend", tone.subBlend));
    if (data.hasProperty("fmOffset"))         tone.fmOffset         = static_cast<float>(data.getProperty("fmOffset", tone.fmOffset));
    if (data.hasProperty("modalOffset"))      tone.modalOffset      = static_cast<float>(data.getProperty("modalOffset", tone.modalOffset));

    processorRef.updateBassSlotTone(slot, tone);
    mLastSyncedEpoch = processorRef.getStateSyncEpoch();
}

void BRAUN_HX64AudioProcessorEditor::handleBassSlotCaptureFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;

    const juce::String action = data.getProperty("action", "capture").toString().trim();
    const int slot = std::clamp(static_cast<int>(data.getProperty("slot", 0)),
                                0, static_cast<int>(braun::hx64::kNumBassSlots) - 1);
    if (action.equalsIgnoreCase("follow") || action.equalsIgnoreCase("clear")) {
        processorRef.clearCapturedBassSlotToFollowLive(slot);
    } else {
        processorRef.captureCurrentPatchToBassSlot(slot);
    }
    sendSeqStateToWeb();
    mLastSyncedEpoch = processorRef.getStateSyncEpoch();
}

void BRAUN_HX64AudioProcessorEditor::handleOpenSampleDialogFromWeb(const juce::var& data)
{
    int slot = 0;
    bool modalMode = false;
    if (data.isObject()) {
        slot = static_cast<int>(data.getProperty("slot", 0));
        if (data.hasProperty("modalMode")) {
            modalMode = static_cast<bool>(data.getProperty("modalMode", false));
        } else if (data.hasProperty("isModal")) {
            modalMode = static_cast<bool>(data.getProperty("isModal", false));
        } else {
            modalMode = data.getProperty("mode", "harmonic").toString().equalsIgnoreCase("modal");
        }
    }

    activeFileChooser = std::make_unique<juce::FileChooser>(
        slot == 0 ? "Load Audio Sample into Slot A (BRAUN HX-64)" : "Load Audio Sample into Slot B (BRAUN HX-64)",
        juce::File::getSpecialLocation(juce::File::userHomeDirectory),
        "*.wav;*.aiff;*.aif;*.flac;*.ogg;*.mp3");

    const auto chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    juce::Component::SafePointer<BRAUN_HX64AudioProcessorEditor> safeThis(this);
    activeFileChooser->launchAsync(chooserFlags, [safeThis, slot, modalMode](const juce::FileChooser& chooser) {
        if (safeThis == nullptr) return;
        const juce::File chosen = chooser.getResult();
        if (chosen.existsAsFile()) {
            safeThis->processorRef.requestSampleLoadFromFile(slot, chosen, modalMode);
        }
    });
}

void BRAUN_HX64AudioProcessorEditor::handleLoadSampleBase64FromWeb(const juce::var& data)
{
    if (!data.isObject()) return;

    const int slot = static_cast<int>(data.getProperty("slot", 0));
    const juce::String fileName = data.getProperty("fileName", "").toString();
    const juce::String base64 = data.getProperty("base64", "").toString();
    bool modalMode = false;
    if (data.hasProperty("modalMode")) {
        modalMode = static_cast<bool>(data.getProperty("modalMode", false));
    } else if (data.hasProperty("isModal")) {
        modalMode = static_cast<bool>(data.getProperty("isModal", false));
    } else {
        modalMode = data.getProperty("mode", "harmonic").toString().equalsIgnoreCase("modal");
    }

    processorRef.requestSampleLoadFromBase64(slot, fileName, base64, modalMode);
}

void BRAUN_HX64AudioProcessorEditor::handleReanalyzeSampleSlotFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;

    const int slot = static_cast<int>(data.getProperty("slot", 0));
    bool modalMode = false;
    if (data.hasProperty("modalMode")) {
        modalMode = static_cast<bool>(data.getProperty("modalMode", false));
    } else if (data.hasProperty("isModal")) {
        modalMode = static_cast<bool>(data.getProperty("isModal", false));
    } else {
        modalMode = data.getProperty("mode", "harmonic").toString().equalsIgnoreCase("modal");
    }

    const float transientMs = std::clamp(static_cast<float>(data.getProperty("transientMs", 25.0)), 5.0f, 80.0f);
    const float trimStart = std::clamp(static_cast<float>(data.getProperty("trimStart", 0.0)), 0.0f, 0.98f);
    const float trimEnd = std::clamp(static_cast<float>(data.getProperty("trimEnd", 1.0)), trimStart + 0.02f, 1.0f);

    processorRef.reanalyzeSampleSlot(slot, modalMode, transientMs, trimStart, trimEnd);
}

void BRAUN_HX64AudioProcessorEditor::handleClearSampleSlotFromWeb(const juce::var& data)
{
    const int slot = data.isObject() ? static_cast<int>(data.getProperty("slot", 0)) : 0;
    const int idx = (slot == 1) ? 1 : 0;
    processorRef.clearSampleSlot(idx);
    sendSampleSlotStateToWeb(idx);
    mLastSlotCompletions[static_cast<size_t>(idx)] = processorRef.getSlotCompletionCount(idx);
    mLastSyncedEpoch = processorRef.getStateSyncEpoch();
}

void BRAUN_HX64AudioProcessorEditor::handleUpdateSampleCurvesFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;
    const int slot = static_cast<int>(data.getProperty("slot", 0));
    const int idx = (slot == 1) ? 1 : 0;

    std::array<float, braun::hx64::kNumCurvePoints> pitchCurve {};
    std::array<float, braun::hx64::kNumCurvePoints> ampCurve {};
    pitchCurve.fill(0.0f);
    ampCurve.fill(1.0f);

    const juce::var pitchVar = data.hasProperty("pitchCurveSemi")
                                   ? data.getProperty("pitchCurveSemi", juce::var())
                                   : data.getProperty("pitchCurve", juce::var());
    if (const auto* arr = pitchVar.getArray(); arr != nullptr && !arr->isEmpty()) {
        const size_t n = std::min(braun::hx64::kNumCurvePoints, static_cast<size_t>(arr->size()));
        for (size_t i = 0; i < n; ++i) {
            pitchCurve[i] = std::clamp(static_cast<float>((*arr)[static_cast<int>(i)]), -24.0f, 24.0f);
        }
    }

    const juce::var ampVar = data.getProperty("ampCurve", juce::var());
    if (const auto* arr = ampVar.getArray(); arr != nullptr && !arr->isEmpty()) {
        const size_t n = std::min(braun::hx64::kNumCurvePoints, static_cast<size_t>(arr->size()));
        for (size_t i = 0; i < n; ++i) {
            ampCurve[i] = std::clamp(static_cast<float>((*arr)[static_cast<int>(i)]), 0.0f, 1.0f);
        }
    }

    processorRef.updateSampleCurves(idx, pitchCurve, ampCurve);
    mLastSlotCompletions[static_cast<size_t>(idx)] = processorRef.getSlotCompletionCount(idx);
    mLastSyncedEpoch = processorRef.getStateSyncEpoch();
}

void BRAUN_HX64AudioProcessorEditor::handleRawSampleConfigFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;

    auto cfg = processorRef.getRawSampleConfig();
    if (data.hasProperty("rawBlend")) {
        cfg.rawBlend = std::clamp(static_cast<float>(data.getProperty("rawBlend", cfg.rawBlend)), 0.0f, 1.0f);
    }
    if (data.hasProperty("combineMode")) {
        const int modeIdx = std::clamp(static_cast<int>(data.getProperty("combineMode", static_cast<int>(cfg.combineMode))),
                                       0, braun::hx64::kNumSampleCombineModes - 1);
        cfg.combineMode = static_cast<braun::hx64::SampleCombineMode>(modeIdx);
    }
    if (data.hasProperty("fxSend")) {
        cfg.fxSend = std::clamp(static_cast<float>(data.getProperty("fxSend", cfg.fxSend)), 0.0f, 1.0f);
    }
    if (data.hasProperty("loopEnabled")) {
        cfg.loopEnabled = static_cast<bool>(data.getProperty("loopEnabled", cfg.loopEnabled));
    }
    if (data.hasProperty("loopB")) {
        cfg.loopB = static_cast<bool>(data.getProperty("loopB", cfg.loopB));
    }
    if (data.hasProperty("keyTrack")) {
        cfg.keyTrack = static_cast<bool>(data.getProperty("keyTrack", cfg.keyTrack));
    }
    if (data.hasProperty("keyTrackB")) {
        cfg.keyTrackB = static_cast<bool>(data.getProperty("keyTrackB", cfg.keyTrackB));
    }
    if (data.hasProperty("gainA")) {
        cfg.gainA = std::clamp(static_cast<float>(data.getProperty("gainA", cfg.gainA)), 0.0f, 2.0f);
    }
    if (data.hasProperty("gainB")) {
        cfg.gainB = std::clamp(static_cast<float>(data.getProperty("gainB", cfg.gainB)), 0.0f, 2.0f);
    }
    if (data.hasProperty("tuneA")) {
        cfg.tuneA = std::clamp(static_cast<float>(data.getProperty("tuneA", cfg.tuneA)), -24.0f, 24.0f);
    }
    if (data.hasProperty("tuneB")) {
        cfg.tuneB = std::clamp(static_cast<float>(data.getProperty("tuneB", cfg.tuneB)), -24.0f, 24.0f);
    }
    if (data.hasProperty("swapRoles")) {
        cfg.swapRoles = static_cast<bool>(data.getProperty("swapRoles", cfg.swapRoles));
    }
    if (data.hasProperty("vocFocus")) {
        cfg.vocFocus = std::clamp(static_cast<float>(data.getProperty("vocFocus", cfg.vocFocus)), 0.0f, 1.0f);
    }
    if (data.hasProperty("vocShift")) {
        cfg.vocShift = std::clamp(static_cast<float>(data.getProperty("vocShift", cfg.vocShift)), -12.0f, 12.0f);
    }
    if (data.hasProperty("vocGrit")) {
        cfg.vocGrit = std::clamp(static_cast<float>(data.getProperty("vocGrit", cfg.vocGrit)), 0.0f, 1.0f);
    }

    processorRef.setRawSampleConfig(cfg);
    mLastSyncedEpoch = processorRef.getStateSyncEpoch();
}

void BRAUN_HX64AudioProcessorEditor::handleStartRecordingFromWeb()
{
    processorRef.startRecording();
    sendRecordingStateToWeb();
}

void BRAUN_HX64AudioProcessorEditor::handleStopRecordingFromWeb()
{
    processorRef.stopRecording();
    sendRecordingStateToWeb();
}

void BRAUN_HX64AudioProcessorEditor::handleExportLoopFromWeb(const juce::var& data)
{
    int bars = 4;
    if (data.isObject() && data.hasProperty("bars")) {
        bars = std::clamp(static_cast<int>(data.getProperty("bars", 4)), 1, 16);
    }
    processorRef.exportLoopWav(bars);
    sendRecordingStateToWeb();
}

void BRAUN_HX64AudioProcessorEditor::handleShowContextMenuFromWeb(const juce::var& data)
{
    if (!data.isObject()) return;
    const juce::String id = data.getProperty("id", "").toString();
    const int x = static_cast<int>(data.getProperty("x", 0));
    const int y = static_cast<int>(data.getProperty("y", 0));
    showParameterContextMenu(id, { x, y });
}

// ----------------------------------------------------------------------------
// 7 Incoming C++ -> WebView2 Event Senders
// ----------------------------------------------------------------------------
void BRAUN_HX64AudioProcessorEditor::sendParameterUpdateToWeb(const juce::String& apvtsId, float newValue)
{
    if (webComponent == nullptr) return;
    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    obj->setProperty("id", apvtsId);
    obj->setProperty("value", newValue);
    webComponent->emitEventIfBrowserIsVisible("paramUpdate", juce::var(obj.get()));
}

void BRAUN_HX64AudioProcessorEditor::sendPresetListToWeb()
{
    if (webComponent == nullptr) return;
    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    juce::Array<juce::var> list;
    const int count = processorRef.getNumPrograms();
    for (int i = 0; i < count; ++i) {
        juce::DynamicObject::Ptr item = new juce::DynamicObject();
        item->setProperty("index", i);
        item->setProperty("name", processorRef.getProgramName(i));
        list.add(juce::var(item.get()));
    }
    obj->setProperty("presets", list);
    obj->setProperty("currentIndex", processorRef.getCurrentProgram());
    webComponent->emitEventIfBrowserIsVisible("presetList", juce::var(obj.get()));
}

void BRAUN_HX64AudioProcessorEditor::sendSampleSlotStateToWeb(int slot)
{
    if (webComponent == nullptr) return;
    const int idx = (slot == 1) ? 1 : 0;

    auto dataPtr = std::make_unique<braun::hx64::SpectralSampleData>();
    auto& data = *dataPtr;
    juce::String slotName;
    processorRef.getSampleSlotData(idx, data, slotName);
    const auto editParams = processorRef.getSampleSlotEditParams(idx);
    const juce::String errMsg = processorRef.getSampleSlotError(idx);

    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    obj->setProperty("slot", idx);
    obj->setProperty("valid", data.valid);
    obj->setProperty("loaded", data.valid);
    obj->setProperty("name", slotName.isNotEmpty() ? slotName
                                                   : (idx == 0 ? juce::String("ANALYTICAL SAW / DROP AUDIO")
                                                               : juce::String("MODAL CHLADNI / DROP AUDIO")));
    obj->setProperty("isModal", data.valid ? data.isModalMode : editParams.modalMode);
    obj->setProperty("f0Hz", data.detectedF0Hz);
    obj->setProperty("detectedF0", data.detectedF0Hz);
    obj->setProperty("harmonicity", data.harmonicityScore);
    obj->setProperty("transientMs", editParams.transientMs);
    obj->setProperty("trimStart", editParams.trimStart);
    obj->setProperty("trimEnd", editParams.trimEnd);
    obj->setProperty("durationSec", editParams.durationSec);
    obj->setProperty("error", errMsg);

    if (data.valid) {
        juce::Array<juce::var> pitchArr;
        juce::Array<juce::var> ampArr;
        for (size_t i = 0; i < braun::hx64::kNumCurvePoints; ++i) {
            pitchArr.add(data.pitchCurveSemi[i]);
            ampArr.add(data.ampCurve[i]);
        }
        obj->setProperty("pitchCurveSemi", pitchArr);
        obj->setProperty("pitchCurve", pitchArr);
        obj->setProperty("ampCurve", ampArr);

        // Full-file 128-bin normalized peak waveform envelope (steady across crop drags)
        juce::Array<juce::var> waveArr;
        waveArr.ensureStorageAllocated(static_cast<int>(braun::hx64::kNumWaveformBins));
        for (size_t i = 0; i < braun::hx64::kNumWaveformBins; ++i) {
            waveArr.add(braun::hx64::safeClamp(data.waveformPreview[i], 0.0f, 1.0f, 0.0f));
        }
        obj->setProperty("waveformPreview", waveArr);

        // Downsampled 64-point transient waveform preview
        juce::Array<juce::var> trArr;
        const int trLen = std::clamp(data.transientLength, 0, static_cast<int>(braun::hx64::kMaxTransientSamples));
        for (int i = 0; i < 64; ++i) {
            float sampleVal = 0.0f;
            if (trLen > 0) {
                const int srcIdx = std::clamp((i * trLen) / 64, 0, trLen - 1);
                sampleVal = 0.5f * (data.transientL[static_cast<size_t>(srcIdx)]
                                  + data.transientR[static_cast<size_t>(srcIdx)]);
            }
            trArr.add(sampleVal);
        }
        obj->setProperty("transientPreview", trArr);

        // 32-band averaged spectral frame preview + 64-partial L/R midpoint snapshot
        juce::Array<juce::var> frame32;
        juce::Array<juce::var> frameL64;
        juce::Array<juce::var> frameR64;
        constexpr size_t midFrame = braun::hx64::kNumSpectralFrames / 4;
        for (size_t k = 0; k < braun::hx64::kNumBassPartials; ++k) {
            frameL64.add(data.ampL[midFrame][k]);
            frameR64.add(data.ampR[midFrame][k]);
        }
        for (size_t b = 0; b < 32; ++b) {
            const float avg = 0.25f * (data.ampL[midFrame][b * 2] + data.ampR[midFrame][b * 2]
                                     + data.ampL[midFrame][b * 2 + 1] + data.ampR[midFrame][b * 2 + 1]);
            frame32.add(std::clamp(avg * 1.4f, 0.0f, 1.0f));
        }
        obj->setProperty("framePreview", frame32);
        obj->setProperty("previewFrameL", frameL64);
        obj->setProperty("previewFrameR", frameR64);
    }

    webComponent->emitEventIfBrowserIsVisible("sampleSlotState", juce::var(obj.get()));
}

void BRAUN_HX64AudioProcessorEditor::sendSeqStateToWeb()
{
    if (webComponent == nullptr) return;
    auto pat = std::make_unique<braun::hx64::GroovePattern>();
    processorRef.copyGroovePattern(*pat);
    const int numBars = std::clamp(pat->numBars, 1, static_cast<int>(braun::hx64::kMaxSeqBars));
    const int totalSteps = std::clamp(numBars * static_cast<int>(braun::hx64::kStepsPerBar),
                                      static_cast<int>(braun::hx64::kStepsPerBar),
                                      static_cast<int>(braun::hx64::kNumSeqSteps));

    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    obj->setProperty("numBars", numBars);
    obj->setProperty("lengthSteps", std::clamp(pat->lengthSteps, 1, static_cast<int>(braun::hx64::kNumSeqSteps)));

    // Sparse active percussion steps (< 3 KB even at 32 bars / 512 steps)
    juce::Array<juce::var> percSparseArr;
    for (size_t l = 0; l < braun::hx64::kNumPercLanes; ++l) {
        for (int s = 0; s < totalSteps; ++s) {
            const auto& ps = pat->percLanes[l][static_cast<size_t>(s)];
            if (!ps.active) continue;
            juce::DynamicObject::Ptr stepObj = new juce::DynamicObject();
            stepObj->setProperty("lane", static_cast<int>(l));
            stepObj->setProperty("step", s);
            stepObj->setProperty("active", true);
            stepObj->setProperty("velocity", ps.velocity);
            stepObj->setProperty("microTiming", ps.microTiming);
            stepObj->setProperty("probability", ps.probability);
            stepObj->setProperty("pitchLockSemi", ps.pitchLockSemi);
            stepObj->setProperty("timbreLock", ps.timbreLock);
            percSparseArr.add(juce::var(stepObj.get()));
        }
    }
    obj->setProperty("percSparse", percSparseArr);

    // Sparse active or tied bass steps across all 4 independent bass slots
    juce::Array<juce::var> bassSparseArr;
    for (size_t slot = 0; slot < braun::hx64::kNumBassSlots; ++slot) {
        for (int s = 0; s < totalSteps; ++s) {
            const auto& bs = pat->bassSlots[slot][static_cast<size_t>(s)];
            if (!bs.gate && !bs.tie) continue;
            juce::DynamicObject::Ptr stepObj = new juce::DynamicObject();
            stepObj->setProperty("slot", static_cast<int>(slot));
            stepObj->setProperty("step", s);
            stepObj->setProperty("active", bs.gate || bs.tie);
            stepObj->setProperty("gate", bs.gate);
            stepObj->setProperty("note", bs.midiNote);
            stepObj->setProperty("midiNote", bs.midiNote);
            stepObj->setProperty("velocity", bs.velocity);
            stepObj->setProperty("glide", bs.slide);
            stepObj->setProperty("slide", bs.slide);
            stepObj->setProperty("accent", bs.accent);
            stepObj->setProperty("rateLock", bs.wobbleRateLock);
            stepObj->setProperty("wobbleRateLock", bs.wobbleRateLock);
            stepObj->setProperty("tie", bs.tie);
            bassSparseArr.add(juce::var(stepObj.get()));
        }
    }
    obj->setProperty("bassSparse", bassSparseArr);

    juce::Array<juce::var> lensArr;
    for (size_t l = 0; l < braun::hx64::kNumPercLanes; ++l) {
        lensArr.add(pat->percLaneLength[l]);
    }
    obj->setProperty("percLaneLength", lensArr);

    juce::Array<juce::var> bassSlotLenArr;
    juce::Array<juce::var> bassTonesArr;
    for (size_t slot = 0; slot < braun::hx64::kNumBassSlots; ++slot) {
        bassSlotLenArr.add(pat->bassSlotLength[slot]);
        const auto& t = pat->bassTones[slot];
        juce::DynamicObject::Ptr toneObj = new juce::DynamicObject();
        toneObj->setProperty("enabled", t.enabled);
        toneObj->setProperty("solo", t.solo);
        toneObj->setProperty("spectrumOverride", t.spectrumOverride);
        toneObj->setProperty("transposeSemi", t.transposeSemi);
        toneObj->setProperty("level", t.level);
        toneObj->setProperty("pan", t.pan);
        toneObj->setProperty("cutoffOffsetOct", t.cutoffOffsetOct);
        toneObj->setProperty("resOffset", t.resOffset);
        toneObj->setProperty("decayScale", t.decayScale);
        toneObj->setProperty("subBlend", t.subBlend);
        toneObj->setProperty("fmOffset", t.fmOffset);
        toneObj->setProperty("modalOffset", t.modalOffset);
        bassTonesArr.add(juce::var(toneObj.get()));
    }
    obj->setProperty("bassSlotLength", bassSlotLenArr);
    obj->setProperty("bassLength", pat->bassSlotLength[0]);
    obj->setProperty("bassTones", bassTonesArr);

    auto capBank = std::make_unique<braun::hx64::CapturedSlotPatchBank>();
    processorRef.copyCapturedSlotPatches(*capBank);
    juce::Array<juce::var> capturedArr;
    for (size_t slot = 0; slot < braun::hx64::kNumBassSlots; ++slot) {
        const auto& cap = (*capBank)[slot];
        juce::DynamicObject::Ptr capObj = new juce::DynamicObject();
        capObj->setProperty("active", cap.active);
        capObj->setProperty("name", cap.active ? juce::String::fromUTF8(cap.name.data()) : juce::String());
        capturedArr.add(juce::var(capObj.get()));
    }
    obj->setProperty("capturedSlots", capturedArr);
    obj->setProperty("selectedBar", processorRef.getSeqStartBar());
    obj->setProperty("loopSingleBar", processorRef.isSeqLoopSingleBar());

    webComponent->emitEventIfBrowserIsVisible("seqState", juce::var(obj.get()));
}

void BRAUN_HX64AudioProcessorEditor::sendMsegStateToWeb(int wobbleIdx)
{
    if (webComponent == nullptr) return;
    const int idx = (wobbleIdx == 1) ? 1 : 0;
    const auto curve = processorRef.getMsegCurve(idx);

    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    obj->setProperty("index", idx);
    obj->setProperty("oneShot", curve.oneShot);

    juce::Array<juce::var> nodesArr;
    const int count = std::clamp(curve.numNodes, 2, static_cast<int>(braun::hx64::kMaxMsegNodes));
    for (int i = 0; i < count; ++i) {
        const auto& n = curve.nodes[static_cast<size_t>(i)];
        juce::DynamicObject::Ptr nodeObj = new juce::DynamicObject();
        nodeObj->setProperty("time", n.time);
        nodeObj->setProperty("value", n.value);
        nodeObj->setProperty("tension", n.curveTension);
        nodeObj->setProperty("curveTension", n.curveTension);
        nodesArr.add(juce::var(nodeObj.get()));
    }
    obj->setProperty("nodes", nodesArr);

    webComponent->emitEventIfBrowserIsVisible("msegState", juce::var(obj.get()));
}

void BRAUN_HX64AudioProcessorEditor::sendRecordingStateToWeb()
{
    if (webComponent == nullptr) return;
    const bool rec = processorRef.isRecording();
    const bool exp = processorRef.isExportingLoop();
    mLastRecordingFlag = rec;
    mLastExportingFlag = exp;

    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    obj->setProperty("recording", rec);
    obj->setProperty("exporting", exp);
    obj->setProperty("lastRecordedFile", processorRef.getLastRecordedFile().getFileName());
    obj->setProperty("lastExportedFile", processorRef.getLastExportedLoopFile().getFileName());
    webComponent->emitEventIfBrowserIsVisible("recordingState", juce::var(obj.get()));
}

void BRAUN_HX64AudioProcessorEditor::sendRawSampleConfigToWeb()
{
    if (webComponent == nullptr) return;
    const auto cfg = processorRef.getRawSampleConfig();
    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    obj->setProperty("rawBlend", cfg.rawBlend);
    obj->setProperty("combineMode", static_cast<int>(cfg.combineMode));
    obj->setProperty("fxSend", cfg.fxSend);
    obj->setProperty("loopEnabled", cfg.loopEnabled);
    obj->setProperty("loopB", cfg.loopB);
    obj->setProperty("keyTrack", cfg.keyTrack);
    obj->setProperty("keyTrackB", cfg.keyTrackB);
    obj->setProperty("gainA", cfg.gainA);
    obj->setProperty("gainB", cfg.gainB);
    obj->setProperty("tuneA", cfg.tuneA);
    obj->setProperty("tuneB", cfg.tuneB);
    obj->setProperty("swapRoles", cfg.swapRoles);
    obj->setProperty("vocFocus", cfg.vocFocus);
    obj->setProperty("vocShift", cfg.vocShift);
    obj->setProperty("vocGrit", cfg.vocGrit);
    webComponent->emitEventIfBrowserIsVisible("rawSampleConfigState", juce::var(obj.get()));
}

void BRAUN_HX64AudioProcessorEditor::syncAllStateToWeb()
{
    if (webComponent == nullptr) return;

    const auto& table = braun::hx64::getParameterMetadataTable();
    for (const auto& meta : table) {
        if (std::string_view(meta.apvtsId) == "power_state") {
            sendParameterUpdateToWeb(meta.apvtsId, processorRef.isPower() ? 1.0f : 0.0f);
        } else if (auto* rawVal = processorRef.getAPVTS().getRawParameterValue(meta.apvtsId)) {
            sendParameterUpdateToWeb(meta.apvtsId, rawVal->load(std::memory_order_relaxed));
        }
    }
    sendParameterUpdateToWeb("currentProgram", static_cast<float>(processorRef.getCurrentProgram()));
    sendPresetListToWeb();
    sendMsegStateToWeb(0);
    sendMsegStateToWeb(1);
    sendSeqStateToWeb();
    sendSampleSlotStateToWeb(0);
    sendSampleSlotStateToWeb(1);
    sendRawSampleConfigToWeb();
    sendRecordingStateToWeb();

    mLastSlotCompletions[0] = processorRef.getSlotCompletionCount(0);
    mLastSlotCompletions[1] = processorRef.getSlotCompletionCount(1);
}

void BRAUN_HX64AudioProcessorEditor::sendTelemetryToWeb()
{
    if (webComponent == nullptr || !webComponent->isVisible()) return;

    const auto& f = latestTelemetryFrame;

    // Detect quiescence to throttle idle IPC traffic down to 2 Hz
    float peakEnergy = std::max(f.outputRmsL, f.outputRmsR);
    for (size_t i = 0; i < braun::hx64::kNumPercLanes; ++i) {
        peakEnergy = std::max(peakEnergy, f.percActivity[i]);
    }
    const bool isIdle = (!processorRef.isPower()) || (!f.seqPlaying && f.activeBassVoices == 0 && peakEnergy < 0.0005f);
    if (isIdle) {
        silentFrameCounter++;
        if (silentFrameCounter > 3) {
            silentTelemetryCounter++;
            if (silentTelemetryCounter < 15) {
                return;
            }
            silentTelemetryCounter = 0;
        }
    } else {
        silentFrameCounter = 0;
        silentTelemetryCounter = 0;
    }

    // Quantize 64 partials into uint8[64] Base64 & 256 scope samples into int8[256] Base64
    uint8_t partL[braun::hx64::kNumBassPartials];
    uint8_t partR[braun::hx64::kNumBassPartials];
    for (size_t i = 0; i < braun::hx64::kNumBassPartials; ++i) {
        partL[i] = static_cast<uint8_t>(std::round(std::clamp(f.partialEnergyL[i], 0.0f, 1.0f) * 255.0f));
        partR[i] = static_cast<uint8_t>(std::round(std::clamp(f.partialEnergyR[i], 0.0f, 1.0f) * 255.0f));
    }

    int8_t scopeL[braun::hx64::kScopeBufferSize];
    int8_t scopeR[braun::hx64::kScopeBufferSize];
    for (size_t i = 0; i < braun::hx64::kScopeBufferSize; ++i) {
        scopeL[i] = static_cast<int8_t>(std::round(std::clamp(f.scopeL[i], -1.0f, 1.0f) * 127.0f));
        scopeR[i] = static_cast<int8_t>(std::round(std::clamp(f.scopeR[i], -1.0f, 1.0f) * 127.0f));
    }

    juce::Array<juce::var> percArr;
    for (size_t i = 0; i < braun::hx64::kNumPercLanes; ++i) {
        percArr.add(f.percActivity[i]);
    }

    juce::DynamicObject::Ptr obj = new juce::DynamicObject();
    obj->setProperty("partialEnergyL", juce::Base64::toBase64(partL, sizeof(partL)));
    obj->setProperty("partialEnergyR", juce::Base64::toBase64(partR, sizeof(partR)));
    obj->setProperty("scopeL", juce::Base64::toBase64(scopeL, sizeof(scopeL)));
    obj->setProperty("scopeR", juce::Base64::toBase64(scopeR, sizeof(scopeR)));
    obj->setProperty("percActivity", percArr);
    obj->setProperty("wobble1Value", f.wobble1Value);
    obj->setProperty("wobble1Phase", f.wobble1Phase);
    obj->setProperty("wobble2Value", f.wobble2Value);
    obj->setProperty("wobble2Phase", f.wobble2Phase);
    obj->setProperty("lorenzNormX", f.lorenzNormX);
    obj->setProperty("lorenzNormY", f.lorenzNormY);
    obj->setProperty("lorenzNormZ", f.lorenzNormZ);
    obj->setProperty("duckGainReduction", f.duckGainReduction);
    obj->setProperty("ottGainReductionDb", f.ottGainReductionDb);
    obj->setProperty("outputRmsL", f.outputRmsL);
    obj->setProperty("outputRmsR", f.outputRmsR);
    obj->setProperty("currentSeqStep", f.currentSeqStep);
    obj->setProperty("seqPlaying", f.seqPlaying);
    obj->setProperty("activeBassVoices", f.activeBassVoices);
    obj->setProperty("activeMidiNote", f.activeMidiNote);
    obj->setProperty("isIdle", isIdle);

    webComponent->emitEventIfBrowserIsVisible("telemetryFrame", juce::var(obj.get()));
}
#endif

// ============================================================================
// 60 Hz UI Timer Loop
// ============================================================================
void BRAUN_HX64AudioProcessorEditor::timerCallback()
{
#if JUCE_WINDOWS
    if (!useNativeUI) {
        if (!hwndStylesConfigured || ++hwndCheckCounter >= 25) {
            hwndCheckCounter = 0;
            ensureHwndStyles();
        }
    }
#endif

    latestTelemetryFrame = processorRef.getVisualizerFrame();

    const bool recDirty = processorRef.consumeRecordingSavedDirty();
    const bool expDirty = processorRef.consumeLoopExportDirty();

#if JUCE_WEB_BROWSER
    if (!useNativeUI && webComponent != nullptr && webComponent->isVisible()) {
        const uint32_t currentEpoch = processorRef.getStateSyncEpoch();
        if (!initialSyncDone || currentEpoch != mLastSyncedEpoch) {
            syncAllStateToWeb();
            initialSyncDone = true;
            mLastSyncedEpoch = currentEpoch;
        }

        // Flush coalesced APVTS parameter changes
        const auto& table = braun::hx64::getParameterMetadataTable();
        for (size_t i = 0; i < table.size(); ++i) {
            if (paramDirty[i].exchange(false, std::memory_order_acq_rel)) {
                sendParameterUpdateToWeb(table[i].apvtsId, pendingParamValues[i].load(std::memory_order_relaxed));
            }
        }

        // Notify WebView2 whenever background SampleAnalyzer completes Slot A or B
        for (int slot = 0; slot < static_cast<int>(braun::hx64::kNumSampleSlots); ++slot) {
            const uint64_t comp = processorRef.getSlotCompletionCount(slot);
            if (comp != mLastSlotCompletions[static_cast<size_t>(slot)]) {
                mLastSlotCompletions[static_cast<size_t>(slot)] = comp;
                sendSampleSlotStateToWeb(slot);
                sendRawSampleConfigToWeb();
            }
        }

        if (recDirty || expDirty
            || processorRef.isRecording() != mLastRecordingFlag
            || processorRef.isExportingLoop() != mLastExportingFlag) {
            sendRecordingStateToWeb();
        }

        sendTelemetryToWeb();
    }
#else
    juce::ignoreUnused(recDirty, expDirty);
#endif

    if (useNativeUI) {
        const bool powered = processorRef.isPower();
        powerButton.setButtonText(powered ? "ACTIVE" : "STANDBY");
        powerButton.setToggleState(powered, juce::dontSendNotification);

        bool seqOn = false;
        if (auto* p = processorRef.getAPVTS().getRawParameterValue(braun::hx64::ParamIDs::seqPlaying.getParamID())) {
            seqOn = p->load(std::memory_order_relaxed) > 0.5f;
        }
        playButton.setButtonText(seqOn ? "STOP" : "PLAY");
        playButton.setToggleState(seqOn, juce::dontSendNotification);

        const bool rec = processorRef.isRecording();
        recordButton.setButtonText(rec ? "STOP REC" : "REC WAV");
        recordButton.setToggleState(rec, juce::dontSendNotification);

        const bool exp = processorRef.isExportingLoop();
        exportLoopButton.setButtonText(exp ? "EXPORTING..." : "EXPORT 4-BAR");

        const int prog = processorRef.getCurrentProgram();
        if (presetComboBox.getSelectedId() != prog + 1) {
            presetComboBox.setSelectedId(prog + 1, juce::dontSendNotification);
        }

        if (!nativeSpectrumBounds.isEmpty()) {
            repaint(nativeSpectrumBounds);
        }
    }
}

// ============================================================================
// Mode Switching, Layout & Windows HWND Clipping Hygiene
// ============================================================================
void BRAUN_HX64AudioProcessorEditor::setNativeMode(bool native)
{
    useNativeUI = native;
    savePersistedNativeUIPreference(useNativeUI);

#if JUCE_WEB_BROWSER
    if (webComponent != nullptr) {
        if (useNativeUI) {
            webComponent->setVisible(false);
            webComponent->setBounds(0, 0, 0, 0);
            webComponent->toBack();
        } else {
            webComponent->setVisible(true);
            webComponent->setBounds(getLocalBounds());
            webComponent->toFront(false);
        }
    }
    viewModeButton.setVisible(useNativeUI);
    viewModeButton.setButtonText("SWITCH TO WEB UI");
#endif

    updateNativeControlVisibility();
    resized();
    repaint();
}

void BRAUN_HX64AudioProcessorEditor::resized()
{
#if JUCE_WEB_BROWSER
    if (!useNativeUI && webComponent != nullptr) {
        webComponent->setBounds(getLocalBounds());
        return;
    }
#endif
    layoutNativeControls();
}

void BRAUN_HX64AudioProcessorEditor::parentHierarchyChanged()
{
    AudioProcessorEditor::parentHierarchyChanged();
    hwndStylesConfigured = false;
    if (!useNativeUI) {
        ensureHwndStyles();
    }
}

void BRAUN_HX64AudioProcessorEditor::ensureHwndStyles()
{
#if JUCE_WINDOWS
    if (useNativeUI) return;

    if (auto* peer = getPeer()) {
        auto* hwnd = static_cast<HWND>(peer->getNativeHandle());
        if (hwnd == nullptr || !::IsWindow(hwnd)) return;

        // Enforce clipping ONLY on our own plugin HWND & WebView2 child HWNDs (never touch DAW ancestors)
        const LONG_PTR style = ::GetWindowLongPtr(hwnd, GWL_STYLE);
        if ((style & (WS_CLIPCHILDREN | WS_CLIPSIBLINGS)) != (WS_CLIPCHILDREN | WS_CLIPSIBLINGS)) {
            ::SetWindowLongPtr(hwnd, GWL_STYLE, style | WS_CLIPCHILDREN | WS_CLIPSIBLINGS);
        }

        int childCount = 0;
        ::EnumChildWindows(hwnd, [](HWND child, LPARAM lParam) -> BOOL {
            if (child == nullptr || !::IsWindow(child)) return TRUE;
            auto* count = reinterpret_cast<int*>(lParam);
            (*count)++;
            const LONG_PTR childStyle = ::GetWindowLongPtr(child, GWL_STYLE);
            if ((childStyle & (WS_CLIPCHILDREN | WS_CLIPSIBLINGS)) != (WS_CLIPCHILDREN | WS_CLIPSIBLINGS)) {
                ::SetWindowLongPtr(child, GWL_STYLE, childStyle | WS_CLIPCHILDREN | WS_CLIPSIBLINGS);
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&childCount));

        if (childCount > 0) {
            hwndStylesConfigured = true;
        }
    }
#endif
}

// ============================================================================
// Right-Click Parameter Context Menu (DAW Host Menu + Reset + UI Mode Switch)
// ============================================================================
void BRAUN_HX64AudioProcessorEditor::mouseDown(const juce::MouseEvent& e)
{
    if (!useNativeUI || !e.mods.isPopupMenu()) return;

    for (const auto& slot : nativeKnobs) {
        if (e.eventComponent == &slot->slider || slot->slider.isParentOf(e.eventComponent)
            || e.eventComponent == &slot->nameLabel) {
            showParameterContextMenu(slot->paramId, e.getScreenPosition());
            return;
        }
    }
}

void BRAUN_HX64AudioProcessorEditor::showParameterContextMenu(const juce::String& paramId,
                                                              juce::Point<int> screenPos)
{
    auto* param = processorRef.getAPVTS().getParameter(paramId);
    juce::PopupMenu menu;

    if (auto* hostCtx = getHostContext(); hostCtx != nullptr && param != nullptr) {
        if (auto hostMenu = hostCtx->getContextMenuForParameter(param)) {
            menu = hostMenu->getEquivalentPopupMenu();
        }
    }

    if (menu.getNumItems() > 0) {
        menu.addSeparator();
    }

    if (param != nullptr) {
        menu.addItem("Reset to Default", [param] {
            param->setValueNotifyingHost(param->getDefaultValue());
        });
    }

#if JUCE_WEB_BROWSER
    menu.addSeparator();
    juce::Component::SafePointer<BRAUN_HX64AudioProcessorEditor> safeThis(this);
    menu.addItem(useNativeUI ? "Switch to WebView2 Lab UI" : "Switch to Native JUCE UI", [safeThis] {
        if (safeThis != nullptr) {
            safeThis->setNativeMode(!safeThis->isNativeModeActive());
        }
    });
#endif

    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(
        juce::Rectangle<int>(screenPos.x, screenPos.y, 1, 1)));
}

// ============================================================================
// Pure-JUCE Neo-Braun Native Fallback UI
// ============================================================================
BRAUN_HX64AudioProcessorEditor::KnobSlot* BRAUN_HX64AudioProcessorEditor::addNativeKnob(
    const juce::String& paramId, const juce::String& label, juce::Colour accent)
{
    auto slot = std::make_unique<KnobSlot>();
    slot->paramId = paramId;
    slot->slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    slot->slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 58, 15);
    slot->slider.setColour(juce::Slider::rotarySliderFillColourId, accent);
    slot->slider.setPopupDisplayEnabled(false, false, this);
    addChildComponent(slot->slider);

    slot->nameLabel.setText(label, juce::dontSendNotification);
    slot->nameLabel.setJustificationType(juce::Justification::centred);
    slot->nameLabel.setColour(juce::Label::textColourId, braun::hx64::NeoBraunColours::textSecondary());
    addChildComponent(slot->nameLabel);

    slot->attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processorRef.getAPVTS(), paramId, slot->slider);

    auto* raw = slot.get();
    nativeKnobs.push_back(std::move(slot));
    return raw;
}

BRAUN_HX64AudioProcessorEditor::ToggleSlot* BRAUN_HX64AudioProcessorEditor::addNativeToggle(
    const juce::String& paramId, const juce::String& label)
{
    auto slot = std::make_unique<ToggleSlot>();
    slot->paramId = paramId;
    slot->button.setButtonText(label);
    addChildComponent(slot->button);

    slot->attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processorRef.getAPVTS(), paramId, slot->button);

    auto* raw = slot.get();
    nativeToggles.push_back(std::move(slot));
    return raw;
}

BRAUN_HX64AudioProcessorEditor::ComboSlot* BRAUN_HX64AudioProcessorEditor::addNativeCombo(
    const juce::String& paramId, const juce::String& label, const juce::StringArray& choices)
{
    auto slot = std::make_unique<ComboSlot>();
    slot->paramId = paramId;
    slot->label.setText(label, juce::dontSendNotification);
    slot->label.setJustificationType(juce::Justification::centredLeft);
    slot->label.setColour(juce::Label::textColourId, braun::hx64::NeoBraunColours::textDim());
    addChildComponent(slot->label);

    for (int i = 0; i < choices.size(); ++i) {
        slot->comboBox.addItem(choices[i], i + 1);
    }
    addChildComponent(slot->comboBox);

    slot->attachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        processorRef.getAPVTS(), paramId, slot->comboBox);

    auto* raw = slot.get();
    nativeCombos.push_back(std::move(slot));
    return raw;
}

void BRAUN_HX64AudioProcessorEditor::setupNativeControls()
{
    addMouseListener(this, true);

    // Top bar transport & utilities
    powerButton.setButtonText("ACTIVE");
    powerButton.setClickingTogglesState(true);
    powerButton.setToggleState(processorRef.isPower(), juce::dontSendNotification);
    powerButton.setColour(juce::TextButton::buttonOnColourId, braun::hx64::NeoBraunColours::emerald().darker(0.35f));
    powerButton.onClick = [this] { processorRef.setPower(powerButton.getToggleState()); };
    addChildComponent(powerButton);

    playButton.setButtonText("PLAY");
    playButton.setClickingTogglesState(true);
    playButton.onClick = [this] {
        if (auto* p = processorRef.getAPVTS().getParameter(braun::hx64::ParamIDs::seqPlaying.getParamID())) {
            p->setValueNotifyingHost(playButton.getToggleState() ? 1.0f : 0.0f);
        }
    };
    addChildComponent(playButton);

    prevPresetBtn.setButtonText("<");
    prevPresetBtn.onClick = [this] {
        const int n = processorRef.getNumPrograms();
        if (n > 0) processorRef.setCurrentProgram((processorRef.getCurrentProgram() - 1 + n) % n);
    };
    addChildComponent(prevPresetBtn);

    for (int i = 0; i < processorRef.getNumPrograms(); ++i) {
        presetComboBox.addItem(processorRef.getProgramName(i), i + 1);
    }
    presetComboBox.setSelectedId(processorRef.getCurrentProgram() + 1, juce::dontSendNotification);
    presetComboBox.onChange = [this] {
        const int idx = presetComboBox.getSelectedId() - 1;
        if (idx >= 0) processorRef.setCurrentProgram(idx);
    };
    addChildComponent(presetComboBox);

    nextPresetBtn.setButtonText(">");
    nextPresetBtn.onClick = [this] {
        const int n = processorRef.getNumPrograms();
        if (n > 0) processorRef.setCurrentProgram((processorRef.getCurrentProgram() + 1) % n);
    };
    addChildComponent(nextPresetBtn);

    recordButton.setButtonText("REC WAV");
    recordButton.setClickingTogglesState(true);
    recordButton.setColour(juce::TextButton::buttonOnColourId, braun::hx64::NeoBraunColours::recordRed());
    recordButton.onClick = [this] {
        if (processorRef.isRecording()) processorRef.stopRecording();
        else                            processorRef.startRecording();
    };
    addChildComponent(recordButton);

    exportLoopButton.setButtonText("EXPORT 4-BAR");
    exportLoopButton.onClick = [this] { processorRef.exportLoopWav(4); };
    addChildComponent(exportLoopButton);

#if JUCE_WEB_BROWSER
    viewModeButton.setButtonText("SWITCH TO WEB UI");
    viewModeButton.onClick = [this] { setNativeMode(false); };
    addChildComponent(viewModeButton);
#endif

    // 4 Micro-Perc Audition Pads
    static constexpr const char* kLaneLabels[4] = { "TRIG KICK", "TRIG SNARE", "TRIG HAT", "TRIG FOLEY" };
    for (int i = 0; i < static_cast<int>(braun::hx64::kNumPercLanes); ++i) {
        percTrigButtons[static_cast<size_t>(i)].setButtonText(kLaneLabels[i]);
        percTrigButtons[static_cast<size_t>(i)].onClick = [this, i] {
            if (!processorRef.isPower()) processorRef.setPower(true);
            processorRef.triggerPercLane(i, 0.92f);
        };
        addChildComponent(percTrigButtons[static_cast<size_t>(i)]);
    }

    // 4 Oversized Performance Macros + Duck + Master Trim + BPM (indices 0..6)
    addNativeKnob("macro_wobble",     "WOBBLE",  braun::hx64::NeoBraunColours::orange());
    addNativeKnob("macro_grime",      "GRIME",   braun::hx64::NeoBraunColours::amber());
    addNativeKnob("macro_formant",    "FORMANT", braun::hx64::NeoBraunColours::emerald());
    addNativeKnob("macro_modal",      "MODAL",   braun::hx64::NeoBraunColours::cyan());
    addNativeKnob("kick_duck_amount", "DUCK",    braun::hx64::NeoBraunColours::amber());
    addNativeKnob("master_trim_db",   "MASTER",  braun::hx64::NeoBraunColours::textPrimary());
    addNativeKnob("master_bpm",       "BPM",     braun::hx64::NeoBraunColours::amber());

    // Key Synthesis Deck Knobs (indices 7..22)
    addNativeKnob("bass_level",      "BASS LVL",  braun::hx64::NeoBraunColours::orange());
    addNativeKnob("sub_level",       "SUB LVL",   braun::hx64::NeoBraunColours::emerald());
    addNativeKnob("morph_ab",        "MORPH A/B", braun::hx64::NeoBraunColours::orange());
    addNativeKnob("modal_warp",      "MODAL WRP", braun::hx64::NeoBraunColours::cyan());
    addNativeKnob("spec_cutoff",     "SPEC CUT",  braun::hx64::NeoBraunColours::orange());
    addNativeKnob("spec_resonance",  "SPEC RES",  braun::hx64::NeoBraunColours::orange());
    addNativeKnob("formant_vowel",   "VOWEL",     braun::hx64::NeoBraunColours::emerald());
    addNativeKnob("spectral_fm_depth","SPEC FM",  braun::hx64::NeoBraunColours::amber());
    addNativeKnob("zdf_cutoff",      "ZDF CUT",   braun::hx64::NeoBraunColours::orange());
    addNativeKnob("grime_drive",     "GRIME DRV", braun::hx64::NeoBraunColours::amber());
    addNativeKnob("ott_smash",       "OTT SMASH", braun::hx64::NeoBraunColours::orange());
    addNativeKnob("chorus_mix",      "SPACE MIX", braun::hx64::NeoBraunColours::cyan());
    addNativeKnob("wobble1_depth",   "WOB 1 AMT", braun::hx64::NeoBraunColours::orange());
    addNativeKnob("lorenz_depth",    "LORENZ",    braun::hx64::NeoBraunColours::emerald());
    addNativeKnob("perc_master_level","PERC LVL", braun::hx64::NeoBraunColours::amber());
    addNativeKnob("kick_punch",      "KICK PNCH", braun::hx64::NeoBraunColours::orange());

    // Key Native Toggles & Mode Selectors
    addNativeToggle("limiter_enable",   "LIMITER");
    addNativeToggle("sub_lock_enable",  "MONO SUB");
    addNativeToggle("grime_sub_bypass", "<110Hz CLEAN");

    addNativeCombo("base_spectrum",    "SPECTRUM", braun::hx64::getBaseSpectrumChoices());
    addNativeCombo("bass_chord_mode",  "CHORD",    braun::hx64::getBassChordModeChoices());
    addNativeCombo("spec_filter_mode", "SPEC FLT", braun::hx64::getSpectralFilterModeChoices());
    addNativeCombo("grime_mode",       "GRIME",    braun::hx64::getGrimeModeChoices());
    addNativeCombo("space_mode",       "SPACE",    braun::hx64::getSpaceModeChoices());
    addNativeCombo("wobble1_rate_div", "WOB RATE", braun::hx64::getRateDivisionChoices());
}

void BRAUN_HX64AudioProcessorEditor::updateNativeControlVisibility()
{
    const bool show = useNativeUI;
    powerButton.setVisible(show);
    playButton.setVisible(show);
    prevPresetBtn.setVisible(show);
    presetComboBox.setVisible(show);
    nextPresetBtn.setVisible(show);
    recordButton.setVisible(show);
    exportLoopButton.setVisible(show);
#if JUCE_WEB_BROWSER
    viewModeButton.setVisible(show);
#endif
    for (auto& b : percTrigButtons) b.setVisible(show);
    for (auto& k : nativeKnobs) { k->slider.setVisible(show); k->nameLabel.setVisible(show); }
    for (auto& t : nativeToggles) { t->button.setVisible(show); }
    for (auto& c : nativeCombos) { c->label.setVisible(show); c->comboBox.setVisible(show); }
}

void BRAUN_HX64AudioProcessorEditor::layoutNativeControls()
{
    auto area = getLocalBounds().reduced(10);

    // 1. Top Transport Bar (44 px)
    auto topBar = area.removeFromTop(44).reduced(8, 7);
    topBar.removeFromLeft(230); // Reserved for BRAUN HX-64 painted wordmark
    powerButton.setBounds(topBar.removeFromLeft(78).reduced(2, 0));
    playButton.setBounds(topBar.removeFromLeft(70).reduced(2, 0));
    topBar.removeFromLeft(12);
    prevPresetBtn.setBounds(topBar.removeFromLeft(26).reduced(1, 0));
    presetComboBox.setBounds(topBar.removeFromLeft(240).reduced(2, 0));
    nextPresetBtn.setBounds(topBar.removeFromLeft(26).reduced(1, 0));

#if JUCE_WEB_BROWSER
    viewModeButton.setBounds(topBar.removeFromRight(146).reduced(2, 0));
#endif
    exportLoopButton.setBounds(topBar.removeFromRight(110).reduced(2, 0));
    recordButton.setBounds(topBar.removeFromRight(90).reduced(2, 0));

    area.removeFromTop(8);

    // 2. Hero Live 64-Partial Spectrum & Oscilloscope Display (240 px)
    nativeSpectrumBounds = area.removeFromTop(235);
    area.removeFromTop(8);

    // 3. Performance Macro Strip (116 px)
    auto perfArea = area.removeFromTop(116).reduced(8, 22);
    const int perfSlotW = perfArea.getWidth() / 8;
    for (size_t i = 0; i < 7 && i < nativeKnobs.size(); ++i) {
        auto cell = perfArea.removeFromLeft(perfSlotW).reduced(4, 0);
        nativeKnobs[i]->nameLabel.setBounds(cell.removeFromTop(16));
        nativeKnobs[i]->slider.setBounds(cell);
    }
    auto toggleCol = perfArea.reduced(4, 2);
    const int toggleH = toggleCol.getHeight() / 3;
    for (auto& t : nativeToggles) {
        t->button.setBounds(toggleCol.removeFromTop(toggleH).reduced(0, 2));
    }

    area.removeFromTop(8);

    // 4. Bottom Perc Audition Bar (48 px)
    auto bottomBar = area.removeFromBottom(48).reduced(6, 6);
    const int padW = bottomBar.getWidth() / 4;
    for (size_t i = 0; i < percTrigButtons.size(); ++i) {
        percTrigButtons[i].setBounds(bottomBar.removeFromLeft(padW).reduced(5, 0));
    }
    area.removeFromBottom(8);

    // 5. Core Synthesis Deck Grid (6 Combos across top + 16 Knobs in 2x8 rows)
    auto deckArea = area.reduced(10, 26);
    auto comboRow = deckArea.removeFromTop(42);
    const int comboW = comboRow.getWidth() / std::max(1, static_cast<int>(nativeCombos.size()));
    for (auto& c : nativeCombos) {
        auto cell = comboRow.removeFromLeft(comboW).reduced(5, 0);
        c->label.setBounds(cell.removeFromTop(14));
        c->comboBox.setBounds(cell.reduced(0, 2));
    }

    deckArea.removeFromTop(8);
    const int rowH = deckArea.getHeight() / 2;
    for (int row = 0; row < 2; ++row) {
        auto rowRect = deckArea.removeFromTop(rowH);
        const int colW = rowRect.getWidth() / 8;
        for (int col = 0; col < 8; ++col) {
            const size_t idx = 7u + static_cast<size_t>(row * 8 + col);
            if (idx >= nativeKnobs.size()) break;
            auto cell = rowRect.removeFromLeft(colW).reduced(4, 2);
            nativeKnobs[idx]->nameLabel.setBounds(cell.removeFromTop(15));
            nativeKnobs[idx]->slider.setBounds(cell);
        }
    }
}

void BRAUN_HX64AudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(braun::hx64::NeoBraunColours::chassis());
    if (useNativeUI) {
        drawNativeChassis(g, getLocalBounds());
    }
}

void BRAUN_HX64AudioProcessorEditor::drawNativeChassis(juce::Graphics& g, juce::Rectangle<int> bounds)
{
    auto area = bounds.reduced(10);

    // Top bar card
    const auto topCard = area.removeFromTop(44).toFloat();
    g.setColour(braun::hx64::NeoBraunColours::panel());
    g.fillRoundedRectangle(topCard, 3.0f);
    g.setColour(braun::hx64::NeoBraunColours::border());
    g.drawRoundedRectangle(topCard.reduced(0.5f), 3.0f, 1.0f);

    g.setFont(juce::Font(juce::FontOptions(17.0f, juce::Font::bold)));
    g.setColour(braun::hx64::NeoBraunColours::textPrimary());
    g.drawText("BRAUN", static_cast<int>(topCard.getX()) + 12, static_cast<int>(topCard.getY()) + 6, 78, 18,
               juce::Justification::centredLeft);

    const auto badge = juce::Rectangle<float>(topCard.getX() + 90.0f, topCard.getY() + 8.0f, 46.0f, 15.0f);
    g.setColour(braun::hx64::NeoBraunColours::orange());
    g.fillRoundedRectangle(badge, 2.0f);
    g.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
    g.setColour(juce::Colours::white);
    g.drawText("HX-64", badge.toNearestInt(), juce::Justification::centred);

    g.setFont(juce::Font(juce::FontOptions(8.0f)));
    g.setColour(braun::hx64::NeoBraunColours::textDim());
    g.drawText("NOT AFFILIATED WITH BRAUN GMBH · DIETER RAMS DESIGN HOMAGE",
               static_cast<int>(topCard.getX()) + 12, static_cast<int>(topCard.getY()) + 26, 224, 12,
               juce::Justification::centredLeft);

    area.removeFromTop(8);
    drawNativeSpectrumDisplay(g, area.removeFromTop(235));
    area.removeFromTop(8);

    const auto perfCard = area.removeFromTop(116).toFloat();
    braun::hx64::NeoBraunLookAndFeel::drawDeckCard(g, perfCard, "01", "PERFORMANCE MACROS & MASTER",
                                                    braun::hx64::NeoBraunColours::orange());

    area.removeFromTop(8);
    area.removeFromBottom(56);

    braun::hx64::NeoBraunLookAndFeel::drawDeckCard(g, area.toFloat(), "02–06",
                                                    "ADDITIVE 64 · SPECTRAL FORMANT · 4X GRIME · MICRO-PERC",
                                                    braun::hx64::NeoBraunColours::emerald());
}

void BRAUN_HX64AudioProcessorEditor::drawNativeSpectrumDisplay(juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto r = area.toFloat();
    g.setColour(braun::hx64::NeoBraunColours::bezel());
    g.fillRoundedRectangle(r, 3.0f);
    g.setColour(braun::hx64::NeoBraunColours::border());
    g.drawRoundedRectangle(r.reduced(0.5f), 3.0f, 1.0f);

    const auto plot = r.reduced(12.0f, 22.0f);

    // Subtle dB graticule
    g.setColour(juce::Colours::white.withAlpha(0.06f));
    for (int i = 0; i <= 4; ++i) {
        const float gy = plot.getY() + (static_cast<float>(i) * 0.25f) * plot.getHeight();
        g.drawHorizontalLine(static_cast<int>(gy), plot.getX(), plot.getRight());
    }

    // Oscilloscope trace
    juce::Path scopePath;
    const float midY = plot.getCentreY();
    const float ampY = plot.getHeight() * 0.36f;
    for (size_t i = 0; i < braun::hx64::kScopeBufferSize; ++i) {
        const float sx = plot.getX() + (static_cast<float>(i) / 255.0f) * plot.getWidth();
        const float sy = midY - std::clamp(latestTelemetryFrame.scopeL[i], -1.0f, 1.0f) * ampY;
        if (i == 0) scopePath.startNewSubPath(sx, sy);
        else        scopePath.lineTo(sx, sy);
    }
    g.setColour(braun::hx64::NeoBraunColours::emerald().withAlpha(0.32f));
    g.strokePath(scopePath, juce::PathStrokeType(1.4f));

    // 64-Partial Stereo L (Emerald) / R (Signal Orange) bars
    const float slotW = plot.getWidth() / static_cast<float>(braun::hx64::kNumBassPartials);
    const float barW = std::max(1.5f, (slotW - 2.0f) * 0.5f);
    for (size_t k = 0; k < braun::hx64::kNumBassPartials; ++k) {
        const float x0 = plot.getX() + static_cast<float>(k) * slotW + 0.5f;
        const float hL = std::clamp(latestTelemetryFrame.partialEnergyL[k], 0.0f, 1.0f) * plot.getHeight();
        const float hR = std::clamp(latestTelemetryFrame.partialEnergyR[k], 0.0f, 1.0f) * plot.getHeight();

        g.setColour(braun::hx64::NeoBraunColours::emerald().withAlpha(0.84f));
        g.fillRect(x0, plot.getBottom() - std::max(1.0f, hL), barW, std::max(1.0f, hL));

        g.setColour(braun::hx64::NeoBraunColours::orange().withAlpha(0.84f));
        g.fillRect(x0 + barW + 0.5f, plot.getBottom() - std::max(1.0f, hR), barW, std::max(1.0f, hR));
    }

    // Header telemetry overlay
    g.setFont(juce::Font(juce::FontOptions(9.5f, juce::Font::bold)));
    g.setColour(braun::hx64::NeoBraunColours::textDim());
    g.drawText("64-PARTIAL STEREO SPECTRUM  ·  L EMERALD / R ORANGE  ·  NATIVE FALLBACK CONSOLE",
               static_cast<int>(r.getX()) + 12, static_cast<int>(r.getY()) + 4, 480, 14,
               juce::Justification::centredLeft);

    const juce::String status = "STEP " + juce::String(latestTelemetryFrame.seqPlaying ? (latestTelemetryFrame.currentSeqStep % 16 + 1) : 0)
                              + "  |  OTT " + juce::String(latestTelemetryFrame.ottGainReductionDb, 1) + " dB"
                              + "  |  DUCK " + juce::String(static_cast<int>(std::round(latestTelemetryFrame.duckGainReduction * 100.0f))) + "%";
    g.setColour(braun::hx64::NeoBraunColours::amber());
    g.drawText(status, static_cast<int>(r.getRight()) - 280, static_cast<int>(r.getY()) + 4, 268, 14,
               juce::Justification::centredRight);
}
