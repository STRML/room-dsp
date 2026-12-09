#pragma once

#include <array>
#include <atomic>
#include <cstddef>

namespace dsp_core {

// Wait-free Single-Producer Single-Consumer (SPSC) ring buffer.
// Safe across the Control Thread <-> Hard Real-Time Audio Thread boundary.
template <typename T, size_t Capacity>
struct SpscRing {
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");
    static_assert(Capacity >= 2, "Capacity must be >= 2");
    static_assert(std::atomic<size_t>::is_always_lock_free, "size_t atomics must be lock-free");

    static constexpr size_t kMask = Capacity - 1;

    std::array<T, Capacity> storage{};
    alignas(64) std::atomic<size_t> writePos{0};
    alignas(64) std::atomic<size_t> readPos{0};

    void clear() noexcept {
        readPos.store(0, std::memory_order_relaxed);
        writePos.store(0, std::memory_order_relaxed);
    }

    // Producer-only. Returns false without blocking if full.
    bool push(const T& item) noexcept {
        const size_t w = writePos.load(std::memory_order_relaxed);
        const size_t nextW = (w + 1) & kMask;
        if (nextW == readPos.load(std::memory_order_acquire)) {
            return false;
        }
        storage[w] = item;
        writePos.store(nextW, std::memory_order_release);
        return true;
    }

    // Consumer-only. Returns false without blocking if empty.
    bool pop(T& out) noexcept {
        const size_t r = readPos.load(std::memory_order_relaxed);
        if (r == writePos.load(std::memory_order_acquire)) {
            return false;
        }
        out = storage[r];
        readPos.store((r + 1) & kMask, std::memory_order_release);
        return true;
    }
};

} // namespace dsp_core
