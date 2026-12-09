#pragma once

#include "dsp_core/room_engine.hpp"
#include <portaudio.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <vector>

#if defined(__aarch64__)
static inline void roomEnableFtz() noexcept {
    uint64_t fpcr = 0;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
    fpcr |= (1ULL << 24);
    __asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr));
}
#else
static inline void roomEnableFtz() noexcept {}
#endif

namespace room_app {

// Lock-free atomic parameter bridge from UI thread -> hard real-time audio thread.
struct AtomicParams {
    static_assert(std::atomic<float>::is_always_lock_free, "float atomics must be lock-free");

    std::atomic<int> filterEnabled{0};
    std::atomic<int> filterMode{0};
    std::atomic<float> cutoffHz{2400.0f};
    std::atomic<float> resonanceQ{1.4f};
    std::atomic<float> envDepthHz{0.0f};
    std::atomic<float> drive{0.0f};
    std::atomic<float> vhsBias{0.0f};
    std::atomic<float> echoMix{0.0f};
    std::atomic<float> echoTimeSec{0.24f};
    std::atomic<float> echoFeedback{0.45f};
    std::atomic<int> echoPingPong{0};
    std::atomic<float> wobbleDepthSec{0.0f};
    std::atomic<float> wetMix{1.0f};
    std::atomic<int> bypass{0};
    std::atomic<float> pitchRatio{1.0f};
    std::atomic<int> freeze{0};
    std::atomic<float> freezeLenSec{0.085f};
    std::atomic<int> reverse{0};

    void storeFrom(const dsp_core::RoomParams& p) noexcept {
        filterEnabled.store(p.filterEnabled ? 1 : 0, std::memory_order_relaxed);
        filterMode.store(static_cast<int>(p.filterMode), std::memory_order_relaxed);
        cutoffHz.store(static_cast<float>(p.cutoffHz), std::memory_order_relaxed);
        resonanceQ.store(static_cast<float>(p.resonanceQ), std::memory_order_relaxed);
        envDepthHz.store(static_cast<float>(p.envDepthHz), std::memory_order_relaxed);
        drive.store(static_cast<float>(p.drive), std::memory_order_relaxed);
        vhsBias.store(static_cast<float>(p.vhsBias), std::memory_order_relaxed);
        echoMix.store(static_cast<float>(p.echoMix), std::memory_order_relaxed);
        echoTimeSec.store(static_cast<float>(p.echoTimeSec), std::memory_order_relaxed);
        echoFeedback.store(static_cast<float>(p.echoFeedback), std::memory_order_relaxed);
        echoPingPong.store(p.echoPingPong ? 1 : 0, std::memory_order_relaxed);
        wobbleDepthSec.store(static_cast<float>(p.wobbleDepthSec), std::memory_order_relaxed);
        wetMix.store(static_cast<float>(p.wetMix), std::memory_order_relaxed);
        bypass.store(p.bypass ? 1 : 0, std::memory_order_relaxed);
        pitchRatio.store(static_cast<float>(p.pitchRatio), std::memory_order_relaxed);
        freeze.store(p.freeze ? 1 : 0, std::memory_order_relaxed);
        freezeLenSec.store(static_cast<float>(p.freezeLenSec), std::memory_order_relaxed);
        reverse.store(p.reverse ? 1 : 0, std::memory_order_relaxed);
    }

    [[nodiscard]] dsp_core::RoomParams loadTo() const noexcept {
        dsp_core::RoomParams p{};
        p.filterEnabled = (filterEnabled.load(std::memory_order_relaxed) != 0);
        p.filterMode = static_cast<dsp_core::FilterMode>(filterMode.load(std::memory_order_relaxed));
        p.cutoffHz = static_cast<double>(cutoffHz.load(std::memory_order_relaxed));
        p.resonanceQ = static_cast<double>(resonanceQ.load(std::memory_order_relaxed));
        p.envDepthHz = static_cast<double>(envDepthHz.load(std::memory_order_relaxed));
        p.drive = static_cast<double>(drive.load(std::memory_order_relaxed));
        p.vhsBias = static_cast<double>(vhsBias.load(std::memory_order_relaxed));
        p.echoMix = static_cast<double>(echoMix.load(std::memory_order_relaxed));
        p.echoTimeSec = static_cast<double>(echoTimeSec.load(std::memory_order_relaxed));
        p.echoFeedback = static_cast<double>(echoFeedback.load(std::memory_order_relaxed));
        p.echoPingPong = (echoPingPong.load(std::memory_order_relaxed) != 0);
        p.wobbleDepthSec = static_cast<double>(wobbleDepthSec.load(std::memory_order_relaxed));
        p.wetMix = static_cast<double>(wetMix.load(std::memory_order_relaxed));
        p.bypass = (bypass.load(std::memory_order_relaxed) != 0);
        p.pitchRatio = static_cast<double>(pitchRatio.load(std::memory_order_relaxed));
        p.freeze = (freeze.load(std::memory_order_relaxed) != 0);
        p.freezeLenSec = static_cast<double>(freezeLenSec.load(std::memory_order_relaxed));
        p.reverse = (reverse.load(std::memory_order_relaxed) != 0);
        return p;
    }
};

struct AudioHost {
    dsp_core::RoomInstrument instrument{};
    AtomicParams atomicParams{};

    // Real-time telemetry (written lock-free on audio thread, read on UI thread)
    std::atomic<float> lastCallbackUs{0.0f};
    std::atomic<float> maxCallbackUs{0.0f};
    std::atomic<uint64_t> callbackCount{0};

    double sampleRate = 48000.0;
    unsigned long bufferFrames = 128;
    bool streamRunning = false;

    // Pre-allocated deinterleave scratch (sized off-thread in start())
    std::vector<float> outL;
    std::vector<float> outR;
    PaStream* stream = nullptr;
    bool paInitialized = false;

    bool start(double desiredSr = 48000.0, unsigned long framesPerBuf = 128) {
        sampleRate = desiredSr;
        bufferFrames = framesPerBuf;
        outL.assign(std::max<size_t>(4096, framesPerBuf * 4), 0.0f);
        outR.assign(std::max<size_t>(4096, framesPerBuf * 4), 0.0f);

        instrument.prepare(sampleRate, framesPerBuf);
        instrument.setParameters(atomicParams.loadTo());
        instrument.reset();

        if (Pa_Initialize() != paNoError) {
            std::cerr << "[audio] Pa_Initialize failed; running silent UI mode.\n";
            return false;
        }
        paInitialized = true;

        PaError err = Pa_OpenDefaultStream(
            &stream,
            0,          // no audio input
            2,          // stereo output
            paFloat32,
            sampleRate,
            bufferFrames,
            &AudioHost::paCallback,
            this);
        if (err != paNoError || stream == nullptr) {
            std::cerr << "[audio] Pa_OpenDefaultStream failed: " << Pa_GetErrorText(err) << "\n";
            return false;
        }

        const PaStreamInfo* info = Pa_GetStreamInfo(stream);
        if (info != nullptr && info->sampleRate > 8000.0 && std::abs(info->sampleRate - sampleRate) > 1.0) {
            sampleRate = info->sampleRate;
            instrument.prepare(sampleRate, framesPerBuf);
            instrument.reset();
        }

        err = Pa_StartStream(stream);
        if (err != paNoError) {
            std::cerr << "[audio] Pa_StartStream failed: " << Pa_GetErrorText(err) << "\n";
            Pa_CloseStream(stream);
            stream = nullptr;
            return false;
        }
        streamRunning = true;
        return true;
    }

    void stop() {
        if (stream != nullptr) {
            Pa_StopStream(stream);
            Pa_CloseStream(stream);
            stream = nullptr;
        }
        streamRunning = false;
        if (paInitialized) {
            Pa_Terminate();
            paInitialized = false;
        }
    }

    ~AudioHost() {
        stop();
    }

    void triggerPad(int padIndex, float velocity = 1.0f) noexcept {
        (void)instrument.cmdQueue.push(dsp_core::UiCommand{
            dsp_core::UiCommand::Type::TriggerPad, padIndex, velocity
        });
    }

    void allNotesOff() noexcept {
        (void)instrument.cmdQueue.push(dsp_core::UiCommand{
            dsp_core::UiCommand::Type::AllNotesOff, 0, 0.0f
        });
    }

private:
    static int paCallback(const void* /*input*/, void* output, unsigned long frameCount,
                          const PaStreamCallbackTimeInfo* /*timeInfo*/,
                          PaStreamCallbackFlags /*statusFlags*/, void* userData) noexcept {
        roomEnableFtz();
        auto* self = static_cast<AudioHost*>(userData);
        auto* out = static_cast<float*>(output);
        if (self == nullptr || out == nullptr || frameCount == 0) {
            return paContinue;
        }

        const auto t0 = std::chrono::steady_clock::now();

        self->instrument.setParameters(self->atomicParams.loadTo());

        const size_t cap = self->outL.size();
        size_t pos = 0;
        while (pos < frameCount) {
            const size_t chunk = std::min(cap, static_cast<size_t>(frameCount) - pos);
            self->instrument.renderStereo(self->outL.data(), self->outR.data(), chunk);
            for (size_t i = 0; i < chunk; ++i) {
                const size_t dst = (pos + i) * 2;
                out[dst] = self->outL[i];
                out[dst + 1] = self->outR[i];
            }
            pos += chunk;
        }

        const auto t1 = std::chrono::steady_clock::now();
        const float us = std::chrono::duration<float, std::micro>(t1 - t0).count();
        self->lastCallbackUs.store(us, std::memory_order_relaxed);
        float prevMax = self->maxCallbackUs.load(std::memory_order_relaxed);
        while (us > prevMax && !self->maxCallbackUs.compare_exchange_weak(prevMax, us, std::memory_order_relaxed)) {}
        self->callbackCount.fetch_add(1, std::memory_order_relaxed);
        return paContinue;
    }
};

} // namespace room_app
