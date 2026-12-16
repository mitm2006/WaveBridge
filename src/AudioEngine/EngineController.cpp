#include "EngineController.h"
#include "Core/StringUtil.h"

namespace wavebridge {

EngineController::~EngineController() {
    stop();
}

bool EngineController::startIpcServer(const std::wstring& pipeName) {
    if (started_.exchange(true)) {
        return true;
    }

    shutdownEvent_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    shutdownRequested_.store(false);

    deviceEnumerator_.initialize([this]() {
        auto devices = deviceEnumerator_.enumerateAllDevices();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cachedDevices_ = devices;
        }
        pipeServer_.send(protocol::makeDevicesUpdatedEvent(devices));
    });

    {
        std::lock_guard<std::mutex> lock(mutex_);
        cachedDevices_ = deviceEnumerator_.enumerateAllDevices();
        // Auto-select a detected virtual cable (prefer 2ch "CABLE Input") if none configured.
        if (mixerSettings_.virtualOutputDeviceId.empty()) {
            for (const auto& d : cachedDevices_) {
                if (d.flow == AudioDeviceFlow::Render && d.isVirtualCable &&
                    containsIgnoreCase(d.friendlyName, L"CABLE Input")) {
                    mixerSettings_.virtualOutputDeviceId = d.id;
                    break;
                }
            }
            if (mixerSettings_.virtualOutputDeviceId.empty()) {
                for (const auto& d : cachedDevices_) {
                    if (d.flow == AudioDeviceFlow::Render && d.isVirtualCable) {
                        mixerSettings_.virtualOutputDeviceId = d.id;
                        break;
                    }
                }
            }
        }
    }

    sessionEnumerator_.start([this](const std::vector<AppSourceInfo>& apps) {
        std::vector<AppSourceInfo> annotated;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cachedApps_ = apps;
            processTree_.captureLiveSnapshot();
            annotated = annotateAppsLocked(cachedApps_);
        }
        pipeServer_.send(protocol::makeAppsUpdatedEvent(annotated));
    });

    return pipeServer_.start(
        pipeName,
        [this](const std::string& payload) { handleIpcMessage(payload); },
        nullptr);
}

void EngineController::stop() {
    if (!started_.exchange(false)) {
        return;
    }
    stopMixer();
    sessionEnumerator_.stop();
    deviceEnumerator_.shutdown();
    pipeServer_.stop();
    if (shutdownEvent_) {
        SetEvent(shutdownEvent_.get());
    }
    shutdownEvent_.reset();
}

void EngineController::waitForShutdown() const {
    if (shutdownEvent_) {
        WaitForSingleObject(shutdownEvent_.get(), INFINITE);
    }
}

void EngineController::handleIpcMessage(const std::string& payload) {
    JsonValue msg;
    std::string type;
    std::string reqId;
    if (!protocol::parseCommand(payload, msg, type, reqId)) {
        emitError("INVALID_COMMAND", "Malformed IPC JSON payload", true);
        return;
    }

    if (type == "get_snapshot") {
        std::lock_guard<std::mutex> lock(mutex_);
        cachedApps_ = SessionEnumerator::enumerateOnce(&processTree_);
        cachedDevices_ = deviceEnumerator_.enumerateAllDevices();
        auto snap = buildSnapshotLocked();
        pipeServer_.send(protocol::makeSnapshotEvent(snap, reqId));
        return;
    }

    if (type == "set_app_capture") {
        const uint32_t pid = msg.get("pid").asUInt32(0);
        const bool enabled = msg.get("enabled").asBool(false);
        std::string err;
        if (!setAppCapture(pid, enabled, err)) {
            emitError("APP_CAPTURE_REJECTED", err, true, reqId);
            return;
        }
        pipeServer_.send(protocol::makeAckEvent(reqId, true));
        return;
    }

    if (type == "set_app_controls") {
        const uint32_t pid = msg.get("pid").asUInt32(0);
        const float volume = msg.get("volume").asFloat(1.0f);
        const bool muted = msg.get("muted").asBool(false);
        setAppControls(pid, volume, muted);
        pipeServer_.send(protocol::makeAckEvent(reqId, true));
        return;
    }

    if (type == "set_mic_settings") {
        MicSettings mic;
        mic.deviceId = utf8ToWide(msg.get("deviceId").asString());
        mic.gain = msg.get("gain").asFloat(1.0f);
        mic.muted = msg.get("muted").asBool(false);
        mic.enabled = msg.get("enabled").asBool(false);
        setMicSettings(mic);
        pipeServer_.send(protocol::makeAckEvent(reqId, true));
        return;
    }

    if (type == "set_mixer_settings") {
        MixerSettings mixer;
        mixer.masterVolume = msg.get("masterVolume").asFloat(1.0f);
        mixer.masterMute = msg.get("masterMute").asBool(false);
        mixer.sampleRate = msg.get("sampleRate").asUInt32(48000);
        mixer.virtualOutputDeviceId = utf8ToWide(msg.get("virtualOutputDeviceId").asString());
        mixer.monitoringEnabled = msg.get("monitoringEnabled").asBool(false);
        mixer.monitorDeviceId = utf8ToWide(msg.get("monitorDeviceId").asString());
        mixer.monitorVolume = msg.get("monitorVolume").asFloat(1.0f);

        std::string err;
        if (!setMixerSettings(mixer, err)) {
            emitError("MIXER_SETTINGS_INVALID", err, true, reqId);
            return;
        }
        pipeServer_.send(protocol::makeAckEvent(reqId, true));
        return;
    }

    if (type == "start_mixer") {
        std::string err;
        if (!startMixer(err)) {
            emitError("MIXER_START_FAILED", err, true, reqId);
            return;
        }
        pipeServer_.send(protocol::makeAckEvent(reqId, true));
        return;
    }

    if (type == "stop_mixer") {
        stopMixer();
        pipeServer_.send(protocol::makeAckEvent(reqId, true));
        return;
    }

    if (type == "shutdown") {
        pipeServer_.send(protocol::makeAckEvent(reqId, true));
        shutdownRequested_.store(true);
        if (shutdownEvent_) {
            SetEvent(shutdownEvent_.get());
        }
        return;
    }

    emitError("UNKNOWN_COMMAND", "Unknown IPC command: " + type, true, reqId);
}

EngineSnapshot EngineController::buildSnapshotLocked() {
    EngineSnapshot snap;
    snap.state = state_;
    snap.apps = annotateAppsLocked(cachedApps_);
    snap.devices = cachedDevices_;
    snap.mic = micSettings_;
    snap.mixer = mixerSettings_;
    return snap;
}

std::vector<AppSourceInfo> EngineController::annotateAppsLocked(const std::vector<AppSourceInfo>& rawApps) const {
    std::unordered_set<uint32_t> selectedPids;
    for (const auto& [pid, entry] : selectedApps_) {
        (void)entry;
        selectedPids.insert(pid);
    }

    std::vector<AppSourceInfo> out = rawApps;
    for (auto& app : out) {
        auto it = selectedApps_.find(app.processId);
        app.selected = (it != selectedApps_.end());
        app.isCapturing = (it != selectedApps_.end()) && it->second.capture && it->second.capture->isRunning();
        app.blockedByAncestor = !app.selected && processTree_.wouldOverlapSelection(app.processId, selectedPids);
    }
    return out;
}

bool EngineController::setAppCapture(uint32_t pid, bool enabled, std::string& outError) {
    if (pid == 0) {
        outError = "Invalid process ID 0";
        return false;
    }

    std::vector<AppSourceInfo> annotated;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        processTree_.captureLiveSnapshot();

        if (enabled) {
            std::unordered_set<uint32_t> selectedPids;
            for (const auto& [selPid, entry] : selectedApps_) {
                (void)entry;
                selectedPids.insert(selPid);
            }
            if (processTree_.wouldOverlapSelection(pid, selectedPids)) {
                outError = "Cannot capture overlapping parent/child processes simultaneously";
                return false;
            }

            auto& entry = selectedApps_[pid];
            if (state_ == EngineState::Running && (!entry.capture || !entry.capture->isRunning())) {
                startAppCaptureLocked(pid, entry);
            }
        } else {
            auto it = selectedApps_.find(pid);
            if (it != selectedApps_.end()) {
                stopAppCaptureLocked(pid, it->second);
                selectedApps_.erase(it);
            }
        }
        annotated = annotateAppsLocked(cachedApps_);
    }

    pipeServer_.send(protocol::makeAppsUpdatedEvent(annotated));
    return true;
}

void EngineController::setAppControls(uint32_t pid, float volume, bool muted) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto& entry = selectedApps_[pid];
    entry.controls.volume = volume;
    entry.controls.muted = muted;
    mixer_.setSourceControls(pid, volume, muted);
}

void EngineController::setMicSettings(const MicSettings& settings) {
    std::lock_guard<std::mutex> lock(mutex_);
    const bool deviceChanged = (settings.deviceId != micSettings_.deviceId);
    const bool enableChanged = (settings.enabled != micSettings_.enabled);
    micSettings_ = settings;

    mixer_.setSourceControls(kMicMeterId, micSettings_.gain, micSettings_.muted);

    if (state_ == EngineState::Running) {
        if (!micSettings_.enabled) {
            stopMicCaptureLocked();
        } else if (deviceChanged || enableChanged || !micCapture_ || !micCapture_->isRunning()) {
            stopMicCaptureLocked();
            startMicCaptureLocked();
        }
    }
}

bool EngineController::setMixerSettings(const MixerSettings& settings, std::string& outError) {
    MixerSettings next = settings;
    if (!isSupportedSampleRate(next.sampleRate)) {
        outError = "Unsupported sample rate (must be 44100, 48000, or 96000)";
        return false;
    }

    bool needRestart = false;
    bool needMonitorToggle = false;
    bool monitorDeviceChanged = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!validateNoFeedbackLoop(next, micSettings_, outError)) {
            return false;
        }
        needRestart = (state_ == EngineState::Running) &&
                      (next.sampleRate != mixerSettings_.sampleRate ||
                       next.virtualOutputDeviceId != mixerSettings_.virtualOutputDeviceId);
        needMonitorToggle = (state_ == EngineState::Running) &&
                            (next.monitoringEnabled != mixerSettings_.monitoringEnabled);
        monitorDeviceChanged = (state_ == EngineState::Running) &&
                               (next.monitorDeviceId != mixerSettings_.monitorDeviceId);

        mixerSettings_ = next;
        mixer_.setMasterControls(mixerSettings_.masterVolume, mixerSettings_.masterMute);
        monitorOutput_.setVolume(mixerSettings_.monitorVolume);

        if (!needRestart && (needMonitorToggle || monitorDeviceChanged)) {
            stopMonitorLocked();
            if (mixerSettings_.monitoringEnabled) {
                std::string monErr;
                if (!startMonitorLocked(monErr)) {
                    emitError("MONITOR_START_FAILED", monErr, true);
                }
            }
        }
    }

    if (needRestart) {
        stopMixer();
        return startMixer(outError);
    }
    return true;
}

bool EngineController::startMixer(std::string& outError) {
    std::vector<AppSourceInfo> annotated;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_ == EngineState::Running) {
            return true;
        }
        if (!validateNoFeedbackLoop(mixerSettings_, micSettings_, outError)) {
            return false;
        }

        setStateLocked(EngineState::Starting);
        mixer_.clearSources();

        const uint32_t rate = mixerSettings_.sampleRate;
        if (!virtualOutput_.start(mixerSettings_.virtualOutputDeviceId, rate,
                                  [this](const std::string& code, const std::string& msg) {
                                      emitError(code, msg, true);
                                  })) {
            setStateLocked(EngineState::Error);
            outError = "Failed to open Virtual Output device";
            return false;
        }

        if (mixerSettings_.monitoringEnabled) {
            std::string monErr;
            if (!startMonitorLocked(monErr)) {
                emitError("MONITOR_START_FAILED", monErr, true);
            }
        }

        mixer_.setMasterControls(mixerSettings_.masterVolume, mixerSettings_.masterMute);

        for (auto& [pid, entry] : selectedApps_) {
            startAppCaptureLocked(pid, entry);
        }
        if (micSettings_.enabled) {
            startMicCaptureLocked();
        }

        const bool mixOk = mixer_.start(
            rate,
            [this](const float* stereo, size_t frames, uint32_t) {
                virtualOutput_.pushAudio(stereo, frames);
                if (monitorOutput_.isRunning()) {
                    monitorOutput_.pushAudio(stereo, frames);
                }
            },
            [this](const std::vector<MeterLevels>& meters) {
                pipeServer_.send(protocol::makeMeterFrameEvent(meters));
            });

        if (!mixOk) {
            stopMixer();
            setStateLocked(EngineState::Error);
            outError = "Failed to start audio mixer thread";
            return false;
        }

        setStateLocked(EngineState::Running);
        annotated = annotateAppsLocked(cachedApps_);
    }

    pipeServer_.send(protocol::makeAppsUpdatedEvent(annotated));
    return true;
}

void EngineController::stopMixer() {
    std::vector<AppSourceInfo> annotated;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        mixer_.stop();
        for (auto& [pid, entry] : selectedApps_) {
            stopAppCaptureLocked(pid, entry);
        }
        stopMicCaptureLocked();
        stopMonitorLocked();
        virtualOutput_.stop();
        mixer_.clearSources();
        setStateLocked(EngineState::Stopped);
        annotated = annotateAppsLocked(cachedApps_);
    }
    pipeServer_.send(protocol::makeAppsUpdatedEvent(annotated));
}

void EngineController::startAppCaptureLocked(uint32_t pid, SelectedAppEntry& entry) {
    const uint32_t rate = mixerSettings_.sampleRate;
    auto mixSrc = mixer_.addOrGetSource(pid, rate);
    mixSrc->setControls(entry.controls.volume, entry.controls.muted);

    entry.capture = std::make_unique<AppCapture>(pid, rate, 2);
    const bool ok = entry.capture->start(
        [mixSrc](const float* samples, uint32_t frames, uint32_t sr, uint16_t ch) {
            mixSrc->pushAudio(samples, frames, sr, ch);
        },
        [this](uint32_t failedPid, const std::string& msg) {
            emitError("APP_CAPTURE_ERROR", "PID " + std::to_string(failedPid) + ": " + msg, true);
        });

    if (!ok) {
        entry.capture.reset();
        mixer_.removeSource(pid);
    }
}

void EngineController::stopAppCaptureLocked(uint32_t pid, SelectedAppEntry& entry) {
    if (entry.capture) {
        entry.capture->stop();
        entry.capture.reset();
    }
    mixer_.removeSource(pid);
}

void EngineController::startMicCaptureLocked() {
    auto mixSrc = mixer_.addOrGetSource(kMicMeterId, mixerSettings_.sampleRate);
    mixSrc->setControls(micSettings_.gain, micSettings_.muted);

    micCapture_ = std::make_unique<MicCapture>(micSettings_.deviceId);
    const bool ok = micCapture_->start(
        [mixSrc](const float* samples, uint32_t frames, uint32_t sr, uint16_t ch) {
            mixSrc->pushAudio(samples, frames, sr, ch);
        },
        [this](const std::string& code, const std::string& msg) {
            emitError(code, msg, true);
        });

    if (!ok) {
        micCapture_.reset();
        mixer_.removeSource(kMicMeterId);
    }
}

void EngineController::stopMicCaptureLocked() {
    if (micCapture_) {
        micCapture_->stop();
        micCapture_.reset();
    }
    mixer_.removeSource(kMicMeterId);
}

bool EngineController::startMonitorLocked(std::string& outError) {
    if (!monitorOutput_.start(mixerSettings_.monitorDeviceId, mixerSettings_.sampleRate,
                              mixerSettings_.monitorVolume,
                              [this](const std::string& code, const std::string& msg) {
                                  emitError(code, msg, true);
                              })) {
        outError = "Failed to open monitoring output device";
        return false;
    }
    return true;
}

void EngineController::stopMonitorLocked() {
    monitorOutput_.stop();
}

void EngineController::setStateLocked(EngineState state) {
    if (state_ != state) {
        state_ = state;
        pipeServer_.send(protocol::makeEngineStateEvent(state));
    }
}

void EngineController::emitError(const std::string& code,
                                 const std::string& message,
                                 bool recoverable,
                                 const std::string& reqId) {
    pipeServer_.send(protocol::makeErrorEvent({code, message, recoverable}, reqId));
}

bool EngineController::validateNoFeedbackLoop(const MixerSettings& mixer,
                                              const MicSettings& mic,
                                              std::string& outReason) const {
    if (mixer.monitoringEnabled &&
        !mixer.virtualOutputDeviceId.empty() &&
        !mixer.monitorDeviceId.empty() &&
        equalsIgnoreCase(mixer.monitorDeviceId, mixer.virtualOutputDeviceId)) {
        outReason = "Monitor device cannot be the same as the Virtual Output device";
        return false;
    }
    if (mixer.monitoringEnabled &&
        mic.enabled &&
        !mic.deviceId.empty() &&
        !mixer.monitorDeviceId.empty() &&
        equalsIgnoreCase(mic.deviceId, mixer.monitorDeviceId)) {
        outReason = "Monitor device cannot match the selected Microphone device";
        return false;
    }
    return true;
}

} // namespace wavebridge
