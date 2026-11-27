/**
 * @file spectral-canvas.js
 * @brief 60 FPS HiDPI 64-Partial Stereo Spectrum Visualizer + Oscilloscope Sub-Trace
 *        + Spectral Filter / Formant Curve Overlay + Click-Drag Harmonic Mask Brush.
 * Pure display & control surface (zero Web Audio synthesis).
 */

export class SpectralCanvas {
  /**
   * @param {HTMLCanvasElement} canvas
   * @param {Object} options
   */
  constructor(canvas, options = {}) {
    this.canvas = canvas;
    this.ctx = canvas ? canvas.getContext('2d') : null;
    this.onMaskChange = options.onMaskChange || null;

    this.numPartials = 64;
    this.energyL = new Float32Array(64);
    this.energyR = new Float32Array(64);
    this.displayL = new Float32Array(64);
    this.displayR = new Float32Array(64);
    this.peakL = new Float32Array(64);
    this.peakR = new Float32Array(64);
    this.mask = new Float32Array(64).fill(1.0);
    this.scopeL = new Float32Array(256);
    this.scopeR = new Float32Array(256);

    this.showScope = true;
    this.isPowered = true;
    this.filterState = {
      mode: 0,           // 0:LP24, 1:LP96, 2:BP, 3:Formant, 4:Comb, 5:Phaser
      cutoffHz: 1800,
      resonance: 0.35,
      formantVowel: 0.25,
      formantShift: 0.0,
      wobbleMod: 0.0
    };

    this._isPainting = false;
    this._paintReset = false;
    this._lastPaintIdx = -1;
    this._lastPaintVal = 1.0;
    this._width = 800;
    this._height = 200;
    this._dpr = 1;
    this._pad = { top: 14, right: 12, bottom: 20, left: 34 };

    this._attachEvents();
    this.resize();
  }

  resize() {
    if (!this.canvas) return;
    const rect = this.canvas.getBoundingClientRect();
    if (rect.width < 10 || rect.height < 10) return;
    this._dpr = Math.min(window.devicePixelRatio || 1, 2);
    this._width = rect.width;
    this._height = rect.height;
    const targetW = Math.round(rect.width * this._dpr);
    const targetH = Math.round(rect.height * this._dpr);
    if (this.canvas.width !== targetW || this.canvas.height !== targetH) {
      this.canvas.width = targetW;
      this.canvas.height = targetH;
    }
  }

  setPower(powered) {
    this.isPowered = Boolean(powered);
  }

  setShowScope(show) {
    this.showScope = Boolean(show);
  }

  setFilterState(partial) {
    Object.assign(this.filterState, partial);
  }

  setMask(maskArray, notify = false) {
    if (!maskArray) return;
    const len = Math.min(this.numPartials, maskArray.length);
    for (let i = 0; i < len; i++) {
      const v = Number(maskArray[i]);
      this.mask[i] = Number.isFinite(v) ? Math.max(0, Math.min(1, v)) : 1.0;
    }
    if (notify && typeof this.onMaskChange === 'function') {
      this.onMaskChange(Array.from(this.mask));
    }
  }

  resetMask(notify = true) {
    this.mask.fill(1.0);
    if (notify && typeof this.onMaskChange === 'function') {
      this.onMaskChange(Array.from(this.mask));
    }
  }

  updateTelemetry(partialL, partialR, scopeL, scopeR) {
    if (partialL && partialL.length) {
      const n = Math.min(64, partialL.length);
      for (let i = 0; i < n; i++) this.energyL[i] = Math.max(0, Math.min(1, partialL[i]));
    }
    if (partialR && partialR.length) {
      const n = Math.min(64, partialR.length);
      for (let i = 0; i < n; i++) this.energyR[i] = Math.max(0, Math.min(1, partialR[i]));
    }
    if (scopeL && scopeL.length) {
      const n = Math.min(256, scopeL.length);
      for (let i = 0; i < n; i++) this.scopeL[i] = scopeL[i];
    }
    if (scopeR && scopeR.length) {
      const n = Math.min(256, scopeR.length);
      for (let i = 0; i < n; i++) this.scopeR[i] = scopeR[i];
    }
  }

  _attachEvents() {
    if (!this.canvas) return;

    const paintFromEvent = (e) => {
      const rect = this.canvas.getBoundingClientRect();
      const x = e.clientX - rect.left;
      const y = e.clientY - rect.top;
      const plotW = Math.max(1, rect.width - this._pad.left - this._pad.right);
      const plotH = Math.max(1, rect.height - this._pad.top - this._pad.bottom);

      const normX = Math.max(0, Math.min(0.9999, (x - this._pad.left) / plotW));
      const idx = Math.floor(normX * this.numPartials);
      const rawVal = 1.0 - (y - this._pad.top) / plotH;
      const val = this._paintReset ? 1.0 : Math.max(0, Math.min(1, rawVal));

      if (this._lastPaintIdx >= 0 && Math.abs(idx - this._lastPaintIdx) > 1) {
        const step = idx > this._lastPaintIdx ? 1 : -1;
        const span = Math.abs(idx - this._lastPaintIdx);
        for (let s = 1; s <= span; s++) {
          const i = this._lastPaintIdx + s * step;
          const t = s / span;
          this.mask[i] = this._lastPaintVal + (val - this._lastPaintVal) * t;
        }
      } else {
        this.mask[idx] = val;
      }

      this._lastPaintIdx = idx;
      this._lastPaintVal = val;

      if (typeof this.onMaskChange === 'function') {
        this.onMaskChange(Array.from(this.mask));
      }
    };

    this.canvas.addEventListener('pointerdown', (e) => {
      if (e.button !== 0 && e.button !== 2) return;
      e.preventDefault();
      this._isPainting = true;
      this._paintReset = (e.button === 2 || e.altKey);
      this._lastPaintIdx = -1;
      try { this.canvas.setPointerCapture(e.pointerId); } catch (_) {}
      paintFromEvent(e);
    });

    this.canvas.addEventListener('pointermove', (e) => {
      if (!this._isPainting) return;
      paintFromEvent(e);
    });

    const stopPaint = (e) => {
      if (!this._isPainting) return;
      this._isPainting = false;
      this._lastPaintIdx = -1;
      try { this.canvas.releasePointerCapture(e.pointerId); } catch (_) {}
    };

    this.canvas.addEventListener('pointerup', stopPaint);
    this.canvas.addEventListener('pointercancel', stopPaint);
  }

  _evalFilterGain(partialIdx) {
    const k = partialIdx + 1;
    const { mode, cutoffHz, resonance, formantVowel, formantShift } = this.filterState;
    const baseF0 = 55.0; // visual reference A1 fundamental
    const freq = baseF0 * k;
    const cut = Math.max(30, Math.min(20000, cutoffHz));
    const res = Math.max(0, Math.min(1, resonance));

    if (mode === 0) {
      // LP24
      const ratio = freq / cut;
      const denom = Math.sqrt(1 + Math.pow(ratio, 4));
      const bump = res * 0.75 * Math.exp(-Math.pow((Math.log2(Math.max(0.01, ratio))) / 0.35, 2));
      return Math.min(1.25, (1 / denom) + bump);
    }
    if (mode === 1) {
      // LP96 Brickwall
      const ratio = freq / cut;
      const lp = 1 / (1 + Math.pow(ratio, 12));
      const bump = res * 0.65 * Math.exp(-Math.pow((ratio - 0.92) / 0.14, 2));
      return Math.min(1.25, lp + bump);
    }
    if (mode === 2) {
      // Bandpass
      const oct = Math.log2(Math.max(0.01, freq / cut));
      const bw = Math.max(0.22, 1.3 - res * 0.95);
      return Math.exp(-(oct * oct) / (2 * bw * bw));
    }
    if (mode === 3) {
      // 3-peak Talking Vowel Formant (A-E-I-O-U-YOI-WUB-MONSTER)
      const vowels = [
        [730, 1090, 2440], // A
        [530, 1840, 2480], // E
        [270, 2290, 3010], // I
        [570, 840, 2410],  // O
        [300, 870, 2240],  // U
        [420, 1550, 2600], // YOI
        [220, 620, 1800],  // WUB
        [340, 1180, 2900]  // MONSTER
      ];
      const pos = Math.max(0, Math.min(vowels.length - 1.0001, formantVowel * (vowels.length - 1)));
      const i0 = Math.floor(pos);
      const frac = pos - i0;
      const shiftRatio = Math.pow(2, (formantShift || 0) / 12.0);
      let g = 0.08;
      for (let p = 0; p < 3; p++) {
        const fp = (vowels[i0][p] * (1 - frac) + vowels[i0 + 1][p] * frac) * shiftRatio;
        const oct = Math.log2(Math.max(0.01, freq / fp));
        const bw = Math.max(0.18, 0.52 - res * 0.3);
        g += (p === 2 ? 0.55 : 0.85) * Math.exp(-(oct * oct) / (2 * bw * bw));
      }
      return Math.min(1.2, g);
    }
    if (mode === 4) {
      // Spectral Comb
      const spacing = Math.max(1.2, Math.log2(cut / 35.0) * 1.4);
      const comb = 0.5 + 0.5 * Math.cos((k / spacing) * Math.PI * 2);
      return Math.pow(comb, 0.5 + res * 2.4);
    }
    // Spectral Phaser
    const center = (Math.log2(cut / 30) / Math.log2(20000 / 30)) * 64;
    const phase = Math.sin((k - center) * 0.42);
    return Math.max(0.06, 0.55 + 0.45 * phase * (0.4 + res * 0.6));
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

    // 1. Deep Obsidian CRT Background
    ctx.fillStyle = '#07080B';
    ctx.fillRect(0, 0, W, H);

    // Subtle horizontal dB graticule
    ctx.strokeStyle = 'rgba(255, 255, 255, 0.055)';
    ctx.lineWidth = 1;
    const dbTicks = [0, 0.25, 0.5, 0.75, 1.0];
    const dbLabels = ['0', '-6', '-12', '-24', '-∞'];
    ctx.font = '700 8px "JetBrains Mono", Consolas, monospace';
    ctx.fillStyle = '#585E6C';
    ctx.textAlign = 'right';
    ctx.textBaseline = 'middle';

    for (let i = 0; i < dbTicks.length; i++) {
      const y = Math.round(pad.top + dbTicks[i] * plotH) + 0.5;
      ctx.beginPath();
      ctx.moveTo(pad.left, y);
      ctx.lineTo(W - pad.right, y);
      ctx.stroke();
      ctx.fillText(dbLabels[i], pad.left - 5, y);
    }

    // Harmonic index vertical grid & labels
    const markPartials = [1, 4, 8, 12, 16, 24, 32, 48, 64];
    const slotW = plotW / this.numPartials;
    ctx.textAlign = 'center';
    ctx.textBaseline = 'top';
    for (const p of markPartials) {
      const x = Math.round(pad.left + (p - 0.5) * slotW) + 0.5;
      ctx.strokeStyle = 'rgba(255, 255, 255, 0.04)';
      ctx.beginPath();
      ctx.moveTo(x, pad.top);
      ctx.lineTo(x, pad.top + plotH);
      ctx.stroke();
      ctx.fillStyle = p === 1 ? '#24FF6A' : '#585E6C';
      ctx.fillText(p === 1 ? 'SUB' : `H${p}`, x, pad.top + plotH + 5);
    }

    // 2. Oscilloscope Sub-Trace (behind bars)
    if (this.showScope && this.isPowered) {
      const midY = pad.top + plotH * 0.5;
      const ampY = plotH * 0.38;

      ctx.strokeStyle = 'rgba(36, 255, 106, 0.22)';
      ctx.lineWidth = 1.4;
      ctx.beginPath();
      for (let i = 0; i < 256; i++) {
        const sx = pad.left + (i / 255) * plotW;
        const sy = midY - this.scopeL[i] * ampY;
        if (i === 0) ctx.moveTo(sx, sy);
        else ctx.lineTo(sx, sy);
      }
      ctx.stroke();

      ctx.strokeStyle = 'rgba(238, 89, 43, 0.16)';
      ctx.lineWidth = 1.1;
      ctx.beginPath();
      for (let i = 0; i < 256; i++) {
        const sx = pad.left + (i / 255) * plotW;
        const sy = midY - this.scopeR[i] * ampY;
        if (i === 0) ctx.moveTo(sx, sy);
        else ctx.lineTo(sx, sy);
      }
      ctx.stroke();
    }

    // 3. 64-Partial Stereo Bars (L Emerald / R Signal Orange) + Mask Envelope
    const barGap = slotW > 9 ? 1.5 : 0.8;
    const halfBarW = Math.max(1.5, (slotW - barGap * 2) * 0.5);

    for (let i = 0; i < this.numPartials; i++) {
      const targetL = this.isPowered ? this.energyL[i] * this.mask[i] : 0;
      const targetR = this.isPowered ? this.energyR[i] * this.mask[i] : 0;

      // Fast attack, smooth phosphor decay
      this.displayL[i] = targetL > this.displayL[i]
        ? this.displayL[i] + (targetL - this.displayL[i]) * 0.55
        : this.displayL[i] * 0.86;
      this.displayR[i] = targetR > this.displayR[i]
        ? this.displayR[i] + (targetR - this.displayR[i]) * 0.55
        : this.displayR[i] * 0.86;

      this.peakL[i] = Math.max(this.displayL[i], this.peakL[i] * 0.965);
      this.peakR[i] = Math.max(this.displayR[i], this.peakR[i] * 0.965);

      const x0 = pad.left + i * slotW + barGap * 0.5;
      const maskY = pad.top + (1 - this.mask[i]) * plotH;

      // Subtle attenuated mask ceiling area when mask < 1
      if (this.mask[i] < 0.99) {
        ctx.fillStyle = 'rgba(255, 176, 0, 0.05)';
        ctx.fillRect(x0, pad.top, slotW - barGap, Math.max(0, maskY - pad.top));
      }

      // Left channel bar (Phosphor Emerald)
      const hL = Math.max(1, this.displayL[i] * plotH);
      const yL = pad.top + plotH - hL;
      ctx.fillStyle = i === 0 ? 'rgba(36, 255, 106, 0.92)' : 'rgba(36, 255, 106, 0.78)';
      ctx.fillRect(x0, yL, halfBarW, hL);

      // Right channel bar (Braun Signal Orange)
      const hR = Math.max(1, this.displayR[i] * plotH);
      const yR = pad.top + plotH - hR;
      ctx.fillStyle = i === 0 ? 'rgba(238, 89, 43, 0.92)' : 'rgba(238, 89, 43, 0.78)';
      ctx.fillRect(x0 + halfBarW + 0.5, yR, halfBarW, hR);

      // Peak hold caps
      if (this.peakL[i] > 0.03) {
        const pyL = pad.top + plotH - this.peakL[i] * plotH;
        ctx.fillStyle = '#B8FFD0';
        ctx.fillRect(x0, pyL - 1.5, halfBarW, 1.5);
      }
      if (this.peakR[i] > 0.03) {
        const pyR = pad.top + plotH - this.peakR[i] * plotH;
        ctx.fillStyle = '#FFB08E';
        ctx.fillRect(x0 + halfBarW + 0.5, pyR - 1.5, halfBarW, 1.5);
      }

      // Mask brush cap tick
      ctx.fillStyle = this.mask[i] < 0.99 ? '#FFB000' : 'rgba(255, 176, 0, 0.25)';
      ctx.fillRect(x0, maskY - 1, slotW - barGap, 1.6);
    }

    // 4. Spectral Filter / Formant Curve Overlay
    ctx.save();
    ctx.strokeStyle = 'rgba(255, 176, 0, 0.85)';
    ctx.lineWidth = 1.8;
    ctx.shadowColor = 'rgba(255, 176, 0, 0.45)';
    ctx.shadowBlur = 6;
    ctx.beginPath();
    for (let i = 0; i < this.numPartials; i++) {
      const g = Math.max(0, Math.min(1.0, this._evalFilterGain(i) * 0.85));
      const cx = pad.left + (i + 0.5) * slotW;
      const cy = pad.top + (1 - g) * plotH;
      if (i === 0) ctx.moveTo(cx, cy);
      else ctx.lineTo(cx, cy);
    }
    ctx.stroke();
    ctx.restore();

    // Standby dim banner
    if (!this.isPowered) {
      ctx.fillStyle = 'rgba(10, 11, 14, 0.62)';
      ctx.fillRect(0, 0, W, H);
      ctx.font = '800 12px "JetBrains Mono", Consolas, monospace';
      ctx.fillStyle = '#6E7482';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText('STANDBY · PRESS ACTIVE OR PLAY TO ENGAGE 64-PARTIAL ENGINE', W * 0.5, H * 0.5);
    }

    ctx.restore();
  }
}
