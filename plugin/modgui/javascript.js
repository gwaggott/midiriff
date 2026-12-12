/* SPDX-License-Identifier: GPL-3.0-or-later */
function (event) {
    'use strict';
    if (event.type !== 'start' && event.type !== 'change') return;
    var icon = event.icon;
    var root = icon && (icon.jquery ? icon[0] : icon);
    if (!root || !root.querySelector) return;
    // Store state on this icon only; multiple instances must not share readings.
    var state = root._midiriffStatus || (root._midiriffStatus = {});
    var q = function (selector) { return root.querySelector(selector); };
    var text = function (selector, value) { var el = q(selector); if (el) el.textContent = value; };
    var active = function (selector, name, on) { var el = q(selector); if (el) el.classList.toggle(name, on); };
    // The host reports a decaying block peak; this is not a sample-accurate
    // maximum. Each GUI instance has its own peak state and one-shot timer.
    var peakHoldMs = 3000, peakFallDbPerSecond = 12, peakFloor = -60;
    function nowMs() { return typeof performance !== 'undefined' && performance.now ? performance.now() : Date.now(); }
    function drawPeak() {
        var db = state.markerPeak, marker = q('.mr-peak-marker');
        if (marker) {
            marker.style.left = Math.max(0.5, Math.min(99.5, (db + 60) / 60 * 100)) + '%';
            marker.classList.toggle('visible', db > peakFloor);
            marker.classList.toggle('overload', db >= 0);
        }
        var max = state.maximumPeak;
        text('.mr-peak-reset', 'Peak: ' + (max === undefined ? '—' : max <= -90 ? '−∞' : max.toFixed(1)) + ' dB');
        active('.mr-peak-reset', 'overload', max >= 0);
    }
    function stopPeakTimer() {
        if (state.peakTimer !== undefined) clearTimeout(state.peakTimer);
        state.peakTimer = undefined;
    }
    function resetPeak() {
        stopPeakTimer();
        state.maximumPeak = undefined;
        state.markerPeak = peakFloor;
        state.peakHoldUntil = 0;
        state.peakLastUpdate = nowMs();
        drawPeak();
    }
    function advancePeak(now) {
        var elapsed = Math.max(0, now - Math.max(state.peakLastUpdate, state.peakHoldUntil));
        state.markerPeak = Math.max(peakFloor, state.markerPeak - peakFallDbPerSecond * elapsed / 1000);
        state.peakLastUpdate = now;
    }
    function schedulePeak() {
        stopPeakTimer();
        var live = Math.max(peakFloor, state.input_level === undefined ? peakFloor : state.input_level);
        if (state.markerPeak <= live || state.markerPeak <= peakFloor || root.isConnected === false) return;
        state.peakTimer = setTimeout(function () {
            state.peakTimer = undefined;
            if (root.isConnected === false) return;
            advancePeak(nowMs());
            state.markerPeak = Math.max(state.markerPeak, Math.max(peakFloor, state.input_level));
            drawPeak();
            schedulePeak();
        }, Math.max(100, state.peakHoldUntil - nowMs()));
    }
    function updatePeak(value) {
        if (state.markerPeak === undefined) resetPeak();
        var now = nowMs();
        advancePeak(now);
        if (value > state.markerPeak) {
            state.markerPeak = value;
            state.peakHoldUntil = now + peakHoldMs;
        }
        if (state.maximumPeak === undefined || value > state.maximumPeak) state.maximumPeak = value;
        drawPeak();
        schedulePeak();
    }
    function refreshPiano() {
        state.pianoQueued = false;
        var next = {}, previous = state.pianoHeld || {};
        if (state[':bypass'] !== 1 && state.note_count !== 0) {
            for (var i = 1; i <= 6; ++i) {
                var pitch = state['note_' + i];
                if (pitch >= 36 && pitch <= 96 && pitch === Math.floor(pitch)) next[pitch] = true;
            }
        }
        Object.keys(previous).forEach(function (pitch) {
            if (next[pitch]) return;
            var key = q('[data-pitch="' + pitch + '"]');
            if (key) {
                key.classList.remove('held');
                key.classList.add('released');
            }
        });
        Object.keys(next).forEach(function (pitch) {
            if (previous[pitch]) return;
            var key = q('[data-pitch="' + pitch + '"]');
            if (key) {
                key.classList.remove('released');
                key.classList.add('held');
            }
        });
        state.pianoHeld = next;
    }
    function queuePiano() {
        if (state.pianoQueued) return;
        state.pianoQueued = true;
        // Coalesce the sorted output slots; a single update is not a MIDI event.
        if (typeof requestAnimationFrame === 'function') requestAnimationFrame(refreshPiano);
        else setTimeout(refreshPiano, 16);
    }
    function modelName(value) {
        var select = q('select[mod-port-symbol="model_choice"]');
        if (select) for (var i = 0; i < select.options.length; ++i)
            if (Number(select.options[i].value) === value) return select.options[i].text;
        return value === 0 ? 'Model file' : 'Model ' + value;
    }
    function updateModel() {
        var loaded = state.model_loaded, error = state.model_error;
        var status = 'Waiting for model status', ready = false;
        if (error === 1) status = 'Load failed' + (loaded >= 0 ? ' · using ' + modelName(loaded) : '');
        else if (error === 2) status = 'Unsupported sample rate';
        else if (loaded >= 0) { status = 'Loaded: ' + modelName(loaded); ready = true; }
        else if (loaded === -1) status = 'No model loaded';
        text('.mr-model-status', status);
        var el = q('.mr-model-status');
        if (el) el.title = status;
        active('.mr-model-status', 'ready', ready);
        active('.mr-model-status', 'error', error === 1 || error === 2);
        text('.mr-model-format', state.model_format > 0 ? 'Format ' + state.model_format : 'Format —');
    }
    function update(symbol, raw) {
        var value = Number(raw);
        if (!isFinite(value)) return;
        var previousValue = state[symbol];
        state[symbol] = value;
        if (symbol === 'input_gain' && previousValue !== undefined && previousValue !== value) resetPeak();
        if (symbol === ':bypass' || symbol === 'note_count' || /^note_[1-6]$/.test(symbol)) queuePiano();
        if (symbol === 'input_level') {
            var fill = q('.mr-meter-fill');
            if (fill) fill.style.width = Math.max(0, Math.min(100, (value + 60) / 60 * 100)) + '%';
            active('.mr-meter-fill', 'hot', value >= -1);
            active('.mr-meter-fill', 'overload', value >= 0);
            updatePeak(value);
            text('.mr-level', value <= -90 ? '−∞ dB' : value.toFixed(1) + ' dB');
        } else if (symbol === 'note_count') {
            text('.mr-note-count', Math.round(value) + (value === 1 ? ' note on' : ' notes on'));
        } else if (/^note_[1-6]$/.test(symbol)) {
            var selector = '[data-note="' + symbol.slice(-1) + '"]';
            var pitch = Math.round(value);
            var valid = pitch >= 0 && pitch <= 127;
            var names = ['C','C#','D','D#','E','F','F#','G','G#','A','A#','B'];
            text(selector, valid ? names[pitch % 12] + (Math.floor(pitch / 12) - 1) : '—');
            active(selector, 'active', valid);
        } else if (symbol === 'sustain_state') {
            text('.mr-pedal-state', value >= 0.5 ? 'Pedal down' : 'Pedal released');
            active('.mr-pedal-state', 'down', value >= 0.5);
        } else if (symbol === 'model_loaded' || symbol === 'model_error' || symbol === 'model_format') {
            updateModel();
        }
    }
    if (event.type === 'start') {
        // MOD-UI may supply TTL defaults, not live monitored output values.
        // Only change events establish model status for this GUI instance.
        delete state.model_loaded;
        delete state.model_format;
        delete state.model_error;
        updateModel();
        resetPeak();
        var reset = q('.mr-peak-reset');
        if (reset && !reset._mrPeakBound) {
            reset._mrPeakBound = true;
            reset.addEventListener('mousedown', function (e) { e.stopPropagation(); });
            reset.addEventListener('click', function (e) {
                e.preventDefault();
                e.stopPropagation();
                resetPeak();
            });
        }
        var ports = event.ports || [];
        for (var j = 0; j < ports.length; ++j) {
            var symbol = ports[j].symbol;
            if (symbol === 'model_loaded' || symbol === 'model_format' || symbol === 'model_error') continue;
            update(symbol, ports[j].value);
        }
    } else if (event.symbol) update(event.symbol, event.value);
}
