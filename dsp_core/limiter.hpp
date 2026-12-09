#pragma once

#include "smoothing.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace dsp_core {

// Chapter 7 Stereo-Linked Log-Domain Lookahead Safety Limiter.
//
// Invariants:
//   - Linked stereo detector: d[n] = max(|L[n]|, |R[n]|) preserves stereo imaging.
//   - O(1) amortized sliding-window peak hold via fixed power-of-two circular monotonic deque.
//   - Lookahead buffer sized for 192 kHz (2.0 ms -> 384 samples <= 512 ring capacity).
//   - C^1 quadratic soft knee (default threshold = -1.0 dBFS, knee = 2.0 dB):
//       exact unity (0.00 dB) below T - W/2 = -2.0 dBFS, inf:1 ceiling above T + W/2 = 0.0 dBFS.
//   - Gain reduction smoothed in the dB domain (1 - 1/e ballistics).
//   - Zero heap allocations; safe inside [[clang::nonblocking]] callbacks.
struct LookaheadLimiter {
    static constexpr size_t kRingSize = 512;
    static constexpr uint32_t kMask = static_cast<uint32_t>(kRingSize - 1);
    static constexpr double kLookaheadSec = 0.002; // 2.0 ms (384 smp @ 192 kHz)

    struct DequeNode {
        uint64_t idx = 0;
        double val = 0.0;
    };

    double sampleRate = 48000.0;
    double thresholdDb = -1.0;
    double kneeDb = 2.0;
    double attackSec = 0.00035; // 0.35 ms -> 5.7*tau in 2 ms lookahead (99.7% settled)
    double releaseSec = 0.065;  // 65 ms musical recovery

    double attCoeff = 0.0;
    double relCoeff = 0.0;
    uint32_t lookaheadSamples = 96;

    double smoothGrDb = 0.0;
    uint64_t sampleIndex = 0;

    std::array<float, kRingSize> delayL{};
    std::array<float, kRingSize> delayR{};
    uint32_t writeIdx = 0;

    std::array<DequeNode, kRingSize> deque{};
    uint32_t dqHead = 0;
    uint32_t dqTail = 0;

    [[nodiscard]] int latencySamples() const noexcept {
        return static_cast<int>(lookaheadSamples);
    }

    void prepare(double newSampleRate) noexcept {
        sampleRate = std::max(newSampleRate, 8000.0);
        const uint32_t la = static_cast<uint32_t>(std::round(kLookaheadSec * sampleRate));
        lookaheadSamples = std::clamp(la, 1u, static_cast<uint32_t>(kRingSize - 4));
        attCoeff = std::exp(-1.0 / (std::max(attackSec, 1.0e-4) * sampleRate));
        relCoeff = std::exp(-1.0 / (std::max(releaseSec, 1.0e-4) * sampleRate));
    }

    void reset() noexcept {
        delayL.fill(0.0f);
        delayR.fill(0.0f);
        writeIdx = 0;
        dqHead = 0;
        dqTail = 0;
        smoothGrDb = 0.0;
        sampleIndex = 0;
    }

    // C^1-continuous quadratic soft-knee limiting gain reduction (<= 0 dB).
    [[nodiscard]] double computeGainReductionDb(double peakLin) const noexcept {
        if (peakLin <= 1.0e-9) return 0.0;
        const double xDb = 20.0 * std::log10(peakLin);
        const double halfKnee = 0.5 * kneeDb;
        if (xDb <= thresholdDb - halfKnee) {
            return 0.0;
        }
        if (xDb < thresholdDb + halfKnee && kneeDb > 1.0e-6) {
            const double over = xDb - thresholdDb + halfKnee;
            return -(over * over) / (2.0 * kneeDb);
        }
        return thresholdDb - xDb;
    }

    // Processes one stereo frame in-place with linked gain reduction and O(1) peak hold.
    void processFrame(float& sampleL, float& sampleR) noexcept {
        const double det = static_cast<double>(std::max(std::abs(sampleL), std::abs(sampleR)));

        // Write undelayed input into lookahead ring
        writeIdx = (writeIdx + 1u) & kMask;
        delayL[writeIdx] = sampleL;
        delayR[writeIdx] = sampleR;

        // O(1) amortized monotonic deque update over [sampleIndex - lookaheadSamples .. sampleIndex]
        while (dqHead != dqTail) {
            const uint32_t back = (dqTail - 1u) & kMask;
            if (deque[back].val <= det) {
                dqTail = back;
            } else {
                break;
            }
        }
        deque[dqTail] = DequeNode{sampleIndex, det};
        dqTail = (dqTail + 1u) & kMask;

        while (dqHead != dqTail && deque[dqHead].idx + lookaheadSamples < sampleIndex) {
            dqHead = (dqHead + 1u) & kMask;
        }
        const double heldPeak = (dqHead != dqTail) ? deque[dqHead].val : det;
        ++sampleIndex;

        // dB-domain attack/release smoothing
        const double targetGrDb = computeGainReductionDb(heldPeak);
        const double coeff = (targetGrDb < smoothGrDb) ? attCoeff : relCoeff;
        smoothGrDb = flushDenormal(coeff * smoothGrDb + (1.0 - coeff) * targetGrDb);

        const float gainLin = (smoothGrDb < -1.0e-6)
            ? static_cast<float>(std::pow(10.0, smoothGrDb / 20.0))
            : 1.0f;

        const uint32_t readIdx = (writeIdx - lookaheadSamples) & kMask;
        sampleL = delayL[readIdx] * gainLin;
        sampleR = delayR[readIdx] * gainLin;
    }
};

} // namespace dsp_core
