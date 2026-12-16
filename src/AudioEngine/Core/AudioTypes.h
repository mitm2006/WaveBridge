#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace wavebridge {

enum class EngineState {
    Stopped,
    Starting,
    Running,
    Error
};

inline const char* toString(EngineState state) noexcept {
    switch (state) {
        case EngineState::Stopped:  return "Stopped";
        case EngineState::Starting: return "Starting";
        case EngineState::Running:  return "Running";
        case EngineState::Error:    return "Error";
    }
    return "Stopped";
}

enum class AudioDeviceFlow {
    Render,
    Capture
};

struct AudioDeviceInfo {
    std::wstring id;
    std::wstring friendlyName;
    AudioDeviceFlow flow = AudioDeviceFlow::Render;
    bool isDefault = false;
    bool isVirtualCable = false;
};

struct AppSourceInfo {
    uint32_t processId = 0;
    uint32_t parentProcessId = 0;
    std::wstring appName;       // e.g. L"chrome.exe"
    std::wstring displayName;   // e.g. L"Google Chrome"
    std::wstring executablePath;
    bool isPlaying = false;     // true if any audio session is active
    bool selected = false;      // enabled for capture
    bool isCapturing = false;   // active capture stream running
    bool blockedByAncestor = false; // true if an ancestor PID is selected
};

struct SourceControls {
    float volume = 1.0f;        // linear gain (0.0 - 2.0)
    bool muted = false;
};

struct MicSettings {
    std::wstring deviceId;
    float gain = 1.0f;          // linear gain (0.0 - 2.0)
    bool muted = false;
    bool enabled = false;
};

struct MixerSettings {
    float masterVolume = 1.0f;  // linear gain (0.0 - 2.0)
    bool masterMute = false;
    uint32_t sampleRate = 48000; // 44100, 48000, 96000
    std::wstring virtualOutputDeviceId;
    bool monitoringEnabled = false;
    std::wstring monitorDeviceId;
    float monitorVolume = 1.0f;
};

struct MeterLevels {
    uint32_t sourceId = 0;      // PID for app, 0xFFFFFFFF for mic, 0xFFFFFFFE for master
    float rmsL = 0.0f;
    float rmsR = 0.0f;
    float peakL = 0.0f;
    float peakR = 0.0f;
    bool clipped = false;
};

constexpr uint32_t kMicMeterId = 0xFFFFFFFFu;
constexpr uint32_t kMasterMeterId = 0xFFFFFFFEu;

struct EngineError {
    std::string code;
    std::string message;
    bool recoverable = true;
};

inline bool isSupportedSampleRate(uint32_t sampleRate) noexcept {
    return sampleRate == 44100 || sampleRate == 48000 || sampleRate == 96000;
}

} // namespace wavebridge
