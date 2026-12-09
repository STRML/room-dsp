LLVM_CXX := /opt/homebrew/opt/llvm@22/bin/clang++
CXX      := clang++
PYTHON   := $(shell if [ -x "$$HOME/.cache/claude/venv/bin/python" ]; then echo "$$HOME/.cache/claude/venv/bin/python"; else echo python3; fi)

PKG_CFLAGS := $(shell pkg-config --cflags sdl3 portaudio-2.0 sndfile)
PKG_LIBS   := $(shell pkg-config --libs sdl3 portaudio-2.0 sndfile)

CXXFLAGS_COMMON := -std=c++20 -Wall -Wextra -Wpedantic -I.

.PHONY: all app wasm web test rtsan asan samples run clean

all: app

build:
	@mkdir -p build

app: build/room-dsp

build/room-dsp: app/main.cpp app/audio_host.hpp app/sample_loader.hpp app/bitmap_font.hpp dsp_core/*.hpp | build
	$(CXX) $(CXXFLAGS_COMMON) -O2 $(PKG_CFLAGS) app/main.cpp $(PKG_LIBS) -o $@

build/dsp_runner: tests/dsp_runner.cpp dsp_core/*.hpp | build
	$(LLVM_CXX) $(CXXFLAGS_COMMON) -O2 -Wfunction-effects tests/dsp_runner.cpp -o $@

build/dsp_runner_rtsan: tests/dsp_runner.cpp dsp_core/*.hpp | build
	$(LLVM_CXX) $(CXXFLAGS_COMMON) -O2 -g -fsanitize=realtime -Wfunction-effects tests/dsp_runner.cpp -o $@

build/dsp_runner_asan: tests/dsp_runner.cpp dsp_core/*.hpp | build
	$(LLVM_CXX) $(CXXFLAGS_COMMON) -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer tests/dsp_runner.cpp -o $@

test: build/dsp_runner rtsan asan
	$(PYTHON) tests/verify_dsp.py ./build/dsp_runner

rtsan: build/dsp_runner_rtsan
	./build/dsp_runner_rtsan chaos

asan: build/dsp_runner_asan
	./build/dsp_runner_asan chaos

samples:
	./scripts/fetch_samples.sh

wasm: docs/room_dsp.wasm

docs/room_dsp.wasm: web/wasm_bridge.cpp dsp_core/*.hpp
	@mkdir -p docs
	zig c++ -target wasm32-wasi -std=c++20 -O3 -g0 -fno-exceptions -fno-rtti -mexec-model=reactor -Wl,--strip-all -I. web/wasm_bridge.cpp -o $@
	wasm-opt -O3 --enable-bulk-memory --enable-bulk-memory-opt --enable-nontrapping-float-to-int --enable-sign-ext --enable-mutable-globals $@ -o $@

web: wasm
	$(PYTHON) -m http.server -d docs 8080

run: app
	./build/room-dsp

clean:
	rm -rf build
