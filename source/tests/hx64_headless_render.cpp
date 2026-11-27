// ============================================================================
// BRAUN HX-64 Headless Multi-Genre Audio Renderer & Acoustic Audit CLI
//
// Supports:
//   --audit-all              Render 2-bar stereo 16-bit 48 kHz WAV clips for 8
//                            flagship presets into <out-dir> and run strict
//                            acoustic QA assertions.
//   --out-dir <path>         Output directory for WAVs (default: build/audit_wavs)
//   --preset <idx>           Render & inspect a single factory preset [0..23]
//   --bars <n>               Number of bars to render (default: 2)
// ============================================================================
#include "DspMath.h"
#include "Hx64Engine.h"
#include "Hx64Presets.h"
#include "Hx64Types.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace braun::hx64;

constexpr double kAuditSampleRate = 48000.0;
constexpr double kPi              = 3.14159265358979323846;
constexpr double kTwoPi           = 6.28318530717958647692;

struct FlagshipSpec {
    size_t      presetIndex;
    const char* fileSlug;
    bool        requireSubMonoCoherence;
};

// 8 Flagship Presets spanning Heavy Dubstep, Riddim, Microhouse, Dub Techno,
// Tech-House, UKG 2-Step, and Hybrid Modal Resynthesis
constexpr std::array<FlagshipSpec, 8> kFlagshipPresets {{
    {  0, "01_filthy_wobble_sub",    true  }, // 01 FILTHY WOBBLE SUB
    {  1, "02_yoi_talking_growl",    true  }, // 02 YOI TALKING GROWL
    {  3, "04_riddim_metallic_chop", true  }, // 04 RIDDIM METALLIC CHOP
    {  8, "09_microhouse_click_kit", false }, // 09 MICROHOUSE CLICK KIT
    { 11, "12_dub_techno_min9_stab", false }, // 12 DUB TECHNO MIN9 STAB
    { 14, "15_tech_house_roller",    true  }, // 15 TECH-HOUSE ROLLER
    { 16, "17_ukg_2step_swing",      true  }, // 17 UKG 2-STEP SWING
    { 21, "22_cyber_marimba_growl",  false }, // 22 CYBER MARIMBA GROWL
}};

// Simple 2nd-order Butterworth LPF biquad (cascaded x2 = 4th-order LR4 at 100 Hz)
struct BiquadLpf {
    double b0 { 1.0 }, b1 { 0.0 }, b2 { 0.0 };
    double a1 { 0.0 }, a2 { 0.0 };
    double z1 { 0.0 }, z2 { 0.0 };

    void setCutoff(double fc, double sr) noexcept {
        const double w0 = kTwoPi * fc / sr;
        const double c  = std::cos(w0);
        const double s  = std::sin(w0);
        const double q  = 0.70710678118654752440; // Butterworth Q
        const double alpha = s / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = ((1.0 - c) * 0.5) / a0;
        b1 = (1.0 - c) / a0;
        b2 = ((1.0 - c) * 0.5) / a0;
        a1 = (-2.0 * c) / a0;
        a2 = (1.0 - alpha) / a0;
        z1 = 0.0;
        z2 = 0.0;
    }

    double process(double x) noexcept {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// In-place radix-2 Cooley-Tukey FFT for spectral centroid computation
void fftRadix2(std::vector<std::complex<double>>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; (j & bit) != 0u; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(a[i], a[j]);
        }
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -kTwoPi / static_cast<double>(len);
        const std::complex<double> wlen(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0, 0.0);
            for (size_t j = 0; j < len / 2; ++j) {
                const auto u = a[i + j];
                const auto v = a[i + j + len / 2] * w;
                a[i + j]           = u + v;
                a[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
}

// 4-point cubic Catmull-Rom / Hermite interpolation matching True-Peak meter
inline float hermite4(float ym1, float y0, float y1, float y2, float t) noexcept {
    const float c0 = y0;
    const float c1 = 0.5f * (y1 - ym1);
    const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
    const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

struct AudioMetrics {
    std::string presetName;
    float       bpm               { 140.0f };
    double      durationSec       { 0.0 };
    double      rmsDbfs           { -120.0 };
    double      peakLinear        { 0.0 };
    double      truePeakLinear    { 0.0 };
    double      crestFactorDb     { 0.0 };
    double      subMonoCorr       { 0.0 };
    double      spectralCentroid  { 0.0 };
    size_t      nonFiniteCount    { 0 };
    size_t      denormalCount     { 0 };
    size_t      clippedCount      { 0 };
    int64_t     wavFileBytes      { 0 };
    std::string wavPath;
};

AudioMetrics analyzeStereoBuffer(const std::string& presetName,
                                 float bpm,
                                 double sr,
                                 const std::vector<float>& outL,
                                 const std::vector<float>& outR) {
    AudioMetrics m;
    m.presetName  = presetName;
    m.bpm         = bpm;
    const size_t n = std::min(outL.size(), outR.size());
    m.durationSec = static_cast<double>(n) / sr;

    double sumSq = 0.0;
    double peak  = 0.0;
    double isp   = 0.0;

    // 1. Sample health, RMS, Sample Peak, 4x Hermite True Peak
    for (size_t i = 0; i < n; ++i) {
        const float samples[2] = { outL[i], outR[i] };
        for (int ch = 0; ch < 2; ++ch) {
            const float v = samples[ch];
            if (!std::isfinite(v)) {
                ++m.nonFiniteCount;
                continue;
            }
            const float a = std::fabs(v);
            if (a > 0.0f && a < std::numeric_limits<float>::min()) {
                ++m.denormalCount;
            }
            if (a >= 0.9999f) {
                ++m.clippedCount;
            }
            if (a > peak) {
                peak = a;
            }
            sumSq += static_cast<double>(v) * static_cast<double>(v);
        }

        if (i >= 1 && i + 2 < n) {
            constexpr std::array<float, 3> kFracs { 0.25f, 0.50f, 0.75f };
            for (float f : kFracs) {
                const float hL = std::fabs(hermite4(outL[i - 1], outL[i], outL[i + 1], outL[i + 2], f));
                const float hR = std::fabs(hermite4(outR[i - 1], outR[i], outR[i + 1], outR[i + 2], f));
                isp = std::max(isp, static_cast<double>(std::max(hL, hR)));
            }
        }
    }

    isp = std::max(isp, peak);
    const double rms = (n > 0) ? std::sqrt(sumSq / static_cast<double>(2 * n)) : 0.0;
    m.peakLinear     = peak;
    m.truePeakLinear = isp;
    m.rmsDbfs        = (rms > 1e-12) ? (20.0 * std::log10(rms)) : -120.0;
    m.crestFactorDb  = (rms > 1e-12 && peak > 1e-12) ? (20.0 * std::log10(peak / rms)) : 0.0;

    // 2. Sub-Mono Coherence (< 100 Hz LR4 LPF Pearson correlation)
    BiquadLpf lpfL1, lpfL2, lpfR1, lpfR2;
    lpfL1.setCutoff(100.0, sr);
    lpfL2.setCutoff(100.0, sr);
    lpfR1.setCutoff(100.0, sr);
    lpfR2.setCutoff(100.0, sr);

    double dotLR = 0.0;
    double normL = 0.0;
    double normR = 0.0;
    const size_t skipSamples = std::min<size_t>(512, n / 8);
    for (size_t i = 0; i < n; ++i) {
        const double sL = lpfL2.process(lpfL1.process(static_cast<double>(outL[i])));
        const double sR = lpfR2.process(lpfR1.process(static_cast<double>(outR[i])));
        if (i >= skipSamples) {
            dotLR += sL * sR;
            normL += sL * sL;
            normR += sR * sR;
        }
    }
    const double denom = std::sqrt(normL * normR);
    m.subMonoCorr = (denom > 1e-12) ? (dotLR / denom) : 1.0;

    // 3. Energy-weighted STFT Spectral Centroid (2048-pt Hann FFT, 50% hop)
    constexpr size_t kFftSize = 2048;
    constexpr size_t kHopSize = 1024;
    std::vector<double> window(kFftSize);
    for (size_t k = 0; k < kFftSize; ++k) {
        window[k] = 0.5 * (1.0 - std::cos(kTwoPi * static_cast<double>(k) / static_cast<double>(kFftSize - 1)));
    }

    double weightedFreqSum = 0.0;
    double totalMagSum     = 0.0;
    std::vector<std::complex<double>> fftBuf(kFftSize);

    for (size_t start = 0; start + kFftSize <= n; start += kHopSize) {
        for (size_t k = 0; k < kFftSize; ++k) {
            const double mono = 0.5 * (static_cast<double>(outL[start + k]) + static_cast<double>(outR[start + k]));
            fftBuf[k] = std::complex<double>(mono * window[k], 0.0);
        }
        fftRadix2(fftBuf);
        const size_t half = kFftSize / 2;
        for (size_t bin = 1; bin < half; ++bin) {
            const double mag = std::abs(fftBuf[bin]);
            const double freq = static_cast<double>(bin) * (sr / static_cast<double>(kFftSize));
            weightedFreqSum += mag * freq;
            totalMagSum     += mag;
        }
    }
    m.spectralCentroid = (totalMagSum > 1e-12) ? (weightedFreqSum / totalMagSum) : 0.0;

    return m;
}

bool writeStereoWav16(const juce::File& file,
                      double sr,
                      const std::vector<float>& outL,
                      const std::vector<float>& outR,
                      int64_t& outBytes) {
    outBytes = 0;
    if (outL.empty() || outL.size() != outR.size()) {
        return false;
    }
    if (file.existsAsFile()) {
        file.deleteFile();
    }
    auto stream = file.createOutputStream();
    if (stream == nullptr) {
        return false;
    }
    juce::WavAudioFormat wavFormat;
    std::unique_ptr<juce::AudioFormatWriter> writer(
        wavFormat.createWriterFor(stream.get(), sr, 2, 16, {}, 0));
    if (writer == nullptr) {
        return false;
    }
    stream.release(); // writer owns stream
    const float* chans[2] = { outL.data(), outR.data() };
    const bool ok = writer->writeFromFloatArrays(chans, 2, static_cast<int>(outL.size()));
    writer.reset();
    if (!ok || !file.existsAsFile()) {
        return false;
    }
    outBytes = file.getSize();
    return outBytes > 44;
}

juce::File resolveDefaultOutDir() {
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    if (cwd.getChildFile("CMakeLists.txt").existsAsFile()) {
        return cwd.getChildFile("build").getChildFile("audit_wavs");
    }
    // Check if running from build/source/tests or build/
    if (cwd.getFileName().equalsIgnoreCase("tests")
        && cwd.getParentDirectory().getFileName().equalsIgnoreCase("source")) {
        return cwd.getParentDirectory().getParentDirectory().getChildFile("audit_wavs");
    }
    return cwd.getChildFile("audit_wavs");
}

} // namespace

int main(int argc, char** argv) {
    bool auditAll = true;
    int  singlePreset = -1;
    int  bars = 2;
    juce::File outDir = resolveDefaultOutDir();

    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg == "--audit-all") {
            auditAll = true;
            singlePreset = -1;
        } else if (arg == "--out-dir" && i + 1 < argc) {
            outDir = juce::File(juce::String::fromUTF8(argv[++i]));
        } else if (arg == "--preset" && i + 1 < argc) {
            singlePreset = std::clamp(std::atoi(argv[++i]), 0, static_cast<int>(kNumFactoryPresets) - 1);
            auditAll = false;
        } else if (arg == "--bars" && i + 1 < argc) {
            bars = std::clamp(std::atoi(argv[++i]), 1, 16);
        }
    }

    if (!outDir.isDirectory() && outDir.createDirectory().failed()) {
        std::cerr << "[FAIL] Could not create output WAV directory: " << outDir.getFullPathName() << "\n";
        return 1;
    }

    std::vector<FlagshipSpec> jobs;
    if (auditAll) {
        jobs.assign(kFlagshipPresets.begin(), kFlagshipPresets.end());
    } else {
        const auto& preset = getFactoryPreset(static_cast<size_t>(singlePreset));
        jobs.push_back({ static_cast<size_t>(singlePreset), preset.id, false });
    }

    std::cout << "=== BRAUN HX-64 Headless Multi-Genre Audio Audit (" << bars << " bars @ "
              << static_cast<int>(kAuditSampleRate) << " Hz) ===\n";
    std::cout << "Output WAV dir: " << outDir.getFullPathName() << "\n";

    int passCount = 0;
    int failCount = 0;
    std::vector<AudioMetrics> results;
    results.reserve(jobs.size());

    auto engine = std::make_unique<Hx64Engine>();
    engine->prepare(kAuditSampleRate, 512);

    auto makeAuditPatternForPreset = [](const PresetDefinition& preset, int numBars) {
        auto pat = GrooveSequencer::makeEmptyPatternHeap(std::clamp(numBars, 1, 16));
        const int totalSteps = pat->lengthSteps;
        const bool isChordStab = (preset.params.bassChordMode == BassChordMode::Minor7th
                                  || preset.params.bassChordMode == BassChordMode::Minor9th);
        const int rootNote = std::clamp((isChordStab ? 48 : 36) + std::clamp(preset.params.rootNote, 0, 11), 33, 60);
        const int fifthNote = std::clamp(rootNote + 7, 33, 64);
        const int minor3Note = std::clamp(rootNote + 3, 33, 64);

        for (int s = 0; s < totalSteps; ++s) {
            const int inBar = s % 16;
            // Lane 0: Kick (four-on-the-floor for house/techno, half-time/2-step for 135+ BPM bass genres)
            if (preset.params.masterBpm >= 134.0f) {
                if (inBar == 0 || inBar == 10) {
                    pat->percLanes[0][static_cast<size_t>(s)] = { true, 0.95f, 0.0f, 1.0f, 0.0f, 0.0f, -1.0f };
                }
            } else {
                if (inBar == 0 || inBar == 4 || inBar == 8 || inBar == 12) {
                    pat->percLanes[0][static_cast<size_t>(s)] = { true, 0.94f, 0.0f, 1.0f, 0.0f, 0.0f, -1.0f };
                }
            }
            // Lane 1: Snare / Rim
            if (preset.params.masterBpm >= 134.0f) {
                if (inBar == 8) {
                    pat->percLanes[1][static_cast<size_t>(s)] = { true, 0.90f, 0.0f, 1.0f, 0.0f, 0.0f, -1.0f };
                }
            } else {
                if (inBar == 4 || inBar == 12) {
                    pat->percLanes[1][static_cast<size_t>(s)] = { true, 0.86f, 0.0f, 1.0f, 0.0f, 0.0f, -1.0f };
                }
            }
            // Lane 2: Hat / Metal
            if (inBar == 2 || inBar == 6 || inBar == 10 || inBar == 14) {
                pat->percLanes[2][static_cast<size_t>(s)] = { true, 0.72f, 0.0f, 1.0f, 0.0f, 0.0f, -1.0f };
            }
            // Lane 3: Foley / Modal
            if (inBar == 7 || inBar == 15) {
                pat->percLanes[3][static_cast<size_t>(s)] = { true, 0.68f, 0.0f, 1.0f, 0.0f, 0.0f, -1.0f };
            }

            // Bass Slot 0 (B1 MAIN): held notes across bars so wobbles, formants & chords bloom cleanly
            if (inBar == 0) {
                pat->bassSlots[0][static_cast<size_t>(s)] = { true, rootNote, 0.92f, false, true, -1, false };
            } else if (inBar >= 1 && inBar <= 5) {
                pat->bassSlots[0][static_cast<size_t>(s)] = { false, rootNote, 0.92f, false, false, -1, true };
            } else if (inBar == 8) {
                const int n2 = ((s / 16) % 2 == 0) ? minor3Note : fifthNote;
                pat->bassSlots[0][static_cast<size_t>(s)] = { true, n2, 0.88f, false, false, -1, false };
            } else if (inBar >= 9 && inBar <= 13) {
                const int n2 = ((s / 16) % 2 == 0) ? minor3Note : fifthNote;
                pat->bassSlots[0][static_cast<size_t>(s)] = { false, n2, 0.88f, false, false, -1, true };
            }
        }
        return pat;
    };

    for (const auto& job : jobs) {
        const auto& preset = getFactoryPreset(job.presetIndex);
        engine->applyFactoryPreset(job.presetIndex, false);
        auto auditPat = makeAuditPatternForPreset(preset, bars);
        engine->setGroovePattern(*auditPat);
        engine->reset();

        std::vector<float> outL;
        std::vector<float> outR;
        engine->renderLoopOffline(bars, kAuditSampleRate, outL, outR);

        const juce::File wavFile = outDir.getChildFile(juce::String(job.fileSlug) + ".wav");
        int64_t wavBytes = 0;
        const bool wavWritten = writeStereoWav16(wavFile, kAuditSampleRate, outL, outR, wavBytes);

        AudioMetrics m = analyzeStereoBuffer(preset.name, preset.params.masterBpm, kAuditSampleRate, outL, outR);
        m.wavFileBytes = wavBytes;
        m.wavPath      = wavFile.getFullPathName().toStdString();
        results.push_back(m);

        // Per-preset acoustic QA assertions
        const bool healthOk    = (m.nonFiniteCount == 0 && m.denormalCount == 0 && m.clippedCount == 0);
        const bool ceilingOk   = (m.peakLinear <= 0.9885 && m.truePeakLinear <= 0.9895);
        const bool rmsOk       = (m.rmsDbfs >= -28.0 && m.rmsDbfs <= -3.0);
        const bool crestOk     = (m.crestFactorDb >= 3.0);
        const bool subMonoOk   = (!job.requireSubMonoCoherence) || (m.subMonoCorr > 0.98);
        const bool presetPass  = wavWritten && healthOk && ceilingOk && rmsOk && crestOk && subMonoOk;

        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2)
            << (presetPass ? "[PASS] " : "[FAIL] ")
            << std::left << std::setw(26) << m.presetName
            << " | BPM=" << std::setw(5) << std::setprecision(1) << m.bpm
            << " | RMS=" << std::setw(6) << std::setprecision(2) << m.rmsDbfs << "dBFS"
            << " | Pk=" << std::setw(5) << std::setprecision(3) << m.peakLinear
            << " | TP=" << std::setw(5) << std::setprecision(3) << m.truePeakLinear
            << " | Crest=" << std::setw(5) << std::setprecision(2) << m.crestFactorDb << "dB"
            << " | SubR=" << std::setw(6) << std::setprecision(4) << m.subMonoCorr
            << " | Cent=" << std::setw(6) << std::setprecision(0) << m.spectralCentroid << "Hz"
            << " | WAV=" << (m.wavFileBytes / 1024) << "KB";

        if (!presetPass) {
            ++failCount;
            oss << "  [";
            if (!wavWritten) oss << "WAV_WRITE ";
            if (!healthOk)   oss << "HEALTH(nan=" << m.nonFiniteCount << ",den=" << m.denormalCount << ",clip=" << m.clippedCount << ") ";
            if (!ceilingOk)  oss << "CEILING ";
            if (!rmsOk)      oss << "RMS_RANGE ";
            if (!crestOk)    oss << "CREST ";
            if (!subMonoOk)  oss << "SUB_MONO ";
            oss << "]";
            std::cerr << oss.str() << "\n";
        } else {
            ++passCount;
            std::cout << oss.str() << "\n";
        }
    }

    // Cross-genre spectral centroid & dynamic diversity assertion (when --audit-all)
    if (auditAll && results.size() >= 8) {
        double minCent  = std::numeric_limits<double>::max();
        double maxCent  = 0.0;
        double minRms   = std::numeric_limits<double>::max();
        double maxRms   = -120.0;
        double minCrest = std::numeric_limits<double>::max();
        double maxCrest = 0.0;

        for (const auto& r : results) {
            minCent  = std::min(minCent, r.spectralCentroid);
            maxCent  = std::max(maxCent, r.spectralCentroid);
            minRms   = std::min(minRms, r.rmsDbfs);
            maxRms   = std::max(maxRms, r.rmsDbfs);
            minCrest = std::min(minCrest, r.crestFactorDb);
            maxCrest = std::max(maxCrest, r.crestFactorDb);
        }

        const double centRatio  = (minCent > 1.0) ? (maxCent / minCent) : 0.0;
        const double centSpanHz = maxCent - minCent;
        const double rmsSpanDb  = maxRms - minRms;
        const double crestSpan  = maxCrest - minCrest;

        const bool diversityOk = (centRatio >= 1.35 && centSpanHz >= 300.0)
                              && (rmsSpanDb >= 1.5 || crestSpan >= 1.5);

        std::ostringstream doss;
        doss << std::fixed << std::setprecision(2)
             << (diversityOk ? "[PASS] " : "[FAIL] ")
             << "GENRE_DIVERSITY: centroid=[" << std::setprecision(0) << minCent << ".." << maxCent
             << " Hz] (ratio=" << std::setprecision(2) << centRatio
             << "x, span=" << std::setprecision(0) << centSpanHz
             << " Hz), rmsSpan=" << std::setprecision(2) << rmsSpanDb
             << " dB, crestSpan=" << crestSpan << " dB";

        if (diversityOk) {
            ++passCount;
            std::cout << doss.str() << "\n";
        } else {
            ++failCount;
            std::cerr << doss.str() << "\n";
        }
    }

    std::cout << "=== AUDIO AUDIT SUMMARY: " << passCount << " passed, " << failCount << " failed ===\n";
    return (failCount == 0) ? 0 : 1;
}
