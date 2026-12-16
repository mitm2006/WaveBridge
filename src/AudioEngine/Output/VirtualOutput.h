#pragma once

#include "Output/WasapiRenderSink.h"

namespace wavebridge {

/**
 * @brief Outputs the mixed stream to the selected virtual audio cable render endpoint
 *        (e.g., VB-Audio CABLE Input), exposing it as the virtual microphone input.
 */
class VirtualOutput {
public:
    bool start(const std::wstring& deviceId,
               uint32_t engineSampleRate,
               WasapiRenderSink::ErrorCallback onError = nullptr);
    void stop();
    void pushAudio(const float* stereoSamples, size_t frameCount);
    bool isRunning() const noexcept { return sink_.isRunning(); }
    const std::wstring& deviceId() const noexcept { return sink_.deviceId(); }

private:
    WasapiRenderSink sink_;
};

} // namespace wavebridge
