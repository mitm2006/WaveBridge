#include "IPC/Protocol.h"
#include "Core/StringUtil.h"

namespace wavebridge {
namespace protocol {

JsonValue serializeApp(const AppSourceInfo& app) {
    JsonValue obj = JsonValue::object();
    obj["pid"] = app.processId;
    obj["parentPid"] = app.parentProcessId;
    obj["appName"] = wideToUtf8(app.appName);
    obj["displayName"] = wideToUtf8(app.displayName);
    obj["exePath"] = wideToUtf8(app.executablePath);
    obj["isPlaying"] = app.isPlaying;
    obj["selected"] = app.selected;
    obj["isCapturing"] = app.isCapturing;
    obj["blockedByAncestor"] = app.blockedByAncestor;
    return obj;
}

JsonValue serializeDevice(const AudioDeviceInfo& dev) {
    JsonValue obj = JsonValue::object();
    obj["id"] = wideToUtf8(dev.id);
    obj["friendlyName"] = wideToUtf8(dev.friendlyName);
    obj["flow"] = (dev.flow == AudioDeviceFlow::Render) ? "render" : "capture";
    obj["isDefault"] = dev.isDefault;
    obj["isVirtualCable"] = dev.isVirtualCable;
    return obj;
}

JsonValue serializeMeter(const MeterLevels& meter) {
    JsonValue obj = JsonValue::object();
    obj["sourceId"] = meter.sourceId;
    obj["rmsL"] = static_cast<double>(meter.rmsL);
    obj["rmsR"] = static_cast<double>(meter.rmsR);
    obj["peakL"] = static_cast<double>(meter.peakL);
    obj["peakR"] = static_cast<double>(meter.peakR);
    obj["clipped"] = meter.clipped;
    return obj;
}

std::string makeSnapshotEvent(const EngineSnapshot& snapshot, const std::string& requestId) {
    JsonValue msg = JsonValue::object();
    msg["type"] = "snapshot";
    if (!requestId.empty()) {
        msg["requestId"] = requestId;
    }
    msg["state"] = toString(snapshot.state);

    JsonValue apps = JsonValue::array();
    for (const auto& a : snapshot.apps) {
        apps.pushBack(serializeApp(a));
    }
    msg["apps"] = std::move(apps);

    JsonValue devices = JsonValue::array();
    for (const auto& d : snapshot.devices) {
        devices.pushBack(serializeDevice(d));
    }
    msg["devices"] = std::move(devices);

    JsonValue mic = JsonValue::object();
    mic["deviceId"] = wideToUtf8(snapshot.mic.deviceId);
    mic["gain"] = static_cast<double>(snapshot.mic.gain);
    mic["muted"] = snapshot.mic.muted;
    mic["enabled"] = snapshot.mic.enabled;
    msg["mic"] = std::move(mic);

    JsonValue mixer = JsonValue::object();
    mixer["masterVolume"] = static_cast<double>(snapshot.mixer.masterVolume);
    mixer["masterMute"] = snapshot.mixer.masterMute;
    mixer["sampleRate"] = snapshot.mixer.sampleRate;
    mixer["virtualOutputDeviceId"] = wideToUtf8(snapshot.mixer.virtualOutputDeviceId);
    mixer["monitoringEnabled"] = snapshot.mixer.monitoringEnabled;
    mixer["monitorDeviceId"] = wideToUtf8(snapshot.mixer.monitorDeviceId);
    mixer["monitorVolume"] = static_cast<double>(snapshot.mixer.monitorVolume);
    msg["mixer"] = std::move(mixer);

    return msg.dump();
}

std::string makeAppsUpdatedEvent(const std::vector<AppSourceInfo>& apps) {
    JsonValue msg = JsonValue::object();
    msg["type"] = "apps_updated";
    JsonValue arr = JsonValue::array();
    for (const auto& a : apps) {
        arr.pushBack(serializeApp(a));
    }
    msg["apps"] = std::move(arr);
    return msg.dump();
}

std::string makeDevicesUpdatedEvent(const std::vector<AudioDeviceInfo>& devices) {
    JsonValue msg = JsonValue::object();
    msg["type"] = "devices_updated";
    JsonValue arr = JsonValue::array();
    for (const auto& d : devices) {
        arr.pushBack(serializeDevice(d));
    }
    msg["devices"] = std::move(arr);
    return msg.dump();
}

std::string makeMeterFrameEvent(const std::vector<MeterLevels>& meters) {
    JsonValue msg = JsonValue::object();
    msg["type"] = "meter_frame";
    JsonValue arr = JsonValue::array();
    for (const auto& m : meters) {
        arr.pushBack(serializeMeter(m));
    }
    msg["meters"] = std::move(arr);
    return msg.dump();
}

std::string makeEngineStateEvent(EngineState state) {
    JsonValue msg = JsonValue::object();
    msg["type"] = "engine_state";
    msg["state"] = toString(state);
    return msg.dump();
}

std::string makeErrorEvent(const EngineError& error, const std::string& requestId) {
    JsonValue msg = JsonValue::object();
    msg["type"] = "error";
    if (!requestId.empty()) {
        msg["requestId"] = requestId;
    }
    msg["code"] = error.code;
    msg["message"] = error.message;
    msg["recoverable"] = error.recoverable;
    return msg.dump();
}

std::string makeAckEvent(const std::string& requestId, bool ok, const std::string& message) {
    JsonValue msg = JsonValue::object();
    msg["type"] = "ack";
    if (!requestId.empty()) {
        msg["requestId"] = requestId;
    }
    msg["ok"] = ok;
    if (!message.empty()) {
        msg["message"] = message;
    }
    return msg.dump();
}

bool parseCommand(const std::string& payload, JsonValue& outMsg, std::string& outType, std::string& outRequestId) {
    if (!JsonValue::parse(payload, outMsg) || !outMsg.isObject()) {
        return false;
    }
    outType = outMsg.get("type").asString();
    outRequestId = outMsg.get("requestId").asString();
    return !outType.empty();
}

} // namespace protocol
} // namespace wavebridge
