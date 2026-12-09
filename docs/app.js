(() => {
  'use strict';

  const BANKS = {
    room: {
      id: 'room',
      title: 'THE ROOM DSP',
      subtitle: 'TOMMY WISEAU REAL-TIME C++20 WASM SAMPLER + FX ENGINE',
      freezeLabel: 'TEAR ME APART',
      accent: '#e63946',
      pads: [
        { label: 'OH HI MARK',       sub: 'ROOFTOP ENTRANCE', file: 'samples/01_oh_hi_mark.mp3' },
        { label: 'I DID NAAAHT',     sub: "IT'S BULLSHIT!",   file: 'samples/02_i_did_naaaht.mp3' },
        { label: 'TEARING ME APART', sub: 'LISA!!',           file: 'samples/03_tearing_me_apart.mp3' },
        { label: 'WHAT A STORY',     sub: 'HA HA HA MARK',    file: 'samples/04_what_a_story.mp3' },
        { label: 'CHEEP CHEEP',      sub: 'LITTLE CHICKEN',   file: 'samples/05_cheep_cheep.mp3' },
        { label: 'SEX LIFE?',        sub: 'COFFEE SHOP',      file: 'samples/06_sex_life.mp3' },
        { label: 'OH HI DOGGY',      sub: 'FAV CUSTOMER',     file: 'samples/07_hi_doggy.mp3' },
        { label: 'FED UP!',          sub: 'EVERYBODY BETRAY', file: 'samples/08_fed_up.mp3' },
      ],
    },
    arnold: {
      id: 'arnold',
      title: 'CHOPPA DSP',
      subtitle: 'ARNOLD SCHWARZENEGGER REAL-TIME C++20 WASM SAMPLER + FX ENGINE',
      freezeLabel: 'GET TO DA CHOPPA',
      accent: '#f97316',
      pads: [
        { label: 'TO DA CHOPPA',    sub: 'PREDATOR (1987)',   file: 'samples/arnold/01_choppa.mp3' },
        { label: "I'LL BE BACK",    sub: 'THE TERMINATOR',    file: 'samples/arnold/02_ill_be_back.mp3' },
        { label: 'COOKIE DOWN!',    sub: 'NOW!!',             file: 'samples/arnold/03_cookie_down.mp3' },
        { label: 'NOT A TUMOR!',    sub: 'KINDERGARTEN COP',  file: 'samples/arnold/04_not_a_tumor.mp3' },
        { label: 'YOUR DADDY?',     sub: 'WHAT DOES HE DO',   file: 'samples/arnold/05_who_is_daddy.mp3' },
        { label: 'HASTA LA VISTA',  sub: 'BABY (T2)',         file: 'samples/arnold/06_hasta_la_vista.mp3' },
        { label: 'COME WITH ME',    sub: 'IF U WANT TO LIVE', file: 'samples/arnold/07_come_with_me.mp3' },
        { label: 'AAAAUUUUGH!',     sub: 'ARNOLD SCREAMS',    file: 'samples/arnold/08_arnold_scream.mp3' },
      ],
    },
    nathan: {
      id: 'nathan',
      title: 'NATHAN FOR DSP',
      subtitle: "GRADUATED FROM ONE OF CANADA'S TOP DSP SCHOOLS WITH REALLY GOOD GRADES",
      freezeLabel: 'THE PLAN?',
      accent: '#2dd4bf',
      pads: [
        { label: 'GOOD GRADES',      sub: 'TOP BUSINESS SCH', file: 'samples/nathan/01_good_grades.mp3' },
        { label: 'OH, OKAY',         sub: 'DEADPAN LOOP',     file: 'samples/nathan/02_oh_okay.mp3' },
        { label: 'DOOR CITY',        sub: 'OVER HERE',        file: 'samples/nathan/03_door_city.mp3' },
        { label: 'I LOVE YOU',       sub: 'AGAIN...',         file: 'samples/nathan/04_i_love_you.mp3' },
        { label: 'WIZARD OF LONELY', sub: 'NATHAN FOR YOU',   file: 'samples/nathan/05_wizard.mp3' },
        { label: 'MOTHER EFFIN BEER',sub: 'MAN ZONE',         file: 'samples/nathan/06_mother_effin_beer.mp3' },
        { label: 'THE PLAN?',        sub: 'PRICE MATCH',      file: 'samples/nathan/07_the_plan.mp3' },
        { label: 'OH, OKAY #2',      sub: 'MORE AWKWARD',     file: 'samples/nathan/08_oh_okay_montage.mp3' },
      ],
    },
  };
  const BANK_ORDER = ['room', 'arnold', 'nathan'];

  const SLIDERS = [
    { id: 'drive',    name: 'DRIVE (ADAA1)', accent: '#e63946' },
    { id: 'bias',     name: 'VHS BIAS',      accent: '#f4a261' },
    { id: 'cutoff',   name: 'SVF CUTOFF',    accent: '#38bdf8' },
    { id: 'reso',     name: 'SVF RESO (Q)',  accent: '#38bdf8' },
    { id: 'echo',     name: 'ECHO MIX',      accent: '#34d399' },
    { id: 'echoTime', name: 'ECHO TIME',     accent: '#34d399' },
    { id: 'echoFb',   name: 'ECHO FDBK',     accent: '#34d399' },
    { id: 'wobble',   name: 'WOBBLE',        accent: '#f4a261' },
  ];

  const state = {
    bankId: 'room',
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
      echoPingPong: false,
      wobbleDepthSec: 0.0016,
      wetMix: 1.0,
      bypass: false,
      pitchRatio: 1.0,
      freeze: false,
      freezeLenSec: 0.105,
      reverse: false,
    },
    xyPitchNorm: 0.5,
    xyDramaNorm: 0.42,
    activePreset: 1,
    freezeKey: false,
    freezeBtn: false,
    scopeMode: 'scope', // 'scope' | 'fft'
    trail: Array.from({ length: 24 }, () => ({ x: 0.5, y: 0.42 })),
    scope: new Float32Array(256),
    fftSmooth: new Float32Array(48),
    meterL: 0,
    meterR: 0,
    voices: 0,
    playSlot: -1,
    playPos: 0,
    loopStart: 0,
    loopEnd: 0,
    playFreezing: false,
    pdc: 39,
    sr: 48000,
    audioStarted: false,
    recording: false,
    recStartMs: 0,
    recChunksL: [],
    recChunksR: [],
    recSr: 48000,
  };

  let audioCtx = null;
  let workletNode = null;
  let audioBootPromise = null;

  const ASSET_VER = '3';
  const wasmBytesPromise = fetch(`room_dsp.wasm?v=${ASSET_VER}`).then((r) => {
    if (!r.ok) throw new Error(`Failed to fetch room_dsp.wasm (${r.status})`);
    return r.arrayBuffer();
  });

  // Per-bank cache: raw ArrayBuffer promises + decoded { pcm, sampleRate, peaks, kind }
  const bankCache = {};
  for (const id of BANK_ORDER) {
    bankCache[id] = {
      rawPromises: null,
      decodePromises: new Array(8).fill(null),
      decoded: new Array(8).fill(null),
      loadedCount: 0,
    };
  }

  function ensureBankFetched(bankId) {
    const cache = bankCache[bankId];
    if (!cache.rawPromises) {
      cache.rawPromises = BANKS[bankId].pads.map((p) =>
        fetch(p.file)
          .then((r) => (r.ok ? r.arrayBuffer() : null))
          .catch(() => null)
      );
    }
    return cache.rawPromises;
  }

  function prefetchOtherBanks(currentBankId) {
    for (const id of BANK_ORDER) {
      if (id !== currentBankId) ensureBankFetched(id);
    }
  }

  const padWavePeaks = Array.from({ length: 8 }, () => new Float32Array(56));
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

  // ---- Stereo PCM16 WAV encoder ----
  function encodeWavStereo(chunksL, chunksR, sr) {
    let totalFrames = 0;
    for (const c of chunksL) totalFrames += c.length;
    const dataBytes = totalFrames * 4; // 2 ch * 2 bytes
    const buf = new ArrayBuffer(44 + dataBytes);
    const view = new DataView(buf);
    const writeStr = (off, s) => {
      for (let i = 0; i < s.length; i++) view.setUint8(off + i, s.charCodeAt(i));
    };
    writeStr(0, 'RIFF');
    view.setUint32(4, 36 + dataBytes, true);
    writeStr(8, 'WAVE');
    writeStr(12, 'fmt ');
    view.setUint32(16, 16, true);
    view.setUint16(20, 1, true); // PCM
    view.setUint16(22, 2, true); // stereo
    view.setUint32(24, Math.round(sr), true);
    view.setUint32(28, Math.round(sr) * 4, true);
    view.setUint16(32, 4, true);
    view.setUint16(34, 16, true);
    writeStr(36, 'data');
    view.setUint32(40, dataBytes, true);

    let off = 44;
    for (let k = 0; k < chunksL.length; k++) {
      const L = chunksL[k];
      const R = chunksR[k];
      for (let i = 0; i < L.length; i++) {
        const sL = Math.max(-1, Math.min(1, L[i]));
        const sR = Math.max(-1, Math.min(1, R[i]));
        view.setInt16(off, sL < 0 ? sL * 0x8000 : sL * 0x7fff, true);
        view.setInt16(off + 2, sR < 0 ? sR * 0x8000 : sR * 0x7fff, true);
        off += 4;
      }
    }
    return new Blob([buf], { type: 'audio/wav' });
  }

  function finishWavDownload() {
    if (state.recChunksL.length === 0) return;
    const blob = encodeWavStereo(state.recChunksL, state.recChunksR, state.recSr);
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = `room-dsp-${state.bankId}-remix.wav`;
    document.body.appendChild(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 4000);
    state.recChunksL = [];
    state.recChunksR = [];
    document.getElementById('audio-status').textContent = 'SAVED STEREO WAV REMIX';
  }

  // ---- Priority-slot decoding & uploading into WASM (deduplicated) ----
  async function decodeAndUploadSlot(bankId, idx) {
    const cache = bankCache[bankId];
    const rawPromises = ensureBankFetched(bankId);

    if (!cache.decoded[idx]) {
      if (state.bankId === bankId) updatePadBadge(idx, 'LOAD', false, true);
      if (!cache.decodePromises[idx]) {
        cache.decodePromises[idx] = (async () => {
          try {
            const ab = await rawPromises[idx];
            if (ab && audioCtx) {
              const decoded = await audioCtx.decodeAudioData(ab.slice(0));
              const mono = extractNormalizedMono(decoded);
              cache.decoded[idx] = {
                pcm: mono,
                sampleRate: decoded.sampleRate,
                peaks: computePeaks(mono),
                kind: 'MP3',
              };
            }
          } catch (_err) {
            // fall through to synth fallback
          }
          if (!cache.decoded[idx]) {
            const syn = synthesizeFallback(idx, state.sr);
            cache.decoded[idx] = {
              pcm: syn,
              sampleRate: state.sr,
              peaks: computePeaks(syn),
              kind: 'SYN',
            };
          }
          return cache.decoded[idx];
        })();
      }
      await cache.decodePromises[idx];
    }

    const entry = cache.decoded[idx];
    if (state.bankId === bankId && workletNode) {
      // Copy buffer so bank cache retains PCM for instant bank re-switching
      const copy = new Float32Array(entry.pcm);
      workletNode.port.postMessage(
        { type: 'load-slot', slotIndex: idx, pcm: copy, sampleRate: entry.sampleRate },
        [copy.buffer]
      );
      padWavePeaks[idx] = entry.peaks;
      updatePadBadge(idx, entry.kind, entry.kind === 'SYN', false);
      drawPadWaveform(idx);
    }
  }

  async function loadBankIntoWorklet(bankId, prioritySlot = -1) {
    const indices = [0, 1, 2, 3, 4, 5, 6, 7];
    if (prioritySlot >= 0 && prioritySlot < 8) {
      await decodeAndUploadSlot(bankId, prioritySlot);
      // Decode remaining 7 concurrently without blocking the first trigger
      const rest = indices.filter((i) => i !== prioritySlot);
      Promise.all(rest.map((i) => decodeAndUploadSlot(bankId, i))).then(() => {
        prefetchOtherBanks(bankId);
        if (state.bankId === bankId) {
          const mp3Count = bankCache[bankId].decoded.filter((d) => d && d.kind === 'MP3').length;
          document.getElementById('audio-status').textContent =
            `WASM LIVE (${BANKS[bankId].id.toUpperCase()} ${mp3Count}/8 READY)`;
        }
      });
    } else {
      await Promise.all(indices.map((i) => decodeAndUploadSlot(bankId, i)));
      prefetchOtherBanks(bankId);
      if (state.bankId === bankId) {
        const mp3Count = bankCache[bankId].decoded.filter((d) => d && d.kind === 'MP3').length;
        document.getElementById('audio-status').textContent =
          `WASM LIVE (${BANKS[bankId].id.toUpperCase()} ${mp3Count}/8 READY)`;
      }
    }
  }

  async function ensureAudio(prioritySlot = -1) {
    if (audioCtx && workletNode) {
      if (audioCtx.state === 'suspended') await audioCtx.resume();
      if (prioritySlot >= 0 && !bankCache[state.bankId].decoded[prioritySlot]) {
        await decodeAndUploadSlot(state.bankId, prioritySlot);
      }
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
        audioCtx.audioWorklet.addModule(`worklet.js?v=${ASSET_VER}`),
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
        } else if (m.type === 'telemetry') {
          state.meterL = Math.max(m.peakL, state.meterL * 0.80);
          state.meterR = Math.max(m.peakR, state.meterR * 0.80);
          state.voices = m.voices;
          state.playSlot = m.playSlot;
          state.playPos = m.playPos;
          state.loopStart = m.loopStart;
          state.loopEnd = m.loopEnd;
          state.playFreezing = m.freezing;
          if (m.scope) {
            state.scope.set(m.scope);
            // Recycle buffer back to AudioWorklet for zero-alloc steady state
            workletNode.port.postMessage({ type: 'recycle-scope', buf: m.scope }, [m.scope.buffer]);
          }
        } else if (m.type === 'rec-chunk') {
          state.recSr = m.sampleRate || state.sr;
          state.recChunksL.push(m.left);
          state.recChunksR.push(m.right);
          if (m.done) finishWavDownload();
        } else if (m.type === 'rec-done') {
          finishWavDownload();
        } else if (m.type === 'error') {
          statusEl.textContent = `WASM ERROR: ${m.message}`;
        }
      };

      syncParamsToWorklet();
      await loadBankIntoWorklet(state.bankId, prioritySlot);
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
    await ensureAudio(idx);
    if (workletNode) {
      workletNode.port.postMessage({ type: 'trigger', padIndex: idx, velocity: 1.0 });
    }
  }

  function stopVoices() {
    if (workletNode) workletNode.port.postMessage({ type: 'stop' });
  }

  async function selectBank(bankId) {
    if (!BANKS[bankId]) return;
    state.bankId = bankId;
    const bank = BANKS[bankId];
    document.body.dataset.bank = bankId;
    document.getElementById('brand-title').textContent = bank.title;
    document.getElementById('brand-sub').textContent = bank.subtitle;
    document.getElementById('freeze-title').textContent = bank.freezeLabel;

    document.querySelectorAll('.bank-tab').forEach((tab) => {
      const active = tab.dataset.bank === bankId;
      tab.classList.toggle('is-active', active);
      tab.setAttribute('aria-selected', active ? 'true' : 'false');
    });

    stopVoices();
    state.playSlot = -1;

    bank.pads.forEach((pad, idx) => {
      const el = padEls[idx];
      if (!el) return;
      el.querySelector('.pad-title').textContent = pad.label;
      el.querySelector('.pad-sub').textContent = pad.sub;
      const cached = bankCache[bankId].decoded[idx];
      if (cached) {
        padWavePeaks[idx] = cached.peaks;
        updatePadBadge(idx, cached.kind, cached.kind === 'SYN', false);
      } else {
        setPlaceholderPeaks(idx, bankId);
        updatePadBadge(idx, audioCtx ? 'LOAD' : 'MP3', false, Boolean(audioCtx));
      }
      drawPadWaveform(idx);
    });

    ensureBankFetched(bankId);
    scheduleUrlSync();

    if (audioCtx && workletNode) {
      document.getElementById('audio-status').textContent = `LOADING ${bank.title}...`;
      await loadBankIntoWorklet(bankId);
    } else {
      document.getElementById('audio-status').textContent = `${bank.title} READY - CLICK ANY PAD`;
    }
  }

  async function toggleRecording() {
    await ensureAudio();
    if (!state.recording) {
      state.recording = true;
      state.recStartMs = performance.now();
      state.recChunksL = [];
      state.recChunksR = [];
      workletNode.port.postMessage({ type: 'rec-start' });
      document.getElementById('btn-rec').classList.add('is-recording');
    } else {
      state.recording = false;
      workletNode.port.postMessage({ type: 'rec-stop' });
      const recBtn = document.getElementById('btn-rec');
      recBtn.classList.remove('is-recording');
      recBtn.textContent = '[X] REC WAV';
    }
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
      p.echoPingPong = false;
      p.wobbleDepthSec = 0;
      p.reverse = false;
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
      p.echoPingPong = true;
      p.wobbleDepthSec = 0.0016;
      p.reverse = false;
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
      p.echoPingPong = true;
      p.wobbleDepthSec = 0.0028;
      p.reverse = false;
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
      p.echoPingPong = true;
      p.wobbleDepthSec = 0.0032;
      p.reverse = false;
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
        bank: state.bankId,
        pitch: p.pitchRatio.toFixed(2),
        drive: p.drive.toFixed(2),
        bias: p.vhsBias.toFixed(2),
        fc: Math.round(p.cutoffHz).toString(),
        q: p.resonanceQ.toFixed(2),
        fm: p.filterEnabled ? String(p.filterMode) : 'off',
        echo: p.echoMix.toFixed(2),
        et: Math.round(p.echoTimeSec * 1000).toString(),
        efb: p.echoFeedback.toFixed(2),
        pp: p.echoPingPong ? '1' : '0',
        rev: p.reverse ? '1' : '0',
        wob: (p.wobbleDepthSec * 1000).toFixed(2),
      });
      history.replaceState(null, '', `#${q.toString()}`);
    }, 250);
  }

  function loadFromUrlHash() {
    const searchQ = new URLSearchParams(location.search);
    const hashQ = location.hash.length > 1 ? new URLSearchParams(location.hash.slice(1)) : new URLSearchParams();
    const initialBank = hashQ.get('bank') || searchQ.get('bank');
    if (initialBank && BANKS[initialBank]) {
      state.bankId = initialBank;
    }
    if (location.hash.length < 2) return;
    const p = state.params;
    if (hashQ.has('pitch')) {
      p.pitchRatio = clamp(parseFloat(hashQ.get('pitch')) || 1.0, 0.25, 2.5);
      state.xyPitchNorm = pitchToNorm(p.pitchRatio);
    }
    if (hashQ.has('drive')) {
      p.drive = clamp(parseFloat(hashQ.get('drive')) || 0, 0, 1);
      state.xyDramaNorm = p.drive;
    }
    if (hashQ.has('bias')) p.vhsBias = clamp(parseFloat(hashQ.get('bias')) || 0, 0, 0.35);
    if (hashQ.has('fc')) p.cutoffHz = clamp(parseFloat(hashQ.get('fc')) || 3800, 60, 16000);
    if (hashQ.has('q')) p.resonanceQ = clamp(parseFloat(hashQ.get('q')) || 1.8, 0.5, 10.0);
    if (hashQ.has('fm')) {
      const fm = hashQ.get('fm');
      if (fm === 'off') p.filterEnabled = false;
      else { p.filterEnabled = true; p.filterMode = clamp(parseInt(fm, 10) || 0, 0, 2); }
    }
    if (hashQ.has('echo')) p.echoMix = clamp(parseFloat(hashQ.get('echo')) || 0, 0, 1);
    if (hashQ.has('et')) p.echoTimeSec = clamp((parseFloat(hashQ.get('et')) || 240) / 1000, 0.015, 0.8);
    if (hashQ.has('efb')) p.echoFeedback = clamp(parseFloat(hashQ.get('efb')) || 0.48, 0, 0.85);
    if (hashQ.has('pp')) p.echoPingPong = hashQ.get('pp') === '1';
    if (hashQ.has('rev')) p.reverse = hashQ.get('rev') === '1';
    if (hashQ.has('wob')) p.wobbleDepthSec = clamp((parseFloat(hashQ.get('wob')) || 0) / 1000, 0, 0.004);
    state.activePreset = -1;
  }

  // ---- Build DOM ----
  const padGrid = document.getElementById('pad-grid');
  const padEls = [];
  const padCanvases = [];

  function setPlaceholderPeaks(idx, bankId) {
    const seed = BANK_ORDER.indexOf(bankId) * 3.1 + idx * 1.7;
    const peaks = new Float32Array(56);
    for (let i = 0; i < peaks.length; i++) {
      const u = i / peaks.length;
      peaks[i] = Math.sin(Math.PI * u) * (0.30 + 0.60 * Math.abs(Math.sin(u * (8 + seed))));
    }
    padWavePeaks[idx] = peaks;
  }

  for (let idx = 0; idx < 8; idx++) {
    const pad = BANKS.room.pads[idx];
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
        const peaks = computePeaks(mono);
        bankCache[state.bankId].decoded[idx] = {
          pcm: mono,
          sampleRate: decoded.sampleRate,
          peaks,
          kind: 'USR',
        };
        const copy = new Float32Array(mono);
        workletNode.port.postMessage(
          { type: 'load-slot', slotIndex: idx, pcm: copy, sampleRate: decoded.sampleRate },
          [copy.buffer]
        );
        padWavePeaks[idx] = peaks;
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
    setPlaceholderPeaks(idx, 'room');
  }

  function updatePadBadge(idx, text, isSynth, isLoading = false) {
    const el = document.getElementById(`pad-src-${idx}`);
    if (!el) return;
    el.textContent = text;
    el.classList.toggle('is-synth', isSynth);
    el.classList.toggle('is-loading', isLoading);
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
    }, 300);
  }

  function drawPadWaveform(idx, hot = false) {
    const canvas = padCanvases[idx];
    if (!canvas) return;
    const ctx = canvas.getContext('2d');
    const w = canvas.width;
    const h = canvas.height;
    ctx.fillStyle = '#0c0e15';
    ctx.fillRect(0, 0, w, h);

    const accent = BANKS[state.bankId].accent;
    const isPlaying = state.playSlot === idx;
    if (isPlaying && state.playFreezing) {
      const x0 = clamp(state.loopStart, 0, 1) * w;
      const x1 = clamp(state.loopEnd, 0, 1) * w;
      ctx.fillStyle = 'rgba(244, 162, 97, 0.24)';
      ctx.fillRect(x0, 0, Math.max(4, x1 - x0), h);
      ctx.strokeStyle = '#f4a261';
      ctx.lineWidth = 1.5;
      ctx.strokeRect(x0 + 0.5, 0.5, Math.max(4, x1 - x0) - 1, h - 1);
    }

    const peaks = padWavePeaks[idx];
    const mid = h * 0.5;
    const step = w / peaks.length;
    ctx.strokeStyle = hot ? '#f4a261' : accent;
    ctx.lineWidth = 1.4;
    ctx.beginPath();
    for (let i = 0; i < peaks.length; i++) {
      const x = i * step + 1;
      const amp = Math.max(1.5, peaks[i] * (h * 0.44));
      ctx.moveTo(x, mid - amp);
      ctx.lineTo(x, mid + amp);
    }
    ctx.stroke();

    if (isPlaying) {
      const px = clamp(state.playPos, 0, 1) * w;
      ctx.strokeStyle = '#38bdf8';
      ctx.lineWidth = 2;
      ctx.beginPath();
      ctx.moveTo(px, 0);
      ctx.lineTo(px, h);
      ctx.stroke();
    }
  }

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
        case 'drive':    p.drive = v; state.xyDramaNorm = v; break;
        case 'bias':     p.vhsBias = v * 0.35; break;
        case 'cutoff':   p.cutoffHz = normToCutoff(v); p.filterEnabled = true; break;
        case 'reso':     p.resonanceQ = 0.5 + v * 9.5; p.filterEnabled = true; break;
        case 'echo':     p.echoMix = v; break;
        case 'echoTime': p.echoTimeSec = 0.015 + v * 0.785; break;
        case 'echoFb':   p.echoFeedback = v * 0.85; break;
        case 'wobble':   p.wobbleDepthSec = v * 0.004; break;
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
  const btnReverse = document.getElementById('btn-reverse');
  const btnPingPong = document.getElementById('btn-pingpong');
  const btnRec = document.getElementById('btn-rec');
  const btnScopeMode = document.getElementById('btn-scope-mode');
  const presetBtns = Array.from(document.querySelectorAll('.preset-btn'));
  const helpModal = document.getElementById('help-modal');

  document.querySelectorAll('.bank-tab').forEach((tab) => {
    tab.addEventListener('click', () => selectBank(tab.dataset.bank));
  });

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
  btnReverse.addEventListener('click', () => {
    ensureAudio();
    state.params.reverse = !state.params.reverse;
    syncParamsToWorklet();
  });
  btnPingPong.addEventListener('click', () => {
    ensureAudio();
    state.params.echoPingPong = !state.params.echoPingPong;
    syncParamsToWorklet();
  });
  btnRec.addEventListener('click', () => toggleRecording());

  function toggleScopeMode() {
    state.scopeMode = state.scopeMode === 'scope' ? 'fft' : 'scope';
    document.getElementById('scope-title').textContent =
      state.scopeMode === 'scope' ? 'REAL-TIME WASM OSCILLOSCOPE' : 'REAL-TIME LOG-FFT SPECTRUM';
  }
  btnScopeMode.addEventListener('click', toggleScopeMode);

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

  // ---- XY Pad & Scope ----
  const xyCanvas = document.getElementById('xy-canvas');
  const xyCtx = xyCanvas.getContext('2d');
  const scopeCanvas = document.getElementById('scope-canvas');
  const scopeCtx = scopeCanvas.getContext('2d');
  scopeCanvas.addEventListener('click', toggleScopeMode);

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
    } else if (e.key === '[') {
      const idx = (BANK_ORDER.indexOf(state.bankId) + BANK_ORDER.length - 1) % BANK_ORDER.length;
      selectBank(BANK_ORDER[idx]);
    } else if (e.key === ']') {
      const idx = (BANK_ORDER.indexOf(state.bankId) + 1) % BANK_ORDER.length;
      selectBank(BANK_ORDER[idx]);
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
    } else if (e.key === 'v' || e.key === 'V') {
      ensureAudio();
      state.params.reverse = !state.params.reverse;
      syncParamsToWorklet();
    } else if (e.key === 'p' || e.key === 'P') {
      ensureAudio();
      state.params.echoPingPong = !state.params.echoPingPong;
      syncParamsToWorklet();
    } else if (e.key === 's' || e.key === 'S') {
      toggleScopeMode();
    } else if (e.key === 'x' || e.key === 'X') {
      toggleRecording();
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

  // ---- Radix-2 Cooley-Tukey FFT (256-pt, main-thread visualization only) ----
  const fftRe = new Float32Array(256);
  const fftIm = new Float32Array(256);
  const hannWin = new Float32Array(256);
  for (let i = 0; i < 256; i++) {
    hannWin[i] = 0.5 * (1 - Math.cos((2 * Math.PI * i) / 255));
  }

  function computeFftMagnitudes(samples) {
    const N = 256;
    for (let i = 0; i < N; i++) {
      fftRe[i] = samples[i] * hannWin[i];
      fftIm[i] = 0;
    }
    // Bit-reversal permutation
    for (let i = 1, j = 0; i < N; i++) {
      let bit = N >> 1;
      for (; j & bit; bit >>= 1) j ^= bit;
      j ^= bit;
      if (i < j) {
        const tr = fftRe[i]; fftRe[i] = fftRe[j]; fftRe[j] = tr;
      }
    }
    for (let len = 2; len <= N; len <<= 1) {
      const ang = (-2 * Math.PI) / len;
      const wRe = Math.cos(ang);
      const wIm = Math.sin(ang);
      for (let i = 0; i < N; i += len) {
        let cRe = 1, cIm = 0;
        const half = len >> 1;
        for (let k = 0; k < half; k++) {
          const uRe = fftRe[i + k], uIm = fftIm[i + k];
          const vRe = fftRe[i + k + half] * cRe - fftIm[i + k + half] * cIm;
          const vIm = fftRe[i + k + half] * cIm + fftIm[i + k + half] * cRe;
          fftRe[i + k] = uRe + vRe;
          fftIm[i + k] = uIm + vIm;
          fftRe[i + k + half] = uRe - vRe;
          fftIm[i + k + half] = uIm - vIm;
          const nRe = cRe * wRe - cIm * wIm;
          cIm = cRe * wIm + cIm * wRe;
          cRe = nRe;
        }
      }
    }
    // Map 128 linear bins (effective decimated Fs = sr/4 ~ 12 kHz) to 48 log-spaced visual bars
    const bars = state.fftSmooth;
    const nBars = bars.length;
    for (let b = 0; b < nBars; b++) {
      const f0 = Math.floor(Math.pow(127, b / nBars));
      const f1 = Math.max(f0 + 1, Math.floor(Math.pow(127, (b + 1) / nBars)));
      let peak = 0;
      for (let k = Math.max(1, f0); k < Math.min(128, f1 + 1); k++) {
        const mag = Math.hypot(fftRe[k], fftIm[k]) / 64.0;
        if (mag > peak) peak = mag;
      }
      const db = 20 * Math.log10(Math.max(peak, 1e-4));
      const norm = clamp((db + 66) / 66, 0, 1);
      bars[b] = Math.max(norm, bars[b] * 0.84);
    }
  }

  // ---- UI Sync & Render Loop ----
  function updateUiControls() {
    const p = state.params;

    btnFreeze.classList.toggle('is-active', p.freeze);
    document.getElementById('freeze-ms').textContent = Math.round(p.freezeLenSec * 1000);

    btnBypass.classList.toggle('is-amber', p.bypass);
    btnBypass.textContent = p.bypass ? '[B] BYPASSED' : '[B] BYPASS';

    const modeNames = ['LP', 'BP', 'HP'];
    btnFilter.classList.toggle('is-cyan', p.filterEnabled);
    btnFilter.textContent = p.filterEnabled
      ? `[F] SVF: ${modeNames[p.filterMode] || 'LP'}`
      : '[F] SVF: OFF';

    btnReverse.classList.toggle('is-accent', p.reverse);
    btnReverse.textContent = p.reverse ? '[V] REV: ON' : '[V] REVERSE';

    btnPingPong.classList.toggle('is-mint', p.echoPingPong);
    btnPingPong.textContent = p.echoPingPong ? '[P] PING: ON' : '[P] PING-PONG';

    presetBtns.forEach((b) => {
      b.classList.toggle('is-active', parseInt(b.dataset.preset, 10) === state.activePreset);
    });

    const g = 1.0 + 7.0 * p.drive;
    document.getElementById('xy-readout').textContent =
      `PITCH ${p.pitchRatio.toFixed(2)}X | DRIVE G=${g.toFixed(1)} | CUTOFF ${Math.round(p.cutoffHz)} HZ${p.reverse ? ' | REV' : ''}`;

    const setS = (id, norm, label) => {
      const ref = sliderRefs[id];
      ref.fill.style.width = `calc(${(clamp(norm, 0, 1) * 100).toFixed(1)}% - 4px)`;
      ref.valEl.textContent = label;
    };
    setS('drive',    p.drive, `G=${g.toFixed(1)} (${Math.round(p.drive * 100)}%)`);
    setS('bias',     p.vhsBias / 0.35, `${Math.round((p.vhsBias / 0.35) * 100)}% ASYM`);
    setS('cutoff',   cutoffToNorm(p.cutoffHz), `${Math.round(p.cutoffHz)} HZ`);
    setS('reso',     (p.resonanceQ - 0.5) / 9.5, `Q = ${p.resonanceQ.toFixed(2)}`);
    setS('echo',     p.echoMix, `${Math.round(p.echoMix * 100)}%`);
    setS('echoTime', (p.echoTimeSec - 0.015) / 0.785, `${Math.round(p.echoTimeSec * 1000)} MS`);
    setS('echoFb',   p.echoFeedback / 0.85, `${Math.round(p.echoFeedback * 100)}%`);
    setS('wobble',   p.wobbleDepthSec / 0.004, `${(p.wobbleDepthSec * 1000).toFixed(2)} MS`);
  }

  function renderXy() {
    const w = xyCanvas.width;
    const h = xyCanvas.height;
    const accent = BANKS[state.bankId].accent;
    xyCtx.fillStyle = '#0c0e15';
    xyCtx.fillRect(0, 0, w, h);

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

    xyCtx.strokeStyle = 'rgba(244, 162, 97, 0.35)';
    xyCtx.beginPath();
    xyCtx.moveTo(w * 0.5, 0);
    xyCtx.lineTo(w * 0.5, h);
    xyCtx.stroke();

    xyCtx.font = '700 11px ui-monospace, monospace';
    xyCtx.fillStyle = accent;
    xyCtx.fillText('MAX DRAMA (VHS + ECHO)', 10, 18);
    xyCtx.fillStyle = '#8e98b2';
    xyCtx.fillText('0.25X DEMON', 10, h - 10);
    xyCtx.fillText('2.5X CHIPMUNK', w - 102, h - 10);

    state.trail.shift();
    state.trail.push({ x: state.xyPitchNorm, y: state.xyDramaNorm });
    for (let i = 0; i < state.trail.length; i++) {
      const pt = state.trail[i];
      const alpha = ((i + 1) / state.trail.length) * 0.55;
      xyCtx.globalAlpha = alpha;
      xyCtx.fillStyle = accent;
      xyCtx.fillRect(pt.x * w - 3, (1 - pt.y) * h - 3, 6, 6);
    }
    xyCtx.globalAlpha = 1;

    const rx = state.xyPitchNorm * w;
    const ry = (1 - state.xyDramaNorm) * h;
    xyCtx.strokeStyle = 'rgba(244, 162, 97, 0.55)';
    xyCtx.beginPath();
    xyCtx.moveTo(0, ry); xyCtx.lineTo(w, ry);
    xyCtx.moveTo(rx, 0); xyCtx.lineTo(rx, h);
    xyCtx.stroke();

    xyCtx.fillStyle = accent;
    xyCtx.fillRect(rx - 8, ry - 8, 16, 16);
    xyCtx.strokeStyle = '#f4a261';
    xyCtx.lineWidth = 2;
    xyCtx.strokeRect(rx - 9, ry - 9, 18, 18);
  }

  function renderScopeOrFft() {
    const w = scopeCanvas.width;
    const h = scopeCanvas.height;
    scopeCtx.fillStyle = '#0a0e14';
    scopeCtx.fillRect(0, 0, w, h);

    scopeCtx.strokeStyle = 'rgba(28, 40, 58, 0.55)';
    scopeCtx.lineWidth = 1;
    scopeCtx.beginPath();
    for (let y = 8; y < h; y += 8) {
      scopeCtx.moveTo(0, y);
      scopeCtx.lineTo(w, y);
    }
    scopeCtx.stroke();

    if (state.scopeMode === 'fft') {
      computeFftMagnitudes(state.scope);
      const bars = state.fftSmooth;
      const bw = w / bars.length;
      const accent = BANKS[state.bankId].accent;
      for (let i = 0; i < bars.length; i++) {
        const bh = bars[i] * (h - 14);
        const x = i * bw + 1;
        scopeCtx.fillStyle = i > bars.length * 0.65 ? accent : '#38bdf8';
        scopeCtx.fillRect(x, h - bh, Math.max(2, bw - 2), bh);
        scopeCtx.fillStyle = '#f4a261';
        scopeCtx.fillRect(x, h - bh - 2, Math.max(2, bw - 2), 2);
      }
      scopeCtx.font = '700 10px ui-monospace, monospace';
      scopeCtx.fillStyle = '#8e98b2';
      scopeCtx.fillText('100HZ', 6, 12);
      scopeCtx.fillText('1KHZ', w * 0.44, 12);
      scopeCtx.fillText('6KHZ', w - 34, 12);
      return;
    }

    const mid = h * 0.5;
    scopeCtx.strokeStyle = 'rgba(56, 86, 118, 0.7)';
    scopeCtx.beginPath();
    scopeCtx.moveTo(0, mid);
    scopeCtx.lineTo(w, mid);
    scopeCtx.stroke();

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
  let lastPlaySlot = -1;

  function setMeter(el, lvl) {
    const pct = clamp(lvl, 0, 1) * 100;
    el.style.width = `${pct.toFixed(1)}%`;
    el.style.background = lvl > 0.90 ? '#e63946' : (lvl > 0.65 ? '#f4a261' : '#34d399');
  }

  function tick() {
    state.meterL *= 0.90;
    state.meterR *= 0.90;
    setMeter(meterLEl, state.meterL);
    setMeter(meterREl, state.meterR);

    if (state.audioStarted) {
      telemTextEl.textContent = `${(state.sr / 1000).toFixed(1)} KHZ | PDC ${state.pdc} | 8X ADAA1 | O(1) LIMITER`;
    }
    voiceCountEl.textContent = `VOICES: ${state.voices}/4`;

    if (state.recording) {
      const sec = ((performance.now() - state.recStartMs) * 0.001).toFixed(1);
      btnRec.textContent = `REC ${sec}S (STOP)`;
    }

    // Repaint live playhead / freeze bracket on active pad (and clear previous active pad)
    if (lastPlaySlot !== state.playSlot && lastPlaySlot >= 0) {
      padEls[lastPlaySlot].classList.remove('is-playing');
      drawPadWaveform(lastPlaySlot);
    }
    if (state.playSlot >= 0) {
      padEls[state.playSlot].classList.add('is-playing');
      drawPadWaveform(state.playSlot);
    }
    lastPlaySlot = state.playSlot;

    renderXy();
    renderScopeOrFft();
    requestAnimationFrame(tick);
  }

  loadFromUrlHash();
  selectBank(state.bankId);
  updateUiControls();
  requestAnimationFrame(tick);
})();
