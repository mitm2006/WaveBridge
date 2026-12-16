#pragma once

#include <cstdint>
#include <fstream>
#include <mutex>
#include <string>

namespace wavebridge {

/**
 * @brief Writes 32-bit IEEE float WAV files (format tag 3) for verification and testing.
 */
class WavWriter {
public:
    WavWriter() = default;
    ~WavWriter();

    WavWriter(const WavWriter&) = delete;
    WavWriter& operator=(const WavWriter&) = delete;

    bool open(const std::wstring& path, uint32_t sampleRate, uint16_t channels);
    bool writeSamples(const float* samples, size_t frameCount);
    void close();

    bool isOpen() const noexcept;
    uint64_t framesWritten() const noexcept { return framesWritten_; }

private:
    void writeHeaderPlaceholder();
    void finalizeHeader();

    mutable std::mutex mutex_;
    std::ofstream file_;
    uint32_t sampleRate_ = 48000;
    uint16_t channels_ = 2;
    uint64_t framesWritten_ = 0;
    uint32_t dataBytes_ = 0;
    bool open_ = false;
};

} // namespace wavebridge
