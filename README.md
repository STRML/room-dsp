# room-dsp

Real-time C++20 sampler and FX toy with three voice banks - *The Room* (Tommy Wiseau), Arnold Schwarzenegger (`CHOPPA DSP`), and Nathan Fielder (`NATHAN FOR DSP`) - built against [georgi/dsp-for-vibecoders](https://github.com/georgi/dsp-for-vibecoders).

The same header-only C++20 `dsp_core/` compiles to a native macOS SDL3 + PortAudio app and a 65 KB WebAssembly module running inside a browser `AudioWorklet`.

**Live demo:**
- The Room: https://strml.github.io/room-dsp/
- Arnold (`CHOPPA DSP`): https://strml.github.io/room-dsp/#bank=arnold
- Nathan (`NATHAN FOR DSP`): https://strml.github.io/room-dsp/#bank=nathan

![RoomDSP web deck](docs/preview.png)

## Signal flow

Locked in [dsp-spec.md](dsp-spec.md). Both the native PortAudio build and the browser WASM AudioWorklet run this graph:

```
  [4-voice Cubic Hermite varispeed sampler (fwd/rev + 5ms xfade freeze/steal)]
                                |
           +--------------------+--------------------+
           | (dry tap)                               v (wet path)
           |                            1. TPT ZDF-SVF (double, LP/BP/HP)
           |                               + env follower modulation
           |                                         |
           |                                         v
           |                            2. 8x Kaiser half-band OS (63+23+19)
           |                               + overflow-proof ADAA1 tanh(gx)/tanh(g)
           |                               + VHS bias & 10 Hz DC blocker
           |                                         |
           |                                         v
           |                            3. Modulated stereo Roof Echo
           |                               (power-of-2 bitmask, Cubic Hermite,
           |                                dual-mono or L<->R ping-pong)
           v                                         |
   [Dry PDC delay: 39 smp]                           |
           +--------------------+--------------------+
                                v
               4. PDC-aligned dry/wet + 10ms crossfaded bypass
                                |
                                v
               5. O(1) monotonic-deque lookahead safety limiter
                  (2ms lookahead @ up to 192kHz, stereo-linked, C^1 knee)
```

## Verification (`make test`)

Compiled with Homebrew LLVM 22 (`-fsanitize=realtime -Wfunction-effects` + `[[clang::nonblocking]]`), ASan/UBSan, and an external NumPy/SciPy harness ([tests/verify_dsp.py](tests/verify_dsp.py)).

| Gate | Measured | Threshold | Result |
| --- | --- | --- | --- |
| LLVM 22 RTSan + `[[clang::nonblocking]]` | 0 RT allocs/locks/syscalls, 0 NaNs | 0 violations | PASS |
| ASan + UBSan | 0 errors, silence/active CPU `1.01x` | 0 errors | PASS |
| Gate 0: Naive un-oversampled baseline | `-8.8 dBFS` alias @ 3 kHz | `> -40 dBFS` (must fail) | PASS |
| Gate 1: 8x resampler passband & PDC | peak idx `39`, DC `1.000000`, `+/-0.0012 dB` | `+/-0.5 dB` (`DC..0.4fs`) | PASS |
| Gate 2: Single-tone 15 kHz aliasing (`g=6.6`) | `-90.5 dBFS` worst spur | `<= -70.0 dBFS` | PASS |
| Gate 3: Two-tone IMD (`18.5 + 19.5 kHz`) | `-127.8 dBFS` worst folded alias | `<= -70.0 dBFS` | PASS |
| Gate 4: Transfer curve (`-60..+18 dBFS`) | `0.0001 dB` neutral / `0.0900 dB` driven | `<= 0.20 / 0.25 dB` | PASS |
| Gate 5: Slew-rate click detector | max HPF `|d2y| = 0.0276` across 5 sweeps | `< 0.05` | PASS |
| Gate 6: Prime & oversize block invariance | `0.00e+00` (`-240 dBFS`) | `<= 1e-6` | PASS |
| Gate 7: `44.1..192 kHz` + live SR switch | `-3 dB` cutoff err `0.000 dB`, crosstalk `0` | `<= 0.35 dB` | PASS |
| Gate 9: Tail latency (`B=64`, 4 voices + FX) | 48k `p99.9 37.9us` (2.8%) / 96k `40.7us` (6.1%) | `< 20%` budget, 0 drops | PASS |
| Gate 10: `O(1)` lookahead limiter (`48/192kHz`) | `0.0000 dB` unity, `+12 dBFS` -> `-0.97 dBFS`, `0.00` link err | `<= -0.5 dBFS` peak | PASS |

The 4x oversampler failed Gate 2 on the first run (`-61.1 dBFS` at 3 kHz from the 13th harmonic of 15 kHz folding across 192 kHz). Adding the 19-tap 4x->8x stage dropped the worst alias to `-90.5 dBFS`.

## Controls

| Input | Action |
| --- | --- |
| `1` - `8` or click pads | Trigger clips (drop any local `.wav`/`.mp3` onto a pad in the web app to replace it) |
| `[` / `]` or header tabs | Switch voice bank (`THE ROOM` / `ARNOLD` / `NATHAN`) |
| Hold `SPACE` or freeze bar | Micro-loop freeze stutter (equal-power crossfade, live bracket on pad waveform) |
| Drag XY pad | X: varispeed pitch (`0.25x` - `2.5x`), Y: drama macro (drive, SVF sweep, echo, wobble) |
| `0` or right-click XY pad | Snap pitch back to `1.00x` |
| `V` / `P` | Toggle reverse playback / stereo ping-pong echo |
| `S` or click oscilloscope | Toggle time-domain oscilloscope / real-time log-FFT spectrum |
| `X` or `[X] REC WAV` | Record live stereo output from the AudioWorklet and download a 16-bit `.wav` |
| `Q` / `W` / `E` / `T` | Presets: Clean, VHS Roof, Demon, Glitch |
| `F` / `B` / `R` | Cycle ZDF-SVF mode (Off/LP/BP/HP) / 10 ms PDC bypass / smooth All-Notes-Off |

## Building locally

Requires macOS with Homebrew `sdl3`, `portaudio`, `libsndfile`, `llvm@22`, `zig`, `binaryen`, `yt-dlp`, and `ffmpeg`.

```bash
# Run RTSan + ASan/UBSan + all 10 Anti-Goodhart DSP gates
make test

# Fetch & slice local 48 kHz WAVs for the native app
make samples

# Build and run the native SDL3 + PortAudio app
make run

# Rebuild docs/room_dsp.wasm from dsp_core/ and serve locally on :8080
make web
```

## Layout

- `dsp-spec.md` - locked signal topology, headroom, PDC, and tolerances
- `dsp_core/` - Zone 1 pure C++20 math headers (zero OS/SDL/PortAudio/browser deps)
- `tests/` - immutable C++ runner (`dsp_runner.cpp`) + NumPy/SciPy suite (`verify_dsp.py`)
- `app/` - Zone 2 native macOS SDL3 + PortAudio desktop app
- `web/wasm_bridge.cpp` - flat C ABI exporting `RoomInstrument` to WebAssembly
- `docs/` - static GitHub Pages bundle (`index.html`, `app.js`, `worklet.js`, `room_dsp.wasm`, `samples/{,arnold/,nathan/}*.mp3`)
