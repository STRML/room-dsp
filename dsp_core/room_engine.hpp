#pragma once

#include "adaa_saturator.hpp"
#include "cubic_delay.hpp"
#include "limiter.hpp"
#include "sample_voice.hpp"
#include "smoothing.hpp"
#include "spsc_ring.hpp"
#include "zdf_svf.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

#if defined(__clang__) && (__clang_major__ >= 20)
#define DSP_NONBLOCKING [[clang::nonblocking]]
#else
#define DSP_NONBLOCKING
#endif

namespace dsp_core {

struct RoomParams {
    // Stage 1: Modulated TPT ZDF-SVF
    bool filterEnabled = false;
    FilterMode filterMode = FilterMode::LowPass;
    double cutoffHz = 2200.0;
    double resonanceQ = 1.2;
    double envDepthHz = 0.0;
    double envAttackSec = 0.008;
    double envReleaseSec = 0.110;

    // Stage 2: 4x OS ADAA1 VHS Saturator
    double drive = 0.0;        // [0, 1] -> linear at 0, g in [1, 8]
    double vhsBias = 0.0;      // [0, 0.35] asymmetric tape bias

    // Stage 3: Modulated Stereo Roof Echo
    double echoMix = 0.0;      // [0, 1]
    double echoTimeSec = 0.24; // [0.015, 0.80]
    double echoFeedback = 0.42;// [0, 0.85]
    double wobbleDepthSec = 0.0; // [0, 0.004] tape wow/flutter modulation
    double wobbleRateHz = 1.8; // [0.1, 8.0]
    bool echoPingPong = false; // false = dual-mono (zero crosstalk); true = L<->R bounce

    // Stage 4: Dry/Wet & Click-Free Bypass
    double wetMix = 1.0;       // [0, 1]
    bool bypass = false;
    double outputGain = 1.0;   // linear trim

    // Sampler controls (used by RoomInstrument)
    double pitchRatio = 1.0;   // [0.25, 2.5]
    bool freeze = false;
    double freezeLenSec = 0.085;
    bool reverse = false;
};

// Exact 1-to-1 C++20 mirror of dsp-spec.md.
// Pure math core: zero OS, PortAudio, SDL, or JUCE dependencies.
struct RoomFxChain {
    static constexpr size_t kMaxChannels = 2;
    static constexpr size_t kSubBlockSize = 256;
    static constexpr double kMaxSupportedSampleRate = 192000.0;
    static constexpr double kMaxEchoSec = 1.0;

    double sampleRate = 48000.0;
    RoomParams params{};

    // Per-sample smoothers (sample-rate invariant)
    LogFreqSmoother smCutoff{};
    OnePoleSmoother smQ{};
    OnePoleSmoother smFilterBlend{};
    OnePoleSmoother smEnvDepth{};
    OnePoleSmoother smDrive{};
    OnePoleSmoother smVhsBias{};
    OnePoleSmoother smEchoMix{};
    OnePoleSmoother smEchoTime{};
    OnePoleSmoother smEchoFeedback{};
    OnePoleSmoother smWobbleDepth{};
    OnePoleSmoother smWetMix{};
    OnePoleSmoother smBypass{};
    OnePoleSmoother smOutGain{};

    // Wobble LFO phase [0, 1)
    double lfoPhase = 0.0;
    double lfoInc = 0.0;

    // Independent per-channel state (true stereo)
    struct ChannelState {
        EnvelopeFollower env{};
        ZdfSvf svf{};
        AdaaSaturator sat{};
        CubicDelayLine echoDelay{};
        ZdfSvf echoDamp{};
        CubicDelayLine dryPdcDelay{};
    };
    std::array<ChannelState, kMaxChannels> ch{};

    [[nodiscard]] static constexpr int latencySamples() noexcept {
        return AdaaSaturator::kLatencySamples; // 39 exact integer samples at 1x
    }

    // Pre-allocates all delay lines sized for 192 kHz so live SR switches never reallocate or truncate.
    // Preserves existing user parameters across sample-rate changes.
    void prepare(double newSampleRate, size_t /*maxBlockSize*/ = 512) {
        sampleRate = std::max(newSampleRate, 8000.0);

        const size_t maxEchoSamples =
            static_cast<size_t>(std::ceil(kMaxEchoSec * kMaxSupportedSampleRate)) + 1024;
        const size_t pdcSamples = static_cast<size_t>(latencySamples()) + 16;

        for (auto& c : ch) {
            if (c.echoDelay.buffer.empty()) {
                c.echoDelay.prepare(maxEchoSamples);
            }
            if (c.dryPdcDelay.buffer.empty()) {
                c.dryPdcDelay.prepare(pdcSamples);
            }
            c.svf.prepare(sampleRate);
            c.sat.prepare(sampleRate);
            c.echoDamp.prepare(sampleRate);
            c.echoDamp.setParams(3600.0, 0.7071067811865476);
        }

        updateSampleRateCoeffs();
        updateTargets(false);
    }

    // Updates smoother targets off the inner sample loop without recomputing static SR coefficients.
    void setParameters(const RoomParams& nextParams) noexcept DSP_NONBLOCKING {
        const bool envChanged =
            (nextParams.envAttackSec != params.envAttackSec) ||
            (nextParams.envReleaseSec != params.envReleaseSec);
        params = nextParams;
        if (envChanged) {
            for (auto& c : ch) {
                c.env.prepare(sampleRate, params.envAttackSec, params.envReleaseSec);
            }
        }
        updateTargets(false);
    }

    // Deterministic reset (clears all filter/saturator/delay state and snaps smoothers to targets).
    void reset() noexcept {
        lfoPhase = 0.0;
        for (auto& c : ch) {
            c.env.reset();
            c.svf.reset();
            c.sat.reset();
            c.echoDelay.reset();
            c.echoDamp.reset();
            c.dryPdcDelay.reset();
        }
        updateSampleRateCoeffs();
        updateTargets(true);
    }

    void updateSampleRateCoeffs() noexcept {
        const double sr = sampleRate;
        smCutoff.prepare(sr, 0.012);
        smQ.prepare(sr, 0.012);
        smFilterBlend.prepare(sr, 0.010);
        smEnvDepth.prepare(sr, 0.012);
        smDrive.prepare(sr, 0.010);
        smVhsBias.prepare(sr, 0.012);
        smEchoMix.prepare(sr, 0.012);
        smEchoTime.prepare(sr, 0.030);
        smEchoFeedback.prepare(sr, 0.012);
        smWobbleDepth.prepare(sr, 0.015);
        smWetMix.prepare(sr, 0.010);
        smBypass.prepare(sr, 0.010);
        smOutGain.prepare(sr, 0.010);
        for (auto& c : ch) {
            c.env.prepare(sr, params.envAttackSec, params.envReleaseSec);
        }
    }

    void updateTargets(bool snapSmoothers) noexcept DSP_NONBLOCKING {
        const double sr = sampleRate;
        const double safeCutoff = std::clamp(params.cutoffHz, 20.0, 0.49 * sr);
        const double safeQ = std::clamp(params.resonanceQ, 0.25, 20.0);
        const double safeEnvDepth = std::clamp(params.envDepthHz, 0.0, 18000.0);
        const double safeDrive = std::clamp(params.drive, 0.0, 1.0);
        const double safeBias = std::clamp(params.vhsBias, 0.0, 0.35);
        const double safeEchoMix = std::clamp(params.echoMix, 0.0, 1.0);
        const double safeEchoTime = std::clamp(params.echoTimeSec, 0.012, 0.90);
        const double safeEchoFb = std::clamp(params.echoFeedback, 0.0, 0.85);
        const double safeWobble = std::clamp(params.wobbleDepthSec, 0.0, 0.005);
        const double safeWobbleRate = std::clamp(params.wobbleRateHz, 0.05, 10.0);
        const double safeWetMix = std::clamp(params.wetMix, 0.0, 1.0);
        const double safeBypass = params.bypass ? 1.0 : 0.0;
        const double safeOutGain = std::clamp(params.outputGain, 0.0, 4.0);

        lfoInc = safeWobbleRate / sr;

        const double filterTarget = params.filterEnabled ? 1.0 : 0.0;
        if (snapSmoothers) {
            smCutoff.reset(safeCutoff);
            smQ.reset(safeQ);
            smFilterBlend.reset(filterTarget);
            smEnvDepth.reset(safeEnvDepth);
            smDrive.reset(safeDrive);
            smVhsBias.reset(safeBias);
            smEchoMix.reset(safeEchoMix);
            smEchoTime.reset(safeEchoTime);
            smEchoFeedback.reset(safeEchoFb);
            smWobbleDepth.reset(safeWobble);
            smWetMix.reset(safeWetMix);
            smBypass.reset(safeBypass);
            smOutGain.reset(safeOutGain);
        } else {
            smCutoff.setTarget(safeCutoff);
            smQ.setTarget(safeQ);
            smFilterBlend.setTarget(filterTarget);
            smEnvDepth.setTarget(safeEnvDepth);
            smDrive.setTarget(safeDrive);
            smVhsBias.setTarget(safeBias);
            smEchoMix.setTarget(safeEchoMix);
            smEchoTime.setTarget(safeEchoTime);
            smEchoFeedback.setTarget(safeEchoFb);
            smWobbleDepth.setTarget(safeWobble);
            smWetMix.setTarget(safeWetMix);
            smBypass.setTarget(safeBypass);
            smOutGain.setTarget(safeOutGain);
        }
    }

    // Hard real-time audio processing callback. Sub-blocks oversized blocks safely.
    void processBlock(const float* const* inputs, float* const* outputs,
                      size_t numChannels, size_t numSamples) noexcept DSP_NONBLOCKING {
        if (numChannels == 0 || numSamples == 0 || inputs == nullptr || outputs == nullptr) {
            return;
        }
        const size_t activeCh = std::min(numChannels, kMaxChannels);
        size_t offset = 0;
        while (offset < numSamples) {
            const size_t chunk = std::min(kSubBlockSize, numSamples - offset);
            processSubBlock(inputs, outputs, activeCh, offset, chunk);
            offset += chunk;
        }
    }

private:
    void processSubBlock(const float* const* inputs, float* const* outputs,
                         size_t activeCh, size_t offset, size_t count) noexcept DSP_NONBLOCKING {
        const uint32_t pdcDelay = static_cast<uint32_t>(latencySamples());
        const double maxCutoff = 0.49 * sampleRate;

        for (size_t i = 0; i < count; ++i) {
            const size_t s = offset + i;

            // Advance per-sample smoothers once per frame across all channels
            const double curCutoff = smCutoff.next();
            const double curQ = smQ.next();
            const double curFiltBlend = smFilterBlend.next();
            const double curEnvDepth = smEnvDepth.next();
            const double curDrive = smDrive.next();
            const double curBias = smVhsBias.next();
            const double curEchoMix = smEchoMix.next();
            const double curEchoTime = smEchoTime.next();
            const double curEchoFb = smEchoFeedback.next();
            const double curWobble = smWobbleDepth.next();
            const double curWetMix = smWetMix.next();
            const double curBypass = smBypass.next();
            const double curOutGain = smOutGain.next();

            // Advance modulation LFO (quadrature L/R wobble)
            const double lfoL = std::sin(kTwoPi * lfoPhase);
            const double lfoR = std::cos(kTwoPi * lfoPhase);
            lfoPhase += lfoInc;
            if (lfoPhase >= 1.0) lfoPhase -= 1.0;

            double dryAligned[kMaxChannels] = {0.0, 0.0};
            double stage2Out[kMaxChannels] = {0.0, 0.0};
            double echoDelayed[kMaxChannels] = {0.0, 0.0};
            double echoDamped[kMaxChannels] = {0.0, 0.0};

            for (size_t c = 0; c < activeCh; ++c) {
                auto& st = ch[c];
                const double xIn = static_cast<double>(inputs[c][s]);

                // Continuously feed exact-PDC dry delay line (keeps bypass click-free & aligned)
                st.dryPdcDelay.write(static_cast<float>(xIn));
                dryAligned[c] = static_cast<double>(st.dryPdcDelay.readInteger(pdcDelay));

                // Stage 1: Modulated TPT ZDF-SVF (independent per channel)
                const double envVal = st.env.process(xIn);
                const double modCutoff = std::clamp(curCutoff + curEnvDepth * envVal, 20.0, maxCutoff);
                st.svf.setParams(modCutoff, curQ);
                const double filtOut = st.svf.process(xIn, params.filterMode);
                const double stage1 = (1.0 - curFiltBlend) * xIn + curFiltBlend * filtOut;

                // Stage 2: 8x OS + Overflow-Proof ADAA1 Tanh Saturator (+ 10 Hz DC Blocker)
                stage2Out[c] = st.sat.processSample(stage1, curDrive, curBias);

                // Stage 3a: Read modulated Cubic Hermite delay tap
                const double chTimeScale = (c == 0) ? 1.0 : (params.echoPingPong ? 1.0 : 1.07);
                const double lfoVal = (c == 0) ? lfoL : lfoR;
                const double swingSamples = curWobble * sampleRate;
                const double baseSamples = std::max(curEchoTime * chTimeScale * sampleRate, swingSamples + 2.5);
                const double readDelay = baseSamples + swingSamples * lfoVal;

                echoDelayed[c] = static_cast<double>(st.echoDelay.readFractional(readDelay));
                echoDamped[c] = st.echoDamp.process(echoDelayed[c], FilterMode::LowPass);
            }

            // Stage 3b: Write feedback (dual-mono or stereo ping-pong) and Stage 4 mix/bypass
            for (size_t c = 0; c < activeCh; ++c) {
                const bool doPingPong = params.echoPingPong && (activeCh == 2);
                const double fbSource = doPingPong ? echoDamped[1 - c] : echoDamped[c];
                // In ping-pong mode, inject dry source primarily into L so echoes alternate L -> R -> L.
                const double inject = doPingPong ? ((c == 0) ? stage2Out[0] : 0.35 * stage2Out[1]) : stage2Out[c];
                const double fbWrite = flushDenormal(inject + curEchoFb * fbSource);
                ch[c].echoDelay.write(static_cast<float>(fbWrite));

                const double wetPath = stage2Out[c] + curEchoMix * echoDelayed[c];

                // Stage 4: Latency-Aligned Dry/Wet Mix & 10 ms Crossfaded Bypass
                const double mixed = (1.0 - curWetMix) * dryAligned[c] + curWetMix * wetPath;
                const double outSample = (curBypass * dryAligned[c] + (1.0 - curBypass) * mixed) * curOutGain;

                outputs[c][s] = static_cast<float>(outSample);
            }
        }
    }
};

// Complete playable instrument: SamplerBank + RoomFxChain + lock-free UI telemetry.
struct UiCommand {
    enum class Type : uint8_t { TriggerPad = 0, AllNotesOff = 1 };
    Type type = Type::TriggerPad;
    int padIndex = 0;
    float velocity = 1.0f;
};

struct RoomInstrument {
    static constexpr size_t kScopeCapacity = 2048;

    SamplerBank sampler{};
    RoomFxChain fx{};
    LookaheadLimiter limiter{};
    SpscRing<UiCommand, 64> cmdQueue{};
    SpscRing<float, kScopeCapacity> scopeRing{};

    std::atomic<float> peakL{0.0f};
    std::atomic<float> peakR{0.0f};
    std::atomic<int> activeVoices{0};
    std::atomic<int> playSlot{-1};
    std::atomic<float> playPosNorm{0.0f};
    std::atomic<float> loopStartNorm{0.0f};
    std::atomic<float> loopEndNorm{0.0f};
    std::atomic<int> playFreezing{0};

    OnePoleSmoother smPitch{};
    double sampleRate = 48000.0;
    int scopeDecimCounter = 0;

    // Pre-allocated scratch buffers (never resized in processBlock)
    std::array<float, RoomFxChain::kSubBlockSize> scratchL{};
    std::array<float, RoomFxChain::kSubBlockSize> scratchR{};

    void prepare(double newSampleRate, size_t maxBlockSize = 512) {
        sampleRate = std::max(newSampleRate, 8000.0);
        sampler.prepare(sampleRate);
        fx.prepare(sampleRate, maxBlockSize);
        limiter.prepare(sampleRate);
        smPitch.prepare(sampleRate, 0.015);
        smPitch.reset(1.0);
        scopeDecimCounter = 0;
    }

    void reset() noexcept {
        sampler.reset();
        fx.reset();
        limiter.reset();
        smPitch.reset(fx.params.pitchRatio);
        peakL.store(0.0f, std::memory_order_relaxed);
        peakR.store(0.0f, std::memory_order_relaxed);
        activeVoices.store(0, std::memory_order_relaxed);
        playSlot.store(-1, std::memory_order_relaxed);
        playPosNorm.store(0.0f, std::memory_order_relaxed);
        playFreezing.store(0, std::memory_order_relaxed);
    }

    void setParameters(const RoomParams& p) noexcept {
        fx.setParameters(p);
        smPitch.setTarget(std::clamp(p.pitchRatio, 0.25, 2.5));
    }

    void renderStereo(float* outL, float* outR, size_t numSamples) noexcept DSP_NONBLOCKING {
        if (outL == nullptr || outR == nullptr || numSamples == 0) return;

        // Drain lock-free UI commands (sample-accurate at block start)
        UiCommand cmd{};
        while (cmdQueue.pop(cmd)) {
            if (cmd.type == UiCommand::Type::TriggerPad) {
                sampler.trigger(cmd.padIndex, static_cast<double>(cmd.velocity), fx.params.reverse);
            } else if (cmd.type == UiCommand::Type::AllNotesOff) {
                sampler.allNotesOff();
            }
        }

        float blockPeakL = 0.0f;
        float blockPeakR = 0.0f;

        size_t offset = 0;
        while (offset < numSamples) {
            const size_t chunk = std::min(RoomFxChain::kSubBlockSize, numSamples - offset);
            for (size_t i = 0; i < chunk; ++i) {
                const double p = smPitch.next();
                const float v = static_cast<float>(
                    sampler.processSample(p, fx.params.freeze, fx.params.freezeLenSec, fx.params.reverse));
                scratchL[i] = v;
                scratchR[i] = v;
            }

            const float* inPtrs[2] = {scratchL.data(), scratchR.data()};
            float* outPtrs[2] = {outL + offset, outR + offset};
            fx.processBlock(inPtrs, outPtrs, 2, chunk);

            for (size_t i = 0; i < chunk; ++i) {
                float& l = outL[offset + i];
                float& r = outR[offset + i];
                limiter.processFrame(l, r);
                blockPeakL = std::max(blockPeakL, std::abs(l));
                blockPeakR = std::max(blockPeakR, std::abs(r));
                if ((++scopeDecimCounter & 3) == 0) {
                    (void)scopeRing.push(0.5f * (l + r));
                }
            }
            offset += chunk;
        }

        // Atomic max update for lock-free UI meters & playhead telemetry
        float prevL = peakL.load(std::memory_order_relaxed);
        while (blockPeakL > prevL && !peakL.compare_exchange_weak(prevL, blockPeakL, std::memory_order_relaxed)) {}
        float prevR = peakR.load(std::memory_order_relaxed);
        while (blockPeakR > prevR && !peakR.compare_exchange_weak(prevR, blockPeakR, std::memory_order_relaxed)) {}
        activeVoices.store(sampler.activeVoiceCount(), std::memory_order_relaxed);

        const auto pt = sampler.latestTelemetry();
        playSlot.store(pt.slotIndex, std::memory_order_relaxed);
        playPosNorm.store(pt.posNorm, std::memory_order_relaxed);
        loopStartNorm.store(pt.loopStartNorm, std::memory_order_relaxed);
        loopEndNorm.store(pt.loopEndNorm, std::memory_order_relaxed);
        playFreezing.store(pt.freezing ? 1 : 0, std::memory_order_relaxed);
    }
};

} // namespace dsp_core
