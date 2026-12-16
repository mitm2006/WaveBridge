#pragma once

#include "Core/ComPtr.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>

namespace wavebridge {

/**
 * @brief Captures audio from a selected physical or virtual Windows capture endpoint (microphone)
 *        using WASAPI shared-mode event-driven capture.
 */
class MicCapture {
public:
    using AudioDataCallback = std::function<void(const float* samples, uint32_t frames, uint32_t sampleRate, uint16_t channels)>;
    using ErrorCallback = std::function<void(const std::string& code, const std::string& message)>;

    explicit MicCapture(std::wstring deviceId = {});
    ~MicCapture();

    MicCapture(const MicCapture&) = delete;
    MicCapture& operator=(const MicCapture&) = delete;

    bool start(AudioDataCallback onData, ErrorCallback onError = nullptr);
    void stop();

    bool isRunning() const noexcept { return running_.load(); }
    const std::wstring& deviceId() const noexcept { return deviceId_; }
    uint32_t sampleRate() const noexcept { return sampleRate_.load(); }
    uint16_t channels() const noexcept { return channels_.load(); }

private:
    void captureThreadMain();

    std::wstring deviceId_;
    AudioDataCallback onData_;
    ErrorCallback onError_;

    UniqueHandle stopEvent_;
    UniqueHandle readyEvent_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> initOk_{false};
    std::atomic<uint32_t> sampleRate_{48000};
    std::atomic<uint16_t> channels_{1};
};

} // namespace wavebridge
