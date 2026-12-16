#include "Output/MonitorOutput.h"

namespace wavebridge {

bool MonitorOutput::start(const std::wstring& deviceId,
                          uint32_t engineSampleRate,
                          float monitorVolume,
                          WasapiRenderSink::ErrorCallback onError) {
    return sink_.start(deviceId, engineSampleRate, monitorVolume, std::move(onError));
}

void MonitorOutput::stop() {
    sink_.stop();
}

void MonitorOutput::pushAudio(const float* stereoSamples, size_t frameCount) {
    sink_.pushAudio(stereoSamples, frameCount);
}

void MonitorOutput::setVolume(float volume) noexcept {
    sink_.setGain(volume);
}

} // namespace wavebridge
