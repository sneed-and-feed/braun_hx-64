#include "Hx64Presets.h"

#include <algorithm>
#include <cmath>

namespace braun::hx64 {

namespace {

[[nodiscard]] inline float applyMacroBipolar(float baseVal,
                                             float macro01,
                                             float upDelta,
                                             float downDelta,
                                             float lo,
                                             float hi) noexcept {
    const float m = safeClamp(macro01, 0.0f, 1.0f, 0.5f);
    const float delta = (m - 0.5f) * 2.0f; // [-1.0, +1.0], exactly 0.0 at neutral 0.5
    const float offset = (delta >= 0.0f) ? (delta * upDelta) : (delta * downDelta);
    return safeClamp(baseVal + offset, lo, hi, baseVal);
}

// Neutral calibrated baseline shared by factory presets before genre sculpting
[[nodiscard]] Hx64Parameters makeNeutralBase() noexcept {
    Hx64Parameters p;
    p.powerState     = true;
    p.masterBpm      = 140.0f;
    p.masterSwing    = 0.0f;
    p.seqPlaying     = false;
    p.scaleType      = ScaleType::Minor;
    p.rootNote       = 5; // F
    p.kickDuckAmount = 0.45f;
    p.masterTrimDb   = -1.5f; // Calibrated headroom so hot macros never clip
    p.limiterEnable  = true;

    // Neutral macro center = 0.50 -> applyMacrosToParams() is an exact identity at load
    p.macroWobble  = 0.50f;
    p.macroGrime   = 0.50f;
    p.macroFormant = 0.50f;
    p.macroModal   = 0.50f;

    p.bassLevel        = 0.80f;
    p.bassVoiceMode    = BassVoiceMode::MonoLegato;
    p.bassChordMode    = BassChordMode::Single;
    p.bassGlideMs      = 25.0f;
    p.baseSpectrum     = BaseSpectrumType::Saw;
    p.subLockEnable    = true;
    p.subLevel         = 0.72f;
    p.subOctave        = SubOctaveMode::SameOctave;
    p.framePosition    = 0.0f;
    p.frameSpeed       = 1.0f;
    p.morphAb          = 0.0f;
    p.pitchCurveAmt    = 0.0f;  // Clean & in-tune by default when samples are loaded
    p.ampCurveAmt      = 0.20f;
    p.transientMix     = 0.30f;
    p.modalWarp        = 0.0f;
    p.manifoldType     = ManifoldType::ChladniPlate;
    p.harmonicStretch  = 1.0f;
    p.oddEvenTilt      = 0.0f;
    p.stereoSpreadMode = StereoSpreadMode::GoldenAngle;
    p.stereoWidth      = 0.60f;
    p.partialDetune    = 0.08f;

    p.specFilterMode  = SpectralFilterMode::LP24;
    p.specCutoff      = 1600.0f;
    p.specResonance   = 0.32f;
    p.formantVowel    = 0.25f;
    p.formantShift    = 0.0f;
    p.spectralFmDepth = 0.0f;
    p.spectralFmRatio = SpectralFmRatio::Two;
    p.spectralBlur    = 0.0f;

    p.wobble1Shape   = WobbleShapePreset::SineWub;
    p.wobble1RateDiv = RateDivision::Div1_8;
    p.wobble1FreeHz  = 2.0f;
    p.wobble1Depth   = 0.60f;
    p.wobble1Dest    = WobbleDest::SpecCutoff;
    p.wobble2Shape   = WobbleShapePreset::Sharkfin;
    p.wobble2RateDiv = RateDivision::Div1_4;
    p.wobble2Depth   = 0.25f;
    p.wobble2Dest    = WobbleDest::ZdfCutoff;
    p.lorenzRate     = 0.60f;
    p.lorenzChaos    = 0.50f;
    p.lorenzDepth    = 0.10f;
    p.lorenzDest     = LorenzDest::CutoffAndRes;
    p.bassAttack     = 0.005f;
    p.bassDecay      = 0.40f;
    p.bassSustain    = 0.78f;
    p.bassRelease    = 0.12f;

    p.zdfFilterMode  = ZdfFilterMode::LP24Fat;
    p.zdfCutoff      = 12000.0f;
    p.zdfResonance   = 0.22f;
    p.grimeMode      = GrimeMode::TubeAsym;
    p.grimeDrive     = 0.28f;
    p.grimeTone      = 0.55f;
    p.grimeSubBypass = true;
    p.ottSmash       = 0.35f;
    p.spaceMode      = SpaceMode::DimensionChorus;
    p.chorusMix      = 0.18f;

    p.percMasterLevel = 0.78f;
    p.percGrimeDrive  = 0.25f;
    p.percRoomMix     = 0.15f;
    p.kickPitch       = 50.0f;
    p.kickDecay       = 0.32f;
    p.kickPunch       = 0.75f;
    p.kickLevel       = 0.90f;
    p.snarePitch      = 210.0f;
    p.snareDecay      = 0.18f;
    p.snareSnap       = 0.68f;
    p.snareLevel      = 0.82f;
    p.hatPitch        = 7800.0f;
    p.hatDecay        = 0.055f;
    p.hatMetal        = 0.60f;
    p.hatLevel        = 0.62f;
    p.foleyPitch      = 540.0f;
    p.foleyDecay      = 0.20f;
    p.foleyModal      = 0.48f;
    p.foleyLevel      = 0.65f;

    p.modalMaterial = MaterialType::Steel;
    return p;
}

[[nodiscard]] std::array<PresetDefinition, kNumFactoryPresets> buildFactoryPresets() noexcept {
    std::array<PresetDefinition, kNumFactoryPresets> list {};

    // ========================================================================
    // HEAVY DUBSTEP / RIDDIM / NEURO (01 - 08)
    // ========================================================================

    // 01: FILTHY WOBBLE SUB (F Minor — Pat 0)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 140.0f; p.scaleType = ScaleType::Minor; p.rootNote = 5; // F Minor
        p.kickDuckAmount = 0.56f; p.masterTrimDb = -1.5f;
        p.bassLevel = 0.86f; p.baseSpectrum = BaseSpectrumType::Saw;
        p.subLockEnable = true; p.subLevel = 0.90f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.0f; p.stereoSpreadMode = StereoSpreadMode::OddEven; p.stereoWidth = 0.74f; p.partialDetune = 0.12f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 620.0f; p.specResonance = 0.52f;
        p.wobble1Shape = WobbleShapePreset::SineWub; p.wobble1RateDiv = RateDivision::Div1_8; p.wobble1Depth = 0.86f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Shape = WobbleShapePreset::Sharkfin; p.wobble2RateDiv = RateDivision::Div1_4; p.wobble2Depth = 0.42f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzDepth = 0.12f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.004f; p.bassDecay = 0.40f; p.bassSustain = 0.85f; p.bassRelease = 0.12f;
        p.zdfFilterMode = ZdfFilterMode::LP24Fat; p.zdfCutoff = 2600.0f; p.zdfResonance = 0.42f;
        p.grimeMode = GrimeMode::TubeAsym; p.grimeDrive = 0.62f; p.grimeTone = 0.62f; p.grimeSubBypass = true;
        p.ottSmash = 0.64f; p.spaceMode = SpaceMode::DimensionChorus; p.chorusMix = 0.22f;
        p.percMasterLevel = 0.82f; p.percGrimeDrive = 0.48f; p.kickPitch = 49.0f; p.kickDecay = 0.34f; p.kickPunch = 0.86f;
        p.snarePitch = 200.0f; p.snareDecay = 0.24f; p.snareSnap = 0.84f; p.snareLevel = 0.92f;
        list[0] = { "hx64_01", "01 FILTHY WOBBLE SUB", "Dubstep / Bass",
                    "Phase-locked 43 Hz sub anchor under fierce 1/8 wobble saw harmonics, CMOS LP24 & OTT smash.",
                    0, false, false, p };
    }

    // 02: YOI TALKING GROWL (F Minor — Pat 0) — warm dense Saw + smooth musical VowelFormant
    {
        auto p = makeNeutralBase();
        p.masterBpm = 140.0f; p.scaleType = ScaleType::Minor; p.rootNote = 5; // F Minor
        p.kickDuckAmount = 0.54f; p.masterTrimDb = -1.8f;
        p.baseSpectrum = BaseSpectrumType::Saw; p.subLockEnable = true; p.subLevel = 0.86f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.0f; p.stereoSpreadMode = StereoSpreadMode::OddEven; p.stereoWidth = 0.72f; p.partialDetune = 0.10f;
        p.specFilterMode = SpectralFilterMode::VowelFormant; p.specCutoff = 1650.0f; p.specResonance = 0.44f;
        p.formantVowel = 0.55f; p.formantShift = 0.0f; p.spectralFmDepth = 0.28f; p.spectralFmRatio = SpectralFmRatio::Two;
        p.wobble1Shape = WobbleShapePreset::Sharkfin; p.wobble1RateDiv = RateDivision::Div1_8; p.wobble1Depth = 0.48f; p.wobble1Dest = WobbleDest::FormantVowel;
        p.wobble2Shape = WobbleShapePreset::SineWub; p.wobble2RateDiv = RateDivision::Div1_4; p.wobble2Depth = 0.44f; p.wobble2Dest = WobbleDest::SpecCutoff;
        p.lorenzDepth = 0.14f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.004f; p.bassDecay = 0.42f; p.bassSustain = 0.82f; p.bassRelease = 0.12f;
        p.zdfFilterMode = ZdfFilterMode::LP24Fat; p.zdfCutoff = 3200.0f; p.zdfResonance = 0.36f;
        p.grimeMode = GrimeMode::HardScream; p.grimeDrive = 0.60f; p.grimeTone = 0.62f; p.grimeSubBypass = true; p.ottSmash = 0.64f;
        p.spaceMode = SpaceMode::MetallicSlap; p.chorusMix = 0.22f;
        p.percGrimeDrive = 0.52f; p.snarePitch = 215.0f; p.snareSnap = 0.86f;
        list[1] = { "hx64_02", "02 YOI TALKING GROWL", "Dubstep / Bass",
                    "Warm dense Saw vocal formant bass with smooth YOI/WUB sweep, 2x harmonic FM & fat LP24.",
                    0, false, false, p };
    }

    // 03: NEURO REESE MONSTER (F Minor — Pat 4)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 172.0f; p.masterSwing = 0.08f; p.scaleType = ScaleType::Minor; p.rootNote = 5; // F Minor
        p.kickDuckAmount = 0.44f; p.masterTrimDb = -1.8f;
        p.bassGlideMs = 78.0f; p.baseSpectrum = BaseSpectrumType::Reese; p.subLockEnable = true; p.subLevel = 0.84f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.0f; p.stereoSpreadMode = StereoSpreadMode::ReeseDetune; p.stereoWidth = 0.88f; p.partialDetune = 0.32f;
        p.specFilterMode = SpectralFilterMode::Phaser; p.specCutoff = 1150.0f; p.specResonance = 0.62f;
        p.wobble1Shape = WobbleShapePreset::NeuroSwell; p.wobble1RateDiv = RateDivision::Div1_2; p.wobble1Depth = 0.74f; p.wobble1Dest = WobbleDest::ZdfCutoff;
        p.wobble2Shape = WobbleShapePreset::SineWub; p.wobble2RateDiv = RateDivision::Div1_4D; p.wobble2Depth = 0.52f; p.wobble2Dest = WobbleDest::SpecCutoff;
        p.lorenzRate = 0.85f; p.lorenzChaos = 0.65f; p.lorenzDepth = 0.30f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.006f; p.bassDecay = 0.45f; p.bassSustain = 0.85f; p.bassRelease = 0.14f;
        p.zdfFilterMode = ZdfFilterMode::DoubleNotch; p.zdfCutoff = 1550.0f; p.zdfResonance = 0.56f;
        p.grimeMode = GrimeMode::Wavefold; p.grimeDrive = 0.58f; p.grimeTone = 0.62f; p.grimeSubBypass = true; p.ottSmash = 0.68f;
        p.spaceMode = SpaceMode::DimensionChorus; p.chorusMix = 0.36f;
        p.percGrimeDrive = 0.52f; p.kickPitch = 56.0f; p.kickDecay = 0.20f; p.snarePitch = 240.0f; p.snareDecay = 0.15f;
        list[2] = { "hx64_03", "03 NEURO REESE MONSTER", "Dubstep / Bass",
                    "172 BPM gliding Reese partials swept through Double-Notch Wasp ZDF, Spectral Phaser & Dimension Chorus.",
                    4, false, false, p };
    }

    // 04: RIDDIM METALLIC CHOP (E Minor — Pat 3)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 140.0f; p.scaleType = ScaleType::Minor; p.rootNote = 4; // E Minor
        p.kickDuckAmount = 0.48f; p.masterTrimDb = -1.8f;
        p.baseSpectrum = BaseSpectrumType::FmBell; p.subLockEnable = true; p.subLevel = 0.86f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.08f; p.manifoldType = ManifoldType::ChladniPlate; p.modalMaterial = MaterialType::Steel;
        p.stereoSpreadMode = StereoSpreadMode::OddEven; p.stereoWidth = 0.74f; p.partialDetune = 0.08f;
        p.specFilterMode = SpectralFilterMode::Comb; p.specCutoff = 1350.0f; p.specResonance = 0.72f;
        p.spectralFmDepth = 0.46f; p.spectralFmRatio = SpectralFmRatio::Two;
        p.wobble1Shape = WobbleShapePreset::RiddimChop; p.wobble1RateDiv = RateDivision::Div1_4; p.wobble1Depth = 0.86f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Shape = WobbleShapePreset::RiddimChop; p.wobble2RateDiv = RateDivision::Div1_4; p.wobble2Depth = 0.58f; p.wobble2Dest = WobbleDest::BassLevel;
        p.lorenzDepth = 0.14f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.003f; p.bassDecay = 0.38f; p.bassSustain = 0.80f; p.bassRelease = 0.10f;
        p.zdfFilterMode = ZdfFilterMode::LP24Fat; p.zdfCutoff = 6200.0f; p.zdfResonance = 0.36f;
        p.grimeMode = GrimeMode::OctaveFuzz; p.grimeDrive = 0.64f; p.grimeTone = 0.70f; p.grimeSubBypass = true; p.ottSmash = 0.72f;
        p.spaceMode = SpaceMode::MetallicSlap; p.chorusMix = 0.38f;
        p.percGrimeDrive = 0.60f; p.snarePitch = 225.0f; p.snareSnap = 0.92f;
        list[3] = { "hx64_04", "04 RIDDIM METALLIC CHOP", "Dubstep / Bass",
                    "In-key quarter-note Riddim chop with pitch-locked Chladni sheen, 2x harmonic FM, Octave Fuzz & Metallic Slap.",
                    3, false, false, p };
    }

    // 05: SUB-LOCKED SCREAMER (F Minor — Pat 0)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 140.0f; p.scaleType = ScaleType::Minor; p.rootNote = 5; // F Minor
        p.kickDuckAmount = 0.58f; p.masterTrimDb = -2.0f;
        p.baseSpectrum = BaseSpectrumType::Pulse;
        p.subLockEnable = true; p.subLevel = 0.92f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.0f; p.oddEvenTilt = -0.35f; p.stereoSpreadMode = StereoSpreadMode::OddEven; p.stereoWidth = 0.80f; p.partialDetune = 0.10f;
        p.specFilterMode = SpectralFilterMode::LP96Brick; p.specCutoff = 1850.0f; p.specResonance = 0.70f;
        p.spectralFmDepth = 0.48f; p.spectralFmRatio = SpectralFmRatio::Three;
        p.wobble1Shape = WobbleShapePreset::SawDrop; p.wobble1RateDiv = RateDivision::Div1_8T; p.wobble1Depth = 0.82f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Shape = WobbleShapePreset::Stutter; p.wobble2RateDiv = RateDivision::Div1_16; p.wobble2Depth = 0.40f; p.wobble2Dest = WobbleDest::SpectralFm;
        p.lorenzDepth = 0.12f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.003f; p.bassDecay = 0.40f; p.bassSustain = 0.85f; p.bassRelease = 0.12f;
        p.zdfFilterMode = ZdfFilterMode::BP24; p.zdfCutoff = 2100.0f; p.zdfResonance = 0.48f;
        p.grimeMode = GrimeMode::HardScream; p.grimeDrive = 0.78f; p.grimeTone = 0.74f; p.grimeSubBypass = true; p.ottSmash = 0.72f;
        p.spaceMode = SpaceMode::DimensionChorus; p.chorusMix = 0.24f;
        p.percGrimeDrive = 0.62f;
        list[4] = { "hx64_05", "05 SUB-LOCKED SCREAMER", "Dubstep / Bass",
                    "Razor-steep LP96 brickwall + Hard Scream distortion above 110 Hz while sub stays rock-solid mono.",
                    0, false, false, p };
    }

    // 06: CHLADNI WOBBLE GONG (F Minor — Pat 0)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 140.0f; p.scaleType = ScaleType::Minor; p.rootNote = 5; // F Minor
        p.kickDuckAmount = 0.46f; p.masterTrimDb = -1.5f;
        p.baseSpectrum = BaseSpectrumType::FmBell; p.subLockEnable = true; p.subLevel = 0.84f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.14f; p.manifoldType = ManifoldType::ChladniPlate; p.modalMaterial = MaterialType::Brass;
        p.harmonicStretch = 1.00f; p.stereoSpreadMode = StereoSpreadMode::GoldenAngle; p.stereoWidth = 0.84f; p.partialDetune = 0.08f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 1600.0f; p.specResonance = 0.48f;
        p.wobble1Shape = WobbleShapePreset::Sharkfin; p.wobble1RateDiv = RateDivision::Div1_8; p.wobble1Depth = 0.68f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Shape = WobbleShapePreset::SineWub; p.wobble2RateDiv = RateDivision::Div1_4; p.wobble2Depth = 0.16f; p.wobble2Dest = WobbleDest::ModalWarp;
        p.lorenzRate = 0.50f; p.lorenzDepth = 0.22f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.004f; p.bassDecay = 0.45f; p.bassSustain = 0.78f; p.bassRelease = 0.14f;
        p.grimeMode = GrimeMode::Wavefold; p.grimeDrive = 0.54f; p.grimeTone = 0.62f; p.ottSmash = 0.56f;
        p.spaceMode = SpaceMode::MetallicSlap; p.chorusMix = 0.34f;
        list[5] = { "hx64_06", "06 CHLADNI WOBBLE GONG", "Dubstep / Bass",
                    "Pitch-locked brass Chladni overtones fused with mono F1 sub, smooth filter wobble and wavefolded sheen.",
                    0, false, false, p };
    }

    // 07: LORENZ ACID WUB (E Minor — Pat 3)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 140.0f; p.scaleType = ScaleType::Minor; p.rootNote = 4; // E Minor
        p.kickDuckAmount = 0.48f; p.masterTrimDb = -1.5f;
        p.baseSpectrum = BaseSpectrumType::Saw; p.bassGlideMs = 50.0f; p.subLockEnable = true; p.subLevel = 0.80f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.0f; p.partialDetune = 0.08f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 960.0f; p.specResonance = 0.60f;
        p.wobble1Shape = WobbleShapePreset::Stutter; p.wobble1RateDiv = RateDivision::Div1_16; p.wobble1Depth = 0.68f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Shape = WobbleShapePreset::SineWub; p.wobble2RateDiv = RateDivision::Div1_2; p.wobble2Depth = 0.50f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzRate = 1.45f; p.lorenzChaos = 0.80f; p.lorenzDepth = 0.32f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.004f; p.bassDecay = 0.38f; p.bassSustain = 0.78f; p.bassRelease = 0.12f;
        p.zdfFilterMode = ZdfFilterMode::LP24Fat; p.zdfCutoff = 1150.0f; p.zdfResonance = 0.72f;
        p.grimeMode = GrimeMode::TubeAsym; p.grimeDrive = 0.62f; p.grimeTone = 0.66f; p.ottSmash = 0.56f;
        p.spaceMode = SpaceMode::DubEchoSync; p.chorusMix = 0.26f;
        list[6] = { "hx64_07", "07 LORENZ ACID WUB", "Dubstep / Bass",
                    "3D RK4 Lorenz strange attractor steering high-Q Wasp CMOS acid filter and 1/16 stutter wobble.",
                    3, false, false, p };
    }

    // 08: WAVEFOLDED THROAT (F Minor — Pat 4) — warm LP24 + Wavefold + SpectralFm Two (no VowelFormant)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 172.0f; p.masterSwing = 0.08f; p.scaleType = ScaleType::Minor; p.rootNote = 5; // F Minor
        p.kickDuckAmount = 0.50f; p.masterTrimDb = -1.8f;
        p.bassGlideMs = 64.0f; p.baseSpectrum = BaseSpectrumType::Reese; p.subLockEnable = true; p.subLevel = 0.86f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.0f; p.stereoSpreadMode = StereoSpreadMode::OddEven; p.stereoWidth = 0.78f; p.partialDetune = 0.12f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 1200.0f; p.specResonance = 0.48f;
        p.spectralFmDepth = 0.36f; p.spectralFmRatio = SpectralFmRatio::Two;
        p.wobble1Shape = WobbleShapePreset::Sharkfin; p.wobble1RateDiv = RateDivision::Div1_8; p.wobble1Depth = 0.74f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Shape = WobbleShapePreset::SawDrop; p.wobble2RateDiv = RateDivision::Div1_4; p.wobble2Depth = 0.46f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzDepth = 0.18f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.005f; p.bassDecay = 0.42f; p.bassSustain = 0.84f; p.bassRelease = 0.14f;
        p.zdfFilterMode = ZdfFilterMode::LP24Fat; p.zdfCutoff = 3400.0f; p.zdfResonance = 0.42f;
        p.grimeMode = GrimeMode::Wavefold; p.grimeDrive = 0.74f; p.grimeTone = 0.60f; p.ottSmash = 0.66f;
        p.spaceMode = SpaceMode::DimensionChorus; p.chorusMix = 0.30f;
        list[7] = { "hx64_08", "08 WAVEFOLDED THROAT", "Dubstep / Bass",
                    "West-Coast 4x oversampled sine wavefolder over warm LP24 Reese harmonics and 2x harmonic FM.",
                    4, false, false, p };
    }

    // ========================================================================
    // TRIPPY MICROHOUSE & MINIMAL (09 - 14)
    // ========================================================================

    // 09: MICROHOUSE CLICK KIT (A Minor — Pat 1)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 124.0f; p.masterSwing = 0.22f; p.scaleType = ScaleType::Minor; p.rootNote = 9; // A Minor
        p.kickDuckAmount = 0.32f; p.masterTrimDb = -1.0f;
        p.bassLevel = 0.76f; p.bassVoiceMode = BassVoiceMode::Poly8; p.baseSpectrum = BaseSpectrumType::Pulse;
        p.subLevel = 0.80f; p.modalWarp = 0.0f; p.oddEvenTilt = -0.28f; p.stereoWidth = 0.55f; p.partialDetune = 0.04f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 520.0f; p.specResonance = 0.30f;
        p.wobble1Shape = WobbleShapePreset::Pluck; p.wobble1RateDiv = RateDivision::Div1_16; p.wobble1Depth = 0.68f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Depth = 0.12f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzDepth = 0.12f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.002f; p.bassDecay = 0.34f; p.bassSustain = 0.45f; p.bassRelease = 0.10f;
        p.zdfFilterMode = ZdfFilterMode::LP12; p.zdfCutoff = 8500.0f; p.zdfResonance = 0.14f;
        p.grimeMode = GrimeMode::TubeAsym; p.grimeDrive = 0.08f; p.ottSmash = 0.14f;
        p.spaceMode = SpaceMode::DubEchoSync; p.chorusMix = 0.26f;
        p.percMasterLevel = 0.90f; p.percGrimeDrive = 0.06f; p.percRoomMix = 0.18f;
        p.kickPitch = 48.0f; p.kickDecay = 0.26f; p.kickPunch = 0.64f; p.kickLevel = 0.92f;
        p.snarePitch = 360.0f; p.snareDecay = 0.055f; p.snareSnap = 0.76f; p.snareLevel = 0.78f;
        p.hatPitch = 10200.0f; p.hatDecay = 0.026f; p.hatMetal = 0.74f; p.hatLevel = 0.70f;
        p.foleyPitch = 1240.0f; p.foleyDecay = 0.085f; p.foleyModal = 0.80f; p.foleyLevel = 0.86f;
        list[8] = { "hx64_09", "09 MICROHOUSE CLICK KIT", "Microhouse / Minimal",
                    "Surgical 124 BPM polymetric clicks, crisp rim/wood foley micro-perc, and warm 1-shot sub plucks.",
                    1, true, false, p };
    }

    // 10: PERLON POLYMETRIC (A Minor — Pat 1)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 124.0f; p.masterSwing = 0.22f; p.scaleType = ScaleType::Minor; p.rootNote = 9; // A Minor
        p.kickDuckAmount = 0.36f; p.masterTrimDb = -1.0f;
        p.bassVoiceMode = BassVoiceMode::Poly8; p.baseSpectrum = BaseSpectrumType::FmBell;
        p.modalWarp = 0.06f; p.manifoldType = ManifoldType::StiffBeam; p.modalMaterial = MaterialType::Wood;
        p.stereoSpreadMode = StereoSpreadMode::GoldenAngle; p.stereoWidth = 0.74f; p.partialDetune = 0.06f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 760.0f; p.specResonance = 0.36f;
        p.wobble1Shape = WobbleShapePreset::Pluck; p.wobble1RateDiv = RateDivision::Div1_8; p.wobble1Depth = 0.62f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Shape = WobbleShapePreset::SineWub; p.wobble2RateDiv = RateDivision::Div1_1; p.wobble2Depth = 0.22f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzRate = 0.32f; p.lorenzChaos = 0.45f; p.lorenzDepth = 0.20f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.003f; p.bassDecay = 0.38f; p.bassSustain = 0.42f; p.bassRelease = 0.14f;
        p.grimeMode = GrimeMode::TubeAsym; p.grimeDrive = 0.12f; p.ottSmash = 0.16f;
        p.spaceMode = SpaceMode::DubEchoSync; p.chorusMix = 0.40f;
        p.percMasterLevel = 0.88f; p.percGrimeDrive = 0.08f; p.percRoomMix = 0.22f;
        p.kickPitch = 47.0f; p.kickDecay = 0.28f; p.kickPunch = 0.60f;
        p.snarePitch = 420.0f; p.snareDecay = 0.050f; p.snareSnap = 0.72f;
        p.hatPitch = 8900.0f; p.hatDecay = 0.036f; p.hatMetal = 0.66f;
        p.foleyPitch = 820.0f; p.foleyDecay = 0.15f; p.foleyModal = 0.84f; p.foleyLevel = 0.88f;
        list[9] = { "hx64_10", "10 PERLON POLYMETRIC", "Microhouse / Minimal",
                    "Hypnotic swinging Berlin/Perlon groove with warm wooden partials, subtle filter drift & synced dub echo.",
                    1, true, false, p };
    }

    // 11: GLITCH FOLEY GROOVE (A Minor — Pat 1)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 124.0f; p.masterSwing = 0.22f; p.scaleType = ScaleType::Minor; p.rootNote = 9; // A Minor
        p.kickDuckAmount = 0.30f; p.masterTrimDb = -1.5f;
        p.bassVoiceMode = BassVoiceMode::Poly8; p.baseSpectrum = BaseSpectrumType::Square;
        p.modalWarp = 0.10f; p.manifoldType = ManifoldType::DiffusePlate; p.modalMaterial = MaterialType::MicroGlitch;
        p.partialDetune = 0.06f;
        p.spectralFmDepth = 0.28f; p.spectralFmRatio = SpectralFmRatio::Two;
        p.specFilterMode = SpectralFilterMode::BandPass; p.specCutoff = 1450.0f; p.specResonance = 0.50f;
        p.wobble1Shape = WobbleShapePreset::Stutter; p.wobble1RateDiv = RateDivision::Div1_16; p.wobble1Depth = 0.58f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Depth = 0.18f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzRate = 1.10f; p.lorenzDepth = 0.24f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.002f; p.bassDecay = 0.32f; p.bassSustain = 0.38f; p.bassRelease = 0.10f;
        p.grimeMode = GrimeMode::BitSrr; p.grimeDrive = 0.22f; p.grimeTone = 0.65f; p.ottSmash = 0.26f;
        p.spaceMode = SpaceMode::MetallicSlap; p.chorusMix = 0.34f;
        p.percMasterLevel = 0.88f; p.percGrimeDrive = 0.20f; p.percRoomMix = 0.26f;
        p.hatPitch = 11400.0f; p.hatDecay = 0.018f; p.hatMetal = 0.88f;
        p.foleyPitch = 1920.0f; p.foleyDecay = 0.11f; p.foleyModal = 0.92f; p.foleyLevel = 0.90f;
        list[10] = { "hx64_11", "11 GLITCH FOLEY GROOVE", "Microhouse / Minimal",
                     "In-key micro-glitch square partials, 2x harmonic FM, crisp Bit+SRR texture and metallic micro-slap.",
                     1, true, false, p };
    }

    // 12: DUB TECHNO MIN9 STAB (C Minor — Pat 6)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 122.0f; p.masterSwing = 0.14f; p.scaleType = ScaleType::Minor; p.rootNote = 0; // C Minor
        p.kickDuckAmount = 0.38f; p.masterTrimDb = -1.2f;
        p.bassLevel = 0.82f; p.bassVoiceMode = BassVoiceMode::Poly8; p.bassChordMode = BassChordMode::Minor9th;
        p.baseSpectrum = BaseSpectrumType::Saw; p.subLockEnable = true; p.subLevel = 0.52f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.0f; p.oddEvenTilt = -0.22f; p.stereoSpreadMode = StereoSpreadMode::GoldenAngle; p.stereoWidth = 0.84f; p.partialDetune = 0.08f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 340.0f; p.specResonance = 0.46f;
        p.wobble1Shape = WobbleShapePreset::Pluck; p.wobble1RateDiv = RateDivision::Div1_16; p.wobble1Depth = 0.78f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Shape = WobbleShapePreset::Pluck; p.wobble2RateDiv = RateDivision::Div1_8; p.wobble2Depth = 0.56f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzRate = 0.22f; p.lorenzChaos = 0.42f; p.lorenzDepth = 0.20f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.004f; p.bassDecay = 0.42f; p.bassSustain = 0.38f; p.bassRelease = 0.26f;
        p.zdfFilterMode = ZdfFilterMode::LP24Fat; p.zdfCutoff = 900.0f; p.zdfResonance = 0.48f;
        p.grimeMode = GrimeMode::TubeAsym; p.grimeDrive = 0.16f; p.grimeTone = 0.38f; p.grimeSubBypass = true; p.ottSmash = 0.18f;
        p.spaceMode = SpaceMode::DubEchoSync; p.chorusMix = 0.74f;
        p.percMasterLevel = 0.84f; p.percGrimeDrive = 0.12f; p.percRoomMix = 0.24f;
        p.kickPitch = 46.0f; p.kickDecay = 0.40f; p.kickPunch = 0.62f; p.kickLevel = 0.92f;
        p.snarePitch = 280.0f; p.snareDecay = 0.08f; p.snareSnap = 0.60f;
        p.hatPitch = 8400.0f; p.hatDecay = 0.042f; p.foleyPitch = 680.0f; p.foleyModal = 0.58f;
        list[11] = { "hx64_12", "12 DUB TECHNO MIN9 STAB", "Microhouse / Minimal",
                     "Iconic Berlin Poly8 Minor 9th dub chords with dual 1-shot filter plucks into cascading tape Dub Echo.",
                     6, true, true, p };
    }

    // 13: RUBBERY 808 MINIMAL (A Minor — Pat 1)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 124.0f; p.masterSwing = 0.22f; p.scaleType = ScaleType::Minor; p.rootNote = 9; // A Minor
        p.kickDuckAmount = 0.48f; p.masterTrimDb = -1.0f;
        p.bassGlideMs = 44.0f; p.baseSpectrum = BaseSpectrumType::Saw; p.subLockEnable = true; p.subLevel = 0.94f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.0f; p.stereoSpreadMode = StereoSpreadMode::Mono; p.stereoWidth = 0.20f; p.partialDetune = 0.03f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 320.0f; p.specResonance = 0.36f;
        p.wobble1Shape = WobbleShapePreset::Pluck; p.wobble1RateDiv = RateDivision::Div1_16; p.wobble1Depth = 0.56f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Depth = 0.0f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzDepth = 0.08f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.003f; p.bassDecay = 0.45f; p.bassSustain = 0.65f; p.bassRelease = 0.16f;
        p.zdfFilterMode = ZdfFilterMode::LP24Fat; p.zdfCutoff = 1750.0f; p.zdfResonance = 0.28f;
        p.grimeMode = GrimeMode::TubeAsym; p.grimeDrive = 0.24f; p.grimeTone = 0.38f; p.ottSmash = 0.22f;
        p.spaceMode = SpaceMode::DimensionChorus; p.chorusMix = 0.10f;
        p.percGrimeDrive = 0.10f; p.kickPitch = 45.0f; p.kickDecay = 0.44f; p.kickPunch = 0.68f;
        list[12] = { "hx64_13", "13 RUBBERY 808 MINIMAL", "Microhouse / Minimal",
                     "Deep phase-coherent 808 sub bass with warm analog LP24 pluck over polymetric minimal percussion.",
                     1, true, false, p };
    }

    // 14: GLASS CHIME MINIMAL (C Minor — Pat 6)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 122.0f; p.masterSwing = 0.14f; p.scaleType = ScaleType::Minor; p.rootNote = 0; // C Minor
        p.kickDuckAmount = 0.28f; p.masterTrimDb = -1.4f;
        p.bassVoiceMode = BassVoiceMode::Poly8; p.bassChordMode = BassChordMode::Minor7th;
        p.baseSpectrum = BaseSpectrumType::FmBell; p.subLevel = 0.42f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.10f; p.manifoldType = ManifoldType::ChladniPlate; p.modalMaterial = MaterialType::Glass;
        p.stereoSpreadMode = StereoSpreadMode::GoldenAngle; p.stereoWidth = 0.88f; p.partialDetune = 0.06f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 3200.0f; p.specResonance = 0.24f;
        p.spectralBlur = 0.18f;
        p.wobble1Shape = WobbleShapePreset::Pluck; p.wobble1RateDiv = RateDivision::Div1_8; p.wobble1Depth = 0.52f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Depth = 0.14f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzRate = 0.35f; p.lorenzDepth = 0.18f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.002f; p.bassDecay = 0.60f; p.bassSustain = 0.38f; p.bassRelease = 0.50f;
        p.grimeDrive = 0.06f; p.ottSmash = 0.16f; p.spaceMode = SpaceMode::DubEchoSync; p.chorusMix = 0.62f;
        p.percGrimeDrive = 0.06f; p.foleyPitch = 2200.0f; p.foleyDecay = 0.28f; p.foleyModal = 0.90f;
        list[13] = { "hx64_14", "14 GLASS CHIME MINIMAL", "Microhouse / Minimal",
                     "Crystalline pitch-locked Glass Minor 7th bells floating in cascading dub echoes.",
                     6, true, false, p };
    }

    // ========================================================================
    // TECH-HOUSE & UKG (15 - 19)
    // ========================================================================

    // 15: TECH-HOUSE ROLLER (G Minor — Pat 2)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 128.0f; p.masterSwing = 0.16f; p.scaleType = ScaleType::Minor; p.rootNote = 7; // G Minor
        p.kickDuckAmount = 0.62f; p.masterTrimDb = -1.0f;
        p.bassLevel = 0.86f; p.bassGlideMs = 16.0f; p.baseSpectrum = BaseSpectrumType::Saw;
        p.subLockEnable = true; p.subLevel = 0.88f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.0f; p.oddEvenTilt = -0.18f; p.stereoSpreadMode = StereoSpreadMode::OddEven; p.stereoWidth = 0.46f; p.partialDetune = 0.08f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 380.0f; p.specResonance = 0.40f;
        p.wobble1Shape = WobbleShapePreset::Pluck; p.wobble1RateDiv = RateDivision::Div1_16; p.wobble1Depth = 0.76f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Shape = WobbleShapePreset::Pluck; p.wobble2RateDiv = RateDivision::Div1_16; p.wobble2Depth = 0.38f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzDepth = 0.08f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.002f; p.bassDecay = 0.32f; p.bassSustain = 0.50f; p.bassRelease = 0.09f;
        p.zdfFilterMode = ZdfFilterMode::LP24Fat; p.zdfCutoff = 2000.0f; p.zdfResonance = 0.34f;
        p.grimeMode = GrimeMode::TubeAsym; p.grimeDrive = 0.38f; p.grimeTone = 0.54f; p.grimeSubBypass = true; p.ottSmash = 0.46f;
        p.spaceMode = SpaceMode::MetallicSlap; p.chorusMix = 0.12f;
        p.percMasterLevel = 0.88f; p.percGrimeDrive = 0.34f; p.percRoomMix = 0.16f;
        p.kickPitch = 52.0f; p.kickDecay = 0.28f; p.kickPunch = 0.86f; p.kickLevel = 0.94f;
        p.snarePitch = 260.0f; p.snareDecay = 0.14f; p.snareSnap = 0.82f;
        p.hatPitch = 8600.0f; p.hatDecay = 0.062f; p.hatMetal = 0.68f; p.hatLevel = 0.74f;
        list[14] = { "hx64_15", "15 TECH-HOUSE ROLLER", "Tech-House / UKG",
                     "128 BPM rolling 1/16 1-shot pluck bassline with heavy kick ducking, punchy 909 hats & club OTT.",
                     2, true, true, p };
    }

    // 16: ACID PLUCK TECH (G Minor — Pat 2)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 128.0f; p.masterSwing = 0.16f; p.scaleType = ScaleType::Minor; p.rootNote = 7; // G Minor
        p.kickDuckAmount = 0.54f; p.masterTrimDb = -1.5f;
        p.bassGlideMs = 40.0f; p.baseSpectrum = BaseSpectrumType::Saw; p.subLockEnable = true; p.subLevel = 0.76f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.0f; p.partialDetune = 0.06f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 1400.0f; p.specResonance = 0.46f;
        p.wobble1Shape = WobbleShapePreset::SawDrop; p.wobble1RateDiv = RateDivision::Div1_16; p.wobble1Depth = 0.84f; p.wobble1Dest = WobbleDest::ZdfCutoff;
        p.wobble2Shape = WobbleShapePreset::Pluck; p.wobble2RateDiv = RateDivision::Div1_8; p.wobble2Depth = 0.40f; p.wobble2Dest = WobbleDest::SpecCutoff;
        p.lorenzDepth = 0.12f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.002f; p.bassDecay = 0.34f; p.bassSustain = 0.42f; p.bassRelease = 0.10f;
        p.zdfFilterMode = ZdfFilterMode::LP24Fat; p.zdfCutoff = 540.0f; p.zdfResonance = 0.76f;
        p.grimeMode = GrimeMode::TubeAsym; p.grimeDrive = 0.52f; p.grimeTone = 0.64f; p.ottSmash = 0.42f;
        p.spaceMode = SpaceMode::DubEchoSync; p.chorusMix = 0.30f;
        p.percGrimeDrive = 0.38f;
        list[15] = { "hx64_16", "16 ACID PLUCK TECH", "Tech-House / UKG",
                     "Squelchy high-resonance 303-inspired Wasp CMOS acid plucks on a driving 128 BPM tech-house grid.",
                     2, true, true, p };
    }

    // 17: UKG 2-STEP SWING (E Minor — Pat 5)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 132.0f; p.masterSwing = 0.44f; p.scaleType = ScaleType::Minor; p.rootNote = 4; // E Minor
        p.kickDuckAmount = 0.46f; p.masterTrimDb = -1.0f;
        p.bassGlideMs = 20.0f; p.baseSpectrum = BaseSpectrumType::Square;
        p.subLockEnable = true; p.subLevel = 0.88f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.0f; p.oddEvenTilt = -0.58f; p.stereoWidth = 0.44f; p.partialDetune = 0.06f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 500.0f; p.specResonance = 0.34f;
        p.wobble1Shape = WobbleShapePreset::Pluck; p.wobble1RateDiv = RateDivision::Div1_8; p.wobble1Depth = 0.68f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Depth = 0.14f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzDepth = 0.08f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.002f; p.bassDecay = 0.36f; p.bassSustain = 0.55f; p.bassRelease = 0.10f;
        p.zdfFilterMode = ZdfFilterMode::LP24Fat; p.zdfCutoff = 2800.0f; p.zdfResonance = 0.24f;
        p.grimeMode = GrimeMode::TubeAsym; p.grimeDrive = 0.28f; p.grimeSubBypass = true; p.ottSmash = 0.40f;
        p.spaceMode = SpaceMode::DimensionChorus; p.chorusMix = 0.22f;
        p.percGrimeDrive = 0.24f; p.snarePitch = 285.0f; p.snareDecay = 0.11f; p.hatDecay = 0.042f;
        list[16] = { "hx64_17", "17 UKG 2-STEP SWING", "Tech-House / UKG",
                     "Bouncy UK Garage organ/square sub bass with 44% skippy 2-step swing and crisp rim snares.",
                     5, true, false, p };
    }

    // 18: CRYSTAL UKG STAB (E Minor — Pat 5)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 132.0f; p.masterSwing = 0.44f; p.scaleType = ScaleType::Minor; p.rootNote = 4; // E Minor
        p.kickDuckAmount = 0.40f; p.masterTrimDb = -1.5f;
        p.bassVoiceMode = BassVoiceMode::Poly8; p.bassChordMode = BassChordMode::Minor7th;
        p.baseSpectrum = BaseSpectrumType::FmBell; p.subLevel = 0.55f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.0f; p.stereoSpreadMode = StereoSpreadMode::GoldenAngle; p.stereoWidth = 0.82f; p.partialDetune = 0.06f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 1350.0f; p.specResonance = 0.36f;
        p.wobble1Shape = WobbleShapePreset::Pluck; p.wobble1RateDiv = RateDivision::Div1_8; p.wobble1Depth = 0.70f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Depth = 0.16f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzDepth = 0.10f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.002f; p.bassDecay = 0.36f; p.bassSustain = 0.38f; p.bassRelease = 0.18f;
        p.grimeDrive = 0.16f; p.ottSmash = 0.38f; p.spaceMode = SpaceMode::DimensionChorus; p.chorusMix = 0.46f;
        list[17] = { "hx64_18", "18 CRYSTAL UKG STAB", "Tech-House / UKG",
                     "Silky in-tune Minor 7th UKG FM chord stabs widened through tri-phase BBD Dimension Chorus.",
                     5, true, false, p };
    }

    // 19: WAREHOUSE 909 GROOVE (G Minor — Pat 2)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 128.0f; p.masterSwing = 0.16f; p.scaleType = ScaleType::Minor; p.rootNote = 7; // G Minor
        p.kickDuckAmount = 0.65f; p.masterTrimDb = -1.5f;
        p.bassChordMode = BassChordMode::Octave; p.baseSpectrum = BaseSpectrumType::Reese; p.subLockEnable = true; p.subLevel = 0.86f; p.subOctave = SubOctaveMode::SameOctave;
        p.modalWarp = 0.0f; p.stereoSpreadMode = StereoSpreadMode::OddEven; p.stereoWidth = 0.70f; p.partialDetune = 0.26f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 660.0f; p.specResonance = 0.44f;
        p.wobble1Shape = WobbleShapePreset::Sharkfin; p.wobble1RateDiv = RateDivision::Div1_8; p.wobble1Depth = 0.68f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Depth = 0.22f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzDepth = 0.12f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.003f; p.bassDecay = 0.40f; p.bassSustain = 0.72f; p.bassRelease = 0.12f;
        p.zdfFilterMode = ZdfFilterMode::LP24Fat; p.zdfCutoff = 3400.0f; p.zdfResonance = 0.34f;
        p.grimeMode = GrimeMode::HardScream; p.grimeDrive = 0.44f; p.grimeTone = 0.58f; p.ottSmash = 0.54f;
        p.spaceMode = SpaceMode::MetallicSlap; p.chorusMix = 0.30f;
        p.percMasterLevel = 0.92f; p.percGrimeDrive = 0.52f; p.percRoomMix = 0.28f;
        p.kickPitch = 53.0f; p.kickDecay = 0.34f; p.kickPunch = 0.92f;
        list[18] = { "hx64_19", "19 WAREHOUSE 909 GROOVE", "Tech-House / UKG",
                     "Slamming warehouse techno/tech-house octave Reese with driven 909 bus saturation and room slap.",
                     2, true, false, p };
    }

    // ========================================================================
    // HYBRID SAMPLE LAB & OPEN TEMPLATES (20 - 24)
    // ========================================================================

    // 20: VOCAL PHRASE MORPH (E Minor — Pat 5) — clean LP24 2400 Hz (no harsh VowelFormant)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 132.0f; p.masterSwing = 0.44f; p.scaleType = ScaleType::Minor; p.rootNote = 4; // E Minor
        p.kickDuckAmount = 0.38f; p.masterTrimDb = -1.5f;
        p.bassVoiceMode = BassVoiceMode::Poly8; p.baseSpectrum = BaseSpectrumType::MorphAB;
        p.framePosition = 0.15f; p.frameSpeed = 0.85f; p.morphAb = 0.35f;
        p.pitchCurveAmt = 0.0f; p.ampCurveAmt = 0.20f; p.transientMix = 0.55f;
        p.modalWarp = 0.0f; p.partialDetune = 0.06f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 2400.0f; p.specResonance = 0.28f;
        p.formantVowel = 0.35f; p.formantShift = 0.0f;
        p.wobble1Shape = WobbleShapePreset::SineWub; p.wobble1RateDiv = RateDivision::Div1_4; p.wobble1Depth = 0.62f; p.wobble1Dest = WobbleDest::MorphAB;
        p.wobble2Shape = WobbleShapePreset::NeuroSwell; p.wobble2RateDiv = RateDivision::Div1_2; p.wobble2Depth = 0.45f; p.wobble2Dest = WobbleDest::FramePos;
        p.lorenzRate = 0.50f; p.lorenzDepth = 0.22f; p.lorenzDest = LorenzDest::MorphAndFrame;
        p.bassAttack = 0.005f; p.bassDecay = 0.42f; p.bassSustain = 0.72f; p.bassRelease = 0.18f;
        p.grimeDrive = 0.22f; p.ottSmash = 0.35f; p.spaceMode = SpaceMode::DimensionChorus; p.chorusMix = 0.40f;
        list[19] = { "hx64_20", "20 VOCAL PHRASE MORPH", "Sample Lab / Hybrid",
                     "Clean Slot A <-> B spectral resynthesis ready for dropped vocal chops, with smooth LP24 & frame morphing.",
                     5, false, false, p };
    }

    // 21: BOWED STEEL MODAL (C Minor — Pat 6)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 122.0f; p.masterSwing = 0.14f; p.scaleType = ScaleType::Minor; p.rootNote = 0; // C Minor
        p.kickDuckAmount = 0.25f; p.masterTrimDb = -1.5f;
        p.bassVoiceMode = BassVoiceMode::Poly8; p.baseSpectrum = BaseSpectrumType::Reese;
        p.frameSpeed = 0.55f; p.pitchCurveAmt = 0.0f; p.ampCurveAmt = 0.20f; p.transientMix = 0.06f;
        p.modalWarp = 0.42f; p.manifoldType = ManifoldType::StiffBeam; p.modalMaterial = MaterialType::Steel;
        p.oddEvenTilt = -0.10f;
        p.stereoSpreadMode = StereoSpreadMode::GoldenAngle; p.stereoWidth = 0.84f; p.partialDetune = 0.08f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 3400.0f; p.specResonance = 0.30f;
        p.spectralBlur = 0.28f;
        p.wobble1Shape = WobbleShapePreset::SineWub; p.wobble1RateDiv = RateDivision::Div1_1; p.wobble1Depth = 0.24f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Shape = WobbleShapePreset::SineWub; p.wobble2RateDiv = RateDivision::Div2_1; p.wobble2Depth = 0.14f; p.wobble2Dest = WobbleDest::ModalWarp;
        p.lorenzRate = 0.22f; p.lorenzChaos = 0.40f; p.lorenzDepth = 0.12f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.18f; p.bassDecay = 0.70f; p.bassSustain = 0.82f; p.bassRelease = 0.65f;
        p.grimeDrive = 0.14f; p.ottSmash = 0.22f; p.spaceMode = SpaceMode::DimensionChorus; p.chorusMix = 0.42f;
        list[20] = { "hx64_21", "21 BOWED STEEL MODAL", "Sample Lab / Hybrid",
                     "Silky slow-attack bowed steel StiffBeam modal chords with gentle spectral shimmer and Dimension Chorus.",
                     6, false, false, p };
    }

    // 22: CYBER MARIMBA GROWL (A Minor — Pat 1)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 124.0f; p.masterSwing = 0.22f; p.scaleType = ScaleType::Minor; p.rootNote = 9; // A Minor
        p.kickDuckAmount = 0.36f; p.masterTrimDb = -1.5f;
        p.bassVoiceMode = BassVoiceMode::Poly8; p.bassChordMode = BassChordMode::Power5th;
        p.baseSpectrum = BaseSpectrumType::FmBell; p.pitchCurveAmt = 0.0f; p.ampCurveAmt = 0.20f; p.transientMix = 0.75f;
        p.modalWarp = 0.08f; p.manifoldType = ManifoldType::StiffBeam; p.modalMaterial = MaterialType::Wood;
        p.partialDetune = 0.05f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 1150.0f; p.specResonance = 0.40f;
        p.wobble1Shape = WobbleShapePreset::Pluck; p.wobble1RateDiv = RateDivision::Div1_8; p.wobble1Depth = 0.72f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Depth = 0.16f; p.wobble2Dest = WobbleDest::ZdfCutoff;
        p.lorenzDepth = 0.10f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.001f; p.bassDecay = 0.36f; p.bassSustain = 0.40f; p.bassRelease = 0.18f;
        p.grimeMode = GrimeMode::Wavefold; p.grimeDrive = 0.38f; p.grimeTone = 0.62f; p.ottSmash = 0.46f;
        p.spaceMode = SpaceMode::MetallicSlap; p.chorusMix = 0.28f;
        list[21] = { "hx64_22", "22 CYBER MARIMBA GROWL", "Sample Lab / Hybrid",
                     "In-tune wood-beam Power 5th percussive plucks pushed into West-Coast wavefolding and snappy OTT.",
                     1, true, false, p };
    }

    // 23: HYPERBOLIC HORN SUB (F Minor — Pat 0)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 140.0f; p.scaleType = ScaleType::Minor; p.rootNote = 5; // F Minor
        p.kickDuckAmount = 0.50f; p.masterTrimDb = -1.5f;
        p.baseSpectrum = BaseSpectrumType::Saw; p.subLockEnable = true; p.subLevel = 0.88f; p.subOctave = SubOctaveMode::SameOctave;
        p.pitchCurveAmt = 0.0f; p.ampCurveAmt = 0.20f;
        p.modalWarp = 0.10f; p.manifoldType = ManifoldType::PoincareHorn; p.modalMaterial = MaterialType::Brass;
        p.stereoSpreadMode = StereoSpreadMode::GoldenAngle; p.stereoWidth = 0.74f; p.partialDetune = 0.08f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 980.0f; p.specResonance = 0.44f;
        p.wobble1Shape = WobbleShapePreset::SineWub; p.wobble1RateDiv = RateDivision::Div1_4; p.wobble1Depth = 0.72f; p.wobble1Dest = WobbleDest::SpecCutoff;
        p.wobble2Shape = WobbleShapePreset::NeuroSwell; p.wobble2RateDiv = RateDivision::Div1_2; p.wobble2Depth = 0.14f; p.wobble2Dest = WobbleDest::ModalWarp;
        p.lorenzDepth = 0.12f; p.lorenzDest = LorenzDest::CutoffAndRes;
        p.bassAttack = 0.004f; p.bassDecay = 0.44f; p.bassSustain = 0.80f; p.bassRelease = 0.14f;
        p.grimeMode = GrimeMode::TubeAsym; p.grimeDrive = 0.48f; p.ottSmash = 0.50f;
        p.spaceMode = SpaceMode::MetallicSlap; p.chorusMix = 0.26f;
        list[22] = { "hx64_23", "23 HYPERBOLIC HORN SUB", "Sample Lab / Hybrid",
                     "Pitch-locked Poincare brass horn overtones fused with mono F1 sub anchor and warm tube drive.",
                     0, false, false, p };
    }

    // 24: CALIBRATED LAB INIT (C Minor — Pat 7)
    {
        auto p = makeNeutralBase();
        p.masterBpm = 140.0f; p.masterSwing = 0.0f; p.scaleType = ScaleType::Minor; p.rootNote = 0; // C Minor
        p.kickDuckAmount = 0.0f; p.masterTrimDb = 0.0f; p.limiterEnable = true;
        p.bassLevel = 0.80f; p.bassVoiceMode = BassVoiceMode::MonoLegato; p.bassChordMode = BassChordMode::Single;
        p.bassGlideMs = 15.0f; p.baseSpectrum = BaseSpectrumType::Saw;
        p.subLockEnable = true; p.subLevel = 0.70f; p.subOctave = SubOctaveMode::SameOctave;
        p.pitchCurveAmt = 0.0f; p.ampCurveAmt = 0.20f;
        p.modalWarp = 0.0f; p.harmonicStretch = 1.0f; p.oddEvenTilt = 0.0f;
        p.stereoSpreadMode = StereoSpreadMode::GoldenAngle; p.stereoWidth = 0.50f; p.partialDetune = 0.0f;
        p.specFilterMode = SpectralFilterMode::LP24; p.specCutoff = 12000.0f; p.specResonance = 0.0f;
        p.formantVowel = 0.0f; p.formantShift = 0.0f; p.spectralFmDepth = 0.0f; p.spectralBlur = 0.0f;
        p.wobble1Depth = 0.0f; p.wobble2Depth = 0.0f; p.lorenzDepth = 0.0f;
        p.bassAttack = 0.005f; p.bassDecay = 0.35f; p.bassSustain = 0.85f; p.bassRelease = 0.12f;
        p.zdfFilterMode = ZdfFilterMode::LP24Fat; p.zdfCutoff = 16000.0f; p.zdfResonance = 0.0f;
        p.grimeMode = GrimeMode::TubeAsym; p.grimeDrive = 0.0f; p.grimeTone = 0.50f; p.ottSmash = 0.0f;
        p.spaceMode = SpaceMode::DimensionChorus; p.chorusMix = 0.0f;
        p.percMasterLevel = 0.80f; p.percGrimeDrive = 0.0f; p.percRoomMix = 0.0f;
        list[23] = { "hx64_24", "24 CALIBRATED LAB INIT", "Sample Lab / Hybrid",
                     "Clean, uncolored 64-partial additive laboratory canvas ready for sound design from scratch.",
                     7, false, false, p };
    }

    return list;
}

} // namespace

const std::array<PresetDefinition, kNumFactoryPresets>& getFactoryPresets() noexcept {
    static const std::array<PresetDefinition, kNumFactoryPresets> kPresets = buildFactoryPresets();
    return kPresets;
}

const PresetDefinition& getFactoryPreset(size_t index) noexcept {
    const auto& presets = getFactoryPresets();
    return presets[std::min(index, kNumFactoryPresets - 1u)];
}

Hx64Parameters applyMacrosToParams(const Hx64Parameters& base) noexcept {
    Hx64Parameters out = base;

    // 1. MACRO WOBBLE: depth of Wobble 1 & 2 + spectral/ZDF resonance bite
    const float wM = safeClamp(base.macroWobble, 0.0f, 1.0f, 0.5f);
    out.wobble1Depth  = applyMacroBipolar(base.wobble1Depth,  wM, 0.45f, base.wobble1Depth * 0.90f, 0.0f, 1.0f);
    out.wobble2Depth  = applyMacroBipolar(base.wobble2Depth,  wM, 0.35f, base.wobble2Depth * 0.90f, 0.0f, 1.0f);
    out.specResonance = applyMacroBipolar(base.specResonance, wM, 0.25f, 0.25f, 0.0f, 0.92f);
    out.zdfResonance  = applyMacroBipolar(base.zdfResonance,  wM, 0.18f, 0.18f, 0.0f, 0.88f);

    // 2. MACRO GRIME: 4x grime drive + OTT multiband smash + perc bus drive + upper FM grit
    const float gM = safeClamp(base.macroGrime, 0.0f, 1.0f, 0.5f);
    out.grimeDrive     = applyMacroBipolar(base.grimeDrive,     gM, 0.48f, 0.48f, 0.0f, 1.0f);
    out.ottSmash       = applyMacroBipolar(base.ottSmash,       gM, 0.42f, 0.42f, 0.0f, 1.0f);
    out.percGrimeDrive = applyMacroBipolar(base.percGrimeDrive, gM, 0.40f, 0.40f, 0.0f, 1.0f);
    if (gM > 0.5f) {
        out.spectralFmDepth = applyMacroBipolar(base.spectralFmDepth, gM, 0.20f, 0.0f, 0.0f, 1.0f);
    }

    // 3. MACRO FORMANT: vowel morph + formant shift (+/- 6 st) + spectral cutoff tilt (+/- 1.75 oct)
    const float fM = safeClamp(base.macroFormant, 0.0f, 1.0f, 0.5f);
    const float fDelta = (fM - 0.5f) * 2.0f;
    out.formantVowel = applyMacroBipolar(base.formantVowel, fM, 0.45f, 0.45f, 0.0f, 1.0f);
    out.formantShift = applyMacroBipolar(base.formantShift, fM, 6.0f,  6.0f, -12.0f, 12.0f);
    out.specCutoff   = safeClamp(base.specCutoff * std::exp2(fDelta * 1.75f), 20.0f, 20000.0f, base.specCutoff);

    // 4. MACRO MODAL: geodesic modal warp + foley modal + Lorenz chaos depth + subtle spectral blur
    const float mM = safeClamp(base.macroModal, 0.0f, 1.0f, 0.5f);
    out.modalWarp   = applyMacroBipolar(base.modalWarp,   mM, 0.55f, 0.55f, 0.0f, 1.0f);
    out.foleyModal  = applyMacroBipolar(base.foleyModal,  mM, 0.40f, 0.40f, 0.0f, 1.0f);
    out.lorenzDepth = applyMacroBipolar(base.lorenzDepth, mM, 0.35f, 0.35f, 0.0f, 1.0f);
    if (mM > 0.5f) {
        out.spectralBlur = applyMacroBipolar(base.spectralBlur, mM, 0.22f, 0.0f, 0.0f, 1.0f);
    }

    return out;
}

} // namespace braun::hx64
