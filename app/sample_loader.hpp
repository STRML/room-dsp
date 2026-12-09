#pragma once

#include "dsp_core/sample_voice.hpp"
#include "dsp_core/smoothing.hpp"

#include <sndfile.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace room_app {

struct PadSample {
    std::string label;
    std::string subtitle;
    std::string filename;
    std::vector<float> pcm;
    double sampleRate = 48000.0;
    bool loadedFromDisk = false;
    std::array<float, 64> previewPeaks{};
};

struct SampleLibrary {
    static constexpr size_t kNumPads = 8;
    std::array<PadSample, kNumPads> pads;

    SampleLibrary() {
        pads[0] = {"OH HI MARK",       "ROOFTOP ENTRANCE", "01_oh_hi_mark.wav",       {}, 48000.0, false, {}};
        pads[1] = {"I DID NAAAHT",     "IT'S BULLSHIT!",   "02_i_did_naaaht.wav",     {}, 48000.0, false, {}};
        pads[2] = {"TEARING ME APART", "LISA!!",           "03_tearing_me_apart.wav", {}, 48000.0, false, {}};
        pads[3] = {"WHAT A STORY",     "HA HA HA MARK",    "04_what_a_story.wav",     {}, 48000.0, false, {}};
        pads[4] = {"CHEEP CHEEP",      "LITTLE CHICKEN",   "05_cheep_cheep.wav",      {}, 48000.0, false, {}};
        pads[5] = {"SEX LIFE?",        "COFFEE SHOP",      "06_sex_life.wav",         {}, 48000.0, false, {}};
        pads[6] = {"OH HI DOGGY",      "FAV CUSTOMER",     "07_hi_doggy.wav",         {}, 48000.0, false, {}};
        pads[7] = {"FED UP!",          "EVERYBODY BETRAY", "08_fed_up.wav",           {}, 48000.0, false, {}};
    }

    static void buildPreview(PadSample& pad) {
        pad.previewPeaks.fill(0.0f);
        if (pad.pcm.empty()) return;
        const size_t n = pad.pcm.size();
        const size_t bins = pad.previewPeaks.size();
        for (size_t b = 0; b < bins; ++b) {
            const size_t s0 = (b * n) / bins;
            const size_t s1 = std::max(s0 + 1, ((b + 1) * n) / bins);
            float pk = 0.0f;
            for (size_t i = s0; i < std::min(s1, n); ++i) {
                pk = std::max(pk, std::abs(pad.pcm[i]));
            }
            pad.previewPeaks[b] = pk;
        }
    }

    // Formant-synthesized fallback cadence if WAVs haven't been fetched yet.
    static void synthesizeFallback(PadSample& pad, size_t idx) {
        const double sr = 48000.0;
        const double dur = 0.9 + 0.12 * static_cast<double>(idx % 4);
        const size_t N = static_cast<size_t>(sr * dur);
        pad.pcm.assign(N, 0.0f);
        pad.sampleRate = sr;

        const double baseF0 = 115.0 + 14.0 * static_cast<double>(idx);
        const double formant1 = 520.0 + 60.0 * static_cast<double>(idx % 5);
        const double formant2 = 1350.0 + 140.0 * static_cast<double>(idx % 4);
        double phase = 0.0;

        for (size_t i = 0; i < N; ++i) {
            const double t = static_cast<double>(i) / sr;
            const double env = std::sin(dsp_core::kPi * std::min(1.0, t / dur)) *
                               (0.55 + 0.45 * std::sin(dsp_core::kTwoPi * (3.2 + 0.4 * idx) * t));
            const double pitchMod = 1.0 + 0.08 * std::sin(dsp_core::kTwoPi * 2.1 * t)
                                        - 0.12 * (t / dur);
            const double f0 = baseF0 * pitchMod;
            phase += f0 / sr;
            if (phase >= 1.0) phase -= 1.0;

            // Band-limited-ish harmonic pulse + dual vowel formant partials
            double s = 0.0;
            for (int h = 1; h <= 16; ++h) {
                const double fh = h * f0;
                const double d1 = (fh - formant1) / 140.0;
                const double d2 = (fh - formant2) / 220.0;
                const double weight = std::exp(-0.5 * d1 * d1) + 0.65 * std::exp(-0.5 * d2 * d2) + 0.08 / h;
                s += weight * std::sin(dsp_core::kTwoPi * h * phase);
            }
            pad.pcm[i] = static_cast<float>(0.22 * env * std::tanh(0.45 * s));
        }
        buildPreview(pad);
    }

    int loadFromDirectory(const std::filesystem::path& sampleDir) {
        int loadedCount = 0;
        for (size_t i = 0; i < kNumPads; ++i) {
            auto& pad = pads[i];
            const auto path = sampleDir / pad.filename;
            SF_INFO info{};
            SNDFILE* sf = sf_open(path.c_str(), SFM_READ, &info);
            if (sf != nullptr && info.frames > 16 && info.channels >= 1) {
                std::vector<float> raw(static_cast<size_t>(info.frames) * static_cast<size_t>(info.channels));
                const sf_count_t got = sf_readf_float(sf, raw.data(), info.frames);
                sf_close(sf);

                if (got > 16) {
                    pad.pcm.resize(static_cast<size_t>(got));
                    const int ch = info.channels;
                    float peak = 0.0f;
                    for (sf_count_t f = 0; f < got; ++f) {
                        float acc = 0.0f;
                        for (int c = 0; c < ch; ++c) {
                            acc += raw[static_cast<size_t>(f) * static_cast<size_t>(ch) + static_cast<size_t>(c)];
                        }
                        const float v = acc / static_cast<float>(ch);
                        pad.pcm[static_cast<size_t>(f)] = v;
                        peak = std::max(peak, std::abs(v));
                    }
                    // Peak normalize to -1.5 dBFS (0.84) for generous headroom into FX
                    if (peak > 1.0e-5f) {
                        const float norm = 0.84f / peak;
                        for (auto& v : pad.pcm) v *= norm;
                    }
                    pad.sampleRate = static_cast<double>(info.samplerate);
                    pad.loadedFromDisk = true;
                    buildPreview(pad);
                    ++loadedCount;
                    continue;
                }
            } else if (sf != nullptr) {
                sf_close(sf);
            }
            synthesizeFallback(pad, i);
        }
        return loadedCount;
    }

    void bindToSampler(dsp_core::SamplerBank& sampler) const noexcept {
        for (size_t i = 0; i < kNumPads; ++i) {
            sampler.setSlot(i, dsp_core::SampleView{
                pads[i].pcm.data(),
                pads[i].pcm.size(),
                pads[i].sampleRate
            });
        }
    }
};

} // namespace room_app
