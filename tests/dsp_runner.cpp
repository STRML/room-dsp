#include "dsp_core/room_engine.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#if defined(__APPLE__)
#include <pthread/qos.h>
#endif
#if defined(__aarch64__)
static inline void enableFlushToZero() noexcept {
    uint64_t fpcr = 0;
    __asm__ __volatile__("mrs %0, fpcr" : "=r"(fpcr));
    fpcr |= (1ULL << 24); // FZ bit on AArch64
    __asm__ __volatile__("msr fpcr, %0" : : "r"(fpcr));
}
#else
static inline void enableFlushToZero() noexcept {}
#endif

static bool readFloatFile(const std::string& path, std::vector<float>& out) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    const auto sz = ifs.tellg();
    if (sz < 0 || (sz % sizeof(float)) != 0) return false;
    out.resize(static_cast<size_t>(sz) / sizeof(float));
    ifs.seekg(0, std::ios::beg);
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out.data()), sz));
}

static bool writeFloatFile(const std::string& path, const std::vector<float>& data) {
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(data.data()),
              static_cast<std::streamsize>(data.size() * sizeof(float)));
    return static_cast<bool>(ofs);
}

static void parseParamArg(const std::string& arg, dsp_core::RoomParams& p,
                          std::string& sweepMode, bool& bypassToggle) {
    const auto eq = arg.find('=');
    if (eq == std::string::npos) return;
    const std::string k = arg.substr(0, eq);
    const std::string v = arg.substr(eq + 1);
    const double d = std::atof(v.c_str());

    if (k == "filterEnabled") p.filterEnabled = (d != 0.0);
    else if (k == "filterMode") p.filterMode = static_cast<dsp_core::FilterMode>(static_cast<int>(d));
    else if (k == "cutoffHz") p.cutoffHz = d;
    else if (k == "resonanceQ") p.resonanceQ = d;
    else if (k == "envDepthHz") p.envDepthHz = d;
    else if (k == "drive") p.drive = d;
    else if (k == "vhsBias") p.vhsBias = d;
    else if (k == "echoMix") p.echoMix = d;
    else if (k == "echoTimeSec") p.echoTimeSec = d;
    else if (k == "echoFeedback") p.echoFeedback = d;
    else if (k == "echoPingPong") p.echoPingPong = (d != 0.0);
    else if (k == "wobbleDepthSec") p.wobbleDepthSec = d;
    else if (k == "wobbleRateHz") p.wobbleRateHz = d;
    else if (k == "wetMix") p.wetMix = d;
    else if (k == "bypass") p.bypass = (d != 0.0);
    else if (k == "outputGain") p.outputGain = d;
    else if (k == "sweep") sweepMode = v;
    else if (k == "bypassToggle") bypassToggle = (d != 0.0);
}

static void rtProcessFx(dsp_core::RoomFxChain& fx, const float* const* inPtrs,
                        float* const* outPtrs, size_t ch, size_t n) noexcept DSP_NONBLOCKING {
    fx.processBlock(inPtrs, outPtrs, ch, n);
}

static void rtRenderInstrument(dsp_core::RoomInstrument& inst, float* outL, float* outR,
                               size_t n) noexcept DSP_NONBLOCKING {
    inst.renderStereo(outL, outR, n);
}

static int runFxMode(int argc, char** argv) {
    if (argc < 6) {
        std::cerr << "Usage: dsp_runner fx <sr> <block_size|prime|oversize> <in.f32> <out.f32> [k=v...]\n";
        return 2;
    }
    const double sr = std::atof(argv[2]);
    const std::string blockSpec = argv[3];
    const std::string inPath = argv[4];
    const std::string outPath = argv[5];

    std::vector<float> interleaved;
    if (!readFloatFile(inPath, interleaved) || (interleaved.size() % 2) != 0) {
        std::cerr << "Failed to read stereo float file: " << inPath << "\n";
        return 2;
    }
    const size_t totalFrames = interleaved.size() / 2;
    std::vector<float> inL(totalFrames), inR(totalFrames), outL(totalFrames), outR(totalFrames);
    for (size_t i = 0; i < totalFrames; ++i) {
        inL[i] = interleaved[2 * i];
        inR[i] = interleaved[2 * i + 1];
    }

    dsp_core::RoomParams params{};
    std::string sweepMode;
    bool bypassToggle = false;
    for (int i = 6; i < argc; ++i) {
        parseParamArg(argv[i], params, sweepMode, bypassToggle);
    }

    dsp_core::RoomFxChain fx;
    fx.prepare(sr, 256);
    fx.setParameters(params);
    fx.reset();

    static constexpr size_t kPrimes[] = {1, 3, 7, 13, 37, 113, 257, 512, 17, 5, 29, 71};
    size_t primeIdx = 0;
    size_t pos = 0;

    while (pos < totalFrames) {
        size_t chunk = 256;
        if (blockSpec == "prime") {
            chunk = kPrimes[primeIdx % (sizeof(kPrimes) / sizeof(kPrimes[0]))];
            ++primeIdx;
        } else if (blockSpec == "oversize") {
            chunk = 4096;
        } else {
            chunk = static_cast<size_t>(std::max(1, std::atoi(blockSpec.c_str())));
        }
        chunk = std::min(chunk, totalFrames - pos);

        const double progress = static_cast<double>(pos) / static_cast<double>(std::max<size_t>(totalFrames, 1));
        if (!sweepMode.empty()) {
            dsp_core::RoomParams p = params;
            if (sweepMode == "cutoff") {
                p.filterEnabled = true;
                p.cutoffHz = 120.0 * std::pow(100.0, progress); // 120 Hz -> 12 kHz
            } else if (sweepMode == "drive") {
                p.drive = progress;
            } else if (sweepMode == "echo") {
                p.echoMix = 0.5;
                p.echoTimeSec = 0.03 + 0.25 * progress;
                p.wobbleDepthSec = 0.003 * progress;
            } else if (sweepMode == "mix") {
                p.drive = 0.6;
                p.wetMix = progress;
            }
            fx.setParameters(p);
        }
        if (bypassToggle) {
            dsp_core::RoomParams p = params;
            p.bypass = (progress >= 0.35 && progress < 0.70);
            fx.setParameters(p);
        }

        const float* inPtrs[2] = {inL.data() + pos, inR.data() + pos};
        float* outPtrs[2] = {outL.data() + pos, outR.data() + pos};
        rtProcessFx(fx, inPtrs, outPtrs, 2, chunk);
        pos += chunk;
    }

    std::vector<float> outInterleaved(totalFrames * 2);
    for (size_t i = 0; i < totalFrames; ++i) {
        outInterleaved[2 * i] = outL[i];
        outInterleaved[2 * i + 1] = outR[i];
    }
    if (!writeFloatFile(outPath, outInterleaved)) {
        std::cerr << "Failed to write output: " << outPath << "\n";
        return 2;
    }
    std::cout << "PDC=" << fx.latencySamples() << "\n";
    return 0;
}

static int runNaiveSatMode(int argc, char** argv) {
    if (argc < 6) return 2;
    const double drive = std::atof(argv[3]);
    std::vector<float> data;
    if (!readFloatFile(argv[4], data)) return 2;
    for (auto& x : data) {
        x = static_cast<float>(dsp_core::AdaaSaturator::processNaiveUnoversampled(x, drive));
    }
    return writeFloatFile(argv[5], data) ? 0 : 2;
}

static int runOsCheckMode(int argc, char** argv) {
    if (argc < 4) return 2;
    std::vector<float> data;
    if (!readFloatFile(argv[2], data)) return 2;
    dsp_core::Oversampler8x os;
    os.reset();
    for (auto& x : data) {
        x = static_cast<float>(os.processSample(static_cast<double>(x), [](double u) noexcept { return u; }));
    }
    if (!writeFloatFile(argv[3], data)) return 2;
    std::cout << "LATENCY=" << dsp_core::Oversampler8x::kLatencySamples << "\n";
    return 0;
}

static int runChaosMode() {
    enableFlushToZero();

    dsp_core::RoomFxChain fx;
    fx.prepare(48000.0, 128);

    // 1. Guard 0-sample and 0-channel calls
    float dummy = 0.0f;
    float* pDummy[1] = {&dummy};
    const float* cpDummy[1] = {&dummy};
    rtProcessFx(fx, cpDummy, pDummy, 0, 64);
    rtProcessFx(fx, cpDummy, pDummy, 1, 0);
    rtProcessFx(fx, nullptr, nullptr, 2, 64);

    // 2. Active FX configuration + extreme spike (+1000.0) and Dirac impulse -> 0 NaN/Inf
    dsp_core::RoomParams p{};
    p.filterEnabled = true;
    p.cutoffHz = 1800.0;
    p.resonanceQ = 8.0;
    p.envDepthHz = 4000.0;
    p.drive = 1.0;
    p.vhsBias = 0.25;
    p.echoMix = 0.65;
    p.echoTimeSec = 0.18;
    p.echoFeedback = 0.80;
    p.wobbleDepthSec = 0.003;
    p.wetMix = 1.0;
    fx.setParameters(p);
    fx.reset();

    const size_t N = 48000 * 5; // 5 seconds
    std::vector<float> inL(N, 0.0f), inR(N, 0.0f), outL(N, 0.0f), outR(N, 0.0f);
    inL[0] = 1.0f;
    inR[0] = 1.0f;
    inL[1000] = 1000.0f;  // would overflow naive std::cosh(x) -> NaN
    inR[1000] = -1000.0f;

    size_t nanCount = 0;
    float maxAbs = 0.0f;
    for (size_t pos = 0; pos < N; pos += 128) {
        const size_t chunk = std::min<size_t>(128, N - pos);
        const float* inPtrs[2] = {inL.data() + pos, inR.data() + pos};
        float* outPtrs[2] = {outL.data() + pos, outR.data() + pos};
        rtProcessFx(fx, inPtrs, outPtrs, 2, chunk);
        for (size_t i = 0; i < chunk; ++i) {
            const float l = outL[pos + i];
            const float r = outR[pos + i];
            if (!std::isfinite(l) || !std::isfinite(r)) ++nanCount;
            maxAbs = std::max(maxAbs, std::max(std::abs(l), std::abs(r)));
        }
    }

    // 3. Denormal silence CPU ratio check (5s active sine vs 5s silence after decay)
    std::vector<float> activeL(N), activeR(N), zeroL(N, 0.0f), zeroR(N, 0.0f);
    for (size_t i = 0; i < N; ++i) {
        activeL[i] = 0.5f * std::sin(static_cast<float>(dsp_core::kTwoPi * 440.0 * i / 48000.0));
        activeR[i] = activeL[i];
    }
    fx.reset();
    auto t0 = std::chrono::steady_clock::now();
    for (size_t pos = 0; pos < N; pos += 128) {
        const size_t chunk = std::min<size_t>(128, N - pos);
        const float* inPtrs[2] = {activeL.data() + pos, activeR.data() + pos};
        float* outPtrs[2] = {outL.data() + pos, outR.data() + pos};
        rtProcessFx(fx, inPtrs, outPtrs, 2, chunk);
    }
    auto t1 = std::chrono::steady_clock::now();
    // Now feed 5s of pure digital silence into the hot decaying filter/echo states
    for (size_t pos = 0; pos < N; pos += 128) {
        const size_t chunk = std::min<size_t>(128, N - pos);
        const float* inPtrs[2] = {zeroL.data() + pos, zeroR.data() + pos};
        float* outPtrs[2] = {outL.data() + pos, outR.data() + pos};
        rtProcessFx(fx, inPtrs, outPtrs, 2, chunk);
    }
    auto t2 = std::chrono::steady_clock::now();
    const double activeMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    const double silenceMs = std::chrono::duration<double, std::milli>(t2 - t1).count();
    const double silenceRatio = silenceMs / std::max(activeMs, 1.0e-6);

    // 4. Live mid-stream sample-rate switch: 48 kHz -> 96 kHz -> 192 kHz -> 44.1 kHz
    const double rates[] = {48000.0, 96000.0, 192000.0, 44100.0};
    for (double r : rates) {
        fx.prepare(r, 128);
        // Verify parameters were NOT overwritten by prepare()
        if (std::abs(fx.params.cutoffHz - 1800.0) > 1e-6 || std::abs(fx.params.drive - 1.0) > 1e-6) {
            std::cerr << "FAIL: prepare() clobbered user parameters!\n";
            return 1;
        }
        const float* inPtrs[2] = {activeL.data(), activeR.data()};
        float* outPtrs[2] = {outL.data(), outR.data()};
        rtProcessFx(fx, inPtrs, outPtrs, 2, 1024);
        for (size_t i = 0; i < 1024; ++i) {
            if (!std::isfinite(outL[i]) || !std::isfinite(outR[i])) ++nanCount;
        }
    }

    // 5. Mid-stream reset() determinism check
    fx.prepare(48000.0, 128);
    fx.setParameters(p);
    fx.reset();
    std::vector<float> det1L(2048), det1R(2048), det2L(2048), det2R(2048);
    {
        const float* inPtrs[2] = {activeL.data(), activeR.data()};
        float* outPtrs[2] = {det1L.data(), det1R.data()};
        rtProcessFx(fx, inPtrs, outPtrs, 2, 2048);
    }
    fx.reset();
    {
        const float* inPtrs[2] = {activeL.data(), activeR.data()};
        float* outPtrs[2] = {det2L.data(), det2R.data()};
        rtProcessFx(fx, inPtrs, outPtrs, 2, 2048);
    }
    float resetDiff = 0.0f;
    for (size_t i = 0; i < 2048; ++i) {
        resetDiff = std::max(resetDiff, std::abs(det1L[i] - det2L[i]));
        resetDiff = std::max(resetDiff, std::abs(det1R[i] - det2R[i]));
    }

    // 6. Full RoomInstrument RTSan exercise: trigger 6 voices (forces voice stealing), freeze, allNotesOff
    std::vector<float> testClip(48000);
    for (size_t i = 0; i < testClip.size(); ++i) {
        testClip[i] = 0.6f * std::sin(static_cast<float>(dsp_core::kTwoPi * 330.0 * i / 48000.0));
    }
    dsp_core::RoomInstrument inst;
    inst.prepare(48000.0, 128);
    for (size_t slot = 0; slot < 8; ++slot) {
        inst.sampler.setSlot(slot, dsp_core::SampleView{testClip.data(), testClip.size(), 48000.0});
    }
    inst.setParameters(p);
    inst.reset();

    std::vector<float> instL(128), instR(128);
    for (int step = 0; step < 40; ++step) {
        if (step < 6) {
            inst.cmdQueue.push(dsp_core::UiCommand{dsp_core::UiCommand::Type::TriggerPad, step % 8, 1.0f});
        }
        if (step == 10) {
            p.freeze = true;
            p.reverse = true;
            p.echoPingPong = true;
            p.pitchRatio = 0.65;
            inst.setParameters(p);
        }
        if (step == 25) {
            p.freeze = false;
            p.reverse = false;
            p.echoPingPong = false;
            p.pitchRatio = 1.45;
            inst.setParameters(p);
        }
        if (step == 30) {
            inst.cmdQueue.push(dsp_core::UiCommand{dsp_core::UiCommand::Type::AllNotesOff, 0, 0.0f});
        }
        rtRenderInstrument(inst, instL.data(), instR.data(), 128);
        for (size_t i = 0; i < 128; ++i) {
            if (!std::isfinite(instL[i]) || !std::isfinite(instR[i])) ++nanCount;
        }
    }

    std::cout << "NAN_COUNT=" << nanCount << "\n";
    std::cout << "MAX_ABS=" << maxAbs << "\n";
    std::cout << "ACTIVE_MS=" << activeMs << "\n";
    std::cout << "SILENCE_MS=" << silenceMs << "\n";
    std::cout << "SILENCE_RATIO=" << silenceRatio << "\n";
    std::cout << "RESET_DIFF=" << resetDiff << "\n";
    return (nanCount == 0 && resetDiff == 0.0f) ? 0 : 1;
}

static int runBenchMode(int argc, char** argv) {
    enableFlushToZero();
#if defined(__APPLE__)
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
    const double sr = (argc >= 3) ? std::atof(argv[2]) : 48000.0;
    const size_t blockSize = (argc >= 4) ? static_cast<size_t>(std::atoi(argv[3])) : 64;
    const size_t iters = (argc >= 5) ? static_cast<size_t>(std::atoi(argv[4])) : 8000;

    std::vector<float> clip(static_cast<size_t>(sr));
    for (size_t i = 0; i < clip.size(); ++i) {
        clip[i] = 0.5f * std::sin(static_cast<float>(dsp_core::kTwoPi * 220.0 * i / sr));
    }

    dsp_core::RoomInstrument inst;
    inst.prepare(sr, blockSize);
    inst.sampler.setSlot(0, dsp_core::SampleView{clip.data(), clip.size(), sr});

    dsp_core::RoomParams p{};
    p.filterEnabled = true;
    p.cutoffHz = 1600.0;
    p.resonanceQ = 3.5;
    p.envDepthHz = 2400.0;
    p.drive = 0.85;
    p.vhsBias = 0.15;
    p.echoMix = 0.55;
    p.echoTimeSec = 0.24;
    p.echoFeedback = 0.55;
    p.wobbleDepthSec = 0.002;
    p.wetMix = 0.9;
    p.pitchRatio = 0.85;
    p.freeze = true;
    inst.setParameters(p);
    inst.reset();

    // Trigger 4 simultaneous voices for worst-case load
    for (int v = 0; v < 4; ++v) {
        inst.cmdQueue.push(dsp_core::UiCommand{dsp_core::UiCommand::Type::TriggerPad, 0, 0.8f});
    }

    std::vector<float> outL(blockSize), outR(blockSize);
    // Warm up caches
    for (int w = 0; w < 200; ++w) {
        rtRenderInstrument(inst, outL.data(), outR.data(), blockSize);
    }

    std::vector<double> timesUs;
    timesUs.reserve(iters);
    const double budgetUs = 1.0e6 * static_cast<double>(blockSize) / sr;
    size_t exceedances = 0;

    for (size_t i = 0; i < iters; ++i) {
        auto t0 = std::chrono::steady_clock::now();
        rtRenderInstrument(inst, outL.data(), outR.data(), blockSize);
        auto t1 = std::chrono::steady_clock::now();
        const double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
        timesUs.push_back(us);
        if (us > budgetUs) ++exceedances;
        // Drain scope ring periodically like UI thread would
        float tmp = 0.0f;
        while (inst.scopeRing.pop(tmp)) {}
    }

    std::sort(timesUs.begin(), timesUs.end());
    auto pct = [&](double q) {
        const size_t idx = std::min(timesUs.size() - 1,
                                    static_cast<size_t>(q * static_cast<double>(timesUs.size())));
        return timesUs[idx];
    };

    std::cout << "SR=" << sr << "\n";
    std::cout << "BLOCK=" << blockSize << "\n";
    std::cout << "BUDGET_US=" << budgetUs << "\n";
    std::cout << "MEDIAN_US=" << pct(0.50) << "\n";
    std::cout << "P99_US=" << pct(0.99) << "\n";
    std::cout << "P999_US=" << pct(0.999) << "\n";
    std::cout << "MAX_US=" << timesUs.back() << "\n";
    std::cout << "EXCEEDANCES=" << exceedances << "\n";
    return 0;
}

static int runLimiterCheckMode(int argc, char** argv) {
    if (argc < 5) return 2;
    const double sr = std::atof(argv[2]);
    std::vector<float> interleaved;
    if (!readFloatFile(argv[3], interleaved) || (interleaved.size() % 2) != 0) return 2;

    dsp_core::LookaheadLimiter lim;
    lim.prepare(sr);
    lim.reset();

    const size_t frames = interleaved.size() / 2;
    for (size_t i = 0; i < frames; ++i) {
        lim.processFrame(interleaved[2 * i], interleaved[2 * i + 1]);
    }
    if (!writeFloatFile(argv[4], interleaved)) return 2;
    std::cout << "LATENCY=" << lim.latencySamples() << "\n";
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: dsp_runner <fx|naive_sat|os_check|limiter_check|chaos|bench> ...\n";
        return 2;
    }
    const std::string mode = argv[1];
    if (mode == "fx") return runFxMode(argc, argv);
    if (mode == "naive_sat") return runNaiveSatMode(argc, argv);
    if (mode == "os_check") return runOsCheckMode(argc, argv);
    if (mode == "limiter_check") return runLimiterCheckMode(argc, argv);
    if (mode == "chaos") return runChaosMode();
    if (mode == "bench") return runBenchMode(argc, argv);
    std::cerr << "Unknown mode: " << mode << "\n";
    return 2;
}
