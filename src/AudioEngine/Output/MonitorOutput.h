#pragma once

#include "Output/WasapiRenderSink.h"

namespace wavebridge {

/**
 * @brief Outputs a parallel copy of the mixed stream to a physical output device
 *        (headphones/speakers) for optional real-time monitoring.
 */
class MonitorOutput {
public:
    bool start(const std::wstring& deviceId,
               uint32_t engineSampleRate,
               float monitorVolume = 1.0f,
               WasapiRenderSink::ErrorCallback onError = nullptr);
    void stop();
    void pushAudio(const float* stereoSamples, size_t frameCount);
    void setVolume(float volume) noexcept;
    bool isRunning() const noexcept { return sink_.isRunning(); }
    const std::wstring& deviceId() const noexcept { return sink_.deviceId(); }

private:
    WasapiRenderSink sink_;
};

} // namespace wavebridge
