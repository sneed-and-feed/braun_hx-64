/**
 * @file groove-sequencer.js
 * @brief 32-Bar (512-Step) Polymetric Micro-Percussion + 4 Independent Bass Slots Sequencer
 *        - 4 Micro-Percussion Lanes (KICK, SNARE/RIM, HAT/METAL, FOLEY/MODAL) with VEL / PITCH / TIMBRE p-locks
 *        - 4 Independent Bass Slots (B1 MAIN, B2 REESE, B3 ACID, B4 FM), each with its own 512-step
 *          pattern, polymetric length, Held-Out Notes (TIE / HOLD), Glide, Rate Lock, Mute/Solo,
 *          and Collapsible Tone Submenu Drawer (`bassSlotTone` IPC).
 *        - Multi-Bar Strip (1B..32B, +BAR, DEL BAR, DUP x2, CPY, CLR BAR, FOLLOW, clickable Bar Pages).
 *        - Blank 1-bar canvas on boot (patches are sound patches only — sequencer is always user-owned!).
 */

const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
export const STEPS_PER_BAR = 16;
export const MAX_BARS = 32;
export const MAX_STEPS = MAX_BARS * STEPS_PER_BAR; // 512
export const NUM_BASS_SLOTS = 4;

// Exact RateDivision enum indices from source/dsp/Hx64Types.h (-1 = unlocked/global)
export const RATE_LOCK_OPTIONS = [
  { div: -1, label: 'WOB' },
  { div: 3,  label: '1/2' },
  { div: 5,  label: '1/4' },
  { div: 7,  label: '1/4T' },
  { div: 8,  label: '1/8' },
  { div: 10, label: '1/8T' },
  { div: 11, label: '1/16' },
  { div: 13, label: '1/32' }
];

const LANE_META = [
  { name: 'KICK',  dotClass: 'hx-dot-orange' },
  { name: 'SNARE', dotClass: 'hx-dot-amber' },
  { name: 'HAT',   dotClass: 'hx-dot-emerald' },
  { name: 'FOLEY', dotClass: 'hx-dot-cyan' }
];

export const BASS_SLOT_META = [
  { index: 0, name: 'B1 MAIN',  short: 'B1 MAIN',  dotClass: 'hx-dot-orange' },
  { index: 1, name: 'B2 REESE', short: 'B2 REESE', dotClass: 'hx-dot-amber' },
  { index: 2, name: 'B3 ACID',  short: 'B3 ACID',  dotClass: 'hx-dot-emerald' },
  { index: 3, name: 'B4 FM',    short: 'B4 FM',    dotClass: 'hx-dot-cyan' }
];

// Exact 1:1 parity with C++ detail::makeDefaultBassTones() in source/dsp/Hx64Types.h
export function makeDefaultBassTones() {
  return [
    {
      enabled: true, solo: false, spectrumOverride: -1, transposeSemi: 0,
      level: 1.0, pan: 0.0, cutoffOffsetOct: 0.0, resOffset: 0.0,
      decayScale: 1.0, subBlend: 1.0, fmOffset: 0.0, modalOffset: 0.0
    },
    {
      enabled: true, solo: false, spectrumOverride: 2, transposeSemi: 0,
      level: 0.88, pan: -0.24, cutoffOffsetOct: 0.45, resOffset: 0.05,
      decayScale: 0.85, subBlend: 0.25, fmOffset: 0.0, modalOffset: 0.0
    },
    {
      enabled: true, solo: false, spectrumOverride: 3, transposeSemi: 12,
      level: 0.82, pan: 0.28, cutoffOffsetOct: 0.80, resOffset: 0.22,
      decayScale: 0.42, subBlend: 0.0, fmOffset: 0.0, modalOffset: 0.0
    },
    {
      enabled: true, solo: false, spectrumOverride: 4, transposeSemi: 12,
      level: 0.78, pan: -0.12, cutoffOffsetOct: 1.10, resOffset: 0.10,
      decayScale: 0.35, subBlend: 0.0, fmOffset: 0.35, modalOffset: 0.08
    }
  ];
}

function makeEmptyPercStep() {
  return {
    active: false,
    velocity: 0.85,
    microTiming: 0.0,
    probability: 1.0,
    pitchLockSemi: 0.0,
    timbreLock: 0.0
  };
}

function makeEmptyBassStep() {
  return {
    active: false,
    note: 36,
    velocity: 0.9,
    glide: false,
    accent: false,
    wobbleRateLock: -1,
    tie: false
  };
}

export function makeEmptyPattern(numBars = 1) {
  const bars = Math.max(1, Math.min(MAX_BARS, Math.round(numBars || 1)));
  const len = bars * STEPS_PER_BAR;
  const perc = [0, 1, 2, 3].map(() => {
    const row = new Array(MAX_STEPS);
    for (let s = 0; s < MAX_STEPS; s++) row[s] = makeEmptyPercStep();
    return row;
  });
  const bassSlots = [0, 1, 2, 3].map(() => {
    const row = new Array(MAX_STEPS);
    for (let s = 0; s < MAX_STEPS; s++) row[s] = makeEmptyBassStep();
    return row;
  });
  return {
    numBars: bars,
    lengthSteps: len,
    perc,
    bassSlots,
    percLaneLength: [len, len, len, len],
    bassSlotLength: [len, len, len, len],
    bassTones: makeDefaultBassTones()
  };
}

function sanitizeTone(src, fallback) {
  const f = fallback || makeDefaultBassTones()[0];
  if (!src || typeof src !== 'object') return { ...f };
  const clamp = (v, lo, hi, def) => (Number.isFinite(Number(v)) ? Math.max(lo, Math.min(hi, Number(v))) : def);
  return {
    enabled: src.enabled !== undefined ? Boolean(src.enabled) : f.enabled,
    solo: src.solo !== undefined ? Boolean(src.solo) : f.solo,
    spectrumOverride: Math.round(clamp(src.spectrumOverride, -1, 8, f.spectrumOverride)),
    transposeSemi: Math.round(clamp(src.transposeSemi, -24, 24, f.transposeSemi)),
    level: clamp(src.level, 0.0, 1.5, f.level),
    pan: clamp(src.pan, -1.0, 1.0, f.pan),
    cutoffOffsetOct: clamp(src.cutoffOffsetOct, -4.0, 4.0, f.cutoffOffsetOct),
    resOffset: clamp(src.resOffset, -0.5, 0.5, f.resOffset),
    decayScale: clamp(src.decayScale, 0.15, 3.0, f.decayScale),
    subBlend: clamp(src.subBlend, 0.0, 1.0, f.subBlend),
    fmOffset: clamp(src.fmOffset, 0.0, 1.0, f.fmOffset),
    modalOffset: clamp(src.modalOffset, 0.0, 1.0, f.modalOffset)
  };
}

export function formatMidiNote(midi) {
  const n = Math.max(0, Math.min(127, Math.round(midi)));
  const oct = Math.floor(n / 12) - 1;
  return `${NOTE_NAMES[n % 12]}${oct}`;
}

export class GrooveSequencer {
  /**
   * @param {HTMLElement} container
   * @param {Object} options
   */
  constructor(container, options = {}) {
    this.container = container;
    this.onStepUpdate = options.onStepUpdate || null;
    this.onCommand = options.onCommand || null;
    this.onBassToneChange = options.onBassToneChange || null;
    this.onBassSlotCapture = options.onBassSlotCapture || null;
    this.onLaneAudition = options.onLaneAudition || null;

    this.editMode = 'vel'; // 'vel' | 'pitch' | 'timbre' | 'hold' | 'wob'
    this.currentBar = 0;   // 0 .. pattern.numBars - 1
    this.selectedBar = 0;  // Start / jump / single-bar-loop target bar
    this.loopSingleBar = false;
    this.playingBar = -1;
    this.followPlayhead = true;
    this.currentTick = -1;
    this.activeBassSlot = 0; // 0..3
    this.toneDrawerOpen = false;
    this.swingAmount = 0.0;
    this.capturedSlots = [0, 1, 2, 3].map(() => ({ active: false, name: '' }));

    this.percCells = [[], [], [], []];
    this.bassCells = [];
    this.laneLenBtns = [];
    this.bassLenBtn = null;
    this.bassRowEl = null;
    this.bassSlotLabelEl = null;
    this.bassSlotDotEl = null;
    this.slotTabEls = [];
    this.pattern = makeEmptyPattern(1);

    if (this.container) {
      this._buildDom();
      this._bindBarStripEvents();
      this._bindToneDrawerEvents();
      this._syncDom();
    }
  }

  _getTotalSteps() {
    return Math.max(STEPS_PER_BAR, Math.min(MAX_STEPS, (this.pattern.numBars || 1) * STEPS_PER_BAR));
  }

  _getActiveBassSteps() {
    return this.pattern.bassSlots[this.activeBassSlot];
  }

  setEditMode(mode) {
    if (mode === 'vel' || mode === 'pitch' || mode === 'timbre' || mode === 'hold' || mode === 'wob') {
      this.editMode = mode;
      if (this.bassRowEl) {
        this.bassRowEl.classList.toggle('is-wob-edit', this.editMode === 'wob');
      }
      this._syncDom();
    }
  }

  setActiveBassSlot(slotIdx) {
    const next = Math.max(0, Math.min(NUM_BASS_SLOTS - 1, slotIdx | 0));
    this.activeBassSlot = next;
    this._syncDom();
  }

  setToneDrawerOpen(open) {
    this.toneDrawerOpen = Boolean(open);
    const drawer = document.getElementById('seq-bass-tone-drawer');
    const toggleBtn = document.getElementById('btn-bass-tone-toggle');
    if (drawer) drawer.classList.toggle('is-hidden', !this.toneDrawerOpen);
    if (toggleBtn) {
      toggleBtn.classList.toggle('is-active', this.toneDrawerOpen);
      toggleBtn.textContent = this.toneDrawerOpen ? 'TONE ▴' : 'TONE ▾';
    }
    if (this.toneDrawerOpen) this._syncToneDrawerDom();
  }

  setCurrentBar(barIdx, notifySelect = false) {
    const maxB = Math.max(0, (this.pattern.numBars || 1) - 1);
    const next = Math.max(0, Math.min(maxB, barIdx | 0));
    const barChanged = next !== this.currentBar;
    this.currentBar = next;
    if (notifySelect) {
      this.selectedBar = next;
    }
    if (barChanged || notifySelect) {
      this._syncDom();
    } else {
      this._syncBarStrip();
    }
    if (notifySelect && typeof this.onCommand === 'function') {
      this.onCommand({ command: 'selectBar', action: 'selectBar', bar: next, lane: next });
    }
  }

  setFollowPlayhead(follow) {
    this.followPlayhead = Boolean(follow);
    this._syncBarStrip();
  }

  setLoopSingleBar(enabled, notify = true) {
    this.loopSingleBar = Boolean(enabled);
    this._syncBarStrip();
    if (notify && typeof this.onCommand === 'function') {
      this.onCommand({
        command: 'loopBar',
        action: 'loopBar',
        enabled: this.loopSingleBar,
        pulses: this.loopSingleBar ? 1 : 0
      });
    }
  }

  setSwingAmount(swing01) {
    const val = Number.isFinite(Number(swing01)) ? Math.max(0, Math.min(1, Number(swing01))) : 0;
    this.swingAmount = val;
    this._syncSwingIndicators();
  }

  _syncSwingIndicators() {
    const swung = this.swingAmount > 0.02;
    for (let l = 0; l < 4; l++) {
      for (let s = 0; s < STEPS_PER_BAR; s++) {
        this.percCells[l][s]?.classList.toggle('is-swung', swung && (s % 2 === 1));
      }
    }
    for (let s = 0; s < STEPS_PER_BAR; s++) {
      this.bassCells[s]?.classList.toggle('is-swung', swung && (s % 2 === 1));
    }
  }

  setNumBars(bars, notify = true) {
    const clamped = Math.max(1, Math.min(MAX_BARS, Math.round(bars)));
    const prevTotal = this._getTotalSteps();
    const nextTotal = clamped * STEPS_PER_BAR;

    this.pattern.numBars = clamped;
    this.pattern.lengthSteps = nextTotal;
    for (let l = 0; l < 4; l++) {
      if (this.pattern.percLaneLength[l] === prevTotal) {
        this.pattern.percLaneLength[l] = nextTotal;
      } else {
        this.pattern.percLaneLength[l] = Math.max(1, Math.min(nextTotal, this.pattern.percLaneLength[l]));
      }
    }
    for (let b = 0; b < NUM_BASS_SLOTS; b++) {
      if (this.pattern.bassSlotLength[b] === prevTotal) {
        this.pattern.bassSlotLength[b] = nextTotal;
      } else {
        this.pattern.bassSlotLength[b] = Math.max(1, Math.min(nextTotal, this.pattern.bassSlotLength[b]));
      }
    }

    if (this.currentBar >= clamped) {
      this.currentBar = clamped - 1;
    }
    if (this.selectedBar >= clamped) {
      this.selectedBar = clamped - 1;
    }
    this._syncDom();

    if (notify && typeof this.onCommand === 'function') {
      this.onCommand({ command: 'setBars', action: 'setBars', patternIndex: clamped, bars: clamped });
    }
  }

  addBar(notify = true) {
    const next = Math.min(MAX_BARS, (this.pattern.numBars || 1) + 1);
    if (next === this.pattern.numBars) return;
    this.setNumBars(next, notify);
    this.setCurrentBar(next - 1);
  }

  dupBars(notify = true) {
    const oldBars = Math.max(1, Math.min(MAX_BARS, this.pattern.numBars || 1));
    if (oldBars >= MAX_BARS) return;
    const newBars = Math.min(MAX_BARS, oldBars * 2);
    const oldTotal = oldBars * STEPS_PER_BAR;
    const newTotal = newBars * STEPS_PER_BAR;

    for (let s = oldTotal; s < newTotal; s++) {
      const src = s % oldTotal;
      for (let l = 0; l < 4; l++) {
        this.pattern.perc[l][s] = { ...this.pattern.perc[l][src] };
      }
      for (let b = 0; b < NUM_BASS_SLOTS; b++) {
        this.pattern.bassSlots[b][s] = { ...this.pattern.bassSlots[b][src] };
      }
    }

    this.pattern.numBars = newBars;
    this.pattern.lengthSteps = newTotal;
    for (let l = 0; l < 4; l++) {
      if (this.pattern.percLaneLength[l] === oldTotal) {
        this.pattern.percLaneLength[l] = newTotal;
      }
    }
    for (let b = 0; b < NUM_BASS_SLOTS; b++) {
      if (this.pattern.bassSlotLength[b] === oldTotal) {
        this.pattern.bassSlotLength[b] = newTotal;
      }
    }

    this._syncDom();
    if (notify && typeof this.onCommand === 'function') {
      this.onCommand({ command: 'dupBars', action: 'dupBars' });
    }
  }

  copyBarToNext(notify = true) {
    const curBars = Math.max(1, Math.min(MAX_BARS, this.pattern.numBars || 1));
    const srcBar = Math.max(0, Math.min(curBars - 1, this.currentBar));

    // NEVER wrap modulo curBars and overwrite Bar 1!
    let dstBar;
    if (srcBar === curBars - 1) {
      if (curBars >= MAX_BARS) {
        this._syncBarStrip();
        return; // At max 32 bars — clean no-op
      }
      const oldTotal = curBars * STEPS_PER_BAR;
      const newBars = curBars + 1;
      const newTotal = newBars * STEPS_PER_BAR;
      dstBar = curBars;

      this.pattern.numBars = newBars;
      this.pattern.lengthSteps = newTotal;
      for (let l = 0; l < 4; l++) {
        if (this.pattern.percLaneLength[l] === oldTotal) {
          this.pattern.percLaneLength[l] = newTotal;
        }
      }
      for (let b = 0; b < NUM_BASS_SLOTS; b++) {
        if (this.pattern.bassSlotLength[b] === oldTotal) {
          this.pattern.bassSlotLength[b] = newTotal;
        }
      }
    } else {
      dstBar = srcBar + 1;
    }

    const srcOff = srcBar * STEPS_PER_BAR;
    const dstOff = dstBar * STEPS_PER_BAR;
    for (let i = 0; i < STEPS_PER_BAR; i++) {
      for (let l = 0; l < 4; l++) {
        this.pattern.perc[l][dstOff + i] = { ...this.pattern.perc[l][srcOff + i] };
      }
      for (let b = 0; b < NUM_BASS_SLOTS; b++) {
        this.pattern.bassSlots[b][dstOff + i] = { ...this.pattern.bassSlots[b][srcOff + i] };
      }
    }

    this.currentBar = dstBar;
    this.selectedBar = dstBar;
    this._syncDom();

    if (notify && typeof this.onCommand === 'function') {
      this.onCommand({
        command: 'copyBar',
        action: 'copyBar',
        lane: srcBar,
        steps: dstBar,
        srcBar,
        dstBar
      });
      this.onCommand({
        command: 'selectBar',
        action: 'selectBar',
        bar: dstBar,
        lane: dstBar
      });
    }
  }

  clearCurrentBar(notify = true) {
    const bar = this.currentBar;
    const off = bar * STEPS_PER_BAR;
    for (let i = 0; i < STEPS_PER_BAR; i++) {
      for (let l = 0; l < 4; l++) {
        this.pattern.perc[l][off + i] = makeEmptyPercStep();
      }
      for (let b = 0; b < NUM_BASS_SLOTS; b++) {
        this.pattern.bassSlots[b][off + i] = makeEmptyBassStep();
      }
    }
    this._syncDom();
    if (notify && typeof this.onCommand === 'function') {
      this.onCommand({ command: 'clearBar', action: 'clearBar', lane: bar, bar });
    }
  }

  clearActiveBassSlot(notify = true) {
    const slot = this.activeBassSlot;
    for (let s = 0; s < MAX_STEPS; s++) {
      this.pattern.bassSlots[slot][s] = makeEmptyBassStep();
    }
    this._syncDom();
    if (notify && typeof this.onCommand === 'function') {
      this.onCommand({ command: 'clearSlot', action: 'clearSlot', bassSlot: slot, lane: slot });
    }
  }

  deleteCurrentBar(notify = true) {
    const oldBars = Math.max(1, Math.min(MAX_BARS, this.pattern.numBars || 1));
    const barIdx = Math.max(0, Math.min(oldBars - 1, this.currentBar));

    if (oldBars > 1) {
      const oldLen = oldBars * STEPS_PER_BAR;
      const newBars = oldBars - 1;
      const newLen = newBars * STEPS_PER_BAR;
      const shiftStart = (barIdx + 1) * STEPS_PER_BAR;

      for (let s = shiftStart; s < oldLen; s++) {
        const dst = s - STEPS_PER_BAR;
        for (let l = 0; l < 4; l++) {
          this.pattern.perc[l][dst] = { ...this.pattern.perc[l][s] };
        }
        for (let b = 0; b < NUM_BASS_SLOTS; b++) {
          this.pattern.bassSlots[b][dst] = { ...this.pattern.bassSlots[b][s] };
        }
      }
      for (let s = newLen; s < oldLen; s++) {
        for (let l = 0; l < 4; l++) {
          this.pattern.perc[l][s] = makeEmptyPercStep();
        }
        for (let b = 0; b < NUM_BASS_SLOTS; b++) {
          this.pattern.bassSlots[b][s] = makeEmptyBassStep();
        }
      }

      // Guard against orphan tie at stitch point across all 4 bass slots
      const stitch = barIdx * STEPS_PER_BAR;
      if (stitch < newLen) {
        for (let b = 0; b < NUM_BASS_SLOTS; b++) {
          const prevActive = barIdx > 0 && this.pattern.bassSlots[b][stitch - 1]?.active;
          if (!prevActive) {
            this.pattern.bassSlots[b][stitch].tie = false;
          }
        }
      }

      this.pattern.numBars = newBars;
      this.pattern.lengthSteps = newLen;
      for (let l = 0; l < 4; l++) {
        if (this.pattern.percLaneLength[l] === oldLen) {
          this.pattern.percLaneLength[l] = newLen;
        } else {
          this.pattern.percLaneLength[l] = Math.max(1, Math.min(newLen, this.pattern.percLaneLength[l]));
        }
      }
      for (let b = 0; b < NUM_BASS_SLOTS; b++) {
        if (this.pattern.bassSlotLength[b] === oldLen) {
          this.pattern.bassSlotLength[b] = newLen;
        } else {
          this.pattern.bassSlotLength[b] = Math.max(1, Math.min(newLen, this.pattern.bassSlotLength[b]));
        }
      }

      this.currentBar = Math.max(0, Math.min(newBars - 1, this.currentBar));
      this.selectedBar = Math.max(0, Math.min(newBars - 1, this.selectedBar));
    } else {
      // At 1 bar: safely clear Bar 0 steps without dropping below 1 bar
      for (let i = 0; i < STEPS_PER_BAR; i++) {
        for (let l = 0; l < 4; l++) {
          this.pattern.perc[l][i] = makeEmptyPercStep();
        }
        for (let b = 0; b < NUM_BASS_SLOTS; b++) {
          this.pattern.bassSlots[b][i] = makeEmptyBassStep();
        }
      }
      this.currentBar = 0;
      this.selectedBar = 0;
    }

    this._syncDom();
    if (notify && typeof this.onCommand === 'function') {
      this.onCommand({ command: 'deleteBar', action: 'deleteBar', bar: barIdx, lane: barIdx });
    }
  }

  clearAll(notify = true) {
    this.pattern = makeEmptyPattern(1);
    this.currentBar = 0;
    this.selectedBar = 0;
    this._syncDom();
    if (notify && typeof this.onCommand === 'function') {
      this.onCommand({ command: 'clear', action: 'clear' });
    }
  }

  setLaneLength(part, lane, length, notify = true) {
    const maxLen = this._getTotalSteps();
    const clamped = Math.max(1, Math.min(maxLen, Math.round(length)));
    if (part === 'bass') {
      const slot = this.activeBassSlot;
      this.pattern.bassSlotLength[slot] = clamped;
      this._syncDom();
      if (notify && typeof this.onCommand === 'function') {
        this.onCommand({
          command: 'laneLength',
          action: 'laneLength',
          part: 'bass',
          lane: -(slot + 1),
          bassSlot: slot,
          length: clamped,
          steps: clamped
        });
      }
    } else {
      const l = Math.max(0, Math.min(3, lane | 0));
      this.pattern.percLaneLength[l] = clamped;
      this._syncDom();
      if (notify && typeof this.onCommand === 'function') {
        this.onCommand({
          command: 'laneLength',
          action: 'laneLength',
          part: 'perc',
          lane: l,
          length: clamped,
          steps: clamped
        });
      }
    }
  }

  applyEuclidean(lane, pulses, rotation = 0, notify = true) {
    const l = Math.max(0, Math.min(3, lane | 0));
    const laneLen = this.pattern.percLaneLength[l] || 16;
    const len = Math.min(16, laneLen);
    const k = Math.max(0, Math.min(len, pulses | 0));
    const rot = ((rotation | 0) % len + len) % len;

    const bits = new Array(len).fill(false);
    if (k > 0) {
      for (let i = 0; i < len; i++) {
        bits[(i + rot) % len] = Math.floor(((i + 1) * k) / len) > Math.floor((i * k) / len);
      }
    }

    const barOff = this.currentBar * STEPS_PER_BAR;
    for (let s = 0; s < 16; s++) {
      const g = barOff + s;
      if (s < len) {
        this.pattern.perc[l][g].active = bits[s];
        if (bits[s] && this.pattern.perc[l][g].velocity < 0.25) {
          this.pattern.perc[l][g].velocity = (s % 4 === 0) ? 0.92 : 0.72;
        }
      } else {
        this.pattern.perc[l][g].active = false;
      }
    }
    this._syncDom();

    if (notify && typeof this.onCommand === 'function') {
      this.onCommand({ command: 'euclidean', action: 'euclidean', lane: l, pulses: k, steps: len, rotation: rot });
    }
  }

  updateBassSlotTone(slotIdx, partial, notify = true) {
    const slot = Math.max(0, Math.min(NUM_BASS_SLOTS - 1, slotIdx | 0));
    const merged = sanitizeTone({ ...this.pattern.bassTones[slot], ...partial }, makeDefaultBassTones()[slot]);
    this.pattern.bassTones[slot] = merged;
    this._syncBassSlotStrip();
    if (this.toneDrawerOpen && slot === this.activeBassSlot) {
      this._syncToneDrawerDom();
    }
    if (notify && typeof this.onBassToneChange === 'function') {
      this.onBassToneChange({ slot, ...merged });
    }
  }

  resetBassSlotTone(slotIdx, notify = true) {
    const slot = Math.max(0, Math.min(NUM_BASS_SLOTS - 1, slotIdx | 0));
    const defTone = makeDefaultBassTones()[slot];
    this.pattern.bassTones[slot] = { ...defTone };
    this._syncBassSlotStrip();
    if (this.toneDrawerOpen && slot === this.activeBassSlot) {
      this._syncToneDrawerDom();
    }
    if (notify && typeof this.onBassToneChange === 'function') {
      this.onBassToneChange({ slot, ...defTone });
    }
  }

  neutralizeBassSlotTone(slotIdx) {
    const slot = Math.max(0, Math.min(NUM_BASS_SLOTS - 1, slotIdx | 0));
    const prev = this.pattern.bassTones[slot] || makeDefaultBassTones()[slot];
    this.pattern.bassTones[slot] = {
      enabled: Boolean(prev.enabled),
      solo: Boolean(prev.solo),
      spectrumOverride: -1,
      transposeSemi: 0,
      level: 1.0,
      pan: 0.0,
      cutoffOffsetOct: 0.0,
      resOffset: 0.0,
      decayScale: 1.0,
      subBlend: 1.0,
      fmOffset: 0.0,
      modalOffset: 0.0
    };
    this._syncBassSlotStrip();
    if (this.toneDrawerOpen && slot === this.activeBassSlot) {
      this._syncToneDrawerDom();
    }
  }

  setCapturedSlotState(slotIdx, active, name = '') {
    const slot = Math.max(0, Math.min(NUM_BASS_SLOTS - 1, slotIdx | 0));
    this.capturedSlots[slot] = {
      active: Boolean(active),
      name: active ? String(name || 'CAPTURED PATCH') : ''
    };
    this._syncBassSlotStrip();
    if (this.toneDrawerOpen && slot === this.activeBassSlot) {
      this._syncToneDrawerDom();
    }
  }

  clearCapturedSlots() {
    for (let b = 0; b < NUM_BASS_SLOTS; b++) {
      this.capturedSlots[b] = { active: false, name: '' };
    }
    this._syncBassSlotStrip();
    if (this.toneDrawerOpen) this._syncToneDrawerDom();
  }

  triggerCaptureSlot(slotIdx = this.activeBassSlot) {
    const slot = Math.max(0, Math.min(NUM_BASS_SLOTS - 1, slotIdx | 0));
    if (typeof this.onBassSlotCapture === 'function') {
      this.onBassSlotCapture('capture', slot);
    }
  }

  triggerFollowLiveSlot(slotIdx = this.activeBassSlot) {
    const slot = Math.max(0, Math.min(NUM_BASS_SLOTS - 1, slotIdx | 0));
    if (typeof this.onBassSlotCapture === 'function') {
      this.onBassSlotCapture('follow', slot);
    }
  }

  applyStateFromBackend(state) {
    if (!state || typeof state !== 'object') return;

    const inferredBars = Number.isFinite(state.numBars)
      ? state.numBars
      : (Number.isFinite(state.lengthSteps) ? Math.ceil(state.lengthSteps / STEPS_PER_BAR) : 1);
    const numBars = Math.max(1, Math.min(MAX_BARS, Math.round(inferredBars || 1)));
    const total = numBars * STEPS_PER_BAR;

    this.pattern.numBars = numBars;
    this.pattern.lengthSteps = total;

    const hasSparse = Array.isArray(state.percSparse) || Array.isArray(state.bassSparse);
    if (hasSparse) {
      for (let l = 0; l < 4; l++) {
        for (let s = 0; s < MAX_STEPS; s++) this.pattern.perc[l][s] = makeEmptyPercStep();
      }
      for (let b = 0; b < NUM_BASS_SLOTS; b++) {
        for (let s = 0; s < MAX_STEPS; s++) this.pattern.bassSlots[b][s] = makeEmptyBassStep();
      }

      if (Array.isArray(state.percSparse)) {
        for (const src of state.percSparse) {
          if (!src || typeof src !== 'object') continue;
          const l = Math.round(src.lane ?? -1);
          const s = Math.round(src.step ?? -1);
          if (l < 0 || l >= 4 || s < 0 || s >= MAX_STEPS) continue;
          this.pattern.perc[l][s] = {
            active: src.active !== undefined ? Boolean(src.active) : true,
            velocity: Number.isFinite(src.velocity) ? Math.max(0, Math.min(1, src.velocity)) : 0.85,
            microTiming: Number.isFinite(src.microTiming) ? src.microTiming : 0,
            probability: Number.isFinite(src.probability) ? src.probability : 1,
            pitchLockSemi: Number.isFinite(src.pitchLockSemi) ? Math.max(-24, Math.min(24, src.pitchLockSemi)) : 0,
            timbreLock: Number.isFinite(src.timbreLock) ? Math.max(-1, Math.min(1, src.timbreLock)) : 0
          };
        }
      }

      if (Array.isArray(state.bassSparse)) {
        for (const src of state.bassSparse) {
          if (!src || typeof src !== 'object') continue;
          const slot = Math.max(0, Math.min(NUM_BASS_SLOTS - 1, Math.round(src.slot ?? src.bassSlot ?? 0)));
          const s = Math.round(src.step ?? -1);
          if (s < 0 || s >= MAX_STEPS) continue;
          const isTie = Boolean(src.tie);
          const isGate = Boolean(src.gate ?? src.active ?? isTie);
          this.pattern.bassSlots[slot][s] = {
            active: isGate || isTie,
            note: Number.isFinite(src.midiNote ?? src.note) ? (src.midiNote ?? src.note) : 36,
            velocity: Number.isFinite(src.velocity) ? src.velocity : 0.9,
            glide: Boolean(src.slide ?? src.glide),
            accent: Boolean(src.accent),
            wobbleRateLock: Number.isFinite(src.wobbleRateLock ?? src.rateLock) ? (src.wobbleRateLock ?? src.rateLock) : -1,
            tie: isTie
          };
        }
      }
    } else {
      // Legacy dense fallback
      const percSrc = state.perc || state.percLanes;
      if (Array.isArray(percSrc)) {
        for (let l = 0; l < Math.min(4, percSrc.length); l++) {
          const laneArr = percSrc[l];
          if (!Array.isArray(laneArr)) continue;
          for (let s = 0; s < MAX_STEPS; s++) {
            const src = s < laneArr.length ? laneArr[s] : null;
            this.pattern.perc[l][s] = (src && typeof src === 'object') ? {
              active: Boolean(src.active),
              velocity: Number.isFinite(src.velocity) ? Math.max(0, Math.min(1, src.velocity)) : 0.85,
              microTiming: Number.isFinite(src.microTiming) ? src.microTiming : 0,
              probability: Number.isFinite(src.probability) ? src.probability : 1,
              pitchLockSemi: Number.isFinite(src.pitchLockSemi) ? Math.max(-24, Math.min(24, src.pitchLockSemi)) : 0,
              timbreLock: Number.isFinite(src.timbreLock) ? Math.max(-1, Math.min(1, src.timbreLock)) : 0
            } : makeEmptyPercStep();
          }
        }
      }
      const bassSrc = state.bass || state.bassSteps;
      if (Array.isArray(bassSrc)) {
        for (let s = 0; s < MAX_STEPS; s++) {
          const src = s < bassSrc.length ? bassSrc[s] : null;
          if (src && typeof src === 'object') {
            const isTie = Boolean(src.tie);
            const isGate = Boolean(src.gate ?? src.active);
            this.pattern.bassSlots[0][s] = {
              active: isGate || isTie,
              note: Number.isFinite(src.midiNote ?? src.note) ? (src.midiNote ?? src.note) : 36,
              velocity: Number.isFinite(src.velocity) ? src.velocity : 0.9,
              glide: Boolean(src.slide ?? src.glide),
              accent: Boolean(src.accent),
              wobbleRateLock: Number.isFinite(src.wobbleRateLock ?? src.rateLock) ? (src.wobbleRateLock ?? src.rateLock) : -1,
              tie: isTie
            };
          } else {
            this.pattern.bassSlots[0][s] = makeEmptyBassStep();
          }
        }
      }
    }

    if (Array.isArray(state.percLaneLength) && state.percLaneLength.length >= 4) {
      for (let l = 0; l < 4; l++) {
        this.pattern.percLaneLength[l] = Math.max(1, Math.min(total, Math.round(state.percLaneLength[l] || total)));
      }
    }
    if (Array.isArray(state.bassSlotLength) && state.bassSlotLength.length >= NUM_BASS_SLOTS) {
      for (let b = 0; b < NUM_BASS_SLOTS; b++) {
        this.pattern.bassSlotLength[b] = Math.max(1, Math.min(total, Math.round(state.bassSlotLength[b] || total)));
      }
    } else if (Number.isFinite(state.bassLength)) {
      const bl = Math.max(1, Math.min(total, Math.round(state.bassLength)));
      this.pattern.bassSlotLength = [bl, bl, bl, bl];
    }

    if (Array.isArray(state.bassTones)) {
      const defaults = makeDefaultBassTones();
      for (let b = 0; b < Math.min(NUM_BASS_SLOTS, state.bassTones.length); b++) {
        this.pattern.bassTones[b] = sanitizeTone(state.bassTones[b], defaults[b]);
      }
    }

    if (Array.isArray(state.capturedSlots)) {
      for (let b = 0; b < NUM_BASS_SLOTS; b++) {
        const src = b < state.capturedSlots.length ? state.capturedSlots[b] : null;
        if (src && typeof src === 'object') {
          const isAct = Boolean(src.active);
          this.capturedSlots[b] = {
            active: isAct,
            name: isAct ? String(src.name || 'CAPTURED PATCH') : ''
          };
        } else {
          this.capturedSlots[b] = { active: false, name: '' };
        }
      }
    }

    if (Number.isFinite(state.selectedBar)) {
      this.selectedBar = Math.max(0, Math.min(this.pattern.numBars - 1, Math.round(state.selectedBar)));
    } else if (Number.isFinite(state.startBar)) {
      this.selectedBar = Math.max(0, Math.min(this.pattern.numBars - 1, Math.round(state.startBar)));
    } else if (this.selectedBar >= this.pattern.numBars) {
      this.selectedBar = this.pattern.numBars - 1;
    }

    if (typeof state.loopSingleBar === 'boolean') {
      this.loopSingleBar = state.loopSingleBar;
    } else if (typeof state.loopBar === 'boolean') {
      this.loopSingleBar = state.loopBar;
    }

    if (this.currentBar >= this.pattern.numBars) {
      this.currentBar = this.pattern.numBars - 1;
    }
    this._syncDom();
  }

  setPlayhead(globalStepTick) {
    const tick = Number.isFinite(globalStepTick) && globalStepTick >= 0 ? Math.floor(globalStepTick) : -1;
    if (tick === this.currentTick) return;
    this.currentTick = tick;

    const total = this._getTotalSteps();
    const nextPlayBar = tick >= 0 ? Math.floor((tick % total) / STEPS_PER_BAR) : -1;
    const playBarChanged = nextPlayBar !== this.playingBar;
    this.playingBar = nextPlayBar;

    if (this.followPlayhead && nextPlayBar >= 0 && nextPlayBar !== this.currentBar) {
      this.currentBar = nextPlayBar;
      this._syncDom();
    } else if (playBarChanged) {
      this._syncBarPagePlayheadOnly();
    }

    this._syncGridPlayhead();
    this._syncBassSlotPlayheadActivity();
  }

  _syncGridPlayhead() {
    const tick = this.currentTick;
    const barStart = this.currentBar * STEPS_PER_BAR;

    for (let l = 0; l < 4; l++) {
      const len = Math.max(1, this.pattern.percLaneLength[l] || 16);
      const laneGlobal = tick >= 0 ? (tick % len) : -1;
      const laneLocal = (laneGlobal >= barStart && laneGlobal < barStart + STEPS_PER_BAR)
        ? (laneGlobal - barStart) : -1;
      for (let s = 0; s < STEPS_PER_BAR; s++) {
        this.percCells[l][s]?.classList.toggle('is-playhead', s === laneLocal);
      }
    }
    const bLen = Math.max(1, this.pattern.bassSlotLength[this.activeBassSlot] || 16);
    const bassGlobal = tick >= 0 ? (tick % bLen) : -1;
    const bassLocal = (bassGlobal >= barStart && bassGlobal < barStart + STEPS_PER_BAR)
      ? (bassGlobal - barStart) : -1;
    for (let s = 0; s < STEPS_PER_BAR; s++) {
      this.bassCells[s]?.classList.toggle('is-playhead', s === bassLocal);
    }
  }

  _syncBassSlotPlayheadActivity() {
    const tick = this.currentTick;
    const anySolo = this.pattern.bassTones.some((t) => t.solo);
    for (let b = 0; b < NUM_BASS_SLOTS; b++) {
      const tab = this.slotTabEls[b];
      if (!tab) continue;
      const audible = anySolo ? this.pattern.bassTones[b].solo : this.pattern.bassTones[b].enabled;
      let hit = false;
      if (tick >= 0 && audible) {
        const len = Math.max(1, this.pattern.bassSlotLength[b] || 16);
        hit = Boolean(this.pattern.bassSlots[b][tick % len]?.active);
      }
      tab.classList.toggle('is-playing-hit', hit);
    }
  }

  _isBarPopulated(barIdx) {
    const off = barIdx * STEPS_PER_BAR;
    for (let i = 0; i < STEPS_PER_BAR; i++) {
      const g = off + i;
      for (let b = 0; b < NUM_BASS_SLOTS; b++) {
        if (this.pattern.bassSlots[b][g]?.active) return true;
      }
      for (let l = 0; l < 4; l++) {
        if (this.pattern.perc[l][g]?.active) return true;
      }
    }
    return false;
  }

  _isBassSlotPopulatedInBar(slotIdx, barIdx) {
    const off = barIdx * STEPS_PER_BAR;
    const steps = this.pattern.bassSlots[slotIdx];
    for (let i = 0; i < STEPS_PER_BAR; i++) {
      if (steps[off + i]?.active) return true;
    }
    return false;
  }

  _bindBarStripEvents() {
    const lenGroup = document.getElementById('seq-bar-len-group');
    lenGroup?.addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-bars]');
      if (!btn) return;
      this.setNumBars(parseInt(btn.dataset.bars, 10), true);
    });

    document.getElementById('btn-seq-add-bar')?.addEventListener('click', () => this.addBar(true));
    document.getElementById('btn-seq-del-bar')?.addEventListener('click', () => this.deleteCurrentBar(true));
    document.getElementById('btn-seq-dup-bars')?.addEventListener('click', () => this.dupBars(true));
    document.getElementById('btn-seq-copy-bar')?.addEventListener('click', () => this.copyBarToNext(true));
    document.getElementById('btn-seq-clear-bar')?.addEventListener('click', () => this.clearCurrentBar(true));
    document.getElementById('btn-seq-follow')?.addEventListener('click', () => this.setFollowPlayhead(!this.followPlayhead));
    document.getElementById('btn-seq-loop-bar')?.addEventListener('click', () => this.setLoopSingleBar(!this.loopSingleBar, true));

    const pagesWrap = document.getElementById('seq-bar-pages');
    pagesWrap?.addEventListener('click', (e) => {
      const btn = e.target.closest('button[data-bar-idx]');
      if (!btn) return;
      this.setCurrentBar(parseInt(btn.dataset.barIdx, 10), true);
    });
  }

  _bindToneDrawerEvents() {
    document.getElementById('btn-tone-close')?.addEventListener('click', () => this.setToneDrawerOpen(false));
    document.getElementById('btn-tone-mute')?.addEventListener('click', () => {
      const cur = this.pattern.bassTones[this.activeBassSlot];
      this.updateBassSlotTone(this.activeBassSlot, { enabled: !cur.enabled }, true);
    });
    document.getElementById('btn-tone-solo')?.addEventListener('click', () => {
      const cur = this.pattern.bassTones[this.activeBassSlot];
      this.updateBassSlotTone(this.activeBassSlot, { solo: !cur.solo }, true);
    });
    document.getElementById('btn-tone-reset')?.addEventListener('click', () => {
      this.resetBassSlotTone(this.activeBassSlot, true);
    });
    document.getElementById('btn-tone-capture')?.addEventListener('click', () => {
      this.triggerCaptureSlot(this.activeBassSlot);
    });
    document.getElementById('btn-tone-follow')?.addEventListener('click', () => {
      this.triggerFollowLiveSlot(this.activeBassSlot);
    });

    const srcSel = document.getElementById('ctrl-tone-source');
    srcSel?.addEventListener('change', () => {
      this.updateBassSlotTone(this.activeBassSlot, { spectrumOverride: parseInt(srcSel.value, 10) }, true);
    });

    const sliderSpecs = [
      { id: 'slider-tone-transpose', key: 'transposeSemi',   isInt: true },
      { id: 'slider-tone-level',     key: 'level',           isInt: false },
      { id: 'slider-tone-pan',       key: 'pan',             isInt: false },
      { id: 'slider-tone-cutoff',    key: 'cutoffOffsetOct', isInt: false },
      { id: 'slider-tone-res',       key: 'resOffset',       isInt: false },
      { id: 'slider-tone-decay',     key: 'decayScale',      isInt: false },
      { id: 'slider-tone-sub',       key: 'subBlend',        isInt: false },
      { id: 'slider-tone-fm',        key: 'fmOffset',        isInt: false },
      { id: 'slider-tone-modal',     key: 'modalOffset',     isInt: false }
    ];

    for (const sp of sliderSpecs) {
      const inp = document.getElementById(sp.id);
      if (!inp) continue;
      inp.addEventListener('input', () => {
        const val = sp.isInt ? parseInt(inp.value, 10) : parseFloat(inp.value);
        this.updateBassSlotTone(this.activeBassSlot, { [sp.key]: val }, true);
      });
      const resetField = () => {
        const defTone = makeDefaultBassTones()[this.activeBassSlot];
        this.updateBassSlotTone(this.activeBassSlot, { [sp.key]: defTone[sp.key] }, true);
      };
      inp.addEventListener('dblclick', resetField);
      inp.closest('.hx-tone-field')?.querySelector('.hx-tone-val')?.addEventListener('dblclick', resetField);
    }
  }

  _syncToneDrawerDom() {
    const slot = this.activeBassSlot;
    const meta = BASS_SLOT_META[slot];
    const t = this.pattern.bassTones[slot];

    const dot = document.getElementById('tone-drawer-dot');
    const title = document.getElementById('tone-drawer-title');
    if (dot) dot.className = `hx-lane-dot ${meta.dotClass}`;
    if (title) title.textContent = `${meta.name} · SLOT TONE`;

    const muteBtn = document.getElementById('btn-tone-mute');
    if (muteBtn) {
      muteBtn.classList.toggle('is-muted', !t.enabled);
      muteBtn.textContent = t.enabled ? 'MUTE' : 'MUTED';
    }
    const soloBtn = document.getElementById('btn-tone-solo');
    if (soloBtn) soloBtn.classList.toggle('is-solo', Boolean(t.solo));

    const capInfo = this.capturedSlots[slot] || { active: false, name: '' };
    const capStatus = document.getElementById('tone-capture-status');
    if (capStatus) {
      capStatus.classList.toggle('is-captured', capInfo.active);
      capStatus.classList.toggle('is-live', !capInfo.active);
      capStatus.textContent = capInfo.active
        ? `CAPTURED · ${capInfo.name || 'PATCH'}`
        : 'LIVE · FOLLOWING KEYBOARD';
    }

    const srcSel = document.getElementById('ctrl-tone-source');
    if (srcSel) srcSel.value = String(t.spectrumOverride);

    const setS = (id, valId, v, txt) => {
      const el = document.getElementById(id);
      const out = document.getElementById(valId);
      if (el) el.value = String(v);
      if (out) out.textContent = txt;
    };

    const panTxt = Math.abs(t.pan) < 0.03 ? 'C' : (t.pan < 0 ? `L${Math.round(-t.pan * 100)}` : `R${Math.round(t.pan * 100)}`);
    setS('slider-tone-transpose', 'val-tone-transpose', t.transposeSemi, `${t.transposeSemi >= 0 ? '+' : ''}${t.transposeSemi}st`);
    setS('slider-tone-level',     'val-tone-level',     t.level,         `${Math.round(t.level * 100)}%`);
    setS('slider-tone-pan',       'val-tone-pan',       t.pan,           panTxt);
    setS('slider-tone-cutoff',    'val-tone-cutoff',    t.cutoffOffsetOct, `${t.cutoffOffsetOct >= 0 ? '+' : ''}${t.cutoffOffsetOct.toFixed(1)}o`);
    setS('slider-tone-res',       'val-tone-res',       t.resOffset,     `${t.resOffset >= 0 ? '+' : ''}${Math.round(t.resOffset * 100)}%`);
    setS('slider-tone-decay',     'val-tone-decay',     t.decayScale,    `${t.decayScale.toFixed(2)}x`);
    setS('slider-tone-sub',       'val-tone-sub',       t.subBlend,      `${Math.round(t.subBlend * 100)}%`);
    setS('slider-tone-fm',        'val-tone-fm',        t.fmOffset,      `${Math.round(t.fmOffset * 100)}%`);
    setS('slider-tone-modal',     'val-tone-modal',     t.modalOffset,   `${Math.round(t.modalOffset * 100)}%`);
  }

  _syncBassSlotStrip() {
    const anySolo = this.pattern.bassTones.some((t) => t.solo);
    for (let b = 0; b < NUM_BASS_SLOTS; b++) {
      const tab = this.slotTabEls[b];
      if (!tab) continue;
      const t = this.pattern.bassTones[b];
      const cap = this.capturedSlots[b] || { active: false, name: '' };
      const muted = !t.enabled || (anySolo && !t.solo);
      tab.classList.toggle('is-active', b === this.activeBassSlot);
      tab.classList.toggle('is-muted', muted);
      tab.classList.toggle('is-solo', Boolean(t.solo));
      tab.classList.toggle('is-populated', this._isBassSlotPopulatedInBar(b, this.currentBar));
      tab.classList.toggle('is-captured', cap.active);
      tab.title = cap.active
        ? `CAPTURED: ${cap.name || 'PATCH'}`
        : `Select ${BASS_SLOT_META[b].name} Bass Sequencer Slot`;

      const mBtn = tab.querySelector('.hx-slot-mute-btn');
      if (mBtn) mBtn.classList.toggle('is-muted', !t.enabled);
    }

    const activeCap = this.capturedSlots[this.activeBassSlot] || { active: false, name: '' };
    const capBtn = document.getElementById('btn-bass-slot-capture');
    if (capBtn) {
      capBtn.classList.toggle('is-captured', activeCap.active);
      capBtn.title = activeCap.active
        ? `CAPTURED: ${activeCap.name || 'PATCH'} · Click to re-capture current live patch & FX`
        : 'Capture current live keyboard patch & FX into active Bass Slot';
    }

    const meta = BASS_SLOT_META[this.activeBassSlot];
    if (this.bassRowEl) this.bassRowEl.dataset.bassSlot = String(this.activeBassSlot);
    if (this.bassSlotLabelEl) this.bassSlotLabelEl.textContent = meta.short;
    if (this.bassSlotDotEl) this.bassSlotDotEl.className = `hx-lane-dot ${meta.dotClass}`;
    if (this.toneDrawerOpen) this._syncToneDrawerDom();
  }

  _syncBarStrip() {
    const numBars = Math.max(1, Math.min(MAX_BARS, this.pattern.numBars || 1));

    document.querySelectorAll('#seq-bar-len-group button[data-bars]').forEach((b) => {
      b.classList.toggle('is-active', parseInt(b.dataset.bars, 10) === numBars);
    });

    const followBtn = document.getElementById('btn-seq-follow');
    if (followBtn) {
      followBtn.classList.toggle('is-active', this.followPlayhead);
      followBtn.querySelector('.hx-led')?.classList.toggle('is-emerald', this.followPlayhead);
    }

    const loopBtn = document.getElementById('btn-seq-loop-bar');
    if (loopBtn) {
      loopBtn.classList.toggle('is-active', this.loopSingleBar);
      loopBtn.querySelector('.hx-led')?.classList.toggle('is-amber', this.loopSingleBar);
    }

    const delBtn = document.getElementById('btn-seq-del-bar');
    if (delBtn) {
      delBtn.classList.toggle('is-dim', numBars <= 1);
      delBtn.title = numBars <= 1
        ? 'Clear Bar 1 (minimum 1 bar)'
        : 'Delete current bar & shift remaining bars left';
    }

    const copyBtn = document.getElementById('btn-seq-copy-bar');
    if (copyBtn) {
      const atMaxFinal = numBars >= MAX_BARS && this.currentBar >= MAX_BARS - 1;
      copyBtn.classList.toggle('is-dim', atMaxFinal);
      copyBtn.title = atMaxFinal
        ? 'At max 32 bars'
        : (this.currentBar === numBars - 1 ? 'Copy Current Bar to New Appended Bar' : 'Copy Current Bar to Next Bar');
    }

    const pagesWrap = document.getElementById('seq-bar-pages');
    if (!pagesWrap) return;
    pagesWrap.classList.toggle('is-dense-bars', numBars > 16);

    if (pagesWrap.childElementCount !== numBars) {
      pagesWrap.innerHTML = '';
      for (let b = 0; b < numBars; b++) {
        const btn = document.createElement('button');
        btn.className = 'hx-bar-page-btn';
        btn.dataset.barIdx = String(b);
        btn.title = `Select Bar ${b + 1} to Edit & Start/Jump Playback (Steps ${b * 16 + 1}–${b * 16 + 16})`;
        btn.textContent = String(b + 1);
        pagesWrap.appendChild(btn);
      }
    }

    for (let b = 0; b < numBars; b++) {
      const btn = pagesWrap.children[b];
      if (!btn) continue;
      btn.classList.toggle('is-current', b === this.currentBar);
      btn.classList.toggle('is-start-bar', b === this.selectedBar);
      btn.classList.toggle('is-loop-bar', this.loopSingleBar && b === this.selectedBar);
      btn.classList.toggle('is-playing-bar', b === this.playingBar);
      btn.classList.toggle('is-populated', this._isBarPopulated(b));
    }
  }

  _syncBarPagePlayheadOnly() {
    const pagesWrap = document.getElementById('seq-bar-pages');
    if (!pagesWrap) return;
    for (let b = 0; b < pagesWrap.childElementCount; b++) {
      pagesWrap.children[b].classList.toggle('is-playing-bar', b === this.playingBar);
    }
  }

  _bindLenControl(btn, part, lane) {
    let dragging = false;
    let startY = 0;
    let startLen = 16;

    btn.addEventListener('pointerdown', (e) => {
      if (e.button !== 0) return;
      e.preventDefault();
      dragging = true;
      startY = e.clientY;
      startLen = part === 'bass'
        ? this.pattern.bassSlotLength[this.activeBassSlot]
        : this.pattern.percLaneLength[lane];
      try { btn.setPointerCapture(e.pointerId); } catch (_) {}
    });
    btn.addEventListener('pointermove', (e) => {
      if (!dragging) return;
      const stepScale = this._getTotalSteps() > 64 ? 4 : 10;
      const delta = Math.round((startY - e.clientY) / stepScale);
      if (delta !== 0) {
        this.setLaneLength(part, lane, startLen + delta, true);
      }
    });
    const end = (e) => {
      if (!dragging) return;
      dragging = false;
      try { btn.releasePointerCapture(e.pointerId); } catch (_) {}
    };
    btn.addEventListener('pointerup', end);
    btn.addEventListener('pointercancel', end);
    btn.addEventListener('wheel', (e) => {
      e.preventDefault();
      const cur = part === 'bass'
        ? this.pattern.bassSlotLength[this.activeBassSlot]
        : this.pattern.percLaneLength[lane];
      this.setLaneLength(part, lane, cur + (e.deltaY < 0 ? 1 : -1), true);
    }, { passive: false });
    btn.addEventListener('dblclick', () => this.setLaneLength(part, lane, this._getTotalSteps(), true));
  }

  _buildDom() {
    this.container.innerHTML = '';
    this.laneLenBtns = [];
    this.slotTabEls = [];

    // 4 Micro-Percussion Lanes
    for (let lane = 0; lane < 4; lane++) {
      const row = document.createElement('div');
      row.className = 'hx-seq-row';

      const head = document.createElement('div');
      head.className = 'hx-seq-lane-head';

      const labelBtn = document.createElement('button');
      labelBtn.className = 'hx-seq-lane-label';
      labelBtn.title = `Audition ${LANE_META[lane].name}`;
      labelBtn.innerHTML = `<span class="hx-lane-dot ${LANE_META[lane].dotClass}"></span><span>${LANE_META[lane].name}</span>`;
      labelBtn.addEventListener('click', () => {
        if (typeof this.onLaneAudition === 'function') this.onLaneAudition(lane, 0.9);
      });

      const lenBtn = document.createElement('button');
      lenBtn.className = 'hx-lane-len';
      lenBtn.title = `Polymetric ${LANE_META[lane].name} Length · Drag/Scroll · Dbl-Click Full Pattern`;
      lenBtn.textContent = '16';
      this._bindLenControl(lenBtn, 'perc', lane);
      this.laneLenBtns.push(lenBtn);

      head.appendChild(labelBtn);
      head.appendChild(lenBtn);
      row.appendChild(head);

      this.percCells[lane] = [];
      for (let step = 0; step < STEPS_PER_BAR; step++) {
        const cell = document.createElement('div');
        cell.className = `hx-seq-step${step % 4 === 0 ? ' is-beat-start' : ''}`;
        cell.dataset.lane = String(lane);
        cell.dataset.step = String(step);
        cell.title = `${LANE_META[lane].name} Step ${step + 1} · Click toggle · Drag vertically for VEL / PITCH / TIMBRE lock`;
        cell.innerHTML = `<span class="hx-seq-step-num">${step + 1}</span><span class="hx-seq-plock-badge"></span><div class="hx-seq-vel-bar"></div>`;

        this._attachPercCellEvents(cell, lane, step);
        row.appendChild(cell);
        this.percCells[lane].push(cell);
      }

      this.container.appendChild(row);
    }

    // Compact Bass Slot Selector Strip directly above Bass step row
    const slotStrip = document.createElement('div');
    slotStrip.className = 'hx-bass-slot-strip';
    slotStrip.id = 'seq-bass-slot-strip';

    const tabsWrap = document.createElement('div');
    tabsWrap.className = 'hx-bass-slot-tabs';

    for (const meta of BASS_SLOT_META) {
      const tab = document.createElement('div');
      tab.className = `hx-bass-slot-tab${meta.index === 0 ? ' is-active' : ''}`;
      tab.dataset.bassSlot = String(meta.index);
      tab.title = `Select ${meta.name} Bass Sequencer Slot`;
      tab.innerHTML = `
        <span class="hx-lane-dot ${meta.dotClass}"></span>
        <span class="hx-slot-tab-name">${meta.name}</span>
        <span class="hx-slot-cap-dot" title="Captured Patch Locked"></span>
        <span class="hx-slot-pop-dot" title="Populated in current bar"></span>
        <button class="hx-slot-mute-btn" title="Mute / Unmute ${meta.name}">M</button>
      `;

      tab.addEventListener('click', (e) => {
        if (e.target.closest('.hx-slot-mute-btn')) return;
        this.setActiveBassSlot(meta.index);
      });

      tab.querySelector('.hx-slot-mute-btn')?.addEventListener('click', (e) => {
        e.stopPropagation();
        const cur = this.pattern.bassTones[meta.index];
        this.updateBassSlotTone(meta.index, { enabled: !cur.enabled }, true);
      });

      tabsWrap.appendChild(tab);
      this.slotTabEls.push(tab);
    }

    const slotTools = document.createElement('div');
    slotTools.className = 'hx-bass-slot-tools';
    slotTools.innerHTML = `
      <button id="btn-bass-slot-capture" class="hx-btn hx-btn-mini hx-btn-slot-capture" title="Capture current live keyboard patch &amp; FX into active Bass Slot">CAP</button>
      <button id="btn-bass-tone-toggle" class="hx-btn hx-btn-mini hx-btn-tone-toggle" title="Open / Close Collapsible Bass Slot Tone Submenu">TONE &#9662;</button>
      <button id="btn-bass-clear-slot" class="hx-btn hx-btn-mini" title="Clear All Steps in Active Bass Slot Only">CLR SLOT</button>
    `;

    slotTools.querySelector('#btn-bass-slot-capture')?.addEventListener('click', () => {
      this.triggerCaptureSlot(this.activeBassSlot);
    });
    slotTools.querySelector('#btn-bass-tone-toggle')?.addEventListener('click', () => {
      this.setToneDrawerOpen(!this.toneDrawerOpen);
    });
    slotTools.querySelector('#btn-bass-clear-slot')?.addEventListener('click', () => {
      this.clearActiveBassSlot(true);
    });

    slotStrip.appendChild(tabsWrap);
    slotStrip.appendChild(slotTools);
    this.container.appendChild(slotStrip);

    // Bass Note + Glide + Per-Step Wobble-Rate Lock + TIE/HOLD Lane (edits activeBassSlot)
    const bassRow = document.createElement('div');
    bassRow.className = 'hx-seq-row hx-seq-row-bass';
    bassRow.dataset.bassSlot = '0';
    this.bassRowEl = bassRow;

    const bassHead = document.createElement('div');
    bassHead.className = 'hx-seq-lane-head';

    const bassLabel = document.createElement('div');
    bassLabel.className = 'hx-seq-lane-label';
    bassLabel.innerHTML = `<span class="hx-lane-dot hx-dot-orange" id="seq-bass-active-dot"></span><span id="seq-bass-active-label">B1 MAIN</span>`;
    this.bassSlotDotEl = bassLabel.querySelector('#seq-bass-active-dot');
    this.bassSlotLabelEl = bassLabel.querySelector('#seq-bass-active-label');

    this.bassLenBtn = document.createElement('button');
    this.bassLenBtn.className = 'hx-lane-len';
    this.bassLenBtn.title = 'Polymetric Bass Slot Length · Drag/Scroll · Dbl-Click Full Pattern';
    this.bassLenBtn.textContent = '16';
    this._bindLenControl(this.bassLenBtn, 'bass', -1);

    bassHead.appendChild(bassLabel);
    bassHead.appendChild(this.bassLenBtn);
    bassRow.appendChild(bassHead);

    this.bassCells = [];
    for (let step = 0; step < STEPS_PER_BAR; step++) {
      const cell = document.createElement('div');
      cell.className = `hx-bass-cell${step % 4 === 0 ? ' is-beat-start' : ''}`;
      cell.dataset.step = String(step);
      cell.innerHTML = `
        <button class="hx-bass-note-btn" title="Click toggle · Drag right to HOLD/TIE · Drag up/down to transpose · Shift+Click toggle TIE · WOB mode paints wobble rate">C2</button>
        <div class="hx-bass-subrow">
          <button class="hx-bass-mini-tag" data-action="glide" title="Toggle Portamento Glide">GL</button>
          <button class="hx-bass-mini-tag" data-action="rate" title="Click cycle · Right-click reset · Per-Step Wobble Rate Lock (works mid-hold on tied notes)">WOB</button>
        </div>
      `;
      this._attachBassCellEvents(cell, step);
      bassRow.appendChild(cell);
      this.bassCells.push(cell);
    }

    this.container.appendChild(bassRow);
  }

  _attachPercCellEvents(cell, lane, localStep) {
    let dragging = false;
    let moved = false;
    let startY = 0;
    let startVal = 0.85;
    let globalStep = 0;

    cell.addEventListener('pointerdown', (e) => {
      globalStep = this.currentBar * STEPS_PER_BAR + localStep;
      if (e.button === 2) {
        const st = this.pattern.perc[lane][globalStep];
        if (this.editMode === 'pitch') st.pitchLockSemi = 0;
        else if (this.editMode === 'timbre') st.timbreLock = 0;
        else st.active = false;
        this._syncPercCell(lane, localStep);
        this._syncBarStrip();
        this._emitPercStep(lane, globalStep);
        return;
      }
      if (e.button !== 0) return;
      e.preventDefault();
      dragging = true;
      moved = false;
      startY = e.clientY;
      const st = this.pattern.perc[lane][globalStep];
      startVal = this.editMode === 'pitch' ? st.pitchLockSemi :
                 this.editMode === 'timbre' ? st.timbreLock : st.velocity;
      try { cell.setPointerCapture(e.pointerId); } catch (_) {}
    });

    cell.addEventListener('pointermove', (e) => {
      if (!dragging) return;
      const dy = startY - e.clientY;
      if (Math.abs(dy) > 4) {
        moved = true;
        const st = this.pattern.perc[lane][globalStep];
        st.active = true;
        if (this.editMode === 'pitch') {
          st.pitchLockSemi = Math.max(-24, Math.min(24, Math.round(startVal + dy / 3.0)));
        } else if (this.editMode === 'timbre') {
          st.timbreLock = Math.max(-1, Math.min(1, Number((startVal + dy / 45.0).toFixed(2))));
        } else {
          st.velocity = Math.max(0.12, Math.min(1.0, startVal + dy / 55.0));
        }
        this._syncPercCell(lane, localStep);
        this._syncBarStrip();
        this._emitPercStep(lane, globalStep);
      }
    });

    const finish = (e) => {
      if (!dragging) return;
      dragging = false;
      try { cell.releasePointerCapture(e.pointerId); } catch (_) {}
      if (!moved) {
        const st = this.pattern.perc[lane][globalStep];
        st.active = !st.active;
        if (st.active && st.velocity < 0.2) st.velocity = 0.85;
        this._syncPercCell(lane, localStep);
        this._syncBarStrip();
        this._emitPercStep(lane, globalStep);
      }
    };

    cell.addEventListener('pointerup', finish);
    cell.addEventListener('pointercancel', finish);
  }

  _findPrecedingBassNote(slot, globalStep) {
    const steps = this.pattern.bassSlots[slot];
    for (let g = globalStep - 1; g >= 0; g--) {
      if (steps[g]?.active) return steps[g].note;
    }
    return steps[globalStep]?.note ?? 36;
  }

  _transposeHeldSpan(slot, headGlobal, nextNote) {
    const total = this._getTotalSteps();
    const steps = this.pattern.bassSlots[slot];
    const head = steps[headGlobal];
    head.active = true;
    head.note = nextNote;
    this._emitBassStep(slot, headGlobal);

    for (let g = headGlobal + 1; g < total; g++) {
      const s = steps[g];
      if (!s.active || !s.tie) break;
      s.note = nextNote;
      this._emitBassStep(slot, g);
    }
    for (let ls = 0; ls < STEPS_PER_BAR; ls++) {
      this._syncBassCell(ls);
    }
  }

  _attachBassCellEvents(cell, localStep) {
    const noteBtn = cell.querySelector('.hx-bass-note-btn');
    const glideBtn = cell.querySelector('[data-action="glide"]');
    const rateBtn = cell.querySelector('[data-action="rate"]');

    let dragging = false;
    let dragMode = null;
    let startX = 0;
    let startY = 0;
    let startNote = 36;
    let startRateIdx = 0;
    let startGlobal = 0;
    let startSlot = 0;
    let barOff = 0;
    let lastPaintEnd = localStep;
    let holdSnapshots = null;

    const findLocalStepAtClientX = (clientX) => {
      for (let i = STEPS_PER_BAR - 1; i >= localStep; i--) {
        const r = this.bassCells[i]?.getBoundingClientRect();
        if (r && clientX >= r.left) return i;
      }
      return localStep;
    };

    const setRateByOptionIndex = (slot, g, optIdx) => {
      const clamped = Math.max(0, Math.min(RATE_LOCK_OPTIONS.length - 1, optIdx | 0));
      const st = this.pattern.bassSlots[slot][g];
      const nextDiv = RATE_LOCK_OPTIONS[clamped].div;
      if (st.wobbleRateLock === nextDiv) return;
      st.wobbleRateLock = nextDiv;
      this._syncBassCell(localStep);
      this._emitBassStep(slot, g);
    };

    const resetRateLock = (e) => {
      e.preventDefault();
      e.stopPropagation();
      const slot = this.activeBassSlot;
      const g = this.currentBar * STEPS_PER_BAR + localStep;
      const st = this.pattern.bassSlots[slot][g];
      st.wobbleRateLock = -1;
      this._syncBassCell(localStep);
      this._emitBassStep(slot, g);
    };

    noteBtn.addEventListener('pointerdown', (e) => {
      if (e.button === 2 && this.editMode === 'wob') {
        resetRateLock(e);
        return;
      }
      if (e.button !== 0) return;
      e.preventDefault();
      startSlot = this.activeBassSlot;
      barOff = this.currentBar * STEPS_PER_BAR;
      startGlobal = barOff + localStep;
      dragging = true;
      dragMode = null;
      startX = e.clientX;
      startY = e.clientY;
      startNote = this.pattern.bassSlots[startSlot][startGlobal].note;
      const curRate = this.pattern.bassSlots[startSlot][startGlobal].wobbleRateLock;
      startRateIdx = Math.max(0, RATE_LOCK_OPTIONS.findIndex((o) => o.div === curRate));
      lastPaintEnd = localStep;
      holdSnapshots = null;
      try { noteBtn.setPointerCapture(e.pointerId); } catch (_) {}
    });

    noteBtn.addEventListener('pointermove', (e) => {
      if (!dragging) return;
      const steps = this.pattern.bassSlots[startSlot];
      const dx = e.clientX - startX;
      const dy = startY - e.clientY;

      if (this.editMode === 'wob') {
        if (!dragMode && Math.abs(dy) > 6) {
          dragMode = 'wobRate';
        }
        if (dragMode === 'wobRate') {
          const nextIdx = Math.max(0, Math.min(RATE_LOCK_OPTIONS.length - 1, Math.round(startRateIdx + dy / 10)));
          setRateByOptionIndex(startSlot, startGlobal, nextIdx);
        }
        return;
      }

      if (!dragMode) {
        if (dx > 10 && Math.abs(dx) >= Math.abs(dy)) {
          dragMode = 'holdPaint';
          holdSnapshots = [];
          for (let i = localStep + 1; i < STEPS_PER_BAR; i++) {
            holdSnapshots[i] = { ...steps[barOff + i] };
          }
          const head = steps[startGlobal];
          head.active = true;
          head.tie = false;
          startNote = head.note;
          this._emitBassStep(startSlot, startGlobal);
        } else if (Math.abs(dy) > 6) {
          dragMode = 'pitch';
        }
      }

      if (dragMode === 'holdPaint') {
        const targetLocal = findLocalStepAtClientX(e.clientX);
        if (targetLocal !== lastPaintEnd) {
          const lo = Math.min(lastPaintEnd, targetLocal);
          const hi = Math.max(lastPaintEnd, targetLocal);
          for (let i = Math.max(localStep + 1, lo); i <= hi; i++) {
            const g = barOff + i;
            if (i <= targetLocal) {
              steps[g] = { ...steps[g], active: true, note: startNote, glide: false, tie: true };
            } else if (holdSnapshots && holdSnapshots[i]) {
              steps[g] = { ...holdSnapshots[i] };
            }
            this._emitBassStep(startSlot, g);
          }
          lastPaintEnd = targetLocal;
          for (let i = 0; i < STEPS_PER_BAR; i++) this._syncBassCell(i);
          this._syncBassSlotStrip();
          this._syncBarStrip();
        }
      } else if (dragMode === 'pitch') {
        const nextNote = Math.max(24, Math.min(72, Math.round(startNote + dy / 8)));
        if (nextNote !== steps[startGlobal].note || !steps[startGlobal].active) {
          this._transposeHeldSpan(startSlot, startGlobal, nextNote);
          this._syncBassSlotStrip();
          this._syncBarStrip();
        }
      }
    });

    const finishNote = (e) => {
      if (!dragging) return;
      dragging = false;
      const mode = dragMode;
      dragMode = null;
      holdSnapshots = null;
      try { noteBtn.releasePointerCapture(e.pointerId); } catch (_) {}

      if (!mode) {
        const st = this.pattern.bassSlots[startSlot][startGlobal];
        if (this.editMode === 'wob') {
          const curIdx = Math.max(0, RATE_LOCK_OPTIONS.findIndex((o) => o.div === st.wobbleRateLock));
          const nextIdx = (curIdx + 1) % RATE_LOCK_OPTIONS.length;
          setRateByOptionIndex(startSlot, startGlobal, nextIdx);
          return;
        }
        if (this.editMode === 'hold' || e.shiftKey) {
          if (st.active && st.tie) {
            st.tie = false;
          } else {
            st.note = this._findPrecedingBassNote(startSlot, startGlobal);
            st.active = true;
            st.tie = true;
          }
        } else {
          st.active = !st.active;
          st.tie = false;
        }
        for (let i = 0; i < STEPS_PER_BAR; i++) this._syncBassCell(i);
        this._syncBassSlotStrip();
        this._syncBarStrip();
        this._emitBassStep(startSlot, startGlobal);
      }
    };

    noteBtn.addEventListener('pointerup', finishNote);
    noteBtn.addEventListener('pointercancel', finishNote);

    cell.addEventListener('pointerdown', (e) => {
      if (e.button === 2 && this.editMode === 'wob') {
        resetRateLock(e);
      }
    });

    cell.addEventListener('wheel', (e) => {
      e.preventDefault();
      const slot = this.activeBassSlot;
      const g = this.currentBar * STEPS_PER_BAR + localStep;
      const st = this.pattern.bassSlots[slot][g];
      if (this.editMode === 'wob') {
        const curIdx = Math.max(0, RATE_LOCK_OPTIONS.findIndex((o) => o.div === st.wobbleRateLock));
        setRateByOptionIndex(slot, g, curIdx + (e.deltaY < 0 ? 1 : -1));
        return;
      }
      const nextNote = Math.max(24, Math.min(72, st.note + (e.deltaY < 0 ? 1 : -1)));
      this._transposeHeldSpan(slot, g, nextNote);
      this._syncBassSlotStrip();
      this._syncBarStrip();
    }, { passive: false });

    glideBtn.addEventListener('click', (e) => {
      e.stopPropagation();
      const slot = this.activeBassSlot;
      const g = this.currentBar * STEPS_PER_BAR + localStep;
      const st = this.pattern.bassSlots[slot][g];
      st.glide = !st.glide;
      this._syncBassCell(localStep);
      this._emitBassStep(slot, g);
    });

    rateBtn.addEventListener('pointerdown', (e) => {
      if (e.button === 2) {
        resetRateLock(e);
      }
    });
    rateBtn.addEventListener('contextmenu', (e) => {
      resetRateLock(e);
    });
    rateBtn.addEventListener('click', (e) => {
      e.stopPropagation();
      const slot = this.activeBassSlot;
      const g = this.currentBar * STEPS_PER_BAR + localStep;
      const st = this.pattern.bassSlots[slot][g];
      const curIdx = Math.max(0, RATE_LOCK_OPTIONS.findIndex((o) => o.div === st.wobbleRateLock));
      setRateByOptionIndex(slot, g, (curIdx + 1) % RATE_LOCK_OPTIONS.length);
    });
  }

  _emitPercStep(lane, globalStep) {
    if (typeof this.onStepUpdate === 'function') {
      const st = this.pattern.perc[lane][globalStep];
      this.onStepUpdate({
        part: 'perc',
        lane,
        step: globalStep,
        active: st.active,
        velocity: st.velocity,
        microTiming: st.microTiming,
        probability: st.probability,
        pitchLockSemi: st.pitchLockSemi,
        timbreLock: st.timbreLock
      });
    }
  }

  _emitBassStep(slot, globalStep) {
    if (typeof this.onStepUpdate === 'function') {
      const st = this.pattern.bassSlots[slot][globalStep];
      this.onStepUpdate({
        part: 'bass',
        bassSlot: slot,
        lane: slot,
        step: globalStep,
        active: st.active,
        gate: st.active,
        note: st.note,
        midiNote: st.note,
        velocity: st.velocity,
        glide: st.glide,
        slide: st.glide,
        accent: st.accent,
        rateLock: st.wobbleRateLock,
        wobbleRateLock: st.wobbleRateLock,
        tie: Boolean(st.tie)
      });
    }
  }

  _syncPercCell(lane, localStep) {
    const cell = this.percCells[lane]?.[localStep];
    if (!cell) return;
    const g = this.currentBar * STEPS_PER_BAR + localStep;
    const st = this.pattern.perc[lane][g];
    const len = this.pattern.percLaneLength[lane] || 16;
    cell.classList.toggle('is-on', st.active);
    cell.classList.toggle('is-beyond-len', g >= len);

    const numEl = cell.querySelector('.hx-seq-step-num');
    if (numEl) numEl.textContent = String(localStep + 1);

    const bar = cell.querySelector('.hx-seq-vel-bar');
    const badge = cell.querySelector('.hx-seq-plock-badge');

    if (bar) {
      if (!st.active) {
        bar.style.height = '0%';
      } else if (this.editMode === 'pitch') {
        const pct = Math.round(((st.pitchLockSemi + 24) / 48) * 100);
        bar.style.height = `${Math.max(8, pct)}%`;
      } else if (this.editMode === 'timbre') {
        const pct = Math.round(((st.timbreLock + 1) / 2) * 100);
        bar.style.height = `${Math.max(8, pct)}%`;
      } else {
        bar.style.height = `${Math.round(st.velocity * 100)}%`;
      }
    }

    if (badge) {
      badge.classList.remove('is-timbre');
      if (!st.active) {
        badge.textContent = '';
      } else if (this.editMode === 'pitch' && st.pitchLockSemi !== 0) {
        badge.textContent = `${st.pitchLockSemi > 0 ? '+' : ''}${Math.round(st.pitchLockSemi)}`;
      } else if (this.editMode === 'timbre' && Math.abs(st.timbreLock) > 0.04) {
        badge.classList.add('is-timbre');
        badge.textContent = `${st.timbreLock > 0 ? '+' : ''}${Math.round(st.timbreLock * 100)}`;
      } else if (st.pitchLockSemi !== 0) {
        badge.textContent = `${st.pitchLockSemi > 0 ? '+' : ''}${Math.round(st.pitchLockSemi)}`;
      } else {
        badge.textContent = '';
      }
    }
  }

  _syncBassCell(localStep) {
    const cell = this.bassCells[localStep];
    if (!cell) return;
    const slot = this.activeBassSlot;
    const steps = this.pattern.bassSlots[slot];
    const g = this.currentBar * STEPS_PER_BAR + localStep;
    const st = steps[g];
    const total = this._getTotalSteps();
    const len = this.pattern.bassSlotLength[slot] || 16;

    const nextG = g + 1;
    const hasNextTie = nextG < total && steps[nextG]?.active && steps[nextG]?.tie;
    const isTie = Boolean(st.active && st.tie);
    const isHoldStart = st.active && !isTie && hasNextTie && localStep < STEPS_PER_BAR - 1;
    const isHoldMid = isTie && hasNextTie && localStep < STEPS_PER_BAR - 1;
    const isHoldEnd = isTie && (!hasNextTie || localStep === STEPS_PER_BAR - 1);
    const isBarContOut = st.active && localStep === STEPS_PER_BAR - 1 && (this.currentBar + 1 < this.pattern.numBars) && hasNextTie;
    const isBarContIn = isTie && localStep === 0 && this.currentBar > 0;

    cell.classList.toggle('is-on', st.active);
    cell.classList.toggle('is-tie', isTie);
    cell.classList.toggle('is-hold-start', isHoldStart);
    cell.classList.toggle('is-hold-mid', isHoldMid);
    cell.classList.toggle('is-hold-end', isHoldEnd);
    cell.classList.toggle('is-bar-cont-out', isBarContOut);
    cell.classList.toggle('is-bar-cont-in', isBarContIn);
    cell.classList.toggle('is-beyond-len', g >= len);

    const noteBtn = cell.querySelector('.hx-bass-note-btn');
    const glideBtn = cell.querySelector('[data-action="glide"]');
    const rateBtn = cell.querySelector('[data-action="rate"]');
    if (noteBtn) {
      if (!st.active) {
        noteBtn.textContent = '·';
      } else if (isTie) {
        noteBtn.textContent = isBarContOut ? '━━→' : (isBarContIn ? '→━━' : '━━━');
      } else {
        noteBtn.textContent = isBarContOut ? `${formatMidiNote(st.note)}→` : formatMidiNote(st.note);
      }
    }
    if (glideBtn) glideBtn.classList.toggle('is-glide', st.glide);
    if (rateBtn) {
      const opt = RATE_LOCK_OPTIONS.find((o) => o.div === st.wobbleRateLock) || RATE_LOCK_OPTIONS[0];
      rateBtn.textContent = opt.label;
      rateBtn.classList.toggle('is-rate', opt.div >= 0);
    }
  }

  _syncDom() {
    for (let l = 0; l < 4; l++) {
      if (this.laneLenBtns[l]) this.laneLenBtns[l].textContent = String(this.pattern.percLaneLength[l] || 16);
      for (let s = 0; s < STEPS_PER_BAR; s++) this._syncPercCell(l, s);
    }
    if (this.bassLenBtn) this.bassLenBtn.textContent = String(this.pattern.bassSlotLength[this.activeBassSlot] || 16);
    for (let s = 0; s < STEPS_PER_BAR; s++) this._syncBassCell(s);
    this._syncBassSlotStrip();
    this._syncBarStrip();
    this._syncGridPlayhead();
    this._syncBassSlotPlayheadActivity();
    this._syncSwingIndicators();
  }
}
