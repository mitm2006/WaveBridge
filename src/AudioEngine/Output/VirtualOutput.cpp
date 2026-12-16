#include "Output/VirtualOutput.h"

namespace wavebridge {

bool VirtualOutput::start(const std::wstring& deviceId,
                          uint32_t engineSampleRate,
                          WasapiRenderSink::ErrorCallback onError) {
    return sink_.start(deviceId, engineSampleRate, 1.0f, std::move(onError));
}

void VirtualOutput::stop() {
    sink_.stop();
}

void VirtualOutput::pushAudio(const float* stereoSamples, size_t frameCount) {
    sink_.pushAudio(stereoSamples, frameCount);
}

} // namespace wavebridge
