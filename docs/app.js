(() => {
  'use strict';

  const PADS = [
    { label: 'OH HI MARK',       sub: 'ROOFTOP ENTRANCE', file: 'samples/01_oh_hi_mark.mp3' },
    { label: 'I DID NAAAHT',     sub: "IT'S BULLSHIT!",   file: 'samples/02_i_did_naaaht.mp3' },
    { label: 'TEARING ME APART', sub: 'LISA!!',           file: 'samples/03_tearing_me_apart.mp3' },
    { label: 'WHAT A STORY',     sub: 'HA HA HA MARK',    file: 'samples/04_what_a_story.mp3' },
    { label: 'CHEEP CHEEP',      sub: 'LITTLE CHICKEN',   file: 'samples/05_cheep_cheep.mp3' },
    { label: 'SEX LIFE?',        sub: 'COFFEE SHOP',      file: 'samples/06_sex_life.mp3' },
    { label: 'OH HI DOGGY',      sub: 'FAV CUSTOMER',     file: 'samples/07_hi_doggy.mp3' },
    { label: 'FED UP!',          sub: 'EVERYBODY BETRAY', file: 'samples/08_fed_up.mp3' },
  ];

  const SLIDERS = [
    { id: 'drive',  name: 'DRIVE (ADAA1)', accent: '#e63946' },
    { id: 'bias',   name: 'VHS BIAS',      accent: '#f4a261' },
    { id: 'cutoff', name: 'SVF CUTOFF',    accent: '#38bdf8' },
    { id: 'reso',   name: 'SVF RESO (Q)',  accent: '#38bdf8' },
    { id: 'echo',   name: 'ROOF ECHO',     accent: '#34d399' },
    { id: 'wobble', name: 'TAPE WOBBLE',   accent: '#f4a261' },
  ];

  const state = {
    params: {
      filterEnabled: true,
      filterMode: 0,
      cutoffHz: 3800,
      resonanceQ: 1.8,
      envDepthHz: 1800,
      drive: 0.42,
      vhsBias: 0.12,
      echoMix: 0.38,
      echoTimeSec: 0.24,
      echoFeedback: 0.48,
      wobbleDepthSec: 0.0016,
      wetMix: 1.0,
      bypass: false,
      pitchRatio: 1.0,
      freeze: false,
      freezeLenSec: 0.105,
    },
    xyPitchNorm: 0.5,
    xyDramaNorm: 0.42,
    activePreset: 1,
    freezeKey: false,
    freezeBtn: false,
    trail: Array.from({ length: 24 }, () => ({ x: 0.5, y: 0.42 })),
    scope: new Float32Array(256),
    meterL: 0,
    meterR: 0,
    voices: 0,
    cbUs: 0,
    pdc: 39,
    sr: 48000,
    audioStarted: false,
  };

  let audioCtx = null;
  let workletNode = null;
  let audioBootPromise = null;
  let wasmBytesPromise = fetch('room_dsp.wasm').then((r) => {
    if (!r.ok) throw new Error(`Failed to fetch room_dsp.wasm (${r.status})`);
    return r.arrayBuffer();
  });

  // Pre-fetch all 8 MP3 ArrayBuffers immediately (no AudioContext required yet)
  const rawSamplePromises = PADS.map((p) =>
    fetch(p.file)
      .then((r) => (r.ok ? r.arrayBuffer() : null))
      .catch(() => null)
  );
  const padWavePeaks = PADS.map(() => new Float32Array(56));
  const padSourceKind = PADS.map(() => 'MP3');
  const padHitTimers = new Array(8).fill(null);

  const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));

  function normToPitch(n) {
    const c = clamp(n, 0, 1);
    return c <= 0.5 ? 0.25 * Math.pow(4.0, c * 2.0) : Math.pow(2.5, (c - 0.5) * 2.0);
  }

  function pitchToNorm(p) {
    const c = clamp(p, 0.25, 2.5);
    return c <= 1.0
      ? 0.5 * Math.log(c / 0.25) / Math.log(4.0)
      : 0.5 + 0.5 * Math.log(c) / Math.log(2.5);
  }

  function normToCutoff(n) {
    return 60.0 * Math.pow(16000.0 / 60.0, clamp(n, 0, 1));
  }

  function cutoffToNorm(hz) {
    const c = clamp(hz, 60.0, 16000.0);
    return Math.log(c / 60.0) / Math.log(16000.0 / 60.0);
  }

  function computePeaks(pcm, bins = 56) {
    const out = new Float32Array(bins);
    const n = pcm.length;
    if (n === 0) return out;
    for (let b = 0; b < bins; b++) {
      const s0 = Math.floor((b * n) / bins);
      const s1 = Math.max(s0 + 1, Math.floor(((b + 1) * n) / bins));
      let pk = 0;
      for (let i = s0; i < Math.min(s1, n); i++) {
        const a = Math.abs(pcm[i]);
        if (a > pk) pk = a;
      }
      out[b] = pk;
    }
    return out;
  }

  function synthesizeFallback(idx, sr = 48000) {
    const dur = 0.9 + 0.12 * (idx % 4);
    const n = Math.floor(sr * dur);
    const pcm = new Float32Array(n);
    const baseF0 = 115 + 14 * idx;
    const f1 = 520 + 60 * (idx % 5);
    const f2 = 1350 + 140 * (idx % 4);
    let phase = 0;
    for (let i = 0; i < n; i++) {
      const t = i / sr;
      const env = Math.sin(Math.PI * Math.min(1, t / dur)) *
        (0.55 + 0.45 * Math.sin(2 * Math.PI * (3.2 + 0.4 * idx) * t));
      const f0 = baseF0 * (1 + 0.08 * Math.sin(2 * Math.PI * 2.1 * t) - 0.12 * (t / dur));
      phase = (phase + f0 / sr) % 1;
      let s = 0;
      for (let h = 1; h <= 14; h++) {
        const fh = h * f0;
        const d1 = (fh - f1) / 140;
        const d2 = (fh - f2) / 220;
        const w = Math.exp(-0.5 * d1 * d1) + 0.65 * Math.exp(-0.5 * d2 * d2) + 0.08 / h;
        s += w * Math.sin(2 * Math.PI * h * phase);
      }
      pcm[i] = 0.28 * env * Math.tanh(0.45 * s);
    }
    return pcm;
  }

  function extractNormalizedMono(audioBuffer) {
    const ch = audioBuffer.numberOfChannels;
    const len = audioBuffer.length;
    const mono = new Float32Array(len);
    for (let c = 0; c < ch; c++) {
      const data = audioBuffer.getChannelData(c);
      for (let i = 0; i < len; i++) mono[i] += data[i] / ch;
    }
    let pk = 0;
    for (let i = 0; i < len; i++) {
      const a = Math.abs(mono[i]);
      if (a > pk) pk = a;
    }
    if (pk > 1e-5) {
      const norm = 0.84 / pk;
      for (let i = 0; i < len; i++) mono[i] *= norm;
    }
    return mono;
  }

  async function ensureAudio() {
    if (audioCtx && workletNode) {
      if (audioCtx.state === 'suspended') await audioCtx.resume();
      return;
    }
    if (audioBootPromise) {
      await audioBootPromise;
      return;
    }

    audioBootPromise = (async () => {
      const statusEl = document.getElementById('audio-status');
      statusEl.textContent = 'INITIALIZING WASM AUDIO...';

      const Ctx = window.AudioContext || window.webkitAudioContext;
      audioCtx = new Ctx({ latencyHint: 'interactive' });
      state.sr = audioCtx.sampleRate;
      if (audioCtx.state === 'suspended') await audioCtx.resume();

      const [wasmBytes] = await Promise.all([
        wasmBytesPromise,
        audioCtx.audioWorklet.addModule('worklet.js'),
      ]);

      workletNode = new AudioWorkletNode(audioCtx, 'room-dsp-processor', {
        numberOfInputs: 0,
        numberOfOutputs: 1,
        outputChannelCount: [2],
        processorOptions: { wasmBytes: wasmBytes.slice(0) },
      });
      workletNode.connect(audioCtx.destination);
      workletNode.port.onmessage = (ev) => {
        const m = ev.data;
        if (m.type === 'ready') {
          state.sr = m.sampleRate;
          state.pdc = m.pdc;
          state.audioStarted = true;
          syncParamsToWorklet();
          statusEl.textContent = 'WASM ENGINE LIVE';
        } else if (m.type === 'telemetry') {
          state.meterL = Math.max(m.peakL, state.meterL * 0.82);
          state.meterR = Math.max(m.peakR, state.meterR * 0.82);
          state.voices = m.voices;
          state.cbUs = m.cbUs;
          if (m.scope) state.scope = m.scope;
        } else if (m.type === 'error') {
          statusEl.textContent = `WASM ERROR: ${m.message}`;
        }
      };

      syncParamsToWorklet();

      // Decode & upload all 8 Tommy Wiseau samples into WASM linear memory
      const bufs = await Promise.all(rawSamplePromises);
      let loaded = 0;
      await Promise.all(bufs.map(async (ab, idx) => {
        try {
          if (ab) {
            const decoded = await audioCtx.decodeAudioData(ab.slice(0));
            const mono = extractNormalizedMono(decoded);
            padWavePeaks[idx] = computePeaks(mono);
            padSourceKind[idx] = 'MP3';
            workletNode.port.postMessage(
              { type: 'load-slot', slotIndex: idx, pcm: mono, sampleRate: decoded.sampleRate },
              [mono.buffer]
            );
            loaded++;
            drawPadWaveform(idx);
            updatePadBadge(idx, 'MP3', false);
            return;
          }
        } catch (_err) {
          // fall through to formant synth fallback
        }
        const syn = synthesizeFallback(idx, state.sr);
        padWavePeaks[idx] = computePeaks(syn);
        padSourceKind[idx] = 'SYN';
        workletNode.port.postMessage(
          { type: 'load-slot', slotIndex: idx, pcm: syn, sampleRate: state.sr },
          [syn.buffer]
        );
        drawPadWaveform(idx);
        updatePadBadge(idx, 'SYN', true);
      }));

      statusEl.textContent = `WASM LIVE (${loaded}/8 CLIPS READY)`;
    })();

    await audioBootPromise;
  }

  function syncParamsToWorklet() {
    state.params.freeze = state.freezeKey || state.freezeBtn;
    if (workletNode) {
      workletNode.port.postMessage({ type: 'params', params: { ...state.params } });
    }
    updateUiControls();
    scheduleUrlSync();
  }

  async function triggerPad(idx) {
    if (idx < 0 || idx >= 8) return;
    flashPad(idx);
    await ensureAudio();
    if (workletNode) {
      workletNode.port.postMessage({ type: 'trigger', padIndex: idx, velocity: 1.0 });
    }
  }

  function stopVoices() {
    if (workletNode) workletNode.port.postMessage({ type: 'stop' });
  }

  function applyXyToParams() {
    const p = state.params;
    p.pitchRatio = normToPitch(state.xyPitchNorm);
    const d = clamp(state.xyDramaNorm, 0, 1);
    p.drive = d * 0.92;
    p.vhsBias = d * 0.22;
    p.filterEnabled = d > 0.06;
    p.cutoffHz = 9000.0 * Math.pow(480.0 / 9000.0, d);
    p.resonanceQ = 0.9 + 5.0 * d;
    p.envDepthHz = 3600.0 * d;
    p.echoMix = d * 0.65;
    p.echoFeedback = 0.20 + 0.52 * d;
    p.wobbleDepthSec = d * 0.0028;
    p.freezeLenSec = 0.040 + 0.130 * (1.0 - state.xyPitchNorm);
    state.activePreset = -1;
    syncParamsToWorklet();
  }

  function applyPreset(id) {
    state.activePreset = id;
    const p = state.params;
    p.bypass = false;
    p.wetMix = 1.0;
    if (id === 0) {
      state.xyPitchNorm = 0.5;
      state.xyDramaNorm = 0.0;
      p.pitchRatio = 1.0;
      p.filterEnabled = false;
      p.filterMode = 0;
      p.cutoffHz = 12000;
      p.resonanceQ = 0.71;
      p.envDepthHz = 0;
      p.drive = 0;
      p.vhsBias = 0;
      p.echoMix = 0;
      p.echoTimeSec = 0.22;
      p.echoFeedback = 0.35;
      p.wobbleDepthSec = 0;
    } else if (id === 1) {
      state.xyPitchNorm = 0.5;
      state.xyDramaNorm = 0.42;
      p.pitchRatio = 1.0;
      p.filterEnabled = true;
      p.filterMode = 0;
      p.cutoffHz = 3800;
      p.resonanceQ = 1.8;
      p.envDepthHz = 1800;
      p.drive = 0.42;
      p.vhsBias = 0.12;
      p.echoMix = 0.38;
      p.echoTimeSec = 0.24;
      p.echoFeedback = 0.48;
      p.wobbleDepthSec = 0.0016;
    } else if (id === 2) {
      state.xyPitchNorm = pitchToNorm(0.56);
      state.xyDramaNorm = 0.85;
      p.pitchRatio = 0.56;
      p.filterEnabled = true;
      p.filterMode = 0;
      p.cutoffHz = 950;
      p.resonanceQ = 4.6;
      p.envDepthHz = 2800;
      p.drive = 0.85;
      p.vhsBias = 0.24;
      p.echoMix = 0.58;
      p.echoTimeSec = 0.31;
      p.echoFeedback = 0.62;
      p.wobbleDepthSec = 0.0028;
    } else {
      state.xyPitchNorm = pitchToNorm(1.48);
      state.xyDramaNorm = 0.65;
      p.pitchRatio = 1.48;
      p.filterEnabled = true;
      p.filterMode = 1;
      p.cutoffHz = 1650;
      p.resonanceQ = 3.8;
      p.envDepthHz = 2200;
      p.drive = 0.62;
      p.vhsBias = 0.10;
      p.echoMix = 0.50;
      p.echoTimeSec = 0.11;
      p.echoFeedback = 0.58;
      p.wobbleDepthSec = 0.0032;
    }
    p.freezeLenSec = 0.040 + 0.130 * (1.0 - state.xyPitchNorm);
    state.trail.forEach((pt) => { pt.x = state.xyPitchNorm; pt.y = state.xyDramaNorm; });
    syncParamsToWorklet();
  }

  function cycleFilterMode() {
    const p = state.params;
    if (!p.filterEnabled) {
      p.filterEnabled = true;
      p.filterMode = 0;
    } else if (p.filterMode < 2) {
      p.filterMode += 1;
    } else {
      p.filterEnabled = false;
    }
    syncParamsToWorklet();
  }

  // ---- Shareable URL hash state ----
  let urlTimer = null;
  function scheduleUrlSync() {
    if (urlTimer) clearTimeout(urlTimer);
    urlTimer = setTimeout(() => {
      const p = state.params;
      const q = new URLSearchParams({
        pitch: p.pitchRatio.toFixed(2),
        drive: p.drive.toFixed(2),
        bias: p.vhsBias.toFixed(2),
        fc: Math.round(p.cutoffHz).toString(),
        q: p.resonanceQ.toFixed(2),
        fm: p.filterEnabled ? String(p.filterMode) : 'off',
        echo: p.echoMix.toFixed(2),
        wob: (p.wobbleDepthSec * 1000).toFixed(2),
      });
      history.replaceState(null, '', `#${q.toString()}`);
    }, 250);
  }

  function loadFromUrlHash() {
    if (!location.hash || location.hash.length < 2) return;
    const q = new URLSearchParams(location.hash.slice(1));
    const p = state.params;
    if (q.has('pitch')) {
      p.pitchRatio = clamp(parseFloat(q.get('pitch')) || 1.0, 0.25, 2.5);
      state.xyPitchNorm = pitchToNorm(p.pitchRatio);
    }
    if (q.has('drive')) {
      p.drive = clamp(parseFloat(q.get('drive')) || 0, 0, 1);
      state.xyDramaNorm = p.drive;
    }
    if (q.has('bias')) p.vhsBias = clamp(parseFloat(q.get('bias')) || 0, 0, 0.35);
    if (q.has('fc')) p.cutoffHz = clamp(parseFloat(q.get('fc')) || 3800, 60, 16000);
    if (q.has('q')) p.resonanceQ = clamp(parseFloat(q.get('q')) || 1.8, 0.5, 10.0);
    if (q.has('fm')) {
      const fm = q.get('fm');
      if (fm === 'off') p.filterEnabled = false;
      else { p.filterEnabled = true; p.filterMode = clamp(parseInt(fm, 10) || 0, 0, 2); }
    }
    if (q.has('echo')) p.echoMix = clamp(parseFloat(q.get('echo')) || 0, 0, 1);
    if (q.has('wob')) p.wobbleDepthSec = clamp((parseFloat(q.get('wob')) || 0) / 1000, 0, 0.004);
    state.activePreset = -1;
  }

  // ---- Build DOM ----
  const padGrid = document.getElementById('pad-grid');
  const padEls = [];
  const padCanvases = [];

  PADS.forEach((pad, idx) => {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'pad';
    btn.innerHTML = `
      <div class="pad-top">
        <span class="pad-key">[${idx + 1}]</span>
        <span class="pad-src" id="pad-src-${idx}">MP3</span>
      </div>
      <div class="pad-title">${pad.label}</div>
      <div class="pad-sub">${pad.sub}</div>
      <canvas class="pad-wave" width="140" height="46"></canvas>
    `;
    btn.addEventListener('pointerdown', (e) => {
      e.preventDefault();
      triggerPad(idx);
    });

    // Drag & drop custom WAV/MP3 onto any pad
    btn.addEventListener('dragover', (e) => {
      e.preventDefault();
      btn.classList.add('is-drop');
    });
    btn.addEventListener('dragleave', () => btn.classList.remove('is-drop'));
    btn.addEventListener('drop', async (e) => {
      e.preventDefault();
      btn.classList.remove('is-drop');
      const file = e.dataTransfer?.files?.[0];
      if (!file) return;
      await ensureAudio();
      try {
        const ab = await file.arrayBuffer();
        const decoded = await audioCtx.decodeAudioData(ab);
        const mono = extractNormalizedMono(decoded);
        padWavePeaks[idx] = computePeaks(mono);
        workletNode.port.postMessage(
          { type: 'load-slot', slotIndex: idx, pcm: mono, sampleRate: decoded.sampleRate },
          [mono.buffer]
        );
        btn.querySelector('.pad-title').textContent = file.name.replace(/\.[^.]+$/, '').toUpperCase().slice(0, 16);
        btn.querySelector('.pad-sub').textContent = 'CUSTOM DROP';
        updatePadBadge(idx, 'USR', false);
        drawPadWaveform(idx);
        triggerPad(idx);
      } catch (_err) {
        document.getElementById('audio-status').textContent = 'COULD NOT DECODE DROPPED FILE';
      }
    });

    padGrid.appendChild(btn);
    padEls.push(btn);
    padCanvases.push(btn.querySelector('canvas'));
  });

  function updatePadBadge(idx, text, isSynth) {
    const el = document.getElementById(`pad-src-${idx}`);
    if (!el) return;
    el.textContent = text;
    el.classList.toggle('is-synth', isSynth);
  }

  function flashPad(idx) {
    const el = padEls[idx];
    if (!el) return;
    el.classList.add('is-hit');
    drawPadWaveform(idx, true);
    if (padHitTimers[idx]) clearTimeout(padHitTimers[idx]);
    padHitTimers[idx] = setTimeout(() => {
      el.classList.remove('is-hit');
      drawPadWaveform(idx, false);
    }, 340);
  }

  function drawPadWaveform(idx, hot = false) {
    const canvas = padCanvases[idx];
    if (!canvas) return;
    const ctx = canvas.getContext('2d');
    const w = canvas.width;
    const h = canvas.height;
    ctx.fillStyle = '#0c0e15';
    ctx.fillRect(0, 0, w, h);

    const peaks = padWavePeaks[idx];
    const mid = h * 0.5;
    const step = w / peaks.length;
    ctx.strokeStyle = hot ? '#f4a261' : '#e63946';
    ctx.lineWidth = 1.4;
    ctx.beginPath();
    for (let i = 0; i < peaks.length; i++) {
      const x = i * step + 1;
      const amp = Math.max(1.5, peaks[i] * (h * 0.44));
      ctx.moveTo(x, mid - amp);
      ctx.lineTo(x, mid + amp);
    }
    ctx.stroke();
  }

  // Draw synthetic placeholder waveforms immediately before audio unlock
  PADS.forEach((_, idx) => {
    const peaks = padWavePeaks[idx];
    for (let i = 0; i < peaks.length; i++) {
      const u = i / peaks.length;
      peaks[i] = Math.sin(Math.PI * u) * (0.35 + 0.55 * Math.abs(Math.sin(u * (9 + idx * 1.7))));
    }
    drawPadWaveform(idx);
  });

  // ---- Build Sliders ----
  const sliderGrid = document.getElementById('slider-grid');
  const sliderRefs = {};

  SLIDERS.forEach((spec) => {
    const wrap = document.createElement('div');
    wrap.className = 'slider-item';
    wrap.innerHTML = `
      <div class="slider-name">${spec.name}</div>
      <div class="slider-track">
        <div class="slider-fill" style="background:${spec.accent}"></div>
      </div>
      <div class="slider-val"></div>
    `;
    const track = wrap.querySelector('.slider-track');
    const fill = wrap.querySelector('.slider-fill');
    const valEl = wrap.querySelector('.slider-val');

    const updateFromClientX = (clientX) => {
      const rect = track.getBoundingClientRect();
      const v = clamp((clientX - rect.left) / rect.width, 0, 1);
      const p = state.params;
      switch (spec.id) {
        case 'drive':  p.drive = v; state.xyDramaNorm = v; break;
        case 'bias':   p.vhsBias = v * 0.35; break;
        case 'cutoff': p.cutoffHz = normToCutoff(v); p.filterEnabled = true; break;
        case 'reso':   p.resonanceQ = 0.5 + v * 9.5; p.filterEnabled = true; break;
        case 'echo':   p.echoMix = v; break;
        case 'wobble': p.wobbleDepthSec = v * 0.004; break;
      }
      state.activePreset = -1;
      syncParamsToWorklet();
    };

    track.addEventListener('pointerdown', (e) => {
      e.preventDefault();
      track.setPointerCapture(e.pointerId);
      ensureAudio();
      updateFromClientX(e.clientX);
    });
    track.addEventListener('pointermove', (e) => {
      if (track.hasPointerCapture(e.pointerId)) updateFromClientX(e.clientX);
    });

    sliderGrid.appendChild(wrap);
    sliderRefs[spec.id] = { fill, valEl };
  });

  // ---- Buttons ----
  const btnFreeze = document.getElementById('btn-freeze');
  const btnBypass = document.getElementById('btn-bypass');
  const btnStop = document.getElementById('btn-stop');
  const btnFilter = document.getElementById('btn-filter');
  const presetBtns = Array.from(document.querySelectorAll('.preset-btn'));
  const helpModal = document.getElementById('help-modal');

  btnFreeze.addEventListener('pointerdown', (e) => {
    e.preventDefault();
    btnFreeze.setPointerCapture(e.pointerId);
    ensureAudio();
    state.freezeBtn = true;
    syncParamsToWorklet();
  });
  const endFreezeBtn = () => {
    if (!state.freezeBtn) return;
    state.freezeBtn = false;
    syncParamsToWorklet();
  };
  btnFreeze.addEventListener('pointerup', endFreezeBtn);
  btnFreeze.addEventListener('pointercancel', endFreezeBtn);

  btnBypass.addEventListener('click', () => {
    ensureAudio();
    state.params.bypass = !state.params.bypass;
    syncParamsToWorklet();
  });
  btnStop.addEventListener('click', () => stopVoices());
  btnFilter.addEventListener('click', () => {
    ensureAudio();
    cycleFilterMode();
  });
  presetBtns.forEach((b) => {
    b.addEventListener('click', () => {
      ensureAudio();
      applyPreset(parseInt(b.dataset.preset, 10));
    });
  });

  document.getElementById('btn-help').addEventListener('click', () => {
    helpModal.hidden = !helpModal.hidden;
  });
  document.getElementById('btn-close-help').addEventListener('click', () => {
    helpModal.hidden = true;
  });
  helpModal.addEventListener('click', (e) => {
    if (e.target === helpModal) helpModal.hidden = true;
  });

  // ---- XY Pad ----
  const xyCanvas = document.getElementById('xy-canvas');
  const xyCtx = xyCanvas.getContext('2d');
  const scopeCanvas = document.getElementById('scope-canvas');
  const scopeCtx = scopeCanvas.getContext('2d');

  function updateXyFromPointer(e) {
    const rect = xyCanvas.getBoundingClientRect();
    state.xyPitchNorm = clamp((e.clientX - rect.left) / rect.width, 0, 1);
    state.xyDramaNorm = clamp(1.0 - (e.clientY - rect.top) / rect.height, 0, 1);
    applyXyToParams();
  }

  xyCanvas.addEventListener('pointerdown', (e) => {
    e.preventDefault();
    ensureAudio();
    if (e.button === 2) {
      state.xyPitchNorm = 0.5;
      applyXyToParams();
      return;
    }
    xyCanvas.setPointerCapture(e.pointerId);
    updateXyFromPointer(e);
  });
  xyCanvas.addEventListener('pointermove', (e) => {
    if (xyCanvas.hasPointerCapture(e.pointerId)) updateXyFromPointer(e);
  });
  xyCanvas.addEventListener('contextmenu', (e) => {
    e.preventDefault();
    state.xyPitchNorm = 0.5;
    applyXyToParams();
  });
  xyCanvas.addEventListener('dblclick', () => {
    state.xyPitchNorm = 0.5;
    applyXyToParams();
  });

  // ---- Keyboard shortcuts ----
  window.addEventListener('keydown', (e) => {
    if (e.metaKey || e.ctrlKey || e.altKey) return;
    if (e.key === 'Escape') {
      helpModal.hidden = true;
      return;
    }
    if (e.key === '?' || (e.key === '/' && e.shiftKey)) {
      helpModal.hidden = !helpModal.hidden;
      return;
    }
    if (e.repeat) return;

    if (e.key >= '1' && e.key <= '8') {
      triggerPad(parseInt(e.key, 10) - 1);
    } else if (e.code === 'Space') {
      e.preventDefault();
      ensureAudio();
      state.freezeKey = true;
      syncParamsToWorklet();
    } else if (e.key === 'b' || e.key === 'B') {
      ensureAudio();
      state.params.bypass = !state.params.bypass;
      syncParamsToWorklet();
    } else if (e.key === 'r' || e.key === 'R') {
      stopVoices();
    } else if (e.key === '0') {
      state.xyPitchNorm = 0.5;
      state.params.pitchRatio = 1.0;
      syncParamsToWorklet();
    } else if (e.key === 'f' || e.key === 'F') {
      ensureAudio();
      cycleFilterMode();
    } else if (e.key === 'q' || e.key === 'Q') {
      ensureAudio();
      applyPreset(0);
    } else if (e.key === 'w' || e.key === 'W') {
      ensureAudio();
      applyPreset(1);
    } else if (e.key === 'e' || e.key === 'E') {
      ensureAudio();
      applyPreset(2);
    } else if (e.key === 't' || e.key === 'T') {
      ensureAudio();
      applyPreset(3);
    }
  });

  window.addEventListener('keyup', (e) => {
    if (e.code === 'Space') {
      state.freezeKey = false;
      syncParamsToWorklet();
    }
  });

  // ---- UI Sync & Render Loop ----
  function updateUiControls() {
    const p = state.params;

    btnFreeze.classList.toggle('is-active', p.freeze);
    document.getElementById('freeze-ms').textContent = Math.round(p.freezeLenSec * 1000);

    btnBypass.classList.toggle('is-amber', p.bypass);
    btnBypass.textContent = p.bypass ? '[B] BYPASSED (PDC ON)' : '[B] BYPASS (10MS XFADE)';

    const modeNames = ['LOWPASS', 'BANDPASS', 'HIGHPASS'];
    btnFilter.classList.toggle('is-cyan', p.filterEnabled);
    btnFilter.textContent = p.filterEnabled
      ? `[F] ZDF-SVF: ${modeNames[p.filterMode] || 'LOWPASS'}`
      : '[F] ZDF-SVF: OFF';

    presetBtns.forEach((b) => {
      b.classList.toggle('is-active', parseInt(b.dataset.preset, 10) === state.activePreset);
    });

    const g = 1.0 + 7.0 * p.drive;
    document.getElementById('xy-readout').textContent =
      `PITCH ${p.pitchRatio.toFixed(2)}X | DRIVE G=${g.toFixed(1)} | CUTOFF ${Math.round(p.cutoffHz)} HZ`;

    const setS = (id, norm, label) => {
      const ref = sliderRefs[id];
      ref.fill.style.width = `calc(${(clamp(norm, 0, 1) * 100).toFixed(1)}% - 4px)`;
      ref.valEl.textContent = label;
    };
    setS('drive',  p.drive, `G=${g.toFixed(1)} (${Math.round(p.drive * 100)}%)`);
    setS('bias',   p.vhsBias / 0.35, `${Math.round((p.vhsBias / 0.35) * 100)}% ASYM`);
    setS('cutoff', cutoffToNorm(p.cutoffHz), `${Math.round(p.cutoffHz)} HZ`);
    setS('reso',   (p.resonanceQ - 0.5) / 9.5, `Q = ${p.resonanceQ.toFixed(2)}`);
    setS('echo',   p.echoMix, `${Math.round(p.echoMix * 100)}% (${Math.round(p.echoTimeSec * 1000)}MS)`);
    setS('wobble', p.wobbleDepthSec / 0.004, `${(p.wobbleDepthSec * 1000).toFixed(2)} MS`);
  }

  function renderXy() {
    const w = xyCanvas.width;
    const h = xyCanvas.height;
    xyCtx.fillStyle = '#0c0e15';
    xyCtx.fillRect(0, 0, w, h);

    // Grid
    xyCtx.strokeStyle = '#222838';
    xyCtx.lineWidth = 1;
    xyCtx.beginPath();
    for (let i = 1; i < 4; i++) {
      const gx = (w * i) / 4;
      const gy = (h * i) / 4;
      xyCtx.moveTo(gx, 0); xyCtx.lineTo(gx, h);
      xyCtx.moveTo(0, gy); xyCtx.lineTo(w, gy);
    }
    xyCtx.stroke();

    // 1.0x pitch centerline
    xyCtx.strokeStyle = 'rgba(244, 162, 97, 0.35)';
    xyCtx.beginPath();
    xyCtx.moveTo(w * 0.5, 0);
    xyCtx.lineTo(w * 0.5, h);
    xyCtx.stroke();

    // Corner labels
    xyCtx.font = '700 11px ui-monospace, monospace';
    xyCtx.fillStyle = '#e63946';
    xyCtx.fillText('MAX DRAMA (VHS + ECHO)', 10, 18);
    xyCtx.fillStyle = '#8e98b2';
    xyCtx.fillText('0.25X DEMON', 10, h - 10);
    xyCtx.fillText('2.5X CHIPMUNK', w - 102, h - 10);

    // Trail
    state.trail.shift();
    state.trail.push({ x: state.xyPitchNorm, y: state.xyDramaNorm });
    for (let i = 0; i < state.trail.length; i++) {
      const pt = state.trail[i];
      const alpha = (i + 1) / state.trail.length;
      xyCtx.fillStyle = `rgba(230, 57, 70, ${(alpha * 0.55).toFixed(2)})`;
      xyCtx.fillRect(pt.x * w - 3, (1 - pt.y) * h - 3, 6, 6);
    }

    // Active reticle
    const rx = state.xyPitchNorm * w;
    const ry = (1 - state.xyDramaNorm) * h;
    xyCtx.strokeStyle = 'rgba(244, 162, 97, 0.55)';
    xyCtx.beginPath();
    xyCtx.moveTo(0, ry); xyCtx.lineTo(w, ry);
    xyCtx.moveTo(rx, 0); xyCtx.lineTo(rx, h);
    xyCtx.stroke();

    xyCtx.fillStyle = '#e63946';
    xyCtx.fillRect(rx - 8, ry - 8, 16, 16);
    xyCtx.strokeStyle = '#f4a261';
    xyCtx.lineWidth = 2;
    xyCtx.strokeRect(rx - 9, ry - 9, 18, 18);
  }

  function renderScope() {
    const w = scopeCanvas.width;
    const h = scopeCanvas.height;
    scopeCtx.fillStyle = '#0a0e14';
    scopeCtx.fillRect(0, 0, w, h);

    // Subtle CRT scanlines
    scopeCtx.strokeStyle = 'rgba(28, 40, 58, 0.55)';
    scopeCtx.lineWidth = 1;
    scopeCtx.beginPath();
    for (let y = 8; y < h; y += 8) {
      scopeCtx.moveTo(0, y);
      scopeCtx.lineTo(w, y);
    }
    scopeCtx.stroke();

    const mid = h * 0.5;
    scopeCtx.strokeStyle = 'rgba(56, 86, 118, 0.7)';
    scopeCtx.beginPath();
    scopeCtx.moveTo(0, mid);
    scopeCtx.lineTo(w, mid);
    scopeCtx.stroke();

    // Waveform
    const buf = state.scope;
    scopeCtx.strokeStyle = '#38bdf8';
    scopeCtx.lineWidth = 1.6;
    scopeCtx.beginPath();
    for (let i = 0; i < buf.length; i++) {
      const x = (i / (buf.length - 1)) * w;
      const y = mid - clamp(buf[i], -1.2, 1.2) * (h * 0.42);
      if (i === 0) scopeCtx.moveTo(x, y);
      else scopeCtx.lineTo(x, y);
    }
    scopeCtx.stroke();
  }

  const meterLEl = document.getElementById('meter-l');
  const meterREl = document.getElementById('meter-r');
  const telemTextEl = document.getElementById('telem-text');
  const voiceCountEl = document.getElementById('voice-count');

  function setMeter(el, lvl) {
    const pct = clamp(lvl, 0, 1) * 100;
    el.style.width = `${pct.toFixed(1)}%`;
    el.style.background = lvl > 0.92 ? '#e63946' : (lvl > 0.65 ? '#f4a261' : '#34d399');
  }

  function tick() {
    state.meterL *= 0.92;
    state.meterR *= 0.92;
    setMeter(meterLEl, state.meterL);
    setMeter(meterREl, state.meterR);

    if (state.audioStarted) {
      const budgetUs = (128 / state.sr) * 1e6;
      const cbPart = state.cbUs > 0 ? `RT ${Math.round(state.cbUs)}/${Math.round(budgetUs)}US` : `QUANTUM 128`;
      telemTextEl.textContent = `${(state.sr / 1000).toFixed(1)} KHZ | PDC ${state.pdc} | 8X ADAA1 | ${cbPart}`;
    }
    voiceCountEl.textContent = `VOICES: ${state.voices}/4`;

    renderXy();
    renderScope();
    requestAnimationFrame(tick);
  }

  // Kick off prefetch status & UI
  Promise.all(rawSamplePromises).then((bufs) => {
    const okCount = bufs.filter(Boolean).length;
    if (!state.audioStarted) {
      document.getElementById('audio-status').textContent =
        okCount === 8 ? '8/8 CLIPS CACHED - CLICK ANY PAD' : `${okCount}/8 CLIPS + SYNTH FALLBACK`;
    }
  });

  loadFromUrlHash();
  updateUiControls();
  requestAnimationFrame(tick);
})();
