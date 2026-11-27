/**
 * @file knob.js
 * @brief Precision Neo-Braun SVG rotary knob component for BRAUN HX-64.
 * Features live modulation-arc halos, logarithmic/linear scaling,
 * Shift fine-tuning with dynamic origin re-anchoring, mouse wheel support,
 * double-click reset, direct numeric input, keyboard accessibility,
 * and right-click context menu dispatch (showContextMenu).
 */

export class HxKnob {
  /**
   * @param {HTMLElement} container
   * @param {Object} options
   */
  constructor(container, options = {}) {
    this.container = container;
    this.paramId = options.paramId || options.id || `knob-${Math.random().toString(36).slice(2, 9)}`;
    this.label = options.label || 'PARAM';
    this.sublabel = options.sublabel || '';
    this.min = options.min ?? 0;
    this.max = options.max ?? 1;
    this.step = options.step ?? 0.01;
    this.unit = options.unit || '';
    this.isLog = Boolean(options.isLog);
    this.isPercent = Boolean(options.isPercent); // true when APVTS stores 0..1 but displays 0..100%
    this.bipolar = Boolean(options.bipolar);
    this.defaultValue = options.defaultValue ?? options.value ?? (this.min + (this.max - this.min) * 0.5);
    this.value = this.defaultValue;
    this.precision = options.precision ?? (this.isPercent ? 0 : (this.step < 1 ? 2 : 0));
    this.size = options.size || 'standard'; // 'macro', 'standard', 'compact'
    this.accentColor = options.accentColor || 'var(--orange)';
    this.modColor = options.modColor || 'var(--emerald)';
    this.formatter = options.formatter || null;
    this.title = options.title || '';
    this.onChange = options.onChange || null;
    this.onDragEnd = options.onDragEnd || null;
    this.onContextMenu = options.onContextMenu || null;

    this.startAngle = -135;
    this.endAngle = 135;
    this.angleRange = this.endAngle - this.startAngle; // 270 deg
    this.isDragging = false;
    this.modOffset = 0; // normalized modulation offset [-1..+1]
    this._lastFormatted = '';

    if (this.container && typeof document !== 'undefined') {
      this.container.innerHTML = '';
      this._render();
      this._attachEvents();
    }
    this.setValue(this.value, false);
  }

  _polarToCartesian(cx, cy, r, angleDeg) {
    const rad = ((angleDeg - 90) * Math.PI) / 180.0;
    return {
      x: cx + r * Math.cos(rad),
      y: cy + r * Math.sin(rad)
    };
  }

  _describeArc(cx, cy, r, startAngle, endAngle) {
    const clampedSpan = Math.abs(endAngle - startAngle);
    if (clampedSpan < 0.25) return '';
    const s = Math.min(startAngle, endAngle);
    const e = Math.max(startAngle, endAngle);
    const start = this._polarToCartesian(cx, cy, r, e);
    const end = this._polarToCartesian(cx, cy, r, s);
    const largeArc = e - s <= 180 ? '0' : '1';
    return `M ${start.x.toFixed(2)} ${start.y.toFixed(2)} A ${r} ${r} 0 ${largeArc} 0 ${end.x.toFixed(2)} ${end.y.toFixed(2)}`;
  }

  _render() {
    const sizeClass =
      this.size === 'macro' ? 'hx-knob-macro' :
      this.size === 'compact' ? 'hx-knob-compact' :
      'hx-knob-standard';

    this.element = document.createElement('div');
    this.element.className = `hx-knob-wrapper ${sizeClass}`;
    this.element.tabIndex = 0;
    this.element.setAttribute('role', 'slider');
    this.element.setAttribute('aria-label', this.label);
    this.element.setAttribute('aria-valuemin', String(this.min));
    this.element.setAttribute('aria-valuemax', String(this.max));
    this.element.setAttribute('aria-valuenow', String(this.value));
    this.element.dataset.paramId = this.paramId;
    if (this.title) this.element.title = this.title;

    const trackPath = this._describeArc(50, 50, 42, this.startAngle, this.endAngle);

    this.element.innerHTML = `
      <div class="hx-knob-label">${this.label}</div>
      <div class="hx-knob-assembly">
        <svg class="hx-knob-svg" viewBox="0 0 100 100" aria-hidden="true">
          <path class="hx-knob-track" d="${trackPath}" />
          <path class="hx-knob-fill" d="" />
          <path class="hx-knob-mod-arc" d="" />
        </svg>
        <div class="hx-knob-cap">
          <div class="hx-knob-indicator"></div>
        </div>
      </div>
      <div class="hx-knob-value-display">
        <span class="hx-knob-value-text"></span><span class="hx-knob-unit">${this.unit}</span>
      </div>
      ${this.sublabel ? `<div class="hx-knob-sublabel">${this.sublabel}</div>` : ''}
      <input type="text" class="hx-knob-direct-input" style="display:none;" aria-label="${this.label} numeric entry" />
    `;

    this.container.appendChild(this.element);

    this.labelEl = this.element.querySelector('.hx-knob-label');
    this.assembly = this.element.querySelector('.hx-knob-assembly');
    this.cap = this.element.querySelector('.hx-knob-cap');
    this.indicator = this.element.querySelector('.hx-knob-indicator');
    this.fillPath = this.element.querySelector('.hx-knob-fill');
    this.modArcPath = this.element.querySelector('.hx-knob-mod-arc');
    this.valueDisplay = this.element.querySelector('.hx-knob-value-display');
    this.valueText = this.element.querySelector('.hx-knob-value-text');
    this.sublabelEl = this.element.querySelector('.hx-knob-sublabel');
    this.directInput = this.element.querySelector('.hx-knob-direct-input');
    this._baseTitle = this.title || '';

    if (this.fillPath) this.fillPath.style.stroke = this.accentColor;
    if (this.modArcPath) this.modArcPath.style.stroke = this.modColor;
    if (this.size === 'macro' && this.indicator) {
      this.indicator.style.background = this.accentColor;
    }
  }

  _attachEvents() {
    let startY = 0;
    let startVal = 0;
    let lastShift = false;
    let activePointerId = null;

    const onPointerDown = (e) => {
      if (e.target === this.directInput) return;
      if (e.button !== undefined && e.button !== 0) return;
      if (!this.assembly || !this.assembly.contains(e.target)) return;

      e.preventDefault();
      activePointerId = e.pointerId ?? null;
      if (activePointerId !== null && this.assembly.setPointerCapture) {
        try { this.assembly.setPointerCapture(activePointerId); } catch (_) {}
      }

      this.isDragging = true;
      startY = e.clientY;
      startVal = this.value;
      lastShift = Boolean(e.shiftKey);
      this.element.classList.add('is-dragging');

      window.addEventListener('pointermove', onPointerMove, { passive: false });
      window.addEventListener('pointerup', onPointerUp);
      window.addEventListener('pointercancel', onPointerUp);
      window.addEventListener('blur', onPointerUp);
    };

    const onPointerMove = (e) => {
      if (!this.isDragging) return;
      if (activePointerId !== null && e.pointerId !== undefined && e.pointerId !== activePointerId) return;
      if (e.cancelable) e.preventDefault();

      if (Boolean(e.shiftKey) !== lastShift) {
        startVal = this.value;
        startY = e.clientY;
        lastShift = Boolean(e.shiftKey);
      }

      const deltaY = startY - e.clientY;
      const scale = e.shiftKey ? 0.16 : 1.0;
      const pixelRange = this.size === 'macro' ? 190 : 155;

      const startNorm = this._valueToNormalized(startVal);
      const rawNorm = startNorm + (deltaY / pixelRange) * scale;
      const clampedNorm = Math.max(0, Math.min(1, rawNorm));

      if (rawNorm > 1 || rawNorm < 0) {
        startY = e.clientY;
        startVal = this._normalizedToValue(clampedNorm);
      }

      this.setValue(this._normalizedToValue(clampedNorm), true);
    };

    const onPointerUp = (e) => {
      if (!this.isDragging) return;
      if (e && activePointerId !== null && e.pointerId !== undefined && e.pointerId !== activePointerId) return;

      this.isDragging = false;
      this.element.classList.remove('is-dragging');

      if (activePointerId !== null && this.assembly?.releasePointerCapture) {
        try { this.assembly.releasePointerCapture(activePointerId); } catch (_) {}
      }
      activePointerId = null;

      window.removeEventListener('pointermove', onPointerMove);
      window.removeEventListener('pointerup', onPointerUp);
      window.removeEventListener('pointercancel', onPointerUp);
      window.removeEventListener('blur', onPointerUp);

      if (typeof this.onDragEnd === 'function') {
        this.onDragEnd(this.value, this.paramId);
      }
    };

    this.assembly.addEventListener('pointerdown', onPointerDown);

    // Double-click reset to default
    this.element.addEventListener('dblclick', (e) => {
      if (e.target === this.directInput) return;
      e.preventDefault();
      this.setValue(this.defaultValue, true);
    });

    // Right-click context menu dispatch to JUCE host
    this.element.addEventListener('contextmenu', (e) => {
      e.preventDefault();
      e.stopPropagation();
      if (typeof this.onContextMenu === 'function') {
        this.onContextMenu(e, this);
      }
    });

    // Scroll-wheel support (Shift = fine step)
    this.element.addEventListener('wheel', (e) => {
      e.preventDefault();
      const dir = e.deltaY < 0 ? 1 : -1;
      const mult = e.shiftKey ? 0.15 : 1.0;
      const normStep = 0.03 * mult;
      const nextNorm = Math.max(0, Math.min(1, this._valueToNormalized(this.value) + dir * normStep));
      this.setValue(this._normalizedToValue(nextNorm), true);
    }, { passive: false });

    // Keyboard accessibility
    this.element.addEventListener('keydown', (e) => {
      const mult = e.shiftKey ? 0.1 : 1.0;
      let deltaNorm = 0;
      if (e.key === 'ArrowUp' || e.key === 'ArrowRight') deltaNorm = 0.025 * mult;
      else if (e.key === 'ArrowDown' || e.key === 'ArrowLeft') deltaNorm = -0.025 * mult;
      else if (e.key === 'Home') { e.preventDefault(); this.setValue(this.min, true); return; }
      else if (e.key === 'End') { e.preventDefault(); this.setValue(this.max, true); return; }
      if (deltaNorm !== 0) {
        e.preventDefault();
        const nextNorm = Math.max(0, Math.min(1, this._valueToNormalized(this.value) + deltaNorm));
        this.setValue(this._normalizedToValue(nextNorm), true);
      }
    });

    // Click readout for direct numeric entry
    this.valueDisplay.addEventListener('click', (e) => {
      e.stopPropagation();
      this._showDirectInput();
    });

    this.directInput.addEventListener('keydown', (e) => {
      e.stopPropagation();
      if (e.key === 'Enter') this._applyDirectInput();
      else if (e.key === 'Escape') this._hideDirectInput();
    });

    this.directInput.addEventListener('blur', () => this._applyDirectInput());
  }

  _showDirectInput() {
    if (!this.directInput) return;
    const disp = this.isPercent ? (this.value * 100) : this.value;
    this.directInput.value = Number.isFinite(disp) ? disp.toFixed(this.precision) : '0';
    this.directInput.style.display = 'block';
    this.valueDisplay.style.display = 'none';
    this.directInput.focus();
    this.directInput.select();
  }

  _hideDirectInput() {
    if (!this.directInput) return;
    this.directInput.style.display = 'none';
    this.valueDisplay.style.display = 'inline-flex';
  }

  _applyDirectInput() {
    if (!this.directInput || this.directInput.style.display === 'none') return;
    const parsed = parseFloat(this.directInput.value);
    if (Number.isFinite(parsed)) {
      const target = this.isPercent ? (parsed / 100.0) : parsed;
      this.setValue(target, true);
    }
    this._hideDirectInput();
  }

  _valueToNormalized(val) {
    const c = Math.max(this.min, Math.min(this.max, val));
    if (this.max === this.min) return 0;
    if (this.isLog && this.min > 0 && this.max > this.min) {
      const lo = Math.log(this.min);
      const hi = Math.log(this.max);
      return (Math.log(Math.max(this.min, c)) - lo) / (hi - lo);
    }
    return (c - this.min) / (this.max - this.min);
  }

  _normalizedToValue(norm) {
    const n = Math.max(0, Math.min(1, norm));
    let val;
    if (this.isLog && this.min > 0 && this.max > this.min) {
      const lo = Math.log(this.min);
      const hi = Math.log(this.max);
      val = Math.exp(lo + n * (hi - lo));
    } else {
      val = this.min + n * (this.max - this.min);
    }
    if (this.step > 0 && !this.isLog) {
      val = Math.round(val / this.step) * this.step;
    }
    return Math.max(this.min, Math.min(this.max, val));
  }

  /**
   * Update live modulation halo offset (normalized delta [-1..+1]).
   * @param {number} normDelta
   */
  setModulation(normDelta) {
    const clamped = Math.max(-1, Math.min(1, Number.isFinite(normDelta) ? normDelta : 0));
    if (Math.abs(clamped - this.modOffset) < 0.003) return;
    this.modOffset = clamped;
    this._updateModArc();
  }

  _updateModArc() {
    if (!this.modArcPath) return;
    if (Math.abs(this.modOffset) < 0.006) {
      this.modArcPath.classList.remove('is-mod-active');
      this.modArcPath.setAttribute('d', '');
      return;
    }
    const baseNorm = this._valueToNormalized(this.value);
    const modNorm = Math.max(0, Math.min(1, baseNorm + this.modOffset));
    const a0 = this.startAngle + baseNorm * this.angleRange;
    const a1 = this.startAngle + modNorm * this.angleRange;
    this.modArcPath.setAttribute('d', this._describeArc(50, 50, 47.2, a0, a1));
    this.modArcPath.classList.add('is-mod-active');
  }

  setValue(val, notify = false) {
    if (!Number.isFinite(val)) return;
    const clamped = Math.max(this.min, Math.min(this.max, val));
    this.value = clamped;

    const norm = this._valueToNormalized(this.value);
    const angle = this.startAngle + norm * this.angleRange;

    if (this.cap) {
      this.cap.style.transform = `rotate(${angle.toFixed(1)}deg)`;
    }

    if (this.fillPath) {
      if (this.bipolar) {
        const midAngle = (this.startAngle + this.endAngle) * 0.5;
        this.fillPath.setAttribute('d', this._describeArc(50, 50, 42, midAngle, angle));
      } else {
        this.fillPath.setAttribute('d', this._describeArc(50, 50, 42, this.startAngle, angle));
      }
    }

    this._updateModArc();

    const formatted = this.formatValue(this.value);
    if (this.valueText && this._lastFormatted !== formatted) {
      this.valueText.textContent = formatted;
      this._lastFormatted = formatted;
    }

    if (this.element) {
      this.element.setAttribute('aria-valuenow', String(this.value));
    }

    if (notify && typeof this.onChange === 'function') {
      this.onChange(this.value, this.paramId);
    }
  }

  setSublabel(text) {
    this.sublabel = String(text || '');
    if (this.sublabelEl) {
      this.sublabelEl.textContent = this.sublabel;
    }
  }

  setLabel(text) {
    const next = String(text || '');
    if (next === this.label) return;
    this.label = next;
    if (this.labelEl) {
      this.labelEl.textContent = this.label;
    }
    if (this.element) {
      this.element.setAttribute('aria-label', this.label);
    }
  }

  setInactive(inactive, reason = '') {
    const isOff = Boolean(inactive);
    if (!this.element) return;
    this.element.classList.toggle('is-inactive', isOff);
    this.element.dataset.inactiveReason = isOff ? String(reason || '') : '';
    if (isOff && reason) {
      this.element.title = `INACTIVE: ${reason} (draggable to pre-dial)`;
    } else {
      this.element.title = this._baseTitle;
    }
  }

  formatValue(val) {
    if (typeof this.formatter === 'function') {
      return this.formatter(val);
    }
    const v = this.isPercent ? val * 100.0 : val;
    if (this.unit === 'Hz' && v >= 1000) {
      return `${(v / 1000).toFixed(v >= 10000 ? 1 : 2)}k`;
    }
    if (this.precision === 0) {
      return `${Math.round(v)}`;
    }
    return v.toFixed(this.precision);
  }
}
