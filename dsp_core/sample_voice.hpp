#pragma once

#include "cubic_delay.hpp"
#include "smoothing.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace dsp_core {

struct SampleView {
    const float* data = nullptr;
    size_t numFrames = 0;
    double sampleRate = 48000.0;
};

// 4-voice polyphonic varispeed sampler with Cubic Hermite interpolation,
// click-free parallel steal tails, and crossfaded micro-loop freeze ("TEAR ME APART").
struct SamplerBank {
    static constexpr size_t kMaxSlots = 8;
    static constexpr size_t kMaxVoices = 4;

    struct Voice {
        bool active = false;
        bool releasing = false;
        int slotIndex = -1;
        uint64_t age = 0;
        double playhead = 0.0;
        double gain = 1.0;
        double env = 0.0;
        double releaseStep = 0.0;

        // Micro-loop freeze state (in source sample frames)
        bool loopLatched = false;
        double loopStart = 0.0;
        double loopLen = 4096.0;
    };

    struct StealTail {
        bool active = false;
        int slotIndex = -1;
        double playhead = 0.0;
        double gain = 0.0;
        double fadeGain = 0.0;
        double fadeStep = 0.0;
    };

    std::array<SampleView, kMaxSlots> slots{};
    std::array<Voice, kMaxVoices> voices{};
    std::array<StealTail, kMaxVoices> stealTails{};

    double sampleRate = 48000.0;
    uint64_t triggerCounter = 0;
    bool prevFreeze = false;

    void prepare(double newSampleRate) noexcept {
        sampleRate = std::max(newSampleRate, 8000.0);
    }

    void reset() noexcept {
        for (auto& v : voices) v = Voice{};
        for (auto& t : stealTails) t = StealTail{};
        triggerCounter = 0;
        prevFreeze = false;
    }

    void setSlot(size_t index, SampleView view) noexcept {
        if (index < kMaxSlots) {
            slots[index] = view;
        }
    }

    [[nodiscard]] static float readSampleCubic(const SampleView& s, double pos) noexcept {
        if (s.data == nullptr || s.numFrames < 4) return 0.0f;
        const double maxIdx = static_cast<double>(s.numFrames - 1);
        if (pos < 0.0 || pos >= maxIdx) return 0.0f;

        const size_t i0 = static_cast<size_t>(pos);
        const float frac = static_cast<float>(pos - static_cast<double>(i0));
        const size_t im1 = (i0 > 0) ? (i0 - 1) : 0;
        const size_t i1 = std::min(i0 + 1, s.numFrames - 1);
        const size_t i2 = std::min(i0 + 2, s.numFrames - 1);
        return cubicHermite(s.data[im1], s.data[i0], s.data[i1], s.data[i2], frac);
    }

    void trigger(int slotIndex, double velocity = 1.0) noexcept {
        if (slotIndex < 0 || static_cast<size_t>(slotIndex) >= kMaxSlots) return;
        const auto& s = slots[static_cast<size_t>(slotIndex)];
        if (s.data == nullptr || s.numFrames < 4) return;

        // Pick an inactive voice first; otherwise steal oldest releasing, else oldest active.
        size_t chosen = kMaxVoices;
        for (size_t i = 0; i < kMaxVoices; ++i) {
            if (!voices[i].active) {
                chosen = i;
                break;
            }
        }
        if (chosen == kMaxVoices) {
            uint64_t bestAge = UINT64_MAX;
            bool foundReleasing = false;
            for (size_t i = 0; i < kMaxVoices; ++i) {
                if (voices[i].releasing) {
                    if (!foundReleasing || voices[i].age < bestAge) {
                        foundReleasing = true;
                        bestAge = voices[i].age;
                        chosen = i;
                    }
                } else if (!foundReleasing && voices[i].age < bestAge) {
                    bestAge = voices[i].age;
                    chosen = i;
                }
            }
            if (chosen < kMaxVoices && voices[chosen].active) {
                // Move stolen voice into a 5 ms parallel anti-click fadeout tail.
                auto& tail = stealTails[chosen];
                tail.active = true;
                tail.slotIndex = voices[chosen].slotIndex;
                tail.playhead = voices[chosen].playhead;
                tail.gain = voices[chosen].gain * voices[chosen].env;
                tail.fadeGain = 1.0;
                tail.fadeStep = 1.0 / std::max(0.005 * sampleRate, 8.0);
            }
        }

        auto& v = voices[chosen];
        v.active = true;
        v.releasing = false;
        v.slotIndex = slotIndex;
        v.age = ++triggerCounter;
        v.playhead = 0.0;
        v.gain = std::clamp(velocity, 0.05, 1.5);
        v.env = 0.0; // short 2 ms attack ramp avoids onset clicks
        v.releaseStep = 1.0 / std::max(0.008 * sampleRate, 8.0);
        v.loopLatched = false;
    }

    // Non-destructive All-Notes-Off: smoothly releases active voices over 8 ms.
    void allNotesOff() noexcept {
        for (auto& v : voices) {
            if (v.active) {
                v.releasing = true;
                v.loopLatched = false;
            }
        }
    }

    [[nodiscard]] int activeVoiceCount() const noexcept {
        int count = 0;
        for (const auto& v : voices) {
            if (v.active) ++count;
        }
        return count;
    }

    [[nodiscard]] double processSample(double pitchRatio, bool freeze, double freezeLenSec) noexcept {
        const double pitch = std::clamp(pitchRatio, 0.25, 2.5);
        const double attackStep = 1.0 / std::max(0.002 * sampleRate, 4.0);
        const bool freezeRising = freeze && !prevFreeze;
        prevFreeze = freeze;

        double sum = 0.0;

        for (auto& v : voices) {
            if (!v.active) continue;
            const auto& s = slots[static_cast<size_t>(v.slotIndex)];
            if (s.data == nullptr || s.numFrames < 4) {
                v.active = false;
                continue;
            }

            // Update envelope (2 ms click-free attack, 8 ms release)
            if (v.releasing) {
                v.env -= v.releaseStep;
                if (v.env <= 0.0) {
                    v.active = false;
                    continue;
                }
            } else if (v.env < 1.0) {
                v.env = std::min(1.0, v.env + attackStep);
            }

            // Handle micro-loop freeze ("TEAR ME APART" stutter)
            if (freeze && !v.releasing) {
                const double desiredLen = std::clamp(freezeLenSec, 0.030, 0.220) * s.sampleRate;
                const double maxLen = std::max(static_cast<double>(s.numFrames) - 8.0, 256.0);
                const double clampedLen = std::min(desiredLen, maxLen);

                if (!v.loopLatched || freezeRising) {
                    v.loopLatched = true;
                    v.loopLen = clampedLen;
                    const double maxStart = std::max(0.0, static_cast<double>(s.numFrames) - clampedLen - 4.0);
                    v.loopStart = std::clamp(v.playhead, 0.0, maxStart);
                } else {
                    v.loopLen = clampedLen;
                    const double maxStart = std::max(0.0, static_cast<double>(s.numFrames) - clampedLen - 4.0);
                    v.loopStart = std::clamp(v.loopStart, 0.0, maxStart);
                }
            } else {
                v.loopLatched = false;
            }

            double sampleVal = 0.0;
            if (v.loopLatched) {
                const double loopEnd = v.loopStart + v.loopLen;
                const double xfadeFrames = std::min(0.006 * s.sampleRate, 0.25 * v.loopLen);
                const double relPos = v.playhead - v.loopStart;

                const double mainTap = static_cast<double>(readSampleCubic(s, v.playhead));
                if (relPos > v.loopLen - xfadeFrames && xfadeFrames > 1.0) {
                    const double u = std::clamp((relPos - (v.loopLen - xfadeFrames)) / xfadeFrames, 0.0, 1.0);
                    const double fadeOut = std::cos(0.5 * kPi * u);
                    const double fadeIn = std::sin(0.5 * kPi * u);
                    const double wrapPos = v.loopStart + (relPos - (v.loopLen - xfadeFrames));
                    const double wrapTap = static_cast<double>(readSampleCubic(s, wrapPos));
                    sampleVal = fadeOut * mainTap + fadeIn * wrapTap;
                } else {
                    sampleVal = mainTap;
                }

                const double step = (s.sampleRate / sampleRate) * pitch;
                v.playhead += step;
                if (v.playhead >= loopEnd) {
                    v.playhead = v.loopStart + std::fmod(v.playhead - v.loopStart, std::max(v.loopLen, 1.0));
                }
            } else {
                sampleVal = static_cast<double>(readSampleCubic(s, v.playhead));
                const double step = (s.sampleRate / sampleRate) * pitch;
                v.playhead += step;
                if (v.playhead >= static_cast<double>(s.numFrames - 2)) {
                    v.active = false;
                }
            }

            sum += sampleVal * v.gain * v.env;
        }

        // Parallel anti-click steal tails
        for (auto& t : stealTails) {
            if (!t.active) continue;
            const auto& s = slots[static_cast<size_t>(t.slotIndex)];
            if (s.data == nullptr || s.numFrames < 4) {
                t.active = false;
                continue;
            }
            const double val = static_cast<double>(readSampleCubic(s, t.playhead));
            sum += val * t.gain * t.fadeGain;
            t.playhead += (s.sampleRate / sampleRate) * pitch;
            t.fadeGain -= t.fadeStep;
            if (t.fadeGain <= 0.0 || t.playhead >= static_cast<double>(s.numFrames - 2)) {
                t.active = false;
            }
        }

        return sum;
    }
};

} // namespace dsp_core
