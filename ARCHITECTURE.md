# BRAUN HX-64 · System Architecture & Mathematical DSP Specification

> **Engineering Reference** for `hx64_dsp_core` (C++20), `BRAUN_HX64` (`Standalone`, `VST3`, `CLAP 1.0+`, `AU`), and the embedded Neo-Braun WebView2 UI.  
> **Legal Notice**: Not affiliated with Braun GmbH. Dieter Rams inspired design homage. Manufactured by Sneed's Feed & Seed Ltd.

## Table of Contents

- [1. Real-Time Signal-Flow Architecture](#1-real-time-signal-flow-architecture)
- [2. Real-Time Safety, Memory & Threading Invariants](#2-real-time-safety-memory--threading-invariants)
- [3. Part B — 64-Partial Stereo Additive & Modal Core](#3-part-b--64-partial-stereo-additive--modal-core)
- [4. Part B — Spectral Sculptor & Vowel Formants](#4-part-b--spectral-sculptor--vowel-formants)
- [5. Background C++ Sample-to-Additive Analyzer](#5-background-c-sample-to-additive-analyzer)
- [6. Modulation Hub — Double-Precision Wobble MSEGs & RK4 Lorenz](#6-modulation-hub--double-precision-wobble-msegs--rk4-lorenz)
- [7. Part A — Unified 4-Lane Micro-Percussion & Polymetric Sequencer](#7-part-a--unified-4-lane-micro-percussion--polymetric-sequencer)
- [8. Part B & Master — Grime FX, OTT Smash, Space & True-Peak Limiter](#8-part-b--master--grime-fx-ott-smash-space--true-peak-limiter)
- [9. Complete 88-Parameter APVTS Reference](#9-complete-88-parameter-apvts-reference)

---

## 1. Real-Time Signal-Flow Architecture

`BRAUN HX-64` runs a unified dual-part shared-clock audio graph inside `braun::hx64::Hx64Engine`. All DSP runs strictly in C++20 (`hx64_dsp_core`) with `/fp:precise` determinism, single-entry hardware FTZ/DAZ denormal flushing (`ScopedNoDenormals`), and 0 heap allocations in `processBlock`.

```mermaid
flowchart TD
    CLK["Master Groove Clock (BPM 60-200 + Swing + DAW PPQ Sync)"] --> SEQ["GrooveSequencer (4 Polymetric Perc Lanes + Bass Note/Rate Lock)"]
    MIDI["MIDI / Scale-Locked QWERTY Input"] --> QUEUE["Lock-Free SPSC Event Queue (256 Events)"]
    QUEUE --> PERC_ENGINE
    QUEUE --> BASS_ENGINE

    subgraph PART_A["Part A: Unified 4-Lane Micro-Percussion Synthesizer"]
        SEQ -->|"PercTrigger (Sample-Accurate)"| PERC_ENGINE["PercEngine (4 Lanes x 2 Voices = 8 Voices)"]
        PERC_ENGINE --> PERC_DSP["16-Partial Harmonic-to-Modal + Pitch-Drop + Hunt-Crossley / Clap / Transient + TPT SVF"]
        PERC_DSP --> PERC_BUS["Perc Bus: Parallel Transient-Smash Drive + 4-Tap Householder Room Slap"]
    end

    subgraph SAMPLE_LAB["Background C++ Sample-to-Additive Analyzer"]
        AUDIO_IN["Drop WAV / FLAC / MP3 / AIFF"] --> ANALYZER["SampleAnalyzer (HPF + Flux Transient Split + YIN Pitch + 64-Frame 4096-pt Stereo FFT)"]
        ANALYZER --> SLOTS["Triple-Buffered Wait-Free LockFreeSampleSlot (Slot A / Slot B)"]
    end

    subgraph MOD_HUB["Modulation & Macro Hub"]
        MACROS["4 Bipolar Performance Macros (Neutral 0.50 Center)"] --> BASS_ENGINE
        WOB["2x WobbleMseg (Double-Precision Looping LFO / 1-Shot Envelope)"] --> BASS_ENGINE
        LORENZ["3D RK4 LorenzAttractor (sigma=10, rho 16..42, beta=8/3)"] --> BASS_ENGINE
    end

    SLOTS -->|"Wait-Free Acquire"| PERC_DSP
    SLOTS -->|"Wait-Free Acquire"| BASS_ENGINE

    subgraph PART_B["Part B: 64-Partial Stereo Additive Wobble Synthesizer"]
        SEQ -->|"BassNoteOn / BassNoteOff + RateLock"| BASS_ENGINE["BassEngine (Mono Legato / Poly 8 + 5 Chord Modes)"]
        BASS_ENGINE --> ADD64["AdditivePartialBank64 (AlignedSinLut + Mono Sub Lock + Geodesic Modal Warp + Spectral Filters + Harmonic FM)"]
        ADD64 --> WASP["ZdfWaspFilter (6-Mode Stereo TPT SVF w/ CMOS Saturation)"]
        WASP --> XOVER["110 Hz LR4 Sub-Bypass Crossover (16-Sample FIR Aligned)"]
        XOVER -->|">= 110 Hz Tops"| GRIME4X["OversampledGrimeShaper4x (65-Tap Kaiser FIR, 5 Modes + Tone)"]
        XOVER -->|"< 110 Hz Clean Mono Sub"| SUM_SUB["Phase-Coherent Sub Recombination"]
        GRIME4X --> SUM_SUB
        SUM_SUB --> OTT["MultibandOttSmash (3-Band LR4 120 Hz / 2.5 kHz + Matched APF)"]
        OTT --> SPACE["MultiModeStereoSpace (Dimension Chorus / Synced Dub Echo / Metallic Slap)"]
        SPACE --> DUCK["Kick-to-Bass Sidechain Ducker (2 ms Att / 140 ms Rel)"]
    end

    PERC_BUS -->|"Per-Sample Kick Env (0..1)"| DUCK
    PERC_BUS --> MASTER_SUM["Master Stereo Bus Sum"]
    DUCK --> MASTER_SUM
    MASTER_SUM --> LIMITER["15 Hz DC Blocker + 20 ms Smoothed Trim + 4-Pt Hermite True-Peak Limiter (-0.1 dBFS)"]
    LIMITER --> OUT["Audio Output (WASAPI Drift-Guarded Standalone / VST3 / CLAP / AU)"]
    LIMITER -.-> TELEM["60 FPS Lock-Free VisualizerFrame Ring -> Neo-Braun WebView2 / Native UI"]
```

---

## 2. Real-Time Safety, Memory & Threading Invariants

1. **Zero Audio-Thread Heap Allocations**: Every engine voice (`8` bass voices + `4` voice-steal Hann crossfade slots + `8` percussion voices), delay buffer (`FixedDelayLine<N>` power-of-two ring buffers, plus pre-allocated dub echo vectors sized once in `prepare()`), and event scratch buffer (`SeqEvent` stack arrays) is statically sized or allocated exclusively during `prepare()`.
2. **Wait-Free Sample Slot Publishing (`LockFreeSampleSlot`)**: Background `AsyncSampleLoader` writes immutable `SpectralSampleData` payloads into a triple-buffered ring and flips a single `std::atomic<uint32_t>` middle-slot index with `std::memory_order_acq_rel`. The audio thread calls `acquireForAudio()` once per block with zero locks and zero reference counting.
3. **Hardware & Software Denormal Protection**: `ScopedNoDenormals` enables hardware FTZ (`0x8000`) and DAZ (`0x0040`) on x86/x64 (and `FPCR.FZ` on ARM64) once at the entry of `processBlock`. All recursive states additionally pass through bitwise IEEE-754 `flushDenormal` and `isFinite` guards immune to compiler optimizations.
4. **Compiler Determinism**: Built on MSVC with `/std:c++20 /utf-8 /W4 /O2 /arch:AVX2 /fp:precise` and GCC/Clang with `-std=c++20 -O3 -Wall -Wextra -Wpedantic`.

---

## 3. Part B — 64-Partial Stereo Additive & Modal Core

### 3.1 Cache-Aligned 64-Partial Stereo Bank (`AdditivePartialBank64`)

Each voice synthesizes `64` stereo partials using a `32`-byte aligned `4096`-point sine lookup table (`AlignedSinLut`, peak linear interpolation error $< 3.0 \times 10^{-7}$, or $-130.6\text{ dB}$) with a wrap guard element at index `4096`. Spectral coefficients update every `16` samples and ramp linearly per sample to eliminate zipper noise under audio-rate wobble modulation.

For sample index $n$ and partial index $k \in \lbrace 0, \dots, 63 \rbrace$, the stereo output with zero-drift Harmonic FM / Phase Warp is:

```math
y_L[n] = \sum_{k=0}^{63} A_{L,k}[n] \, W_{\mathrm{nyq}}(f_k) \, \sin\!\left(2\pi \left(\phi_{L,k}[n] + I_{\mathrm{fm}}[n] \, \gamma_k \sin(2\pi \psi_{L,k}[n])\right)\right)
```

```math
y_R[n] = \sum_{k=0}^{63} A_{R,k}[n] \, W_{\mathrm{nyq}}(f_k) \, \sin\!\left(2\pi \left(\phi_{R,k}[n] + \Delta\theta_{R,k}[n] + I_{\mathrm{fm}}[n] \, \gamma_k \sin(2\pi \psi_{R,k}[n])\right)\right)
```

where each modulator phase advances at `spectralFmRatioValue(ratio)` times the partial frequency, and the C1 smoothstep Nyquist guard rolls partials cleanly to zero across `0.45 fs` to `0.485 fs` (with Carson bandwidth scaling attenuating FM sidebands near Nyquist):

```math
W_{\mathrm{nyq}}(f) = \begin{cases} 1 & f \le 0.45 f_s \\ 1 - 3 t^2 + 2 t^3 & 0.45 f_s < f < 0.485 f_s, \quad t = \dfrac{f - 0.45 f_s}{0.035 f_s} \\ 0 & f \ge 0.485 f_s \end{cases}
```

#### Mono-Locked Sub Anchor
When `sub_lock_enable` is active, partial $k = 0$ (and an optional dedicated `-1 oct` double-precision pure sine sub oscillator selected by `sub_octave` and scaled by `sub_level`) bypasses stereo spread, phase rotation, and partial detuning so all energy below `105 Hz` stays strictly mono-coherent ($r_{L,R} > 0.995$) while upper partials widen across `GoldenAngle` ($137.508^\circ$), `OddEven`, or `ReeseDetune`.

### 3.2 Geodesic Modal Warping & 64-Partial Physical Manifolds (`ModalManifolds`)

All 5 geometric manifolds (`ChladniPlate`, `StiffBeam`, `VocalFormant`, `PoincareHorn`, `DiffusePlate`) extend monotonically across all `64` partials (preserving MR-16's calibrated lower 16 physical modes with C1 physical continuation), alongside 6 material profiles (`Wood`, `Glass`, `Steel`, `Brass`, `Nylon`, `MicroGlitch`).

For harmonic warp parameter $w \in \lbrack 0, 1 \rbrack$ and modal target ratio $r^{\mathrm{modal}}_k$ (from either a geometric manifold or extracted `SampleModal` ratios), geodesic log-frequency interpolation guarantees perceptually uniform pitch morphing:

```math
r_k(w) = \exp\!\Bigl((1 - w)\ln(k + 1) + w \ln(r^{\mathrm{modal}}_k)\Bigr)
```

Stiffness dispersion $B$ and user `harmonic_stretch` factor $S \in \lbrack 0.5, 2.0 \rbrack$ then scale intervals cleanly around the anchored fundamental ($r_0 = 1$):

```math
r_k^{\mathrm{eff}} = \max\!\left(0.25, \; 1 + \Bigl(r_k(w)\sqrt{1 + B k^2} - 1\Bigr) S\right)
```

---

## 4. Part B — Spectral Sculptor & Vowel Formants

`SpectralFilters` evaluates directly on the `64`-partial stereo amplitude arrays at `16`-sample sub-block control rate in four stages: (1) Odd/Even harmonic tilt (`odd_even_tilt`), (2) spectral filter transfer gain $H(f_k)$, (3) user-drawn 64-bar mask (`partialMask`), and (4) 3-tap energy-preserving adjacent-partial blur (`spectral_blur`).

### 4.1 Spectral Transfer Modes

#### LP24 & LP96 Brickwall
4th-order ($24\text{ dB/oct}$) and 16th-order ($96\text{ dB/oct}$) Butterworth magnitude envelopes summed with a log-frequency Gaussian resonance bell centered on $f_c$:

```math
H_{\mathrm{LP}}(f) = \frac{1}{\sqrt{1 + (f / f_c)^{2N}}} + \bigl(2.4 R^2 + 0.35 R\bigr)\exp\!\left(-\frac{1}{2}\left(\frac{\log_2(f / f_c)}{\sigma(R)}\right)^2\right)
```

where $N = 4$ for `LP24`, $N = 16$ for `LP96Brick`, $R \in \lbrack 0, 1 \rbrack$ is `spec_resonance`, and $\sigma(R) = 0.42 - 0.28 R$ octaves.

#### 3-Peak Talking Vowel Formant Sculptor
Geodesically log-interpolates center frequencies and bandwidths $(F_i, B_i)$ across 8 calibrated formant presets (`A`, `E`, `I`, `O`, `U`, `YOI`, `WUB`, `MONSTER`), shifted by `formant_shift` ($\Delta s \in \lbrack -12, +12 \rbrack$ semitones, scaling frequencies by $2^{\Delta s / 12}$ and bandwidths by $2^{\Delta s / 24}$):

| Index | Vowel / Growl | F1 (Hz) | F2 (Hz) | F3 (Hz) | Bandwidths B1 / B2 / B3 (Hz) | Peak Gains |
| :---: | :--- | :---: | :---: | :---: | :---: | :---: |
| 0 | `A` ("ah") | 730 | 1090 | 2440 | 85 / 115 / 175 | 1.00 / 0.85 / 0.55 |
| 1 | `E` ("eh") | 530 | 1840 | 2480 | 75 / 125 / 185 | 1.00 / 0.90 / 0.65 |
| 2 | `I` ("ee") | 270 | 2290 | 3010 | 60 / 135 / 200 | 1.00 / 0.88 / 0.72 |
| 3 | `O` ("oh") | 570 | 840 | 2410 | 75 / 95 / 170 | 1.00 / 0.82 / 0.48 |
| 4 | `U` ("oo") | 300 | 870 | 2240 | 60 / 95 / 160 | 1.00 / 0.76 / 0.42 |
| 5 | `YOI` (Talking Growl) | 420 | 1650 | 2950 | 55 / 105 / 165 | 1.05 / 1.15 / 0.90 |
| 6 | `WUB` (Chest Sub) | 210 | 620 | 1850 | 52 / 85 / 145 | 1.15 / 0.95 / 0.52 |
| 7 | `MONSTER` (Neuro) | 340 | 1220 | 3450 | 50 / 95 / 185 | 1.10 / 1.22 / 1.05 |

#### Spectral Comb & Phaser
Modulates partial amplitudes periodically in linear (`Comb`) or logarithmic (`Phaser`) frequency space to carve deep moving neuro cancellation notches directly inside the additive bank.

---

## 5. Background C++ Sample-to-Additive Analyzer

`SampleAnalyzer` (driven asynchronously on a worker `juce::Thread` by `AsyncSampleLoader`) decodes WAV, AIFF, FLAC, OGG, and MP3 files via `juce::AudioFormatManager` into an immutable `SpectralSampleData` struct through a 6-stage pipeline:

#### Stage 1: Conditioning
Stereo 20 Hz high-pass DC removal, automatic leading-silence trim (`> -48 dBFS`), and peak normalization.

#### Stage 2: Spectral-Flux Onset & Raised-Cosine Transient Split
Computes frame-wise positive spectral flux to pinpoint attack onset, extracting the initial `5–60 ms` (up to `4096` samples) into stereo `transientL`/`transientR` with a raised-cosine crossfade tail while isolating the tonal body for resynthesis.

#### Stage 3: FFT-Accelerated YIN Pitch Tracking
Evaluates the cumulative mean normalized difference function across `64` evenly spaced frames:

```math
d'_t(\tau) = \begin{cases} 1 & \tau = 0 \\ \dfrac{d_t(\tau)}{\frac{1}{\tau}\sum_{j=1}^{\tau} d_t(j)} & \tau > 0 \end{cases}
```

yielding the median fundamental `detectedF0Hz` and a smooth 64-point pitch contour `pitchCurveSemi` clamped to $\lbrack -24, +24 \rbrack$ semitones.

#### Stage 4: Stereo RMS Envelope Extraction
Extracts a normalized 64-point amplitude contour `ampCurve` in $\lbrack 0, 1 \rbrack$.

#### Stage 5: 64-Frame Stereo 4096-pt 4-Term Blackman-Harris FFT
Analyzes both L and R channels with log-magnitude parabolic sub-bin peak interpolation:

```math
\delta = \frac{1}{2} \frac{\alpha - \gamma}{\alpha - 2\beta + \gamma}, \qquad \hat{f} = (m + \delta)\frac{f_s}{N_{\mathrm{fft}}}
```

- **Harmonic Mode**: Tracks peaks around $k \cdot f_0(t)$ for $k = 1 \dots 64$ on both channels, preserving true stereo partial balance.
- **Modal Mode**: Selects the top `64` spectral peaks separated by at least `18 Hz`, stores exact inharmonic `freqRatio`, and performs multi-slice ordinary least squares (OLS) log-amplitude regression to compute per-partial physical damping rates `modalDecayRates`.

#### Stage 6: Wait-Free Publishing
Publishes the completed `SpectralSampleData` into `LockFreeSampleSlot` (Slot A or Slot B) so `BassEngine` and `PercEngine` switch seamlessly on the next block with zero mutex waits.

---

## 6. Modulation Hub — Double-Precision Wobble MSEGs & RK4 Lorenz

### 6.1 Double-Precision Tempo-Synced & 1-Shot MSEG (`WobbleMseg`)

Each of the two MSEG engines maintains an IEEE-754 64-bit `double` phase accumulator $\phi \in \lbrack 0, 1 \rbrack$ advancing by:

```math
\Delta\phi = \frac{f_{\mathrm{cyc}}}{f_s}, \qquad f_{\mathrm{cyc}} = \begin{cases} f_{\mathrm{free}} & \text{Free Hz mode} \\ \dfrac{\mathrm{BPM}}{60} \, C(\mathrm{div}) & \text{Tempo-synced mode} \end{cases}
```

where $C(\mathrm{div})$ spans `4/1` (`0.0625` cycles/beat) through `1/64` (`16.0` cycles/beat), achieving empirically measured phase drift $< 10^{-11}$ cycles over `384,000` samples at `96 kHz`.

#### Phase-Continuous Live Rate Switching
When changing rate divisions mid-bar under DAW host PPQ lock, `WobbleMseg` updates a double-precision phase offset $\phi_{\mathrm{off}} = \mathrm{frac}(\phi - P_{\mathrm{host}} \, C_{\mathrm{new}})$ so instantaneous phase stays $C^0$ continuous without clicks, resetting cleanly to the beat grid on transport start or loop wrap.

#### Dual Mode (Looping LFO / 1-Shot Envelope)
When `oneShot == true`, `trigger()` resets $\phi = 0$ and clamps at $\phi = 1$, holding the final node's amplitude for sharp tech-house plucks and dub stabs.

#### Tension Curve Shaping
Between consecutive sorted nodes with tension $c \in \lbrack -1, +1 \rbrack$:

```math
y(u) = y_i + (y_{i+1} - y_i) \, \frac{1 - e^{-5 c u}}{1 - e^{-5 c}}, \qquad u = \frac{t - t_i}{t_{i+1} - t_i}
```

reducing analytically to linear interpolation $y_i + (y_{i+1} - y_i)u$ as $\lvert c \rvert \to 0$.

### 6.2 3D Double-Precision RK4 Chaotic Attractor (`LorenzAttractor`)

Integrates the coupled Lorenz differential equations in double precision via classical 4th-order Runge-Kutta:

```math
\frac{dx}{dt} = \sigma(y - x), \qquad \frac{dy}{dt} = x(\rho - z) - y, \qquad \frac{dz}{dt} = xy - \beta z
```

with $\sigma = 10$, $\beta = 8/3$, and $\rho = 16 + 26 \, \text{chaos} \in \lbrack 16, 42 \rbrack$. Step sizing is sample-rate invariant:

```math
h = \mathrm{clamp}\!\left(\frac{10 \, r}{f_s}, \; 10^{-9}, \; 0.015\right)
```

guaranteeing RK4 stability up to $\rho = 42$, backed by a radius blowup guard ($x^2 + y^2 + z^2 > 14400 \implies$ canonical re-seed) and rho-scaled normalized outputs $(x_{\mathrm{norm}}, y_{\mathrm{norm}} \in \lbrack -1, 1 \rbrack, \; z_{\mathrm{norm}} \in \lbrack 0, 1 \rbrack)$.

---

## 7. Part A — Unified 4-Lane Micro-Percussion & Polymetric Sequencer

### 7.1 Unified 16-Partial Percussive Voice (`PercEngine`)

All four lanes (`KICK`, `SNARE/RIM`, `HAT/METAL`, `FOLEY/MODAL`) share the same 2-voice-per-lane (`8` total voices) open-ended `PercSynthVoice` primitive:

1. **16-Partial Harmonic-to-Modal Additive Body**: Geodesically warps integer harmonics into self-contained `Membrane` (Bessel circular drumhead roots), `Chladni`, `StiffBeam`, `MetalHat`, or extracted `SampleModal` tables with frequency-dependent material damping and Nyquist smoothstep guards.
2. **Fast Exponential Pitch-Drop Curve**: Instantaneous fundamental $f_0(t) = f_{\mathrm{base}} \, 2^{D \exp(-t / \tau) / 12}$ with depth $D \in \lbrack 0, 48 \rbrack$ semitones and sweep $\tau \in \lbrack 4, 200 \rbrack\text{ ms}$.
3. **Composable 3-Layer Exciter**:
   - **Hunt-Crossley Non-Linear Impact**: Sub-stepped symplectic Verlet collision pulse $F = \max(0, k_c x^\alpha + \lambda x^\alpha \dot{x})$.
   - **Stereo Filtered Noise / 4-Tap Clap Burst**: Uncorrelated stereo `FastPRNG` noise through stereo TPT SVFs with optional 4 micro-spaced impulses (`0`, `8.8`, `18.6`, `29.5 ms` with per-hit jitter) for snappy claps and layered snares.
   - **Sample Slot A/B Transient Playback**: Pitch-shifted linear resampling of `transientL`/`transientR` crossfaded by per-step `morphLock` or global `morph_ab`.
4. **Per-Voice Tone Filter & Bus Finishing**: Stereo TPT SVF (LP/BP/HP morph), soft saturation, click-free `0.6 ms` voice-steal residual decay, parallel transient-smash asymmetric bus saturation (`perc_grime_drive`), and a 180 Hz high-passed 4-tap Householder stereo room slap (`perc_room_mix`, prime delays `9.31`, `13.73`, `18.17`, `23.93 ms`). Lane 0 simultaneously emits a bounded $\lbrack 0, 1 \rbrack$ `kickEnvOut` signal to drive Bass Sidechain Ducking.

### 7.2 Sample-Accurate Polymetric Sequencer (`GrooveSequencer`)

Evaluates continuous 16th-note step time across each audio block interval (from internal master clock or DAW `hostPpq` $\times 4$). For global step $n \ge 0$ on lane $L$ with independent length $M \in \lbrack 1, 16 \rbrack$, pattern index is $n \bmod M$ and exact fire time is:

```math
t_{\mathrm{fire}}(n) = n + \mathbb{I}(n \bmod 2 = 1)\,\frac{2}{3} S_{\mathrm{swing}} + \mu_n
```

with MPC swing in `0..0.75` (delaying odd 16th steps up to `0.50` steps = 75% groove) and per-step micro-timing $\mu_n \in \lbrack -0.25, +0.25 \rbrack$ steps. Searching candidate integers over a padded step window around the block interval guarantees sample-accurate scheduling even for negative pre-grid nudges, zero double triggers, exact Bjorklund Euclidean fills on stack buffers, and 1-to-1 balanced `BassNoteOn` / `BassNoteOff` events (including sustained ties, legato slides, and per-step `wobbleRateLock`).

---

## 8. Part B & Master — Grime FX, OTT Smash, Space & True-Peak Limiter

### 8.1 6-Mode ZDF Wasp/SVF Resonant Filter (`ZdfWaspFilter`)

Uses double-precision trapezoidal topology-preserving (TPT) state-variable integrators with `16`-sample sub-block coefficient interpolation (`LP12`, `LP24Fat` with inter-stage 4069UB CMOS $\tanh(1.35 x)/1.35$ saturation, `LpNotch`, `DoubleNotch` split at $f_c / \sqrt{2}, f_c \sqrt{2}$, `BP24`, `HP24`).

### 8.2 Phase-Coherent 110 Hz LR4 Sub-Bypass & 4x Kaiser Grime Shaper

When `grime_sub_bypass` is active, a 4th-order Linkwitz-Riley crossover at `110 Hz` (cascaded 2nd-order Butterworth LP + HP) splits Part B into a clean mono-summed sub path (`< 110 Hz`) and a stereo top path (`>= 110 Hz`).

The top path enters `OversampledGrimeShaper4x`, using a **65-tap Kaiser-windowed FIR** ($\beta = 8.5$, cutoff $f_c = 0.1125\text{ cycles per 4x sample} = 0.45 f_s$) structured as a 4-branch unity-DC polyphase upsampler and 65-tap anti-aliasing downsampler:

```math
h[n] = \frac{\sin\!\bigl(2\pi \cdot 0.1125 (n - 32)\bigr)}{\pi (n - 32)} \, \frac{I_0\!\left(\beta \sqrt{1 - \left(\frac{n - 32}{32}\right)^2}\right)}{I_0(\beta)}, \qquad n \in \lbrace 0, \dots, 64 \rbrace
```

Evaluating the downsampler immediately after polyphase branch $p = 0$ yields an exact integer base-rate latency of **16.0 samples** (`8` up + `8` down), allowing the bypassed mono sub path to be delayed by an exact 16-sample `FixedDelayLine<32>` for flat phase-coherent recombination (`0.042 dB` measured crossover flatness). Five waveshaping modes operate inside the 4x domain (`TubeAsym`, `Wavefold`, `HardScream`, `OctaveFuzz`) plus sample-rate-normalized `BitSrr` and a 1-pole `grime_tone` tilt.

### 8.3 3-Band OTT Multiband Smash (`MultibandOttSmash`)

Splits stereo bass into Low (`< 120 Hz`), Mid (`120 Hz – 2.5 kHz`), and High (`> 2.5 kHz`) via cascaded LR4 crossovers plus a matched 2nd-order Butterworth all-pass filter on the Low band to keep phase alignment exact when blending wet/dry via `ott_smash`. Each band tracks stereo RMS power (`6 ms` attack, `65 ms` release) and applies simultaneous `6:1` downward compression above threshold (`-16 / -17 / -18 dBFS`) and upward lift (`+14 dB` max, smoothstep-gated below `-60 dBFS`) below upward threshold (`-30 / -32 / -34 dBFS`).

### 8.4 Multi-Mode Stereo Space (`MultiModeStereoSpace`)

High-passes sends at `120 Hz` to preserve mono sub integrity across three modes sharing `chorus_mix` ("Space Mix"):

#### `DimensionChorus`
3-phase `0.65 Hz` LFO BBD lines with NE570 compander pre/de-emphasis, `9.5 kHz` Butterworth reconstruction filters, and mono-cancellation-immune SDD-320 matrix:

```math
L_{\mathrm{wet}} = 0.5\,(t_1 - 0.5\,t_2 + 0.5\,t_3), \qquad R_{\mathrm{wet}} = 0.5\,(-0.5\,t_1 + t_2 + 0.5\,t_3)
```

#### `DubEchoSync`
Tempo-synced ping-pong tape dub echo (dotted-8th `0.75` beat L ↔ 8th `0.50` beat R) with Hermite fractional delay interpolation, `220 Hz–3.8 kHz` band-limited feedback, and soft tape saturation (`0.48` feedback).

#### `MetallicSlap`
4-tap orthogonal Hadamard diffuse slapback room (`11.3`, `17.9`, `23.7`, `31.1 ms`, `6.5 kHz` damping).

### 8.5 Kick Sidechain Ducker & 4-Point Hermite True-Peak Limiter

#### Kick → Bass Ducker
Tracks `kickEnvOut` (`2 ms` attack, `140 ms` release) and scales Bass gain by $1 - 0.92 \, E_{\mathrm{duck}} \, A_{\mathrm{duck}}$.

#### Master Bus & True-Peak Limiter
Sums Bass + Perc, applies `20 ms` smoothed `master_trim_db`, removes sub-sonic offset with a `15 Hz` DC blocker, and monitors inter-sample peaks at fractional offsets $\mu \in \lbrace 0.25, 0.50, 0.75 \rbrace$ using 4-point 3rd-order Hermite interpolation (`interpolateHermite4P3O`). Instant attack and `45 ms` release feed a C1 Hermite soft-knee ceiling between knee $K = 0.72$ (`-2.85 dBFS`) and brickwall ceiling $C = 0.988$ (`-0.105 dBFS`):

```math
y = \mathrm{sgn}(x) \Bigl(K + (C - K) \, u \bigl(1 + u(1 - u)\bigr)\Bigr), \qquad u = \frac{\lvert x \rvert - K}{C - K} \in \lbrack 0, 1 \rbrack
```

---

## 9. Complete 88-Parameter APVTS Reference

All 88 parameters are defined canonically in `source/plugin/Parameters.h` and mirrored 1:1 in `Hx64Parameters` and the Neo-Braun WebView2 / Native UI.

### Deck 00 — Global / Groove Clock (9 Parameters)

| # | APVTS ID | Display Name | Type | Range / Choices | Default | Unit |
| :---: | :--- | :--- | :--- | :--- | :---: | :---: |
| 1 | `power_state` | Power State | Bool | `Off` / `On` | `On` | — |
| 2 | `master_bpm` | Master BPM | Float | `60.0` to `200.0` | `140.0` | BPM |
| 3 | `master_swing` | Master Swing | Float | `0.0` to `0.75` (`0–75%`) | `0.0` | % |
| 4 | `seq_playing` | Sequencer Play | Bool | `Off` / `On` | `Off` | — |
| 5 | `scale_type` | Scale Type | Choice | `Chromatic`, `Minor`, `Phrygian`, `Dorian`, `Harmonic Minor`, `Minor Pentatonic`, `Major`, `Lydian`, `Whole Tone`, `Diminished` | `Minor` (`1`) | — |
| 6 | `root_note` | Root Note | Choice | `C`, `C#`, `D`, `D#`, `E`, `F`, `F#`, `G`, `G#`, `A`, `A#`, `B` | `C` (`0`) | — |
| 7 | `kick_duck_amount` | Kick Duck Amount | Float | `0.0` to `1.0` | `0.35` | % |
| 8 | `master_trim_db` | Master Trim | Float | `-24.0` to `+12.0` | `0.0` | dB |
| 9 | `limiter_enable` | True-Peak Limiter | Bool | `Off` / `On` | `On` | — |

### Deck 01 — Performance Macros (4 Parameters)

| # | APVTS ID | Display Name | Type | Range | Default | Unit |
| :---: | :--- | :--- | :--- | :--- | :---: | :---: |
| 10 | `macro_wobble` | Macro Wobble | Float | `0.0` to `1.0` | `0.50` | % |
| 11 | `macro_grime` | Macro Grime | Float | `0.0` to `1.0` | `0.30` | % |
| 12 | `macro_formant` | Macro Formant | Float | `0.0` to `1.0` | `0.25` | % |
| 13 | `macro_modal` | Macro Modal | Float | `0.0` to `1.0` | `0.15` | % |

### Deck 02 — Part B: 64-Partial Additive & Modal Core (21 Parameters)

| # | APVTS ID | Display Name | Type | Range / Choices | Default | Unit |
| :---: | :--- | :--- | :--- | :--- | :---: | :---: |
| 14 | `bass_level` | Bass Level | Float | `0.0` to `1.0` | `0.80` | % |
| 15 | `bass_voice_mode` | Voice Mode | Choice | `Mono Legato`, `Poly 8` | `Mono Legato` (`0`) | — |
| 16 | `bass_chord_mode` | Bass Chord Mode | Choice | `Single`, `Octave`, `Power 5th`, `Minor 7th`, `Minor 9th` | `Single` (`0`) | — |
| 17 | `bass_glide_ms` | Legato Glide | Float | `0.0` to `500.0` | `25.0` | ms |
| 18 | `base_spectrum` | Base Spectrum | Choice | `Saw`, `Square`, `Reese`, `Pulse`, `FM Bell`, `Sample A`, `Morph A-B` | `Saw` (`0`) | — |
| 19 | `sub_lock_enable` | Mono Sub Lock | Bool | `Off` / `On` | `On` | — |
| 20 | `sub_level` | Sub Level | Float | `0.0` to `1.0` | `0.70` | % |
| 21 | `sub_octave` | Sub Octave | Choice | `0 Oct`, `-1 Oct` | `0 Oct` (`0`) | — |
| 22 | `frame_position` | Frame Position | Float | `0.0` to `1.0` | `0.0` | % |
| 23 | `frame_speed` | Frame Speed | Float | `0.0` to `4.0` | `1.0` | x |
| 24 | `morph_ab` | Morph A/B | Float | `0.0` to `1.0` | `0.0` | % |
| 25 | `pitch_curve_amt` | Pitch Curve Amt | Float | `0.0` to `1.0` | `0.50` | % |
| 26 | `amp_curve_amt` | Amp Curve Amt | Float | `0.0` to `1.0` | `0.50` | % |
| 27 | `transient_mix` | Transient Mix | Float | `0.0` to `1.0` | `0.35` | % |
| 28 | `modal_warp` | Modal Warp | Float | `0.0` to `1.0` | `0.0` | % |
| 29 | `manifold_type` | Modal Manifold | Choice | `Chladni Plate`, `Stiff Beam`, `Vocal Tract`, `Poincare Horn`, `Diffuse Plate`, `Sample Modal` | `Chladni Plate` (`0`) | — |
| 30 | `harmonic_stretch` | Harmonic Stretch | Float | `0.5` to `2.0` | `1.0` | x |
| 31 | `odd_even_tilt` | Odd / Even Tilt | Float | `-1.0` to `+1.0` | `0.0` | — |
| 32 | `stereo_spread_mode` | Stereo Spread Mode | Choice | `Mono`, `Golden Angle`, `Odd / Even`, `Reese Detune` | `Golden Angle` (`1`) | — |
| 33 | `stereo_width` | Stereo Width | Float | `0.0` to `1.0` | `0.65` | % |
| 34 | `partial_detune` | Partial Detune | Float | `0.0` to `1.0` | `0.15` | % |

### Deck 03 — Part B: Spectral Sculptor (8 Parameters)

| # | APVTS ID | Display Name | Type | Range / Choices | Default | Unit |
| :---: | :--- | :--- | :--- | :--- | :---: | :---: |
| 35 | `spec_filter_mode` | Spectral Filter | Choice | `LP24`, `LP96 Brick`, `BandPass`, `Vowel Formant`, `Comb`, `Phaser` | `LP24` (`0`) | — |
| 36 | `spec_cutoff` | Spectral Cutoff | Float | `20.0` to `20000.0` | `1600.0` | Hz |
| 37 | `spec_resonance` | Spectral Resonance | Float | `0.0` to `1.0` | `0.30` | % |
| 38 | `formant_vowel` | Formant Vowel | Float | `0.0` to `1.0` | `0.0` | % |
| 39 | `formant_shift` | Formant Shift | Float | `-12.0` to `+12.0` | `0.0` | st |
| 40 | `spectral_fm_depth` | Spectral FM Depth | Float | `0.0` to `1.0` | `0.0` | % |
| 41 | `spectral_fm_ratio` | Spectral FM Ratio | Choice | `0.5x`, `1.0x`, `1.5x`, `2.0x`, `3.0x`, `4.0x`, `Phi`, `2.72x` | `2.0x` (`3`) | — |
| 42 | `spectral_blur` | Spectral Blur | Float | `0.0` to `1.0` | `0.0` | % |

### Deck 04 — Modulation & Wobble Hub (17 Parameters)

| # | APVTS ID | Display Name | Type | Range / Choices | Default | Unit |
| :---: | :--- | :--- | :--- | :--- | :---: | :---: |
| 43 | `wobble1_shape` | Wobble 1 Shape | Choice | `Sine Wub`, `Sharkfin`, `Saw Drop`, `Triplet Wob`, `Riddim Chop`, `Neuro Swell`, `Stutter`, `Pluck` | `Sine Wub` (`0`) | — |
| 44 | `wobble1_rate_div` | Wobble 1 Rate | Choice | `4/1`, `2/1`, `1/1`, `1/2`, `1/2T`, `1/4`, `1/4D`, `1/4T`, `1/8`, `1/8D`, `1/8T`, `1/16`, `1/16T`, `1/32`, `1/64`, `Free` | `1/8` (`8`) | — |
| 45 | `wobble1_free_hz` | Wobble 1 Free Hz | Float | `0.05` to `30.0` | `2.0` | Hz |
| 46 | `wobble1_depth` | Wobble 1 Depth | Float | `0.0` to `1.0` | `0.60` | % |
| 47 | `wobble1_dest` | Wobble 1 Dest | Choice | `Spec Cutoff`, `Formant Vowel`, `Morph A-B`, `Frame Pos`, `Spectral FM`, `ZDF Cutoff`, `Modal Warp`, `Bass Level` | `Spec Cutoff` (`0`) | — |
| 48 | `wobble2_shape` | Wobble 2 Shape | Choice | Same 8 Wobble Shapes | `Sharkfin` (`1`) | — |
| 49 | `wobble2_rate_div` | Wobble 2 Rate | Choice | Same 16 Rate Divisions | `1/4` (`5`) | — |
| 50 | `wobble2_depth` | Wobble 2 Depth | Float | `0.0` to `1.0` | `0.25` | % |
| 51 | `wobble2_dest` | Wobble 2 Dest | Choice | Same 8 Wobble Destinations | `Formant Vowel` (`1`) | — |
| 52 | `lorenz_rate` | Lorenz Rate | Float | `0.01` to `10.0` | `0.60` | Hz |
| 53 | `lorenz_chaos` | Lorenz Chaos | Float | `0.0` to `1.0` | `0.50` | % |
| 54 | `lorenz_depth` | Lorenz Depth | Float | `0.0` to `1.0` | `0.20` | % |
| 55 | `lorenz_dest` | Lorenz Dest | Choice | `Morph + Frame`, `Formant + Shift`, `Modal + Detune`, `Spec FM + Blur`, `Cutoff + Res` | `Morph + Frame` (`0`) | — |
| 56 | `bass_attack` | Bass Attack | Float | `0.001` to `2.0` | `0.005` | s |
| 57 | `bass_decay` | Bass Decay | Float | `0.01` to `4.0` | `0.35` | s |
| 58 | `bass_sustain` | Bass Sustain | Float | `0.0` to `1.0` | `0.85` | % |
| 59 | `bass_release` | Bass Release | Float | `0.005` to `4.0` | `0.12` | s |

### Deck 05 — Part B: Grime, Space & Dynamics Chain (10 Parameters)

| # | APVTS ID | Display Name | Type | Range / Choices | Default | Unit |
| :---: | :--- | :--- | :--- | :--- | :---: | :---: |
| 60 | `zdf_filter_mode` | ZDF Filter Mode | Choice | `LP12`, `LP24 Fat`, `LP + Notch`, `Double Notch`, `BP24`, `HP24` | `LP24 Fat` (`1`) | — |
| 61 | `zdf_cutoff` | ZDF Cutoff | Float | `20.0` to `20000.0` | `12000.0` | Hz |
| 62 | `zdf_resonance` | ZDF Resonance | Float | `0.0` to `1.0` | `0.20` | % |
| 63 | `grime_mode` | Grime Shaper Mode | Choice | `Tube Asym`, `Wavefold`, `Hard Scream`, `Octave Fuzz`, `Bit + SRR` | `Tube Asym` (`0`) | — |
| 64 | `grime_drive` | Grime Drive | Float | `0.0` to `1.0` | `0.25` | % |
| 65 | `grime_tone` | Grime Tone | Float | `0.0` to `1.0` | `0.55` | % |
| 66 | `grime_sub_bypass` | Sub Crossover Lock | Bool | `Off` / `On` | `On` | — |
| 67 | `ott_smash` | OTT Multiband Smash | Float | `0.0` to `1.0` | `0.30` | % |
| 68 | `space_mode` | Space Mode | Choice | `Dimension Chorus`, `Dub Echo (Sync)`, `Metallic Slap` | `Dimension Chorus` (`0`) | — |
| 69 | `chorus_mix` | Space Mix | Float | `0.0` to `1.0` | `0.20` | % |

### Deck 06 — Part A: Micro-Percussion Engine (19 Parameters)

| # | APVTS ID | Display Name | Type | Range | Default | Unit |
| :---: | :--- | :--- | :--- | :--- | :---: | :---: |
| 70 | `perc_master_level` | Perc Master Level | Float | `0.0` to `1.0` | `0.80` | % |
| 71 | `perc_grime_drive` | Perc Grime Drive | Float | `0.0` to `1.0` | `0.20` | % |
| 72 | `perc_room_mix` | Perc Room Mix | Float | `0.0` to `1.0` | `0.15` | % |
| 73 | `kick_pitch` | Kick Pitch | Float | `30.0` to `120.0` | `50.0` | Hz |
| 74 | `kick_decay` | Kick Decay | Float | `0.05` to `1.5` | `0.32` | s |
| 75 | `kick_punch` | Kick Punch | Float | `0.0` to `1.0` | `0.70` | % |
| 76 | `kick_level` | Kick Level | Float | `0.0` to `1.0` | `0.90` | % |
| 77 | `snare_pitch` | Snare Pitch | Float | `100.0` to `600.0` | `210.0` | Hz |
| 78 | `snare_decay` | Snare Decay | Float | `0.02` to `0.8` | `0.18` | s |
| 79 | `snare_snap` | Snare Snap | Float | `0.0` to `1.0` | `0.65` | % |
| 80 | `snare_level` | Snare Level | Float | `0.0` to `1.0` | `0.80` | % |
| 81 | `hat_pitch` | Hat Pitch | Float | `2000.0` to `14000.0` | `7500.0` | Hz |
| 82 | `hat_decay` | Hat Decay | Float | `0.005` to `0.5` | `0.06` | s |
| 83 | `hat_metal` | Hat Metal | Float | `0.0` to `1.0` | `0.60` | % |
| 84 | `hat_level` | Hat Level | Float | `0.0` to `1.0` | `0.65` | % |
| 85 | `foley_pitch` | Foley Pitch | Float | `80.0` to `4000.0` | `520.0` | Hz |
| 86 | `foley_decay` | Foley Decay | Float | `0.01` to `1.5` | `0.22` | s |
| 87 | `foley_modal` | Foley Modal Warp | Float | `0.0` to `1.0` | `0.50` | % |
| 88 | `foley_level` | Foley Level | Float | `0.0` to `1.0` | `0.70` | % |
