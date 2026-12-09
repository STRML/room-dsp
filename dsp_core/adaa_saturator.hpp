#pragma once

#include "halfband_os.hpp"
#include "smoothing.hpp"
#include <algorithm>
#include <cmath>

namespace dsp_core {

// Overflow-proof first antiderivative of tanh(x):
//   F1(x) = ln(cosh(x)) = |x| + log1p(exp(-2 * |x|)) - ln(2)
// Safe for all finite IEEE-754 doubles (never calls cosh(x), which overflows at |x| > 89 in float / 709 in double).
[[nodiscard]] inline double adaaTanhF1(double x) noexcept {
    const double ax = std::abs(x);
    if (ax > 18.5) {
        return ax - kLn2; // exp(-2*ax) < 1e-16 (below IEEE-754 double mantissa epsilon)
    }
    return ax + std::log1p(std::exp(-2.0 * ax)) - kLn2;
}

// 8x oversampled, level-normalized first-order ADAA tanh saturator ("VHS / I DID NAAAHT").
//
// Contract:
//   - Latency is strictly constant kLatencySamples (39 samples at 1x) regardless of drive.
//   - At driveNorm == 0 and vhsBias == 0: exact linear unity pass-through (headroom >= +24 dBFS).
//   - For driveNorm in [0.05, 1.0]: g = 1 + 7*driveNorm in [1.35, 8.0],
//       f(u, g) = tanh(g * (u + bias)) / tanh(g)
//     integrated analytically via ADAA1 at 8x sample rate.
//   - Smoothly blends linear -> ADAA1 over driveNorm in [0, 0.05] with zero step clicks.
//   - Sample-rate-invariant 10 Hz DC blocker removes even-harmonic DC offset whenever bias > 0.
struct AdaaSaturator {
    static constexpr int kLatencySamples = Oversampler8x::kLatencySamples;

    Oversampler8x oversampler{};
    DcBlocker dcBlocker{};
    double xPrev = 0.0;
    double f1Prev = 0.0;

    void prepare(double sampleRate) noexcept {
        dcBlocker.prepare(sampleRate, 10.0);
    }

    void reset() noexcept {
        oversampler.reset();
        dcBlocker.reset();
        xPrev = 0.0;
        f1Prev = adaaTanhF1(0.0);
    }

    [[nodiscard]] double processSample(double x, double driveNorm, double vhsBias) noexcept {
        const double d = std::clamp(driveNorm, 0.0, 1.0);
        const double bias = std::clamp(vhsBias, 0.0, 0.35);
        const double g = 1.0 + 7.0 * d;
        const double invTanhG = 1.0 / std::tanh(g);
        const double satBlend = std::clamp(d / 0.05, 0.0, 1.0);
        const double dcBlend = std::clamp(bias / 0.02, 0.0, 1.0);

        const double osOut = oversampler.processSample(x, [&](double u) noexcept -> double {
            const double driven = g * (u + bias);
            const double f1Now = adaaTanhF1(driven);
            const double delta = driven - xPrev;
            double adaaOut = 0.0;
            if (std::abs(delta) > 1.0e-6) {
                adaaOut = (f1Now - f1Prev) / delta;
            } else {
                adaaOut = std::tanh(0.5 * (driven + xPrev));
            }
            xPrev = driven;
            f1Prev = f1Now;

            const double sat = adaaOut * invTanhG;
            return (1.0 - satBlend) * u + satBlend * sat;
        });

        const double dcBlocked = dcBlocker.process(osOut);
        return (1.0 - dcBlend) * osOut + dcBlend * dcBlocked;
    }

    // Reference naive un-oversampled waveshaper used ONLY by the Gate 0
    // baseline-failure test to prove the verification harness catches aliasing.
    [[nodiscard]] static double processNaiveUnoversampled(double x, double driveNorm) noexcept {
        const double g = 1.0 + 7.0 * std::clamp(driveNorm, 0.0, 1.0);
        return std::tanh(g * x) / std::tanh(g);
    }
};

} // namespace dsp_core
