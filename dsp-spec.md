# RoomDSP — Locked Mathematical & Real-Time Specification (`dsp-spec.md`)

> Engineered according to [`georgi/dsp-for-vibecoders`](https://github.com/georgi/dsp-for-vibecoders).
> **Zone 1 (`dsp_core/`) MUST implement this specification 1-to-1. Thresholds in `tests/verify_dsp.py` MUST NOT be relaxed.**

---

## 1. Supported Formats & Global Invariants

- **Sample rates:** Continuous support across `44.1, 48, 88.2, 96, 192 kHz` (minimum `8 kHz`). Zero hardcoded sample rates anywhere in `dsp_core/`.
- **Channels:** True stereo (`2` channels, independent per-channel filter/saturator/delay state). Mono inputs safely duplicated; `numChannels == 0 || numSamples == 0` guarded.
- **Block sizes:** Arbitrary host callback sizes from `1` sample to oversized blocks (`> maxBlockSize`, handled via internal sub-blocking into `<= 256`-sample chunks without reallocation).
- **Internal precision:** `float` audio I/O buffers; `double` filter integrators, phase accumulators, ADAA antiderivatives, and parameter smoothers.
- **Hard real-time contract (`[[clang::nonblocking]]` + RTSan):**
  - Zero heap allocations, zero locks/mutexes, zero syscalls/I/O, zero exceptions (`noexcept`), zero `std::shared_ptr` destruction inside `processBlock()`.
  - CPU FTZ/DAZ enabled at audio callback entry + portable `flushDenormal(|x| < 1e-24)` in all feedback states.
  - All buffers pre-allocated in `prepare(sampleRate, maxBlockSize)` with delay rings sized for `192 kHz` so live sample-rate switches never truncate taps.
- **Determinism:** Identical state + input + parameters produce bit-equivalent output across runs and across prime block-size chunkings (`<= 1e-6`, `-120 dBFS`).

---

## 2. Locked Signal Topology & Gain Staging

```text
  [4-Voice Cubic-Hermite Varispeed Sampler]  OR  [External Stereo Test Input]
                             │
             ┌───────────────┴───────────────┐
             │ (Dry Tap)                     ▼ (Wet Path)
             │            Stage 1: Modulated TPT ZDF-SVF (double precision)
             │                     - LP / BP / HP modes, fc in [40 Hz, 0.49*fs]
             │                     - Linked/per-ch 1-pole env follower + LFO
             │                               │
             │                               ▼
             │            Stage 2: 8x Linear-Phase Half-Band OS + ADAA1 Tanh
             │                     - Stage 1 (1x<->2x): 63-tap Kaiser half-band FIR (beta=9.5, -93.8 dB SB)
             │                     - Stage 2 (2x<->4x): 23-tap Kaiser half-band FIR (beta=9.5, -93.2 dB SB)
             │                     - Stage 3 (4x<->8x): 19-tap Kaiser half-band FIR (beta=9.5, -88.3 dB SB)
             │                       + 2-sample alignment pad at 8x -> exact integer PDC D_wet = 39 samples
             │                     - Overflow-proof ADAA1:
             │                       F1(x) = |x| + log1p(exp(-2|x|)) - ln(2)
             │                     - Level-normalized f(x,g) = tanh(g*x) / tanh(g), g in [1, 8]
             │                     - Neutral drive=0 -> exact linear unity path (headroom >= +24 dBFS)
             │                     - Optional asymmetric VHS bias -> 10 Hz DC blocker (R = exp(-2*pi*10/fs))
             │                               │
             │                               ▼
             │            Stage 3: Modulated Stereo Roof Echo (Cubic Hermite)
             │                     - Power-of-2 ring buffer (N = 2^19 = 524,288 samples, >= 2.7s @ 192 kHz)
             │                     - Unsigned bitmask wrapping: (writeIdx - delayInt) & mask
             │                     - Causal base delay: D_base >= D_swing + 2 samples
             │                     - Stereo ping-pong / offset L/R taps + ZDF-SVF LP damping
             │                     - Feedback clamped strictly <= 0.85 (BIBO stable)
             │                               │
             ▼                               ▼
     [Dry PDC Delay Line]            [Wet Path Output]
     (exact D_wet samples)                   │
             │                               │
             └───────────────┬───────────────┘
                             ▼
             Stage 4: Latency-Aligned Dry/Wet & 10 ms Crossfaded Bypass
                      y_mix[n] = (1 - m[n]) * x[n - D_wet] + m[n] * y_wet[n]
                      y_out[n] = b[n] * x[n - D_wet] + (1 - b[n]) * y_mix[n]
```

### Gain Staging & Headroom Rules
1. **Internal float headroom is free:** At neutral settings (`filterEnabled=false` or `filterCutoff=max` bypass, `drive=0`, `echoMix=0`), signals up to `+24 dBFS` (`16.0` linear) pass with **zero unrequested clipping** and unity gain (`0.00 +/- 0.05 dB`).
2. **Exact Latency Alignment (PDC):**
   - Total `4x` half-band upsample + 2-sample alignment pad + downsample group delay is an exact constant integer `D_wet` at base rate `f_s`, reported by `latencySamples()`.
   - Dry delay line continuously records input and delays it by exact `D_wet` samples whether active or bypassed.
3. **Click-Free Bypass:**
   - Bypass gain `b[n] in [0, 1]` is smoothed per sample with `tau = 10 ms` (`alpha = exp(-1 / (0.010 * fs))`), never instant branch return.
   - Reported `latencySamples()` remains strictly constant `D_wet` when toggling bypass.

---

## 3. Per-Module Mathematical Contracts

### 3.1 Parameter Smoothing (`smoothing.hpp`)
- Every continuous parameter (`cutoffHz`, `q`, `drive`, `vhsBias`, `echoMix`, `echoTimeSec`, `echoFeedback`, `wobbleDepthSec`, `wetMix`, `bypass`, `pitchRatio`) is smoothed per sample via:
  - `alpha = exp(-1.0 / (max(tau, 1e-4) * fs))`
  - `y[n] = alpha * y[n-1] + (1 - alpha) * target`
- Filter cutoff is smoothed in log-frequency space (`log2(fc)`) so sweeps are perceptually uniform across octaves.

### 3.2 Modulated TPT ZDF-SVF (`zdf_svf.hpp`)
- Cytomic / Zavalishin trapezoidal SVF in `double`:
  - `fc = clamp(cutoffHz, 20.0, 0.49 * fs)`
  - `g = tan(pi * fc / fs)`, `k = 1.0 / clamp(q, 0.25, 20.0)`
  - `a1 = 1 / (1 + g*(g + k))`, `a2 = g * a1`, `a3 = g * a2`
  - `v3 = v0 - s2`, `v1 = a1*s1 + a2*v3`, `v2 = s2 + a2*s1 + a3*v3`, `vhp = v0 - k*v1 - v2`
  - `s1 = flushDenormal(2*v1 - s1)`, `s2 = flushDenormal(2*v2 - s2)`
- Attack/release envelope follower uses `1 - 1/e` convention (`alpha = exp(-1 / (max(tau, 1e-4) * fs))`).

### 3.3 8x Half-Band Resampler (`halfband_os.hpp`)
- Cascaded linear-phase symmetric Kaiser-windowed sinc half-band FIRs:
  - Stage 1 (`1x <-> 2x`): 63-tap half-band FIR (`beta = 9.5`, stopband `-93.8 dB`, passband ripple `0.00018 dB` over `DC..0.40*fs`).
  - Stage 2 (`2x <-> 4x`): 23-tap half-band FIR (`beta = 9.5`, stopband `-93.2 dB` over `[0.78, 1.0]`, passband ripple `0.00019 dB` over `DC..0.44*fs`).
  - Stage 3 (`4x <-> 8x`): 19-tap half-band FIR (`beta = 9.5`, stopband `-88.3 dB` over `[0.875, 1.0]`, passband ripple `0.00034 dB` over `DC..0.50*fs`).
  - Single continuous instance per stage processes all samples in order, with a 2-sample `8x` alignment pad giving exact integer latency `D_wet = 39` samples at `1x`.
  - Verified independently for passband flatness (`+/- 0.5 dB` over `DC..0.40*fs`), unity DC gain, and exact integer round-trip impulse delay `D_wet = 39`.

### 3.4 Anti-Aliased Saturator (`adaa_saturator.hpp`)
- Drive parameter `drive in [0, 1]` maps to `g = 1.0 + 7.0 * drive` (`g in [1.0, 8.0]`), smoothly blending linear `x` into normalized ADAA1 `tanh(g*x)/tanh(g)` over `drive in [0, 0.05]` so `drive == 0` is bit-clean linear unity while `drive >= 0.05` follows the exact analytical curve `tanh(g * (x + bias)) / tanh(g) - dcOffset`.
- First antiderivative: `F1(u) = |u| + log1p(exp(-2|u|)) - ln(2)` (strictly overflow-proof for all finite IEEE-754 doubles, including `|u| > 1e6`).
- Degenerate guard: when `|u[n] - u[n-1]| <= 1e-6`, evaluate midpoint `tanh(0.5 * (u[n] + u[n-1]))`.
- Followed by 1-pole sample-rate-invariant DC blocker (`fc = 10 Hz`, `R = exp(-2*pi*10/fs)`).

### 3.5 Modulated Fractional Delay (`cubic_delay.hpp`)
- Power-of-two ring buffer (`N = 2^k`) with unsigned bitmask wrapping `(writeIdx - delayInt) & mask`.
- 4-point Cubic Hermite (Catmull-Rom) interpolation.
- Causal floor enforced: `delaySamples >= 2.0` always; modulated delay centers around `D_base >= D_swing + 2.0`. Never drops or duplicates samples.

### 3.6 Polyphonic Varispeed Sampler & Micro-Loop Freeze (`sample_voice.hpp`)
- 4-voice polyphonic sampler with Cubic Hermite 4-point fractional playback (`pitchRatio in [0.25, 2.5]`).
- Voice stealing prioritizes oldest releasing voice (else oldest active voice) with a 5 ms parallel steal fadeout tail (zero overwrite clicks).
- Micro-loop freeze ("TEAR ME APART"): latches loop window `[loopStart, loopStart + loopLen]` (`35 ms..180 ms`) with 5 ms equal-power crossfade wraparound so stutter loops are completely click-free.
- Non-destructive `allNotesOff()` smoothly releases all active voices over 8 ms while preserving roof-echo tails.

---

## 4. Immutable Anti-Goodhart Verification Gates (`tests/verify_dsp.py`)

| Gate | Requirement | Failure Mode Caught |
|---|---|---|
| **0. Baseline Failure Proof** | Naive un-oversampled `tanh(6x)/tanh(6)` MUST fail single-tone `15 kHz` aliasing (`> -40 dBFS` spur) | Proves the harness actually catches aliasing |
| **1. Resampler Passband & Impulse PDC** | Passband flat within `+/- 0.5 dB` (`DC..0.40*fs`); exact integer impulse peak matches `latencySamples()` | Inverted polyphase delay, wrong PDC |
| **2. Single-Tone Aliasing (`15 kHz` @ `-1 dBFS`)** | All non-fundamental spurs below Nyquist `<= -70 dBFS` at `drive = 0.8` (`g = 6.6`) | Missing OS, broken ADAA guard, overflow |
| **3. Two-Tone IMD Separation (`18.5 + 19.5 kHz`)** | Separately reports baseband IMD (`17.5, 20.5, 16.5 kHz`) vs folded alias spurs (`<= -70 dBFS`) | Conflating legitimate IMD with aliasing |
| **4. Dynamic Transfer Curve (`-60..+18 dBFS`)** | Neutral: `0 +/- 0.2 dB` up to `+18 dBFS`. Driven (`drive=0.7`): within `+/- 0.25 dB` of analytical `tanh(gx)/tanh(g)` | Pre-clipping, wrong headroom, broken norm |
| **5. Slew-Rate & Modulation Click Detector** | Full sweeps of cutoff, drive, echo time, wobble, mix, and bypass toggle on `440 Hz` sine: HPF (`> 2 kHz`) 2nd difference spike bounded | Zipper noise, dropped samples, instant bypass click |
| **6. Prime Block-Size Invariance** | `4096`-sample ref vs prime chunks (`1, 3, 7, 13, 37, 113, 257, 512`): peak diff `<= 1e-5` (`-100 dBFS` w/ FMA, target `<= 1e-6`) | Block-rate smoothing, LFO drift, sub-block bugs |
| **7. Multi-SR + Live SR Switch + Chaos** | `44.1, 48, 88.2, 96, 192 kHz` + live `48 -> 96 -> 44.1 kHz` switch; 5s silence denormal CPU ratio `< 1.25x`; `0 dBFS` Dirac + `+1000.0` extreme spike -> `0 NaN/Inf` | Hardcoded SR, stale caches, denormals, `cosh` overflow |
| **8. Sanitizer Gauntlet** | LLVM 22 `RTSan` (`-fsanitize=realtime` + `[[clang::nonblocking]]`), `ASan`, `UBSan` all exit `0` | Hidden allocs, locks, UB, OOB reads |
| **9. Tail-Latency Benchmark** | `B = 64` @ `48 kHz` (`T_budget = 1333 us`) and `96 kHz` (`667 us`): report median, p99, p99.9, max; `p99.9 < 20%` of `T_budget` | Burst spikes, cache thrashing |
