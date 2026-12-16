#pragma once

#include "Capture/AppCapture.h"
#include "Capture/MicCapture.h"
#include "Core/AudioTypes.h"
#include "Discovery/DeviceEnumerator.h"
#include "Discovery/ProcessTree.h"
#include "Discovery/SessionEnumerator.h"
#include "IPC/PipeServer.h"
#include "IPC/Protocol.h"
#include "Mixer/AudioMixer.h"
#include "Output/MonitorOutput.h"
#include "Output/VirtualOutput.h"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace wavebridge {

/**
 * @brief Top-level coordinator owning discovery, captures, mixer, outputs, and IPC.
 */
class EngineController {
public:
    EngineController() = default;
    ~EngineController();

    EngineController(const EngineController&) = delete;
    EngineController& operator=(const EngineController&) = delete;

    bool startIpcServer(const std::wstring& pipeName);
    void stop();

    bool isShutdownRequested() const noexcept { return shutdownRequested_.load(); }
    void waitForShutdown() const;

private:
    struct SelectedAppEntry {
        SourceControls controls;
        std::unique_ptr<AppCapture> capture;
    };

    void handleIpcMessage(const std::string& payload);
    EngineSnapshot buildSnapshotLocked();
    std::vector<AppSourceInfo> annotateAppsLocked(const std::vector<AppSourceInfo>& rawApps) const;

    bool setAppCapture(uint32_t pid, bool enabled, std::string& outError);
    void setAppControls(uint32_t pid, float volume, bool muted);
    void setMicSettings(const MicSettings& settings);
    bool setMixerSettings(const MixerSettings& settings, std::string& outError);

    bool startMixer(std::string& outError);
    void stopMixer();

    void startAppCaptureLocked(uint32_t pid, SelectedAppEntry& entry);
    void stopAppCaptureLocked(uint32_t pid, SelectedAppEntry& entry);
    void startMicCaptureLocked();
    void stopMicCaptureLocked();
    bool startMonitorLocked(std::string& outError);
    void stopMonitorLocked();

    void setStateLocked(EngineState state);
    void emitError(const std::string& code, const std::string& message, bool recoverable = true, const std::string& reqId = {});
    bool validateNoFeedbackLoop(const MixerSettings& mixer, const MicSettings& mic, std::string& outReason) const;

    mutable std::mutex mutex_;
    EngineState state_ = EngineState::Stopped;

    DeviceEnumerator deviceEnumerator_;
    SessionEnumerator sessionEnumerator_;
    ProcessTree processTree_;

    std::vector<AppSourceInfo> cachedApps_;
    std::vector<AudioDeviceInfo> cachedDevices_;

    std::map<uint32_t, SelectedAppEntry> selectedApps_;
    MicSettings micSettings_;
    MixerSettings mixerSettings_;

    std::unique_ptr<MicCapture> micCapture_;
    AudioMixer mixer_;
    VirtualOutput virtualOutput_;
    MonitorOutput monitorOutput_;

    PipeServer pipeServer_;
    UniqueHandle shutdownEvent_;
    std::atomic<bool> shutdownRequested_{false};
    std::atomic<bool> started_{false};
};

} // namespace wavebridge
