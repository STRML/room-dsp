#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace dsp_core {

// 4-point Cubic Hermite (Catmull-Rom) fractional interpolation:
//   Reconstructs value at offset t in [0, 1) between y0 and y1 using neighbors ym1 and y2.
[[nodiscard]] inline float cubicHermite(float ym1, float y0, float y1, float y2, float t) noexcept {
    const float c0 = y0;
    const float c1 = 0.5f * (y1 - ym1);
    const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
    const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
    return ((c3 * t + c2) * t + c1) * t + c0;
}

// Power-of-two circular delay line with unsigned bitmask wrapping and
// 4-point Cubic Hermite fractional read.
//
// Invariants:
//   - All memory is allocated once in prepare() (never during processBlock()).
//   - Unsigned bitmask wrapping avoids signed modulo UB / negative wrap bugs.
//   - Causal floor: fractional reads enforce delaySamples >= 2.0 so ym1 is strictly causal.
struct CubicDelayLine {
    std::vector<float> buffer;
    uint32_t mask = 0;
    uint32_t writeIdx = 0;
    double maxDelay = 2.0;

    void prepare(size_t maxDelaySamples) {
        size_t size = 16;
        const size_t required = maxDelaySamples + 8;
        while (size < required) {
            size <<= 1;
        }
        buffer.assign(size, 0.0f);
        mask = static_cast<uint32_t>(size - 1);
        writeIdx = 0;
        maxDelay = static_cast<double>(size - 4);
    }

    void reset() noexcept {
        std::fill(buffer.begin(), buffer.end(), 0.0f);
        writeIdx = 0;
    }

    void write(float sample) noexcept {
        writeIdx = (writeIdx + 1u) & mask;
        buffer[writeIdx] = sample;
    }

    // Exact integer delay read (used for PDC dry-path alignment).
    [[nodiscard]] float readInteger(uint32_t delaySamples) const noexcept {
        return buffer[(writeIdx - delaySamples) & mask];
    }

    // Causal 4-point Cubic Hermite fractional read.
    // delaySamples is strictly clamped to [2.0, maxDelay].
    [[nodiscard]] float readFractional(double delaySamples) const noexcept {
        const double clamped = std::clamp(delaySamples, 2.0, maxDelay);
        const uint32_t dInt = static_cast<uint32_t>(clamped);
        const float frac = static_cast<float>(clamped - static_cast<double>(dInt));

        const float ym1 = buffer[(writeIdx - dInt + 1u) & mask];
        const float y0  = buffer[(writeIdx - dInt) & mask];
        const float y1  = buffer[(writeIdx - dInt - 1u) & mask];
        const float y2  = buffer[(writeIdx - dInt - 2u) & mask];
        return cubicHermite(ym1, y0, y1, y2, frac);
    }
};

} // namespace dsp_core
