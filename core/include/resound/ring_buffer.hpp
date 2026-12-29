#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>

namespace resound {

// Lock-free Single-Producer Single-Consumer ring buffer for real-time audio threads.
// Wait-free for both producer and consumer with cache-line separated indices.
template <typename T, size_t CapacityPow2>
class SpscRingBuffer {
    static_assert(CapacityPow2 > 0 && (CapacityPow2 & (CapacityPow2 - 1)) == 0,
                  "CapacityPow2 must be a power of two");

public:
    static constexpr size_t kCapacity = CapacityPow2;
    static constexpr size_t kMask = CapacityPow2 - 1;

    SpscRingBuffer() = default;

    SpscRingBuffer(const SpscRingBuffer&) = delete;
    SpscRingBuffer& operator=(const SpscRingBuffer&) = delete;

    size_t available_read() const noexcept {
        const size_t w = write_pos_.load(std::memory_order_acquire);
        const size_t r = read_pos_.load(std::memory_order_relaxed);
        return w - r;
    }

    size_t available_write() const noexcept {
        const size_t r = read_pos_.load(std::memory_order_acquire);
        const size_t w = write_pos_.load(std::memory_order_relaxed);
        return kCapacity - (w - r);
    }

    // Clears buffer. Safe to call only when no concurrent push/pop is happening,
    // or from consumer side via consume_all().
    void clear() noexcept {
        write_pos_.store(0, std::memory_order_relaxed);
        read_pos_.store(0, std::memory_order_relaxed);
    }

    void consume_all() noexcept {
        const size_t w = write_pos_.load(std::memory_order_acquire);
        read_pos_.store(w, std::memory_order_release);
    }

    // Returns number of elements actually written (<= count).
    size_t push(const T* data, size_t count) noexcept {
        if (!data || count == 0) return 0;
        const size_t w = write_pos_.load(std::memory_order_relaxed);
        const size_t r = read_pos_.load(std::memory_order_acquire);
        const size_t free_space = kCapacity - (w - r);
        const size_t to_write = std::min(count, free_space);
        if (to_write == 0) return 0;

        const size_t idx = w & kMask;
        const size_t first = std::min(to_write, kCapacity - idx);
        std::memcpy(buffer_.data() + idx, data, first * sizeof(T));
        const size_t second = to_write - first;
        if (second > 0) {
            std::memcpy(buffer_.data(), data + first, second * sizeof(T));
        }

        write_pos_.store(w + to_write, std::memory_order_release);
        return to_write;
    }

    // Returns number of elements actually read (<= count).
    size_t pop(T* out, size_t count) noexcept {
        if (!out || count == 0) return 0;
        const size_t r = read_pos_.load(std::memory_order_relaxed);
        const size_t w = write_pos_.load(std::memory_order_acquire);
        const size_t avail = w - r;
        const size_t to_read = std::min(count, avail);
        if (to_read == 0) return 0;

        const size_t idx = r & kMask;
        const size_t first = std::min(to_read, kCapacity - idx);
        std::memcpy(out, buffer_.data() + idx, first * sizeof(T));
        const size_t second = to_read - first;
        if (second > 0) {
            std::memcpy(out + first, buffer_.data(), second * sizeof(T));
        }

        read_pos_.store(r + to_read, std::memory_order_release);
        return to_read;
    }

    // Drops up to count elements from the read side.
    size_t discard(size_t count) noexcept {
        const size_t r = read_pos_.load(std::memory_order_relaxed);
        const size_t w = write_pos_.load(std::memory_order_acquire);
        const size_t avail = w - r;
        const size_t to_drop = std::min(count, avail);
        if (to_drop > 0) {
            read_pos_.store(r + to_drop, std::memory_order_release);
        }
        return to_drop;
    }

private:
    alignas(64) std::atomic<size_t> write_pos_{0};
    alignas(64) std::atomic<size_t> read_pos_{0};
    alignas(64) std::array<T, CapacityPow2> buffer_{};
};

} // namespace resound
