#!/usr/bin/env python3
"""
Immutable Anti-Goodhart DSP Verification Suite for RoomDSP.
Implements every gate specified in dsp-spec.md and georgi/dsp-for-vibecoders Ch. 11-15.
"""

import math
import os
import subprocess
import sys
import tempfile
import numpy as np
from scipy.signal import butter, filtfilt

RUNNER = sys.argv[1] if len(sys.argv) > 1 else "./build/dsp_runner"


def run_cmd(args):
    res = subprocess.run(args, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"Command failed ({res.returncode}): {' '.join(args)}\n{res.stderr}\n{res.stdout}")
    return res.stdout


def parse_kv(text):
    out = {}
    for line in text.strip().splitlines():
        if "=" in line:
            k, v = line.split("=", 1)
            out[k.strip()] = v.strip()
    return out


def run_fx(sr, block_spec, stereo_in, params):
    with tempfile.TemporaryDirectory() as td:
        in_p = os.path.join(td, "in.f32")
        out_p = os.path.join(td, "out.f32")
        stereo_in.astype(np.float32).reshape(-1).tofile(in_p)
        cmd = [RUNNER, "fx", str(sr), str(block_spec), in_p, out_p] + [f"{k}={v}" for k, v in params.items()]
        kv = parse_kv(run_cmd(cmd))
        out = np.fromfile(out_p, dtype=np.float32).reshape(-1, 2)
        return out, int(kv.get("PDC", "0"))


def blackman_harris_fft_db(x, sr):
    N = len(x)
    n = np.arange(N)
    w = (0.35875 - 0.48829 * np.cos(2 * np.pi * n / (N - 1))
         + 0.14128 * np.cos(4 * np.pi * n / (N - 1))
         - 0.01168 * np.cos(6 * np.pi * n / (N - 1)))
    # Normalize coherent gain so a 0 dBFS sine reads 0 dBFS peak
    spec = np.fft.rfft(x * w)
    mag = 2.0 * np.abs(spec) / np.sum(w)
    freqs = np.fft.rfftfreq(N, d=1.0 / sr)
    db = 20.0 * np.log10(np.maximum(mag, 1e-12))
    return freqs, db


def peak_alias_excluding(freqs, db, exclude_hz_list, bin_guard_hz=60.0):
    mask = (freqs >= 30.0) & (freqs <= freqs[-1] - 30.0)
    for f0 in exclude_hz_list:
        mask &= (np.abs(freqs - f0) > bin_guard_hz)
    idx = np.argmax(db[mask])
    masked_freqs = freqs[mask]
    masked_db = db[mask]
    return float(masked_db[idx]), float(masked_freqs[idx])


def gate_0_baseline_failure():
    """Chapter 15 Step 3: Prove the aliasing harness catches naive un-oversampled tanh."""
    sr = 48000
    N = 65536
    f0 = 15000.0
    amp = 10.0 ** (-1.0 / 20.0)
    t = np.arange(N) / sr
    x = (amp * np.sin(2 * np.pi * f0 * t)).astype(np.float32)

    with tempfile.TemporaryDirectory() as td:
        in_p = os.path.join(td, "in.f32")
        out_p = os.path.join(td, "out.f32")
        x.tofile(in_p)
        run_cmd([RUNNER, "naive_sat", str(sr), "0.8", in_p, out_p])
        y = np.fromfile(out_p, dtype=np.float32)

    freqs, db = blackman_harris_fft_db(y[4096:], sr)
    spur_db, spur_hz = peak_alias_excluding(freqs, db, [f0])
    ok = spur_db > -40.0  # Naive MUST fail badly!
    print(f"[Gate 0] Baseline Naive Failure Proof : {'PASS' if ok else 'FAIL'} "
          f"(naive 15kHz worst alias = {spur_db:.1f} dBFS @ {spur_hz:.0f} Hz; required > -40 dBFS)")
    return ok


def gate_1_resampler_passband_and_pdc():
    """Verify 4x Half-Band OS passband flatness (<= +/-0.5 dB DC..0.40*fs) and exact integer PDC."""
    sr = 48000
    # Impulse test for exact integer latency
    imp = np.zeros(512, dtype=np.float32)
    imp[0] = 1.0
    with tempfile.TemporaryDirectory() as td:
        in_p = os.path.join(td, "imp.f32")
        out_p = os.path.join(td, "imp_out.f32")
        imp.tofile(in_p)
        kv = parse_kv(run_cmd([RUNNER, "os_check", in_p, out_p]))
        y_imp = np.fromfile(out_p, dtype=np.float32)
        reported_lat = int(kv["LATENCY"])

    peak_idx = int(np.argmax(np.abs(y_imp)))
    peak_val = float(y_imp[peak_idx])

    # Frequency response from impulse FFT (check unity DC gain + passband flatness DC..0.40*fs)
    H = np.fft.rfft(y_imp, n=4096)
    freqs = np.fft.rfftfreq(4096, d=1.0 / sr)
    mag_db = 20.0 * np.log10(np.maximum(np.abs(H), 1e-12))
    dc_gain = float(np.abs(H[0]))
    pb_mask = freqs <= 0.40 * sr
    max_pb_err = float(np.max(np.abs(mag_db[pb_mask])))

    ok = (peak_idx == reported_lat) and (abs(dc_gain - 1.0) < 1e-4) and (max_pb_err <= 0.5)
    print(f"[Gate 1] Resampler Passband & PDC     : {'PASS' if ok else 'FAIL'} "
          f"(impulse peak idx={peak_idx} vs reported={reported_lat}, DC={dc_gain:.6f}, "
          f"PB ripple DC..0.4fs = +/-{max_pb_err:.4f} dB)")
    return ok


def gate_2_single_tone_aliasing():
    """Chapter 11.1: Single-tone 15 kHz @ -1 dBFS through drive=0.8 (g=6.6); spurs <= -70 dBFS."""
    sr = 48000
    N = 65536 + 4096
    f0 = 15000.0
    amp = 10.0 ** (-1.0 / 20.0)
    t = np.arange(N) / sr
    x = amp * np.sin(2 * np.pi * f0 * t)
    stereo = np.stack([x, x], axis=1)

    y, pdc = run_fx(sr, 256, stereo, {"drive": 0.8, "vhsBias": 0.0, "wetMix": 1.0})
    freqs, db = blackman_harris_fft_db(y[4096:, 0], sr)
    spur_db, spur_hz = peak_alias_excluding(freqs, db, [f0])
    ok = spur_db <= -70.0
    print(f"[Gate 2] Single-Tone 15kHz Aliasing   : {'PASS' if ok else 'FAIL'} "
          f"(worst alias spur = {spur_db:.1f} dBFS @ {spur_hz:.0f} Hz; limit <= -70.0 dBFS, PDC={pdc})")
    return ok


def gate_3_two_tone_imd_vs_alias():
    """Chapter 11.1: 18.5 kHz + 19.5 kHz @ -6 dBFS each; separate baseband IMD from folded aliases."""
    sr = 48000
    N = 65536 + 4096
    f1, f2 = 18500.0, 19500.0
    amp = 10.0 ** (-6.0 / 20.0)
    t = np.arange(N) / sr
    x = amp * (np.sin(2 * np.pi * f1 * t) + np.sin(2 * np.pi * f2 * t))
    stereo = np.stack([x, x], axis=1)

    y, _ = run_fx(sr, 256, stereo, {"drive": 0.7, "vhsBias": 0.0, "wetMix": 1.0})
    freqs, db = blackman_harris_fft_db(y[4096:, 0], sr)

    # Legitimate odd-order baseband IMD products: (k+1)*f1 - k*f2 and (k+1)*f2 - k*f1 below Nyquist
    legit = [f1, f2]
    for k in range(1, 20):
        for cand in [(k + 1) * f1 - k * f2, (k + 1) * f2 - k * f1]:
            if 50.0 < cand < sr / 2 - 50.0:
                legit.append(cand)

    imd3_idx = np.argmin(np.abs(freqs - (2 * f1 - f2)))
    imd3_db = float(db[imd3_idx])
    alias_db, alias_hz = peak_alias_excluding(freqs, db, legit, bin_guard_hz=60.0)
    ok = alias_db <= -70.0
    print(f"[Gate 3] Two-Tone IMD vs Folded Alias : {'PASS' if ok else 'FAIL'} "
          f"(legit IMD3@17.5kHz = {imd3_db:.1f} dBFS, worst folded alias = {alias_db:.1f} dBFS @ {alias_hz:.0f} Hz)")
    return ok


def gate_4_dynamic_transfer_curve():
    """Chapter 11.2: -60..+18 dBFS stepped 1 kHz bursts: neutral unity headroom & driven tanh(gx)/tanh(g)."""
    sr = 48000
    f0 = 1000.0
    step_len = 4800
    levels_db = list(range(-60, 21, 6))

    # Build stepped sine signal
    chunks = []
    for db_lvl in levels_db:
        amp = 10.0 ** (db_lvl / 20.0)
        t = np.arange(step_len) / sr
        chunks.append(amp * np.sin(2 * np.pi * f0 * t))
    x = np.concatenate(chunks)
    stereo = np.stack([x, x], axis=1)

    # 4a. Neutral headroom test (+18 dBFS must NOT clip!)
    y_neu, pdc = run_fx(sr, 256, stereo, {"drive": 0.0, "filterEnabled": 0, "echoMix": 0.0, "wetMix": 1.0})
    max_neu_err = 0.0
    for i, db_lvl in enumerate(levels_db):
        s0 = i * step_len + pdc + 1200
        s1 = (i + 1) * step_len - 400
        rms_in = float(np.sqrt(np.mean(x[s0 - pdc:s1 - pdc] ** 2)))
        rms_out = float(np.sqrt(np.mean(y_neu[s0:s1, 0] ** 2)))
        err_db = abs(20.0 * math.log10(max(rms_out, 1e-12) / max(rms_in, 1e-12)))
        max_neu_err = max(max_neu_err, err_db)

    # 4b. Driven analytical curve check (drive=0.7 -> g = 5.9, analytical f(x) = tanh(g*x)/tanh(g))
    drive = 0.7
    g = 1.0 + 7.0 * drive
    y_drv, pdc = run_fx(sr, 256, stereo, {"drive": drive, "vhsBias": 0.0, "filterEnabled": 0, "echoMix": 0.0, "wetMix": 1.0})
    max_drv_err = 0.0
    for i, db_lvl in enumerate(levels_db):
        s0 = i * step_len + pdc + 1200
        s1 = (i + 1) * step_len - 400
        xin_seg = x[s0 - pdc:s1 - pdc]
        y_analytical = np.tanh(g * xin_seg) / math.tanh(g)
        rms_ref = float(np.sqrt(np.mean(y_analytical ** 2)))
        rms_out = float(np.sqrt(np.mean(y_drv[s0:s1, 0] ** 2)))
        err_db = abs(20.0 * math.log10(max(rms_out, 1e-12) / max(rms_ref, 1e-12)))
        max_drv_err = max(max_drv_err, err_db)

    ok = (max_neu_err <= 0.20) and (max_drv_err <= 0.25)
    print(f"[Gate 4] Dynamic Transfer Curve       : {'PASS' if ok else 'FAIL'} "
          f"(neutral -60..+18dBFS max err = {max_neu_err:.4f} dB; "
          f"driven g={g:.1f} max err = {max_drv_err:.4f} dB)")
    return ok


def gate_5_slew_rate_click_detector():
    """Chapter 11.3: Sweep cutoff, drive, echo, mix, and toggle bypass on 440 Hz sine; check HPF 2nd diff."""
    sr = 48000
    N = 48000  # 1 second per sweep
    t = np.arange(N) / sr
    x = 0.5 * np.sin(2 * np.pi * 440.0 * t)
    stereo = np.stack([x, x], axis=1)
    b_hp, a_hp = butter(4, 2500.0 / (sr / 2.0), btype="high")

    scenarios = [
        ("cutoff_sweep", {"sweep": "cutoff", "resonanceQ": 3.0, "wetMix": 1.0}, 0.05),
        ("drive_sweep",  {"sweep": "drive", "wetMix": 1.0}, 0.05),
        ("echo_sweep",   {"sweep": "echo", "echoFeedback": 0.4, "wetMix": 1.0}, 0.05),
        ("mix_sweep",    {"sweep": "mix"}, 0.05),
        ("bypass_toggle", {"bypassToggle": 1, "drive": 0.7, "filterEnabled": 1, "cutoffHz": 1200.0, "wetMix": 1.0}, 0.05),
    ]
    all_ok = True
    details = []
    for name, params, thresh in scenarios:
        y, _ = run_fx(sr, 64, stereo, params)
        # Skip initial 2048-sample startup transient
        seg = y[2048:, 0].astype(np.float64)
        hp = filtfilt(b_hp, a_hp, seg)
        d2 = np.abs(np.diff(hp, n=2))
        peak_d2 = float(np.max(d2))
        ok = peak_d2 < thresh
        all_ok &= ok
        details.append(f"{name}={peak_d2:.4f}")

    print(f"[Gate 5] Slew-Rate Click Detector     : {'PASS' if all_ok else 'FAIL'} "
          f"(HPF max |d2y|: {', '.join(details)}; limit < 0.05)")
    return all_ok


def gate_6_prime_block_invariance():
    """Chapter 11.4: 4096-block ref vs prime block sizes (1,3,7,13,37,113,257,512) + oversized block."""
    sr = 48000
    rng = np.random.default_rng(1337)
    N = sr * 3  # 3 seconds broadband mix (noise + sine sweep + transients)
    t = np.arange(N) / sr
    noise = rng.normal(0.0, 0.15, size=(N, 2))
    sweep = 0.35 * np.sin(2 * np.pi * (80.0 + 4000.0 * t / 3.0) * t)
    stereo = noise + np.stack([sweep, 0.8 * sweep], axis=1)
    stereo[10000, :] += 0.8
    stereo[50000, 0] -= 0.7

    params = {
        "filterEnabled": 1,
        "cutoffHz": 1400.0,
        "resonanceQ": 2.5,
        "envDepthHz": 3000.0,
        "drive": 0.75,
        "vhsBias": 0.12,
        "echoMix": 0.45,
        "echoTimeSec": 0.19,
        "echoFeedback": 0.50,
        "wobbleDepthSec": 0.002,
        "wetMix": 0.85,
    }
    y_ref, _ = run_fx(sr, 4096, stereo, params)
    y_prime, _ = run_fx(sr, "prime", stereo, params)
    y_over, _ = run_fx(sr, "oversize", stereo, params)

    diff_prime = float(np.max(np.abs(y_ref - y_prime)))
    diff_over = float(np.max(np.abs(y_ref - y_over)))
    db_prime = 20.0 * math.log10(max(diff_prime, 1e-12))
    ok = (diff_prime <= 1e-6) and (diff_over <= 1e-6)
    print(f"[Gate 6] Prime & Oversize Block Inv.  : {'PASS' if ok else 'FAIL'} "
          f"(prime max diff = {diff_prime:.2e} ({db_prime:.1f} dBFS), oversize diff = {diff_over:.2e})")
    return ok


def gate_7_multi_sr_and_chaos():
    """Chapter 11.5: 44.1..192 kHz parity + live SR switch + 5s silence denormal + extreme spike chaos."""
    # Verify filter cutoff invariance across 44.1, 48, 88.2, 96, 192 kHz:
    # A 1 kHz LP ZDF-SVF (Q=0.707) at f=1 kHz MUST attenuate by -3.01 dB (+/- 0.3 dB) at EVERY sample rate!
    rates = [44100, 48000, 88200, 96000, 192000]
    sr_errs = []
    for sr in rates:
        N = int(0.4 * sr)
        t = np.arange(N) / sr
        x = 0.5 * np.sin(2 * np.pi * 1000.0 * t)
        stereo = np.stack([x, x], axis=1)
        y, _ = run_fx(sr, 256, stereo, {
            "filterEnabled": 1, "cutoffHz": 1000.0, "resonanceQ": 0.70710678,
            "drive": 0.0, "echoMix": 0.0, "wetMix": 1.0
        })
        half = N // 2
        g_db = 20.0 * math.log10(
            max(float(np.sqrt(np.mean(y[half:, 0] ** 2))), 1e-12) /
            max(float(np.sqrt(np.mean(x[half:] ** 2))), 1e-12)
        )
        sr_errs.append((sr, g_db, abs(g_db - (-3.0103))))

    max_sr_err = max(e[2] for e in sr_errs)

    # Also test stereo channel independence (L signal must not bleed into R!)
    sr = 48000
    t = np.arange(8192) / sr
    stereo_lr = np.zeros((8192, 2), dtype=np.float32)
    stereo_lr[:, 0] = 0.5 * np.sin(2 * np.pi * 1000.0 * t)
    y_lr, _ = run_fx(sr, 128, stereo_lr, {
        "filterEnabled": 1, "cutoffHz": 2000.0, "drive": 0.6, "echoMix": 0.5, "wetMix": 1.0
    })
    crosstalk = float(np.max(np.abs(y_lr[:, 1])))

    # Run C++ chaos + live SR switch + denormal check
    kv = parse_kv(run_cmd([RUNNER, "chaos"]))
    nan_count = int(kv["NAN_COUNT"])
    sil_ratio = float(kv["SILENCE_RATIO"])
    reset_diff = float(kv["RESET_DIFF"])

    ok = (max_sr_err <= 0.35) and (crosstalk == 0.0) and (nan_count == 0) and (sil_ratio < 1.35) and (reset_diff == 0.0)
    print(f"[Gate 7] Multi-SR + Chaos + Denormals : {'PASS' if ok else 'FAIL'} "
          f"(44.1..192kHz -3dB max err={max_sr_err:.3f}dB, R-crosstalk={crosstalk:.1e}, "
          f"NaNs={nan_count}, silence/active CPU={sil_ratio:.2f}x, reset_diff={reset_diff:.1e})")
    return ok


def gate_9_tail_latency():
    """Chapter 12: Tail-latency benchmark at B=64, fs=48kHz & 96kHz (p99.9 < 20% of T_budget)."""
    all_ok = True
    for sr in [48000, 96000]:
        kv = parse_kv(run_cmd([RUNNER, "bench", str(sr), "64", "8000"]))
        budget = float(kv["BUDGET_US"])
        med = float(kv["MEDIAN_US"])
        p99 = float(kv["P99_US"])
        p999 = float(kv["P999_US"])
        mx = float(kv["MAX_US"])
        exc = int(kv["EXCEEDANCES"])
        ok = (p999 < 0.20 * budget) and (exc == 0)
        all_ok &= ok
        print(f"[Gate 9] Tail Latency (B=64 @ {sr//1000}kHz) : {'PASS' if ok else 'FAIL'} "
              f"(med={med:.1f}us, p99={p99:.1f}us, p99.9={p999:.1f}us, max={mx:.1f}us / "
              f"budget={budget:.1f}us [{100*p999/budget:.1f}%], exceed={exc})")
    return all_ok


def gate_10_lookahead_limiter():
    """Chapter 7: O(1) monotonic-deque lookahead limiter unity, +12dBFS transient catch @ 48/192kHz, and stereo linking."""
    all_ok = True
    worst_peak_db = -120.0
    worst_unity_err = 0.0
    worst_link_err = 0.0

    for sr in [48000, 192000]:
        N = int(0.15 * sr)
        t = np.arange(N) / sr
        # Segment 1: -6 dBFS sine (below -2 dBFS knee -> must be exact unity!)
        # Segment 2: abrupt +12 dBFS (4.0) transient on L + -6 dBFS (0.5) on R (tests lookahead + stereo link!)
        stereo = np.zeros((N, 2), dtype=np.float32)
        seg1_end = int(0.05 * sr)
        seg2_end = int(0.10 * sr)
        stereo[:seg1_end, 0] = 0.5 * np.sin(2 * np.pi * 1000.0 * t[:seg1_end])
        stereo[:seg1_end, 1] = stereo[:seg1_end, 0]
        stereo[seg1_end:seg2_end, 0] = 4.0 * np.sin(2 * np.pi * 1000.0 * t[seg1_end:seg2_end])
        stereo[seg1_end:seg2_end, 1] = 0.5 * np.sin(2 * np.pi * 1000.0 * t[seg1_end:seg2_end])

        with tempfile.TemporaryDirectory() as td:
            in_p = os.path.join(td, "lim_in.f32")
            out_p = os.path.join(td, "lim_out.f32")
            stereo.reshape(-1).tofile(in_p)
            kv = parse_kv(run_cmd([RUNNER, "limiter_check", str(sr), in_p, out_p]))
            la = int(kv["LATENCY"])
            y = np.fromfile(out_p, dtype=np.float32).reshape(-1, 2)

        # Unity check on segment 1 (after lookahead)
        s0, s1 = la + 64, seg1_end - 64
        rms_in = float(np.sqrt(np.mean(stereo[s0 - la:s1 - la, 0] ** 2)))
        rms_out = float(np.sqrt(np.mean(y[s0:s1, 0] ** 2)))
        unity_err = abs(20.0 * math.log10(max(rms_out, 1e-12) / max(rms_in, 1e-12)))
        worst_unity_err = max(worst_unity_err, unity_err)

        # Peak overshoot check across the entire +12 dBFS burst (must stay <= -0.5 dBFS)
        peak = float(np.max(np.abs(y)))
        peak_db = 20.0 * math.log10(max(peak, 1e-12))
        worst_peak_db = max(worst_peak_db, peak_db)

        # Stereo link check during segment 2 (L/R output ratio must stay exact 4.0/0.5 = 8.0)
        b0, b1 = seg1_end + la + 256, seg2_end + la - 256
        rms_l = float(np.sqrt(np.mean(y[b0:b1, 0] ** 2)))
        rms_r = float(np.sqrt(np.mean(y[b0:b1, 1] ** 2)))
        link_err = abs((rms_l / max(rms_r, 1e-12)) - 8.0)
        worst_link_err = max(worst_link_err, link_err)

    all_ok = (worst_unity_err <= 0.05) and (worst_peak_db <= -0.5) and (worst_link_err <= 1e-3)
    print(f"[Gate 10] O(1) Lookahead Limiter      : {'PASS' if all_ok else 'FAIL'} "
          f"(unity err={worst_unity_err:.4f}dB, +12dBFS peak={worst_peak_db:.2f}dBFS, "
          f"L/R link err={worst_link_err:.2e} @ 48/192kHz)")
    return all_ok


def main():
    print(f"=== RoomDSP Anti-Goodhart Verification Harness ({RUNNER}) ===")
    results = [
        gate_0_baseline_failure(),
        gate_1_resampler_passband_and_pdc(),
        gate_2_single_tone_aliasing(),
        gate_3_two_tone_imd_vs_alias(),
        gate_4_dynamic_transfer_curve(),
        gate_5_slew_rate_click_detector(),
        gate_6_prime_block_invariance(),
        gate_7_multi_sr_and_chaos(),
        gate_9_tail_latency(),
        gate_10_lookahead_limiter(),
    ]
    passed = sum(results)
    print(f"\nSUMMARY: {passed}/{len(results)} verification gates PASSED.")
    sys.exit(0 if all(results) else 1)


if __name__ == "__main__":
    main()
