#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace dsp_core {

// Linear-phase polyphase half-band FIR resampler (2x up / 2x down).
//
// For a half-band FIR of length N = 4*M - 1 (half-index H = 2*M - 1, odd):
//   - Center tap h[H] = 0.5
//   - Non-zero symmetric taps at even indices 2*m and (N - 1 - 2*m), m = 0..M-1
//   - All other odd-index taps are identically zero.
//
// Up2 (zero-stuffed with 2x gain for unity DC):
//   y[2n]   = 2 * sum_{m=0}^{M-1} taps[m] * (x[n - m] + x[n - (2*M - 1 - m)])
//   y[2n+1] = x[n - (M - 1)]
//   Impulse delay = H samples at 2x rate.
//
// Down2 (evaluated at even 2x index 2n so Up2 -> Down2 peaks at exact integer n = H):
//   z[n] = 0.5 * in1[n - M] + sum_{m=0}^{M-1} taps[m] * (in0[n - m] + in0[n - (2*M - 1 - m)])
//   Impulse delay = H samples at 2x rate.
template <size_t NumPairs, size_t RingSize>
struct HalfBandStage {
    static_assert((RingSize & (RingSize - 1)) == 0, "RingSize must be power of two");
    static_assert(RingSize > 2 * NumPairs + 2, "RingSize too small");

    static constexpr uint32_t kMask = static_cast<uint32_t>(RingSize - 1);

    std::array<double, NumPairs> taps{};
    std::array<double, RingSize> upHist{};
    std::array<double, RingSize> downEvenHist{};
    std::array<double, RingSize> downOddHist{};
    uint32_t upIdx = 0;
    uint32_t downIdx = 0;

    explicit constexpr HalfBandStage(const std::array<double, NumPairs>& halfTaps) noexcept
        : taps(halfTaps) {}

    void reset() noexcept {
        upHist.fill(0.0);
        downEvenHist.fill(0.0);
        downOddHist.fill(0.0);
        upIdx = 0;
        downIdx = 0;
    }

    void processUp(double x, double& out0, double& out1) noexcept {
        upIdx = (upIdx + 1u) & kMask;
        upHist[upIdx] = x;

        double acc = 0.0;
        constexpr uint32_t maxTap = static_cast<uint32_t>(2 * NumPairs - 1);
        for (uint32_t m = 0; m < static_cast<uint32_t>(NumPairs); ++m) {
            const double a = upHist[(upIdx - m) & kMask];
            const double b = upHist[(upIdx - (maxTap - m)) & kMask];
            acc += taps[m] * (a + b);
        }
        out0 = 2.0 * acc;
        out1 = upHist[(upIdx - static_cast<uint32_t>(NumPairs - 1)) & kMask];
    }

    [[nodiscard]] double processDown(double in0, double in1) noexcept {
        downIdx = (downIdx + 1u) & kMask;
        downEvenHist[downIdx] = in0;
        downOddHist[downIdx] = in1;

        double acc = 0.5 * downOddHist[(downIdx - static_cast<uint32_t>(NumPairs)) & kMask];
        constexpr uint32_t maxTap = static_cast<uint32_t>(2 * NumPairs - 1);
        for (uint32_t m = 0; m < static_cast<uint32_t>(NumPairs); ++m) {
            const double a = downEvenHist[(downIdx - m) & kMask];
            const double b = downEvenHist[(downIdx - (maxTap - m)) & kMask];
            acc += taps[m] * (a + b);
        }
        return acc;
    }
};

// Cascaded 8x linear-phase half-band oversampler.
//   Stage 1 (1x <-> 2x): 63-tap Kaiser (beta=9.5), PB ripple 0.00018 dB, SB -93.8 dB
//   Stage 2 (2x <-> 4x): 23-tap Kaiser (beta=9.5), PB ripple 0.00019 dB, SB -93.2 dB
//   Stage 3 (4x <-> 8x): 19-tap Kaiser (beta=9.5), PB ripple 0.00034 dB, SB -88.3 dB
//   Each stage runs sequentially as a single instance over all samples of its rate.
//   A 2-sample alignment pad at 8x gives exact integer round-trip latency at every decimator:
//     Stage 3: (9 + 2 + 9) / 2 = 10 at 4x
//     Stage 2: (11 + 10 + 11) / 2 = 16 at 2x
//     Stage 1: (31 + 16 + 31) / 2 = 39 exact integer samples at 1x.
struct Oversampler8x {
    static constexpr int kLatencySamples = 39;

    static constexpr std::array<double, 16> kStage1Taps = {
        -5.8557934622989214e-06,  4.0973851583159060e-05,
        -1.3628768896457955e-04,  3.4474585471481361e-04,
        -7.4413425199552419e-04,  1.4415046445459855e-03,
        -2.5776131710056119e-03,  4.3332570824128232e-03,
        -6.9422142237449596e-03,  1.0721556781651672e-02,
        -1.6145142094445578e-02,  2.4030030456864658e-02,
        -3.6061474454714436e-02,  5.6598760822467710e-02,
        -1.0172185471382915e-01,  3.1682374689792131e-01,
    };

    static constexpr std::array<double, 6> kStage2Taps = {
        -1.6502724867215495e-05,  8.3217520575731352e-04,
        -5.9274143940519497e-03,  2.3930576217720829e-02,
        -7.5504251057185154e-02,  3.0668541675262628e-01,
    };

    static constexpr std::array<double, 5> kStage3Taps = {
         2.0169360269125421e-05, -1.6982020257157913e-03,
         1.4124851725966663e-02, -6.3523868376087436e-02,
         3.0107704931556739e-01,
    };

    HalfBandStage<16, 64> stage1{kStage1Taps};
    HalfBandStage<6, 32> stage2{kStage2Taps};
    HalfBandStage<5, 32> stage3{kStage3Taps};
    double alignZ1 = 0.0;
    double alignZ2 = 0.0;

    void reset() noexcept {
        stage1.reset();
        stage2.reset();
        stage3.reset();
        alignZ1 = 0.0;
        alignZ2 = 0.0;
    }

    template <typename KernelFn>
    [[nodiscard]] double processSample(double x, KernelFn&& kernelAt8x) noexcept {
        double s2[2];
        stage1.processUp(x, s2[0], s2[1]);

        double s4[4];
        stage2.processUp(s2[0], s4[0], s4[1]);
        stage2.processUp(s2[1], s4[2], s4[3]);

        double s8[8];
        stage3.processUp(s4[0], s8[0], s8[1]);
        stage3.processUp(s4[1], s8[2], s8[3]);
        stage3.processUp(s4[2], s8[4], s8[5]);
        stage3.processUp(s4[3], s8[6], s8[7]);

        // Run nonlinear kernel at 8x, followed by exact 2-sample alignment pad.
        double y8[8];
        for (int i = 0; i < 8; ++i) {
            const double processed = kernelAt8x(s8[i]);
            y8[i] = alignZ2;
            alignZ2 = alignZ1;
            alignZ1 = processed;
        }

        double d4[4];
        d4[0] = stage3.processDown(y8[0], y8[1]);
        d4[1] = stage3.processDown(y8[2], y8[3]);
        d4[2] = stage3.processDown(y8[4], y8[5]);
        d4[3] = stage3.processDown(y8[6], y8[7]);

        const double d2a = stage2.processDown(d4[0], d4[1]);
        const double d2b = stage2.processDown(d4[2], d4[3]);
        return stage1.processDown(d2a, d2b);
    }
};

} // namespace dsp_core
