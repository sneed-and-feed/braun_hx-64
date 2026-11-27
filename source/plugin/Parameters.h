#pragma once

#include "../dsp/Hx64Types.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <vector>

namespace braun::hx64 {

inline constexpr size_t kNumApvtsParameters = 88;

// ============================================================================
// Canonical 88 APVTS Parameter IDs (Organized across Decks 00 - 06)
// ============================================================================
namespace ParamIDs {
    // Deck 00: Global / Groove Clock (9)
    inline const juce::ParameterID powerState      { "power_state", 1 };
    inline const juce::ParameterID masterBpm       { "master_bpm", 1 };
    inline const juce::ParameterID masterSwing     { "master_swing", 1 };
    inline const juce::ParameterID seqPlaying      { "seq_playing", 1 };
    inline const juce::ParameterID scaleType       { "scale_type", 1 };
    inline const juce::ParameterID rootNote        { "root_note", 1 };
    inline const juce::ParameterID kickDuckAmount  { "kick_duck_amount", 1 };
    inline const juce::ParameterID masterTrimDb    { "master_trim_db", 1 };
    inline const juce::ParameterID limiterEnable   { "limiter_enable", 1 };

    // Deck 01: Performance Macros (4)
    inline const juce::ParameterID macroWobble     { "macro_wobble", 1 };
    inline const juce::ParameterID macroGrime      { "macro_grime", 1 };
    inline const juce::ParameterID macroFormant    { "macro_formant", 1 };
    inline const juce::ParameterID macroModal      { "macro_modal", 1 };

    // Deck 02: Part B — 64-Partial Additive & Modal Core (21)
    inline const juce::ParameterID bassLevel        { "bass_level", 1 };
    inline const juce::ParameterID bassVoiceMode    { "bass_voice_mode", 1 };
    inline const juce::ParameterID bassChordMode    { "bass_chord_mode", 1 };
    inline const juce::ParameterID bassGlideMs      { "bass_glide_ms", 1 };
    inline const juce::ParameterID baseSpectrum     { "base_spectrum", 1 };
    inline const juce::ParameterID subLockEnable    { "sub_lock_enable", 1 };
    inline const juce::ParameterID subLevel         { "sub_level", 1 };
    inline const juce::ParameterID subOctave        { "sub_octave", 1 };
    inline const juce::ParameterID framePosition    { "frame_position", 1 };
    inline const juce::ParameterID frameSpeed       { "frame_speed", 1 };
    inline const juce::ParameterID morphAb          { "morph_ab", 1 };
    inline const juce::ParameterID pitchCurveAmt    { "pitch_curve_amt", 1 };
    inline const juce::ParameterID ampCurveAmt      { "amp_curve_amt", 1 };
    inline const juce::ParameterID transientMix     { "transient_mix", 1 };
    inline const juce::ParameterID modalWarp        { "modal_warp", 1 };
    inline const juce::ParameterID manifoldType     { "manifold_type", 1 };
    inline const juce::ParameterID harmonicStretch  { "harmonic_stretch", 1 };
    inline const juce::ParameterID oddEvenTilt      { "odd_even_tilt", 1 };
    inline const juce::ParameterID stereoSpreadMode { "stereo_spread_mode", 1 };
    inline const juce::ParameterID stereoWidth      { "stereo_width", 1 };
    inline const juce::ParameterID partialDetune    { "partial_detune", 1 };

    // Deck 03: Part B — Spectral Sculptor (8)
    inline const juce::ParameterID specFilterMode  { "spec_filter_mode", 1 };
    inline const juce::ParameterID specCutoff      { "spec_cutoff", 1 };
    inline const juce::ParameterID specResonance   { "spec_resonance", 1 };
    inline const juce::ParameterID formantVowel    { "formant_vowel", 1 };
    inline const juce::ParameterID formantShift    { "formant_shift", 1 };
    inline const juce::ParameterID spectralFmDepth { "spectral_fm_depth", 1 };
    inline const juce::ParameterID spectralFmRatio { "spectral_fm_ratio", 1 };
    inline const juce::ParameterID spectralBlur    { "spectral_blur", 1 };

    // Deck 04: Modulation & Wobble Hub (17)
    inline const juce::ParameterID wobble1Shape   { "wobble1_shape", 1 };
    inline const juce::ParameterID wobble1RateDiv { "wobble1_rate_div", 1 };
    inline const juce::ParameterID wobble1FreeHz  { "wobble1_free_hz", 1 };
    inline const juce::ParameterID wobble1Depth   { "wobble1_depth", 1 };
    inline const juce::ParameterID wobble1Dest    { "wobble1_dest", 1 };
    inline const juce::ParameterID wobble2Shape   { "wobble2_shape", 1 };
    inline const juce::ParameterID wobble2RateDiv { "wobble2_rate_div", 1 };
    inline const juce::ParameterID wobble2Depth   { "wobble2_depth", 1 };
    inline const juce::ParameterID wobble2Dest    { "wobble2_dest", 1 };
    inline const juce::ParameterID lorenzRate     { "lorenz_rate", 1 };
    inline const juce::ParameterID lorenzChaos    { "lorenz_chaos", 1 };
    inline const juce::ParameterID lorenzDepth    { "lorenz_depth", 1 };
    inline const juce::ParameterID lorenzDest     { "lorenz_dest", 1 };
    inline const juce::ParameterID bassAttack     { "bass_attack", 1 };
    inline const juce::ParameterID bassDecay      { "bass_decay", 1 };
    inline const juce::ParameterID bassSustain    { "bass_sustain", 1 };
    inline const juce::ParameterID bassRelease    { "bass_release", 1 };

    // Deck 05: Part B — Grime, Space & Dynamics Chain (10)
    inline const juce::ParameterID zdfFilterMode  { "zdf_filter_mode", 1 };
    inline const juce::ParameterID zdfCutoff      { "zdf_cutoff", 1 };
    inline const juce::ParameterID zdfResonance   { "zdf_resonance", 1 };
    inline const juce::ParameterID grimeMode      { "grime_mode", 1 };
    inline const juce::ParameterID grimeDrive     { "grime_drive", 1 };
    inline const juce::ParameterID grimeTone      { "grime_tone", 1 };
    inline const juce::ParameterID grimeSubBypass { "grime_sub_bypass", 1 };
    inline const juce::ParameterID ottSmash       { "ott_smash", 1 };
    inline const juce::ParameterID spaceMode      { "space_mode", 1 };
    inline const juce::ParameterID chorusMix      { "chorus_mix", 1 };

    // Deck 06: Part A — Micro-Percussion Engine (19)
    inline const juce::ParameterID percMasterLevel { "perc_master_level", 1 };
    inline const juce::ParameterID percGrimeDrive  { "perc_grime_drive", 1 };
    inline const juce::ParameterID percRoomMix     { "perc_room_mix", 1 };
    inline const juce::ParameterID kickPitch       { "kick_pitch", 1 };
    inline const juce::ParameterID kickDecay       { "kick_decay", 1 };
    inline const juce::ParameterID kickPunch       { "kick_punch", 1 };
    inline const juce::ParameterID kickLevel       { "kick_level", 1 };
    inline const juce::ParameterID snarePitch      { "snare_pitch", 1 };
    inline const juce::ParameterID snareDecay      { "snare_decay", 1 };
    inline const juce::ParameterID snareSnap       { "snare_snap", 1 };
    inline const juce::ParameterID snareLevel      { "snare_level", 1 };
    inline const juce::ParameterID hatPitch        { "hat_pitch", 1 };
    inline const juce::ParameterID hatDecay        { "hat_decay", 1 };
    inline const juce::ParameterID hatMetal        { "hat_metal", 1 };
    inline const juce::ParameterID hatLevel        { "hat_level", 1 };
    inline const juce::ParameterID foleyPitch      { "foley_pitch", 1 };
    inline const juce::ParameterID foleyDecay      { "foley_decay", 1 };
    inline const juce::ParameterID foleyModal      { "foley_modal", 1 };
    inline const juce::ParameterID foleyLevel      { "foley_level", 1 };
} // namespace ParamIDs

// ============================================================================
// Choice String Arrays & Safe Index Conversions
// ============================================================================
inline const juce::StringArray& getScaleTypeChoices() {
    static const juce::StringArray choices {
        "Chromatic", "Minor", "Phrygian", "Dorian", "Harmonic Minor",
        "Minor Pentatonic", "Major", "Lydian", "Whole Tone", "Diminished"
    };
    return choices;
}

inline const juce::StringArray& getRootNoteChoices() {
    static const juce::StringArray choices {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    return choices;
}

inline const juce::StringArray& getBassVoiceModeChoices() {
    static const juce::StringArray choices { "Mono Legato", "Poly 8" };
    return choices;
}

inline const juce::StringArray& getBassChordModeChoices() {
    static const juce::StringArray choices {
        "Single", "Octave", "Power 5th", "Minor 7th", "Minor 9th"
    };
    return choices;
}

inline const juce::StringArray& getBaseSpectrumChoices() {
    static const juce::StringArray choices {
        "Saw", "Square", "Reese", "Pulse", "FM Bell", "Sample A", "Morph A-B"
    };
    return choices;
}

inline const juce::StringArray& getSubOctaveChoices() {
    static const juce::StringArray choices { "0 Oct", "-1 Oct" };
    return choices;
}

inline const juce::StringArray& getManifoldTypeChoices() {
    static const juce::StringArray choices {
        "Chladni Plate", "Stiff Beam", "Vocal Tract", "Poincare Horn", "Diffuse Plate", "Sample Modal"
    };
    return choices;
}

inline const juce::StringArray& getStereoSpreadChoices() {
    static const juce::StringArray choices {
        "Mono", "Golden Angle", "Odd / Even", "Reese Detune"
    };
    return choices;
}

inline const juce::StringArray& getSpectralFilterModeChoices() {
    static const juce::StringArray choices {
        "LP24", "LP96 Brick", "BandPass", "Vowel Formant", "Comb", "Phaser"
    };
    return choices;
}

inline const juce::StringArray& getSpectralFmRatioChoices() {
    static const juce::StringArray choices {
        "0.5x", "1.0x", "1.5x", "2.0x", "3.0x", "4.0x", "Phi", "2.72x"
    };
    return choices;
}

inline const juce::StringArray& getWobbleShapeChoices() {
    static const juce::StringArray choices {
        "Sine Wub", "Sharkfin", "Saw Drop", "Triplet Wob",
        "Riddim Chop", "Neuro Swell", "Stutter", "Pluck"
    };
    return choices;
}

inline const juce::StringArray& getRateDivisionChoices() {
    static const juce::StringArray choices {
        "4/1", "2/1", "1/1", "1/2", "1/2T", "1/4", "1/4D", "1/4T",
        "1/8", "1/8D", "1/8T", "1/16", "1/16T", "1/32", "1/64", "Free"
    };
    return choices;
}

inline const juce::StringArray& getWobbleDestChoices() {
    static const juce::StringArray choices {
        "Spec Cutoff", "Formant Vowel", "Morph A-B", "Frame Pos",
        "Spectral FM", "ZDF Cutoff", "Modal Warp", "Bass Level"
    };
    return choices;
}

inline const juce::StringArray& getLorenzDestChoices() {
    static const juce::StringArray choices {
        "Morph + Frame", "Formant + Shift", "Modal + Detune", "Spec FM + Blur", "Cutoff + Res"
    };
    return choices;
}

inline const juce::StringArray& getZdfFilterModeChoices() {
    static const juce::StringArray choices {
        "LP12", "LP24 Fat", "LP + Notch", "Double Notch", "BP24", "HP24"
    };
    return choices;
}

inline const juce::StringArray& getGrimeModeChoices() {
    static const juce::StringArray choices {
        "Tube Asym", "Wavefold", "Hard Scream", "Octave Fuzz", "Bit + SRR"
    };
    return choices;
}

inline const juce::StringArray& getSpaceModeChoices() {
    static const juce::StringArray choices {
        "Dimension Chorus", "Dub Echo (Sync)", "Metallic Slap"
    };
    return choices;
}

template <typename EnumT>
[[nodiscard]] inline EnumT enumFromIndex(int index, int count, EnumT fallback = EnumT{}) noexcept {
    if (index < 0 || index >= count) {
        return fallback;
    }
    return static_cast<EnumT>(index);
}

// ============================================================================
// Parameter Metadata Table (86 Entries for 1:1 WebView2 <-> APVTS Sync)
// ============================================================================
struct ParameterMetadata {
    int         deck;
    const char* apvtsId;
    const char* name;
    const char* unit;
    float       minVal;
    float       maxVal;
    float       defaultVal;
    bool        isBool;
    bool        isChoice;
};

inline const std::array<ParameterMetadata, kNumApvtsParameters>& getParameterMetadataTable() {
    static const std::array<ParameterMetadata, kNumApvtsParameters> table {{
        // Deck 00: Global / Groove Clock (9)
        { 0, "power_state",       "Power State",        "",    0.0f,    1.0f,     1.0f,     true,  false },
        { 0, "master_bpm",        "Master BPM",         "BPM", 60.0f,   200.0f,   140.0f,   false, false },
        { 0, "master_swing",      "Master Swing",       "%",   0.0f,    0.75f,    0.0f,     false, false },
        { 0, "seq_playing",       "Sequencer Play",     "",    0.0f,    1.0f,     0.0f,     true,  false },
        { 0, "scale_type",        "Scale Type",         "",    0.0f,    9.0f,     1.0f,     false, true  },
        { 0, "root_note",         "Root Note",          "",    0.0f,    11.0f,    0.0f,     false, true  },
        { 0, "kick_duck_amount",  "Kick Duck Amount",   "%",   0.0f,    1.0f,     0.35f,    false, false },
        { 0, "master_trim_db",    "Master Trim",        "dB",  -24.0f,  12.0f,    0.0f,     false, false },
        { 0, "limiter_enable",    "True-Peak Limiter",  "",    0.0f,    1.0f,     1.0f,     true,  false },

        // Deck 01: Performance Macros (4)
        { 1, "macro_wobble",      "Macro Wobble",       "%",   0.0f,    1.0f,     0.50f,    false, false },
        { 1, "macro_grime",       "Macro Grime",        "%",   0.0f,    1.0f,     0.30f,    false, false },
        { 1, "macro_formant",     "Macro Formant",      "%",   0.0f,    1.0f,     0.25f,    false, false },
        { 1, "macro_modal",       "Macro Modal",        "%",   0.0f,    1.0f,     0.15f,    false, false },

        // Deck 02: Part B — 64-Partial Additive & Modal Core (21)
        { 2, "bass_level",        "Bass Level",         "%",   0.0f,    1.0f,     0.80f,    false, false },
        { 2, "bass_voice_mode",   "Voice Mode",         "",    0.0f,    1.0f,     0.0f,     false, true  },
        { 2, "bass_chord_mode",   "Bass Chord Mode",    "",    0.0f,    4.0f,     0.0f,     false, true  },
        { 2, "bass_glide_ms",     "Legato Glide",       "ms",  0.0f,    500.0f,   25.0f,    false, false },
        { 2, "base_spectrum",     "Base Spectrum",      "",    0.0f,    6.0f,     0.0f,     false, true  },
        { 2, "sub_lock_enable",   "Mono Sub Lock",      "",    0.0f,    1.0f,     1.0f,     true,  false },
        { 2, "sub_level",         "Sub Level",          "%",   0.0f,    1.0f,     0.70f,    false, false },
        { 2, "sub_octave",        "Sub Octave",         "",    0.0f,    1.0f,     0.0f,     false, true  },
        { 2, "frame_position",    "Frame Position",     "%",   0.0f,    1.0f,     0.0f,     false, false },
        { 2, "frame_speed",       "Frame Speed",        "x",   0.0f,    4.0f,     1.0f,     false, false },
        { 2, "morph_ab",          "Morph A/B",          "%",   0.0f,    1.0f,     0.0f,     false, false },
        { 2, "pitch_curve_amt",   "Pitch Curve Amt",    "%",   0.0f,    1.0f,     0.50f,    false, false },
        { 2, "amp_curve_amt",     "Amp Curve Amt",      "%",   0.0f,    1.0f,     0.50f,    false, false },
        { 2, "transient_mix",     "Transient Mix",      "%",   0.0f,    1.0f,     0.35f,    false, false },
        { 2, "modal_warp",        "Modal Warp",         "%",   0.0f,    1.0f,     0.0f,     false, false },
        { 2, "manifold_type",     "Modal Manifold",     "",    0.0f,    5.0f,     0.0f,     false, true  },
        { 2, "harmonic_stretch",  "Harmonic Stretch",   "x",   0.5f,    2.0f,     1.0f,     false, false },
        { 2, "odd_even_tilt",     "Odd / Even Tilt",    "",    -1.0f,   1.0f,     0.0f,     false, false },
        { 2, "stereo_spread_mode","Stereo Spread Mode", "",    0.0f,    3.0f,     1.0f,     false, true  },
        { 2, "stereo_width",      "Stereo Width",       "%",   0.0f,    1.0f,     0.65f,    false, false },
        { 2, "partial_detune",    "Partial Detune",     "%",   0.0f,    1.0f,     0.15f,    false, false },

        // Deck 03: Part B — Spectral Sculptor (8)
        { 3, "spec_filter_mode",  "Spectral Filter",    "",    0.0f,    5.0f,     0.0f,     false, true  },
        { 3, "spec_cutoff",       "Spectral Cutoff",    "Hz",  20.0f,   20000.0f, 1600.0f,  false, false },
        { 3, "spec_resonance",    "Spectral Resonance", "%",   0.0f,    1.0f,     0.30f,    false, false },
        { 3, "formant_vowel",     "Formant Vowel",      "%",   0.0f,    1.0f,     0.0f,     false, false },
        { 3, "formant_shift",     "Formant Shift",      "st",  -12.0f,  12.0f,    0.0f,     false, false },
        { 3, "spectral_fm_depth", "Spectral FM Depth",  "%",   0.0f,    1.0f,     0.0f,     false, false },
        { 3, "spectral_fm_ratio", "Spectral FM Ratio",  "",    0.0f,    7.0f,     3.0f,     false, true  },
        { 3, "spectral_blur",     "Spectral Blur",      "%",   0.0f,    1.0f,     0.0f,     false, false },

        // Deck 04: Modulation & Wobble Hub (17)
        { 4, "wobble1_shape",     "Wobble 1 Shape",     "",    0.0f,    7.0f,     0.0f,     false, true  },
        { 4, "wobble1_rate_div",  "Wobble 1 Rate",      "",    0.0f,    15.0f,    8.0f,     false, true  },
        { 4, "wobble1_free_hz",   "Wobble 1 Free Hz",   "Hz",  0.05f,   30.0f,    2.0f,     false, false },
        { 4, "wobble1_depth",     "Wobble 1 Depth",     "%",   0.0f,    1.0f,     0.60f,    false, false },
        { 4, "wobble1_dest",      "Wobble 1 Dest",      "",    0.0f,    7.0f,     0.0f,     false, true  },
        { 4, "wobble2_shape",     "Wobble 2 Shape",     "",    0.0f,    7.0f,     1.0f,     false, true  },
        { 4, "wobble2_rate_div",  "Wobble 2 Rate",      "",    0.0f,    15.0f,    5.0f,     false, true  },
        { 4, "wobble2_depth",     "Wobble 2 Depth",     "%",   0.0f,    1.0f,     0.25f,    false, false },
        { 4, "wobble2_dest",      "Wobble 2 Dest",      "",    0.0f,    7.0f,     1.0f,     false, true  },
        { 4, "lorenz_rate",       "Lorenz Rate",        "Hz",  0.01f,   10.0f,    0.60f,    false, false },
        { 4, "lorenz_chaos",      "Lorenz Chaos",       "%",   0.0f,    1.0f,     0.50f,    false, false },
        { 4, "lorenz_depth",      "Lorenz Depth",       "%",   0.0f,    1.0f,     0.20f,    false, false },
        { 4, "lorenz_dest",       "Lorenz Dest",        "",    0.0f,    4.0f,     0.0f,     false, true  },
        { 4, "bass_attack",       "Bass Attack",        "s",   0.001f,  2.0f,     0.005f,   false, false },
        { 4, "bass_decay",        "Bass Decay",         "s",   0.01f,   4.0f,     0.35f,    false, false },
        { 4, "bass_sustain",      "Bass Sustain",       "%",   0.0f,    1.0f,     0.85f,    false, false },
        { 4, "bass_release",      "Bass Release",       "s",   0.005f,  4.0f,     0.12f,    false, false },

        // Deck 05: Part B — Grime, Space & Dynamics Chain (10)
        { 5, "zdf_filter_mode",   "ZDF Filter Mode",    "",    0.0f,    5.0f,     1.0f,     false, true  },
        { 5, "zdf_cutoff",        "ZDF Cutoff",         "Hz",  20.0f,   20000.0f, 12000.0f, false, false },
        { 5, "zdf_resonance",     "ZDF Resonance",      "%",   0.0f,    1.0f,     0.20f,    false, false },
        { 5, "grime_mode",        "Grime Shaper Mode",  "",    0.0f,    4.0f,     0.0f,     false, true  },
        { 5, "grime_drive",       "Grime Drive",        "%",   0.0f,    1.0f,     0.25f,    false, false },
        { 5, "grime_tone",        "Grime Tone",         "%",   0.0f,    1.0f,     0.55f,    false, false },
        { 5, "grime_sub_bypass",  "Sub Crossover Lock", "",    0.0f,    1.0f,     1.0f,     true,  false },
        { 5, "ott_smash",         "OTT Multiband Smash","%",   0.0f,    1.0f,     0.30f,    false, false },
        { 5, "space_mode",        "Space Mode",         "",    0.0f,    2.0f,     0.0f,     false, true  },
        { 5, "chorus_mix",        "Space Mix",          "%",   0.0f,    1.0f,     0.20f,    false, false },

        // Deck 06: Part A — Micro-Percussion Engine (19)
        { 6, "perc_master_level", "Perc Master Level",  "%",   0.0f,    1.0f,     0.80f,    false, false },
        { 6, "perc_grime_drive",  "Perc Grime Drive",   "%",   0.0f,    1.0f,     0.20f,    false, false },
        { 6, "perc_room_mix",     "Perc Room Mix",      "%",   0.0f,    1.0f,     0.15f,    false, false },
        { 6, "kick_pitch",        "Kick Pitch",         "Hz",  30.0f,   120.0f,   50.0f,    false, false },
        { 6, "kick_decay",        "Kick Decay",         "s",   0.05f,   1.5f,     0.32f,    false, false },
        { 6, "kick_punch",        "Kick Punch",         "%",   0.0f,    1.0f,     0.70f,    false, false },
        { 6, "kick_level",        "Kick Level",         "%",   0.0f,    1.0f,     0.90f,    false, false },
        { 6, "snare_pitch",       "Snare Pitch",        "Hz",  100.0f,  600.0f,   210.0f,   false, false },
        { 6, "snare_decay",       "Snare Decay",        "s",   0.02f,   0.8f,     0.18f,    false, false },
        { 6, "snare_snap",        "Snare Snap",         "%",   0.0f,    1.0f,     0.65f,    false, false },
        { 6, "snare_level",       "Snare Level",        "%",   0.0f,    1.0f,     0.80f,    false, false },
        { 6, "hat_pitch",         "Hat Pitch",          "Hz",  2000.0f, 14000.0f, 7500.0f,  false, false },
        { 6, "hat_decay",         "Hat Decay",          "s",   0.005f,  0.5f,     0.06f,    false, false },
        { 6, "hat_metal",         "Hat Metal",          "%",   0.0f,    1.0f,     0.60f,    false, false },
        { 6, "hat_level",         "Hat Level",          "%",   0.0f,    1.0f,     0.65f,    false, false },
        { 6, "foley_pitch",       "Foley Pitch",        "Hz",  80.0f,   4000.0f,  520.0f,   false, false },
        { 6, "foley_decay",       "Foley Decay",        "s",   0.01f,   1.5f,     0.22f,    false, false },
        { 6, "foley_modal",       "Foley Modal Warp",   "%",   0.0f,    1.0f,     0.50f,    false, false },
        { 6, "foley_level",       "Foley Level",        "%",   0.0f,    1.0f,     0.70f,    false, false }
    }};
    return table;
}

// ============================================================================
// Cache-Line-Aligned Lock-Free Parameter Snapshot
// ============================================================================
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

struct alignas(64) Hx64ParameterSnapshot {
    // Deck 00
    bool      powerState     { true };
    float     masterBpm      { 140.0f };
    float     masterSwing    { 0.0f };
    bool      seqPlaying     { false };
    ScaleType scaleType      { ScaleType::Minor };
    int       rootNote       { 0 };
    float     kickDuckAmount { 0.35f };
    float     masterTrimDb   { 0.0f };
    bool      limiterEnable  { true };

    // Deck 01
    float macroWobble  { 0.50f };
    float macroGrime   { 0.30f };
    float macroFormant { 0.25f };
    float macroModal   { 0.15f };

    // Deck 02
    float            bassLevel        { 0.80f };
    BassVoiceMode    bassVoiceMode    { BassVoiceMode::MonoLegato };
    BassChordMode    bassChordMode    { BassChordMode::Single };
    float            bassGlideMs      { 25.0f };
    BaseSpectrumType baseSpectrum     { BaseSpectrumType::Saw };
    bool             subLockEnable    { true };
    float            subLevel         { 0.70f };
    SubOctaveMode    subOctave        { SubOctaveMode::SameOctave };
    float            framePosition    { 0.0f };
    float            frameSpeed       { 1.0f };
    float            morphAb          { 0.0f };
    float            pitchCurveAmt    { 0.50f };
    float            ampCurveAmt      { 0.50f };
    float            transientMix     { 0.35f };
    float            modalWarp        { 0.0f };
    ManifoldType     manifoldType     { ManifoldType::ChladniPlate };
    float            harmonicStretch  { 1.0f };
    float            oddEvenTilt      { 0.0f };
    StereoSpreadMode stereoSpreadMode { StereoSpreadMode::GoldenAngle };
    float            stereoWidth      { 0.65f };
    float            partialDetune    { 0.15f };

    // Deck 03
    SpectralFilterMode specFilterMode  { SpectralFilterMode::LP24 };
    float              specCutoff      { 1600.0f };
    float              specResonance   { 0.30f };
    float              formantVowel    { 0.0f };
    float              formantShift    { 0.0f };
    float              spectralFmDepth { 0.0f };
    SpectralFmRatio    spectralFmRatio { SpectralFmRatio::Two };
    float              spectralBlur    { 0.0f };

    // Deck 04
    WobbleShapePreset wobble1Shape   { WobbleShapePreset::SineWub };
    RateDivision      wobble1RateDiv { RateDivision::Div1_8 };
    float             wobble1FreeHz  { 2.0f };
    float             wobble1Depth   { 0.60f };
    WobbleDest        wobble1Dest    { WobbleDest::SpecCutoff };
    WobbleShapePreset wobble2Shape   { WobbleShapePreset::Sharkfin };
    RateDivision      wobble2RateDiv { RateDivision::Div1_4 };
    float             wobble2Depth   { 0.25f };
    WobbleDest        wobble2Dest    { WobbleDest::FormantVowel };
    float             lorenzRate     { 0.60f };
    float             lorenzChaos    { 0.50f };
    float             lorenzDepth    { 0.20f };
    LorenzDest        lorenzDest     { LorenzDest::MorphAndFrame };
    float             bassAttack     { 0.005f };
    float             bassDecay      { 0.35f };
    float             bassSustain    { 0.85f };
    float             bassRelease    { 0.12f };

    // Deck 05
    ZdfFilterMode zdfFilterMode  { ZdfFilterMode::LP24Fat };
    float         zdfCutoff      { 12000.0f };
    float         zdfResonance   { 0.20f };
    GrimeMode     grimeMode      { GrimeMode::TubeAsym };
    float         grimeDrive     { 0.25f };
    float         grimeTone      { 0.55f };
    bool          grimeSubBypass { true };
    float         ottSmash       { 0.30f };
    SpaceMode     spaceMode      { SpaceMode::DimensionChorus };
    float         chorusMix      { 0.20f };

    // Deck 06
    float percMasterLevel { 0.80f };
    float percGrimeDrive  { 0.20f };
    float percRoomMix     { 0.15f };
    float kickPitch       { 50.0f };
    float kickDecay       { 0.32f };
    float kickPunch       { 0.70f };
    float kickLevel       { 0.90f };
    float snarePitch      { 210.0f };
    float snareDecay      { 0.18f };
    float snareSnap       { 0.65f };
    float snareLevel      { 0.80f };
    float hatPitch        { 7500.0f };
    float hatDecay        { 0.06f };
    float hatMetal        { 0.60f };
    float hatLevel        { 0.65f };
    float foleyPitch      { 520.0f };
    float foleyDecay      { 0.22f };
    float foleyModal      { 0.50f };
    float foleyLevel      { 0.70f };

    [[nodiscard]] Hx64Parameters toDspParams() const noexcept {
        Hx64Parameters p;
        // Deck 00
        p.powerState     = powerState;
        p.masterBpm      = masterBpm;
        p.masterSwing    = masterSwing;
        p.seqPlaying     = seqPlaying;
        p.scaleType      = scaleType;
        p.rootNote       = std::clamp(rootNote, 0, 11);
        p.kickDuckAmount = kickDuckAmount;
        p.masterTrimDb   = masterTrimDb;
        p.limiterEnable  = limiterEnable;

        // Deck 01
        p.macroWobble    = macroWobble;
        p.macroGrime     = macroGrime;
        p.macroFormant   = macroFormant;
        p.macroModal     = macroModal;

        // Deck 02
        p.bassLevel        = bassLevel;
        p.bassVoiceMode    = bassVoiceMode;
        p.bassChordMode    = bassChordMode;
        p.bassGlideMs      = bassGlideMs;
        p.baseSpectrum     = baseSpectrum;
        p.subLockEnable    = subLockEnable;
        p.subLevel         = subLevel;
        p.subOctave        = subOctave;
        p.framePosition    = framePosition;
        p.frameSpeed       = frameSpeed;
        p.morphAb          = morphAb;
        p.pitchCurveAmt    = pitchCurveAmt;
        p.ampCurveAmt      = ampCurveAmt;
        p.transientMix     = transientMix;
        p.modalWarp        = modalWarp;
        p.manifoldType     = manifoldType;
        p.harmonicStretch  = harmonicStretch;
        p.oddEvenTilt      = oddEvenTilt;
        p.stereoSpreadMode = stereoSpreadMode;
        p.stereoWidth      = stereoWidth;
        p.partialDetune    = partialDetune;

        // Deck 03
        p.specFilterMode  = specFilterMode;
        p.specCutoff      = specCutoff;
        p.specResonance   = specResonance;
        p.formantVowel    = formantVowel;
        p.formantShift    = formantShift;
        p.spectralFmDepth = spectralFmDepth;
        p.spectralFmRatio = spectralFmRatio;
        p.spectralBlur    = spectralBlur;

        // Deck 04
        p.wobble1Shape   = wobble1Shape;
        p.wobble1RateDiv = wobble1RateDiv;
        p.wobble1FreeHz  = wobble1FreeHz;
        p.wobble1Depth   = wobble1Depth;
        p.wobble1Dest    = wobble1Dest;
        p.wobble2Shape   = wobble2Shape;
        p.wobble2RateDiv = wobble2RateDiv;
        p.wobble2Depth   = wobble2Depth;
        p.wobble2Dest    = wobble2Dest;
        p.lorenzRate     = lorenzRate;
        p.lorenzChaos    = lorenzChaos;
        p.lorenzDepth    = lorenzDepth;
        p.lorenzDest     = lorenzDest;
        p.bassAttack     = bassAttack;
        p.bassDecay      = bassDecay;
        p.bassSustain    = bassSustain;
        p.bassRelease    = bassRelease;

        // Deck 05
        p.zdfFilterMode  = zdfFilterMode;
        p.zdfCutoff      = zdfCutoff;
        p.zdfResonance   = zdfResonance;
        p.grimeMode      = grimeMode;
        p.grimeDrive     = grimeDrive;
        p.grimeTone      = grimeTone;
        p.grimeSubBypass = grimeSubBypass;
        p.ottSmash       = ottSmash;
        p.spaceMode      = spaceMode;
        p.chorusMix      = chorusMix;

        // Deck 06
        p.percMasterLevel = percMasterLevel;
        p.percGrimeDrive  = percGrimeDrive;
        p.percRoomMix     = percRoomMix;
        p.kickPitch       = kickPitch;
        p.kickDecay       = kickDecay;
        p.kickPunch       = kickPunch;
        p.kickLevel       = kickLevel;
        p.snarePitch      = snarePitch;
        p.snareDecay      = snareDecay;
        p.snareSnap       = snareSnap;
        p.snareLevel      = snareLevel;
        p.hatPitch        = hatPitch;
        p.hatDecay        = hatDecay;
        p.hatMetal        = hatMetal;
        p.hatLevel        = hatLevel;
        p.foleyPitch      = foleyPitch;
        p.foleyDecay      = foleyDecay;
        p.foleyModal      = foleyModal;
        p.foleyLevel      = foleyLevel;

        return p;
    }

    [[nodiscard]] Hx64Parameters toDspParams(const std::array<float, kNumBassPartials>& partialMask) const noexcept {
        Hx64Parameters p = toDspParams();
        p.partialMask = partialMask;
        return p;
    }
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

// ============================================================================
// Cached Atomic Parameter Pointers for Wait-Free Audio-Thread Snapshotting
// ============================================================================
struct Hx64AtomicPointers {
    // Deck 00
    std::atomic<float>* powerState     { nullptr };
    std::atomic<float>* masterBpm      { nullptr };
    std::atomic<float>* masterSwing    { nullptr };
    std::atomic<float>* seqPlaying     { nullptr };
    std::atomic<float>* scaleType      { nullptr };
    std::atomic<float>* rootNote       { nullptr };
    std::atomic<float>* kickDuckAmount { nullptr };
    std::atomic<float>* masterTrimDb   { nullptr };
    std::atomic<float>* limiterEnable  { nullptr };

    // Deck 01
    std::atomic<float>* macroWobble  { nullptr };
    std::atomic<float>* macroGrime   { nullptr };
    std::atomic<float>* macroFormant { nullptr };
    std::atomic<float>* macroModal   { nullptr };

    // Deck 02
    std::atomic<float>* bassLevel        { nullptr };
    std::atomic<float>* bassVoiceMode    { nullptr };
    std::atomic<float>* bassChordMode    { nullptr };
    std::atomic<float>* bassGlideMs      { nullptr };
    std::atomic<float>* baseSpectrum     { nullptr };
    std::atomic<float>* subLockEnable    { nullptr };
    std::atomic<float>* subLevel         { nullptr };
    std::atomic<float>* subOctave        { nullptr };
    std::atomic<float>* framePosition    { nullptr };
    std::atomic<float>* frameSpeed       { nullptr };
    std::atomic<float>* morphAb          { nullptr };
    std::atomic<float>* pitchCurveAmt    { nullptr };
    std::atomic<float>* ampCurveAmt      { nullptr };
    std::atomic<float>* transientMix     { nullptr };
    std::atomic<float>* modalWarp        { nullptr };
    std::atomic<float>* manifoldType     { nullptr };
    std::atomic<float>* harmonicStretch  { nullptr };
    std::atomic<float>* oddEvenTilt      { nullptr };
    std::atomic<float>* stereoSpreadMode { nullptr };
    std::atomic<float>* stereoWidth      { nullptr };
    std::atomic<float>* partialDetune    { nullptr };

    // Deck 03
    std::atomic<float>* specFilterMode  { nullptr };
    std::atomic<float>* specCutoff      { nullptr };
    std::atomic<float>* specResonance   { nullptr };
    std::atomic<float>* formantVowel    { nullptr };
    std::atomic<float>* formantShift    { nullptr };
    std::atomic<float>* spectralFmDepth { nullptr };
    std::atomic<float>* spectralFmRatio { nullptr };
    std::atomic<float>* spectralBlur    { nullptr };

    // Deck 04
    std::atomic<float>* wobble1Shape   { nullptr };
    std::atomic<float>* wobble1RateDiv { nullptr };
    std::atomic<float>* wobble1FreeHz  { nullptr };
    std::atomic<float>* wobble1Depth   { nullptr };
    std::atomic<float>* wobble1Dest    { nullptr };
    std::atomic<float>* wobble2Shape   { nullptr };
    std::atomic<float>* wobble2RateDiv { nullptr };
    std::atomic<float>* wobble2Depth   { nullptr };
    std::atomic<float>* wobble2Dest    { nullptr };
    std::atomic<float>* lorenzRate     { nullptr };
    std::atomic<float>* lorenzChaos    { nullptr };
    std::atomic<float>* lorenzDepth    { nullptr };
    std::atomic<float>* lorenzDest     { nullptr };
    std::atomic<float>* bassAttack     { nullptr };
    std::atomic<float>* bassDecay      { nullptr };
    std::atomic<float>* bassSustain    { nullptr };
    std::atomic<float>* bassRelease    { nullptr };

    // Deck 05
    std::atomic<float>* zdfFilterMode  { nullptr };
    std::atomic<float>* zdfCutoff      { nullptr };
    std::atomic<float>* zdfResonance   { nullptr };
    std::atomic<float>* grimeMode      { nullptr };
    std::atomic<float>* grimeDrive     { nullptr };
    std::atomic<float>* grimeTone      { nullptr };
    std::atomic<float>* grimeSubBypass { nullptr };
    std::atomic<float>* ottSmash       { nullptr };
    std::atomic<float>* spaceMode      { nullptr };
    std::atomic<float>* chorusMix      { nullptr };

    // Deck 06
    std::atomic<float>* percMasterLevel { nullptr };
    std::atomic<float>* percGrimeDrive  { nullptr };
    std::atomic<float>* percRoomMix     { nullptr };
    std::atomic<float>* kickPitch       { nullptr };
    std::atomic<float>* kickDecay       { nullptr };
    std::atomic<float>* kickPunch       { nullptr };
    std::atomic<float>* kickLevel       { nullptr };
    std::atomic<float>* snarePitch      { nullptr };
    std::atomic<float>* snareDecay      { nullptr };
    std::atomic<float>* snareSnap       { nullptr };
    std::atomic<float>* snareLevel      { nullptr };
    std::atomic<float>* hatPitch        { nullptr };
    std::atomic<float>* hatDecay        { nullptr };
    std::atomic<float>* hatMetal        { nullptr };
    std::atomic<float>* hatLevel        { nullptr };
    std::atomic<float>* foleyPitch      { nullptr };
    std::atomic<float>* foleyDecay      { nullptr };
    std::atomic<float>* foleyModal      { nullptr };
    std::atomic<float>* foleyLevel      { nullptr };

    void initialize(juce::AudioProcessorValueTreeState& apvts) noexcept {
        // Deck 00
        powerState     = apvts.getRawParameterValue(ParamIDs::powerState.getParamID());
        masterBpm      = apvts.getRawParameterValue(ParamIDs::masterBpm.getParamID());
        masterSwing    = apvts.getRawParameterValue(ParamIDs::masterSwing.getParamID());
        seqPlaying     = apvts.getRawParameterValue(ParamIDs::seqPlaying.getParamID());
        scaleType      = apvts.getRawParameterValue(ParamIDs::scaleType.getParamID());
        rootNote       = apvts.getRawParameterValue(ParamIDs::rootNote.getParamID());
        kickDuckAmount = apvts.getRawParameterValue(ParamIDs::kickDuckAmount.getParamID());
        masterTrimDb   = apvts.getRawParameterValue(ParamIDs::masterTrimDb.getParamID());
        limiterEnable  = apvts.getRawParameterValue(ParamIDs::limiterEnable.getParamID());

        // Deck 01
        macroWobble  = apvts.getRawParameterValue(ParamIDs::macroWobble.getParamID());
        macroGrime   = apvts.getRawParameterValue(ParamIDs::macroGrime.getParamID());
        macroFormant = apvts.getRawParameterValue(ParamIDs::macroFormant.getParamID());
        macroModal   = apvts.getRawParameterValue(ParamIDs::macroModal.getParamID());

        // Deck 02
        bassLevel        = apvts.getRawParameterValue(ParamIDs::bassLevel.getParamID());
        bassVoiceMode    = apvts.getRawParameterValue(ParamIDs::bassVoiceMode.getParamID());
        bassChordMode    = apvts.getRawParameterValue(ParamIDs::bassChordMode.getParamID());
        bassGlideMs      = apvts.getRawParameterValue(ParamIDs::bassGlideMs.getParamID());
        baseSpectrum     = apvts.getRawParameterValue(ParamIDs::baseSpectrum.getParamID());
        subLockEnable    = apvts.getRawParameterValue(ParamIDs::subLockEnable.getParamID());
        subLevel         = apvts.getRawParameterValue(ParamIDs::subLevel.getParamID());
        subOctave        = apvts.getRawParameterValue(ParamIDs::subOctave.getParamID());
        framePosition    = apvts.getRawParameterValue(ParamIDs::framePosition.getParamID());
        frameSpeed       = apvts.getRawParameterValue(ParamIDs::frameSpeed.getParamID());
        morphAb          = apvts.getRawParameterValue(ParamIDs::morphAb.getParamID());
        pitchCurveAmt    = apvts.getRawParameterValue(ParamIDs::pitchCurveAmt.getParamID());
        ampCurveAmt      = apvts.getRawParameterValue(ParamIDs::ampCurveAmt.getParamID());
        transientMix     = apvts.getRawParameterValue(ParamIDs::transientMix.getParamID());
        modalWarp        = apvts.getRawParameterValue(ParamIDs::modalWarp.getParamID());
        manifoldType     = apvts.getRawParameterValue(ParamIDs::manifoldType.getParamID());
        harmonicStretch  = apvts.getRawParameterValue(ParamIDs::harmonicStretch.getParamID());
        oddEvenTilt      = apvts.getRawParameterValue(ParamIDs::oddEvenTilt.getParamID());
        stereoSpreadMode = apvts.getRawParameterValue(ParamIDs::stereoSpreadMode.getParamID());
        stereoWidth      = apvts.getRawParameterValue(ParamIDs::stereoWidth.getParamID());
        partialDetune    = apvts.getRawParameterValue(ParamIDs::partialDetune.getParamID());

        // Deck 03
        specFilterMode  = apvts.getRawParameterValue(ParamIDs::specFilterMode.getParamID());
        specCutoff      = apvts.getRawParameterValue(ParamIDs::specCutoff.getParamID());
        specResonance   = apvts.getRawParameterValue(ParamIDs::specResonance.getParamID());
        formantVowel    = apvts.getRawParameterValue(ParamIDs::formantVowel.getParamID());
        formantShift    = apvts.getRawParameterValue(ParamIDs::formantShift.getParamID());
        spectralFmDepth = apvts.getRawParameterValue(ParamIDs::spectralFmDepth.getParamID());
        spectralFmRatio = apvts.getRawParameterValue(ParamIDs::spectralFmRatio.getParamID());
        spectralBlur    = apvts.getRawParameterValue(ParamIDs::spectralBlur.getParamID());

        // Deck 04
        wobble1Shape   = apvts.getRawParameterValue(ParamIDs::wobble1Shape.getParamID());
        wobble1RateDiv = apvts.getRawParameterValue(ParamIDs::wobble1RateDiv.getParamID());
        wobble1FreeHz  = apvts.getRawParameterValue(ParamIDs::wobble1FreeHz.getParamID());
        wobble1Depth   = apvts.getRawParameterValue(ParamIDs::wobble1Depth.getParamID());
        wobble1Dest    = apvts.getRawParameterValue(ParamIDs::wobble1Dest.getParamID());
        wobble2Shape   = apvts.getRawParameterValue(ParamIDs::wobble2Shape.getParamID());
        wobble2RateDiv = apvts.getRawParameterValue(ParamIDs::wobble2RateDiv.getParamID());
        wobble2Depth   = apvts.getRawParameterValue(ParamIDs::wobble2Depth.getParamID());
        wobble2Dest    = apvts.getRawParameterValue(ParamIDs::wobble2Dest.getParamID());
        lorenzRate     = apvts.getRawParameterValue(ParamIDs::lorenzRate.getParamID());
        lorenzChaos    = apvts.getRawParameterValue(ParamIDs::lorenzChaos.getParamID());
        lorenzDepth    = apvts.getRawParameterValue(ParamIDs::lorenzDepth.getParamID());
        lorenzDest     = apvts.getRawParameterValue(ParamIDs::lorenzDest.getParamID());
        bassAttack     = apvts.getRawParameterValue(ParamIDs::bassAttack.getParamID());
        bassDecay      = apvts.getRawParameterValue(ParamIDs::bassDecay.getParamID());
        bassSustain    = apvts.getRawParameterValue(ParamIDs::bassSustain.getParamID());
        bassRelease    = apvts.getRawParameterValue(ParamIDs::bassRelease.getParamID());

        // Deck 05
        zdfFilterMode  = apvts.getRawParameterValue(ParamIDs::zdfFilterMode.getParamID());
        zdfCutoff      = apvts.getRawParameterValue(ParamIDs::zdfCutoff.getParamID());
        zdfResonance   = apvts.getRawParameterValue(ParamIDs::zdfResonance.getParamID());
        grimeMode      = apvts.getRawParameterValue(ParamIDs::grimeMode.getParamID());
        grimeDrive     = apvts.getRawParameterValue(ParamIDs::grimeDrive.getParamID());
        grimeTone      = apvts.getRawParameterValue(ParamIDs::grimeTone.getParamID());
        grimeSubBypass = apvts.getRawParameterValue(ParamIDs::grimeSubBypass.getParamID());
        ottSmash       = apvts.getRawParameterValue(ParamIDs::ottSmash.getParamID());
        spaceMode      = apvts.getRawParameterValue(ParamIDs::spaceMode.getParamID());
        chorusMix      = apvts.getRawParameterValue(ParamIDs::chorusMix.getParamID());

        // Deck 06
        percMasterLevel = apvts.getRawParameterValue(ParamIDs::percMasterLevel.getParamID());
        percGrimeDrive  = apvts.getRawParameterValue(ParamIDs::percGrimeDrive.getParamID());
        percRoomMix     = apvts.getRawParameterValue(ParamIDs::percRoomMix.getParamID());
        kickPitch       = apvts.getRawParameterValue(ParamIDs::kickPitch.getParamID());
        kickDecay       = apvts.getRawParameterValue(ParamIDs::kickDecay.getParamID());
        kickPunch       = apvts.getRawParameterValue(ParamIDs::kickPunch.getParamID());
        kickLevel       = apvts.getRawParameterValue(ParamIDs::kickLevel.getParamID());
        snarePitch      = apvts.getRawParameterValue(ParamIDs::snarePitch.getParamID());
        snareDecay      = apvts.getRawParameterValue(ParamIDs::snareDecay.getParamID());
        snareSnap       = apvts.getRawParameterValue(ParamIDs::snareSnap.getParamID());
        snareLevel      = apvts.getRawParameterValue(ParamIDs::snareLevel.getParamID());
        hatPitch        = apvts.getRawParameterValue(ParamIDs::hatPitch.getParamID());
        hatDecay        = apvts.getRawParameterValue(ParamIDs::hatDecay.getParamID());
        hatMetal        = apvts.getRawParameterValue(ParamIDs::hatMetal.getParamID());
        hatLevel        = apvts.getRawParameterValue(ParamIDs::hatLevel.getParamID());
        foleyPitch      = apvts.getRawParameterValue(ParamIDs::foleyPitch.getParamID());
        foleyDecay      = apvts.getRawParameterValue(ParamIDs::foleyDecay.getParamID());
        foleyModal      = apvts.getRawParameterValue(ParamIDs::foleyModal.getParamID());
        foleyLevel      = apvts.getRawParameterValue(ParamIDs::foleyLevel.getParamID());
    }

    [[nodiscard]] Hx64ParameterSnapshot loadSnapshot() const noexcept {
        auto loadFloat = [](const std::atomic<float>* ptr, float defVal) noexcept -> float {
            return (ptr != nullptr) ? ptr->load(std::memory_order_relaxed) : defVal;
        };
        auto loadBool = [](const std::atomic<float>* ptr, bool defVal) noexcept -> bool {
            return (ptr != nullptr) ? (ptr->load(std::memory_order_relaxed) > 0.5f) : defVal;
        };
        auto loadInt = [](const std::atomic<float>* ptr, int defVal) noexcept -> int {
            return (ptr != nullptr) ? static_cast<int>(std::round(ptr->load(std::memory_order_relaxed))) : defVal;
        };

        Hx64ParameterSnapshot s;

        // Deck 00
        s.powerState     = loadBool(powerState, true);
        s.masterBpm      = loadFloat(masterBpm, 140.0f);
        s.masterSwing    = loadFloat(masterSwing, 0.0f);
        s.seqPlaying     = loadBool(seqPlaying, false);
        s.scaleType      = enumFromIndex<ScaleType>(loadInt(scaleType, 1), kNumScaleTypes, ScaleType::Minor);
        s.rootNote       = std::clamp(loadInt(rootNote, 0), 0, 11);
        s.kickDuckAmount = loadFloat(kickDuckAmount, 0.35f);
        s.masterTrimDb   = loadFloat(masterTrimDb, 0.0f);
        s.limiterEnable  = loadBool(limiterEnable, true);

        // Deck 01
        s.macroWobble  = loadFloat(macroWobble, 0.50f);
        s.macroGrime   = loadFloat(macroGrime, 0.30f);
        s.macroFormant = loadFloat(macroFormant, 0.25f);
        s.macroModal   = loadFloat(macroModal, 0.15f);

        // Deck 02
        s.bassLevel        = loadFloat(bassLevel, 0.80f);
        s.bassVoiceMode    = enumFromIndex<BassVoiceMode>(loadInt(bassVoiceMode, 0), kNumBassVoiceModes, BassVoiceMode::MonoLegato);
        s.bassChordMode    = enumFromIndex<BassChordMode>(loadInt(bassChordMode, 0), kNumBassChordModes, BassChordMode::Single);
        s.bassGlideMs      = loadFloat(bassGlideMs, 25.0f);
        s.baseSpectrum     = enumFromIndex<BaseSpectrumType>(loadInt(baseSpectrum, 0), kNumBaseSpectrumTypes, BaseSpectrumType::Saw);
        s.subLockEnable    = loadBool(subLockEnable, true);
        s.subLevel         = loadFloat(subLevel, 0.70f);
        s.subOctave        = enumFromIndex<SubOctaveMode>(loadInt(subOctave, 0), kNumSubOctaveModes, SubOctaveMode::SameOctave);
        s.framePosition    = loadFloat(framePosition, 0.0f);
        s.frameSpeed       = loadFloat(frameSpeed, 1.0f);
        s.morphAb          = loadFloat(morphAb, 0.0f);
        s.pitchCurveAmt    = loadFloat(pitchCurveAmt, 0.50f);
        s.ampCurveAmt      = loadFloat(ampCurveAmt, 0.50f);
        s.transientMix     = loadFloat(transientMix, 0.35f);
        s.modalWarp        = loadFloat(modalWarp, 0.0f);
        s.manifoldType     = enumFromIndex<ManifoldType>(loadInt(manifoldType, 0), kNumManifoldTypes, ManifoldType::ChladniPlate);
        s.harmonicStretch  = loadFloat(harmonicStretch, 1.0f);
        s.oddEvenTilt      = loadFloat(oddEvenTilt, 0.0f);
        s.stereoSpreadMode = enumFromIndex<StereoSpreadMode>(loadInt(stereoSpreadMode, 1), kNumStereoSpreadModes, StereoSpreadMode::GoldenAngle);
        s.stereoWidth      = loadFloat(stereoWidth, 0.65f);
        s.partialDetune    = loadFloat(partialDetune, 0.15f);

        // Deck 03
        s.specFilterMode  = enumFromIndex<SpectralFilterMode>(loadInt(specFilterMode, 0), kNumSpectralFilterModes, SpectralFilterMode::LP24);
        s.specCutoff      = loadFloat(specCutoff, 1600.0f);
        s.specResonance   = loadFloat(specResonance, 0.30f);
        s.formantVowel    = loadFloat(formantVowel, 0.0f);
        s.formantShift    = loadFloat(formantShift, 0.0f);
        s.spectralFmDepth = loadFloat(spectralFmDepth, 0.0f);
        s.spectralFmRatio = enumFromIndex<SpectralFmRatio>(loadInt(spectralFmRatio, 3), kNumSpectralFmRatios, SpectralFmRatio::Two);
        s.spectralBlur    = loadFloat(spectralBlur, 0.0f);

        // Deck 04
        s.wobble1Shape   = enumFromIndex<WobbleShapePreset>(loadInt(wobble1Shape, 0), kNumWobbleShapePresets, WobbleShapePreset::SineWub);
        s.wobble1RateDiv = enumFromIndex<RateDivision>(loadInt(wobble1RateDiv, 8), kNumRateDivisions, RateDivision::Div1_8);
        s.wobble1FreeHz  = loadFloat(wobble1FreeHz, 2.0f);
        s.wobble1Depth   = loadFloat(wobble1Depth, 0.60f);
        s.wobble1Dest    = enumFromIndex<WobbleDest>(loadInt(wobble1Dest, 0), kNumWobbleDests, WobbleDest::SpecCutoff);
        s.wobble2Shape   = enumFromIndex<WobbleShapePreset>(loadInt(wobble2Shape, 1), kNumWobbleShapePresets, WobbleShapePreset::Sharkfin);
        s.wobble2RateDiv = enumFromIndex<RateDivision>(loadInt(wobble2RateDiv, 5), kNumRateDivisions, RateDivision::Div1_4);
        s.wobble2Depth   = loadFloat(wobble2Depth, 0.25f);
        s.wobble2Dest    = enumFromIndex<WobbleDest>(loadInt(wobble2Dest, 1), kNumWobbleDests, WobbleDest::FormantVowel);
        s.lorenzRate     = loadFloat(lorenzRate, 0.60f);
        s.lorenzChaos    = loadFloat(lorenzChaos, 0.50f);
        s.lorenzDepth    = loadFloat(lorenzDepth, 0.20f);
        s.lorenzDest     = enumFromIndex<LorenzDest>(loadInt(lorenzDest, 0), kNumLorenzDests, LorenzDest::MorphAndFrame);
        s.bassAttack     = loadFloat(bassAttack, 0.005f);
        s.bassDecay      = loadFloat(bassDecay, 0.35f);
        s.bassSustain    = loadFloat(bassSustain, 0.85f);
        s.bassRelease    = loadFloat(bassRelease, 0.12f);

        // Deck 05
        s.zdfFilterMode  = enumFromIndex<ZdfFilterMode>(loadInt(zdfFilterMode, 1), kNumZdfFilterModes, ZdfFilterMode::LP24Fat);
        s.zdfCutoff      = loadFloat(zdfCutoff, 12000.0f);
        s.zdfResonance   = loadFloat(zdfResonance, 0.20f);
        s.grimeMode      = enumFromIndex<GrimeMode>(loadInt(grimeMode, 0), kNumGrimeModes, GrimeMode::TubeAsym);
        s.grimeDrive     = loadFloat(grimeDrive, 0.25f);
        s.grimeTone      = loadFloat(grimeTone, 0.55f);
        s.grimeSubBypass = loadBool(grimeSubBypass, true);
        s.ottSmash       = loadFloat(ottSmash, 0.30f);
        s.spaceMode      = enumFromIndex<SpaceMode>(loadInt(spaceMode, 0), kNumSpaceModes, SpaceMode::DimensionChorus);
        s.chorusMix      = loadFloat(chorusMix, 0.20f);

        // Deck 06
        s.percMasterLevel = loadFloat(percMasterLevel, 0.80f);
        s.percGrimeDrive  = loadFloat(percGrimeDrive, 0.20f);
        s.percRoomMix     = loadFloat(percRoomMix, 0.15f);
        s.kickPitch       = loadFloat(kickPitch, 50.0f);
        s.kickDecay       = loadFloat(kickDecay, 0.32f);
        s.kickPunch       = loadFloat(kickPunch, 0.70f);
        s.kickLevel       = loadFloat(kickLevel, 0.90f);
        s.snarePitch      = loadFloat(snarePitch, 210.0f);
        s.snareDecay      = loadFloat(snareDecay, 0.18f);
        s.snareSnap       = loadFloat(snareSnap, 0.65f);
        s.snareLevel      = loadFloat(snareLevel, 0.80f);
        s.hatPitch        = loadFloat(hatPitch, 7500.0f);
        s.hatDecay        = loadFloat(hatDecay, 0.06f);
        s.hatMetal        = loadFloat(hatMetal, 0.60f);
        s.hatLevel        = loadFloat(hatLevel, 0.65f);
        s.foleyPitch      = loadFloat(foleyPitch, 520.0f);
        s.foleyDecay      = loadFloat(foleyDecay, 0.22f);
        s.foleyModal      = loadFloat(foleyModal, 0.50f);
        s.foleyLevel      = loadFloat(foleyLevel, 0.70f);

        return s;
    }
};

// ============================================================================
// APVTS ParameterLayout Factory (Creates All 86 Parameters)
// ============================================================================
inline juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout() {
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;
    params.reserve(kNumApvtsParameters);

    auto addPercent = [&](const juce::ParameterID& id, const char* name, float defVal,
                          float minVal = 0.0f, float maxVal = 1.0f, float skew = 1.0f) {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            id, name,
            juce::NormalisableRange<float>(minVal, maxVal, 0.001f, skew),
            defVal,
            juce::AudioParameterFloatAttributes().withLabel("%")
                .withStringFromValueFunction([](float val, int) {
                    return juce::String(static_cast<int>(std::round(val * 100.0f))) + " %";
                })));
    };

    auto addHz = [&](const juce::ParameterID& id, const char* name,
                     float minHz, float maxHz, float defHz, float skew) {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            id, name,
            juce::NormalisableRange<float>(minHz, maxHz, 0.01f, skew),
            defHz,
            juce::AudioParameterFloatAttributes().withLabel("Hz")
                .withStringFromValueFunction([](float val, int) {
                    if (val >= 1000.0f) {
                        return juce::String(val * 0.001f, 2) + " kHz";
                    }
                    return juce::String(val, (val < 10.0f) ? 2 : 1) + " Hz";
                })));
    };

    auto addSeconds = [&](const juce::ParameterID& id, const char* name,
                          float minSec, float maxSec, float defSec, float skew) {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            id, name,
            juce::NormalisableRange<float>(minSec, maxSec, 0.001f, skew),
            defSec,
            juce::AudioParameterFloatAttributes().withLabel("s")
                .withStringFromValueFunction([](float val, int) {
                    if (val < 1.0f) {
                        return juce::String(static_cast<int>(std::round(val * 1000.0f))) + " ms";
                    }
                    return juce::String(val, 2) + " s";
                })));
    };

    // ------------------------------------------------------------------------
    // Deck 00: Global / Groove Clock (9)
    // ------------------------------------------------------------------------
    params.push_back(std::make_unique<juce::AudioParameterBool>(ParamIDs::powerState, "Power State", true));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        ParamIDs::masterBpm, "Master BPM",
        juce::NormalisableRange<float>(60.0f, 200.0f, 0.1f, 1.0f),
        140.0f,
        juce::AudioParameterFloatAttributes().withLabel("BPM")
            .withStringFromValueFunction([](float val, int) {
                return juce::String(val, 1) + " BPM";
            })));

    addPercent(ParamIDs::masterSwing, "Master Swing", 0.0f, 0.0f, 0.75f, 1.0f);
    params.push_back(std::make_unique<juce::AudioParameterBool>(ParamIDs::seqPlaying, "Sequencer Play", false));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::scaleType, "Scale Type", getScaleTypeChoices(), 1));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::rootNote, "Root Note", getRootNoteChoices(), 0));
    addPercent(ParamIDs::kickDuckAmount, "Kick Duck Amount", 0.35f);

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        ParamIDs::masterTrimDb, "Master Trim",
        juce::NormalisableRange<float>(-24.0f, 12.0f, 0.1f, 1.0f),
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")
            .withStringFromValueFunction([](float val, int) {
                return juce::String(val, 1) + " dB";
            })));

    params.push_back(std::make_unique<juce::AudioParameterBool>(ParamIDs::limiterEnable, "True-Peak Limiter", true));

    // ------------------------------------------------------------------------
    // Deck 01: Performance Macros (4)
    // ------------------------------------------------------------------------
    addPercent(ParamIDs::macroWobble,  "Macro Wobble",  0.50f);
    addPercent(ParamIDs::macroGrime,   "Macro Grime",   0.30f);
    addPercent(ParamIDs::macroFormant, "Macro Formant", 0.25f);
    addPercent(ParamIDs::macroModal,   "Macro Modal",   0.15f);

    // ------------------------------------------------------------------------
    // Deck 02: Part B — 64-Partial Additive & Modal Core (21)
    // ------------------------------------------------------------------------
    addPercent(ParamIDs::bassLevel, "Bass Level", 0.80f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::bassVoiceMode, "Voice Mode", getBassVoiceModeChoices(), 0));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::bassChordMode, "Bass Chord Mode", getBassChordModeChoices(), 0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        ParamIDs::bassGlideMs, "Legato Glide",
        juce::NormalisableRange<float>(0.0f, 500.0f, 0.5f, 0.4f),
        25.0f,
        juce::AudioParameterFloatAttributes().withLabel("ms")
            .withStringFromValueFunction([](float val, int) {
                return juce::String(val, 1) + " ms";
            })));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::baseSpectrum, "Base Spectrum", getBaseSpectrumChoices(), 0));
    params.push_back(std::make_unique<juce::AudioParameterBool>(ParamIDs::subLockEnable, "Mono Sub Lock", true));
    addPercent(ParamIDs::subLevel, "Sub Level", 0.70f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::subOctave, "Sub Octave", getSubOctaveChoices(), 0));
    addPercent(ParamIDs::framePosition, "Frame Position", 0.0f);

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        ParamIDs::frameSpeed, "Frame Speed",
        juce::NormalisableRange<float>(0.0f, 4.0f, 0.01f, 0.7f),
        1.0f,
        juce::AudioParameterFloatAttributes().withLabel("x")
            .withStringFromValueFunction([](float val, int) {
                return juce::String(val, 2) + " x";
            })));

    addPercent(ParamIDs::morphAb,       "Morph A/B",       0.0f);
    addPercent(ParamIDs::pitchCurveAmt, "Pitch Curve Amt", 0.50f);
    addPercent(ParamIDs::ampCurveAmt,   "Amp Curve Amt",   0.50f);
    addPercent(ParamIDs::transientMix,  "Transient Mix",   0.35f);
    addPercent(ParamIDs::modalWarp,     "Modal Warp",      0.0f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::manifoldType, "Modal Manifold", getManifoldTypeChoices(), 0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        ParamIDs::harmonicStretch, "Harmonic Stretch",
        juce::NormalisableRange<float>(0.5f, 2.0f, 0.005f, 0.8f),
        1.0f,
        juce::AudioParameterFloatAttributes().withLabel("x")
            .withStringFromValueFunction([](float val, int) {
                return juce::String(val, 2) + " x";
            })));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        ParamIDs::oddEvenTilt, "Odd / Even Tilt",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.005f, 1.0f),
        0.0f,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction([](float val, int) {
                return juce::String(val, 2);
            })));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::stereoSpreadMode, "Stereo Spread Mode", getStereoSpreadChoices(), 1));
    addPercent(ParamIDs::stereoWidth,   "Stereo Width",   0.65f);
    addPercent(ParamIDs::partialDetune, "Partial Detune", 0.15f);

    // ------------------------------------------------------------------------
    // Deck 03: Part B — Spectral Sculptor (8)
    // ------------------------------------------------------------------------
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::specFilterMode, "Spectral Filter", getSpectralFilterModeChoices(), 0));
    addHz(ParamIDs::specCutoff, "Spectral Cutoff", 20.0f, 20000.0f, 1600.0f, 0.25f);
    addPercent(ParamIDs::specResonance, "Spectral Resonance", 0.30f);
    addPercent(ParamIDs::formantVowel,  "Formant Vowel",      0.0f);

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        ParamIDs::formantShift, "Formant Shift",
        juce::NormalisableRange<float>(-12.0f, 12.0f, 0.05f, 1.0f),
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel("st")
            .withStringFromValueFunction([](float val, int) {
                return juce::String(val, 1) + " st";
            })));

    addPercent(ParamIDs::spectralFmDepth, "Spectral FM Depth", 0.0f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::spectralFmRatio, "Spectral FM Ratio", getSpectralFmRatioChoices(), 3));
    addPercent(ParamIDs::spectralBlur, "Spectral Blur", 0.0f);

    // ------------------------------------------------------------------------
    // Deck 04: Modulation & Wobble Hub (17)
    // ------------------------------------------------------------------------
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::wobble1Shape,   "Wobble 1 Shape", getWobbleShapeChoices(), 0));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::wobble1RateDiv, "Wobble 1 Rate",  getRateDivisionChoices(), 8));
    addHz(ParamIDs::wobble1FreeHz, "Wobble 1 Free Hz", 0.05f, 30.0f, 2.0f, 0.35f);
    addPercent(ParamIDs::wobble1Depth, "Wobble 1 Depth", 0.60f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::wobble1Dest,    "Wobble 1 Dest",  getWobbleDestChoices(), 0));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::wobble2Shape,   "Wobble 2 Shape", getWobbleShapeChoices(), 1));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::wobble2RateDiv, "Wobble 2 Rate",  getRateDivisionChoices(), 5));
    addPercent(ParamIDs::wobble2Depth, "Wobble 2 Depth", 0.25f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::wobble2Dest,    "Wobble 2 Dest",  getWobbleDestChoices(), 1));

    addHz(ParamIDs::lorenzRate, "Lorenz Rate", 0.01f, 10.0f, 0.60f, 0.4f);
    addPercent(ParamIDs::lorenzChaos, "Lorenz Chaos", 0.50f);
    addPercent(ParamIDs::lorenzDepth, "Lorenz Depth", 0.20f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::lorenzDest, "Lorenz Dest", getLorenzDestChoices(), 0));

    addSeconds(ParamIDs::bassAttack,  "Bass Attack",  0.001f, 2.0f, 0.005f, 0.35f);
    addSeconds(ParamIDs::bassDecay,   "Bass Decay",   0.01f,  4.0f, 0.35f,  0.35f);
    addPercent(ParamIDs::bassSustain, "Bass Sustain", 0.85f);
    addSeconds(ParamIDs::bassRelease, "Bass Release", 0.005f, 4.0f, 0.12f,  0.35f);

    // ------------------------------------------------------------------------
    // Deck 05: Part B — Grime, Space & Dynamics Chain (10)
    // ------------------------------------------------------------------------
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::zdfFilterMode, "ZDF Filter Mode", getZdfFilterModeChoices(), 1));
    addHz(ParamIDs::zdfCutoff, "ZDF Cutoff", 20.0f, 20000.0f, 12000.0f, 0.25f);
    addPercent(ParamIDs::zdfResonance, "ZDF Resonance", 0.20f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::grimeMode, "Grime Shaper Mode", getGrimeModeChoices(), 0));
    addPercent(ParamIDs::grimeDrive, "Grime Drive", 0.25f);
    addPercent(ParamIDs::grimeTone,  "Grime Tone",  0.55f);
    params.push_back(std::make_unique<juce::AudioParameterBool>(ParamIDs::grimeSubBypass, "Sub Crossover Lock", true));
    addPercent(ParamIDs::ottSmash,   "OTT Multiband Smash", 0.30f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(ParamIDs::spaceMode, "Space Mode", getSpaceModeChoices(), 0));
    addPercent(ParamIDs::chorusMix,  "Space Mix",           0.20f);

    // ------------------------------------------------------------------------
    // Deck 06: Part A — Micro-Percussion Engine (19)
    // ------------------------------------------------------------------------
    addPercent(ParamIDs::percMasterLevel, "Perc Master Level", 0.80f);
    addPercent(ParamIDs::percGrimeDrive,  "Perc Grime Drive",  0.20f);
    addPercent(ParamIDs::percRoomMix,     "Perc Room Mix",     0.15f);

    addHz(ParamIDs::kickPitch, "Kick Pitch", 30.0f, 120.0f, 50.0f, 0.6f);
    addSeconds(ParamIDs::kickDecay, "Kick Decay", 0.05f, 1.5f, 0.32f, 0.45f);
    addPercent(ParamIDs::kickPunch, "Kick Punch", 0.70f);
    addPercent(ParamIDs::kickLevel, "Kick Level", 0.90f);

    addHz(ParamIDs::snarePitch, "Snare Pitch", 100.0f, 600.0f, 210.0f, 0.5f);
    addSeconds(ParamIDs::snareDecay, "Snare Decay", 0.02f, 0.8f, 0.18f, 0.45f);
    addPercent(ParamIDs::snareSnap,  "Snare Snap",  0.65f);
    addPercent(ParamIDs::snareLevel, "Snare Level", 0.80f);

    addHz(ParamIDs::hatPitch, "Hat Pitch", 2000.0f, 14000.0f, 7500.0f, 0.5f);
    addSeconds(ParamIDs::hatDecay, "Hat Decay", 0.005f, 0.5f, 0.06f, 0.35f);
    addPercent(ParamIDs::hatMetal, "Hat Metal", 0.60f);
    addPercent(ParamIDs::hatLevel, "Hat Level", 0.65f);

    addHz(ParamIDs::foleyPitch, "Foley Pitch", 80.0f, 4000.0f, 520.0f, 0.35f);
    addSeconds(ParamIDs::foleyDecay, "Foley Decay", 0.01f, 1.5f, 0.22f, 0.4f);
    addPercent(ParamIDs::foleyModal, "Foley Modal Warp", 0.50f);
    addPercent(ParamIDs::foleyLevel, "Foley Level",      0.70f);

    return { params.begin(), params.end() };
}

} // namespace braun::hx64
