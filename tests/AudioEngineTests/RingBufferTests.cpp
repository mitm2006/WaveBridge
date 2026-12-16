#include "TestHarness.h"
#include "Core/LockFreeRingBuffer.h"

#include <atomic>
#include <numeric>
#include <thread>
#include <vector>

using wavebridge::LockFreeRingBuffer;

TEST(RingBuffer, BasicWriteReadAndWrapAround) {
    LockFreeRingBuffer<float> rb(8);
    EXPECT_EQ(rb.capacity(), size_t(8));
    EXPECT_EQ(rb.availableRead(), size_t(0));
    EXPECT_EQ(rb.availableWrite(), size_t(8));

    std::vector<float> in1{1.f, 2.f, 3.f, 4.f, 5.f};
    EXPECT_EQ(rb.write(in1.data(), in1.size()), size_t(5));
    EXPECT_EQ(rb.availableRead(), size_t(5));

    std::vector<float> out1(3);
    EXPECT_EQ(rb.read(out1.data(), 3), size_t(3));
    EXPECT_EQ(out1[0], 1.f);
    EXPECT_EQ(out1[2], 3.f);

    // Write 6 more to wrap across capacity boundary.
    std::vector<float> in2{6.f, 7.f, 8.f, 9.f, 10.f, 11.f};
    EXPECT_EQ(rb.write(in2.data(), in2.size()), size_t(6));
    EXPECT_EQ(rb.availableRead(), size_t(8));
    EXPECT_EQ(rb.availableWrite(), size_t(0));

    std::vector<float> out2(8);
    EXPECT_EQ(rb.read(out2.data(), 8), size_t(8));
    std::vector<float> expected{4.f, 5.f, 6.f, 7.f, 8.f, 9.f, 10.f, 11.f};
    for (size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(out2[i], expected[i]);
    }
}

TEST(RingBuffer, DiscardAndClear) {
    LockFreeRingBuffer<int> rb(16);
    std::vector<int> vals{10, 20, 30, 40, 50};
    rb.write(vals.data(), vals.size());
    EXPECT_EQ(rb.discard(2), size_t(2));
    EXPECT_EQ(rb.availableRead(), size_t(3));

    int out = 0;
    EXPECT_EQ(rb.read(&out, 1), size_t(1));
    EXPECT_EQ(out, 30);

    rb.clear();
    EXPECT_EQ(rb.availableRead(), size_t(0));
}

TEST(RingBuffer, ConcurrentSpscIntegrity) {
    LockFreeRingBuffer<uint32_t> rb(1024);
    constexpr uint32_t kTotal = 100000;
    std::atomic<bool> producerDone{false};

    std::thread producer([&]() {
        uint32_t next = 0;
        while (next < kTotal) {
            uint32_t batch[64];
            size_t count = std::min<size_t>(64, kTotal - next);
            for (size_t i = 0; i < count; ++i) {
                batch[i] = next + static_cast<uint32_t>(i);
            }
            size_t written = rb.write(batch, count);
            next += static_cast<uint32_t>(written);
            if (written == 0) {
                std::this_thread::yield();
            }
        }
        producerDone.store(true);
    });

    uint32_t expected = 0;
    uint32_t out[64];
    while (expected < kTotal) {
        size_t got = rb.read(out, 64);
        for (size_t i = 0; i < got; ++i) {
            EXPECT_EQ(out[i], expected);
            ++expected;
        }
        if (got == 0 && !producerDone.load()) {
            std::this_thread::yield();
        }
    }

    producer.join();
    EXPECT_EQ(expected, kTotal);
}
