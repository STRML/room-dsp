#pragma once

#include "smoothing.hpp"
#include <algorithm>
#include <cmath>

namespace dsp_core {

enum class FilterMode : int {
    LowPass = 0,
    BandPass = 1,
    HighPass = 2,
};

// Cytomic / Zavalishin double-precision Topology-Preserving Transform
// Zero-Delay Feedback State Variable Filter (TPT ZDF-SVF).
//
// Equations:
//   g  = tan(pi * clamp(fc, 20, 0.49 * fs) / fs)
//   k  = 1 / clamp(Q, 0.25, 20.0)
//   a1 = 1 / (1 + g * (g + k)),  a2 = g * a1,  a3 = g * a2
//   v3 = v0 - s2
//   v1 = a1 * s1 + a2 * v3            (Bandpass)
//   v2 = s2 + a2 * s1 + a3 * v3       (Lowpass)
//   vhp = v0 - k * v1 - v2            (Highpass)
//   s1 <- 2*v1 - s1,  s2 <- 2*v2 - s2
struct ZdfSvf {
    double s1 = 0.0;
    double s2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
    double a3 = 0.0;
    double k = 1.0;
    double sampleRate = 48000.0;

    void prepare(double newSampleRate) noexcept {
        sampleRate = std::max(newSampleRate, 8000.0);
        setParams(1000.0, 0.7071067811865476);
    }

    void reset() noexcept {
        s1 = 0.0;
        s2 = 0.0;
    }

    void setParams(double cutoffHz, double q) noexcept {
        const double fc = std::clamp(cutoffHz, 20.0, 0.49 * sampleRate);
        const double g = std::tan(kPi * fc / sampleRate);
        k = 1.0 / std::clamp(q, 0.25, 20.0);
        a1 = 1.0 / (1.0 + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    [[nodiscard]] double process(double v0, FilterMode mode) noexcept {
        const double v3 = v0 - s2;
        const double v1 = a1 * s1 + a2 * v3;
        const double v2 = s2 + a2 * s1 + a3 * v3;
        s1 = flushDenormal(2.0 * v1 - s1);
        s2 = flushDenormal(2.0 * v2 - s2);

        switch (mode) {
            case FilterMode::LowPass:  return v2;
            case FilterMode::BandPass: return v1;
            case FilterMode::HighPass: return v0 - k * v1 - v2;
        }
        return v2;
    }
};

} // namespace dsp_core
