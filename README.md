# BRAUN HX-64 · Harmonic-Modal Electronic Additive Synthesizer & Micro-Groove Station

[![Version: 0.1.0](https://img.shields.io/badge/Version-0.1.0-EE592B?style=for-the-badge)](https://github.com/sneed-and-feed/braun_hx-64/releases/tag/v0.1.0)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-4A4A4A?style=for-the-badge)](https://isocpp.org/)
[![JUCE 8](https://img.shields.io/badge/JUCE-8.0.6-EE592B?style=for-the-badge)](https://juce.com/)
[![Windows VST3 & CLAP](https://img.shields.io/badge/Windows-VST3%20%7C%20CLAP%20%7C%20Standalone-blue?style=for-the-badge&logo=windows)](https://github.com/sneed-and-feed/braun_hx-64/releases/download/v0.1.0/BRAUN_HX64-v0.1.0-Windows-x64.zip)
[![macOS AU & VST3](https://img.shields.io/badge/macOS-AU%20%7C%20VST3%20%7C%20CLAP%20%7C%20Standalone-white?style=for-the-badge&logo=apple)](https://github.com/sneed-and-feed/braun_hx-64/releases/download/v0.1.0/BRAUN_HX64-v0.1.0-macOS-Universal.zip)
[![Linux VST3 & CLAP](https://img.shields.io/badge/Linux-VST3%20%7C%20CLAP%20%7C%20Standalone-FCC624?style=for-the-badge&logo=linux)](https://github.com/sneed-and-feed/braun_hx-64/releases/download/v0.1.0/BRAUN_HX64-v0.1.0-Linux-x64.tar.gz)
[![Real-Time Safe](https://img.shields.io/badge/Audio%20Thread-0%20Heap%20Allocs-24FF6A?style=for-the-badge)](ARCHITECTURE.md)

> *"Weniger, aber besser" — Less, but better.*  
> **Legal Notice**: Not affiliated with Braun GmbH. Dieter Rams inspired design homage.  
> Manufactured by **Sneed's Feed & Seed Ltd.** Companion to [BRAUN AS-42](https://sneed-and-feed.github.io/braun_as-42/), [BRAUN MR-16](https://sneed-and-feed.github.io/braun_mr-16/), and [BRAUN RB-26](https://sneed-and-feed.github.io/braun_rb-26/).

---

## 1. Downloads & Installation (`v0.1.0`)

Precompiled binaries are published on [GitHub Releases (`v0.1.0`)](https://github.com/sneed-and-feed/braun_hx-64/releases/tag/v0.1.0) with SHA-256 checksums:

- **Windows x64**: [**`BRAUN_HX64-v0.1.0-Windows-x64.zip`**](https://github.com/sneed-and-feed/braun_hx-64/releases/download/v0.1.0/BRAUN_HX64-v0.1.0-Windows-x64.zip) (Standalone `.exe`, VST3, CLAP) or [**`BRAUN_HX64-v0.1.0-VST3-Windows-x64.zip`**](https://github.com/sneed-and-feed/braun_hx-64/releases/download/v0.1.0/BRAUN_HX64-v0.1.0-VST3-Windows-x64.zip) (VST3 only) — verify against `SHA256SUMS.txt`.
  - Run `BRAUN_HX64.exe` directly for Standalone (includes Windows EcoQoS anti-throttling & WASAPI sleep/wake guard).
  - Copy `BRAUN_HX64.vst3` to `C:\Program Files\Common Files\VST3\`.
  - Copy `BRAUN_HX64.clap` to `C:\Program Files\Common Files\CLAP\`.
- **macOS Universal (Apple Silicon M1–M4 & Intel x86_64)**: [**`BRAUN_HX64-v0.1.0-macOS-Universal.zip`**](https://github.com/sneed-and-feed/braun_hx-64/releases/download/v0.1.0/BRAUN_HX64-v0.1.0-macOS-Universal.zip) (AU `.component`, VST3, CLAP, Standalone `.app`, + one-click helper scripts) — verify against `.zip.sha256`.
  - Extract the archive and double-click **`Install.command`** to install AU, VST3, CLAP, and Standalone into your user Library (automatically unquarantines, ad-hoc signs for Apple Silicon, and flushes `AudioComponentRegistrar`), or double-click **`Run_Standalone.command`** to audition immediately without installing. Remove anytime with **`Uninstall.command`**.
  - Manual install: copy `AU/BRAUN_HX64.component` to `~/Library/Audio/Plug-Ins/Components/`, `VST3/BRAUN_HX64.vst3` to `~/Library/Audio/Plug-Ins/VST3/`, and `CLAP/BRAUN_HX64.clap` to `~/Library/Audio/Plug-Ins/CLAP/`, then run `xattr -cr` and `codesign --force --deep --sign -` on each bundle.
- **Linux x64**: [**`BRAUN_HX64-v0.1.0-Linux-x64.tar.gz`**](https://github.com/sneed-and-feed/braun_hx-64/releases/download/v0.1.0/BRAUN_HX64-v0.1.0-Linux-x64.tar.gz) (VST3, CLAP, Standalone binary, `INSTALL.txt`) — verify against `.tar.gz.sha256`.
  - Extract and copy `VST3/BRAUN_HX64.vst3` to `~/.vst3/` and `CLAP/BRAUN_HX64.clap` to `~/.clap/`.
  - Launch Standalone via `chmod +x Standalone/BRAUN_HX64 && ./Standalone/BRAUN_HX64` (WebView UI uses `libwebkit2gtk-4.1`).

---

## 2. Instrument Overview

**BRAUN HX-64** is a dual-part C++20 electronic additive synthesizer, WYSIWYG sample-mangling workstation, and 32-bar polymetric micro-groove sequencer available as a **Standalone Application**, **VST3**, **CLAP 1.0+**, and **macOS Audio Unit (AU)**.

Engineered around **open-ended general DSP primitives**, HX-64 spans **seismic dubstep, riddim, and neurofunk wobbles**, **sample-vocoded bass design**, and **hypnotic polymetric microhouse, rolling tech-house, and Berlin dub techno**:

- **Pure C++20 Real-Time Engine (`hx64_dsp_core`)**: All 64-partial stereo additive synthesis, sample analysis, 24-band stereo vocoding, 5-archetype physical foley percussion, chaotic modulation, dynamics, and sequencing execute with **zero heap allocations** on the audio thread. The embedded Neo-Braun WebView2/WebKit UI renders at 60 FPS with a matching pure-JUCE Native LookAndFeel fallback.
- **Part B — 64-Partial Stereo Additive & Tuned Pitch-Coherent Modal Core**:
  - 8-voice polyphonic or mono legato glide engine with **1-key Chord Mode** (`Single`, `Octave`, `Power 5th`, `Minor 7th`, `Minor 9th`), **Mono-Locked Sub Anchor** (`< 105 Hz` phase-coherent mono), and full-voice **`OCT -1`** drop (`sub_octave` shifts both the additive core and key-tracked raw sample playback down `-12 st`).
  - **Tuned Pitch-Coherent Modal Manifolds**: Geodesic log-ratio **Modal Warp** across 5 physical manifolds (`Chladni Plate`, `Stiff Beam`, `Vocal Tract`, `Poincaré Horn`, `Diffuse Plate`) × 6 materials with a pitch-locked `1x / 2x / 3x / 4x` harmonic core so melodies and chords remain cleanly in tune even at extreme modal warp.
  - **Spectral Sculptor, Coherent `SPEC FM` & Tactile `TRANSIENT`**: LP24, LP96 Brickwall, BandPass, 3-peak talking `A–E–I–O–U–YOI–WUB–MONSTER` Vowel Formants, Comb, Phaser, **fundamental-locked coherent Spectral FM** across 6 ratios with Carson anti-aliasing, and a punchy dual-layer **Transient** attack exciter.
- **WYSIWYG Sample Lab, `RAW + FX` Wobble Bridge & 24-Band Pro Vocoder**:
  - Drag-and-drop `.wav`, `.flac`, `.mp3`, or `.aiff` into **Slot A** and/or **Slot B**: rock-steady **128-bin full-file mirrored waveform** display with non-destructive `[` / `]` crop curtains, proportional amber transient split marker, and live **`START / FRAME`** scrubbing directly connected to real-time raw sample playback and additive frame scanning.
  - 1-click Sample Modes: **`RAW + FX`** (automatic default on sample drop, featuring the **SpecCutoff Wobble-to-ZDF Bridge** so Preset 1's `1/8` wobble filter immediately sculpts dropped audio through ZDF, Grime, OTT, and Space), **`RAW DRY`** (clean untouched audio), **`X-VOCODE`** (**24-band Stereo Pro Vocoder** supporting both **1-slot Sample × Live 64-Partial Synth** and **2-slot Sample A × Sample B** cross-vocoding with Focus, Shift, Grit, Role Swap, and Audition), and **`SYNTH RESYN`** (64-partial additive/modal resynthesis with geodesic A ↔ B morphing).
- **32-Bar / 512-Step Polymetric Sequencer & 4 Independent Bass Slots (`B1–B4`)**:
  - Up to **32 bars (512 steps)** with independent polymetric lane lengths, MPC swing (`0–75%`), micro-timing, probability, Bjorklund Euclidean generator, safe bar operations (`+BAR`, `DUP`, `CPY` auto-appending on the final bar, `DEL`, `CLR`), **manual playing-bar selection** (jump bars live with zero stuck notes), **`LOOP BAR`** single-bar auditioning, **held/tied bass notes**, and **mid-hold `WOB` wobble rate locks** that switch wobble rhythms seamlessly without retriggering notes.
  - **4 Independent Bass Slots (`B1–B4`)** with per-slot tone drawer AND **`CAPTURE PATCH` / `FOLLOW LIVE`**: freeze any live sound/FX/MSEG/sample patch into an isolated slot bus while continuing to browse and audition other presets live.
- **Part A — Unified 4-Lane Micro-Percussion & 5-Archetype Physical Foley**:
  - Four lanes (`KICK`, `SNARE/RIM`, `HAT/METAL`, `FOLEY/MODAL`, 2 overlapping voices per lane) with per-step velocity, pitch (`±24 st`), timbre, and morph locks, parallel Perc Grime Drive, 4-tap Householder stereo room slap, and clean per-sample **Kick → Bass Sidechain Ducking**.
  - Physical **5-archetype Foley** spanning resonant `WOOD`, crisp `CRACKLE`, upward-chirping Minnaert bubble `DROP`, degenerate circular-rim doublet crystal `GLASS`, and buzz-free ringing steel `METAL`.
- **Dual-Mode Wobble MSEGs, 3D RK4 Lorenz Attractor & Mastering Chain**:
  - Two 64-bit double-precision, zero-drift 16-node curves operating as phase-continuous looping Wobble LFOs (`1/2` ↔ `1/4` ↔ `1/8` ↔ `1/8T` ↔ `1/16` ↔ `1/32` mid-bar) OR 1-shot envelopes, 3D RK4 Lorenz chaos modulator, 6-mode ZDF Wasp CMOS filter, 110 Hz LR4 Sub-Bypass Crossover, 4x Kaiser-oversampled distortion (`Tube Asym`, `Wavefold`, `Hard Scream`, `Octave Fuzz`, `Bit + SRR`), 3-band **OTT Multiband Smash**, 3-mode **Stereo Space** (`Dimension Chorus`, BPM-synced ping-pong `Dub Echo`, `Metallic Slap`), 15 Hz DC blocker, and a **4-point Hermite True-Peak Limiter** (`-0.1 dBFS`).

---

## 3. Standalone Jam Quickstart

Launch `BRAUN_HX64` Standalone or load **BRAUN_HX64** as a VST3/CLAP/AU instrument in your DAW.

> [!NOTE]
> For studio monitor safety, Standalone boots cleanly in **Standby** with zero startup pops. Click **POWER** in the top transport bar — or press **PLAY**, strike a perc pad, or play a key on your MIDI/QWERTY keyboard — to wake the engine smoothly.

### Workflow A: Heavy Dubstep, Riddim, Neuro & Sample Vocoding

1. **Select Any Factory Patch**: Choose `01 FILTHY WOBBLE SUB`, `02 YOI TALKING GROWL`, `03 NEURO REESE MONSTER`, or `04 RIDDIM METALLIC CHOP`. Switching presets changes **only the sound patch** — your sequencer pattern, tempo, swing, and captured `B1–B4` slots stay untouched.
2. **Program or Audition Multi-Bar Basslines (`GROOVE SEQ` Tab)**: Paint held/tied bass notes across up to **32 bars**, click any bar pill to jump playback live or toggle **`LOOP BAR`** to dial in a single bar, and switch to **`WOB`** edit mode to drop mid-hold wobble rate locks (`1/4` → `1/8` → `1/8T` → `1/16`) without cutting off the note.
3. **Layer Up to 4 Patches with `CAPTURE PATCH`**: Build a sub anchor on `B1`, click **`CAPTURE PATCH`** to lock its full synth + FX + MSEG bus, then switch presets to a metallic riddim stab or talking growl on `B2` and capture again — all 4 bass slots play simultaneously with completely independent synthesis & FX chains.
4. **Drop Audio into `SAMPLE LAB`**: Drag any `.wav`, `.flac`, `.mp3`, or `.aiff` into **Slot A** — it auto-routes into **`RAW + FX`** so Preset 1's `1/8` wobble filter immediately turns any vocal, percussion, or found-sound into a wobbling bassline. Drag the `[` / `]` crop handles over the rock-steady full-file waveform, scrub **`START / FRAME`** live, or click **`X-VOCODE`** to vocode Slot A against the live 64-partial synth (or Slot B).
5. **Sculpt Live**: Trigger hotkeys **`1`–`6`** for zero-click wobble rate jumps, play scale-locked basslines on **`Z–M` / `Q–P`**, and sweep the 4 giant **WOBBLE**, **GRIME**, **FORMANT**, and **MODAL** macros.

### Workflow B: Polymetric Microhouse, Tech-House & Berlin Dub Techno

1. **Load a Minimal or Chord Patch**: Choose `09 MICROHOUSE CLICK KIT`, `10 PERLON POLYMETRIC`, `12 DUB TECHNO MIN9 STAB`, `15 TECH-HOUSE ROLLER`, or silky `21 BOWED STEEL MODAL`.
2. **Build Interlocking Polyrhythms (`GROOVE SEQ` Tab)**: Set independent per-lane lengths (e.g., `16`-step kick, `13`-step hat, `11`-step pitched wood/glass foley, `7`-step Minor 9th chord stabs) or apply **Euclidean Fill** (`pulses / steps / rotation`). Use **`CPY`** on the final bar to duplicate & append new bars automatically up to 32 bars.
3. **Parameter-Lock Every Hit**: Switch between **`VEL`**, **`PITCH`** (`±24 st`), and **`TIMBRE`** (`-1..+1` morphing Foley smoothly across `WOOD → CRACKLE → DROP → GLASS → METAL`) to build living percussive grooves.
4. **Capture Lossless Audio**: Click **`REC WAV`** for live master stereo recording, or **`EXPORT`** to render a seamless tempo-locked WAV loop directly to `Music/Braun HX-64 Recordings` without interrupting playback.

### Performance Hotkeys & Direct Canvas Controls

| Control / Shortcut | Action |
| :--- | :--- |
| `Z` `X` `C` `V` `B` `N` `M` / `Q` `W` `E` `R` `T` `Y` `U` `I` `O` `P` | Scale-locked 2-octave playable bass & chord keyboard |
| `1` `2` `3` `4` `5` `6` | Instant phase-continuous Wobble 1 rate switch (`1/2`, `1/4`, `1/8`, `1/8T`, `1/16`, `1/32`) |
| `F1` `F2` `F3` `F4` | Tactile percussion pads (`KICK`, `SNARE/RIM`, `HAT/METAL`, `FOLEY/MODAL`) |
| `Shift` + Knob Drag / Double-Click Knob | Precision fine-tune / Reset parameter to default |
| Drag on `SPECTRUM 64` Bars | Paint custom 64-partial harmonic attenuation mask (`partialMaskUpdate`) |
| Click / Drag Nodes in `WOBBLE MSEG` | Edit up to 16 custom time/value/tension envelope nodes live |
| Drag Waveform / `[` `]` Handles in `SAMPLE LAB` | Scrub live `START / FRAME` position and adjust non-destructive crop bounds |

---

## 4. Curated Factory Patches (24 Sound-Only Presets)

All 24 factory presets are **strictly sound patches** — browsing or switching presets preserves your sequencer pattern, tempo, swing, and captured `B1–B4` slot patches. Every patch initializes with calibrated headroom (`-1.0` to `-2.5 dB` master trim) and neutral `50%` macro centers; use **`RESET PRESET`** to reload the current patch or **`RESET INIT`** to clear the workstation to a clean blank slate.

| # | Preset Name | Category | MSEG Mode | Sound Design Profile |
| :---: | :--- | :--- | :--- | :--- |
| 01 | `01 FILTHY WOBBLE SUB` | Dubstep / Bass | Loop / Loop | Phase-locked `-1 oct` sub anchor under `1/8` wobble saw harmonics, CMOS LP24 & OTT smash. |
| 02 | `02 YOI TALKING GROWL` | Dubstep / Bass | Loop / Loop | 3-peak spectral YOI/WUB formant sculptor driven by `2x` Coherent FM and Hard Scream clipping. |
| 03 | `03 NEURO REESE MONSTER` | Dubstep / Bass | Loop / Loop | Gliding Reese partials swept through Double-Notch Wasp ZDF, Spectral Phaser & Dimension Chorus. |
| 04 | `04 RIDDIM METALLIC CHOP` | Dubstep / Bass | Loop / Loop | Relentless quarter-note Riddim metallic chop with Chladni comb partials, Octave Fuzz & Metallic Slap. |
| 05 | `05 SUB-LOCKED SCREAMER` | Dubstep / Bass | Loop / Loop | Razor-steep LP96 brickwall + Hard Scream distortion above 110 Hz while sub stays rock-solid mono. |
| 06 | `06 CHLADNI WOBBLE GONG` | Dubstep / Bass | Loop / Loop | Pitch-coherent Chladni plate geometry extended to 64 partials with geodesic wobble warp and wavefold sheen. |
| 07 | `07 LORENZ ACID WUB` | Dubstep / Bass | Loop / Loop | 3D RK4 Lorenz strange attractor steering high-Q Wasp CMOS acid filter and `1/16` stutter wobble. |
| 08 | `08 WAVEFOLDED THROAT` | Dubstep / Bass | Loop / Loop | West-Coast 4x oversampled sine wavefolder over low-shifted MONSTER vocal formants. |
| 09 | `09 MICROHOUSE CLICK KIT` | Microhouse / Minimal | 1-Shot / Loop | Surgical clicks, crisp rim/wood foley micro-percussion, and warm 1-shot sub plucks. |
| 10 | `10 PERLON POLYMETRIC` | Microhouse / Minimal | 1-Shot / Loop | Warm wooden beam partials, subtle Lorenz drift, and tempo-synced Berlin dub echo. |
| 11 | `11 GLITCH FOLEY GROOVE` | Microhouse / Minimal | 1-Shot / Loop | Micro-glitch diffuse partials, Phi coherent FM, subtle Bit+SRR crunch, and metallic micro-slap. |
| 12 | `12 DUB TECHNO MIN9 STAB` | Microhouse / Minimal | 1-Shot / 1-Shot | Single-key Poly8 Minor 9th dub chord stabs with 1-shot filter plucks into synced tape Dub Echo. |
| 13 | `13 RUBBERY 808 MINIMAL` | Microhouse / Minimal | 1-Shot / Loop | Deep phase-coherent 808 sub bass with warm analog LP24 pluck and sparse minimal percussion. |
| 14 | `14 GLASS CHIME MINIMAL` | Microhouse / Minimal | 1-Shot / Loop | Crystalline Glass-damped Chladni Minor 7th bells floating in tempo-synced dub echoes. |
| 15 | `15 TECH-HOUSE ROLLER` | Tech-House / UKG | 1-Shot / 1-Shot | Rolling `1/16` 1-shot pluck bassline with tight kick ducking, punchy 909 hats, and club OTT. |
| 16 | `16 ACID PLUCK TECH` | Tech-House / UKG | 1-Shot / 1-Shot | Squelchy high-resonance 303-inspired Wasp CMOS acid plucks tuned for driving tech-house grids. |
| 17 | `17 UKG 2-STEP SWING` | Tech-House / UKG | 1-Shot / Loop | Bouncy UK Garage organ/square sub bass with crisp rim snares and snappy swing pocket. |
| 18 | `18 CRYSTAL UKG STAB` | Tech-House / UKG | 1-Shot / Loop | Silky Minor 7th UKG FM chord stabs widened through tri-phase BBD Dimension Chorus. |
| 19 | `19 WAREHOUSE 909 GROOVE` | Tech-House / UKG | 1-Shot / Loop | Slamming warehouse octave Reese with driven 909 bus saturation and stereo room slap. |
| 20 | `20 VOCAL PHRASE MORPH` | Sample Lab / Hybrid | Loop / Loop | Slot A ↔ B spectral resynthesis and formant morphing pre-voiced for dropped vocal phrases. |
| 21 | `21 BOWED STEEL MODAL` | Sample Lab / Hybrid | Loop / Loop | Silky slow-attack bowed Reese + StiffBeam steel partials with smooth dual SineWub sweeps & Dimension Chorus. |
| 22 | `22 CYBER MARIMBA GROWL` | Sample Lab / Hybrid | 1-Shot / Loop | Wood-beam Power 5th percussive plucks pushed into West-Coast wavefolding and snappy OTT. |
| 23 | `23 HYPERBOLIC HORN SUB` | Sample Lab / Hybrid | Loop / Loop | Poincaré hyperbolic brass horn manifold fused with mono-locked sub anchor and warm tube drive. |
| 24 | `24 CALIBRATED LAB INIT` | Sample Lab / Hybrid | Loop / Loop | Clean, uncolored 64-partial additive laboratory canvas ready for sound design from scratch. |

---

## 5. Building from Source & Verification

### Prerequisites
- **CMake 3.22+** and a **C++20 compiler** (Visual Studio 2022 MSVC on Windows, Xcode 14+ Clang on macOS, GCC 11+ / Clang 14+ on Linux).
- JUCE 8.0.6, `clap-juce-extensions`, and the Windows WebView2 SDK are automatically provisioned via CMake `FetchContent`.

### Windows (Visual Studio 2022 x64 — Standalone, VST3, CLAP + WebView2)

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DHX64_USE_WEBVIEW=ON -DHX64_BUILD_TESTS=ON
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure

# Optional: verify PE VERSIONINFO and package release zips + SHA256SUMS.txt
python scripts/package_release.py
```

### macOS (Universal arm64 + x86_64 — AU, VST3, CLAP, Standalone)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DHX64_USE_WEBVIEW=ON -DHX64_BUILD_TESTS=ON
cmake --build build --config Release -j$(sysctl -n hw.ncpu)
ctest --test-dir build -C Release --output-on-failure
```

### Linux (VST3, CLAP, Standalone)

`HX64_USE_WEBVIEW` defaults to `OFF` on Linux (pure native Neo-Braun JUCE UI). Pass `-DHX64_USE_WEBVIEW=ON` when `libwebkit2gtk-4.1-dev` is installed:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DHX64_USE_WEBVIEW=ON -DHX64_BUILD_TESTS=ON
cmake --build build --config Release -j$(nproc)
ctest --test-dir build --output-on-failure
```

### Automated Verification Matrix
- **5 CTest Suites**: `hx64_dsp_unit_tests`, `hx64_sample_analyzer_tests`, `hx64_realtime_safety_tests`, `hx64_headless_render`, and `hx64_plugin_state_tests`.
- **Real-Time Guarantees**: Strictly `0` heap allocations in `processBlock()`, FTZ/DAZ denormal immunity, `0` NaN/Inf, True-Peak Limiter ceiling `<= -0.1 dBFS`, and `< 8 KB` compact processor footprint.

---

## 6. Engineering Documentation & Legal Notice

- **[ARCHITECTURE.md](ARCHITECTURE.md)**: Complete signal-flow diagrams, mathematical derivations for all 64-partial additive, modal, spectral, sample-analyzer, vocoder, percussive, chaotic, and grime-FX algorithms, thread-safety architecture, and the full 88-parameter APVTS specification.

**BRAUN HX-64** is an independent clean-room audio software synthesizer and industrial design homage inspired by the functionalist design principles of Dieter Rams and 1960s Braun audio equipment. **Not affiliated with Braun GmbH.** Manufactured by **Sneed's Feed & Seed Ltd.** (`Manufacturer Code: Brun`, `Plugin Code: Hx64`, `CLAP ID: com.sneedandfeed.hx64`).
