#include "TestHarness.h"
#include "Core/ComPtr.h"
#include "EngineController.h"
#include "IPC/Json.h"
#include "IPC/Protocol.h"

#include <windows.h>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>

using namespace wavebridge;

namespace {

bool writeFrame(HANDLE pipe, const std::string& payload) {
    uint32_t len = static_cast<uint32_t>(payload.size());
    DWORD written = 0;
    if (!WriteFile(pipe, &len, sizeof(len), &written, nullptr) || written != sizeof(len)) {
        return false;
    }
    if (!WriteFile(pipe, payload.data(), len, &written, nullptr) || written != len) {
        return false;
    }
    return true;
}

bool readFrame(HANDLE pipe, std::string& outPayload) {
    uint32_t len = 0;
    DWORD read = 0;
    if (!ReadFile(pipe, &len, sizeof(len), &read, nullptr) || read != sizeof(len)) {
        return false;
    }
    if (len == 0 || len > 4 * 1024 * 1024) {
        return false;
    }
    outPayload.resize(len);
    DWORD total = 0;
    while (total < len) {
        DWORD chunk = 0;
        if (!ReadFile(pipe, outPayload.data() + total, len - total, &chunk, nullptr) || chunk == 0) {
            return false;
        }
        total += chunk;
    }
    return true;
}

} // namespace

TEST(PipeIpc, EngineControllerSnapshotSettingsAndShutdown) {
    CoInitGuard coInit(COINIT_MULTITHREADED);

    const std::wstring pipeName = L"WaveBridge_UnitIpc_" + std::to_wstring(GetCurrentProcessId());
    const std::wstring fullPipe = L"\\\\.\\pipe\\" + pipeName;

    EngineController controller;
    EXPECT_TRUE(controller.startIpcServer(pipeName));

    UniqueHandle client;
    for (int attempt = 0; attempt < 25; ++attempt) {
        HANDLE h = CreateFileW(fullPipe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            client.reset(h);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
    EXPECT_TRUE(static_cast<bool>(client));

    // Request snapshot
    JsonValue snapReq = JsonValue::object();
    snapReq["type"] = "get_snapshot";
    snapReq["requestId"] = "r1";
    EXPECT_TRUE(writeFrame(client.get(), snapReq.dump()));

    std::string reply;
    JsonValue parsed;
    std::string type;
    std::string reqId;
    bool gotSnapshot = false;
    for (int i = 0; i < 5; ++i) {
        EXPECT_TRUE(readFrame(client.get(), reply));
        EXPECT_TRUE(protocol::parseCommand(reply, parsed, type, reqId));
        if (type == "snapshot") {
            gotSnapshot = true;
            break;
        }
    }
    EXPECT_TRUE(gotSnapshot);
    EXPECT_EQ(reqId, std::string("r1"));
    EXPECT_EQ(parsed.get("state").asString(), std::string("Stopped"));
    EXPECT_TRUE(parsed.get("devices").isArray());

    // Update mixer sample rate to 44100 and verify ack
    JsonValue setReq = JsonValue::object();
    setReq["type"] = "set_mixer_settings";
    setReq["requestId"] = "r2";
    setReq["masterVolume"] = 0.75;
    setReq["masterMute"] = false;
    setReq["sampleRate"] = 44100;
    setReq["virtualOutputDeviceId"] = "";
    setReq["monitoringEnabled"] = false;
    setReq["monitorDeviceId"] = "";
    setReq["monitorVolume"] = 1.0;
    EXPECT_TRUE(writeFrame(client.get(), setReq.dump()));

    bool gotAck = false;
    for (int i = 0; i < 5; ++i) {
        EXPECT_TRUE(readFrame(client.get(), reply));
        EXPECT_TRUE(protocol::parseCommand(reply, parsed, type, reqId));
        if (type == "ack" && reqId == "r2") {
            gotAck = true;
            break;
        }
    }
    EXPECT_TRUE(gotAck);
    EXPECT_TRUE(parsed.get("ok").asBool());

    // Shutdown cleanly
    JsonValue shutReq = JsonValue::object();
    shutReq["type"] = "shutdown";
    shutReq["requestId"] = "r3";
    EXPECT_TRUE(writeFrame(client.get(), shutReq.dump()));

    controller.waitForShutdown();
    EXPECT_TRUE(controller.isShutdownRequested());
    client.reset();
    controller.stop();
}
