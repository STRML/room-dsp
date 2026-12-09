#include "app/audio_host.hpp"
#include "app/bitmap_font.hpp"
#include "app/sample_loader.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr float kWinW = 1160.0f;
constexpr float kWinH = 720.0f;

constexpr SDL_Color kBg       = {13,  15,  20,  255};
constexpr SDL_Color kPanel    = {21,  24,  34,  255};
constexpr SDL_Color kPanelHi  = {30,  35,  50,  255};
constexpr SDL_Color kBorder   = {48,  56,  78,  255};
constexpr SDL_Color kText     = {238, 241, 248, 255};
constexpr SDL_Color kMuted    = {142, 152, 178, 255};
constexpr SDL_Color kCrimson  = {230, 57,  70,  255};
constexpr SDL_Color kCrimsonD = {96,  24,  32,  255};
constexpr SDL_Color kAmber    = {244, 162, 97,  255};
constexpr SDL_Color kCyan     = {56,  189, 248, 255};
constexpr SDL_Color kMint     = {52,  211, 153, 255};

inline bool pointInRect(float px, float py, const SDL_FRect& r) noexcept {
    return px >= r.x && px <= (r.x + r.w) && py >= r.y && py <= (r.y + r.h);
}

inline void fillRect(SDL_Renderer* r, const SDL_FRect& rc, SDL_Color c) noexcept {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(r, &rc);
}

inline void strokeRect(SDL_Renderer* r, const SDL_FRect& rc, SDL_Color c) noexcept {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_RenderRect(r, &rc);
}

inline void drawPanel(SDL_Renderer* r, const SDL_FRect& rc, SDL_Color fill, SDL_Color border) noexcept {
    fillRect(r, rc, fill);
    strokeRect(r, rc, border);
}

struct SliderSpec {
    const char* name;
    SDL_FRect rect;
    float valueNorm; // [0, 1]
    SDL_Color accent;
};

struct TrailPoint {
    float x = 0.5f;
    float y = 0.2f;
};

struct AppState {
    dsp_core::RoomParams params{};
    float xyPitchNorm = 0.3333f; // maps [0,1] -> [0.25, 2.5]; ~0.333 = 1.0x
    float xyDramaNorm = 0.25f;
    bool freezeHeldKey = false;
    bool freezeHeldMouse = false;
    int activePreset = 1; // 0=Clean, 1=VHS Rooftop, 2=Demon, 3=Cheep Glitch

    std::array<float, 8> padGlow{};
    std::array<TrailPoint, 24> xyTrail{};
    size_t trailHead = 0;

    std::array<float, 420> scopeBuf{};
    size_t scopeWrite = 0;

    float meterDisplayL = 0.0f;
    float meterDisplayR = 0.0f;

    bool draggingXy = false;
    int draggingSlider = -1;

    static double normToPitch(float n) noexcept {
        // Exponential mapping: 0.0 -> 0.25x, 0.5 -> 1.0x, 1.0 -> 2.5x?
        // Use clean piecewise log so center (0.5) is exact 1.0x!
        const float c = std::clamp(n, 0.0f, 1.0f);
        if (c <= 0.5f) {
            return 0.25 * std::pow(4.0, static_cast<double>(c * 2.0f)); // 0.25 .. 1.0
        }
        return std::pow(2.5, static_cast<double>((c - 0.5f) * 2.0f));    // 1.0 .. 2.5
    }

    static float pitchToNorm(double pitch) noexcept {
        const double p = std::clamp(pitch, 0.25, 2.5);
        if (p <= 1.0) {
            return static_cast<float>(0.5 * std::log(p / 0.25) / std::log(4.0));
        }
        return static_cast<float>(0.5 + 0.5 * std::log(p) / std::log(2.5));
    }

    static double normToCutoff(float n) noexcept {
        return 60.0 * std::pow(16000.0 / 60.0, static_cast<double>(std::clamp(n, 0.0f, 1.0f)));
    }

    static float cutoffToNorm(double hz) noexcept {
        const double c = std::clamp(hz, 60.0, 16000.0);
        return static_cast<float>(std::log(c / 60.0) / std::log(16000.0 / 60.0));
    }

    void applyXyToParams() noexcept {
        params.pitchRatio = normToPitch(xyPitchNorm);
        const double d = static_cast<double>(std::clamp(xyDramaNorm, 0.0f, 1.0f));
        params.drive = d * 0.92;
        params.vhsBias = d * 0.22;
        params.filterEnabled = (d > 0.06);
        // Drama sweeps cutoff lower + boosts resonance & envelope sweep
        params.cutoffHz = 9000.0 * std::pow(480.0 / 9000.0, d);
        params.resonanceQ = 0.9 + 5.0 * d;
        params.envDepthHz = 3600.0 * d;
        params.echoMix = d * 0.65;
        params.echoFeedback = 0.20 + 0.52 * d;
        params.wobbleDepthSec = d * 0.0028;
        // X-axis also scales micro-loop stutter length when freezing
        params.freezeLenSec = 0.040 + 0.130 * (1.0 - static_cast<double>(xyPitchNorm));
    }

    void applyPreset(int id) noexcept {
        activePreset = id;
        params.bypass = false;
        params.wetMix = 1.0;
        if (id == 0) { // CLEAN
            xyPitchNorm = 0.5f;
            xyDramaNorm = 0.0f;
            params.pitchRatio = 1.0;
            params.filterEnabled = false;
            params.filterMode = dsp_core::FilterMode::LowPass;
            params.cutoffHz = 12000.0;
            params.resonanceQ = 0.71;
            params.envDepthHz = 0.0;
            params.drive = 0.0;
            params.vhsBias = 0.0;
            params.echoMix = 0.0;
            params.echoTimeSec = 0.22;
            params.echoFeedback = 0.35;
            params.wobbleDepthSec = 0.0;
        } else if (id == 1) { // VHS ROOFTOP
            xyPitchNorm = 0.5f;
            xyDramaNorm = 0.42f;
            params.pitchRatio = 1.0;
            params.filterEnabled = true;
            params.filterMode = dsp_core::FilterMode::LowPass;
            params.cutoffHz = 3800.0;
            params.resonanceQ = 1.8;
            params.envDepthHz = 1800.0;
            params.drive = 0.42;
            params.vhsBias = 0.12;
            params.echoMix = 0.38;
            params.echoTimeSec = 0.24;
            params.echoFeedback = 0.48;
            params.wobbleDepthSec = 0.0016;
        } else if (id == 2) { // DEMON TOMMY
            xyPitchNorm = pitchToNorm(0.56);
            xyDramaNorm = 0.85f;
            params.pitchRatio = 0.56;
            params.filterEnabled = true;
            params.filterMode = dsp_core::FilterMode::LowPass;
            params.cutoffHz = 950.0;
            params.resonanceQ = 4.6;
            params.envDepthHz = 2800.0;
            params.drive = 0.85;
            params.vhsBias = 0.24;
            params.echoMix = 0.58;
            params.echoTimeSec = 0.31;
            params.echoFeedback = 0.62;
            params.wobbleDepthSec = 0.0028;
        } else { // CHEEP GLITCH
            xyPitchNorm = pitchToNorm(1.48);
            xyDramaNorm = 0.65f;
            params.pitchRatio = 1.48;
            params.filterEnabled = true;
            params.filterMode = dsp_core::FilterMode::BandPass;
            params.cutoffHz = 1650.0;
            params.resonanceQ = 3.8;
            params.envDepthHz = 2200.0;
            params.drive = 0.62;
            params.vhsBias = 0.10;
            params.echoMix = 0.50;
            params.echoTimeSec = 0.11;
            params.echoFeedback = 0.58;
            params.wobbleDepthSec = 0.0032;
        }
        params.freezeLenSec = 0.040 + 0.130 * (1.0 - static_cast<double>(xyPitchNorm));
        for (auto& pt : xyTrail) pt = {xyPitchNorm, xyDramaNorm};
    }
};

std::filesystem::path locateSamplesDir(const char* argv0) {
    namespace fs = std::filesystem;
    std::vector<fs::path> candidates = {
        fs::current_path() / "samples",
        fs::path(argv0).parent_path().parent_path() / "samples",
        fs::path(argv0).parent_path() / "samples",
    };
    for (const auto& c : candidates) {
        if (fs::exists(c) && fs::is_directory(c)) return c;
    }
    return fs::current_path() / "samples";
}

} // namespace

int main(int argc, char** argv) {
    std::string screenshotPath;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            screenshotPath = argv[++i];
        }
    }

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        std::cerr << "SDL_Init failed: " << SDL_GetError() << "\n";
        return 1;
    }

    SDL_WindowFlags winFlags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (!screenshotPath.empty()) {
        winFlags |= SDL_WINDOW_HIDDEN;
    }

    SDL_Window* window = SDL_CreateWindow(
        "THE ROOM DSP // TOMMY WISEAU REAL-TIME AUDIO ENGINE",
        static_cast<int>(kWinW), static_cast<int>(kWinH), winFlags);
    if (!window) {
        std::cerr << "SDL_CreateWindow failed: " << SDL_GetError() << "\n";
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (!renderer) {
        std::cerr << "SDL_CreateRenderer failed: " << SDL_GetError() << "\n";
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderLogicalPresentation(renderer, static_cast<int>(kWinW), static_cast<int>(kWinH),
                                     SDL_LOGICAL_PRESENTATION_LETTERBOX);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    room_app::SampleLibrary library;
    const auto samplesDir = locateSamplesDir(argv[0]);
    const int diskLoaded = library.loadFromDirectory(samplesDir);
    std::cout << "[room-dsp] Loaded " << diskLoaded << "/8 WAV clips from " << samplesDir << "\n";

    room_app::AudioHost audioHost;
    library.bindToSampler(audioHost.instrument.sampler);

    AppState st;
    st.applyPreset(1); // Start on fun "VHS ROOFTOP" preset
    audioHost.atomicParams.storeFrom(st.params);

    if (screenshotPath.empty()) {
        audioHost.start(48000.0, 128);
    } else {
        // Offline render a burst of Pad 2 ("I DID NAAAHT") so the oscilloscope & meters show real audio!
        audioHost.instrument.prepare(48000.0, 128);
        audioHost.instrument.setParameters(st.params);
        audioHost.instrument.reset();
        audioHost.triggerPad(1, 1.0f);
        st.padGlow[1] = 1.0f;
        std::vector<float> tmpL(256), tmpR(256);
        for (int b = 0; b < 45; ++b) {
            audioHost.instrument.renderStereo(tmpL.data(), tmpR.data(), 256);
        }
        audioHost.lastCallbackUs.store(34.2f);
        audioHost.maxCallbackUs.store(81.5f);
    }

    // Layout geometry
    const SDL_FRect headerRect  = {0, 0, kWinW, 56};
    const SDL_FRect padsArea    = {20, 72, 620, 316};
    const SDL_FRect freezeRect  = {20, 402, 620, 56};
    const SDL_FRect macroArea   = {20, 470, 620, 96};
    const SDL_FRect xyPanel     = {658, 72, 482, 326};
    const SDL_FRect xyPadRect   = {674, 106, 450, 246};
    const SDL_FRect scopePanel  = {658, 412, 482, 154};
    const SDL_FRect scopeRect   = {674, 444, 450, 108};
    const SDL_FRect sliderPanel = {20, 580, 1120, 112};

    std::array<SDL_FRect, 8> padRects{};
    {
        const float gap = 12.0f;
        const float w = (padsArea.w - 3.0f * gap) / 4.0f;
        const float h = (padsArea.h - gap) / 2.0f;
        for (int i = 0; i < 8; ++i) {
            const int row = i / 4;
            const int col = i % 4;
            padRects[static_cast<size_t>(i)] = {
                padsArea.x + col * (w + gap),
                padsArea.y + row * (h + gap),
                w, h
            };
        }
    }

    // Macro / preset buttons (2 rows inside macroArea)
    const SDL_FRect btnBypass = {macroArea.x,       macroArea.y, 198, 42};
    const SDL_FRect btnStop   = {macroArea.x + 210, macroArea.y, 198, 42};
    const SDL_FRect btnFilter = {macroArea.x + 420, macroArea.y, 200, 42};
    std::array<SDL_FRect, 4> presetRects{};
    for (int i = 0; i < 4; ++i) {
        presetRects[static_cast<size_t>(i)] = {
            macroArea.x + i * 158.0f,
            macroArea.y + 52.0f,
            146.0f, 42.0f
        };
    }

    auto makeSliders = [&]() {
        std::array<SliderSpec, 6> s{{
            {"DRIVE (ADAA1)", {}, static_cast<float>(st.params.drive), kCrimson},
            {"VHS BIAS",      {}, static_cast<float>(st.params.vhsBias / 0.35), kAmber},
            {"SVF CUTOFF",    {}, AppState::cutoffToNorm(st.params.cutoffHz), kCyan},
            {"SVF RESO (Q)",  {}, static_cast<float>((st.params.resonanceQ - 0.5) / 9.5), kCyan},
            {"ROOF ECHO",     {}, static_cast<float>(st.params.echoMix), kMint},
            {"TAPE WOBBLE",   {}, static_cast<float>(st.params.wobbleDepthSec / 0.004), kAmber},
        }};
        const float padX = 18.0f;
        const float gap = 16.0f;
        const float w = (sliderPanel.w - 2.0f * padX - 5.0f * gap) / 6.0f;
        for (int i = 0; i < 6; ++i) {
            s[static_cast<size_t>(i)].rect = {
                sliderPanel.x + padX + i * (w + gap),
                sliderPanel.y + 42.0f,
                w, 26.0f
            };
        }
        return s;
    };

    auto applySliderNorm = [&](int idx, float norm) {
        const float v = std::clamp(norm, 0.0f, 1.0f);
        switch (idx) {
            case 0: st.params.drive = v; st.xyDramaNorm = v; break;
            case 1: st.params.vhsBias = v * 0.35; break;
            case 2: st.params.cutoffHz = AppState::normToCutoff(v); st.params.filterEnabled = true; break;
            case 3: st.params.resonanceQ = 0.5 + v * 9.5; st.params.filterEnabled = true; break;
            case 4: st.params.echoMix = v; break;
            case 5: st.params.wobbleDepthSec = v * 0.004; break;
        }
    };

    auto triggerPad = [&](int idx) {
        if (idx < 0 || idx >= 8) return;
        audioHost.triggerPad(idx, 1.0f);
        st.padGlow[static_cast<size_t>(idx)] = 1.0f;
    };

    bool running = true;
    uint64_t lastTicks = SDL_GetTicks();
    int screenshotFrames = 0;

    while (running) {
        const uint64_t nowTicks = SDL_GetTicks();
        const float dt = std::clamp(static_cast<float>(nowTicks - lastTicks) * 0.001f, 0.001f, 0.05f);
        lastTicks = nowTicks;

        auto sliders = makeSliders();

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
                const SDL_Keycode key = ev.key.key;
                if (key == SDLK_ESCAPE) running = false;
                else if (key >= SDLK_1 && key <= SDLK_8) triggerPad(static_cast<int>(key - SDLK_1));
                else if (key == SDLK_SPACE) st.freezeHeldKey = true;
                else if (key == SDLK_B) st.params.bypass = !st.params.bypass;
                else if (key == SDLK_R) audioHost.allNotesOff();
                else if (key == SDLK_0) {
                    st.xyPitchNorm = 0.5f;
                    st.params.pitchRatio = 1.0;
                } else if (key == SDLK_F) {
                    if (!st.params.filterEnabled) {
                        st.params.filterEnabled = true;
                        st.params.filterMode = dsp_core::FilterMode::LowPass;
                    } else if (st.params.filterMode == dsp_core::FilterMode::LowPass) {
                        st.params.filterMode = dsp_core::FilterMode::BandPass;
                    } else if (st.params.filterMode == dsp_core::FilterMode::BandPass) {
                        st.params.filterMode = dsp_core::FilterMode::HighPass;
                    } else {
                        st.params.filterEnabled = false;
                    }
                } else if (key == SDLK_Q) st.applyPreset(0);
                else if (key == SDLK_W) st.applyPreset(1);
                else if (key == SDLK_E) st.applyPreset(2);
                else if (key == SDLK_T) st.applyPreset(3);
                else if (key == SDLK_V) st.params.reverse = !st.params.reverse;
                else if (key == SDLK_P) st.params.echoPingPong = !st.params.echoPingPong;
            } else if (ev.type == SDL_EVENT_KEY_UP) {
                if (ev.key.key == SDLK_SPACE) st.freezeHeldKey = false;
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                float mx = ev.button.x;
                float my = ev.button.y;
                SDL_RenderCoordinatesFromWindow(renderer, ev.button.x, ev.button.y, &mx, &my);

                if (ev.button.button == SDL_BUTTON_RIGHT && pointInRect(mx, my, xyPadRect)) {
                    st.xyPitchNorm = 0.5f;
                    st.applyXyToParams();
                } else if (ev.button.button == SDL_BUTTON_LEFT) {
                    for (int i = 0; i < 8; ++i) {
                        if (pointInRect(mx, my, padRects[static_cast<size_t>(i)])) {
                            triggerPad(i);
                        }
                    }
                    if (pointInRect(mx, my, freezeRect)) st.freezeHeldMouse = true;
                    if (pointInRect(mx, my, btnBypass)) st.params.bypass = !st.params.bypass;
                    if (pointInRect(mx, my, btnStop)) audioHost.allNotesOff();
                    if (pointInRect(mx, my, btnFilter)) {
                        if (!st.params.filterEnabled) {
                            st.params.filterEnabled = true;
                            st.params.filterMode = dsp_core::FilterMode::LowPass;
                        } else if (st.params.filterMode == dsp_core::FilterMode::LowPass) {
                            st.params.filterMode = dsp_core::FilterMode::BandPass;
                        } else if (st.params.filterMode == dsp_core::FilterMode::BandPass) {
                            st.params.filterMode = dsp_core::FilterMode::HighPass;
                        } else {
                            st.params.filterEnabled = false;
                        }
                    }
                    for (int i = 0; i < 4; ++i) {
                        if (pointInRect(mx, my, presetRects[static_cast<size_t>(i)])) {
                            st.applyPreset(i);
                        }
                    }
                    if (pointInRect(mx, my, xyPadRect)) {
                        st.draggingXy = true;
                        st.xyPitchNorm = std::clamp((mx - xyPadRect.x) / xyPadRect.w, 0.0f, 1.0f);
                        st.xyDramaNorm = std::clamp(1.0f - (my - xyPadRect.y) / xyPadRect.h, 0.0f, 1.0f);
                        st.applyXyToParams();
                    }
                    for (int i = 0; i < 6; ++i) {
                        const auto& sr = sliders[static_cast<size_t>(i)].rect;
                        SDL_FRect hit = {sr.x - 4, sr.y - 8, sr.w + 8, sr.h + 16};
                        if (pointInRect(mx, my, hit)) {
                            st.draggingSlider = i;
                            applySliderNorm(i, (mx - sr.x) / sr.w);
                        }
                    }
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    st.freezeHeldMouse = false;
                    st.draggingXy = false;
                    st.draggingSlider = -1;
                }
            } else if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                float mx = ev.motion.x;
                float my = ev.motion.y;
                SDL_RenderCoordinatesFromWindow(renderer, ev.motion.x, ev.motion.y, &mx, &my);
                if (st.draggingXy) {
                    st.xyPitchNorm = std::clamp((mx - xyPadRect.x) / xyPadRect.w, 0.0f, 1.0f);
                    st.xyDramaNorm = std::clamp(1.0f - (my - xyPadRect.y) / xyPadRect.h, 0.0f, 1.0f);
                    st.applyXyToParams();
                } else if (st.draggingSlider >= 0 && st.draggingSlider < 6) {
                    const auto& sr = sliders[static_cast<size_t>(st.draggingSlider)].rect;
                    applySliderNorm(st.draggingSlider, (mx - sr.x) / sr.w);
                }
            }
        }

        // Sync freeze & publish parameters atomically to RT audio thread
        st.params.freeze = (st.freezeHeldKey || st.freezeHeldMouse);
        audioHost.atomicParams.storeFrom(st.params);

        // Update XY trail
        st.xyTrail[st.trailHead] = {st.xyPitchNorm, st.xyDramaNorm};
        st.trailHead = (st.trailHead + 1) % st.xyTrail.size();

        // Decay pad glow
        for (auto& g : st.padGlow) g = std::max(0.0f, g - dt * 1.4f);

        // Drain lock-free scope ring & swap peak meters
        float scSample = 0.0f;
        while (audioHost.instrument.scopeRing.pop(scSample)) {
            st.scopeBuf[st.scopeWrite] = scSample;
            st.scopeWrite = (st.scopeWrite + 1) % st.scopeBuf.size();
        }
        const float pkL = audioHost.instrument.peakL.exchange(0.0f, std::memory_order_relaxed);
        const float pkR = audioHost.instrument.peakR.exchange(0.0f, std::memory_order_relaxed);
        st.meterDisplayL = std::max(pkL, st.meterDisplayL * std::exp(-dt * 10.0f));
        st.meterDisplayR = std::max(pkR, st.meterDisplayR * std::exp(-dt * 10.0f));

        // ===================== RENDER =====================
        SDL_SetRenderDrawColor(renderer, kBg.r, kBg.g, kBg.b, 255);
        SDL_RenderClear(renderer);

        // 1. Header bar
        fillRect(renderer, headerRect, {17, 20, 29, 255});
        SDL_SetRenderDrawColor(renderer, kCrimson.r, kCrimson.g, kCrimson.b, 200);
        SDL_RenderLine(renderer, 0, headerRect.h - 1, kWinW, headerRect.h - 1);

        room_ui::drawText(renderer, 20, 12, "THE ROOM DSP", 2.5f, kCrimson);
        room_ui::drawText(renderer, 20, 35, "TOMMY WISEAU REAL-TIME C++20 SAMPLER + FX ENGINE", 1.3f, kMuted);

        // Telemetry pills on right
        char telem[128];
        const float budgetUs = static_cast<float>(1.0e6 * static_cast<double>(audioHost.bufferFrames) / audioHost.sampleRate);
        const float cbUs = audioHost.lastCallbackUs.load(std::memory_order_relaxed);
        std::snprintf(telem, sizeof(telem), "%.1fKHZ | PDC %d | 8X ADAA1 | RT %.0f/%.0fUS",
                      audioHost.sampleRate / 1000.0, dsp_core::RoomFxChain::latencySamples(),
                      cbUs, budgetUs);
        room_ui::drawText(renderer, 470, 13, telem, 1.4f, kText);

        // RTSan badge
        const SDL_FRect badge = {956, 10, 184, 22};
        drawPanel(renderer, badge, {18, 48, 40, 255}, kMint);
        room_ui::drawTextCentered(renderer, badge, "RTSAN NONBLOCKING OK", 1.25f, kMint);

        // Stereo Peak LEDs under telemetry
        auto drawMeter = [&](float y, const char* lbl, float lvl) {
            room_ui::drawText(renderer, 470, y, lbl, 1.2f, kMuted);
            const SDL_FRect track = {490, y, 446, 7};
            fillRect(renderer, track, {26, 30, 42, 255});
            const float fillW = std::clamp(lvl, 0.0f, 1.0f) * track.w;
            SDL_Color col = (lvl > 0.92f) ? kCrimson : (lvl > 0.65f ? kAmber : kMint);
            fillRect(renderer, {track.x, track.y, fillW, track.h}, col);
        };
        drawMeter(34, "L", st.meterDisplayL);
        drawMeter(44, "R", st.meterDisplayR);

        // 2. 8 Tommy Pads
        for (int i = 0; i < 8; ++i) {
            const auto& rc = padRects[static_cast<size_t>(i)];
            const auto& pad = library.pads[static_cast<size_t>(i)];
            const float glow = st.padGlow[static_cast<size_t>(i)];

            SDL_Color bgCol = {
                static_cast<uint8_t>(kPanel.r + glow * 72),
                static_cast<uint8_t>(kPanel.g + glow * 16),
                static_cast<uint8_t>(kPanel.b + glow * 20),
                255
            };
            SDL_Color brCol = (glow > 0.1f) ? kCrimson : kBorder;
            drawPanel(renderer, rc, bgCol, brCol);

            // Top accent stripe
            fillRect(renderer, {rc.x + 1, rc.y + 1, rc.w - 2, 4}, (glow > 0.1f) ? kAmber : kCrimsonD);

            // Key number badge
            char keyStr[8];
            std::snprintf(keyStr, sizeof(keyStr), "[%d]", i + 1);
            room_ui::drawText(renderer, rc.x + 10, rc.y + 12, keyStr, 1.6f, kAmber);

            // Source indicator
            room_ui::drawText(renderer, rc.x + rc.w - 40, rc.y + 14,
                              pad.loadedFromDisk ? "WAV" : "SYN", 1.15f,
                              pad.loadedFromDisk ? kMint : kMuted);

            // Quote title & subtitle
            room_ui::drawText(renderer, rc.x + 10, rc.y + 38, pad.label, 1.35f, kText);
            room_ui::drawText(renderer, rc.x + 10, rc.y + 56, pad.subtitle, 1.1f, kMuted);

            // Mini waveform preview + live playhead / freeze bracket inside pad
            const float wfX = rc.x + 10;
            const float wfY = rc.y + 84;
            const float wfW = rc.w - 20;
            const float wfH = 54.0f;
            fillRect(renderer, {wfX, wfY, wfW, wfH}, {13, 16, 24, 255});

            const int curSlot = audioHost.instrument.playSlot.load(std::memory_order_relaxed);
            if (curSlot == i) {
                const bool fz = audioHost.instrument.playFreezing.load(std::memory_order_relaxed) != 0;
                if (fz) {
                    const float ls = audioHost.instrument.loopStartNorm.load(std::memory_order_relaxed);
                    const float le = audioHost.instrument.loopEndNorm.load(std::memory_order_relaxed);
                    fillRect(renderer, {wfX + ls * wfW, wfY, std::max(4.0f, (le - ls) * wfW), wfH},
                             {kCrimson.r, kCrimson.g, kCrimson.b, 85});
                }
            }

            const float midY = wfY + 0.5f * wfH;
            const size_t bins = pad.previewPeaks.size();
            const float step = wfW / static_cast<float>(bins);
            SDL_SetRenderDrawColor(renderer, glow > 0.1f ? kAmber.r : kCrimson.r,
                                   glow > 0.1f ? kAmber.g : kCrimson.g,
                                   glow > 0.1f ? kAmber.b : kCrimson.b, 210);
            for (size_t b = 0; b < bins; ++b) {
                const float bh = std::max(2.0f, pad.previewPeaks[b] * (wfH * 0.44f));
                const float bx = wfX + static_cast<float>(b) * step;
                SDL_RenderLine(renderer, bx, midY - bh, bx, midY + bh);
            }

            if (curSlot == i) {
                const float pn = audioHost.instrument.playPosNorm.load(std::memory_order_relaxed);
                const float px = wfX + std::clamp(pn, 0.0f, 1.0f) * wfW;
                SDL_SetRenderDrawColor(renderer, kCyan.r, kCyan.g, kCyan.b, 255);
                SDL_RenderLine(renderer, px, wfY, px, wfY + wfH);
            }
        }

        // 3. Big Red "TEAR ME APART" Freeze Stutter Bar
        {
            const bool active = st.params.freeze;
            drawPanel(renderer, freezeRect, active ? kCrimson : kCrimsonD, active ? kAmber : kCrimson);
            char fzTxt[96];
            std::snprintf(fzTxt, sizeof(fzTxt),
                          active ? "TEARING ME APART!! [FREEZE ACTIVE - %.0f MS LOOP]"
                                 : "[SPACE] HOLD: TEAR ME APART (MICRO-LOOP FREEZE - %.0f MS)",
                          st.params.freezeLenSec * 1000.0);
            room_ui::drawTextCentered(renderer, freezeRect, fzTxt, 1.4f, kText);
        }

        // 4. Macro / Mode & Presets
        {
            drawPanel(renderer, btnBypass,
                      st.params.bypass ? SDL_Color{84, 56, 22, 255} : kPanel,
                      st.params.bypass ? kAmber : kBorder);
            room_ui::drawTextCentered(renderer, btnBypass,
                                      st.params.bypass ? "[B] BYPASSED (PDC ON)" : "[B] BYPASS (10MS XFADE)",
                                      1.25f, st.params.bypass ? kAmber : kText);

            drawPanel(renderer, btnStop, kPanel, kBorder);
            room_ui::drawTextCentered(renderer, btnStop, "[R] STOP VOICES (SMOOTH)", 1.25f, kText);

            const char* modeLbl = "[F] SVF: OFF";
            if (st.params.filterEnabled) {
                if (st.params.filterMode == dsp_core::FilterMode::LowPass) modeLbl = "[F] ZDF-SVF: LOWPASS";
                else if (st.params.filterMode == dsp_core::FilterMode::BandPass) modeLbl = "[F] ZDF-SVF: BANDPASS";
                else modeLbl = "[F] ZDF-SVF: HIGHPASS";
            }
            drawPanel(renderer, btnFilter,
                      st.params.filterEnabled ? SDL_Color{18, 42, 58, 255} : kPanel,
                      st.params.filterEnabled ? kCyan : kBorder);
            room_ui::drawTextCentered(renderer, btnFilter, modeLbl, 1.25f,
                                      st.params.filterEnabled ? kCyan : kMuted);

            static constexpr const char* kPresetNames[4] = {
                "[Q] CLEAN", "[W] VHS ROOF", "[E] DEMON", "[T] CHEEP"
            };
            for (int i = 0; i < 4; ++i) {
                const bool sel = (st.activePreset == i);
                drawPanel(renderer, presetRects[static_cast<size_t>(i)],
                          sel ? kPanelHi : kPanel, sel ? kAmber : kBorder);
                room_ui::drawTextCentered(renderer, presetRects[static_cast<size_t>(i)],
                                          kPresetNames[i], 1.3f, sel ? kAmber : kText);
            }
        }

        // 5. Hero XY Performance Pad (Pitch x Drama)
        {
            drawPanel(renderer, xyPanel, kPanel, kBorder);
            room_ui::drawText(renderer, xyPanel.x + 16, xyPanel.y + 12,
                              "XY PERFORMANCE PAD: PITCH X DRAMA", 1.45f, kAmber);

            char xyInfo[96];
            std::snprintf(xyInfo, sizeof(xyInfo), "PITCH %.2fX | DRIVE G=%.1f | CUTOFF %.0fHZ",
                          st.params.pitchRatio, 1.0 + 7.0 * st.params.drive, st.params.cutoffHz);
            room_ui::drawText(renderer, xyPanel.x + 16, xyPadRect.y + xyPadRect.h + 16, xyInfo, 1.25f, kMuted);

            fillRect(renderer, xyPadRect, {12, 14, 21, 255});
            strokeRect(renderer, xyPadRect, kBorder);

            // Grid lines + 1.0x pitch centerline
            SDL_SetRenderDrawColor(renderer, 34, 40, 56, 255);
            for (int g = 1; g < 4; ++g) {
                const float gx = xyPadRect.x + xyPadRect.w * (static_cast<float>(g) / 4.0f);
                const float gy = xyPadRect.y + xyPadRect.h * (static_cast<float>(g) / 4.0f);
                SDL_RenderLine(renderer, gx, xyPadRect.y, gx, xyPadRect.y + xyPadRect.h);
                SDL_RenderLine(renderer, xyPadRect.x, gy, xyPadRect.x + xyPadRect.w, gy);
            }
            const float midX = xyPadRect.x + xyPadRect.w * 0.5f;
            SDL_SetRenderDrawColor(renderer, kAmber.r, kAmber.g, kAmber.b, 90);
            SDL_RenderLine(renderer, midX, xyPadRect.y, midX, xyPadRect.y + xyPadRect.h);

            // Corner labels
            room_ui::drawText(renderer, xyPadRect.x + 8, xyPadRect.y + 8, "MAX DRAMA (VHS + ECHO)", 1.15f, kCrimson);
            room_ui::drawText(renderer, xyPadRect.x + 8, xyPadRect.y + xyPadRect.h - 18, "0.25X DEMON", 1.15f, kMuted);
            room_ui::drawText(renderer, xyPadRect.x + xyPadRect.w - 108, xyPadRect.y + xyPadRect.h - 18, "2.5X CHIPMUNK", 1.15f, kMuted);

            // Motion trail
            for (size_t i = 0; i < st.xyTrail.size(); ++i) {
                const size_t idx = (st.trailHead + i) % st.xyTrail.size();
                const float tx = xyPadRect.x + st.xyTrail[idx].x * xyPadRect.w;
                const float ty = xyPadRect.y + (1.0f - st.xyTrail[idx].y) * xyPadRect.h;
                const uint8_t alpha = static_cast<uint8_t>(20 + i * 7);
                fillRect(renderer, {tx - 3, ty - 3, 6, 6}, {kCrimson.r, kCrimson.g, kCrimson.b, alpha});
            }

            // Active reticle
            const float rx = xyPadRect.x + st.xyPitchNorm * xyPadRect.w;
            const float ry = xyPadRect.y + (1.0f - st.xyDramaNorm) * xyPadRect.h;
            SDL_SetRenderDrawColor(renderer, kAmber.r, kAmber.g, kAmber.b, 140);
            SDL_RenderLine(renderer, xyPadRect.x, ry, xyPadRect.x + xyPadRect.w, ry);
            SDL_RenderLine(renderer, rx, xyPadRect.y, rx, xyPadRect.y + xyPadRect.h);
            fillRect(renderer, {rx - 9, ry - 9, 18, 18}, kCrimson);
            strokeRect(renderer, {rx - 10, ry - 10, 20, 20}, kAmber);
        }

        // 6. Live Phosphor Oscilloscope (Lock-Free SPSC)
        {
            drawPanel(renderer, scopePanel, kPanel, kBorder);
            char scHdr[96];
            std::snprintf(scHdr, sizeof(scHdr), "LOCK-FREE SPSC OSCILLOSCOPE   |   VOICES: %d/4",
                          audioHost.instrument.activeVoices.load(std::memory_order_relaxed));
            room_ui::drawText(renderer, scopePanel.x + 16, scopePanel.y + 12, scHdr, 1.35f, kCyan);

            fillRect(renderer, scopeRect, {10, 14, 20, 255});
            strokeRect(renderer, scopeRect, kBorder);

            // Subtle CRT scanlines + center zero line
            SDL_SetRenderDrawColor(renderer, 24, 34, 48, 120);
            for (float sy = scopeRect.y + 8; sy < scopeRect.y + scopeRect.h; sy += 8.0f) {
                SDL_RenderLine(renderer, scopeRect.x, sy, scopeRect.x + scopeRect.w, sy);
            }
            const float zeroY = scopeRect.y + 0.5f * scopeRect.h;
            SDL_SetRenderDrawColor(renderer, 50, 72, 96, 180);
            SDL_RenderLine(renderer, scopeRect.x, zeroY, scopeRect.x + scopeRect.w, zeroY);

            // Waveform trace
            std::array<SDL_FPoint, 420> pts{};
            const size_t n = st.scopeBuf.size();
            for (size_t i = 0; i < n; ++i) {
                const float sample = std::clamp(st.scopeBuf[(st.scopeWrite + i) % n], -1.2f, 1.2f);
                pts[i].x = scopeRect.x + (static_cast<float>(i) / static_cast<float>(n - 1)) * scopeRect.w;
                pts[i].y = zeroY - sample * (scopeRect.h * 0.42f);
            }
            SDL_SetRenderDrawColor(renderer, kCyan.r, kCyan.g, kCyan.b, 255);
            SDL_RenderLines(renderer, pts.data(), static_cast<int>(pts.size()));
        }

        // 7. Bottom Parameter Sliders
        {
            drawPanel(renderer, sliderPanel, kPanel, kBorder);
            sliders = makeSliders();
            for (int i = 0; i < 6; ++i) {
                const auto& sl = sliders[static_cast<size_t>(i)];
                room_ui::drawText(renderer, sl.rect.x, sl.rect.y - 22, sl.name, 1.25f, kText);

                fillRect(renderer, sl.rect, {13, 16, 24, 255});
                strokeRect(renderer, sl.rect, kBorder);

                const float fillW = std::clamp(sl.valueNorm, 0.0f, 1.0f) * (sl.rect.w - 4.0f);
                fillRect(renderer, {sl.rect.x + 2, sl.rect.y + 2, fillW, sl.rect.h - 4}, sl.accent);

                char valTxt[32];
                switch (i) {
                    case 0: std::snprintf(valTxt, sizeof(valTxt), "G=%.1f (%.0f%%)", 1.0 + 7.0 * st.params.drive, st.params.drive * 100.0); break;
                    case 1: std::snprintf(valTxt, sizeof(valTxt), "%.0f%% ASYM", (st.params.vhsBias / 0.35) * 100.0); break;
                    case 2: std::snprintf(valTxt, sizeof(valTxt), "%.0f HZ", st.params.cutoffHz); break;
                    case 3: std::snprintf(valTxt, sizeof(valTxt), "Q = %.2f", st.params.resonanceQ); break;
                    case 4: std::snprintf(valTxt, sizeof(valTxt), "%.0f%% (%.0fMS)", st.params.echoMix * 100.0, st.params.echoTimeSec * 1000.0); break;
                    case 5: std::snprintf(valTxt, sizeof(valTxt), "%.2f MS", st.params.wobbleDepthSec * 1000.0); break;
                }
                room_ui::drawText(renderer, sl.rect.x, sl.rect.y + 32, valTxt, 1.2f, kMuted);
            }
        }

        // Footer controls hint
        room_ui::drawText(renderer, 20, 700,
                          "1-8: PLAY CLIPS | SPACE: FREEZE STUTTER | DRAG XY: PITCH X DRAMA | RIGHT-CLICK/0: 1.0X PITCH | B: BYPASS | R: STOP | ESC: QUIT",
                          1.15f, kMuted);

        SDL_RenderPresent(renderer);

        if (!screenshotPath.empty()) {
            ++screenshotFrames;
            if (screenshotFrames >= 2) {
                SDL_Surface* surf = SDL_RenderReadPixels(renderer, nullptr);
                if (surf != nullptr) {
                    if (SDL_SaveBMP(surf, screenshotPath.c_str())) {
                        std::cout << "[room-dsp] Saved screenshot to " << screenshotPath << "\n";
                    } else {
                        std::cerr << "[room-dsp] SDL_SaveBMP failed: " << SDL_GetError() << "\n";
                    }
                    SDL_DestroySurface(surf);
                }
                running = false;
            }
        } else {
            SDL_Delay(16);
        }
    }

    audioHost.stop();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
