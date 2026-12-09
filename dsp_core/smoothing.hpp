#pragma once

#include <algorithm>
#include <cmath>

namespace dsp_core {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kTwoPi = 6.28318530717958647692;
inline constexpr double kLn2 = 0.693147180559945309417;

[[nodiscard]] inline double flushDenormal(double x) noexcept {
    return (std::abs(x) < 1.0e-24) ? 0.0 : x;
}

[[nodiscard]] inline float flushDenormal(float x) noexcept {
    return (std::abs(x) < 1.0e-20f) ? 0.0f : x;
}

// Sample-rate-invariant 1-pole exponential smoother:
//   alpha = exp(-1 / (max(tau, 1e-4) * fs))
//   y[n]  = alpha * y[n-1] + (1 - alpha) * target
struct OnePoleSmoother {
    double alpha = 0.0;
    double value = 0.0;
    double target = 0.0;

    void prepare(double sampleRate, double tauSec) noexcept {
        const double sr = std::max(sampleRate, 8000.0);
        const double safeTau = std::max(tauSec, 1.0e-4);
        alpha = std::exp(-1.0 / (safeTau * sr));
    }

    void reset(double initialValue) noexcept {
        value = initialValue;
        target = initialValue;
    }

    void setTarget(double newTarget) noexcept {
        target = newTarget;
    }

    [[nodiscard]] double next() noexcept {
        value = flushDenormal(alpha * value + (1.0 - alpha) * target);
        return value;
    }
};

// Smooths frequency in log2 (octave) space so filter sweeps are perceptually uniform.
// Caches the last exp2() output when settled to hoist transcendentals out of steady-state loops.
struct LogFreqSmoother {
    OnePoleSmoother logSmoother{};
    double lastLogVal = 0.0;
    double cachedHz = 1000.0;

    void prepare(double sampleRate, double tauSec) noexcept {
        logSmoother.prepare(sampleRate, tauSec);
    }

    void reset(double freqHz) noexcept {
        cachedHz = std::max(freqHz, 1.0);
        lastLogVal = std::log2(cachedHz);
        logSmoother.reset(lastLogVal);
    }

    void setTarget(double freqHz) noexcept {
        logSmoother.setTarget(std::log2(std::max(freqHz, 1.0)));
    }

    [[nodiscard]] double next() noexcept {
        const double lv = logSmoother.next();
        if (std::abs(lv - lastLogVal) > 1.0e-12) {
            lastLogVal = lv;
            cachedHz = std::exp2(lv);
        }
        return cachedHz;
    }
};

// Sample-rate-invariant 1-pole DC blocker (default fc = 10 Hz):
//   y[n] = x[n] - x[n-1] + R * y[n-1],   R = exp(-2 * pi * fc / fs)
struct DcBlocker {
    double poleR = 0.998;
    double xPrev = 0.0;
    double yPrev = 0.0;

    void prepare(double sampleRate, double cutoffHz = 10.0) noexcept {
        const double sr = std::max(sampleRate, 8000.0);
        poleR = std::exp(-kTwoPi * std::clamp(cutoffHz, 1.0, 100.0) / sr);
    }

    void reset() noexcept {
        xPrev = 0.0;
        yPrev = 0.0;
    }

    [[nodiscard]] double process(double x) noexcept {
        const double y = flushDenormal(x - xPrev + poleR * yPrev);
        xPrev = x;
        yPrev = y;
        return y;
    }
};

// Asymmetric 1-pole envelope follower using the 1 - 1/e time-constant convention.
struct EnvelopeFollower {
    double attCoeff = 0.0;
    double relCoeff = 0.0;
    double state = 0.0;

    void prepare(double sampleRate, double attackSec, double releaseSec) noexcept {
        const double sr = std::max(sampleRate, 8000.0);
        attCoeff = std::exp(-1.0 / (std::max(attackSec, 1.0e-4) * sr));
        relCoeff = std::exp(-1.0 / (std::max(releaseSec, 1.0e-4) * sr));
    }

    void reset() noexcept {
        state = 0.0;
    }

    [[nodiscard]] double process(double x) noexcept {
        const double mag = std::abs(x);
        const double c = (mag > state) ? attCoeff : relCoeff;
        state = flushDenormal(c * state + (1.0 - c) * mag);
        return state;
    }
};

} // namespace dsp_core
