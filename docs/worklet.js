// AudioWorkletProcessor running the exact Zone 1 C++20 dsp_core compiled to WebAssembly.
// Features zero-alloc recycled scope transfer, live playhead telemetry, and opt-in stereo WAV capture.

class RoomDspProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    this.ready = false;
    this.ex = null;
    this.scopeRing = new Float32Array(256);
    this.scopePos = 0;
    this.scopePool = [new Float32Array(256), new Float32Array(256), new Float32Array(256)];
    this.frameCounter = 0;

    // Opt-in WAV recording buffers (chunks of 4096 stereo frames transferred only while recording)
    this.recording = false;
    this.recChunkFrames = 4096;
    this.recPos = 0;
    this.recL = new Float32Array(this.recChunkFrames);
    this.recR = new Float32Array(this.recChunkFrames);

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
      p.freezeLenSec,
      p.echoPingPong ? 1 : 0,
      p.reverse ? 1 : 0
    );
  }

  flushRecChunk(finalFlush = false) {
    if (this.recPos === 0) {
      if (finalFlush) this.port.postMessage({ type: 'rec-done', sampleRate });
      return;
    }
    const n = this.recPos;
    const outL = this.recL.slice(0, n);
    const outR = this.recR.slice(0, n);
    this.recPos = 0;
    this.port.postMessage(
      { type: 'rec-chunk', left: outL, right: outR, sampleRate, done: finalFlush },
      [outL.buffer, outR.buffer]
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
      case 'recycle-scope':
        if (msg.buf && this.scopePool.length < 4) {
          this.scopePool.push(msg.buf);
        }
        break;
      case 'rec-start':
        this.recording = true;
        this.recPos = 0;
        break;
      case 'rec-stop':
        this.recording = false;
        this.flushRecChunk(true);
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

    this.ex.room_process(frames);

    const mem = this.ex.memory.buffer;
    const srcL = new Float32Array(mem, this.ex.room_out_l(), frames);
    const srcR = new Float32Array(mem, this.ex.room_out_r(), frames);
    outL.set(srcL);
    if (outR !== outL) outR.set(srcR);

    if (this.recording) {
      let off = 0;
      while (off < frames) {
        const take = Math.min(frames - off, this.recChunkFrames - this.recPos);
        this.recL.set(srcL.subarray(off, off + take), this.recPos);
        this.recR.set(srcR.subarray(off, off + take), this.recPos);
        this.recPos += take;
        off += take;
        if (this.recPos >= this.recChunkFrames) {
          this.flushRecChunk(false);
        }
      }
    }

    // Decimate 4:1 into oscilloscope ring (32 points per 128-frame quantum)
    for (let i = 0; i < frames; i += 4) {
      this.scopeRing[this.scopePos] = 0.5 * (srcL[i] + srcR[i]);
      this.scopePos = (this.scopePos + 1) & 255;
    }

    if (++this.frameCounter >= 5) {
      this.frameCounter = 0;
      const scopeOut = this.scopePool.length > 0 ? this.scopePool.pop() : null;
      if (scopeOut) {
        for (let i = 0; i < 256; i++) {
          scopeOut[i] = this.scopeRing[(this.scopePos + i) & 255];
        }
        this.port.postMessage({
          type: 'telemetry',
          peakL: this.ex.room_peak_l(),
          peakR: this.ex.room_peak_r(),
          voices: this.ex.room_active_voices(),
          playSlot: this.ex.room_play_slot(),
          playPos: this.ex.room_play_pos(),
          loopStart: this.ex.room_loop_start(),
          loopEnd: this.ex.room_loop_end(),
          freezing: this.ex.room_play_freezing() !== 0,
          scope: scopeOut,
        }, [scopeOut.buffer]);
      }
    }

    return true;
  }
}

registerProcessor('room-dsp-processor', RoomDspProcessor);
