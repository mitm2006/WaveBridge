#pragma once

#include "Core/ComPtr.h"
#include "Core/LockFreeRingBuffer.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>

namespace wavebridge {

/**
 * @brief Shared-mode event-driven WASAPI render sink fed via a wait-free SPSC ring buffer.
 *
 * Used by both VirtualOutput (virtual microphone cable) and MonitorOutput (headphones).
 */
class WasapiRenderSink {
public:
    using ErrorCallback = std::function<void(const std::string& code, const std::string& message)>;

    WasapiRenderSink();
    ~WasapiRenderSink();

    WasapiRenderSink(const WasapiRenderSink&) = delete;
    WasapiRenderSink& operator=(const WasapiRenderSink&) = delete;

    bool start(const std::wstring& deviceId,
               uint32_t engineSampleRate,
               float initialGain = 1.0f,
               ErrorCallback onError = nullptr);
    void stop();

    /**
     * @brief Called by the mixer thread (wait-free) to enqueue stereo float frames.
     */
    void pushAudio(const float* stereoSamples, size_t frameCount);

    void setGain(float gain) noexcept;
    bool isRunning() const noexcept { return running_.load(); }
    const std::wstring& deviceId() const noexcept { return deviceId_; }
    uint32_t deviceSampleRate() const noexcept { return deviceSampleRate_.load(); }

private:
    void renderThreadMain();

    std::wstring deviceId_;
    std::atomic<uint32_t> engineSampleRate_{48000};
    std::atomic<uint32_t> deviceSampleRate_{48000};
    std::atomic<float> gain_{1.0f};
    ErrorCallback onError_;

    LockFreeRingBuffer<float> ringBuffer_;

    UniqueHandle stopEvent_;
    UniqueHandle readyEvent_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> initOk_{false};
};

} // namespace wavebridge
