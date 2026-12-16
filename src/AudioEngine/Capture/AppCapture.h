#pragma once

#include "Core/ComPtr.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>

namespace wavebridge {

/**
 * @brief Captures audio rendered by a specific Windows process (and its child tree)
 *        using WASAPI AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK.
 */
class AppCapture {
public:
    using AudioDataCallback = std::function<void(const float* samples, uint32_t frames, uint32_t sampleRate, uint16_t channels)>;
    using ErrorCallback = std::function<void(uint32_t pid, const std::string& message)>;

    AppCapture(uint32_t processId, uint32_t sampleRate = 48000, uint16_t channels = 2);
    ~AppCapture();

    AppCapture(const AppCapture&) = delete;
    AppCapture& operator=(const AppCapture&) = delete;

    bool start(AudioDataCallback onData, ErrorCallback onError = nullptr);
    void stop();

    bool isRunning() const noexcept { return running_.load(); }
    uint32_t processId() const noexcept { return processId_; }
    uint32_t sampleRate() const noexcept { return sampleRate_; }
    uint16_t channels() const noexcept { return channels_; }

private:
    void captureThreadMain();

    const uint32_t processId_;
    const uint32_t sampleRate_;
    const uint16_t channels_;

    AudioDataCallback onData_;
    ErrorCallback onError_;

    UniqueHandle stopEvent_;
    UniqueHandle readyEvent_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> initOk_{false};
};

} // namespace wavebridge
