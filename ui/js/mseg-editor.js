/**
 * @file mseg-editor.js
 * @brief Interactive 16-Node Bezier/Tension Wobble MSEG Curve Editor
 *        for Wobble 1 & Wobble 2 + Live Sweeping Playhead
 *        + Extracted Sample Pitch & Amplitude Curve Overlay.
 */

export const MSEG_PRESET_SHAPES = [
  // 0: SINE WUB (exact parity with WobbleMseg::makePresetCurve)
  [
    { time: 0.00, value: 0.00, tension: -0.42 },
    { time: 0.25, value: 0.50, tension:  0.42 },
    { time: 0.50, value: 1.00, tension: -0.42 },
    { time: 0.75, value: 0.50, tension:  0.42 },
    { time: 1.00, value: 0.00, tension:  0.00 }
  ],
  // 1: SHARKFIN
  [
    { time: 0.00, value: 0.00, tension: 0.35 },
    { time: 0.14, value: 1.00, tension: 0.52 },
    { time: 0.55, value: 0.22, tension: 0.35 },
    { time: 1.00, value: 0.00, tension: 0.00 }
  ],
  // 2: SAW DROP
  [
    { time: 0.00, value: 0.00, tension: 0.20 },
    { time: 0.02, value: 1.00, tension: 0.22 },
    { time: 0.96, value: 0.02, tension: 0.10 },
    { time: 1.00, value: 0.00, tension: 0.00 }
  ],
  // 3: TRIPLET WOB
  [
    { time: 0.000, value: 0.00, tension: 0.15 },
    { time: 0.167, value: 0.94, tension: 0.25 },
    { time: 0.333, value: 0.08, tension: 0.15 },
    { time: 0.500, value: 1.00, tension: 0.25 },
    { time: 0.667, value: 0.06, tension: 0.15 },
    { time: 0.833, value: 0.86, tension: 0.30 },
    { time: 1.000, value: 0.00, tension: 0.00 }
  ],
  // 4: RIDDIM CHOP
  [
    { time: 0.00, value: 0.00, tension:  0.50 },
    { time: 0.04, value: 1.00, tension: -0.25 },
    { time: 0.42, value: 0.88, tension:  0.40 },
    { time: 0.52, value: 0.04, tension:  0.00 },
    { time: 0.58, value: 0.04, tension:  0.35 },
    { time: 0.68, value: 0.42, tension:  0.45 },
    { time: 0.82, value: 0.00, tension:  0.00 },
    { time: 1.00, value: 0.00, tension:  0.00 }
  ],
  // 5: NEURO SWELL
  [
    { time: 0.00, value: 0.02, tension: -0.62 },
    { time: 0.68, value: 0.78, tension: -0.30 },
    { time: 0.86, value: 1.00, tension:  0.45 },
    { time: 0.98, value: 0.04, tension:  0.00 },
    { time: 1.00, value: 0.00, tension:  0.00 }
  ],
  // 6: STUTTER
  [
    { time: 0.00, value: 0.00, tension: 0.40 },
    { time: 0.03, value: 0.64, tension: 0.30 },
    { time: 0.21, value: 0.02, tension: 0.00 },
    { time: 0.25, value: 0.02, tension: 0.40 },
    { time: 0.28, value: 0.78, tension: 0.30 },
    { time: 0.46, value: 0.02, tension: 0.00 },
    { time: 0.50, value: 0.02, tension: 0.40 },
    { time: 0.53, value: 0.90, tension: 0.30 },
    { time: 0.71, value: 0.02, tension: 0.00 },
    { time: 0.75, value: 0.02, tension: 0.40 },
    { time: 0.78, value: 1.00, tension: 0.35 },
    { time: 0.96, value: 0.00, tension: 0.00 },
    { time: 1.00, value: 0.00, tension: 0.00 }
  ],
  // 7: PLUCK
  [
    { time: 0.000, value: 0.00, tension: 0.40 },
    { time: 0.010, value: 1.00, tension: 0.68 },
    { time: 0.180, value: 0.26, tension: 0.55 },
    { time: 0.550, value: 0.04, tension: 0.30 },
    { time: 1.000, value: 0.00, tension: 0.00 }
  ]
];

// Complex Polyrhythmic Curves (<= 16 nodes each, sent as custom MsegCurveData via msegUpdate)
export const MSEG_RHYTHM_PRESETS = {
  // 3+3+2 Tresillo groove (pulses at 0/8, 3/8, 6/8) — 11 nodes
  tresillo: [
    { time: 0.000, value: 0.00, tension:  0.40 },
    { time: 0.020, value: 1.00, tension:  0.55 },
    { time: 0.340, value: 0.06, tension:  0.00 },
    { time: 0.375, value: 0.06, tension:  0.42 },
    { time: 0.395, value: 0.94, tension:  0.52 },
    { time: 0.715, value: 0.06, tension:  0.00 },
    { time: 0.750, value: 0.06, tension:  0.42 },
    { time: 0.770, value: 0.88, tension:  0.48 },
    { time: 0.955, value: 0.04, tension:  0.15 },
    { time: 1.000, value: 0.00, tension:  0.00 }
  ],
  // 5-pulse Euclidean polyrhythm E(5,16) at 0, 3, 6, 10, 13 / 16 — 12 nodes
  poly5: [
    { time: 0.000, value: 0.00, tension:  0.45 },
    { time: 0.015, value: 1.00, tension:  0.58 },
    { time: 0.175, value: 0.05, tension:  0.45 },
    { time: 0.190, value: 0.86, tension:  0.55 },
    { time: 0.360, value: 0.04, tension:  0.45 },
    { time: 0.375, value: 0.96, tension:  0.56 },
    { time: 0.610, value: 0.04, tension:  0.45 },
    { time: 0.625, value: 0.84, tension:  0.55 },
    { time: 0.798, value: 0.05, tension:  0.45 },
    { time: 0.813, value: 0.92, tension:  0.56 },
    { time: 0.980, value: 0.02, tension:  0.00 },
    { time: 1.000, value: 0.00, tension:  0.00 }
  ],
  // 7-pulse hypnotic Berlin Euclidean polyrhythm E(7,16) at 0, 2, 5, 7, 9, 12, 14 / 16 — 16 nodes
  poly7: [
    { time: 0.000, value: 0.00, tension:  0.45 },
    { time: 0.015, value: 1.00, tension:  0.58 },
    { time: 0.120, value: 0.06, tension:  0.45 },
    { time: 0.135, value: 0.76, tension:  0.55 },
    { time: 0.305, value: 0.05, tension:  0.45 },
    { time: 0.320, value: 0.94, tension:  0.58 },
    { time: 0.432, value: 0.06, tension:  0.45 },
    { time: 0.445, value: 0.74, tension:  0.55 },
    { time: 0.558, value: 0.05, tension:  0.45 },
    { time: 0.570, value: 0.88, tension:  0.56 },
    { time: 0.742, value: 0.05, tension:  0.45 },
    { time: 0.755, value: 0.80, tension:  0.55 },
    { time: 0.868, value: 0.06, tension:  0.45 },
    { time: 0.880, value: 0.92, tension:  0.58 },
    { time: 0.990, value: 0.02, tension:  0.00 },
    { time: 1.000, value: 0.00, tension:  0.00 }
  ],
  // Syncopated UKG 2-step bounce (offbeat push + ghost skip) — 13 nodes
  sync: [
    { time: 0.000, value: 0.05, tension:  0.48 },
    { time: 0.020, value: 0.92, tension:  0.52 },
    { time: 0.165, value: 0.10, tension: -0.35 },
    { time: 0.210, value: 0.68, tension:  0.45 },
    { time: 0.345, value: 0.06, tension: -0.45 },
    { time: 0.405, value: 1.00, tension:  0.50 },
    { time: 0.580, value: 0.08, tension:  0.40 },
    { time: 0.625, value: 0.76, tension:  0.52 },
    { time: 0.740, value: 0.12, tension: -0.40 },
    { time: 0.820, value: 0.52, tension:  0.40 },
    { time: 0.875, value: 0.96, tension:  0.58 },
    { time: 0.985, value: 0.04, tension:  0.00 },
    { time: 1.000, value: 0.00, tension:  0.00 }
  ]
};

export class MsegEditor {
  /**
   * @param {HTMLCanvasElement} canvas
   * @param {Object} options
   */
  constructor(canvas, options = {}) {
    this.canvas = canvas;
    this.ctx = canvas ? canvas.getContext('2d') : null;
    this.onMsegChange = options.onMsegChange || null;
    this.onSampleCurvesChange = options.onSampleCurvesChange || null;
    this.maxNodes = 16;

    this.editTarget = 'wob1'; // 'wob1' | 'wob2' | 'pitch' | 'amp'
    this.curveSlot = 0;       // 0 = Slot A, 1 = Slot B
    this.activeIndex = 0;     // 0 = Wobble 1, 1 = Wobble 2
    this.oneShot = [false, false]; // false = Looping Wobble LFO, true = 1-Shot Triggered Env
    this.curves = [
      this._cloneNodes(MSEG_PRESET_SHAPES[0]), // Sine Wub for Wobble 1
      this._cloneNodes(MSEG_PRESET_SHAPES[1])  // Sharkfin for Wobble 2
    ];

    this.phases = [0.0, 0.0];
    this.values = [0.0, 0.0];
    this.playheadActive = false;
    this.showExtractedCurves = true;

    // Extracted & drawable Ultra-style pitch (-24..+24 st) & amp (0..1) curves per sample slot
    this.slotPitchCurves = [new Float32Array(64), new Float32Array(64)];
    this.slotAmpCurves = [new Float32Array(64), new Float32Array(64)];
    for (let s = 0; s < 2; s++) {
      for (let i = 0; i < 64; i++) {
        const t = i / 63;
        this.slotPitchCurves[s][i] = s === 0
          ? 4.5 * Math.exp(-t * 5.2) - 0.5 * Math.sin(t * Math.PI * 2)
          : 0.0;
        this.slotAmpCurves[s][i] = Math.min(1, t * 8.0) * Math.exp(-t * (s === 0 ? 1.15 : 1.6));
      }
    }
    this.pitchCurve = this.slotPitchCurves[0];
    this.ampCurve = this.slotAmpCurves[0];

    this._pad = { top: 14, right: 16, bottom: 20, left: 38 };
    this._width = 800;
    this._height = 200;
    this._dpr = 1;
    this._drag = null; // { type: 'node'|'tension'|'paintCurve', ... }
    this._hover = null;
    this._lastCurveEmitMs = 0;
    this._maxUndo = 20;
    this._undoStacks = { wob1: [], wob2: [], pitch: [], amp: [] };

    this._attachEvents();
    this.resize();
  }

  _pushUndo(targetKey = this.editTarget) {
    const stack = this._undoStacks[targetKey];
    if (!stack) return;
    if (targetKey === 'wob1' || targetKey === 'wob2') {
      const idx = targetKey === 'wob2' ? 1 : 0;
      stack.push({
        nodes: this._cloneNodes(this.curves[idx]),
        oneShot: Boolean(this.oneShot[idx])
      });
    } else {
      const slot = this.curveSlot;
      stack.push({
        slot,
        pitch: Float32Array.from(this.slotPitchCurves[slot]),
        amp: Float32Array.from(this.slotAmpCurves[slot])
      });
    }
    if (stack.length > this._maxUndo) stack.shift();
  }

  undoActiveCurve(notify = true) {
    const key = this.editTarget;
    const stack = this._undoStacks[key];
    if (!stack || stack.length === 0) return false;
    const snap = stack.pop();
    if (key === 'wob1' || key === 'wob2') {
      const idx = key === 'wob2' ? 1 : 0;
      this.curves[idx] = this._cloneNodes(snap.nodes);
      this.oneShot[idx] = Boolean(snap.oneShot);
      if (notify) this._emitUpdate(idx);
    } else {
      const slot = snap.slot === 1 ? 1 : 0;
      this.curveSlot = slot;
      this.slotPitchCurves[slot] = Float32Array.from(snap.pitch);
      this.slotAmpCurves[slot] = Float32Array.from(snap.amp);
      this.pitchCurve = this.slotPitchCurves[slot];
      this.ampCurve = this.slotAmpCurves[slot];
      if (notify) this._emitSampleCurves(true);
    }
    return true;
  }

  resetActiveCurve(defaultShapeIndex = null, notify = true) {
    if (this.editTarget === 'pitch' || this.editTarget === 'amp') {
      this.resetActiveSampleCurve(notify);
      return;
    }
    const idx = this.activeIndex;
    const shapeIdx = Number.isFinite(defaultShapeIndex)
      ? Math.max(0, Math.min(MSEG_PRESET_SHAPES.length - 1, Math.round(defaultShapeIndex)))
      : (idx === 0 ? 0 : 1);
    this._pushUndo(idx === 0 ? 'wob1' : 'wob2');
    this.curves[idx] = this._cloneNodes(MSEG_PRESET_SHAPES[shapeIdx]);
    if (notify) this._emitUpdate(idx);
  }

  _cloneNodes(nodes) {
    return nodes.map((n) => {
      const tVal = Number(n.curveTension ?? n.tension) || 0;
      const clampedTension = Math.max(-1, Math.min(1, tVal));
      return {
        time: Math.max(0, Math.min(1, Number(n.time) || 0)),
        value: Math.max(0, Math.min(1, Number(n.value) || 0)),
        tension: clampedTension,
        curveTension: clampedTension
      };
    });
  }

  resize() {
    if (!this.canvas) return;
    const rect = this.canvas.getBoundingClientRect();
    if (rect.width < 10 || rect.height < 10) return;
    this._dpr = Math.min(window.devicePixelRatio || 1, 2);
    this._width = rect.width;
    this._height = rect.height;
    const tw = Math.round(rect.width * this._dpr);
    const th = Math.round(rect.height * this._dpr);
    if (this.canvas.width !== tw || this.canvas.height !== th) {
      this.canvas.width = tw;
      this.canvas.height = th;
    }
  }

  setEditTarget(target) {
    if (target === 'wob1' || target === 'wob2' || target === 'pitch' || target === 'amp') {
      this.editTarget = target;
      if (target === 'wob1') this.activeIndex = 0;
      else if (target === 'wob2') this.activeIndex = 1;
    }
  }

  setCurveSlot(slot) {
    this.curveSlot = slot === 1 ? 1 : 0;
    this.pitchCurve = this.slotPitchCurves[this.curveSlot];
    this.ampCurve = this.slotAmpCurves[this.curveSlot];
  }

  setActiveMseg(index) {
    this.activeIndex = index === 1 ? 1 : 0;
    this.editTarget = this.activeIndex === 1 ? 'wob2' : 'wob1';
  }

  resetActiveSampleCurve(notify = true) {
    this._pushUndo(this.editTarget);
    const slot = this.curveSlot;
    if (this.editTarget === 'pitch') {
      this.slotPitchCurves[slot].fill(0.0);
    } else if (this.editTarget === 'amp') {
      this.slotAmpCurves[slot].fill(1.0);
    }
    if (notify) this._emitSampleCurves(true);
  }

  _emitSampleCurves(force = false) {
    if (typeof this.onSampleCurvesChange !== 'function') return;
    const now = performance.now();
    if (!force && now - this._lastCurveEmitMs < 32) return;
    this._lastCurveEmitMs = now;
    const slot = this.curveSlot;
    this.onSampleCurvesChange(
      slot,
      Array.from(this.slotPitchCurves[slot]),
      Array.from(this.slotAmpCurves[slot])
    );
  }

  setOneShot(msegIndex, isOneShot, notify = true) {
    const idx = msegIndex === 1 ? 1 : 0;
    this.oneShot[idx] = Boolean(isOneShot);
    if (notify) this._emitUpdate(idx);
  }

  setShowExtractedCurves(show) {
    this.showExtractedCurves = Boolean(show);
  }

  setPresetShape(msegIndex, shapeIndex, notify = true) {
    const idx = msegIndex === 1 ? 1 : 0;
    const preset = MSEG_PRESET_SHAPES[Math.max(0, Math.min(MSEG_PRESET_SHAPES.length - 1, shapeIndex))];
    if (notify) this._pushUndo(idx === 0 ? 'wob1' : 'wob2');
    this.curves[idx] = this._cloneNodes(preset);
    if (notify) this._emitUpdate(idx);
  }

  setRhythmPreset(msegIndex, rhythmKey, notify = true) {
    const idx = msegIndex === 1 ? 1 : 0;
    const preset = MSEG_RHYTHM_PRESETS[rhythmKey];
    if (!preset) return;
    if (notify) this._pushUndo(idx === 0 ? 'wob1' : 'wob2');
    this.curves[idx] = this._cloneNodes(preset);
    if (notify) this._emitUpdate(idx);
  }

  setCurveData(msegIndex, nodes, oneShot) {
    const idx = msegIndex === 1 ? 1 : 0;
    if (typeof oneShot === 'boolean') this.oneShot[idx] = oneShot;
    if (!Array.isArray(nodes) || nodes.length < 2) return;
    const cleaned = this._cloneNodes(nodes.slice(0, this.maxNodes)).sort((a, b) => a.time - b.time);
    cleaned[0].time = 0.0;
    cleaned[cleaned.length - 1].time = 1.0;
    this.curves[idx] = cleaned;
  }

  setExtractedCurves(pitchCurveSemi, ampCurve, slot = 0) {
    const idx = slot === 1 ? 1 : 0;
    const pDst = this.slotPitchCurves[idx];
    const aDst = this.slotAmpCurves[idx];
    if (pitchCurveSemi && pitchCurveSemi.length) {
      const n = Math.min(64, pitchCurveSemi.length);
      for (let i = 0; i < n; i++) pDst[i] = Math.max(-24, Math.min(24, Number(pitchCurveSemi[i]) || 0));
    }
    if (ampCurve && ampCurve.length) {
      const n = Math.min(64, ampCurve.length);
      for (let i = 0; i < n; i++) aDst[i] = Math.max(0, Math.min(1, Number(ampCurve[i]) || 0));
    }
    this.pitchCurve = this.slotPitchCurves[this.curveSlot];
    this.ampCurve = this.slotAmpCurves[this.curveSlot];
  }

  updatePlayhead(phase1, val1, phase2, val2, isActive = true) {
    this.playheadActive = Boolean(isActive);
    if (!this.playheadActive) return;
    this.phases[0] = ((phase1 % 1) + 1) % 1;
    this.values[0] = val1;
    this.phases[1] = ((phase2 % 1) + 1) % 1;
    this.values[1] = val2;
  }

  _evalSegment(v0, v1, t, tension) {
    // Exact C-infinity antisymmetric exponential shaping matching C++ WobbleMseg.cpp:
    // tension > 0 -> convex (fast initial transition easing into target)
    // tension < 0 -> concave (slow start accelerating into target)
    const clampedT = Math.max(0, Math.min(1, t));
    const c = Math.max(-1, Math.min(1, Number(tension) || 0));
    let shaped = clampedT;
    if (Math.abs(c) > 1.0e-4) {
      const k = c * 5.0;
      const denom = 1.0 - Math.exp(-k);
      shaped = Math.abs(denom) > 1.0e-7 ? (1.0 - Math.exp(-k * clampedT)) / denom : clampedT;
      shaped = Math.max(0, Math.min(1, shaped));
    }
    return v0 + (v1 - v0) * shaped;
  }

  evaluate(msegIndex, time01) {
    const nodes = this.curves[msegIndex];
    if (!nodes || nodes.length < 2) return 0;
    const t = Math.max(0, Math.min(1, time01));
    for (let i = 0; i < nodes.length - 1; i++) {
      const a = nodes[i];
      const b = nodes[i + 1];
      if (t <= b.time || i === nodes.length - 2) {
        const span = b.time - a.time;
        if (span < 1e-5) return b.value;
        const localT = (t - a.time) / span;
        return this._evalSegment(a.value, b.value, localT, a.tension);
      }
    }
    return nodes[nodes.length - 1].value;
  }

  _toScreen(time, val) {
    const plotW = Math.max(10, this._width - this._pad.left - this._pad.right);
    const plotH = Math.max(10, this._height - this._pad.top - this._pad.bottom);
    return {
      x: this._pad.left + time * plotW,
      y: this._pad.top + (1 - val) * plotH
    };
  }

  _fromScreen(x, y) {
    const plotW = Math.max(10, this._width - this._pad.left - this._pad.right);
    const plotH = Math.max(10, this._height - this._pad.top - this._pad.bottom);
    return {
      time: Math.max(0, Math.min(1, (x - this._pad.left) / plotW)),
      value: Math.max(0, Math.min(1, 1 - (y - this._pad.top) / plotH))
    };
  }

  _hitTest(x, y) {
    const nodes = this.curves[this.activeIndex];
    // 1. Test nodes first
    for (let i = 0; i < nodes.length; i++) {
      const pt = this._toScreen(nodes[i].time, nodes[i].value);
      const dist = Math.hypot(x - pt.x, y - pt.y);
      if (dist <= 10) return { type: 'node', idx: i };
    }
    // 2. Test segment tension handles
    for (let i = 0; i < nodes.length - 1; i++) {
      const a = nodes[i];
      const b = nodes[i + 1];
      if (b.time - a.time < 0.025) continue;
      const midT = (a.time + b.time) * 0.5;
      const midV = this._evalSegment(a.value, b.value, 0.5, a.tension);
      const pt = this._toScreen(midT, midV);
      if (Math.hypot(x - pt.x, y - pt.y) <= 9) {
        return { type: 'tension', idx: i };
      }
    }
    return null;
  }

  _emitUpdate(idx) {
    if (typeof this.onMsegChange === 'function') {
      this.onMsegChange(idx, this._cloneNodes(this.curves[idx]), Boolean(this.oneShot[idx]));
    }
  }

  _attachEvents() {
    if (!this.canvas) return;

    const paintSampleCurveAt = (x, y, flatten) => {
      const pos = this._fromScreen(x, y);
      const bin = Math.max(0, Math.min(63, Math.round(pos.time * 63)));
      const slot = this.curveSlot;
      const isPitch = this.editTarget === 'pitch';
      const arr = isPitch ? this.slotPitchCurves[slot] : this.slotAmpCurves[slot];
      const val = isPitch
        ? (flatten ? 0.0 : (pos.value * 48.0 - 24.0))
        : (flatten ? 1.0 : pos.value);

      if (this._drag && this._drag.lastBin >= 0 && Math.abs(bin - this._drag.lastBin) > 1) {
        const step = bin > this._drag.lastBin ? 1 : -1;
        const span = Math.abs(bin - this._drag.lastBin);
        for (let s = 1; s <= span; s++) {
          const idx = this._drag.lastBin + s * step;
          const t = s / span;
          arr[idx] = this._drag.lastVal + (val - this._drag.lastVal) * t;
        }
      } else {
        arr[bin] = val;
      }
      if (this._drag) {
        this._drag.lastBin = bin;
        this._drag.lastVal = val;
      }
      this._emitSampleCurves(false);
    };

    this.canvas.addEventListener('pointerdown', (e) => {
      const rect = this.canvas.getBoundingClientRect();
      const x = e.clientX - rect.left;
      const y = e.clientY - rect.top;

      // Direct Pitch / Amp Curve Painting Mode
      if (this.editTarget === 'pitch' || this.editTarget === 'amp') {
        if (e.button !== 0 && e.button !== 2) return;
        e.preventDefault();
        this._pushUndo(this.editTarget);
        try { this.canvas.setPointerCapture(e.pointerId); } catch (_) {}
        const flatten = (e.button === 2 || e.altKey);
        this._drag = { type: 'paintCurve', flatten, lastBin: -1, lastVal: 0 };
        paintSampleCurveAt(x, y, flatten);
        return;
      }

      const hit = this._hitTest(x, y);
      const undoKey = this.activeIndex === 0 ? 'wob1' : 'wob2';

      if (e.button === 2) {
        if (hit && hit.type === 'node') {
          const nodes = this.curves[this.activeIndex];
          if (e.shiftKey && hit.idx > 0 && hit.idx < nodes.length - 1 && nodes.length > 2) {
            // Shift+Right-Click intentionally deletes an interior node (with undo)
            this._pushUndo(undoKey);
            nodes.splice(hit.idx, 1);
            this._emitUpdate(this.activeIndex);
          } else {
            // Normal Right-Click NEVER deletes — resets node to neutral value & zero tension
            this._pushUndo(undoKey);
            const isEndpoint = (hit.idx === 0 || hit.idx === nodes.length - 1);
            nodes[hit.idx].value = isEndpoint ? 0.0 : 0.5;
            nodes[hit.idx].tension = 0.0;
            nodes[hit.idx].curveTension = 0.0;
            this._emitUpdate(this.activeIndex);
          }
        } else if (hit && hit.type === 'tension') {
          this._pushUndo(undoKey);
          this.curves[this.activeIndex][hit.idx].tension = 0.0;
          this.curves[this.activeIndex][hit.idx].curveTension = 0.0;
          this._emitUpdate(this.activeIndex);
        }
        return;
      }

      // Alt+Click intentionally deletes an interior node (with undo)
      if (e.button === 0 && e.altKey && hit && hit.type === 'node') {
        const nodes = this.curves[this.activeIndex];
        if (hit.idx > 0 && hit.idx < nodes.length - 1 && nodes.length > 2) {
          e.preventDefault();
          this._pushUndo(undoKey);
          nodes.splice(hit.idx, 1);
          this._emitUpdate(this.activeIndex);
        }
        return;
      }

      if (e.button !== 0 || !hit) return;
      e.preventDefault();
      this._pushUndo(undoKey);
      try { this.canvas.setPointerCapture(e.pointerId); } catch (_) {}

      const nodes = this.curves[this.activeIndex];
      this._drag = {
        type: hit.type,
        idx: hit.idx,
        startY: y,
        startTension: nodes[hit.idx].tension
      };
    });

    this.canvas.addEventListener('pointermove', (e) => {
      const rect = this.canvas.getBoundingClientRect();
      const x = e.clientX - rect.left;
      const y = e.clientY - rect.top;

      if (this._drag && this._drag.type === 'paintCurve') {
        paintSampleCurveAt(x, y, this._drag.flatten);
        return;
      }

      if (this.editTarget === 'pitch' || this.editTarget === 'amp') {
        this.canvas.style.cursor = 'crosshair';
        return;
      }

      if (!this._drag) {
        this._hover = this._hitTest(x, y);
        this.canvas.style.cursor = this._hover ? (this._hover.type === 'tension' ? 'ns-resize' : 'grab') : 'crosshair';
        return;
      }

      const nodes = this.curves[this.activeIndex];
      const idx = this._drag.idx;

      if (this._drag.type === 'node') {
        const pos = this._fromScreen(x, y);
        const node = nodes[idx];
        node.value = pos.value;
        if (idx === 0) {
          node.time = 0.0;
        } else if (idx === nodes.length - 1) {
          node.time = 1.0;
        } else {
          const minT = nodes[idx - 1].time + 0.01;
          const maxT = nodes[idx + 1].time - 0.01;
          node.time = Math.max(minT, Math.min(maxT, pos.time));
        }
        this._emitUpdate(this.activeIndex);
      } else if (this._drag.type === 'tension') {
        const a = nodes[idx];
        const b = nodes[idx + 1];
        const dir = b.value >= a.value ? 1 : -1;
        const delta = ((this._drag.startY - y) / 90.0) * dir;
        const nextT = Math.max(-0.98, Math.min(0.98, this._drag.startTension + delta));
        a.tension = nextT;
        a.curveTension = nextT;
        this._emitUpdate(this.activeIndex);
      }
    });

    const endDrag = (e) => {
      if (!this._drag) return;
      const wasPaint = this._drag.type === 'paintCurve';
      this._drag = null;
      try { this.canvas.releasePointerCapture(e.pointerId); } catch (_) {}
      if (wasPaint) this._emitSampleCurves(true);
    };

    this.canvas.addEventListener('pointerup', endDrag);
    this.canvas.addEventListener('pointercancel', endDrag);

    // Double-click: in MSEG mode delete/insert node; in Curve mode flatten active curve
    this.canvas.addEventListener('dblclick', (e) => {
      if (this.editTarget === 'pitch' || this.editTarget === 'amp') {
        this.resetActiveSampleCurve(true);
        return;
      }
      const rect = this.canvas.getBoundingClientRect();
      const x = e.clientX - rect.left;
      const y = e.clientY - rect.top;
      const nodes = this.curves[this.activeIndex];
      const hit = this._hitTest(x, y);
      const undoKey = this.activeIndex === 0 ? 'wob1' : 'wob2';

      if (hit && hit.type === 'node') {
        if (hit.idx > 0 && hit.idx < nodes.length - 1 && nodes.length > 2) {
          this._pushUndo(undoKey);
          nodes.splice(hit.idx, 1);
          this._emitUpdate(this.activeIndex);
        }
        return;
      }

      if (nodes.length >= this.maxNodes) return;
      const pos = this._fromScreen(x, y);
      if (pos.time <= 0.01 || pos.time >= 0.99) return;
      this._pushUndo(undoKey);
      nodes.push({ time: pos.time, value: pos.value, tension: 0.0, curveTension: 0.0 });
      nodes.sort((a, b) => a.time - b.time);
      this._emitUpdate(this.activeIndex);
    });
  }

  render() {
    if (!this.ctx || !this.canvas) return;
    if (this.canvas.offsetParent === null) return;
    this.resize();

    const ctx = this.ctx;
    const W = this._width;
    const H = this._height;
    const pad = this._pad;
    const plotW = Math.max(10, W - pad.left - pad.right);
    const plotH = Math.max(10, H - pad.top - pad.bottom);

    ctx.save();
    ctx.scale(this._dpr, this._dpr);

    // Background
    ctx.fillStyle = '#07080B';
    ctx.fillRect(0, 0, W, H);

    // 16-division rhythmic grid
    ctx.font = '700 8px "JetBrains Mono", Consolas, monospace';
    for (let i = 0; i <= 16; i++) {
      const gx = Math.round(pad.left + (i / 16) * plotW) + 0.5;
      ctx.strokeStyle = (i % 4 === 0) ? 'rgba(255, 255, 255, 0.1)' : 'rgba(255, 255, 255, 0.035)';
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(gx, pad.top);
      ctx.lineTo(gx, pad.top + plotH);
      ctx.stroke();

      if (i % 4 === 0) {
        ctx.fillStyle = '#5D6372';
        ctx.textAlign = 'center';
        ctx.textBaseline = 'top';
        ctx.fillText(i === 16 ? '1.0' : (i / 16).toFixed(2), gx, pad.top + plotH + 5);
      }
    }

    // Horizontal grid
    const isPitchEdit = this.editTarget === 'pitch';
    const isAmpEdit = this.editTarget === 'amp';
    const yLabels = isPitchEdit
      ? ['+24st', '+12st', '0st', '-12st', '-24st']
      : ['100%', '75%', '50%', '25%', '0%'];
    for (let j = 0; j <= 4; j++) {
      const gy = Math.round(pad.top + (j / 4) * plotH) + 0.5;
      ctx.strokeStyle = j === 2
        ? (isPitchEdit ? 'rgba(255, 176, 0, 0.25)' : 'rgba(255, 255, 255, 0.08)')
        : 'rgba(255, 255, 255, 0.04)';
      ctx.beginPath();
      ctx.moveTo(pad.left, gy);
      ctx.lineTo(pad.left + plotW, gy);
      ctx.stroke();
      ctx.fillStyle = (isPitchEdit && j === 2) ? '#FFB000' : '#5D6372';
      ctx.textAlign = 'right';
      ctx.textBaseline = 'middle';
      ctx.fillText(yLabels[j], pad.left - 5, gy);
    }

    // Dedicated Sample Curve Painting View (PITCH CRV or AMP CRV)
    if (isPitchEdit || isAmpEdit) {
      const pArr = this.slotPitchCurves[this.curveSlot];
      const aArr = this.slotAmpCurves[this.curveSlot];
      const midY = pad.top + plotH * 0.5;

      // Companion ghost reference curve
      if (isPitchEdit) {
        ctx.strokeStyle = 'rgba(36, 255, 106, 0.22)';
        ctx.lineWidth = 1.1;
        ctx.beginPath();
        for (let i = 0; i < 64; i++) {
          const px = pad.left + (i / 63) * plotW;
          const py = pad.top + (1 - aArr[i]) * plotH;
          if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
        }
        ctx.stroke();

        // Active Pitch Curve (-24..+24 st) fill-to-zero + vibrant amber stroke + points
        ctx.beginPath();
        ctx.moveTo(pad.left, midY);
        for (let i = 0; i < 64; i++) {
          const px = pad.left + (i / 63) * plotW;
          const norm = Math.max(0, Math.min(1, (pArr[i] + 24.0) / 48.0));
          ctx.lineTo(px, pad.top + (1 - norm) * plotH);
        }
        ctx.lineTo(pad.left + plotW, midY);
        ctx.closePath();
        ctx.fillStyle = 'rgba(255, 176, 0, 0.16)';
        ctx.fill();

        ctx.strokeStyle = '#FFB000';
        ctx.lineWidth = 2.2;
        ctx.beginPath();
        for (let i = 0; i < 64; i++) {
          const px = pad.left + (i / 63) * plotW;
          const norm = Math.max(0, Math.min(1, (pArr[i] + 24.0) / 48.0));
          const py = pad.top + (1 - norm) * plotH;
          if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
        }
        ctx.stroke();

        ctx.fillStyle = '#FFD25A';
        for (let i = 0; i < 64; i += 2) {
          const px = pad.left + (i / 63) * plotW;
          const norm = Math.max(0, Math.min(1, (pArr[i] + 24.0) / 48.0));
          ctx.beginPath();
          ctx.arc(px, pad.top + (1 - norm) * plotH, 2.3, 0, Math.PI * 2);
          ctx.fill();
        }
      } else {
        // Ghost pitch curve
        ctx.save();
        ctx.setLineDash([4, 3]);
        ctx.strokeStyle = 'rgba(255, 176, 0, 0.25)';
        ctx.lineWidth = 1.1;
        ctx.beginPath();
        for (let i = 0; i < 64; i++) {
          const px = pad.left + (i / 63) * plotW;
          const norm = Math.max(0, Math.min(1, (pArr[i] + 24.0) / 48.0));
          const py = pad.top + (1 - norm) * plotH;
          if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
        }
        ctx.stroke();
        ctx.restore();

        // Active Amp Curve (0..1) emerald envelope
        ctx.beginPath();
        ctx.moveTo(pad.left, pad.top + plotH);
        for (let i = 0; i < 64; i++) {
          const px = pad.left + (i / 63) * plotW;
          ctx.lineTo(px, pad.top + (1 - aArr[i]) * plotH);
        }
        ctx.lineTo(pad.left + plotW, pad.top + plotH);
        ctx.closePath();
        ctx.fillStyle = 'rgba(36, 255, 106, 0.16)';
        ctx.fill();

        ctx.strokeStyle = '#24FF6A';
        ctx.lineWidth = 2.2;
        ctx.beginPath();
        for (let i = 0; i < 64; i++) {
          const px = pad.left + (i / 63) * plotW;
          const py = pad.top + (1 - aArr[i]) * plotH;
          if (i === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py);
        }
        ctx.stroke();

        ctx.fillStyle = '#9BFFBC';
        for (let i = 0; i < 64; i += 2) {
          const px = pad.left + (i / 63) * plotW;
          ctx.beginPath();
          ctx.arc(px, pad.top + (1 - aArr[i]) * plotH, 2.3, 0, Math.PI * 2);
          ctx.fill();
        }
      }

      // Legend badge
      ctx.font = '700 8.5px "JetBrains Mono", Consolas, monospace';
      ctx.textAlign = 'right';
      ctx.textBaseline = 'top';
      ctx.fillStyle = isPitchEdit ? '#FFB000' : '#24FF6A';
      const slotLabel = this.curveSlot === 0 ? 'SLOT A' : 'SLOT B';
      ctx.fillText(`DRAWING ${slotLabel} ${isPitchEdit ? 'PITCH CURVE (-24..+24 ST)' : 'AMP ENVELOPE (0..100%)'} · DRAG TO PAINT · RIGHT-CLICK FLATTEN`, W - pad.right - 4, pad.top + 3);
      ctx.restore();
      return;
    }

    // Extracted Ultra-Style Amp & Pitch Curve Overlays (when editing WOB 1 / WOB 2)
    if (this.showExtractedCurves) {
      const pArr = this.slotPitchCurves[this.curveSlot];
      const aArr = this.slotAmpCurves[this.curveSlot];
      // Amp curve fill (subtle emerald)
      ctx.beginPath();
      ctx.moveTo(pad.left, pad.top + plotH);
      for (let i = 0; i < 64; i++) {
        const px = pad.left + (i / 63) * plotW;
        const py = pad.top + (1 - aArr[i]) * plotH;
        ctx.lineTo(px, py);
      }
      ctx.lineTo(pad.left + plotW, pad.top + plotH);
      ctx.closePath();
      ctx.fillStyle = 'rgba(36, 255, 106, 0.06)';
      ctx.fill();

      ctx.strokeStyle = 'rgba(36, 255, 106, 0.35)';
      ctx.lineWidth = 1.2;
      ctx.beginPath();
      for (let i = 0; i < 64; i++) {
        const px = pad.left + (i / 63) * plotW;
        const py = pad.top + (1 - aArr[i]) * plotH;
        if (i === 0) ctx.moveTo(px, py);
        else ctx.lineTo(px, py);
      }
      ctx.stroke();

      // Pitch curve dashed (amber, +/-24 semitones mapped around center)
      ctx.save();
      ctx.setLineDash([4, 3]);
      ctx.strokeStyle = 'rgba(255, 176, 0, 0.45)';
      ctx.lineWidth = 1.3;
      ctx.beginPath();
      for (let i = 0; i < 64; i++) {
        const normPitch = Math.max(0, Math.min(1, (pArr[i] + 24.0) / 48.0));
        const px = pad.left + (i / 63) * plotW;
        const py = pad.top + (1 - normPitch) * plotH;
        if (i === 0) ctx.moveTo(px, py);
        else ctx.lineTo(px, py);
      }
      ctx.stroke();
      ctx.restore();
    }

    // Draw inactive wobble curve faintly as ghost reference
    const ghostIdx = this.activeIndex === 0 ? 1 : 0;
    const ghostColor = ghostIdx === 0 ? 'rgba(238, 89, 43, 0.28)' : 'rgba(72, 209, 255, 0.28)';
    this._drawCurvePath(ctx, ghostIdx, ghostColor, null, 1.4);

    // Draw active wobble curve
    const activeStroke = this.activeIndex === 0 ? '#EE592B' : '#48D1FF';
    const activeFill = this.activeIndex === 0 ? 'rgba(238, 89, 43, 0.16)' : 'rgba(72, 209, 255, 0.14)';
    this._drawCurvePath(ctx, this.activeIndex, activeStroke, activeFill, 2.4);

    // Draw tension midpoint diamonds & node handles for active curve
    const nodes = this.curves[this.activeIndex];
    for (let i = 0; i < nodes.length - 1; i++) {
      const a = nodes[i];
      const b = nodes[i + 1];
      if (b.time - a.time < 0.025) continue;
      const midT = (a.time + b.time) * 0.5;
      const midV = this._evalSegment(a.value, b.value, 0.5, a.tension);
      const pt = this._toScreen(midT, midV);
      const isHot = (this._hover && this._hover.type === 'tension' && this._hover.idx === i) ||
                    (this._drag && this._drag.type === 'tension' && this._drag.idx === i);
      ctx.save();
      ctx.translate(pt.x, pt.y);
      ctx.rotate(Math.PI / 4);
      ctx.fillStyle = isHot ? '#FFB000' : '#1A1E26';
      ctx.strokeStyle = isHot ? '#FFFFFF' : activeStroke;
      ctx.lineWidth = 1.3;
      ctx.fillRect(-3.5, -3.5, 7, 7);
      ctx.strokeRect(-3.5, -3.5, 7, 7);
      ctx.restore();
    }

    for (let i = 0; i < nodes.length; i++) {
      const pt = this._toScreen(nodes[i].time, nodes[i].value);
      const isHot = (this._hover && this._hover.type === 'node' && this._hover.idx === i) ||
                    (this._drag && this._drag.type === 'node' && this._drag.idx === i);
      ctx.beginPath();
      ctx.arc(pt.x, pt.y, isHot ? 6 : 4.8, 0, Math.PI * 2);
      ctx.fillStyle = isHot ? '#FFFFFF' : '#111215';
      ctx.fill();
      ctx.lineWidth = 2;
      ctx.strokeStyle = activeStroke;
      ctx.stroke();
    }

    // Live Sweeping Playhead Beam (hidden/parked cleanly when idle)
    if (this.playheadActive) {
      const ph = this.phases[this.activeIndex];
      const playX = pad.left + ph * plotW;
      const playVal = this.evaluate(this.activeIndex, ph);
      const playY = pad.top + (1 - playVal) * plotH;

      const grad = ctx.createLinearGradient(playX - 18, 0, playX, 0);
      grad.addColorStop(0, 'rgba(36, 255, 106, 0.0)');
      grad.addColorStop(1, 'rgba(36, 255, 106, 0.16)');
      ctx.fillStyle = grad;
      ctx.fillRect(Math.max(pad.left, playX - 18), pad.top, Math.min(18, playX - pad.left), plotH);

      ctx.strokeStyle = '#24FF6A';
      ctx.lineWidth = 1.5;
      ctx.beginPath();
      ctx.moveTo(playX, pad.top);
      ctx.lineTo(playX, pad.top + plotH);
      ctx.stroke();

      ctx.save();
      ctx.shadowColor = 'rgba(36, 255, 106, 0.85)';
      ctx.shadowBlur = 10;
      ctx.beginPath();
      ctx.arc(playX, playY, 4.5, 0, Math.PI * 2);
      ctx.fillStyle = '#24FF6A';
      ctx.fill();
      ctx.restore();
    } else {
      const restVal = this.evaluate(this.activeIndex, 0.0);
      const restY = pad.top + (1 - restVal) * plotH;
      ctx.strokeStyle = 'rgba(110, 116, 130, 0.25)';
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(pad.left + 0.5, pad.top);
      ctx.lineTo(pad.left + 0.5, pad.top + plotH);
      ctx.stroke();
      ctx.beginPath();
      ctx.arc(pad.left, restY, 3.2, 0, Math.PI * 2);
      ctx.fillStyle = 'rgba(110, 116, 130, 0.65)';
      ctx.fill();
    }

    // Legend badge top-right + interaction hint top-left
    ctx.font = '700 8px "JetBrains Mono", Consolas, monospace';
    ctx.textAlign = 'left';
    ctx.textBaseline = 'top';
    ctx.fillStyle = 'rgba(150, 158, 174, 0.72)';
    ctx.fillText('DRAG NODE · DBL-CLICK ADD/DEL · R-CLICK RESET NODE', pad.left + 5, pad.top + 3);

    ctx.font = '700 8.5px "JetBrains Mono", Consolas, monospace';
    ctx.textAlign = 'right';
    ctx.textBaseline = 'top';
    ctx.fillStyle = activeStroke;
    const modeTag = this.oneShot[this.activeIndex] ? '1-SHOT ENV' : 'LOOP LFO';
    const stateTag = this.playheadActive ? '' : ' · IDLE';
    ctx.fillText(`WOBBLE ${this.activeIndex + 1} · ${modeTag}${stateTag} (${nodes.length}/${this.maxNodes} NODES)`, W - pad.right - 4, pad.top + 3);
    if (this.showExtractedCurves) {
      ctx.fillStyle = 'rgba(255, 176, 0, 0.72)';
      ctx.fillText('--- EXTRACTED PITCH   [FILL] AMP', W - pad.right - 4, pad.top + 15);
    }

    ctx.restore();
  }

  _drawCurvePath(ctx, msegIdx, strokeColor, fillColor, lineWidth) {
    const pad = this._pad;
    const plotW = Math.max(10, this._width - pad.left - pad.right);
    const plotH = Math.max(10, this._height - pad.top - pad.bottom);
    const steps = 160;

    ctx.beginPath();
    for (let s = 0; s <= steps; s++) {
      const t = s / steps;
      const v = this.evaluate(msegIdx, t);
      const x = pad.left + t * plotW;
      const y = pad.top + (1 - v) * plotH;
      if (s === 0) ctx.moveTo(x, y);
      else ctx.lineTo(x, y);
    }

    if (fillColor) {
      ctx.save();
      ctx.lineTo(pad.left + plotW, pad.top + plotH);
      ctx.lineTo(pad.left, pad.top + plotH);
      ctx.closePath();
      ctx.fillStyle = fillColor;
      ctx.fill();
      ctx.restore();

      // Re-stroke top path cleanly
      ctx.beginPath();
      for (let s = 0; s <= steps; s++) {
        const t = s / steps;
        const v = this.evaluate(msegIdx, t);
        const x = pad.left + t * plotW;
        const y = pad.top + (1 - v) * plotH;
        if (s === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
    }

    ctx.strokeStyle = strokeColor;
    ctx.lineWidth = lineWidth;
    ctx.stroke();
  }
}
