#pragma once

#include "DspMath.h"
#include "Hx64Types.h"

#include <array>
#include <cstddef>

namespace braun::hx64 {

inline constexpr size_t kNumFactoryPresets = 24;

// ============================================================================
// Curated Factory Preset Definition (Audio Params + Sequencer & MSEG Metadata)
// ============================================================================
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

struct PresetDefinition {
    const char*    id                  { "hx64_01" };
    const char*    name                { "01 FILTHY WOBBLE SUB" };
    const char*    category            { "Dubstep / Bass" };
    const char*    description         { "" };
    int            starterPatternIndex { 0 };     // 0..7 matching GrooveSequencer::makeStarterPattern
    bool           wobble1OneShot      { false }; // false = looping wobble LFO, true = 1-shot note-on envelope
    bool           wobble2OneShot      { false };
    Hx64Parameters params {};
};

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

// Zero-overhead deterministic access to all 24 curated factory presets
[[nodiscard]] const std::array<PresetDefinition, kNumFactoryPresets>& getFactoryPresets() noexcept;

// Clamped single-preset accessor
[[nodiscard]] const PresetDefinition& getFactoryPreset(size_t index) noexcept;

// General-primitive macro resolver: maps the 4 performance macros
// (macroWobble, macroGrime, macroFormant, macroModal) smoothly around 0.5
// neutral center so every preset keeps its exact calibrated baseline at 0.5
// while sweeping 0% -> 100% delivers immediate musical transformation.
[[nodiscard]] Hx64Parameters applyMacrosToParams(const Hx64Parameters& base) noexcept;

} // namespace braun::hx64
