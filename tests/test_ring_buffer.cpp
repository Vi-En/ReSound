#include "resound/ring_buffer.hpp"

#include <atomic>
#include <cstdint>
#include <iostream>
#include <thread>
#include <vector>

using namespace resound;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";        \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

int main() {
    // 1. Boundary & wrap-around tests
    SpscRingBuffer<float, 16> small;
    CHECK(small.available_read() == 0, "Initially empty");
    CHECK(small.available_write() == 16, "Initially full write capacity");

    std::vector<float> w1(12);
    for (size_t i = 0; i < w1.size(); ++i) w1[i] = static_cast<float>(i + 1);
    CHECK(small.push(w1.data(), w1.size()) == 12, "Push 12");
    CHECK(small.available_read() == 12, "Avail read 12");
    CHECK(small.available_write() == 4, "Avail write 4");

    // Push past capacity clamps to 4
    CHECK(small.push(w1.data(), 10) == 4, "Push clamps at capacity");
    std::vector<float> r1(10);
    CHECK(small.pop(r1.data(), 10) == 10, "Pop 10");
    for (size_t i = 0; i < 10; ++i) {
        CHECK(r1[i] == static_cast<float>(i + 1), "Values match before wrap");
    }

    // Wrap-around push
    std::vector<float> w2 = {101, 102, 103, 104, 105, 106, 107, 108};
    CHECK(small.push(w2.data(), w2.size()) == 8, "Push wrap-around 8");
    std::vector<float> r2(14);
    CHECK(small.pop(r2.data(), r2.size()) == 14, "Pop wrapped 14");
    CHECK(r2[0] == 11.0f && r2[1] == 12.0f, "Tail before wrap matches");
    CHECK(r2[6] == 101.0f && r2[13] == 108.0f, "Wrapped values match");

    // 2. Multi-threaded stress test: 2,000,000 float samples bit-exact
    constexpr size_t kTotal = 2'000'000;
    SpscRingBuffer<float, 4096> ring;
    std::atomic<bool> mismatch{false};

    std::thread producer([&]() {
        size_t sent = 0;
        std::vector<float> chunk(256);
        while (sent < kTotal) {
            const size_t n = std::min<size_t>(chunk.size(), kTotal - sent);
            for (size_t i = 0; i < n; ++i) {
                chunk[i] = static_cast<float>((sent + i) & 0xFFFFu);
            }
            size_t off = 0;
            while (off < n) {
                const size_t w = ring.push(chunk.data() + off, n - off);
                off += w;
                if (w == 0) std::this_thread::yield();
            }
            sent += n;
        }
    });

    std::thread consumer([&]() {
        size_t recv = 0;
        std::vector<float> chunk(192);
        while (recv < kTotal) {
            const size_t r = ring.pop(chunk.data(), chunk.size());
            if (r == 0) {
                std::this_thread::yield();
                continue;
            }
            for (size_t i = 0; i < r; ++i) {
                const float expected = static_cast<float>((recv + i) & 0xFFFFu);
                if (chunk[i] != expected) {
                    mismatch.store(true);
                    return;
                }
            }
            recv += r;
        }
    });

    producer.join();
    consumer.join();
    CHECK(!mismatch.load(), "2M-sample concurrent SPSC transfer bit-exact");

    std::cout << "[PASS] test_ring_buffer (wrap-around, bounds, 2M-sample SPSC stress)\n";
    return 0;
}
