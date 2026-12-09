#include "dsp_core/room_engine.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

constexpr size_t kMaxWebBlock = 1024;
dsp_core::RoomInstrument* gInst = nullptr;
std::array<std::vector<float>, 8> gSamples{};
std::array<float, kMaxWebBlock> gOutL{};
std::array<float, kMaxWebBlock> gOutR{};

} // namespace

extern "C" {

__attribute__((export_name("room_init")))
void room_init(double sampleRate) {
    if (gInst == nullptr) {
        gInst = new dsp_core::RoomInstrument();
    }
    gInst->prepare(sampleRate, 128);
    gInst->reset();
    for (size_t i = 0; i < 8; ++i) {
        if (!gSamples[i].empty()) {
            gInst->sampler.setSlot(i, dsp_core::SampleView{
                gSamples[i].data(), gSamples[i].size(), sampleRate
            });
        }
    }
}

__attribute__((export_name("room_alloc_slot")))
float* room_alloc_slot(int slotIndex, int numFrames, double sampleRate) {
    if (slotIndex < 0 || slotIndex >= 8 || numFrames <= 0) return nullptr;
    auto& buf = gSamples[static_cast<size_t>(slotIndex)];
    buf.assign(static_cast<size_t>(numFrames), 0.0f);
    if (gInst != nullptr) {
        gInst->sampler.setSlot(static_cast<size_t>(slotIndex), dsp_core::SampleView{
            buf.data(), buf.size(), sampleRate
        });
    }
    return buf.data();
}

__attribute__((export_name("room_out_l")))
float* room_out_l() {
    return gOutL.data();
}

__attribute__((export_name("room_out_r")))
float* room_out_r() {
    return gOutR.data();
}

__attribute__((export_name("room_trigger")))
void room_trigger(int padIndex, float velocity) {
    if (gInst == nullptr) return;
    (void)gInst->cmdQueue.push(dsp_core::UiCommand{
        dsp_core::UiCommand::Type::TriggerPad, padIndex, velocity
    });
}

__attribute__((export_name("room_all_notes_off")))
void room_all_notes_off() {
    if (gInst == nullptr) return;
    (void)gInst->cmdQueue.push(dsp_core::UiCommand{
        dsp_core::UiCommand::Type::AllNotesOff, 0, 0.0f
    });
}

__attribute__((export_name("room_abi_version")))
int room_abi_version() {
    return 2;
}

__attribute__((export_name("room_set_params")))
void room_set_params(int filterEnabled, int filterMode, double cutoffHz, double resonanceQ,
                     double envDepthHz, double drive, double vhsBias, double echoMix,
                     double echoTimeSec, double echoFeedback, double wobbleDepthSec,
                     double wetMix, int bypass, double pitchRatio, int freeze,
                     double freezeLenSec, int echoPingPong, int reverse) {
    if (gInst == nullptr) return;
    dsp_core::RoomParams p{};
    p.filterEnabled = (filterEnabled != 0);
    p.filterMode = static_cast<dsp_core::FilterMode>(filterMode);
    p.cutoffHz = cutoffHz;
    p.resonanceQ = resonanceQ;
    p.envDepthHz = envDepthHz;
    p.drive = drive;
    p.vhsBias = vhsBias;
    p.echoMix = echoMix;
    p.echoTimeSec = echoTimeSec;
    p.echoFeedback = echoFeedback;
    p.wobbleDepthSec = wobbleDepthSec;
    p.wetMix = wetMix;
    p.bypass = (bypass != 0);
    p.pitchRatio = pitchRatio;
    p.freeze = (freeze != 0);
    p.freezeLenSec = freezeLenSec;
    p.echoPingPong = (echoPingPong != 0);
    p.reverse = (reverse != 0);
    gInst->setParameters(p);
}

__attribute__((export_name("room_process")))
void room_process(int numSamples) {
    if (gInst == nullptr || numSamples <= 0) return;
    const size_t n = (static_cast<size_t>(numSamples) > kMaxWebBlock)
        ? kMaxWebBlock
        : static_cast<size_t>(numSamples);
    gInst->renderStereo(gOutL.data(), gOutR.data(), n);
}

__attribute__((export_name("room_peak_l")))
float room_peak_l() {
    return (gInst != nullptr) ? gInst->peakL.exchange(0.0f, std::memory_order_relaxed) : 0.0f;
}

__attribute__((export_name("room_peak_r")))
float room_peak_r() {
    return (gInst != nullptr) ? gInst->peakR.exchange(0.0f, std::memory_order_relaxed) : 0.0f;
}

__attribute__((export_name("room_active_voices")))
int room_active_voices() {
    return (gInst != nullptr) ? gInst->activeVoices.load(std::memory_order_relaxed) : 0;
}

__attribute__((export_name("room_play_slot")))
int room_play_slot() {
    return (gInst != nullptr) ? gInst->playSlot.load(std::memory_order_relaxed) : -1;
}

__attribute__((export_name("room_play_pos")))
float room_play_pos() {
    return (gInst != nullptr) ? gInst->playPosNorm.load(std::memory_order_relaxed) : 0.0f;
}

__attribute__((export_name("room_loop_start")))
float room_loop_start() {
    return (gInst != nullptr) ? gInst->loopStartNorm.load(std::memory_order_relaxed) : 0.0f;
}

__attribute__((export_name("room_loop_end")))
float room_loop_end() {
    return (gInst != nullptr) ? gInst->loopEndNorm.load(std::memory_order_relaxed) : 0.0f;
}

__attribute__((export_name("room_play_freezing")))
int room_play_freezing() {
    return (gInst != nullptr) ? gInst->playFreezing.load(std::memory_order_relaxed) : 0;
}

__attribute__((export_name("room_latency_samples")))
int room_latency_samples() {
    return dsp_core::RoomFxChain::latencySamples();
}

} // extern "C"
