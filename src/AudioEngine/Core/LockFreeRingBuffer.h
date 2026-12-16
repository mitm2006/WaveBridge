#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <new>
#include <type_traits>
#include <vector>

namespace wavebridge {

/**
 * @brief Wait-free Single-Producer Single-Consumer (SPSC) circular buffer.
 *
 * Capacity is rounded up to the next power of two so index wrapping uses a bitmask.
 * Safe for concurrent use by one producer thread and one consumer thread with no locks.
 */
template <typename T>
class LockFreeRingBuffer {
    static_assert(std::is_trivially_copyable_v<T>, "T must be trivially copyable");

public:
    explicit LockFreeRingBuffer(size_t minCapacity = 16384)
        : capacity_(nextPowerOfTwo(std::max<size_t>(minCapacity, 2)))
        , mask_(capacity_ - 1)
        , buffer_(capacity_) {}

    size_t capacity() const noexcept { return capacity_; }

    size_t availableRead() const noexcept {
        const size_t w = writePos_.load(std::memory_order_acquire);
        const size_t r = readPos_.load(std::memory_order_relaxed);
        return w - r;
    }

    size_t availableWrite() const noexcept {
        const size_t w = writePos_.load(std::memory_order_relaxed);
        const size_t r = readPos_.load(std::memory_order_acquire);
        return capacity_ - (w - r);
    }

    /**
     * @brief Producer: writes up to `count` items. Returns number of items actually written.
     */
    size_t write(const T* data, size_t count) noexcept {
        if (count == 0 || data == nullptr) {
            return 0;
        }
        const size_t w = writePos_.load(std::memory_order_relaxed);
        const size_t r = readPos_.load(std::memory_order_acquire);
        const size_t freeSpace = capacity_ - (w - r);
        const size_t toWrite = std::min(count, freeSpace);
        if (toWrite == 0) {
            return 0;
        }

        const size_t startIdx = w & mask_;
        const size_t firstPart = std::min(toWrite, capacity_ - startIdx);
        std::memcpy(&buffer_[startIdx], data, firstPart * sizeof(T));
        const size_t secondPart = toWrite - firstPart;
        if (secondPart > 0) {
            std::memcpy(&buffer_[0], data + firstPart, secondPart * sizeof(T));
        }

        writePos_.store(w + toWrite, std::memory_order_release);
        return toWrite;
    }

    /**
     * @brief Consumer: reads up to `count` items. Returns number of items actually read.
     */
    size_t read(T* outData, size_t count) noexcept {
        if (count == 0 || outData == nullptr) {
            return 0;
        }
        const size_t r = readPos_.load(std::memory_order_relaxed);
        const size_t w = writePos_.load(std::memory_order_acquire);
        const size_t avail = w - r;
        const size_t toRead = std::min(count, avail);
        if (toRead == 0) {
            return 0;
        }

        const size_t startIdx = r & mask_;
        const size_t firstPart = std::min(toRead, capacity_ - startIdx);
        std::memcpy(outData, &buffer_[startIdx], firstPart * sizeof(T));
        const size_t secondPart = toRead - firstPart;
        if (secondPart > 0) {
            std::memcpy(outData + firstPart, &buffer_[0], secondPart * sizeof(T));
        }

        readPos_.store(r + toRead, std::memory_order_release);
        return toRead;
    }

    /**
     * @brief Consumer: discards up to `count` oldest items without copying.
     */
    size_t discard(size_t count) noexcept {
        const size_t r = readPos_.load(std::memory_order_relaxed);
        const size_t w = writePos_.load(std::memory_order_acquire);
        const size_t toDiscard = std::min(count, w - r);
        readPos_.store(r + toDiscard, std::memory_order_release);
        return toDiscard;
    }

    /**
     * @brief Resets indices. Caller must ensure neither producer nor consumer is active.
     */
    void clear() noexcept {
        readPos_.store(0, std::memory_order_relaxed);
        writePos_.store(0, std::memory_order_relaxed);
    }

private:
    static size_t nextPowerOfTwo(size_t v) noexcept {
        size_t p = 1;
        while (p < v) {
            p <<= 1;
        }
        return p;
    }

    const size_t capacity_;
    const size_t mask_;
    std::vector<T> buffer_;

    alignas(64) std::atomic<size_t> writePos_{0};
    alignas(64) std::atomic<size_t> readPos_{0};
};

} // namespace wavebridge
