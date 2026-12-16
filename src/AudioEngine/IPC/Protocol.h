#pragma once

#include "Core/AudioTypes.h"
#include "IPC/Json.h"

#include <string>
#include <vector>

namespace wavebridge {

struct EngineSnapshot {
    EngineState state = EngineState::Stopped;
    std::vector<AppSourceInfo> apps;
    std::vector<AudioDeviceInfo> devices;
    MicSettings mic;
    MixerSettings mixer;
};

namespace protocol {

JsonValue serializeApp(const AppSourceInfo& app);
JsonValue serializeDevice(const AudioDeviceInfo& dev);
JsonValue serializeMeter(const MeterLevels& meter);

std::string makeSnapshotEvent(const EngineSnapshot& snapshot, const std::string& requestId = {});
std::string makeAppsUpdatedEvent(const std::vector<AppSourceInfo>& apps);
std::string makeDevicesUpdatedEvent(const std::vector<AudioDeviceInfo>& devices);
std::string makeMeterFrameEvent(const std::vector<MeterLevels>& meters);
std::string makeEngineStateEvent(EngineState state);
std::string makeErrorEvent(const EngineError& error, const std::string& requestId = {});
std::string makeAckEvent(const std::string& requestId, bool ok = true, const std::string& message = {});

bool parseCommand(const std::string& payload, JsonValue& outMsg, std::string& outType, std::string& outRequestId);

} // namespace protocol

} // namespace wavebridge
