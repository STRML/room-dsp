// AudioWorkletProcessor running the exact Zone 1 C++20 dsp_core compiled to WebAssembly.

class RoomDspProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    this.ready = false;
    this.ex = null;
    this.scopeBuf = new Float32Array(256);
    this.scopePos = 0;
    this.frameCounter = 0;
    this.pendingSlots = [];
    this.pendingTriggers = [];
    this.pendingParams = null;

    this.port.onmessage = (ev) => this.handleMessage(ev.data);

    const wasmBytes = options?.processorOptions?.wasmBytes;
    if (wasmBytes) {
      this.initWasm(wasmBytes);
    }
  }

  initWasm(wasmBytes) {
    try {
      const mod = new WebAssembly.Module(wasmBytes);
      const wasi = {
        fd_write: () => 0,
        proc_exit: () => {},
      };
      const inst = new WebAssembly.Instance(mod, { wasi_snapshot_preview1: wasi });
      this.ex = inst.exports;
      if (this.ex._initialize) this.ex._initialize();
      this.ex.room_init(sampleRate);
      this.ready = true;

      for (const s of this.pendingSlots) this.loadSlot(s);
      this.pendingSlots.length = 0;
      if (this.pendingParams) {
        this.applyParams(this.pendingParams);
        this.pendingParams = null;
      }
      for (const t of this.pendingTriggers) {
        this.ex.room_trigger(t.padIndex, t.velocity);
      }
      this.pendingTriggers.length = 0;

      this.port.postMessage({
        type: 'ready',
        sampleRate,
        pdc: this.ex.room_latency_samples(),
      });
    } catch (err) {
      this.port.postMessage({ type: 'error', message: String(err) });
    }
  }

  loadSlot({ slotIndex, pcm, sampleRate: srcSr }) {
    if (!this.ready) {
      this.pendingSlots.push({ slotIndex, pcm, sampleRate: srcSr });
      return;
    }
    const ptr = this.ex.room_alloc_slot(slotIndex, pcm.length, srcSr);
    if (ptr) {
      const dst = new Float32Array(this.ex.memory.buffer, ptr, pcm.length);
      dst.set(pcm);
    }
  }

  applyParams(p) {
    if (!this.ready) {
      this.pendingParams = p;
      return;
    }
    this.ex.room_set_params(
      p.filterEnabled ? 1 : 0,
      p.filterMode | 0,
      p.cutoffHz,
      p.resonanceQ,
      p.envDepthHz,
      p.drive,
      p.vhsBias,
      p.echoMix,
      p.echoTimeSec,
      p.echoFeedback,
      p.wobbleDepthSec,
      p.wetMix,
      p.bypass ? 1 : 0,
      p.pitchRatio,
      p.freeze ? 1 : 0,
      p.freezeLenSec
    );
  }

  handleMessage(msg) {
    if (!msg || typeof msg !== 'object') return;
    switch (msg.type) {
      case 'wasm':
        this.initWasm(msg.wasmBytes);
        break;
      case 'load-slot':
        this.loadSlot(msg);
        break;
      case 'trigger':
        if (this.ready) this.ex.room_trigger(msg.padIndex, msg.velocity ?? 1.0);
        else this.pendingTriggers.push({ padIndex: msg.padIndex, velocity: msg.velocity ?? 1.0 });
        break;
      case 'stop':
        if (this.ready) this.ex.room_all_notes_off();
        break;
      case 'params':
        this.applyParams(msg.params);
        break;
    }
  }

  process(_inputs, outputs) {
    const out = outputs[0];
    if (!out || out.length === 0) return true;
    const outL = out[0];
    const outR = out[1] || out[0];
    const frames = outL.length;

    if (!this.ready || !this.ex) {
      outL.fill(0);
      if (outR !== outL) outR.fill(0);
      return true;
    }

    const t0 = typeof performance !== 'undefined' ? performance.now() : 0;
    this.ex.room_process(frames);
    const t1 = typeof performance !== 'undefined' ? performance.now() : 0;

    const mem = this.ex.memory.buffer;
    const srcL = new Float32Array(mem, this.ex.room_out_l(), frames);
    const srcR = new Float32Array(mem, this.ex.room_out_r(), frames);
    outL.set(srcL);
    if (outR !== outL) outR.set(srcR);

    // Decimate 4:1 into oscilloscope ring (32 points per 128-frame quantum)
    for (let i = 0; i < frames; i += 4) {
      this.scopeBuf[this.scopePos] = 0.5 * (srcL[i] + srcR[i]);
      this.scopePos = (this.scopePos + 1) & 255;
    }

    if (++this.frameCounter >= 6) {
      this.frameCounter = 0;
      const ordered = new Float32Array(256);
      for (let i = 0; i < 256; i++) {
        ordered[i] = this.scopeBuf[(this.scopePos + i) & 255];
      }
      this.port.postMessage({
        type: 'telemetry',
        peakL: this.ex.room_peak_l(),
        peakR: this.ex.room_peak_r(),
        voices: this.ex.room_active_voices(),
        cbUs: (t1 - t0) * 1000.0,
        scope: ordered,
      }, [ordered.buffer]);
    }

    return true;
  }
}

registerProcessor('room-dsp-processor', RoomDspProcessor);
