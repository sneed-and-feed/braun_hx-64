/**
 * @file sample-lab.js
 * @brief Interactive Ultra-style Slot A & Slot B Sample-to-Additive Resynthesis Lab:
 *        - Drag-and-drop FileReader->Base64 (`loadSampleBase64`) + `openSampleDialog`
 *        - Per-slot ▶ PLAY press-and-hold audition, HARM/MODAL live re-analyze, LOAD, ✕ CLEAR
 *        - Direct canvas editing: draggable [ Start / ] End trim crop handles, draggable amber
 *          Transient Split handle (5–80 ms), live spectral body Frame Position scrubbing
 *        - 2D Morph/Lorenz X-Y Pad with live attractor comet trail.
 */

export class SampleLab {
  /**
   * @param {Object} options
   */
  constructor(options = {}) {
    this.onOpenSampleDialog = options.onOpenSampleDialog || null;
    this.onLoadSampleBase64 = options.onLoadSampleBase64 || null;
    this.onReanalyzeSlot = options.onReanalyzeSlot || null;
    this.onClearSlot = options.onClearSlot || null;
    this.onAuditionSlot = options.onAuditionSlot || null;
    this.onAuditionVocoder = options.onAuditionVocoder || null;
    this.onScrubFrame = options.onScrubFrame || null;
    this.onRawConfigChange = options.onRawConfigChange || null;
    this.onSlotStateChange = options.onSlotStateChange || null;
    this.onSetParam = options.onSetParam || null;
    this.onXYChange = options.onXYChange || null;
    this.isJuceCheck = options.isJuceCheck || (() => false);

    this.importMode = 'harmonic'; // 'harmonic' | 'modal'
    this.baseSpectrumIndex = 0;   // synced from app.js base_spectrum for 1-slot Synth Vocoder readout
    this._pendingFileSlot = 0;

    this.rawConfig = {
      rawBlend: 0.0,
      combineMode: 0,    // 0:XFADE, 1:LAYER, 2:SPLICE, 3:RING, 4:VOCODE, 5:X-FM
      fxSend: 1.0,
      loopEnabled: false, // Slot A loop
      keyTrack: true,     // Slot A key-track
      gainA: 1.0,
      gainB: 1.0,
      tuneA: 0.0,
      tuneB: 0.0,
      swapRoles: false,
      loopB: false,       // Slot B loop
      keyTrackB: true,    // Slot B key-track
      vocFocus: 0.65,
      vocShift: 0.0,
      vocGrit: 0.25
    };
    this._lastNonZeroFxSend = 1.0;

    this.slots = [
      this._createDefaultSlot(0, 'ANALYTICAL SAW / DROP AUDIO', 55.0, false),
      this._createDefaultSlot(1, 'MODAL CHLADNI / DROP AUDIO', 110.0, true)
    ];

    this.xy = { x: 0.0, y: 0.25 }; // x = morph_ab, y = frame_position
    this.lorenzTrail = [];
    this.maxTrail = 42;
    this._xyDragging = false;
    this._slotDrag = [null, null]; // { type: 'trimStart'|'trimEnd'|'transient'|'scrub', canvas }
    this._slotHover = [null, null];

    this.slotEls = [
      document.getElementById('sample-slot-a'),
      document.getElementById('sample-slot-b')
    ];
    this.slotCanvases = [
      document.getElementById('slot-a-canvas'),
      document.getElementById('slot-b-canvas')
    ];
    this.xyCanvas = document.getElementById('xy-pad-canvas');
    this.xyReadout = document.getElementById('xy-readout');
    this.fileInput = document.getElementById('input-sample-file');

    this._bindEvents();
    this._syncSlotControls(0);
    this._syncSlotControls(1);
    this._syncRawConfigDom();
  }

  _createDefaultSlot(idx, name, f0Hz, isModal) {
    const transient = new Float32Array(64);
    const frames = new Float32Array(32);
    const waveform = new Float32Array(128);
    for (let i = 0; i < 64; i++) {
      const t = i / 63;
      transient[i] = Math.sin(t * Math.PI * (isModal ? 19 : 9)) * Math.exp(-t * 4.5);
    }
    for (let i = 0; i < 32; i++) {
      frames[i] = isModal
        ? Math.max(0.08, Math.abs(Math.sin((i + 1) * 1.15)) * Math.exp(-i * 0.055))
        : Math.max(0.06, 1.0 / (1 + i * 0.26));
    }
    for (let i = 0; i < 128; i++) {
      const t = i / 127;
      const env = Math.min(1.0, t * 28.0) * Math.exp(-t * (isModal ? 2.1 : 1.15));
      const mod = isModal
        ? (0.58 + 0.42 * Math.abs(Math.sin(t * Math.PI * 11.5 + 0.4)))
        : (0.68 + 0.32 * Math.abs(Math.sin(t * Math.PI * 7.0)));
      waveform[i] = Math.max(0.04, Math.min(0.96, env * mod));
    }
    return {
      slot: idx,
      loaded: false,
      name,
      f0Hz,
      isModal,
      harmonicity: isModal ? 0.42 : 0.96,
      transientMs: 25.0,
      trimStart: 0.0,
      trimEnd: 1.0,
      durationSec: 0.0,
      error: '',
      transientPreview: transient,
      framePreview: frames,
      waveformPreview: waveform
    };
  }

  _getCanvasGeometry(slotIdx, width) {
    const slot = this.slots[slotIdx];
    const padX = 6;
    const innerW = Math.max(20, width - padX * 2);
    const cropX0 = padX + slot.trimStart * innerW;
    const cropX1 = padX + slot.trimEnd * innerW;
    const cropW = Math.max(16, cropX1 - cropX0);
    const totalDurSec = slot.durationSec > 0.005 ? slot.durationSec : 1.0;
    const activeDurSec = Math.max(0.06, totalDurSec * Math.max(0.02, slot.trimEnd - slot.trimStart));
    const trFrac = Math.max(0.015, Math.min(0.40, (slot.transientMs * 0.001) / activeDurSec));
    const splitX = cropX0 + trFrac * cropW;
    const pillW = 46;
    const pillX = Math.max(cropX0 + 11, Math.min(Math.max(cropX0 + 11, cropX1 - pillW - 11), splitX - pillW * 0.5));
    return { padX, innerW, cropX0, cropX1, cropW, activeDurSec, splitX, pillW, pillX };
  }

  _bindEvents() {
    // 1-Click Mode Presets: RAW + FX / RAW DRY / X-VOCODE / SYNTH RESYN
    const modePresets = document.getElementById('sample-mode-presets');
    if (modePresets) {
      modePresets.addEventListener('click', (e) => {
        const btn = e.target.closest('button[data-raw-preset]');
        if (!btn) return;
        const p = btn.dataset.rawPreset;
        if (p === 'rawfx') {
          this.setRawConfig({
            rawBlend: 1.0,
            fxSend: 1.0,
            combineMode: this.rawConfig.combineMode === 4 ? 0 : this.rawConfig.combineMode
          }, true);
        } else if (p === 'raw') {
          this.setRawConfig({
            rawBlend: 1.0,
            fxSend: 0.0,
            combineMode: this.rawConfig.combineMode === 4 ? 0 : this.rawConfig.combineMode
          }, true);
        } else if (p === 'xvocode') {
          // Smart X-VOCODE: 1-slot Sample x Synth or 2-slot A x B (respects swapRoles!)
          const hasA = Boolean(this.slots[0]?.loaded);
          const hasB = Boolean(this.slots[1]?.loaded);
          const modIsB = Boolean(this.rawConfig.swapRoles);
          const patch = {
            rawBlend: 0.95,
            combineMode: 4,
            fxSend: 0.10,
            loopEnabled: true,
            loopB: true,
            vocFocus: 0.72,
            vocShift: 0.0,
            vocGrit: 0.25
          };
          if (hasA && hasB) {
            patch.keyTrack = modIsB ? true : false;
            patch.keyTrackB = modIsB ? false : true;
          } else if (hasA) {
            patch.keyTrack = modIsB;
          } else if (hasB) {
            patch.keyTrackB = modIsB;
          } else {
            patch.keyTrack = modIsB ? true : false;
            patch.keyTrackB = modIsB ? false : true;
          }
          this.setRawConfig(patch, true);
          if (typeof this.onSetParam === 'function') {
            this.onSetParam('morph_ab', 0.80);
          }
        } else {
          this.setRawConfig({ rawBlend: 0.0, fxSend: 1.0 }, true);
        }
      });
    }

    // 6-Mode A+B Combine buttons (XFADE=0, LAYER=1, SPLICE=2, RING=3, VOCODE=4, X-FM=5)
    const combineGrp = document.getElementById('sample-combine-group');
    if (combineGrp) {
      combineGrp.addEventListener('click', (e) => {
        const btn = e.target.closest('button[data-combine]');
        if (!btn) return;
        const mode = parseInt(btn.dataset.combine, 10);
        if (mode === 4) {
          // Crystal-clear instant-tone VOCODE defaults if currently silent/inaudible
          const hasA = Boolean(this.slots[0]?.loaded);
          const hasB = Boolean(this.slots[1]?.loaded);
          const modIsB = Boolean(this.rawConfig.swapRoles);
          const patch = {
            combineMode: 4,
            loopEnabled: true,
            loopB: true
          };
          if (this.rawConfig.rawBlend < 0.80) patch.rawBlend = 0.95;
          if (hasA && hasB) {
            patch.keyTrack = modIsB ? true : false;
            patch.keyTrackB = modIsB ? false : true;
          } else if (hasA) {
            patch.keyTrack = modIsB; // ORIG (false) when MOD, KEY (true) when CAR
          } else if (hasB) {
            patch.keyTrackB = modIsB; // ORIG (false) when MOD, KEY (true) when CAR
          }
          this.setRawConfig(patch, true);
          if (this.xy.x < 0.25 && typeof this.onSetParam === 'function') {
            this.onSetParam('morph_ab', 0.85);
          }
          return;
        }
        this.setRawConfig({ combineMode: mode }, true);
      });
    }

    // Dedicated VOC MIX slider inside #sample-vocoder-bar (2-way synced with morph_ab)
    const vocMixInp = document.getElementById('slider-voc-mix');
    if (vocMixInp) {
      vocMixInp.addEventListener('input', () => {
        const v = parseFloat(vocMixInp.value);
        if (typeof this.onSetParam === 'function') this.onSetParam('morph_ab', v);
      });
      const resetVocMix = () => {
        if (typeof this.onSetParam === 'function') this.onSetParam('morph_ab', 0.85);
      };
      vocMixInp.addEventListener('dblclick', resetVocMix);
      document.getElementById('val-voc-mix')?.addEventListener('dblclick', resetVocMix);
    }

    // Press-and-hold ▶ TEST Vocoder Audition button (keeps current base_spectrum)
    const vocTestBtn = document.getElementById('btn-voc-audition');
    if (vocTestBtn) {
      let vocHolding = false;
      vocTestBtn.addEventListener('pointerdown', (e) => {
        if (e.button !== 0) return;
        e.preventDefault();
        vocHolding = true;
        vocTestBtn.classList.add('is-playing');
        try { vocTestBtn.setPointerCapture(e.pointerId); } catch (_) {}
        if (typeof this.onAuditionVocoder === 'function') this.onAuditionVocoder(true);
      });
      const stopVocTest = (e) => {
        if (!vocHolding) return;
        vocHolding = false;
        vocTestBtn.classList.remove('is-playing');
        try { vocTestBtn.releasePointerCapture(e.pointerId); } catch (_) {}
        if (typeof this.onAuditionVocoder === 'function') this.onAuditionVocoder(false);
      };
      vocTestBtn.addEventListener('pointerup', stopVocTest);
      vocTestBtn.addEventListener('pointercancel', stopVocTest);
      vocTestBtn.addEventListener('lostpointercapture', stopVocTest);
    }

    // A⇄B Role Swap button (MOD ↔ CAR / Attack ↔ Tail)
    document.getElementById('btn-raw-swap')?.addEventListener('click', () => {
      this.setRawConfig({ swapRoles: !this.rawConfig.swapRoles }, true);
    });

    // Per-Slot Mini-Mixer Sliders (VOL 0..200%, TUNE -24..+24st) + Vocoder Sculptor Sliders + Double-Click Resets
    const bindSlotSlider = (sliderId, key, defaultVal) => {
      const el = document.getElementById(sliderId);
      if (!el) return;
      el.addEventListener('input', () => {
        this.setRawConfig({ [key]: parseFloat(el.value) }, true);
      });
      el.addEventListener('dblclick', () => {
        this.setRawConfig({ [key]: defaultVal }, true);
      });
      const item = el.closest('.hx-slot-mix-item, .hx-shaper-item');
      item?.querySelector('.hx-slot-mix-val, .hx-shaper-val')?.addEventListener('dblclick', () => {
        this.setRawConfig({ [key]: defaultVal }, true);
      });
    };
    bindSlotSlider('slider-slot-a-gain', 'gainA', 1.0);
    bindSlotSlider('slider-slot-b-gain', 'gainB', 1.0);
    bindSlotSlider('slider-slot-a-tune', 'tuneA', 0.0);
    bindSlotSlider('slider-slot-b-tune', 'tuneB', 0.0);
    bindSlotSlider('slider-voc-focus', 'vocFocus', 0.65);
    bindSlotSlider('slider-voc-shift', 'vocShift', 0.0);
    bindSlotSlider('slider-voc-grit', 'vocGrit', 0.25);

    // Per-slot KEY/ORIG and LOOP mini-toggles
    document.getElementById('btn-slot-a-key')?.addEventListener('click', () => {
      this.setRawConfig({ keyTrack: !this.rawConfig.keyTrack }, true);
    });
    document.getElementById('btn-slot-b-key')?.addEventListener('click', () => {
      this.setRawConfig({ keyTrackB: !this.rawConfig.keyTrackB }, true);
    });
    document.getElementById('btn-slot-a-loop')?.addEventListener('click', () => {
      this.setRawConfig({ loopEnabled: !this.rawConfig.loopEnabled }, true);
    });
    document.getElementById('btn-slot-b-loop')?.addEventListener('click', () => {
      this.setRawConfig({ loopB: !this.rawConfig.loopB }, true);
    });

    // Global raw playback toggles: LOOP (both slots), KEY TRK / ORIG (both slots), BYPASS FX
    document.getElementById('btn-raw-loop')?.addEventListener('click', () => {
      const next = !(this.rawConfig.loopEnabled && this.rawConfig.loopB);
      this.setRawConfig({ loopEnabled: next, loopB: next }, true);
    });

    document.getElementById('btn-raw-keytrack')?.addEventListener('click', () => {
      const next = !(this.rawConfig.keyTrack && this.rawConfig.keyTrackB);
      this.setRawConfig({ keyTrack: next, keyTrackB: next }, true);
    });

    document.getElementById('btn-raw-bypass-fx')?.addEventListener('click', () => {
      if (this.rawConfig.fxSend > 0.005) {
        this._lastNonZeroFxSend = this.rawConfig.fxSend;
        this.setRawConfig({ fxSend: 0.0 }, true);
      } else {
        this.setRawConfig({ fxSend: Math.max(0.2, this._lastNonZeroFxSend || 1.0) }, true);
      }
    });

    // RAW↔SYN & DRY↔FX compact sliders
    document.getElementById('slider-raw-blend')?.addEventListener('input', (e) => {
      this.setRawConfig({ rawBlend: parseFloat(e.target.value) }, true);
    });

    document.getElementById('slider-fx-send')?.addEventListener('input', (e) => {
      const fx = parseFloat(e.target.value);
      if (fx > 0.02) this._lastNonZeroFxSend = fx;
      this.setRawConfig({ fxSend: fx }, true);
    });

    // Default Harmonic / Modal import mode toggle
    const modeGroup = document.getElementById('sample-import-mode');
    if (modeGroup) {
      modeGroup.addEventListener('click', (e) => {
        const btn = e.target.closest('button[data-mode]');
        if (!btn) return;
        this.importMode = btn.dataset.mode;
        modeGroup.querySelectorAll('button').forEach((b) => b.classList.toggle('is-active', b === btn));
      });
    }

    // Open sample dialog triggers
    const openForSlot = (slot) => {
      this._pendingFileSlot = slot;
      const isModal = this.importMode === 'modal';
      if (this.isJuceCheck()) {
        if (typeof this.onOpenSampleDialog === 'function') {
          this.onOpenSampleDialog({ slot, isModal, modalMode: isModal, mode: this.importMode });
        }
      } else if (this.fileInput) {
        this.fileInput.value = '';
        this.fileInput.click();
      }
    };

    document.getElementById('btn-slot-a-open')?.addEventListener('click', () => openForSlot(0));
    document.getElementById('btn-slot-b-open')?.addEventListener('click', () => openForSlot(1));

    if (this.fileInput) {
      this.fileInput.addEventListener('change', (e) => {
        const file = e.target.files?.[0];
        if (file) this._readAudioFile(file, this._pendingFileSlot);
      });
    }

    // Per-slot ▶ PLAY press-and-hold audition
    document.querySelectorAll('[data-audition-slot]').forEach((btn) => {
      const slotIdx = parseInt(btn.dataset.auditionSlot, 10);
      let holding = false;

      btn.addEventListener('pointerdown', (e) => {
        if (e.button !== 0) return;
        e.preventDefault();
        holding = true;
        btn.classList.add('is-playing');
        try { btn.setPointerCapture(e.pointerId); } catch (_) {}
        const sl = this.slots[slotIdx];
        if (typeof this.onAuditionSlot === 'function') {
          this.onAuditionSlot(slotIdx, true, sl.f0Hz, sl.loaded);
        }
      });

      const release = (e) => {
        if (!holding) return;
        holding = false;
        btn.classList.remove('is-playing');
        try { btn.releasePointerCapture(e.pointerId); } catch (_) {}
        const sl = this.slots[slotIdx];
        if (typeof this.onAuditionSlot === 'function') {
          this.onAuditionSlot(slotIdx, false, sl.f0Hz, sl.loaded);
        }
      };

      btn.addEventListener('pointerup', release);
      btn.addEventListener('pointercancel', release);
      btn.addEventListener('lostpointercapture', release);
    });

    // Per-slot HARM / MODAL live re-analysis toggle
    document.querySelectorAll('[data-mode-slot]').forEach((btn) => {
      const slotIdx = parseInt(btn.dataset.modeSlot, 10);
      btn.addEventListener('click', () => {
        const sl = this.slots[slotIdx];
        sl.isModal = !sl.isModal;
        this._syncSlotControls(slotIdx);
        this._emitReanalyze(slotIdx);
      });
    });

    // Per-slot ✕ CLEAR button
    document.querySelectorAll('[data-clear-slot]').forEach((btn) => {
      const slotIdx = parseInt(btn.dataset.clearSlot, 10);
      btn.addEventListener('click', () => {
        this.slots[slotIdx] = this._createDefaultSlot(
          slotIdx,
          slotIdx === 0 ? 'ANALYTICAL SAW / DROP AUDIO' : 'MODAL CHLADNI / DROP AUDIO',
          slotIdx === 0 ? 55.0 : 110.0,
          slotIdx === 1
        );
        this._syncSlotControls(slotIdx);
        this._syncRawConfigDom();
        if (typeof this.onClearSlot === 'function') {
          this.onClearSlot({ slot: slotIdx });
        }
        if (typeof this.onSlotStateChange === 'function') {
          this.onSlotStateChange();
        }
      });
    });

    // Direct canvas interaction (crop trim [, ], amber transient split, spectral body frame scrub)
    this.slotCanvases.forEach((canvas, slotIdx) => {
      if (!canvas) return;
      this._bindSlotCanvasEvents(canvas, slotIdx);
    });

    // Per-slot Drag & Drop
    this.slotEls.forEach((el, slotIdx) => {
      if (!el) return;
      el.addEventListener('dragover', (e) => {
        e.preventDefault();
        e.stopPropagation();
        el.classList.add('is-drag-over');
      });
      el.addEventListener('dragleave', () => el.classList.remove('is-drag-over'));
      el.addEventListener('drop', (e) => {
        e.preventDefault();
        e.stopPropagation();
        el.classList.remove('is-drag-over');
        const file = e.dataTransfer?.files?.[0];
        if (file) this._readAudioFile(file, slotIdx);
      });
    });

    // Global chassis Drag & Drop (routes to Slot A)
    const chassis = document.getElementById('hx-chassis');
    if (chassis) {
      let dragDepth = 0;
      chassis.addEventListener('dragenter', (e) => {
        e.preventDefault();
        dragDepth++;
        chassis.classList.add('is-drag-over');
      });
      chassis.addEventListener('dragover', (e) => e.preventDefault());
      chassis.addEventListener('dragleave', () => {
        dragDepth = Math.max(0, dragDepth - 1);
        if (dragDepth === 0) chassis.classList.remove('is-drag-over');
      });
      chassis.addEventListener('drop', (e) => {
        e.preventDefault();
        dragDepth = 0;
        chassis.classList.remove('is-drag-over');
        const file = e.dataTransfer?.files?.[0];
        if (file) this._readAudioFile(file, 0);
      });
    }

    // 2D Morph / Lorenz X-Y Pad interaction
    if (this.xyCanvas) {
      const updateFromEvent = (e) => {
        const rect = this.xyCanvas.getBoundingClientRect();
        const x = Math.max(0, Math.min(1, (e.clientX - rect.left) / Math.max(1, rect.width)));
        const y = Math.max(0, Math.min(1, 1 - (e.clientY - rect.top) / Math.max(1, rect.height)));
        this.setXY(x, y, true);
      };

      this.xyCanvas.addEventListener('pointerdown', (e) => {
        if (e.button !== 0) return;
        e.preventDefault();
        this._xyDragging = true;
        try { this.xyCanvas.setPointerCapture(e.pointerId); } catch (_) {}
        updateFromEvent(e);
      });
      this.xyCanvas.addEventListener('pointermove', (e) => {
        if (!this._xyDragging) return;
        updateFromEvent(e);
      });
      const stopXY = (e) => {
        if (!this._xyDragging) return;
        this._xyDragging = false;
        try { this.xyCanvas.releasePointerCapture(e.pointerId); } catch (_) {}
      };
      this.xyCanvas.addEventListener('pointerup', stopXY);
      this.xyCanvas.addEventListener('pointercancel', stopXY);
    }
  }

  _hitTestSlotCanvas(slotIdx, x, y, width) {
    const g = this._getCanvasGeometry(slotIdx, width);
    if (Math.abs(x - g.cropX0) <= 9) return 'trimStart';
    if (Math.abs(x - g.cropX1) <= 9) return 'trimEnd';
    if (y <= 15 && x >= g.pillX - 3 && x <= g.pillX + g.pillW + 3) return 'transient';
    if (Math.abs(x - g.splitX) <= 7) return 'transient';
    if (y <= 15 && x < g.cropX0 + 18) return 'trimStart';
    if (y <= 15 && x > g.cropX1 - 18) return 'trimEnd';
    return 'scrub';
  }

  _bindSlotCanvasEvents(canvas, slotIdx) {
    const handleMoveValue = (type, x, width) => {
      const slot = this.slots[slotIdx];
      const g = this._getCanvasGeometry(slotIdx, width);
      const normX = Math.max(0, Math.min(1, (x - g.padX) / g.innerW));

      if (type === 'trimStart') {
        slot.trimStart = Math.max(0, Math.min(slot.trimEnd - 0.04, normX));
        this._syncSlotControls(slotIdx);
      } else if (type === 'trimEnd') {
        slot.trimEnd = Math.min(1, Math.max(slot.trimStart + 0.04, normX));
        this._syncSlotControls(slotIdx);
      } else if (type === 'transient') {
        const rel = Math.max(0, Math.min(0.40, (x - g.cropX0) / Math.max(12, g.cropW)));
        slot.transientMs = Math.max(5, Math.min(80, Math.round(rel * g.activeDurSec * 1000.0)));
        this._syncSlotControls(slotIdx);
      } else if (type === 'scrub') {
        const activeSpan = Math.max(8, g.cropX1 - g.cropX0);
        const framePos = Math.max(0, Math.min(1, (x - g.cropX0) / activeSpan));
        this.setXY(this.xy.x, framePos, false);
        if (typeof this.onScrubFrame === 'function') {
          this.onScrubFrame(framePos);
        }
      }
    };

    canvas.addEventListener('pointerdown', (e) => {
      if (e.button !== 0) return;
      e.preventDefault();
      const rect = canvas.getBoundingClientRect();
      const x = e.clientX - rect.left;
      const y = e.clientY - rect.top;
      const hit = this._hitTestSlotCanvas(slotIdx, x, y, rect.width);
      this._slotDrag[slotIdx] = { type: hit };
      try { canvas.setPointerCapture(e.pointerId); } catch (_) {}
      handleMoveValue(hit, x, rect.width);
    });

    canvas.addEventListener('pointermove', (e) => {
      const rect = canvas.getBoundingClientRect();
      const x = e.clientX - rect.left;
      const y = e.clientY - rect.top;
      const drag = this._slotDrag[slotIdx];

      if (!drag) {
        const hit = this._hitTestSlotCanvas(slotIdx, x, y, rect.width);
        this._slotHover[slotIdx] = hit;
        canvas.style.cursor = (hit === 'scrub') ? 'crosshair' : 'ew-resize';
        return;
      }
      handleMoveValue(drag.type, x, rect.width);
    });

    canvas.addEventListener('pointerleave', () => {
      if (!this._slotDrag[slotIdx]) this._slotHover[slotIdx] = null;
    });

    const endDrag = (e) => {
      const drag = this._slotDrag[slotIdx];
      if (!drag) return;
      this._slotDrag[slotIdx] = null;
      try { canvas.releasePointerCapture(e.pointerId); } catch (_) {}
      if (drag.type === 'trimStart' || drag.type === 'trimEnd' || drag.type === 'transient') {
        this._emitReanalyze(slotIdx);
      }
    };

    canvas.addEventListener('pointerup', endDrag);
    canvas.addEventListener('pointercancel', endDrag);

    // Double-click resets trim crop & transient split back to defaults
    canvas.addEventListener('dblclick', () => {
      const slot = this.slots[slotIdx];
      slot.trimStart = 0.0;
      slot.trimEnd = 1.0;
      slot.transientMs = 25.0;
      this._syncSlotControls(slotIdx);
      this._emitReanalyze(slotIdx);
    });
  }

  _emitReanalyze(slotIdx) {
    const slot = this.slots[slotIdx];
    if (typeof this.onReanalyzeSlot === 'function') {
      this.onReanalyzeSlot({
        slot: slotIdx,
        isModal: slot.isModal,
        modalMode: slot.isModal,
        transientMs: slot.transientMs,
        trimStart: slot.trimStart,
        trimEnd: slot.trimEnd
      });
    }
  }

  _readAudioFile(file, slot) {
    if (!file) return;
    const statusEl = document.getElementById(slot === 0 ? 'slot-a-status' : 'slot-b-status');
    if (statusEl) {
      statusEl.classList.remove('is-error');
      statusEl.textContent = `ANALYZING ${file.name.toUpperCase()}...`;
    }

    const reader = new FileReader();
    reader.onload = () => {
      const dataUrl = String(reader.result || '');
      const commaIdx = dataUrl.indexOf(',');
      const base64 = commaIdx >= 0 ? dataUrl.slice(commaIdx + 1) : dataUrl;
      const isModal = this.importMode === 'modal';

      this.updateSlotState({
        slot,
        loaded: true,
        name: file.name,
        isModal,
        f0Hz: this.slots[slot].f0Hz,
        error: '',
        status: `ANALYZING ${(file.size / 1024).toFixed(1)} KB IN C++...`
      });

      if (typeof this.onLoadSampleBase64 === 'function') {
        this.onLoadSampleBase64({
          slot,
          fileName: file.name,
          isModal,
          modalMode: isModal,
          mode: this.importMode,
          base64
        });
      }
    };
    reader.readAsDataURL(file);
  }

  setRawConfig(partial, notify = false) {
    if (!partial || typeof partial !== 'object') return;
    if (typeof partial.rawBlend === 'number' && Number.isFinite(partial.rawBlend)) {
      this.rawConfig.rawBlend = Math.max(0, Math.min(1, partial.rawBlend));
    }
    if (typeof partial.combineMode === 'number' && Number.isFinite(partial.combineMode)) {
      this.rawConfig.combineMode = Math.max(0, Math.min(5, Math.round(partial.combineMode)));
    }
    if (typeof partial.fxSend === 'number' && Number.isFinite(partial.fxSend)) {
      this.rawConfig.fxSend = Math.max(0, Math.min(1, partial.fxSend));
      if (this.rawConfig.fxSend > 0.02) this._lastNonZeroFxSend = this.rawConfig.fxSend;
    }
    if (typeof partial.loopEnabled === 'boolean') {
      this.rawConfig.loopEnabled = partial.loopEnabled;
    }
    if (typeof partial.keyTrack === 'boolean') {
      this.rawConfig.keyTrack = partial.keyTrack;
    }
    if (typeof partial.gainA === 'number' && Number.isFinite(partial.gainA)) {
      this.rawConfig.gainA = Math.max(0, Math.min(2, partial.gainA));
    }
    if (typeof partial.gainB === 'number' && Number.isFinite(partial.gainB)) {
      this.rawConfig.gainB = Math.max(0, Math.min(2, partial.gainB));
    }
    if (typeof partial.tuneA === 'number' && Number.isFinite(partial.tuneA)) {
      this.rawConfig.tuneA = Math.max(-24, Math.min(24, partial.tuneA));
    }
    if (typeof partial.tuneB === 'number' && Number.isFinite(partial.tuneB)) {
      this.rawConfig.tuneB = Math.max(-24, Math.min(24, partial.tuneB));
    }
    if (typeof partial.swapRoles === 'boolean') {
      this.rawConfig.swapRoles = partial.swapRoles;
    }
    if (typeof partial.loopB === 'boolean') {
      this.rawConfig.loopB = partial.loopB;
    }
    if (typeof partial.keyTrackB === 'boolean') {
      this.rawConfig.keyTrackB = partial.keyTrackB;
    }
    if (typeof partial.vocFocus === 'number' && Number.isFinite(partial.vocFocus)) {
      this.rawConfig.vocFocus = Math.max(0, Math.min(1, partial.vocFocus));
    }
    if (typeof partial.vocShift === 'number' && Number.isFinite(partial.vocShift)) {
      this.rawConfig.vocShift = Math.max(-12, Math.min(12, partial.vocShift));
    }
    if (typeof partial.vocGrit === 'number' && Number.isFinite(partial.vocGrit)) {
      this.rawConfig.vocGrit = Math.max(0, Math.min(1, partial.vocGrit));
    }

    this._syncRawConfigDom();

    if (notify && typeof this.onRawConfigChange === 'function') {
      this.onRawConfigChange({ ...this.rawConfig });
    }
  }

  _syncRawConfigDom() {
    const c = this.rawConfig;

    // Highlight matching mode preset pill (RAW + FX / RAW DRY / X-VOCODE / SYNTH RESYN)
    const isXVocode = c.combineMode === 4 && c.rawBlend >= 0.5;
    const isRawFx   = !isXVocode && c.rawBlend >= 0.85 && c.fxSend >= 0.5;
    const isRawDry  = !isXVocode && c.rawBlend >= 0.85 && c.fxSend < 0.5;
    const isSynth   = c.rawBlend < 0.15;
    document.querySelectorAll('#sample-mode-presets button[data-raw-preset]').forEach((b) => {
      const p = b.dataset.rawPreset;
      b.classList.toggle('is-active',
        (p === 'rawfx' && isRawFx) ||
        (p === 'raw' && isRawDry) ||
        (p === 'xvocode' && isXVocode) ||
        (p === 'synth' && isSynth));
    });

    // Combine mode segmented buttons (0..5)
    document.querySelectorAll('#sample-combine-group button[data-combine]').forEach((b) => {
      b.classList.toggle('is-active', parseInt(b.dataset.combine, 10) === c.combineMode);
    });

    // A⇄B Swap button
    const swapBtn = document.getElementById('btn-raw-swap');
    if (swapBtn) {
      swapBtn.classList.toggle('is-swapped', c.swapRoles);
    }

    // Dynamic MOD (amber) / CAR (emerald) role badges for SPLICE (2), VOCODE (4), X-FM (5)
    const hasDirectionalRoles = c.combineMode === 2 || c.combineMode === 4 || c.combineMode === 5;
    const roleA = document.getElementById('slot-a-role');
    const roleB = document.getElementById('slot-b-role');
    if (roleA && roleB) {
      roleA.classList.toggle('is-hidden', !hasDirectionalRoles);
      roleB.classList.toggle('is-hidden', !hasDirectionalRoles);
      if (hasDirectionalRoles) {
        const aIsMod = !c.swapRoles;
        roleA.textContent = aIsMod ? 'MOD' : 'CAR';
        roleA.classList.toggle('hx-role-mod', aIsMod);
        roleA.classList.toggle('hx-role-car', !aIsMod);

        roleB.textContent = aIsMod ? 'CAR' : 'MOD';
        roleB.classList.toggle('hx-role-mod', !aIsMod);
        roleB.classList.toggle('hx-role-car', aIsMod);
      }
    }

    // Inline Vocoder Sculptor Strip (visible only when combineMode === 4 VOCODE)
    const vocBar = document.getElementById('sample-vocoder-bar');
    if (vocBar) {
      vocBar.classList.toggle('is-hidden', c.combineMode !== 4);
      this._syncVocoderFlowDom();

      const mixInp = document.getElementById('slider-voc-mix');
      const mixVal = document.getElementById('val-voc-mix');
      if (mixInp) mixInp.value = String(this.xy.x);
      if (mixVal) mixVal.textContent = `${Math.round(this.xy.x * 100)}%`;

      const fInp = document.getElementById('slider-voc-focus');
      const fVal = document.getElementById('val-voc-focus');
      if (fInp) fInp.value = String(c.vocFocus);
      if (fVal) fVal.textContent = `${Math.round(c.vocFocus * 100)}%`;

      const sInp = document.getElementById('slider-voc-shift');
      const sVal = document.getElementById('val-voc-shift');
      if (sInp) sInp.value = String(c.vocShift);
      if (sVal) sVal.textContent = `${c.vocShift >= 0 ? '+' : ''}${c.vocShift.toFixed(1)}`;

      const gInp = document.getElementById('slider-voc-grit');
      const gVal = document.getElementById('val-voc-grit');
      if (gInp) gInp.value = String(c.vocGrit);
      if (gVal) gVal.textContent = `${Math.round(c.vocGrit * 100)}%`;
    }

    // Per-slot VOL, TUNE, KEY/ORIG & LOOP mini-mixer sync
    const fmtTune = (st) => {
      const rounded = Math.round(st);
      return `${rounded >= 0 ? '+' : ''}${rounded}st`;
    };
    const gainAInp = document.getElementById('slider-slot-a-gain');
    const gainAVal = document.getElementById('val-slot-a-gain');
    if (gainAInp) gainAInp.value = String(c.gainA);
    if (gainAVal) gainAVal.textContent = `${Math.round(c.gainA * 100)}%`;

    const gainBInp = document.getElementById('slider-slot-b-gain');
    const gainBVal = document.getElementById('val-slot-b-gain');
    if (gainBInp) gainBInp.value = String(c.gainB);
    if (gainBVal) gainBVal.textContent = `${Math.round(c.gainB * 100)}%`;

    const tuneAInp = document.getElementById('slider-slot-a-tune');
    const tuneAVal = document.getElementById('val-slot-a-tune');
    if (tuneAInp) tuneAInp.value = String(c.tuneA);
    if (tuneAVal) tuneAVal.textContent = fmtTune(c.tuneA);

    const tuneBInp = document.getElementById('slider-slot-b-tune');
    const tuneBVal = document.getElementById('val-slot-b-tune');
    if (tuneBInp) tuneBInp.value = String(c.tuneB);
    if (tuneBVal) tuneBVal.textContent = fmtTune(c.tuneB);

    const syncSlotKey = (btnId, isKey) => {
      const btn = document.getElementById(btnId);
      if (!btn) return;
      btn.textContent = isKey ? 'KEY' : 'ORIG';
      btn.classList.toggle('is-key', isKey);
      btn.classList.toggle('is-orig', !isKey);
    };
    syncSlotKey('btn-slot-a-key', c.keyTrack);
    syncSlotKey('btn-slot-b-key', c.keyTrackB);

    const syncSlotLoop = (btnId, isLoop) => {
      const btn = document.getElementById(btnId);
      if (!btn) return;
      btn.classList.toggle('is-active', isLoop);
    };
    syncSlotLoop('btn-slot-a-loop', c.loopEnabled);
    syncSlotLoop('btn-slot-b-loop', c.loopB);

    // Master LOOP toggle (emerald if both on, amber if mixed)
    const loopBtn = document.getElementById('btn-raw-loop');
    if (loopBtn) {
      const anyLoop = c.loopEnabled || c.loopB;
      const bothLoop = c.loopEnabled && c.loopB;
      loopBtn.classList.toggle('is-active', anyLoop);
      const led = loopBtn.querySelector('.hx-led');
      led?.classList.toggle('is-emerald', bothLoop);
      led?.classList.toggle('is-amber', anyLoop && !bothLoop);
    }

    // Master KEY TRK / ORIG toggle
    const keyBtn = document.getElementById('btn-raw-keytrack');
    const keyLbl = document.getElementById('lbl-raw-keytrack');
    if (keyBtn) {
      const bothKey = c.keyTrack && c.keyTrackB;
      const mixedKey = c.keyTrack !== c.keyTrackB;
      keyBtn.classList.toggle('is-active', bothKey || mixedKey);
      const led = keyBtn.querySelector('.hx-led');
      led?.classList.toggle('is-emerald', bothKey);
      led?.classList.toggle('is-amber', !bothKey);
      if (keyLbl) keyLbl.textContent = bothKey ? 'KEY TRK' : (mixedKey ? 'A/B KEY' : 'ORIG');
    }

    // BYPASS FX toggle
    const bypassBtn = document.getElementById('btn-raw-bypass-fx');
    if (bypassBtn) {
      bypassBtn.classList.toggle('is-bypassed', c.fxSend <= 0.005);
    }

    // Compact sliders & tabular readouts
    const rawInp = document.getElementById('slider-raw-blend');
    const rawVal = document.getElementById('val-raw-blend');
    if (rawInp) rawInp.value = String(c.rawBlend);
    if (rawVal) rawVal.textContent = `${Math.round(c.rawBlend * 100)}%`;

    const fxInp = document.getElementById('slider-fx-send');
    const fxVal = document.getElementById('val-fx-send');
    if (fxInp) fxInp.value = String(c.fxSend);
    if (fxVal) fxVal.textContent = `${Math.round(c.fxSend * 100)}%`;
  }

  _syncSlotControls(idx) {
    const slot = this.slots[idx];
    const prefix = idx === 0 ? 'slot-a' : 'slot-b';
    const nameEl = document.getElementById(`${prefix}-name`);
    const metaEl = document.getElementById(`${prefix}-meta`);
    const statusEl = document.getElementById(`${prefix}-status`);
    const modeBtn = document.getElementById(`btn-${prefix}-mode`);

    if (nameEl) nameEl.textContent = slot.name.toUpperCase();
    if (modeBtn) {
      modeBtn.textContent = slot.isModal ? 'MODAL' : 'HARM';
      modeBtn.classList.toggle('is-modal', slot.isModal);
    }

    const durPart = slot.durationSec > 0.001 ? `${slot.durationSec.toFixed(2)}s · ` : '';
    if (metaEl) {
      metaEl.textContent = `${durPart}F0 ${slot.f0Hz.toFixed(1)}Hz · TR ${Math.round(slot.transientMs)}ms`;
    }

    if (statusEl) {
      if (slot.error && slot.error.length > 0) {
        statusEl.classList.add('is-error');
        statusEl.textContent = `ERROR: ${slot.error.toUpperCase()}`;
      } else {
        statusEl.classList.remove('is-error');
        if (slot.loaded) {
          const cropPct = `${Math.round(slot.trimStart * 100)}–${Math.round(slot.trimEnd * 100)}%`;
          statusEl.textContent = `READY · HARM ${Math.round(slot.harmonicity * 100)}% · TRIM ${cropPct}`;
        } else {
          statusEl.textContent = 'DRAG & DROP WAV / FLAC / MP3 / AIFF · CLICK LOAD';
        }
      }
    }
  }

  updateSlotState(data) {
    if (!data || typeof data !== 'object') return;
    const idx = data.slot === 1 ? 1 : 0;
    const slot = this.slots[idx];

    if (typeof data.loaded === 'boolean') slot.loaded = data.loaded;
    else if (typeof data.valid === 'boolean') slot.loaded = data.valid;
    if (typeof data.name === 'string' && data.name.length) slot.name = data.name;
    if (typeof data.fileName === 'string' && data.fileName.length) slot.name = data.fileName;
    if (typeof data.f0Hz === 'number' && Number.isFinite(data.f0Hz)) slot.f0Hz = data.f0Hz;
    else if (typeof data.detectedF0 === 'number' && Number.isFinite(data.detectedF0)) slot.f0Hz = data.detectedF0;
    if (typeof data.isModal === 'boolean') slot.isModal = data.isModal;
    if (typeof data.harmonicity === 'number' && Number.isFinite(data.harmonicity)) slot.harmonicity = data.harmonicity;
    if (typeof data.transientMs === 'number' && Number.isFinite(data.transientMs)) {
      slot.transientMs = Math.max(5, Math.min(80, data.transientMs));
    }
    if (typeof data.trimStart === 'number' && Number.isFinite(data.trimStart)) {
      slot.trimStart = Math.max(0, Math.min(0.98, data.trimStart));
    }
    if (typeof data.trimEnd === 'number' && Number.isFinite(data.trimEnd)) {
      slot.trimEnd = Math.max(slot.trimStart + 0.02, Math.min(1, data.trimEnd));
    }
    if (typeof data.durationSec === 'number' && Number.isFinite(data.durationSec)) {
      slot.durationSec = Math.max(0, data.durationSec);
    }
    if (typeof data.error === 'string') {
      slot.error = data.error;
    }
    if (Array.isArray(data.transientPreview) && data.transientPreview.length) {
      slot.transientPreview = Float32Array.from(data.transientPreview);
    }
    if (Array.isArray(data.framePreview) && data.framePreview.length) {
      slot.framePreview = Float32Array.from(data.framePreview);
    }
    if (Array.isArray(data.waveformPreview) && data.waveformPreview.length) {
      const wf = new Float32Array(data.waveformPreview.length);
      for (let i = 0; i < data.waveformPreview.length; i++) {
        wf[i] = Math.max(0, Math.min(1, Number(data.waveformPreview[i]) || 0));
      }
      slot.waveformPreview = wf;
    }

    this._syncSlotControls(idx);
    this._syncRawConfigDom();
    if (data.status && !slot.error) {
      const statusEl = document.getElementById(idx === 0 ? 'slot-a-status' : 'slot-b-status');
      if (statusEl) statusEl.textContent = String(data.status).toUpperCase();
    }
    if (typeof this.onSlotStateChange === 'function') {
      this.onSlotStateChange();
    }
  }

  setBaseSpectrum(specIdx) {
    this.baseSpectrumIndex = Math.max(0, Math.min(6, Math.round(Number(specIdx) || 0)));
    this._syncVocoderFlowDom();
  }

  _shortSampleName(rawName) {
    const clean = String(rawName || '').split(/[\\/]/).pop().trim();
    if (!clean) return 'SAMPLE';
    return clean.length > 14 ? `${clean.slice(0, 12)}..` : clean;
  }

  _syncVocoderFlowDom() {
    const flowWrap = document.getElementById('voc-flow-badge');
    const flowMod = document.getElementById('voc-flow-mod');
    const flowArr1 = document.getElementById('voc-flow-arr1');
    const flowTitle = document.getElementById('voc-flow-title');
    const flowArr2 = document.getElementById('voc-flow-arr2');
    const flowCar = document.getElementById('voc-flow-car');
    if (!flowMod || !flowCar) return;

    const hasA = Boolean(this.slots[0]?.loaded);
    const hasB = Boolean(this.slots[1]?.loaded);
    const swap = Boolean(this.rawConfig.swapRoles);
    const synthNames = ['SAW', 'SQUARE', 'REESE', 'PULSE', 'FM BELL', 'SAW', 'SAW'];
    const synthLabel = `SYNTH ${synthNames[this.baseSpectrumIndex] || 'SAW'}`;

    if (hasA && hasB) {
      flowWrap?.classList.remove('is-empty-hint');
      flowArr1?.classList.remove('is-hidden');
      flowTitle?.classList.remove('is-hidden');
      flowArr2?.classList.remove('is-hidden');
      flowCar.classList.remove('is-hidden');
      const nameA = this._shortSampleName(this.slots[0].name);
      const nameB = this._shortSampleName(this.slots[1].name);
      flowMod.textContent = swap ? `MOD [B: ${nameB}]` : `MOD [A: ${nameA}]`;
      flowCar.textContent = swap ? `CAR [A: ${nameA}]` : `CAR [B: ${nameB}]`;
    } else if (hasA || hasB) {
      flowWrap?.classList.remove('is-empty-hint');
      flowArr1?.classList.remove('is-hidden');
      flowTitle?.classList.remove('is-hidden');
      flowArr2?.classList.remove('is-hidden');
      flowCar.classList.remove('is-hidden');
      const tag = hasA ? 'A' : 'B';
      const sName = this._shortSampleName(hasA ? this.slots[0].name : this.slots[1].name);
      flowMod.textContent = swap ? `MOD [${synthLabel}]` : `MOD [${tag}: ${sName}]`;
      flowCar.textContent = swap ? `CAR [${tag}: ${sName}]` : `CAR [${synthLabel}]`;
    } else {
      flowWrap?.classList.add('is-empty-hint');
      flowArr1?.classList.add('is-hidden');
      flowTitle?.classList.add('is-hidden');
      flowArr2?.classList.add('is-hidden');
      flowCar.classList.add('is-hidden');
      flowMod.textContent = 'DROP 1 SAMPLE (VOCODES SYNTH) OR 2 SAMPLES (A × B)';
    }
  }

  hasAnySlotLoaded() {
    return Boolean(this.slots[0]?.loaded || this.slots[1]?.loaded);
  }

  hasBothSlotsLoaded() {
    return Boolean(this.slots[0]?.loaded && this.slots[1]?.loaded);
  }

  setXY(x, y, notify = false) {
    this.xy.x = Math.max(0, Math.min(1, Number(x) || 0));
    this.xy.y = Math.max(0, Math.min(1, Number(y) || 0));
    if (this.xyReadout) {
      this.xyReadout.textContent = `X: ${Math.round(this.xy.x * 100)}% · Y: ${Math.round(this.xy.y * 100)}%`;
    }
    const vocMixInp = document.getElementById('slider-voc-mix');
    const vocMixVal = document.getElementById('val-voc-mix');
    if (vocMixInp) vocMixInp.value = String(this.xy.x);
    if (vocMixVal) vocMixVal.textContent = `${Math.round(this.xy.x * 100)}%`;
    if (notify && typeof this.onXYChange === 'function') {
      this.onXYChange(this.xy.x, this.xy.y);
    }
  }

  pushLorenzPoint(nx, ny, nz) {
    const px = Math.max(0, Math.min(1, 0.5 + (Number(nx) || 0) * 0.45));
    const py = Math.max(0, Math.min(1, 0.5 + (Number(ny) || 0) * 0.45));
    const pz = Math.max(0, Math.min(1, 0.5 + (Number(nz) || 0) * 0.45));
    this.lorenzTrail.push({ x: px, y: py, z: pz });
    if (this.lorenzTrail.length > this.maxTrail) {
      this.lorenzTrail.shift();
    }
  }

  render() {
    this._renderSlotCanvas(0, '#24FF6A');
    this._renderSlotCanvas(1, '#EE592B');
    this._renderXYPad();
  }

  _resizeCanvas(canvas) {
    if (!canvas || canvas.offsetParent === null) return null;
    const rect = canvas.getBoundingClientRect();
    if (rect.width < 10 || rect.height < 10) return null;
    const dpr = Math.min(window.devicePixelRatio || 1, 2);
    const tw = Math.round(rect.width * dpr);
    const th = Math.round(rect.height * dpr);
    if (canvas.width !== tw || canvas.height !== th) {
      canvas.width = tw;
      canvas.height = th;
    }
    return { w: rect.width, h: rect.height, dpr };
  }

  _renderSlotCanvas(idx, accent) {
    const canvas = this.slotCanvases[idx];
    const dims = this._resizeCanvas(canvas);
    if (!dims) return;
    const ctx = canvas.getContext('2d');
    const slot = this.slots[idx];
    const { w, h, dpr } = dims;
    const g = this._getCanvasGeometry(idx, w);
    const topRailH = 14;
    const bodyY = topRailH;
    const bodyH = Math.max(20, h - topRailH);

    ctx.save();
    ctx.scale(dpr, dpr);
    ctx.fillStyle = '#07080B';
    ctx.fillRect(0, 0, w, h);

    // Top crop rail background
    ctx.fillStyle = '#0E1016';
    ctx.fillRect(0, 0, w, topRailH);
    ctx.strokeStyle = 'rgba(255, 255, 255, 0.07)';
    ctx.beginPath();
    ctx.moveTo(0, topRailH + 0.5);
    ctx.lineTo(w, topRailH + 0.5);
    ctx.stroke();

    // Subtle zero-axis centerline
    const midY = bodyY + bodyH * 0.5;
    ctx.strokeStyle = 'rgba(255, 255, 255, 0.08)';
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(g.padX, Math.round(midY) + 0.5);
    ctx.lineTo(g.padX + g.innerW, Math.round(midY) + 0.5);
    ctx.stroke();

    // Proportional Transient highlight band right after cropX0
    ctx.fillStyle = 'rgba(255, 176, 0, 0.08)';
    ctx.fillRect(g.cropX0, bodyY, Math.max(0, g.splitX - g.cropX0), bodyH);

    // WYSIWYG Full-File Mirrored Waveform across FULL width [padX .. w - padX] (never shifts/squishes on crop!)
    const wf = (slot.waveformPreview && slot.waveformPreview.length) ? slot.waveformPreview : slot.framePreview;
    const wfN = wf.length;
    const maxAmpH = Math.max(6, bodyH * 0.44);
    const barStep = g.innerW / wfN;
    const barW = Math.max(1.2, barStep - 0.6);

    ctx.fillStyle = accent;
    for (let i = 0; i < wfN; i++) {
      const pk = Math.max(0, Math.min(1, wf[i]));
      const hh = Math.max(1.2, pk * maxAmpH);
      const bx = g.padX + i * barStep;
      const inCrop = (bx + barW >= g.cropX0 && bx <= g.cropX1);
      ctx.globalAlpha = inCrop ? (0.34 + pk * 0.62) : (0.16 + pk * 0.22);
      ctx.fillRect(bx, midY - hh, barW, hh * 2);
    }
    ctx.globalAlpha = 1.0;

    // Crisp mirrored envelope contour line across active full file
    ctx.strokeStyle = accent;
    ctx.globalAlpha = 0.55;
    ctx.lineWidth = 1;
    ctx.beginPath();
    for (let i = 0; i < wfN; i++) {
      const x = g.padX + ((i + 0.5) / wfN) * g.innerW;
      const hh = Math.max(1.0, Math.max(0, Math.min(1, wf[i])) * maxAmpH);
      if (i === 0) ctx.moveTo(x, midY - hh);
      else ctx.lineTo(x, midY - hh);
    }
    ctx.stroke();
    ctx.beginPath();
    for (let i = 0; i < wfN; i++) {
      const x = g.padX + ((i + 0.5) / wfN) * g.innerW;
      const hh = Math.max(1.0, Math.max(0, Math.min(1, wf[i])) * maxAmpH);
      if (i === 0) ctx.moveTo(x, midY + hh);
      else ctx.lineTo(x, midY + hh);
    }
    ctx.stroke();
    ctx.globalAlpha = 1.0;

    // Cropped-out darkened curtains cleanly masking regions outside [cropX0 .. cropX1]
    ctx.fillStyle = 'rgba(4, 5, 8, 0.72)';
    if (g.cropX0 > 0) ctx.fillRect(0, bodyY, g.cropX0, bodyH);
    if (g.cropX1 < w) ctx.fillRect(g.cropX1, bodyY, w - g.cropX1, bodyH);

    // Draggable Amber Transient Split Divider & Compact Top-Rail Pill (TR 25ms)
    const trHot = (this._slotDrag[idx]?.type === 'transient') || (this._slotHover[idx] === 'transient');
    ctx.strokeStyle = trHot ? '#FFD25A' : 'rgba(255, 176, 0, 0.78)';
    ctx.lineWidth = trHot ? 1.8 : 1.1;
    ctx.setLineDash([3, 2]);
    ctx.beginPath();
    ctx.moveTo(Math.round(g.splitX) + 0.5, bodyY);
    ctx.lineTo(Math.round(g.splitX) + 0.5, h);
    ctx.stroke();
    ctx.setLineDash([]);

    ctx.fillStyle = trHot ? '#FFB000' : 'rgba(255, 176, 0, 0.22)';
    ctx.strokeStyle = '#FFB000';
    ctx.lineWidth = 1;
    ctx.fillRect(g.pillX, 2, g.pillW, topRailH - 4);
    ctx.strokeRect(g.pillX + 0.5, 2.5, g.pillW - 1, topRailH - 5);
    ctx.font = '700 7.2px "JetBrains Mono", Consolas, monospace';
    ctx.fillStyle = trHot ? '#090A0D' : '#FFB000';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    ctx.fillText(`TR ${Math.round(slot.transientMs)}ms`, g.pillX + g.pillW * 0.5, topRailH * 0.5 + 0.5);

    // Draggable [ Start and ] End Crop Brackets
    const startHot = (this._slotDrag[idx]?.type === 'trimStart') || (this._slotHover[idx] === 'trimStart');
    const endHot = (this._slotDrag[idx]?.type === 'trimEnd') || (this._slotHover[idx] === 'trimEnd');

    const drawBracket = (bx, isStart, hot) => {
      ctx.strokeStyle = hot ? '#FFFFFF' : accent;
      ctx.lineWidth = hot ? 2 : 1.3;
      ctx.beginPath();
      ctx.moveTo(Math.round(bx) + 0.5, 1);
      ctx.lineTo(Math.round(bx) + 0.5, h);
      ctx.stroke();

      ctx.fillStyle = hot ? '#FFFFFF' : accent;
      const hx = isStart ? bx : bx - 9;
      ctx.fillRect(hx, 1, 9, topRailH - 2);
      ctx.fillStyle = '#090A0D';
      ctx.font = '800 8.5px "JetBrains Mono", Consolas, monospace';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';
      ctx.fillText(isStart ? '[' : ']', hx + 4.5, topRailH * 0.5);
    };

    drawBracket(g.cropX0, true, startHot);
    drawBracket(g.cropX1, false, endHot);

    // White START / FRAME Scrub Needle across the ENTIRE active cropped span [cropX0 .. cropX1]
    const needleX = g.cropX0 + this.xy.y * (g.cropX1 - g.cropX0);
    const scrubHot = this._slotDrag[idx]?.type === 'scrub';
    ctx.save();
    ctx.strokeStyle = scrubHot ? '#FFFFFF' : 'rgba(244, 246, 250, 0.92)';
    ctx.lineWidth = scrubHot ? 1.8 : 1.4;
    ctx.shadowColor = 'rgba(255, 255, 255, 0.45)';
    ctx.shadowBlur = scrubHot ? 6 : 3;
    ctx.beginPath();
    ctx.moveTo(needleX, bodyY + 1);
    ctx.lineTo(needleX, h - 1);
    ctx.stroke();

    // Top triangle grip on needle
    ctx.fillStyle = '#FFFFFF';
    ctx.beginPath();
    ctx.moveTo(needleX, bodyY + 6);
    ctx.lineTo(needleX - 4.5, bodyY);
    ctx.lineTo(needleX + 4.5, bodyY);
    ctx.closePath();
    ctx.fill();
    ctx.restore();

    // Compact live badge: START xx% in RAW/HYBRID, FRAME xx% in SYNTH ADDITIVE
    const isRawLike = this.rawConfig.rawBlend > 0.05;
    const badgeLabel = `${isRawLike ? 'START' : 'FRAME'} ${Math.round(this.xy.y * 100)}%`;
    ctx.font = '700 7.5px "JetBrains Mono", Consolas, monospace';
    const bW = Math.ceil(ctx.measureText(badgeLabel).width) + 8;
    const bH = 12;
    let bX = needleX + 6;
    if (bX + bW > g.cropX1 - 3) bX = needleX - bW - 6;
    bX = Math.max(g.padX + 2, Math.min(w - bW - g.padX - 2, bX));
    const bY = bodyY + 3;
    ctx.fillStyle = 'rgba(10, 12, 17, 0.84)';
    ctx.strokeStyle = 'rgba(237, 239, 242, 0.42)';
    ctx.lineWidth = 1;
    ctx.fillRect(bX, bY, bW, bH);
    ctx.strokeRect(bX + 0.5, bY + 0.5, bW - 1, bH - 1);
    ctx.fillStyle = '#EDEFF2';
    ctx.textAlign = 'left';
    ctx.textBaseline = 'middle';
    ctx.fillText(badgeLabel, bX + 4, bY + bH * 0.5 + 0.5);

    ctx.restore();
  }

  _renderXYPad() {
    const dims = this._resizeCanvas(this.xyCanvas);
    if (!dims) return;
    const ctx = this.xyCanvas.getContext('2d');
    const { w, h, dpr } = dims;

    ctx.save();
    ctx.scale(dpr, dpr);
    ctx.fillStyle = '#07080B';
    ctx.fillRect(0, 0, w, h);

    // Quadrant grid
    ctx.strokeStyle = 'rgba(255, 255, 255, 0.06)';
    ctx.lineWidth = 1;
    for (let i = 1; i < 4; i++) {
      const gx = Math.round((i / 4) * w) + 0.5;
      const gy = Math.round((i / 4) * h) + 0.5;
      ctx.beginPath();
      ctx.moveTo(gx, 0); ctx.lineTo(gx, h);
      ctx.moveTo(0, gy); ctx.lineTo(w, gy);
      ctx.stroke();
    }

    // Lorenz chaotic attractor orbit trail
    if (this.lorenzTrail.length > 1) {
      for (let i = 1; i < this.lorenzTrail.length; i++) {
        const p0 = this.lorenzTrail[i - 1];
        const p1 = this.lorenzTrail[i];
        const alpha = i / this.lorenzTrail.length;
        ctx.strokeStyle = `rgba(36, 255, 106, ${(alpha * 0.75).toFixed(2)})`;
        ctx.lineWidth = 1 + alpha * 1.2;
        ctx.beginPath();
        ctx.moveTo(p0.x * w, (1 - p0.y) * h);
        ctx.lineTo(p1.x * w, (1 - p1.y) * h);
        ctx.stroke();
      }
      const head = this.lorenzTrail[this.lorenzTrail.length - 1];
      ctx.beginPath();
      ctx.arc(head.x * w, (1 - head.y) * h, 3.2, 0, Math.PI * 2);
      ctx.fillStyle = '#24FF6A';
      ctx.fill();
    }

    // Interactive Morph/Frame Crosshair
    const cx = this.xy.x * w;
    const cy = (1 - this.xy.y) * h;

    ctx.strokeStyle = 'rgba(238, 89, 43, 0.45)';
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(cx, 0); ctx.lineTo(cx, h);
    ctx.moveTo(0, cy); ctx.lineTo(w, cy);
    ctx.stroke();

    ctx.save();
    ctx.shadowColor = 'rgba(238, 89, 43, 0.75)';
    ctx.shadowBlur = 8;
    ctx.beginPath();
    ctx.arc(cx, cy, 5.5, 0, Math.PI * 2);
    ctx.fillStyle = '#EE592B';
    ctx.fill();
    ctx.lineWidth = 1.5;
    ctx.strokeStyle = '#FFFFFF';
    ctx.stroke();
    ctx.restore();

    ctx.restore();
  }
}
