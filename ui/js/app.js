/**
 * @file app.js
 * @brief BRAUN HX-64 · Neo-Braun Electronic Lab Master Frontend Controller & JUCE WebView2 Bridge.
 * Zero Web Audio synthesis logic — C++20 (`hx64_dsp_core`) is the single source of truth.
 * Binds all 88 canonical APVTS parameters (86 core + 2 general-primitive upgrades:
 * `bass_chord_mode`, `space_mode`), all 14 outgoing JUCE IPC events, all 7 incoming JUCE events,
 * and renders crisp interactive preview telemetry when opened standalone in a regular browser.
 */

import { HxKnob } from './knob.js';
import { SpectralCanvas } from './spectral-canvas.js';
import { MsegEditor } from './mseg-editor.js';
import { GrooveSequencer, formatMidiNote } from './groove-sequencer.js';
import { SampleLab } from './sample-lab.js';

const VOWEL_LABELS = ['A', 'E', 'I', 'O', 'U', 'YOI', 'WUB', 'MNST'];
const FOLEY_ARCHETYPES = ['WOOD', 'CRACK', 'DROP', 'GLASS', 'METAL'];

function formatSeconds(sec) {
  if (sec < 1.0) return `${Math.round(sec * 1000)}m`;
  return `${sec.toFixed(2)}s`;
}

function formatVowel(norm) {
  const idx = Math.max(0, Math.min(VOWEL_LABELS.length - 1, Math.round(norm * (VOWEL_LABELS.length - 1))));
  return VOWEL_LABELS[idx];
}

function getFoleyZoneIndex(val) {
  const v = Number(val) || 0;
  if (v < 0.20) return 0;
  if (v < 0.42) return 1;
  if (v < 0.64) return 2;
  if (v < 0.84) return 3;
  return 4;
}

function formatFoleyCharacter(val) {
  return FOLEY_ARCHETYPES[getFoleyZoneIndex(val)];
}

// ============================================================================
// Exact 88 APVTS Parameter Specifications (1:1 Parity with source/plugin/Parameters.h)
// ============================================================================
export const PARAM_SPECS = {
  // Deck 00: Global / Groove Clock (9)
  power_state:      { deck: 0, type: 'bool',   min: 0, max: 1, def: 1 },
  master_bpm:       { deck: 0, type: 'bpm',    min: 60, max: 200, def: 140, unit: 'BPM' },
  master_swing:     { deck: 0, type: 'range',  min: 0, max: 0.75, def: 0.0, unit: '%' },
  seq_playing:      { deck: 0, type: 'bool',   min: 0, max: 1, def: 0 },
  scale_type:       { deck: 0, type: 'select', min: 0, max: 9, def: 1 },
  root_note:        { deck: 0, type: 'select', min: 0, max: 11, def: 0 },
  kick_duck_amount: { deck: 0, type: 'knob',   min: 0, max: 1, def: 0.35, label: 'DUCK', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--amber)', modColor: 'var(--orange)' },
  master_trim_db:   { deck: 0, type: 'knob',   min: -24, max: 12, def: 0.0, label: 'MASTER', unit: 'dB', step: 0.5, precision: 1, bipolar: true, size: 'standard', accentColor: 'var(--text-primary)' },
  limiter_enable:   { deck: 0, type: 'bool',   min: 0, max: 1, def: 1 },

  // Deck 01: Performance Macros (4)
  macro_wobble:     { deck: 1, type: 'knob', min: 0, max: 1, def: 0.50, label: 'MOTION',  sublabel: '1/8 · FILTER', unit: '%', isPercent: true, size: 'macro', accentColor: 'var(--orange)',  modColor: 'var(--emerald)' },
  macro_grime:      { deck: 1, type: 'knob', min: 0, max: 1, def: 0.30, label: 'GRIME',   sublabel: 'AUTO-GAIN',    unit: '%', isPercent: true, size: 'macro', accentColor: 'var(--amber)',   modColor: 'var(--orange)' },
  macro_formant:    { deck: 1, type: 'knob', min: 0, max: 1, def: 0.25, label: 'FORMANT', sublabel: 'VOWEL · TONE', unit: '%', isPercent: true, size: 'macro', accentColor: 'var(--emerald)', modColor: 'var(--amber)' },
  macro_modal:      { deck: 1, type: 'knob', min: 0, max: 1, def: 0.15, label: 'MODAL',   sublabel: 'BODY · CHAOS', unit: '%', isPercent: true, size: 'macro', accentColor: 'var(--cyan)',    modColor: 'var(--emerald)' },

  // Deck 02: Part B — 64-Partial Additive & Modal Core (21: 20 + bass_chord_mode)
  bass_level:         { deck: 2, type: 'knob',   min: 0, max: 1, def: 0.80, label: 'BASS LVL', unit: '%', isPercent: true, size: 'standard' },
  bass_voice_mode:    { deck: 2, type: 'seg',    min: 0, max: 1, def: 0 },
  bass_chord_mode:    { deck: 2, type: 'select', min: 0, max: 4, def: 0 },
  bass_glide_ms:      { deck: 2, type: 'knob',   min: 0, max: 500, def: 25, label: 'GLIDE', unit: 'ms', step: 1, precision: 0, size: 'standard' },
  base_spectrum:      { deck: 2, type: 'select', min: 0, max: 6, def: 0 },
  sub_lock_enable:    { deck: 2, type: 'bool',   min: 0, max: 1, def: 1 },
  sub_level:          { deck: 2, type: 'knob',   min: 0, max: 1, def: 0.70, label: 'SUB LVL', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--emerald)' },
  sub_octave:         { deck: 2, type: 'seg',    min: 0, max: 1, def: 0 },
  frame_position:     { deck: 2, type: 'knob',   min: 0, max: 1, def: 0.0,  label: 'FRAME', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--emerald)' },
  frame_speed:        { deck: 2, type: 'knob',   min: 0, max: 4, def: 1.0,  label: 'SPEED', unit: 'x', step: 0.05, precision: 2, size: 'standard' },
  morph_ab:           { deck: 2, type: 'knob',   min: 0, max: 1, def: 0.0,  label: 'MORPH A/B', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--orange)' },
  pitch_curve_amt:    { deck: 2, type: 'knob',   min: 0, max: 1, def: 0.50, label: 'PITCH CRV', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--amber)' },
  amp_curve_amt:      { deck: 2, type: 'knob',   min: 0, max: 1, def: 0.50, label: 'AMP CRV', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--emerald)' },
  transient_mix:      { deck: 2, type: 'knob',   min: 0, max: 1, def: 0.35, label: 'TRANSIENT', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--amber)' },
  modal_warp:         { deck: 2, type: 'knob',   min: 0, max: 1, def: 0.0,  label: 'MODAL WRP', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--cyan)' },
  manifold_type:      { deck: 2, type: 'select', min: 0, max: 5, def: 0 },
  harmonic_stretch:   { deck: 2, type: 'knob',   min: 0.5, max: 2.0, def: 1.0, label: 'STRETCH', unit: 'x', step: 0.01, precision: 2, size: 'standard' },
  odd_even_tilt:      { deck: 2, type: 'knob',   min: -1, max: 1, def: 0.0, label: 'ODD/EVEN', unit: '', step: 0.02, precision: 2, bipolar: true, size: 'standard' },
  stereo_spread_mode: { deck: 2, type: 'select', min: 0, max: 3, def: 1 },
  stereo_width:       { deck: 2, type: 'knob',   min: 0, max: 1, def: 0.65, label: 'WIDTH', unit: '%', isPercent: true, size: 'standard' },
  partial_detune:     { deck: 2, type: 'knob',   min: 0, max: 1, def: 0.15, label: 'DETUNE', unit: '%', isPercent: true, size: 'standard' },

  // Deck 03: Part B — Spectral Sculptor (8)
  spec_filter_mode:   { deck: 3, type: 'select', min: 0, max: 5, def: 0 },
  spec_cutoff:        { deck: 3, type: 'knob',   min: 20, max: 20000, def: 1600, label: 'SPEC CUT', unit: 'Hz', isLog: true, precision: 0, size: 'standard', accentColor: 'var(--orange)' },
  spec_resonance:     { deck: 3, type: 'knob',   min: 0, max: 1, def: 0.30, label: 'SPEC RES', unit: '%', isPercent: true, size: 'standard' },
  formant_vowel:      { deck: 3, type: 'knob',   min: 0, max: 1, def: 0.0,  label: 'VOWEL', unit: '', formatter: formatVowel, size: 'standard', accentColor: 'var(--emerald)' },
  formant_shift:      { deck: 3, type: 'knob',   min: -12, max: 12, def: 0.0, label: 'FMT SHIFT', unit: 'st', step: 0.1, precision: 1, bipolar: true, size: 'standard', accentColor: 'var(--emerald)' },
  spectral_fm_depth:  { deck: 3, type: 'knob',   min: 0, max: 1, def: 0.0,  label: 'SPEC FM', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--amber)' },
  spectral_fm_ratio:  { deck: 3, type: 'select', min: 0, max: 7, def: 3 },
  spectral_blur:      { deck: 3, type: 'knob',   min: 0, max: 1, def: 0.0,  label: 'BLUR', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--cyan)' },

  // Deck 04: Modulation & Wobble Hub (17)
  wobble1_shape:    { deck: 4, type: 'select', min: 0, max: 7, def: 0 },
  wobble1_rate_div: { deck: 4, type: 'select', min: 0, max: 15, def: 8 },
  wobble1_free_hz:  { deck: 4, type: 'knob',   min: 0.05, max: 30, def: 2.0, label: 'FREE HZ', unit: 'Hz', isLog: true, precision: 2, size: 'standard' },
  wobble1_depth:    { deck: 4, type: 'knob',   min: 0, max: 1, def: 0.60, label: 'WOB 1 AMT', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--orange)' },
  wobble1_dest:     { deck: 4, type: 'select', min: 0, max: 7, def: 0 },
  wobble2_shape:    { deck: 4, type: 'select', min: 0, max: 7, def: 1 },
  wobble2_rate_div: { deck: 4, type: 'select', min: 0, max: 15, def: 5 },
  wobble2_depth:    { deck: 4, type: 'knob',   min: 0, max: 1, def: 0.25, label: 'WOB 2 AMT', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--cyan)' },
  wobble2_dest:     { deck: 4, type: 'select', min: 0, max: 7, def: 1 },
  lorenz_rate:      { deck: 4, type: 'knob',   min: 0.01, max: 10, def: 0.60, label: 'RATE', unit: 'Hz', isLog: true, precision: 2, size: 'standard', accentColor: 'var(--emerald)' },
  lorenz_chaos:     { deck: 4, type: 'knob',   min: 0, max: 1, def: 0.50, label: 'CHAOS', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--emerald)' },
  lorenz_depth:     { deck: 4, type: 'knob',   min: 0, max: 1, def: 0.20, label: 'DEPTH', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--emerald)' },
  lorenz_dest:      { deck: 4, type: 'select', min: 0, max: 4, def: 0 },
  bass_attack:      { deck: 4, type: 'knob',   min: 0.001, max: 2.0, def: 0.005, label: 'ATTACK', unit: '', isLog: true, formatter: formatSeconds, size: 'compact' },
  bass_decay:       { deck: 4, type: 'knob',   min: 0.01, max: 4.0, def: 0.35, label: 'DECAY', unit: '', isLog: true, formatter: formatSeconds, size: 'compact' },
  bass_sustain:     { deck: 4, type: 'knob',   min: 0, max: 1, def: 0.85, label: 'SUSTAIN', unit: '%', isPercent: true, size: 'compact' },
  bass_release:     { deck: 4, type: 'knob',   min: 0.005, max: 4.0, def: 0.12, label: 'RELEASE', unit: '', isLog: true, formatter: formatSeconds, size: 'compact' },

  // Deck 05: Part B — Grime & Dynamics Chain (10: 9 + space_mode)
  zdf_filter_mode:  { deck: 5, type: 'select', min: 0, max: 5, def: 1 },
  zdf_cutoff:       { deck: 5, type: 'knob',   min: 20, max: 20000, def: 12000, label: 'ZDF CUT', unit: 'Hz', isLog: true, precision: 0, size: 'standard', accentColor: 'var(--orange)' },
  zdf_resonance:    { deck: 5, type: 'knob',   min: 0, max: 1, def: 0.20, label: 'ZDF RES', unit: '%', isPercent: true, size: 'standard' },
  grime_mode:       { deck: 5, type: 'select', min: 0, max: 4, def: 0 },
  grime_drive:      { deck: 5, type: 'knob',   min: 0, max: 1, def: 0.25, label: 'GRIME DRV', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--amber)' },
  grime_tone:       { deck: 5, type: 'knob',   min: 0, max: 1, def: 0.55, label: 'GRIME TONE', unit: '%', isPercent: true, size: 'standard' },
  grime_sub_bypass: { deck: 5, type: 'bool',   min: 0, max: 1, def: 1 },
  ott_smash:        { deck: 5, type: 'knob',   min: 0, max: 1, def: 0.30, label: 'OTT SMASH', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--orange)' },
  space_mode:       { deck: 5, type: 'select', min: 0, max: 2, def: 0 },
  chorus_mix:       { deck: 5, type: 'knob',   min: 0, max: 1, def: 0.20, label: 'SPACE MIX', unit: '%', isPercent: true, size: 'standard', accentColor: 'var(--cyan)' },

  // Deck 06: Part A — Micro-Percussion Engine (19)
  perc_master_level: { deck: 6, type: 'knob', min: 0, max: 1, def: 0.80, label: 'PERC LVL', unit: '%', isPercent: true, size: 'compact', accentColor: 'var(--text-primary)' },
  perc_grime_drive:  { deck: 6, type: 'knob', min: 0, max: 1, def: 0.20, label: 'BUS DRIVE', unit: '%', isPercent: true, size: 'compact', accentColor: 'var(--amber)' },
  perc_room_mix:     { deck: 6, type: 'knob', min: 0, max: 1, def: 0.15, label: 'ROOM MIX', unit: '%', isPercent: true, size: 'compact', accentColor: 'var(--cyan)' },
  kick_pitch:        { deck: 6, type: 'knob', min: 30, max: 120, def: 50, label: 'PITCH', unit: 'Hz', step: 1, precision: 0, size: 'compact', accentColor: 'var(--orange)' },
  kick_decay:        { deck: 6, type: 'knob', min: 0.05, max: 1.5, def: 0.32, label: 'DECAY', unit: '', isLog: true, formatter: formatSeconds, size: 'compact', accentColor: 'var(--orange)' },
  kick_punch:        { deck: 6, type: 'knob', min: 0, max: 1, def: 0.70, label: 'PUNCH', unit: '%', isPercent: true, size: 'compact', accentColor: 'var(--orange)' },
  kick_level:        { deck: 6, type: 'knob', min: 0, max: 1, def: 0.90, label: 'LEVEL', unit: '%', isPercent: true, size: 'compact', accentColor: 'var(--orange)' },
  snare_pitch:       { deck: 6, type: 'knob', min: 100, max: 600, def: 210, label: 'PITCH', unit: 'Hz', isLog: true, precision: 0, size: 'compact', accentColor: 'var(--amber)' },
  snare_decay:       { deck: 6, type: 'knob', min: 0.02, max: 0.8, def: 0.18, label: 'DECAY', unit: '', isLog: true, formatter: formatSeconds, size: 'compact', accentColor: 'var(--amber)' },
  snare_snap:        { deck: 6, type: 'knob', min: 0, max: 1, def: 0.65, label: 'SNAP', unit: '%', isPercent: true, size: 'compact', accentColor: 'var(--amber)' },
  snare_level:       { deck: 6, type: 'knob', min: 0, max: 1, def: 0.80, label: 'LEVEL', unit: '%', isPercent: true, size: 'compact', accentColor: 'var(--amber)' },
  hat_pitch:         { deck: 6, type: 'knob', min: 2000, max: 14000, def: 7500, label: 'PITCH', unit: 'Hz', isLog: true, precision: 0, size: 'compact', accentColor: 'var(--emerald)' },
  hat_decay:         { deck: 6, type: 'knob', min: 0.005, max: 0.5, def: 0.06, label: 'DECAY', unit: '', isLog: true, formatter: formatSeconds, size: 'compact', accentColor: 'var(--emerald)' },
  hat_metal:         { deck: 6, type: 'knob', min: 0, max: 1, def: 0.60, label: 'METAL', unit: '%', isPercent: true, size: 'compact', accentColor: 'var(--emerald)' },
  hat_level:         { deck: 6, type: 'knob', min: 0, max: 1, def: 0.65, label: 'LEVEL', unit: '%', isPercent: true, size: 'compact', accentColor: 'var(--emerald)' },
  foley_pitch:       { deck: 6, type: 'knob', min: 80, max: 4000, def: 520, label: 'PITCH', unit: 'Hz', isLog: true, precision: 0, size: 'compact', accentColor: 'var(--cyan)' },
  foley_decay:       { deck: 6, type: 'knob', min: 0.01, max: 1.5, def: 0.22, label: 'DECAY', unit: '', isLog: true, formatter: formatSeconds, size: 'compact', accentColor: 'var(--cyan)' },
  foley_modal:       { deck: 6, type: 'knob', min: 0, max: 1, def: 0.50, label: 'CHARACTER', unit: '', formatter: formatFoleyCharacter, size: 'compact', accentColor: 'var(--cyan)' },
  foley_level:       { deck: 6, type: 'knob', min: 0, max: 1, def: 0.70, label: 'LEVEL', unit: '%', isPercent: true, size: 'compact', accentColor: 'var(--cyan)' }
};

const FACTORY_PRESETS = [
  '01 · FILTHY WOBBLE SUB',
  '02 · YOI TALKING GROWL',
  '03 · NEURO REESE MONSTER',
  '04 · RIDDIM METALLIC CHOP',
  '05 · SUB-LOCKED SCREAMER',
  '06 · CHLADNI WOBBLE GONG',
  '07 · LORENZ ACID WUB',
  '08 · WAVEFOLDED THROAT',
  '09 · MICROHOUSE CLICK KIT',
  '10 · MINIMAL WOOD & RIM',
  '11 · GLITCH FOLEY GROOVE',
  '12 · EUCLIDEAN GLASS PERC',
  '13 · DUB TECHNO CHORD+KICK',
  '14 · RUBBERY 808 MINIMAL',
  '15 · BRONZE BELL TECHNO',
  '16 · POISSON RAIN MICRO-BEAT',
  '17 · VOCAL PHRASE MORPH',
  '18 · BOWED STEEL BASS',
  '19 · CYBER MARIMBA GROWL',
  '20 · HYPERBOLIC HORN SUB',
  '21 · CRYSTAL UKG STAB',
  '22 · HALFTIME LIQUID NEURO',
  '23 · MODULAR WEST-COAST JAM',
  '24 · CALIBRATED LAB INIT'
];

// Scale interval tables matching ScaleType enum (0..9)
const SCALE_INTERVALS = [
  [0,1,2,3,4,5,6,7,8,9,10,11], // 0: Chromatic
  [0,2,3,5,7,8,10],            // 1: Minor
  [0,1,3,5,7,8,10],            // 2: Phrygian
  [0,2,3,5,7,9,10],            // 3: Dorian
  [0,2,3,5,7,8,11],            // 4: Harmonic Minor
  [0,3,5,7,10],                // 5: Minor Pentatonic
  [0,2,4,5,7,9,11],            // 6: Major
  [0,2,4,6,7,9,11],            // 7: Lydian
  [0,2,4,6,8,10],              // 8: Whole Tone
  [0,2,3,5,6,8,9,11]           // 9: Diminished
];

// 2-octave QWERTY mappings: Lower octave Z..M (white) + S/D/G/H/J (black); Upper Q..P + 2/3/5/6/7/9/0
const QWERTY_LOWER = [
  { code: 'KeyZ', label: 'Z', semi: 0 },
  { code: 'KeyS', label: 'S', semi: 1 },
  { code: 'KeyX', label: 'X', semi: 2 },
  { code: 'KeyD', label: 'D', semi: 3 },
  { code: 'KeyC', label: 'C', semi: 4 },
  { code: 'KeyV', label: 'V', semi: 5 },
  { code: 'KeyG', label: 'G', semi: 6 },
  { code: 'KeyB', label: 'B', semi: 7 },
  { code: 'KeyH', label: 'H', semi: 8 },
  { code: 'KeyN', label: 'N', semi: 9 },
  { code: 'KeyJ', label: 'J', semi: 10 },
  { code: 'KeyM', label: 'M', semi: 11 }
];

const QWERTY_UPPER = [
  { code: 'KeyQ', label: 'Q', semi: 12 },
  { code: 'Digit2', label: '', semi: 13 }, // Note: Digits 1-6 act as wobble rate switches when not holding Alt; Q..P cover white keys!
  { code: 'KeyW', label: 'W', semi: 14 },
  { code: 'KeyE', label: 'E', semi: 16 },
  { code: 'KeyR', label: 'R', semi: 17 },
  { code: 'KeyT', label: 'T', semi: 19 },
  { code: 'KeyY', label: 'Y', semi: 21 },
  { code: 'KeyU', label: 'U', semi: 23 },
  { code: 'KeyI', label: 'I', semi: 24 },
  { code: 'KeyO', label: 'O', semi: 26 },
  { code: 'KeyP', label: 'P', semi: 28 }
];

const RATE_HOTKEYS = {
  Digit1: { div: 3,  label: '1/2' },
  Digit2: { div: 5,  label: '1/4' },
  Digit3: { div: 8,  label: '1/8' },
  Digit4: { div: 10, label: '1/8T' },
  Digit5: { div: 11, label: '1/16' },
  Digit6: { div: 13, label: '1/32' }
};

function decodeFloatArray(raw, expectedLen, isSigned = false) {
  if (!raw) return null;
  if (Array.isArray(raw) || ArrayBuffer.isView(raw)) {
    const out = new Float32Array(Math.min(expectedLen, raw.length));
    for (let i = 0; i < out.length; i++) out[i] = Number(raw[i]) || 0;
    return out;
  }
  if (typeof raw === 'string' && raw.length > 0) {
    try {
      const bin = atob(raw);
      const len = Math.min(expectedLen, bin.length);
      const out = new Float32Array(len);
      for (let i = 0; i < len; i++) {
        let b = bin.charCodeAt(i);
        if (isSigned) {
          if (b > 127) b -= 256;
          out[i] = b / 127.0;
        } else {
          out[i] = b / 255.0;
        }
      }
      return out;
    } catch (_) {
      return null;
    }
  }
  return null;
}

class BraunHx64App {
  constructor() {
    this.params = {};
    this.knobs = {};
    this.activeBuffer = 'A';
    this.bufferA = {};
    this.bufferB = {};
    this.baseOctave = 1; // C1..C3 default bass register (MIDI 24..48)
    this.activeNotes = new Set();
    this.heldKeyNotes = new Map(); // KeyboardEvent.code -> actual sent MIDI note
    this.keyNoteMap = new Map();
    this._lastTelemetryNote = -1;
    this.isRecording = false;
    this.tapTimes = [];
    this._juceBound = false;
    this._mockTime = 0;
    this._mockStepAcc = 0;
    this._mockStep = 0;
    this._mockWasPlaying = false;
    this._mockPercHit = [0, 0, 0, 0];
    this._mockLastTime = performance.now();
    this._vocAuditionMidi = null;

    // Initialize default parameter state
    for (const [id, spec] of Object.entries(PARAM_SPECS)) {
      this.params[id] = spec.def;
    }
    this.bufferA = { ...this.params };
    this.bufferB = { ...this.params };

    this._initModules();
    this._initAllControls();
    this._initTabsAndToolbars();
    this._initTopBarControls();
    this._initWobbleRatePads();
    this._initKeyboardAndPercPads();
    this._hydrateInitialParams();
    this._initJuceBridge();
    this._startRenderLoop();
  }

  get isJuce() {
    return Boolean(
      typeof window !== 'undefined' && (
        window.__IS_JUCE__ ||
        window.__JUCE__?.backend ||
        window.__JUCE__ ||
        window.location?.protocol === 'juce:' ||
        window.location?.hostname === 'juce.backend'
      )
    );
  }

  emitJuce(eventName, payload = {}) {
    const backend = typeof window !== 'undefined' ? window.__JUCE__?.backend : null;
    if (backend && typeof backend.emitEvent === 'function') {
      try {
        backend.emitEvent(eventName, payload);
      } catch (err) {
        console.warn(`[HX-64] emitEvent(${eventName}) failed:`, err);
      }
    }
  }

  // ==========================================================================
  // Sub-Modules Initialization
  // ==========================================================================
  _initModules() {
    this.spectral = new SpectralCanvas(document.getElementById('spectral-canvas'), {
      onMaskChange: (mask) => {
        this.emitJuce('partialMaskUpdate', { mask });
      }
    });

    this.mseg = new MsegEditor(document.getElementById('mseg-canvas'), {
      onMsegChange: (index, nodes, oneShot) => {
        this.emitJuce('msegUpdate', { index, oneShot: Boolean(oneShot), nodes });
      },
      onSampleCurvesChange: (slot, pitchCurveSemi, ampCurve) => {
        this.emitJuce('updateSampleCurves', { slot, pitchCurveSemi, ampCurve });
      }
    });

    this.sequencer = new GrooveSequencer(document.getElementById('groove-seq-root'), {
      onStepUpdate: (stepData) => {
        this.emitJuce('seqStepUpdate', stepData);
      },
      onCommand: (cmd) => {
        this.emitJuce('seqCommand', cmd);
        if (!this.isJuce && cmd) {
          if (cmd.command === 'selectBar' && Number.isFinite(cmd.bar)) {
            this._mockStep = Math.max(0, Math.round(cmd.bar)) * 16;
            this._mockStepAcc = 0;
          } else if (cmd.command === 'loopBar' && cmd.enabled) {
            const barStart = Math.max(0, this.sequencer.selectedBar || 0) * 16;
            const local = ((this._mockStep % 16) + 16) % 16;
            this._mockStep = barStart + local;
          }
        }
      },
      onBassToneChange: (tonePayload) => {
        this.emitJuce('bassSlotTone', tonePayload);
      },
      onBassSlotCapture: (action, slot) => {
        this.emitJuce('bassSlotCapture', { action, slot });
        if (!this.isJuce) {
          if (action === 'capture') {
            const presetSel = document.getElementById('select-preset');
            const rawOpt = presetSel && presetSel.selectedIndex >= 0
              ? (presetSel.options[presetSel.selectedIndex]?.textContent || 'CUSTOM PATCH')
              : 'CUSTOM PATCH';
            const cleanName = rawOpt.replace(/^\d+\s*[·\-]\s*/, '').trim() || rawOpt;
            this.sequencer.neutralizeBassSlotTone(slot);
            this.sequencer.setCapturedSlotState(slot, true, cleanName);
          } else if (action === 'follow') {
            this.sequencer.neutralizeBassSlotTone(slot);
            this.sequencer.setCapturedSlotState(slot, false, '');
          }
        }
      },
      onLaneAudition: (lane, velocity) => {
        this.triggerPerc(lane, velocity);
      }
    });

    this._auditionMidi = [null, null];
    this.sampleLab = new SampleLab({
      isJuceCheck: () => this.isJuce,
      onOpenSampleDialog: (opts) => {
        this.emitJuce('openSampleDialog', opts);
      },
      onLoadSampleBase64: (payload) => {
        this.emitJuce('loadSampleBase64', payload);
      },
      onReanalyzeSlot: (payload) => {
        this.emitJuce('reanalyzeSampleSlot', payload);
      },
      onClearSlot: (payload) => {
        this.emitJuce('clearSampleSlot', payload);
      },
      onAuditionSlot: (slotIdx, isOn, f0Hz) => {
        if (isOn) {
          // Ensure base_spectrum is routed to the auditioned slot when playing from Sample Lab
          const curSpec = Math.round(this.params.base_spectrum);
          if (slotIdx === 0 && curSpec !== 5 && curSpec !== 6) {
            this.setParam('base_spectrum', 5, true, true);
          } else if (slotIdx === 1) {
            if (curSpec !== 6) this.setParam('base_spectrum', 6, true, true);
            if (!this.sampleLab.slots[0].loaded && this.params.morph_ab < 0.9) {
              this.setParam('morph_ab', 1.0, true, true);
            }
          }
          const safeF0 = Math.max(27.5, Math.min(2000, Number(f0Hz) || 55.0));
          const midi = Math.max(24, Math.min(84, Math.round(69 + 12 * Math.log2(safeF0 / 440.0))));
          this._auditionMidi[slotIdx] = midi;
          this.activeNotes.add(midi);
          this._setKeyActiveClass(midi, true);
          this.emitJuce('noteEvent', { type: 'noteOn', isOn: true, note: midi, midi, velocity: 0.92 });
        } else {
          const midi = this._auditionMidi[slotIdx];
          if (midi !== null) {
            this._auditionMidi[slotIdx] = null;
            this.activeNotes.delete(midi);
            this._setKeyActiveClass(midi, false);
            this.emitJuce('noteEvent', { type: 'noteOff', isOn: false, note: midi, midi, velocity: 0 });
          }
        }
      },
      onAuditionVocoder: (isOn) => {
        if (isOn) {
          const rootSemi = ((Math.round(this.params.root_note) || 0) % 12 + 12) % 12;
          const midi = 36 + rootSemi; // Musical root note in bass/tenor range without altering base_spectrum
          this._vocAuditionMidi = midi;
          this.activeNotes.add(midi);
          this._setKeyActiveClass(midi, true);
          this.emitJuce('noteEvent', { type: 'noteOn', isOn: true, note: midi, midi, velocity: 0.94 });
        } else if (this._vocAuditionMidi !== null) {
          const midi = this._vocAuditionMidi;
          this._vocAuditionMidi = null;
          this.activeNotes.delete(midi);
          this._setKeyActiveClass(midi, false);
          this.emitJuce('noteEvent', { type: 'noteOff', isOn: false, note: midi, midi, velocity: 0 });
        }
      },
      onScrubFrame: (framePos) => {
        this.setParam('frame_position', framePos, true, true);
      },
      onRawConfigChange: (cfg) => {
        this.emitJuce('rawSampleConfig', cfg);
        this.updateControlActivityState();
      },
      onSlotStateChange: () => {
        this.updateControlActivityState();
      },
      onSetParam: (id, val) => {
        this.setParam(id, val, true, true);
      },
      onXYChange: (x, y) => {
        this.setParam('morph_ab', x, true, true);
        this.setParam('frame_position', y, true, true);
      }
    });
  }

  // ==========================================================================
  // Bind All 88 APVTS Controls (Knobs, Selects, Segmented Groups, Toggles)
  // ==========================================================================
  _initAllControls() {
    for (const [id, spec] of Object.entries(PARAM_SPECS)) {
      if (spec.type === 'knob') {
        const container = document.getElementById(`knob-${id}`);
        if (!container) continue;
        const knob = new HxKnob(container, {
          paramId: id,
          label: spec.label,
          sublabel: spec.sublabel || '',
          min: spec.min,
          max: spec.max,
          step: spec.step ?? 0.01,
          unit: spec.unit || '',
          isLog: Boolean(spec.isLog),
          isPercent: Boolean(spec.isPercent),
          bipolar: Boolean(spec.bipolar),
          defaultValue: spec.def,
          value: spec.def,
          precision: spec.precision,
          size: spec.size || 'standard',
          accentColor: spec.accentColor || 'var(--orange)',
          modColor: spec.modColor || 'var(--emerald)',
          formatter: spec.formatter || null,
          onChange: (val) => {
            this.setParam(id, val, true, false);
          },
          onContextMenu: (e, k) => {
            this.emitJuce('showContextMenu', {
              id: k.paramId,
              x: Math.round(e.screenX || e.clientX || 0),
              y: Math.round(e.screenY || e.clientY || 0)
            });
          }
        });
        this.knobs[id] = knob;
      } else if (spec.type === 'select') {
        const sel = document.getElementById(`ctrl-${id}`);
        if (!sel) continue;
        sel.value = String(spec.def);
        sel.addEventListener('change', () => {
          this.setParam(id, parseInt(sel.value, 10), true, false);
        });
      } else if (spec.type === 'seg') {
        const group = document.getElementById(`seg-${id}`);
        if (!group) continue;
        group.addEventListener('click', (e) => {
          const btn = e.target.closest('button[data-val]');
          if (!btn) return;
          this.setParam(id, parseInt(btn.dataset.val, 10), true, true);
        });
      } else if (spec.type === 'bool') {
        const btn = document.getElementById(`btn-${id}`) ||
                    (id === 'power_state' ? document.getElementById('btn-power') : null) ||
                    (id === 'seq_playing' ? document.getElementById('btn-play') : null);
        if (!btn) continue;
        btn.addEventListener('click', () => {
          const next = this.params[id] > 0.5 ? 0 : 1;
          this.setParam(id, next, true, true);
        });
      } else if (spec.type === 'range') {
        const input = document.getElementById(`ctrl-${id}`);
        if (!input) continue;
        input.value = String(spec.def);
        input.addEventListener('input', () => {
          this.setParam(id, parseFloat(input.value), true, true);
        });
      }
    }

    // Inline Perc Audition triggers in Deck D3
    document.querySelectorAll('.hx-trig-inline[data-perc-lane]').forEach((btn) => {
      btn.addEventListener('click', () => {
        this.triggerPerc(parseInt(btn.dataset.percLane, 10), 0.92);
      });
    });

    // Foley Physical Archetype Quick-Pick Strip in Deck D3
    document.getElementById('foley-archetype-strip')?.addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-foley-val]');
      if (!btn) return;
      const val = parseFloat(btn.dataset.foleyVal);
      if (Number.isFinite(val)) {
        this.setParam('foley_modal', val, true, true);
      }
    });

    // Apply initial visual sync
    for (const [id, spec] of Object.entries(PARAM_SPECS)) {
      this._syncParamToDom(id, spec.def);
    }
    this.sequencer?.setSwingAmount(this.params.master_swing);
    this._initSignalChainClicks();
    this.updateControlActivityState();
  }

  /**
   * Central parameter setter — updates internal state, active A/B slot,
   * dependent visualizers, DOM widget, and dispatches `paramChange` to JUCE.
   */
  setParam(id, rawValue, emitToJuce = true, updateWidget = true) {
    const spec = PARAM_SPECS[id];
    if (!spec) return;
    let val = Number(rawValue);
    if (!Number.isFinite(val)) return;
    val = Math.max(spec.min, Math.min(spec.max, val));

    this.params[id] = val;
    if (this.activeBuffer === 'A') this.bufferA[id] = val;
    else this.bufferB[id] = val;

    if (updateWidget) {
      this._syncParamToDom(id, val);
    }

    this._onParamSideEffects(id, val);

    if (emitToJuce) {
      this.emitJuce('paramChange', { id, value: val });
    }
  }

  _syncParamToDom(id, val) {
    const spec = PARAM_SPECS[id];
    if (!spec) return;

    if (spec.type === 'knob' && this.knobs[id]) {
      this.knobs[id].setValue(val, false);
      if (id === 'foley_modal') {
        this._syncFoleyArchetypeStrip(val);
      }
    } else if (spec.type === 'select') {
      const sel = document.getElementById(`ctrl-${id}`);
      if (sel) sel.value = String(Math.round(val));
    } else if (spec.type === 'seg') {
      const group = document.getElementById(`seg-${id}`);
      if (group) {
        const target = String(Math.round(val));
        group.querySelectorAll('button[data-val]').forEach((b) => {
          b.classList.toggle('is-active', b.dataset.val === target);
        });
      }
    } else if (spec.type === 'range') {
      const input = document.getElementById(`ctrl-${id}`);
      if (input) input.value = String(val);
      if (id === 'master_swing') {
        const read = document.getElementById('val-master_swing');
        if (read) read.textContent = `${Math.round(val * 100)}%`;
        document.getElementById('swing-widget')?.classList.toggle('is-active', val > 0.01);
      }
    } else if (spec.type === 'bpm') {
      const el = document.getElementById('bpm-value');
      if (el) el.textContent = val.toFixed(1);
    } else if (spec.type === 'bool') {
      const on = val > 0.5;
      if (id === 'power_state') {
        const btn = document.getElementById('btn-power');
        const led = document.getElementById('led-power');
        const lbl = document.getElementById('power-label');
        btn?.classList.toggle('is-active', on);
        led?.classList.toggle('is-emerald', on);
        if (lbl) lbl.textContent = on ? 'ACTIVE' : 'STANDBY';
      } else if (id === 'seq_playing') {
        const btn = document.getElementById('btn-play');
        const led = document.getElementById('led-play');
        const lbl = document.getElementById('play-label');
        btn?.classList.toggle('is-active', on);
        led?.classList.toggle('is-emerald', on);
        if (lbl) lbl.textContent = on ? 'STOP' : 'PLAY';
      } else {
        const btn = document.getElementById(`btn-${id}`);
        if (btn) {
          btn.classList.toggle('is-active', on);
          const led = btn.querySelector('.hx-led');
          led?.classList.toggle('is-emerald', on);
        }
      }
    }
  }

  _onParamSideEffects(id, val) {
    if (id === 'power_state') {
      this.spectral.setPower(val > 0.5);
    } else if (id === 'spec_filter_mode') {
      this.spectral.setFilterState({ mode: Math.round(val) });
    } else if (id === 'spec_cutoff') {
      this.spectral.setFilterState({ cutoffHz: val });
    } else if (id === 'spec_resonance') {
      this.spectral.setFilterState({ resonance: val });
    } else if (id === 'formant_vowel') {
      this.spectral.setFilterState({ formantVowel: val });
    } else if (id === 'formant_shift') {
      this.spectral.setFilterState({ formantShift: val });
    } else if (id === 'morph_ab' || id === 'frame_position') {
      this.sampleLab.setXY(this.params.morph_ab, this.params.frame_position, false);
      this._syncSampleShaperMirror(id, val);
    } else if (id === 'frame_speed' || id === 'transient_mix' || id === 'pitch_curve_amt' || id === 'amp_curve_amt') {
      this._syncSampleShaperMirror(id, val);
    } else if (id === 'base_spectrum') {
      const specIdx = Math.round(val);
      this._syncSampleSourceGroup(specIdx);
      this.sampleLab?.setBaseSpectrum(specIdx);
    } else if (id === 'wobble1_rate_div') {
      this._highlightRatePad(Math.round(val));
      this._updateMotionMacroSublabel();
      if (this.mseg.activeIndex === 0) this._syncRhythmJamBar();
    } else if (id === 'wobble1_dest' || id === 'wobble1_free_hz') {
      this._updateMotionMacroSublabel();
      if (this.mseg.activeIndex === 0) this._syncRhythmJamBar();
    } else if (id === 'wobble1_depth') {
      if (this.mseg.activeIndex === 0) this._syncRhythmJamBar();
    } else if (id === 'wobble2_rate_div' || id === 'wobble2_dest' || id === 'wobble2_depth') {
      if (this.mseg.activeIndex === 1) this._syncRhythmJamBar();
    } else if (id === 'wobble1_shape') {
      this.mseg.setPresetShape(0, Math.round(val), false);
      if (this.mseg.activeIndex === 0) this._highlightMsegPreset(Math.round(val));
    } else if (id === 'wobble2_shape') {
      this.mseg.setPresetShape(1, Math.round(val), false);
      if (this.mseg.activeIndex === 1) this._highlightMsegPreset(Math.round(val));
    } else if (id === 'master_swing') {
      this.sequencer?.setSwingAmount(val);
    } else if (id === 'foley_modal') {
      this._syncFoleyArchetypeStrip(val);
    } else if (id === 'scale_type' || id === 'root_note') {
      this._updateKeyboardScaleHighlight();
    }
    this.updateControlActivityState();
  }

  // ==========================================================================
  // Live Interactive Signal Chain Schematic + Smart Control Activity State
  // ==========================================================================
  _initSignalChainClicks() {
    const bar = document.getElementById('signal-chain-bar');
    if (!bar) return;
    bar.addEventListener('click', (e) => {
      const btn = e.target.closest('.hx-sig-node');
      if (!btn) return;
      if (btn.dataset.jumpView) {
        document.querySelector(`#lab-view-tabs .hx-tab[data-view="${btn.dataset.jumpView}"]`)?.click();
      } else if (btn.dataset.jumpDeck) {
        document.querySelector(`#synth-deck-tabs .hx-tab[data-deck="${btn.dataset.jumpDeck}"]`)?.click();
      } else if (btn.dataset.toggleParam) {
        const pid = btn.dataset.toggleParam;
        const next = this.params[pid] > 0.5 ? 0 : 1;
        this.setParam(pid, next, true, true);
      }
    });
  }

  _setFieldInactive(paramId, inactive, reason = '') {
    const isOff = Boolean(inactive);
    const ctrl = document.getElementById(`ctrl-${paramId}`) ||
                 document.getElementById(`seg-${paramId}`) ||
                 document.getElementById(`btn-${paramId}`);
    if (!ctrl) return;
    const host = ctrl.closest('.hx-field') || ctrl;
    host.classList.toggle('is-inactive', isOff);
    host.dataset.inactiveReason = isOff ? String(reason || '') : '';
    if (isOff && reason) {
      if (!host.dataset.baseTitle && host.title) host.dataset.baseTitle = host.title;
      host.title = `INACTIVE: ${reason} (still editable to pre-dial)`;
    } else {
      host.title = host.dataset.baseTitle || '';
    }
  }

  _setCardStatus(cardId, statusId, badgeText, dimCard = false) {
    const card = document.getElementById(cardId);
    const badge = document.getElementById(statusId);
    const hasBadge = Boolean(badgeText);
    if (card) card.classList.toggle('is-card-bypassed', Boolean(dimCard));
    if (badge) {
      badge.textContent = badgeText || '';
      badge.classList.toggle('is-hidden', !hasBadge);
    }
  }

  _setShaperItemInactive(paramId, inactive, reason = '', customLabel = null) {
    const inp = document.querySelector(`#sample-shaper-bar input[data-mirror-param="${paramId}"]`);
    if (!inp) return;
    const item = inp.closest('.hx-shaper-item');
    if (!item) return;
    const isOff = Boolean(inactive);
    item.classList.toggle('is-inactive', isOff);
    item.dataset.inactiveReason = isOff ? String(reason || '') : '';
    if (isOff && reason) {
      item.title = `INACTIVE: ${reason} (draggable to pre-dial)`;
    } else {
      item.title = '';
    }
    if (customLabel !== null) {
      const lbl = item.querySelector('.hx-micro-label');
      if (lbl) lbl.textContent = customLabel;
    }
  }

  updateControlActivityState() {
    if (!this.sampleLab || !this.knobs) return;

    const p = this.params;
    const slotA = Boolean(this.sampleLab.slots[0]?.loaded);
    const slotB = Boolean(this.sampleLab.slots[1]?.loaded);
    const anySlotLoaded = slotA || slotB;
    const bothSlotsLoaded = slotA && slotB;
    const rawCfg = this.sampleLab.rawConfig;
    const effRawBlend = anySlotLoaded ? rawCfg.rawBlend : 0.0;
    const combineMode = rawCfg.combineMode;
    const singleSlotSynthVocode = anySlotLoaded && !bothSlotsLoaded && combineMode === 4 && effRawBlend > 0.005;
    const additiveActive = (effRawBlend < 0.995) || singleSlotSynthVocode;
    const fxActive = additiveActive || (rawCfg.fxSend > 0.005);

    const baseSpec = Math.round(p.base_spectrum);
    const isSampleSpec = baseSpec === 5 || baseSpec === 6;
    const isMorphSpec = baseSpec === 6;
    const specMode = Math.round(p.spec_filter_mode);

    const RAW_REASON = 'Bypassed at RAW 100% — lower RAW↔SYN in Sample Lab to enable';
    const DRY_REASON = 'Bypassed by DRY 100% — raise DRY↔FX in Sample Lab to enable';

    // ------------------------------------------------------------------------
    // 1. Live Signal Chain Schematic Bar (#signal-chain-bar)
    // ------------------------------------------------------------------------
    const specNames = ['SAW', 'SQUARE', 'REESE', 'PULSE', 'FM BELL', 'SLOT A', 'MORPH'];
    const specFltNames = ['LP24', 'LP96', 'BANDPASS', 'VOWEL', 'COMB', 'PHASER'];

    let srcLabel = specNames[baseSpec] || 'SAW';
    let srcState = 'is-active';
    if (anySlotLoaded && effRawBlend > 0.005) {
      if (singleSlotSynthVocode) {
        srcLabel = 'VOCODE (SYN)';
        srcState = 'is-orange';
      } else if (bothSlotsLoaded && combineMode === 4) {
        srcLabel = 'VOCODE';
        srcState = 'is-orange';
      } else if (bothSlotsLoaded && combineMode === 5) {
        srcLabel = 'X-FM';
        srcState = 'is-orange';
      } else if (effRawBlend < 0.995) {
        srcLabel = 'HYBRID';
        srcState = 'is-split';
      } else if (bothSlotsLoaded) {
        srcLabel = 'RAW A+B';
        srcState = 'is-active';
      } else {
        srcLabel = slotA ? 'RAW A' : 'RAW B';
        srcState = 'is-active';
      }
    }

    const setSigNode = (nodeId, valId, text, stateClass) => {
      const node = document.getElementById(nodeId);
      const valEl = document.getElementById(valId);
      if (valEl) valEl.textContent = text;
      if (node) {
        node.classList.remove('is-active', 'is-split', 'is-orange', 'is-bypassed');
        node.classList.add(stateClass);
      }
    };

    setSigNode('sig-node-src', 'sig-val-src', srcLabel, srcState);
    setSigNode('sig-node-add', 'sig-val-add',
      additiveActive ? 'ON' : 'BYPASSED · RAW 100%',
      additiveActive ? 'is-active' : 'is-bypassed');
    setSigNode('sig-node-spec', 'sig-val-spec',
      additiveActive ? (specFltNames[specMode] || 'LP24') : 'BYPASSED',
      additiveActive ? 'is-active' : 'is-bypassed');

    if (!fxActive) {
      setSigNode('sig-node-fx', 'sig-val-fx', 'BYPASSED · DRY', 'is-bypassed');
    } else if (anySlotLoaded && effRawBlend >= 0.85 && rawCfg.fxSend >= 0.5 && combineMode !== 4) {
      setSigNode('sig-node-fx', 'sig-val-fx', 'FX + WOB', 'is-active');
    } else if (effRawBlend > 0.005 && rawCfg.fxSend < 0.995) {
      setSigNode('sig-node-fx', 'sig-val-fx', `SPLIT ${Math.round(rawCfg.fxSend * 100)}%`, 'is-split');
    } else {
      setSigNode('sig-node-fx', 'sig-val-fx', 'FX 100%', 'is-active');
    }

    const percActive = p.perc_master_level > 0.005;
    setSigNode('sig-node-perc', 'sig-val-perc', percActive ? 'ON' : 'MUTED', percActive ? 'is-active' : 'is-bypassed');

    const limOn = p.limiter_enable > 0.5;
    setSigNode('sig-node-lim', 'sig-val-lim', limOn ? 'ON' : 'OFF', limOn ? 'is-active' : 'is-bypassed');

    // ------------------------------------------------------------------------
    // 2. Deck 01 Performance Macros & Sidechain Duck
    // ------------------------------------------------------------------------
    this.knobs.macro_wobble?.setInactive(!additiveActive && !fxActive, DRY_REASON);
    this.knobs.macro_formant?.setInactive(!additiveActive, RAW_REASON);
    this.knobs.macro_modal?.setInactive(!additiveActive, RAW_REASON);
    this.knobs.macro_grime?.setInactive(!fxActive, DRY_REASON);
    this.knobs.kick_duck_amount?.setInactive(!fxActive, DRY_REASON);

    // ------------------------------------------------------------------------
    // 3. Deck D1: Cards 02A, 02B, 02C
    // ------------------------------------------------------------------------
    // 02A Sub Anchor (OCT [0|-1] shifts BOTH additive and raw/vocode voices — always active!)
    this._setFieldInactive('sub_lock_enable', !additiveActive, RAW_REASON);
    this.knobs.sub_level?.setInactive(!additiveActive, RAW_REASON);

    // 02B Spectral Source & Curves
    this._setCardStatus('card-02b', 'status-card-02b', !additiveActive ? 'BYPASSED · RAW 100%' : '', false);
    this._setFieldInactive('base_spectrum', !additiveActive, RAW_REASON);

    // Dynamic frame_position label & activity (ACTIVE as START POS whenever a sample is loaded!)
    const rawStartActive = anySlotLoaded && effRawBlend > 0.05;
    let frameLabel = 'FRAME';
    let frameShaperLabel = 'FRAME';
    if (rawStartActive) {
      frameLabel = 'START POS';
      frameShaperLabel = 'START';
    } else if (baseSpec === 3) {
      frameLabel = 'PWM DUTY';
      frameShaperLabel = 'PWM';
    } else if (baseSpec === 2 || baseSpec === 4) {
      frameLabel = 'SHIMMER';
      frameShaperLabel = 'SHIMMER';
    } else if (isSampleSpec || anySlotLoaded) {
      frameLabel = 'FRAME POS';
      frameShaperLabel = 'FRAME';
    }
    this.knobs.frame_position?.setLabel(frameLabel);
    const frameInactive = !anySlotLoaded && (!additiveActive || baseSpec === 0 || baseSpec === 1);
    const frameReason = !additiveActive
      ? 'Load a sample to scrub START POS or lower RAW↔SYN'
      : 'Inactive on SAW/SQUARE — pick PULSE, REESE, FM BELL, or load a SAMPLE';
    this.knobs.frame_position?.setInactive(frameInactive, frameReason);

    const sampleCurveActive = additiveActive && isSampleSpec;
    const sampleCurveReason = !additiveActive
      ? RAW_REASON
      : 'Set BASE SPECTRUM = SAMPLE SLOT A or MORPH A↔B to enable';
    this.knobs.frame_speed?.setInactive(!sampleCurveActive, sampleCurveReason);
    this.knobs.pitch_curve_amt?.setInactive(!sampleCurveActive, sampleCurveReason);
    this.knobs.amp_curve_amt?.setInactive(!sampleCurveActive, sampleCurveReason);
    this.knobs.transient_mix?.setInactive(!additiveActive, RAW_REASON);

    // Dynamic morph_ab label & activity
    const rawMorphActive = anySlotLoaded && effRawBlend > 0.005;
    const morphActive = rawMorphActive || (additiveActive && isMorphSpec);
    let morphLabel = 'MORPH A↔B';
    let morphShaperLabel = 'MORPH';
    if (rawMorphActive) {
      if (combineMode === 4) { morphLabel = 'VOCODE MIX'; morphShaperLabel = 'VOCODE'; }
      else if (combineMode === 5) { morphLabel = 'X-FM DEPTH'; morphShaperLabel = 'X-FM'; }
      else if (combineMode === 2) { morphLabel = 'SPLICE PT'; morphShaperLabel = 'SPLICE'; }
    }
    this.knobs.morph_ab?.setLabel(morphLabel);
    this.knobs.morph_ab?.setInactive(!morphActive, 'Load a sample with RAW↔SYN > 0% or set BASE SPECTRUM = MORPH A↔B');

    // Sample Lab Inline Shaper Bar mirrors
    this._setShaperItemInactive('frame_position', frameInactive, frameReason, frameShaperLabel);
    this._setShaperItemInactive('frame_speed', !sampleCurveActive, sampleCurveReason);
    this._setShaperItemInactive('morph_ab', !morphActive, 'Load a sample with RAW↔SYN > 0% or set BASE SPECTRUM = MORPH A↔B', morphShaperLabel);
    this._setShaperItemInactive('transient_mix', !additiveActive, RAW_REASON);
    this._setShaperItemInactive('pitch_curve_amt', !sampleCurveActive, sampleCurveReason);
    this._setShaperItemInactive('amp_curve_amt', !sampleCurveActive, sampleCurveReason);

    // 02C Modal Manifold & Stereo 64
    this._setCardStatus('card-02c', 'status-card-02c', !additiveActive ? 'BYPASSED · RAW 100%' : '', !additiveActive);
    const manifoldInactive = !additiveActive || p.modal_warp <= 0.005;
    this._setFieldInactive('manifold_type', manifoldInactive,
      !additiveActive ? RAW_REASON : 'Raise MODAL WRP > 0% to enable Manifold selection');
    this._setFieldInactive('stereo_spread_mode', !additiveActive, RAW_REASON);
    this.knobs.modal_warp?.setInactive(!additiveActive, RAW_REASON);
    this.knobs.harmonic_stretch?.setInactive(!additiveActive, RAW_REASON);
    this.knobs.odd_even_tilt?.setInactive(!additiveActive, RAW_REASON);
    const spreadIsMono = Math.round(p.stereo_spread_mode) === 0;
    this.knobs.stereo_width?.setInactive(!additiveActive || spreadIsMono,
      !additiveActive ? RAW_REASON : 'Set SPREAD MODE away from MONO to enable stereo width');
    this.knobs.partial_detune?.setInactive(!additiveActive, RAW_REASON);

    // ------------------------------------------------------------------------
    // 4. Deck D2: Card 03 (Spectral Sculptor) & Card 05 (FX Rack)
    // ------------------------------------------------------------------------
    this._setCardStatus('card-03', 'status-card-03', !additiveActive ? 'BYPASSED · RAW 100%' : '', !additiveActive);
    this._setFieldInactive('spec_filter_mode', !additiveActive, RAW_REASON);
    const fmInactive = !additiveActive || p.spectral_fm_depth <= 0.005;
    this._setFieldInactive('spectral_fm_ratio', fmInactive,
      !additiveActive ? RAW_REASON : 'Raise SPEC FM > 0% to enable FM Ratio');
    this.knobs.spec_cutoff?.setInactive(!additiveActive, RAW_REASON);
    this.knobs.spec_resonance?.setInactive(!additiveActive, RAW_REASON);
    const vowelActive = additiveActive && specMode === 3;
    const vowelReason = !additiveActive ? RAW_REASON : 'Set SPECTRAL FILTER = VOWEL FORMANT to enable';
    this.knobs.formant_vowel?.setInactive(!vowelActive, vowelReason);
    this.knobs.formant_shift?.setInactive(!vowelActive, vowelReason);
    this.knobs.spectral_fm_depth?.setInactive(!additiveActive, RAW_REASON);
    this.knobs.spectral_blur?.setInactive(!additiveActive, RAW_REASON);

    // Card 05: ZDF Wasp Filter, 4x Grime, OTT & Space
    this._setCardStatus('card-05', 'status-card-05', !fxActive ? 'BYPASSED · DRY' : '', !fxActive);
    this._setFieldInactive('zdf_filter_mode', !fxActive, DRY_REASON);
    const grimeInactive = !fxActive || p.grime_drive <= 0.005;
    const grimeReason = !fxActive ? DRY_REASON : 'Raise GRIME DRV > 0% to enable';
    this._setFieldInactive('grime_mode', grimeInactive, grimeReason);
    this._setFieldInactive('grime_sub_bypass', grimeInactive, grimeReason);
    const spaceInactive = !fxActive || p.chorus_mix <= 0.005;
    this._setFieldInactive('space_mode', spaceInactive, !fxActive ? DRY_REASON : 'Raise SPACE MIX > 0% to enable');
    this.knobs.zdf_cutoff?.setInactive(!fxActive, DRY_REASON);
    this.knobs.zdf_resonance?.setInactive(!fxActive, DRY_REASON);
    this.knobs.grime_drive?.setInactive(!fxActive, DRY_REASON);
    this.knobs.grime_tone?.setInactive(!fxActive, DRY_REASON);
    this.knobs.ott_smash?.setInactive(!fxActive, DRY_REASON);
    this.knobs.chorus_mix?.setInactive(!fxActive, DRY_REASON);

    // ------------------------------------------------------------------------
    // 5. Deck D3: Micro-Perc Bus & 4 Lanes
    // ------------------------------------------------------------------------
    const percMuted = !percActive;
    const PERC_BUS_REASON = 'Raise PERC LVL > 0% to enable percussion';
    this._setCardStatus('card-06', 'status-card-06', percMuted ? 'MUTED' : '', percMuted);
    this.knobs.perc_grime_drive?.setInactive(percMuted, PERC_BUS_REASON);
    this.knobs.perc_room_mix?.setInactive(percMuted, PERC_BUS_REASON);

    const percLanes = [
      { level: 'kick_level',  knobs: ['kick_pitch', 'kick_decay', 'kick_punch'] },
      { level: 'snare_level', knobs: ['snare_pitch', 'snare_decay', 'snare_snap'] },
      { level: 'hat_level',   knobs: ['hat_pitch', 'hat_decay', 'hat_metal'] },
      { level: 'foley_level', knobs: ['foley_pitch', 'foley_decay', 'foley_modal'] }
    ];
    for (const lane of percLanes) {
      const laneZero = p[lane.level] <= 0.005;
      const laneInactive = percMuted || laneZero;
      const reason = percMuted ? PERC_BUS_REASON : 'Raise lane LEVEL > 0% to enable';
      this.knobs[lane.level]?.setInactive(percMuted, PERC_BUS_REASON);
      for (const kId of lane.knobs) {
        this.knobs[kId]?.setInactive(laneInactive, reason);
      }
    }
    const foleyStrip = document.getElementById('foley-archetype-strip');
    if (foleyStrip) {
      foleyStrip.classList.toggle('is-inactive', percMuted || p.foley_level <= 0.005);
    }

    // ------------------------------------------------------------------------
    // 6. Deck D4: Wobble 1, Wobble 2 & 3D Lorenz Chaos
    // ------------------------------------------------------------------------
    const w1Off = p.wobble1_depth <= 0.005;
    const W1_REASON = 'Raise WOB 1 AMT > 0% to enable';
    this._setCardStatus('card-04a', 'status-card-04a', w1Off ? 'OFF · DEPTH 0%' : '', false);
    this._setFieldInactive('wobble1_shape', w1Off, W1_REASON);
    this._setFieldInactive('wobble1_rate_div', w1Off, W1_REASON);
    this._setFieldInactive('wobble1_dest', w1Off, W1_REASON);
    const w1FreeActive = !w1Off && Math.round(p.wobble1_rate_div) === 15;
    this.knobs.wobble1_free_hz?.setInactive(!w1FreeActive,
      w1Off ? W1_REASON : 'Set WOB 1 RATE DIV = FREE HZ to enable');

    const w2Off = p.wobble2_depth <= 0.005;
    const W2_REASON = 'Raise WOB 2 AMT > 0% to enable';
    this._setCardStatus('card-04b', 'status-card-04b', w2Off ? 'OFF · DEPTH 0%' : '', false);
    this._setFieldInactive('wobble2_shape', w2Off, W2_REASON);
    this._setFieldInactive('wobble2_rate_div', w2Off, W2_REASON);
    this._setFieldInactive('wobble2_dest', w2Off, W2_REASON);

    const lorOff = p.lorenz_depth <= 0.005;
    const LOR_REASON = 'Raise LORENZ DEPTH > 0% to enable';
    this._setCardStatus('card-04c', 'status-card-04c', lorOff ? 'OFF · DEPTH 0%' : '', false);
    this._setFieldInactive('lorenz_dest', lorOff, LOR_REASON);
    this.knobs.lorenz_rate?.setInactive(lorOff, LOR_REASON);
    this.knobs.lorenz_chaos?.setInactive(lorOff, LOR_REASON);
  }

  _updateMotionMacroSublabel() {
    const rateNames = ['4/1','2/1','1/1','1/2','1/2T','1/4','1/4D','1/4T','1/8','1/8D','1/8T','1/16','1/16T','1/32','1/64','FREE'];
    const destNames = ['FILTER','VOWEL','MORPH','FRAME','FM','ZDF','MODAL','VOL GATE'];
    const divIdx = Math.max(0, Math.min(15, Math.round(this.params.wobble1_rate_div)));
    const destIdx = Math.max(0, Math.min(7, Math.round(this.params.wobble1_dest)));
    const rateStr = divIdx === 15 ? `${(this.params.wobble1_free_hz || 2).toFixed(1)}Hz` : rateNames[divIdx];
    this.knobs.macro_wobble?.setSublabel(`${rateStr} · ${destNames[destIdx]}`);
  }

  _syncRhythmJamBar() {
    const idx = this.mseg.activeIndex;
    const rateDiv = Math.round(idx === 0 ? this.params.wobble1_rate_div : this.params.wobble2_rate_div);
    const dest = Math.round(idx === 0 ? this.params.wobble1_dest : this.params.wobble2_dest);
    const depth = Number(idx === 0 ? this.params.wobble1_depth : this.params.wobble2_depth) || 0;

    document.querySelectorAll('#mseg-jam-rates button[data-div]').forEach((b) => {
      b.classList.toggle('is-active', parseInt(b.dataset.div, 10) === rateDiv);
    });
    document.querySelectorAll('#mseg-jam-dests button[data-dest]').forEach((b) => {
      b.classList.toggle('is-active', parseInt(b.dataset.dest, 10) === dest);
    });
    const dInp = document.getElementById('slider-mseg-depth');
    const dVal = document.getElementById('val-mseg-depth');
    if (dInp) dInp.value = String(depth);
    if (dVal) dVal.textContent = `${Math.round(depth * 100)}%`;
  }

  // ==========================================================================
  // Lab Viewport Tabs, Contextual Toolbars, and Synthesis Deck Tabs
  // ==========================================================================
  _initTabsAndToolbars() {
    // Hero Lab Viewport 4 Tabs
    const labTabs = document.getElementById('lab-view-tabs');
    if (labTabs) {
      labTabs.addEventListener('click', (e) => {
        const tab = e.target.closest('.hx-tab[data-view]');
        if (!tab) return;
        const targetView = tab.dataset.view;
        labTabs.querySelectorAll('.hx-tab').forEach((t) => {
          const active = t === tab;
          t.classList.toggle('is-active', active);
          t.setAttribute('aria-selected', String(active));
        });
        document.querySelectorAll('.hx-lab-view').forEach((v) => {
          v.classList.toggle('is-hidden', v.id !== `view-${targetView}`);
        });
        document.querySelectorAll('.hx-lab-tools').forEach((tb) => {
          tb.classList.toggle('is-hidden', tb.dataset.toolsFor !== targetView);
        });
      });
    }

    // Synthesis Deck 4 Tabs
    const deckTabs = document.getElementById('synth-deck-tabs');
    if (deckTabs) {
      deckTabs.addEventListener('click', (e) => {
        const tab = e.target.closest('.hx-tab[data-deck]');
        if (!tab) return;
        const targetDeck = tab.dataset.deck;
        deckTabs.querySelectorAll('.hx-tab').forEach((t) => {
          const active = t === tab;
          t.classList.toggle('is-active', active);
          t.setAttribute('aria-selected', String(active));
        });
        document.querySelectorAll('.hx-deck-pane').forEach((p) => {
          p.classList.toggle('is-hidden', p.id !== `deck-${targetDeck}`);
        });
      });
    }

    // Spectrum 64 toolbar
    const btnScope = document.getElementById('btn-spec-scope-toggle');
    btnScope?.addEventListener('click', () => {
      const next = !this.spectral.showScope;
      this.spectral.setShowScope(next);
      btnScope.classList.toggle('is-active', next);
    });
    document.getElementById('btn-spec-mask-reset')?.addEventListener('click', () => {
      this.spectral.resetMask(true);
    });

    // Wobble MSEG & Drawable Sample Curve toolbar
    const switchMsegTarget = (target) => {
      this.mseg.setEditTarget(target);
      const isCurveMode = target === 'pitch' || target === 'amp';
      document.querySelectorAll('#mseg-target-group button[data-target]').forEach((b) => {
        b.classList.toggle('is-active', b.dataset.target === target);
      });
      document.getElementById('mseg-oneshot-group')?.classList.toggle('is-hidden', isCurveMode);
      document.getElementById('mseg-preset-group')?.classList.toggle('is-hidden', isCurveMode);
      document.getElementById('btn-mseg-curves-toggle')?.classList.toggle('is-hidden', isCurveMode);
      document.getElementById('mseg-jam-bar')?.classList.toggle('is-hidden', isCurveMode);
      document.getElementById('mseg-curve-slot-group')?.classList.toggle('is-hidden', !isCurveMode);
      if (!isCurveMode) {
        const idx = target === 'wob2' ? 1 : 0;
        this._syncMsegOneShotButtons();
        this._highlightMsegPreset(Math.round(idx === 0 ? this.params.wobble1_shape : this.params.wobble2_shape));
        this._syncRhythmJamBar();
      }
    };

    const msegTarget = document.getElementById('mseg-target-group');
    msegTarget?.addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-target]');
      if (!btn) return;
      switchMsegTarget(btn.dataset.target);
    });

    const msegCurveSlot = document.getElementById('mseg-curve-slot-group');
    msegCurveSlot?.addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-curve-slot]');
      if (!btn) return;
      const slot = parseInt(btn.dataset.curveSlot, 10);
      this.mseg.setCurveSlot(slot);
      msegCurveSlot.querySelectorAll('button').forEach((b) => b.classList.toggle('is-active', b === btn));
    });

    document.getElementById('btn-mseg-undo')?.addEventListener('click', () => {
      this.mseg.undoActiveCurve(true);
    });

    document.getElementById('btn-mseg-reset')?.addEventListener('click', () => {
      const isCurveMode = this.mseg.editTarget === 'pitch' || this.mseg.editTarget === 'amp';
      const activeShape = Math.round(this.mseg.activeIndex === 0 ? this.params.wobble1_shape : this.params.wobble2_shape);
      this.mseg.resetActiveCurve(activeShape, true);
      if (!isCurveMode) {
        this._highlightMsegPreset(activeShape);
      }
    });

    // Sample Lab toolbar: 1-Click Active Source + Edit Curves shortcut + Inline Shaper Strip
    const sampleSrcGrp = document.getElementById('sample-source-group');
    sampleSrcGrp?.addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-src]');
      if (!btn) return;
      this.setParam('base_spectrum', parseInt(btn.dataset.src, 10), true, true);
    });

    document.getElementById('btn-sample-edit-curves')?.addEventListener('click', () => {
      document.querySelector('#lab-view-tabs .hx-tab[data-view="mseg"]')?.click();
      switchMsegTarget('pitch');
    });

    document.querySelectorAll('#sample-shaper-bar input[data-mirror-param]').forEach((inp) => {
      const pid = inp.dataset.mirrorParam;
      inp.addEventListener('input', () => {
        this.setParam(pid, parseFloat(inp.value), true, true);
      });
      this._syncSampleShaperMirror(pid, this.params[pid]);
    });
    this._syncSampleSourceGroup(Math.round(this.params.base_spectrum));

    const msegOneShot = document.getElementById('mseg-oneshot-group');
    msegOneShot?.addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-oneshot]');
      if (!btn) return;
      const isOneShot = btn.dataset.oneshot === '1';
      this.mseg.setOneShot(this.mseg.activeIndex, isOneShot, true);
      this._syncMsegOneShotButtons();
    });

    const msegPresets = document.getElementById('mseg-preset-group');
    msegPresets?.addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-shape], button[data-rhythm]');
      if (!btn) return;
      const idx = this.mseg.activeIndex;
      if (btn.dataset.rhythm) {
        this.mseg.setRhythmPreset(idx, btn.dataset.rhythm, true);
        msegPresets.querySelectorAll('button').forEach((b) => b.classList.toggle('is-active', b === btn));
      } else {
        const shape = parseInt(btn.dataset.shape, 10);
        this.mseg.setPresetShape(idx, shape, true);
        this._highlightMsegPreset(shape);
        this.setParam(idx === 0 ? 'wobble1_shape' : 'wobble2_shape', shape, true, true);
      }
    });

    // Rhythm Lab Quick Jam Bar (Rate Pills, Target Pills, Depth Slider)
    document.getElementById('mseg-jam-rates')?.addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-div]');
      if (!btn) return;
      const divIndex = parseInt(btn.dataset.div, 10);
      const idx = this.mseg.activeIndex;
      if (idx === 0) {
        this.triggerWobbleRateSwitch(divIndex, btn.textContent.trim());
      } else {
        this.setParam('wobble2_rate_div', divIndex, true, true);
        this.emitJuce('wobbleRateSwitch', { rateDiv: divIndex, rateLabel: btn.textContent.trim(), msegIndex: 1 });
      }
      this._syncRhythmJamBar();
    });

    document.getElementById('mseg-jam-dests')?.addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-dest]');
      if (!btn) return;
      const destIndex = parseInt(btn.dataset.dest, 10);
      const idx = this.mseg.activeIndex;
      this.setParam(idx === 0 ? 'wobble1_dest' : 'wobble2_dest', destIndex, true, true);
      this._syncRhythmJamBar();
    });

    const msegDepthSlider = document.getElementById('slider-mseg-depth');
    msegDepthSlider?.addEventListener('input', () => {
      const idx = this.mseg.activeIndex;
      this.setParam(idx === 0 ? 'wobble1_depth' : 'wobble2_depth', parseFloat(msegDepthSlider.value), true, true);
      this._syncRhythmJamBar();
    });
    this._syncRhythmJamBar();
    this._updateMotionMacroSublabel();

    const btnCurves = document.getElementById('btn-mseg-curves-toggle');
    btnCurves?.addEventListener('click', () => {
      const next = !this.mseg.showExtractedCurves;
      this.mseg.setShowExtractedCurves(next);
      btnCurves.classList.toggle('is-active', next);
    });

    // Groove Sequencer toolbar
    const seqEditMode = document.getElementById('seq-edit-mode');
    seqEditMode?.addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-edit]');
      if (!btn) return;
      this.sequencer.setEditMode(btn.dataset.edit);
      seqEditMode.querySelectorAll('button').forEach((b) => b.classList.toggle('is-active', b === btn));
    });

    document.getElementById('btn-euclid-apply')?.addEventListener('click', () => {
      const lane = parseInt(document.getElementById('euclid-lane')?.value || '2', 10);
      const pulses = parseInt(document.getElementById('euclid-pulses')?.value || '5', 10);
      const rot = parseInt(document.getElementById('euclid-rot')?.value || '0', 10);
      this.sequencer.applyEuclidean(lane, pulses, rot, true);
    });

    document.getElementById('btn-seq-clear')?.addEventListener('click', () => {
      this.sequencer.clearAll(true);
    });
  }

  _syncFoleyArchetypeStrip(val) {
    const strip = document.getElementById('foley-archetype-strip');
    if (!strip) return;
    const zone = getFoleyZoneIndex(val);
    strip.querySelectorAll('button[data-zone]').forEach((b) => {
      b.classList.toggle('is-active', parseInt(b.dataset.zone, 10) === zone);
    });
  }

  _syncSampleSourceGroup(specVal) {
    const grp = document.getElementById('sample-source-group');
    if (!grp) return;
    grp.querySelectorAll('button[data-src]').forEach((b) => {
      const src = parseInt(b.dataset.src, 10);
      const match = (src === 0) ? (specVal < 5) : (specVal === src);
      b.classList.toggle('is-active', match);
    });
  }

  _syncSampleShaperMirror(paramId, val) {
    const inp = document.querySelector(`#sample-shaper-bar input[data-mirror-param="${paramId}"]`);
    if (inp) inp.value = String(val);
    const out = document.querySelector(`#sample-shaper-bar [data-mirror-val="${paramId}"]`);
    if (out) {
      out.textContent = (paramId === 'frame_speed') ? `${Number(val).toFixed(2)}x` : `${Math.round(Number(val) * 100)}%`;
    }
  }

  _syncMsegOneShotButtons() {
    const group = document.getElementById('mseg-oneshot-group');
    if (!group) return;
    const isOne = this.mseg.oneShot[this.mseg.activeIndex];
    group.querySelectorAll('button[data-oneshot]').forEach((b) => {
      b.classList.toggle('is-active', (b.dataset.oneshot === '1') === isOne);
    });
  }

  _highlightMsegPreset(shape) {
    const group = document.getElementById('mseg-preset-group');
    if (!group) return;
    group.querySelectorAll('button').forEach((b) => {
      const isMatch = b.dataset.shape !== undefined && parseInt(b.dataset.shape, 10) === shape;
      b.classList.toggle('is-active', isMatch);
    });
  }

  // ==========================================================================
  // Top Bar: Draggable BPM, Tap Tempo, Presets, A/B, REC WAV, Export 4-Bar, UI Native
  // ==========================================================================
  _initTopBarControls() {
    // Populate 24 Factory Presets
    const presetSel = document.getElementById('select-preset');
    if (presetSel) {
      this._populatePresetSelect(FACTORY_PRESETS, 0);
      presetSel.addEventListener('change', () => {
        this._selectPreset(parseInt(presetSel.value, 10));
      });
    }
    document.getElementById('btn-preset-prev')?.addEventListener('click', () => {
      if (!presetSel || !presetSel.options.length) return;
      const prev = (presetSel.selectedIndex - 1 + presetSel.options.length) % presetSel.options.length;
      presetSel.selectedIndex = prev;
      this._selectPreset(parseInt(presetSel.value, 10));
    });
    document.getElementById('btn-preset-next')?.addEventListener('click', () => {
      if (!presetSel || !presetSel.options.length) return;
      const next = (presetSel.selectedIndex + 1) % presetSel.options.length;
      presetSel.selectedIndex = next;
      this._selectPreset(parseInt(presetSel.value, 10));
    });

    // 1-Click Reload Current Sound Patch (↺) — keeps user's sequencer pattern intact
    document.getElementById('btn-preset-reload')?.addEventListener('click', () => {
      this.releaseAllHeldNotes(false);
      this.emitJuce('paramChange', { id: 'resetPreset', value: 1 });
      if (!this.isJuce) {
        for (const [id, spec] of Object.entries(PARAM_SPECS)) {
          if (id === 'power_state' || id === 'seq_playing' || id === 'master_bpm' || id === 'master_swing') continue;
          this.setParam(id, spec.def, false, true);
        }
        this.spectral.resetMask(false);
        this.sampleLab.setRawConfig({
          rawBlend: 0.0, combineMode: 0, fxSend: 1.0,
          loopEnabled: false, loopB: false, keyTrack: true, keyTrackB: true,
          gainA: 1.0, gainB: 1.0, tuneA: 0.0, tuneB: 0.0, swapRoles: false,
          vocFocus: 0.65, vocShift: 0.0, vocGrit: 0.25
        }, false);
        this.updateControlActivityState();
      }
    });

    // 1-Click Blank Plugin Reset (INIT)
    document.getElementById('btn-plugin-init')?.addEventListener('click', () => {
      this.releaseAllHeldNotes(false);
      this.emitJuce('paramChange', { id: 'resetInit', value: 1 });
      if (!this.isJuce) {
        if (presetSel && presetSel.options.length > 0) {
          presetSel.selectedIndex = presetSel.options.length - 1;
        }
        for (const [id, spec] of Object.entries(PARAM_SPECS)) {
          if (id === 'power_state') continue;
          this.setParam(id, spec.def, false, true);
        }
        this.spectral.resetMask(false);
        this.sampleLab.updateSlotState({ slot: 0, loaded: false, name: 'ANALYTICAL SAW / DROP AUDIO', f0Hz: 55.0, isModal: false, error: '' });
        this.sampleLab.updateSlotState({ slot: 1, loaded: false, name: 'MODAL CHLADNI / DROP AUDIO', f0Hz: 110.0, isModal: true, error: '' });
        this.sampleLab.setRawConfig({
          rawBlend: 0.0, combineMode: 0, fxSend: 1.0,
          loopEnabled: false, loopB: false, keyTrack: true, keyTrackB: true,
          gainA: 1.0, gainB: 1.0, tuneA: 0.0, tuneB: 0.0, swapRoles: false,
          vocFocus: 0.65, vocShift: 0.0, vocGrit: 0.25
        }, false);
        this.sequencer.clearAll(false);
        this.sequencer.clearCapturedSlots();
        this.updateControlActivityState();
      }
    });

    // Draggable BPM + Double-click entry
    const bpmWidget = document.getElementById('bpm-widget');
    const bpmVal = document.getElementById('bpm-value');
    const bpmInput = document.getElementById('bpm-input');
    if (bpmWidget && bpmVal && bpmInput) {
      let dragging = false;
      let startY = 0;
      let startBpm = 140;

      bpmWidget.addEventListener('pointerdown', (e) => {
        if (e.target.closest('button') || e.target === bpmInput || e.button !== 0) return;
        e.preventDefault();
        dragging = true;
        startY = e.clientY;
        startBpm = this.params.master_bpm;
        try { bpmWidget.setPointerCapture(e.pointerId); } catch (_) {}
      });
      bpmWidget.addEventListener('pointermove', (e) => {
        if (!dragging) return;
        const scale = e.shiftKey ? 0.1 : 0.5;
        const next = Math.max(60, Math.min(200, Math.round((startBpm + (startY - e.clientY) * scale) * 2) / 2));
        this.setParam('master_bpm', next, true, true);
      });
      const stopBpm = (e) => {
        if (!dragging) return;
        dragging = false;
        try { bpmWidget.releasePointerCapture(e.pointerId); } catch (_) {}
      };
      bpmWidget.addEventListener('pointerup', stopBpm);
      bpmWidget.addEventListener('pointercancel', stopBpm);

      bpmWidget.addEventListener('dblclick', (e) => {
        if (e.target.closest('button')) return;
        bpmInput.value = this.params.master_bpm.toFixed(1);
        bpmInput.style.display = 'block';
        bpmVal.style.display = 'none';
        bpmInput.focus();
        bpmInput.select();
      });

      const commitBpm = () => {
        if (bpmInput.style.display === 'none') return;
        const parsed = parseFloat(bpmInput.value);
        if (Number.isFinite(parsed)) this.setParam('master_bpm', parsed, true, true);
        bpmInput.style.display = 'none';
        bpmVal.style.display = '';
      };
      bpmInput.addEventListener('keydown', (e) => {
        e.stopPropagation();
        if (e.key === 'Enter') commitBpm();
        else if (e.key === 'Escape') { bpmInput.style.display = 'none'; bpmVal.style.display = ''; }
      });
      bpmInput.addEventListener('blur', commitBpm);
    }

    // Tap Tempo
    document.getElementById('btn-tap-tempo')?.addEventListener('click', () => {
      const now = performance.now();
      if (this.tapTimes.length && now - this.tapTimes[this.tapTimes.length - 1] > 2000) {
        this.tapTimes = [];
      }
      this.tapTimes.push(now);
      if (this.tapTimes.length > 5) this.tapTimes.shift();
      if (this.tapTimes.length >= 2) {
        let sum = 0;
        for (let i = 1; i < this.tapTimes.length; i++) sum += this.tapTimes[i] - this.tapTimes[i - 1];
        const avgMs = sum / (this.tapTimes.length - 1);
        const bpm = Math.max(60, Math.min(200, Math.round((60000 / avgMs) * 2) / 2));
        this.setParam('master_bpm', bpm, true, true);
      }
    });

    // A/B Compare Toggle & Copy
    const abLbl = document.getElementById('ab-slot-label');
    document.getElementById('btn-ab-toggle')?.addEventListener('click', () => {
      this.activeBuffer = this.activeBuffer === 'A' ? 'B' : 'A';
      if (abLbl) abLbl.textContent = this.activeBuffer;
      const src = this.activeBuffer === 'A' ? this.bufferA : this.bufferB;
      for (const [id, val] of Object.entries(src)) {
        this.setParam(id, val, true, true);
      }
    });

    document.getElementById('btn-ab-copy')?.addEventListener('click', () => {
      if (this.activeBuffer === 'A') this.bufferB = { ...this.bufferA };
      else this.bufferA = { ...this.bufferB };
    });

    // REC WAV
    document.getElementById('btn-rec-wav')?.addEventListener('click', () => {
      if (!this.isRecording) {
        this.emitJuce('startRecording', {});
        if (!this.isJuce) this._setRecordingUI(true);
      } else {
        this.emitJuce('stopRecording', {});
        if (!this.isJuce) this._setRecordingUI(false);
      }
    });

    // EXPORT 4-BAR
    const exportBtn = document.getElementById('btn-export-loop');
    exportBtn?.addEventListener('click', () => {
      this.emitJuce('exportLoop', { bars: 4, bpm: this.params.master_bpm });
      const span = exportBtn.querySelector('span');
      if (span) {
        span.textContent = 'EXPORTING...';
        setTimeout(() => { span.textContent = 'EXPORT 4-BAR'; }, 1200);
      }
    });

    // UI: NATIVE switch
    document.getElementById('btn-ui-native')?.addEventListener('click', () => {
      this.emitJuce('paramChange', { id: 'switchToNativeUI', value: 1 });
    });
  }

  _populatePresetSelect(list, selectedIndex = 0) {
    const sel = document.getElementById('select-preset');
    if (!sel || !Array.isArray(list) || !list.length) return;
    sel.innerHTML = '';
    list.forEach((item, i) => {
      const opt = document.createElement('option');
      const idx = typeof item === 'object' && item !== null && Number.isFinite(item.index) ? item.index : i;
      const name = typeof item === 'object' && item !== null ? (item.name || `Preset ${i + 1}`) : String(item);
      opt.value = String(idx);
      opt.textContent = name;
      sel.appendChild(opt);
    });
    if (selectedIndex >= 0 && selectedIndex < sel.options.length) {
      sel.selectedIndex = selectedIndex;
    }
  }

  _selectPreset(idx) {
    this.releaseAllHeldNotes(false);
    this.emitJuce('paramChange', { id: 'currentProgram', value: idx });
  }

  _setRecordingUI(recording) {
    this.isRecording = Boolean(recording);
    const btn = document.getElementById('btn-rec-wav');
    const led = document.getElementById('led-rec');
    const lbl = document.getElementById('rec-label');
    btn?.classList.toggle('is-recording', this.isRecording);
    led?.classList.toggle('is-recording', this.isRecording);
    if (lbl) lbl.textContent = this.isRecording ? 'STOP REC' : 'REC WAV';
  }

  // ==========================================================================
  // Performance Strip: Live Wobble Rate Switcher Pads
  // ==========================================================================
  _initWobbleRatePads() {
    const container = document.getElementById('wobble-rate-pads');
    if (!container) return;
    container.addEventListener('click', (e) => {
      const pad = e.target.closest('.hx-rate-pad');
      if (!pad) return;
      const divIndex = parseInt(pad.dataset.divIndex, 10);
      const rateLabel = pad.dataset.rate || '1/8';
      this.triggerWobbleRateSwitch(divIndex, rateLabel);
    });
    this._highlightRatePad(Math.round(this.params.wobble1_rate_div));
  }

  triggerWobbleRateSwitch(divIndex, rateLabel = '') {
    this._highlightRatePad(divIndex);
    this.setParam('wobble1_rate_div', divIndex, true, true);
    this.emitJuce('wobbleRateSwitch', { rateDiv: divIndex, rateLabel, msegIndex: 0 });
  }

  _highlightRatePad(divIndex) {
    const container = document.getElementById('wobble-rate-pads');
    if (!container) return;
    container.querySelectorAll('.hx-rate-pad').forEach((p) => {
      p.classList.toggle('is-active', parseInt(p.dataset.divIndex, 10) === divIndex);
    });
  }

  // ==========================================================================
  // Bottom Strip: 2-Octave Scale-Locked Keyboard + QWERTY + 4 Perc Trigger Pads
  // ==========================================================================
  _initKeyboardAndPercPads() {
    this._buildKeyboard();

    document.getElementById('btn-oct-down')?.addEventListener('click', () => {
      this.releaseAllHeldNotes(true);
      this.baseOctave = Math.max(0, this.baseOctave - 1);
      this._buildKeyboard();
    });
    document.getElementById('btn-oct-up')?.addEventListener('click', () => {
      this.releaseAllHeldNotes(true);
      this.baseOctave = Math.min(4, this.baseOctave + 1);
      this._buildKeyboard();
    });

    // 4 Tactile Micro-Percussion Trigger Pads
    document.querySelectorAll('.hx-perc-pad[data-lane]').forEach((pad) => {
      const lane = parseInt(pad.dataset.lane, 10);
      pad.addEventListener('pointerdown', (e) => {
        if (e.button !== 0) return;
        e.preventDefault();
        this.triggerPerc(lane, 0.95);
      });
    });

    // Stuck-note prevention: opening any OS native <select> popup or losing window focus
    // swallows subsequent keyup events in WebView2. Release any held notes proactively!
    const releaseOnSelectInteract = (e) => {
      const tgt = e.target;
      if (tgt && (tgt.tagName === 'SELECT' || (typeof tgt.closest === 'function' && tgt.closest('select')))) {
        this.releaseAllHeldNotes(true);
      }
    };
    document.addEventListener('pointerdown', releaseOnSelectInteract, true);
    document.addEventListener('mousedown', releaseOnSelectInteract, true);
    document.addEventListener('focus', releaseOnSelectInteract, true);

    window.addEventListener('blur', () => {
      this.releaseAllHeldNotes(true);
    });
    document.addEventListener('visibilitychange', () => {
      if (document.hidden) this.releaseAllHeldNotes(true);
    });

    // Global focus hygiene: release held notes + blur <select> immediately on change and <button> on click
    // so QWERTY musical keys & Spacebar are never hijacked by form controls
    document.addEventListener('change', (e) => {
      if (e.target && e.target.tagName === 'SELECT') {
        this.releaseAllHeldNotes(true);
        e.target.blur();
      }
    }, true);

    document.addEventListener('click', (e) => {
      const btn = e.target && typeof e.target.closest === 'function' ? e.target.closest('button') : null;
      if (btn) btn.blur();
    });

    const isTextEntryFocused = (el) => {
      if (!el) return false;
      if (el.tagName === 'TEXTAREA' || el.isContentEditable) return true;
      if (el.tagName === 'INPUT') {
        const t = (el.type || 'text').toLowerCase();
        return t === 'text' || t === 'number' || t === 'search' || t === 'email' || t === 'url' || t === 'password' || t === 'tel';
      }
      return false;
    };

    const blurNonTextControl = () => {
      const active = document.activeElement;
      if (active && active !== document.body && !isTextEntryFocused(active) && typeof active.blur === 'function') {
        active.blur();
      }
    };

    // Global QWERTY Keyboard & Hotkeys in CAPTURE PHASE so focused <select>/<button> never intercept them
    window.addEventListener('keydown', (e) => {
      if (isTextEntryFocused(document.activeElement) || isTextEntryFocused(e.target)) {
        return;
      }

      const isSynthKey =
        e.code === 'Space' ||
        Boolean(RATE_HOTKEYS[e.code]) ||
        e.code === 'F1' || e.code === 'F2' || e.code === 'F3' || e.code === 'F4' ||
        e.key === '-' || e.key === '_' || e.key === '=' || e.key === '+' ||
        this.keyNoteMap.has(e.code);

      if (!isSynthKey) return;

      blurNonTextControl();
      e.preventDefault();
      e.stopPropagation();

      if (e.repeat) return;

      // Spacebar toggles Play/Stop
      if (e.code === 'Space') {
        this.setParam('seq_playing', this.params.seq_playing > 0.5 ? 0 : 1, true, true);
        return;
      }

      // 1-6 Live Wobble Rate Switches
      if (RATE_HOTKEYS[e.code]) {
        const { div, label } = RATE_HOTKEYS[e.code];
        this.triggerWobbleRateSwitch(div, label);
        return;
      }

      // F1-F4 Perc Trigger Pads
      if (e.code === 'F1') { this.triggerPerc(0, 0.95); return; }
      if (e.code === 'F2') { this.triggerPerc(1, 0.92); return; }
      if (e.code === 'F3') { this.triggerPerc(2, 0.88); return; }
      if (e.code === 'F4') { this.triggerPerc(3, 0.90); return; }

      // Octave - / +
      if (e.key === '-' || e.key === '_') {
        this.releaseAllHeldNotes(true);
        this.baseOctave = Math.max(0, this.baseOctave - 1);
        this._buildKeyboard();
        return;
      }
      if (e.key === '=' || e.key === '+') {
        this.releaseAllHeldNotes(true);
        this.baseOctave = Math.min(4, this.baseOctave + 1);
        this._buildKeyboard();
        return;
      }

      // QWERTY Playable Keys (Z..M lower, Q..P upper) — quantize once & track exact sent MIDI
      const mapped = this.keyNoteMap.get(e.code);
      if (mapped !== undefined) {
        if (this.heldKeyNotes.has(e.code)) {
          this.noteOffExact(this.heldKeyNotes.get(e.code));
        }
        const sentMidi = this.noteOn(mapped, 0.9);
        this.heldKeyNotes.set(e.code, sentMidi);
      }
    }, true);

    window.addEventListener('keyup', (e) => {
      if (this.heldKeyNotes.has(e.code)) {
        const sentMidi = this.heldKeyNotes.get(e.code);
        this.heldKeyNotes.delete(e.code);
        e.preventDefault();
        e.stopPropagation();
        this.noteOffExact(sentMidi);
        return;
      }
      if (isTextEntryFocused(document.activeElement) || isTextEntryFocused(e.target)) {
        return;
      }
    }, true);
  }

  _quantizeToScale(midiNote) {
    const scaleIdx = Math.max(0, Math.min(SCALE_INTERVALS.length - 1, Math.round(this.params.scale_type)));
    const intervals = SCALE_INTERVALS[scaleIdx];
    const root = Math.round(this.params.root_note) % 12;
    const rel = ((midiNote - root) % 12 + 12) % 12;
    if (intervals.includes(rel)) return midiNote;
    // Snap to nearest lower/upper in-scale semitone
    let bestDelta = 12;
    for (const iv of intervals) {
      let d = iv - rel;
      if (d > 6) d -= 12;
      if (d < -6) d += 12;
      if (Math.abs(d) < Math.abs(bestDelta)) bestDelta = d;
    }
    return Math.max(12, Math.min(108, midiNote + bestDelta));
  }

  _buildKeyboard() {
    const kb = document.getElementById('hx-keyboard');
    if (!kb) return;
    kb.innerHTML = '';
    this.keyNoteMap.clear();

    const baseMidi = (this.baseOctave + 1) * 12; // baseOctave=1 -> MIDI 24 (C1)
    const octRead = document.getElementById('oct-readout');
    if (octRead) octRead.textContent = `${formatMidiNote(baseMidi)} – ${formatMidiNote(baseMidi + 24)}`;

    // 2 full octaves: 25 semitones (C .. C+24) => 15 white keys, 10 black keys
    const isBlack = (semi) => [1, 3, 6, 8, 10].includes(semi % 12);
    const qwertyBySemi = new Map();
    for (const m of [...QWERTY_LOWER, ...QWERTY_UPPER]) {
      if (m.label && m.semi <= 24) {
        qwertyBySemi.set(m.semi, m.label);
        this.keyNoteMap.set(m.code, baseMidi + m.semi);
      }
    }

    const whiteSemis = [];
    for (let s = 0; s <= 24; s++) {
      if (!isBlack(s)) whiteSemis.push(s);
    }

    const whiteCount = whiteSemis.length; // 15
    whiteSemis.forEach((semi) => {
      const midi = baseMidi + semi;
      const key = document.createElement('div');
      key.className = 'hx-key-white';
      key.dataset.midi = String(midi);
      const qLabel = qwertyBySemi.get(semi) || '';
      key.innerHTML = `
        ${qLabel ? `<span class="hx-key-qwerty">${qLabel}</span>` : ''}
        <span class="hx-key-note">${formatMidiNote(midi)}</span>
      `;
      this._bindKeyPointer(key, midi);
      kb.appendChild(key);
    });

    // Position black keys proportionally over white keys
    let whiteIdx = 0;
    for (let s = 0; s <= 24; s++) {
      if (!isBlack(s)) {
        whiteIdx++;
        continue;
      }
      const midi = baseMidi + s;
      const key = document.createElement('div');
      key.className = 'hx-key-black';
      key.dataset.midi = String(midi);
      const leftPct = ((whiteIdx - 0.34) / whiteCount) * 100;
      const widthPct = (0.68 / whiteCount) * 100;
      key.style.left = `${leftPct.toFixed(3)}%`;
      key.style.width = `${widthPct.toFixed(3)}%`;
      const qLabel = qwertyBySemi.get(s) || '';
      key.innerHTML = qLabel ? `<span class="hx-key-qwerty">${qLabel}</span>` : '';
      this._bindKeyPointer(key, midi);
      kb.appendChild(key);
    }

    this._updateKeyboardScaleHighlight();
  }

  _bindKeyPointer(el, rawMidi) {
    let activeNote = null;
    el.addEventListener('pointerdown', (e) => {
      if (e.button !== 0) return;
      e.preventDefault();
      activeNote = this.noteOn(rawMidi, 0.92);
      try { el.setPointerCapture(e.pointerId); } catch (_) {}
    });
    const release = (e) => {
      if (activeNote === null) return;
      const sent = activeNote;
      activeNote = null;
      if (this.activeNotes.has(sent)) {
        this.noteOffExact(sent);
      }
      try { el.releasePointerCapture(e.pointerId); } catch (_) {}
    };
    el.addEventListener('pointerup', release);
    el.addEventListener('pointercancel', release);
  }

  _updateKeyboardScaleHighlight() {
    const kb = document.getElementById('hx-keyboard');
    if (!kb) return;
    const scaleIdx = Math.max(0, Math.min(SCALE_INTERVALS.length - 1, Math.round(this.params.scale_type)));
    const intervals = SCALE_INTERVALS[scaleIdx];
    const root = Math.round(this.params.root_note) % 12;

    kb.querySelectorAll('[data-midi]').forEach((el) => {
      const midi = parseInt(el.dataset.midi, 10);
      const rel = ((midi - root) % 12 + 12) % 12;
      const inScale = intervals.includes(rel);
      el.classList.toggle('is-in-scale', inScale);
      el.classList.toggle('is-out-of-scale', !inScale);
      el.classList.toggle('is-root', rel === 0);
    });
  }

  noteOn(rawMidi, velocity = 0.9) {
    const midi = this._quantizeToScale(rawMidi);
    this.activeNotes.add(midi);
    this._setKeyActiveClass(midi, true);
    this.emitJuce('noteEvent', { type: 'noteOn', isOn: true, note: midi, midi, velocity });
    return midi;
  }

  noteOffExact(sentMidi) {
    if (!Number.isFinite(sentMidi)) return;
    const midi = Math.round(sentMidi);
    this.activeNotes.delete(midi);
    this._setKeyActiveClass(midi, false);
    this.emitJuce('noteEvent', { type: 'noteOff', isOn: false, note: midi, midi, velocity: 0 });
  }

  noteOff(rawMidi) {
    this.noteOffExact(rawMidi);
  }

  releaseAllHeldNotes(onlyIfHeld = false) {
    const hadHeld =
      this.heldKeyNotes.size > 0 ||
      this.activeNotes.size > 0 ||
      this._vocAuditionMidi !== null ||
      (Array.isArray(this._auditionMidi) && (this._auditionMidi[0] !== null || this._auditionMidi[1] !== null));

    this.heldKeyNotes.clear();
    this.activeNotes.clear();
    this._vocAuditionMidi = null;
    if (Array.isArray(this._auditionMidi)) {
      this._auditionMidi[0] = null;
      this._auditionMidi[1] = null;
    }
    this._lastTelemetryNote = -1;

    document.querySelectorAll('#hx-keyboard [data-midi].is-active').forEach((el) => {
      el.classList.remove('is-active');
    });
    document.querySelectorAll('[data-audition-slot].is-playing, [data-audition-voc].is-playing').forEach((el) => {
      el.classList.remove('is-playing');
    });

    if (!onlyIfHeld || hadHeld) {
      this.emitJuce('noteEvent', { type: 'allNotesOff' });
    }
  }

  _setKeyActiveClass(midi, active) {
    const el = document.querySelector(`#hx-keyboard [data-midi="${midi}"]`);
    if (el) el.classList.toggle('is-active', active);
  }

  triggerPerc(lane, velocity = 0.92) {
    const l = Math.max(0, Math.min(3, lane | 0));
    this._mockPercHit[l] = 1.0;
    this._flashPercPad(l, true);
    setTimeout(() => this._flashPercPad(l, false), 115);
    this.emitJuce('percTrigger', { lane: l, velocity });
  }

  _flashPercPad(lane, hit) {
    const pad = document.getElementById(`pad-perc-${lane}`);
    if (pad) pad.classList.toggle('is-hit', hit);
  }

  // ==========================================================================
  // Hydrate Initial Params + JUCE WebView2 IPC Listeners
  // ==========================================================================
  _hydrateInitialParams() {
    const initial = typeof window !== 'undefined' ? window.__JUCE_INITIAL_PARAMS__ : null;
    if (initial && typeof initial === 'object') {
      for (const [id, val] of Object.entries(initial)) {
        if (PARAM_SPECS[id]) {
          this.setParam(id, Number(val), false, true);
        }
      }
      this.bufferA = { ...this.params };
    }
  }

  _initJuceBridge() {
    if (typeof window === 'undefined') return;

    const attach = () => {
      const backend = window.__JUCE__?.backend;
      if (!backend || this._juceBound) return;
      this._juceBound = true;

      if (typeof backend.addEventListener === 'function') {
        // 1. paramUpdate
        backend.addEventListener('paramUpdate', (data) => {
          if (!data || typeof data !== 'object') return;
          if (data.params && typeof data.params === 'object') {
            for (const [k, v] of Object.entries(data.params)) {
              if (PARAM_SPECS[k]) this.setParam(k, v, false, true);
            }
            return;
          }
          const targetId = data.id || data.webId;
          if (targetId === 'currentProgram' || targetId === 'preset') {
            const sel = document.getElementById('select-preset');
            const idx = Math.round(Number(data.value) || 0);
            if (sel && idx >= 0 && idx < sel.options.length) sel.selectedIndex = idx;
            return;
          }
          if (targetId && PARAM_SPECS[targetId]) {
            this.setParam(targetId, data.value, false, true);
          }
        });

        // 2. presetList
        backend.addEventListener('presetList', (data) => {
          if (!data) return;
          const list = Array.isArray(data) ? data : data.presets;
          const curIdx = typeof data.currentIndex === 'number' ? data.currentIndex : 0;
          if (Array.isArray(list)) this._populatePresetSelect(list, curIdx);
        });

        // 3. telemetryFrame
        backend.addEventListener('telemetryFrame', (frame) => {
          this._applyTelemetryFrame(frame);
        });

        // 4. sampleSlotState
        backend.addEventListener('sampleSlotState', (data) => {
          if (!data) return;
          this.sampleLab.updateSlotState(data);
          if (data.pitchCurveSemi || data.ampCurve) {
            this.mseg.setExtractedCurves(data.pitchCurveSemi, data.ampCurve, data.slot === 1 ? 1 : 0);
          }
        });

        // 5. seqState / groovePatternState (sparse 32-bar & legacy dense)
        backend.addEventListener('seqState', (data) => {
          this.sequencer.applyStateFromBackend(data);
        });
        backend.addEventListener('groovePatternState', (data) => {
          this.sequencer.applyStateFromBackend(data);
        });

        // 6. msegState
        backend.addEventListener('msegState', (data) => {
          if (!data || typeof data !== 'object') return;
          const idx = data.index === 1 ? 1 : 0;
          this.mseg.setCurveData(idx, data.nodes, data.oneShot);
          if (idx === this.mseg.activeIndex) this._syncMsegOneShotButtons();
        });

        // 7. recordingState
        backend.addEventListener('recordingState', (data) => {
          if (!data) return;
          this._setRecordingUI(Boolean(data.recording));
        });

        // 8. rawSampleConfigState
        backend.addEventListener('rawSampleConfigState', (data) => {
          if (!data) return;
          this.sampleLab.setRawConfig(data, false);
          this.updateControlActivityState();
        });
      }

      // Request full state sync from C++ backend on boot
      this.emitJuce('paramChange', { id: 'requestSync', value: 0 });
    };

    if (window.__JUCE__?.backend) {
      attach();
    } else {
      let tries = 0;
      const poll = setInterval(() => {
        tries++;
        if (window.__JUCE__?.backend) {
          clearInterval(poll);
          attach();
        } else if (tries >= 80) {
          clearInterval(poll);
        }
      }, 50);
    }
  }

  _applyTelemetryFrame(frame) {
    if (!frame || typeof frame !== 'object') return;

    const pL = decodeFloatArray(frame.partialEnergyL, 64, false);
    const pR = decodeFloatArray(frame.partialEnergyR, 64, false);
    const sL = decodeFloatArray(frame.scopeL, 256, true);
    const sR = decodeFloatArray(frame.scopeR, 256, true);
    this.spectral.updateTelemetry(pL, pR, sL, sR);

    const w1Val = Number(frame.wobble1Value) || 0;
    const w1Ph  = Number(frame.wobble1Phase) || 0;
    const w2Val = Number(frame.wobble2Value) || 0;
    const w2Ph  = Number(frame.wobble2Phase) || 0;
    const peakRms = Math.max(Number(frame.outputRmsL) || 0, Number(frame.outputRmsR) || 0);
    const activeVoices = Number(frame.activeBassVoices) || 0;
    const isActive = Boolean(frame.seqPlaying)
      || activeVoices > 0
      || this.activeNotes.size > 0
      || (!frame.isIdle && peakRms > 0.001);
    this.mseg.updatePlayhead(w1Ph, w1Val, w2Ph, w2Val, isActive);

    if (typeof frame.lorenzNormX === 'number' && isActive) {
      this.sampleLab.pushLorenzPoint(frame.lorenzNormX, frame.lorenzNormY || 0, frame.lorenzNormZ || 0);
    }

    // Live knob modulation halo arcs (zeroed cleanly when idle)
    this._updateModHalos(isActive ? w1Val : 0.5, isActive ? w2Val : 0.5, Number(frame.duckGainReduction) || 0);

    // Perc pad activity illumination
    if (Array.isArray(frame.percActivity)) {
      for (let i = 0; i < 4; i++) {
        this._flashPercPad(i, (frame.percActivity[i] || 0) > 0.12);
      }
    }

    // Sequencer step playhead & telemetry pills
    const step = Number.isFinite(frame.currentSeqStep) ? frame.currentSeqStep : -1;
    this.sequencer.setPlayhead(frame.seqPlaying ? step : -1);

    const pillStep = document.querySelector('#pill-step strong');
    if (pillStep) pillStep.textContent = frame.seqPlaying && step >= 0 ? String((step % 16) + 1).padStart(2, '0') : '--';

    const pillOtt = document.querySelector('#pill-ott strong');
    if (pillOtt && Number.isFinite(frame.ottGainReductionDb)) {
      const ottClean = Math.abs(frame.ottGainReductionDb) < 0.05 ? 0.0 : frame.ottGainReductionDb;
      pillOtt.textContent = `${ottClean.toFixed(1)}dB`;
    }

    const pillDuck = document.querySelector('#pill-duck strong');
    if (pillDuck && Number.isFinite(frame.duckGainReduction)) {
      pillDuck.textContent = `${Math.round(frame.duckGainReduction * 100)}%`;
    }

    // Stereo master meters
    const mL = document.getElementById('meter-out-l');
    const mR = document.getElementById('meter-out-r');
    if (mL && Number.isFinite(frame.outputRmsL)) mL.style.width = `${Math.min(100, Math.round(frame.outputRmsL * 115))}%`;
    if (mR && Number.isFinite(frame.outputRmsR)) mR.style.width = `${Math.min(100, Math.round(frame.outputRmsR * 115))}%`;

    // Highlight active played MIDI note on bottom keyboard
    if (Number.isFinite(frame.activeMidiNote) && frame.activeMidiNote >= 0) {
      if (this._lastTelemetryNote !== frame.activeMidiNote) {
        if (this._lastTelemetryNote >= 0 && !this.activeNotes.has(this._lastTelemetryNote)) {
          this._setKeyActiveClass(this._lastTelemetryNote, false);
        }
        this._setKeyActiveClass(frame.activeMidiNote, true);
        this._lastTelemetryNote = frame.activeMidiNote;
      }
    } else if (this._lastTelemetryNote >= 0) {
      if (!this.activeNotes.has(this._lastTelemetryNote)) {
        this._setKeyActiveClass(this._lastTelemetryNote, false);
      }
      this._lastTelemetryNote = -1;
    }
  }

  _updateModHalos(w1Val, w2Val, duckGR) {
    const destMap = [
      'spec_cutoff', 'formant_vowel', 'morph_ab', 'frame_position',
      'spectral_fm_depth', 'zdf_cutoff', 'modal_warp', 'bass_level'
    ];
    for (const key of destMap) {
      this.knobs[key]?.setModulation(0);
    }

    const d1 = destMap[Math.round(this.params.wobble1_dest)] || 'spec_cutoff';
    const d2 = destMap[Math.round(this.params.wobble2_dest)] || 'formant_vowel';
    const w1Depth = this.params.wobble1_depth * (0.35 + this.params.macro_wobble * 0.65);
    const w2Depth = this.params.wobble2_depth;

    this.knobs[d1]?.setModulation((w1Val - 0.5) * w1Depth);
    if (d2 !== d1) this.knobs[d2]?.setModulation((w2Val - 0.5) * w2Depth);
    this.knobs.macro_wobble?.setModulation((w1Val - 0.5) * 0.4);
    this.knobs.kick_duck_amount?.setModulation(-duckGR * 0.7);
  }

  // ==========================================================================
  // 60 FPS Render Loop (+ Graceful Browser-Standalone Preview Telemetry)
  // ==========================================================================
  _stepMockTelemetry(dt) {
    this._mockTime += dt;
    const powered = this.params.power_state > 0.5;
    const playing = this.params.seq_playing > 0.5;
    const bpm = this.params.master_bpm || 140;
    const beatsPerSec = bpm / 60.0;

    // Rate division cycles/beat lookup matching RateDivision enum
    const divRates = [0.0625, 0.125, 0.25, 0.5, 0.75, 1.0, 0.6667, 1.5, 2.0, 1.3333, 3.0, 4.0, 6.0, 8.0, 16.0, 0];
    const r1 = divRates[Math.round(this.params.wobble1_rate_div)] || 2.0;
    const r2 = divRates[Math.round(this.params.wobble2_rate_div)] || 1.0;
    const hz1 = r1 > 0 ? beatsPerSec * r1 : this.params.wobble1_free_hz;
    const hz2 = r2 > 0 ? beatsPerSec * r2 : 1.0;

    const ph1 = (this._mockTime * hz1) % 1.0;
    const ph2 = (this._mockTime * hz2) % 1.0;
    const w1 = this.mseg.evaluate(0, ph1);
    const w2 = this.mseg.evaluate(1, ph2);

    const activePlay = playing && powered;
    if (activePlay && !this._mockWasPlaying) {
      const startBar = Math.max(0, Math.min((this.sequencer.pattern.numBars || 1) - 1, this.sequencer.selectedBar || 0));
      this._mockStep = startBar * 16;
      this._mockStepAcc = 0;
    }
    this._mockWasPlaying = activePlay;

    if (activePlay) {
      this._mockStepAcc += dt * beatsPerSec * 4.0; // 16th notes
      const mockMod = Math.max(16, (this.sequencer.pattern.numBars || 1) * 16);
      while (this._mockStepAcc >= 1.0) {
        this._mockStepAcc -= 1.0;
        if (this.sequencer.loopSingleBar) {
          const barStart = Math.max(0, Math.min((this.sequencer.pattern.numBars || 1) - 1, this.sequencer.selectedBar || 0)) * 16;
          const local = ((this._mockStep - barStart) % 16 + 16) % 16;
          this._mockStep = barStart + ((local + 1) % 16);
        } else {
          this._mockStep = (this._mockStep + 1) % mockMod;
        }
        for (let l = 0; l < 4; l++) {
          const len = this.sequencer.pattern.percLaneLength[l] || 16;
          if (this.sequencer.pattern.perc[l][this._mockStep % len]?.active) {
            this._mockPercHit[l] = 1.0;
          }
        }
      }
    }
    for (let l = 0; l < 4; l++) this._mockPercHit[l] = Math.max(0, this._mockPercHit[l] - dt * 5.2);

    // Synthesize visual-only 64-partial stereo bar heights + scope trace for browser inspection
    const pL = new Float32Array(64);
    const pR = new Float32Array(64);
    const sL = new Float32Array(256);
    const sR = new Float32Array(256);

    const energyScale = powered ? (playing || this.activeNotes.size > 0 ? 1.0 : 0.62) : 0.0;
    const cutNorm = (Math.log(Math.max(20, this.params.spec_cutoff)) - Math.log(20)) / (Math.log(20000) - Math.log(20));
    const modCut = Math.max(0.08, Math.min(0.98, cutNorm + (w1 - 0.45) * this.params.wobble1_depth * 0.45));
    const width = this.params.stereo_width;
    const grime = this.params.grime_drive + this.params.macro_grime * 0.5;
    const modal = this.params.modal_warp + this.params.macro_modal * 0.5;

    for (let k = 0; k < 64; k++) {
      const kn = k / 63;
      const harmonicDecay = Math.pow(1 / (k + 1), 0.55 - grime * 0.22);
      const lpEnv = 1 / (1 + Math.pow(kn / Math.max(0.05, modCut), 4.0));
      const resPeak = Math.exp(-Math.pow((kn - modCut) / 0.075, 2)) * (0.25 + this.params.spec_resonance * 0.65);
      const modalRipple = 1 + modal * 0.35 * Math.sin(k * 1.618 + this._mockTime * 3.0);
      const stereoDelta = k === 0 ? 0 : Math.sin(k * 2.39996 + this._mockTime * 2.2) * width * 0.28;
      const base = Math.min(1, (harmonicDecay * lpEnv + resPeak * 0.55) * modalRipple) * energyScale;
      pL[k] = Math.max(0, Math.min(1, base * (1 + stereoDelta)));
      pR[k] = Math.max(0, Math.min(1, base * (1 - stereoDelta)));
    }

    for (let i = 0; i < 256; i++) {
      const ph = (i / 256) * Math.PI * 4 + this._mockTime * 9.0;
      const sub = Math.sin(ph) * 0.55;
      const harm = Math.sin(ph * 3 + w1 * 3.2) * 0.25 * (0.3 + modCut);
      const grit = Math.sin(ph * 7 + w2 * 2.5) * 0.14 * grime;
      sL[i] = (sub + harm + grit) * energyScale;
      sR[i] = (sub + harm * 0.9 - grit * 0.85) * energyScale;
    }

    const duckGR = this._mockPercHit[0] * this.params.kick_duck_amount;
    const rms = energyScale * (0.48 + w1 * 0.32) * (1 - duckGR * 0.45);
    const lorenzRate = 0.7 + this.params.lorenz_rate * 0.6;
    const lx = Math.sin(this._mockTime * lorenzRate) * Math.cos(this._mockTime * lorenzRate * 0.43);
    const ly = Math.cos(this._mockTime * lorenzRate * 0.87) * Math.sin(this._mockTime * lorenzRate * 0.61);

    this._applyTelemetryFrame({
      partialEnergyL: pL,
      partialEnergyR: pR,
      scopeL: sL,
      scopeR: sR,
      percActivity: this._mockPercHit,
      wobble1Value: w1,
      wobble1Phase: ph1,
      wobble2Value: w2,
      wobble2Phase: ph2,
      lorenzNormX: lx,
      lorenzNormY: ly,
      lorenzNormZ: lx * ly,
      duckGainReduction: duckGR,
      ottGainReductionDb: energyScale > 0 ? -(this.params.ott_smash * 6.5 * (0.6 + w1 * 0.4)) : 0,
      outputRmsL: rms,
      outputRmsR: rms * 0.96,
      currentSeqStep: this._mockStep,
      seqPlaying: playing,
      activeBassVoices: this.activeNotes.size,
      isIdle: !(powered && (playing || this.activeNotes.size > 0))
    });
  }

  _startRenderLoop() {
    const tick = (now) => {
      const dt = Math.min(0.05, Math.max(0.001, (now - this._mockLastTime) / 1000));
      this._mockLastTime = now;

      if (!this.isJuce) {
        this._stepMockTelemetry(dt);
      }

      this.spectral.render();
      this.mseg.render();
      this.sampleLab.render();
      requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
  }
}

window.addEventListener('DOMContentLoaded', () => {
  window.braunHx64App = new BraunHx64App();
});
