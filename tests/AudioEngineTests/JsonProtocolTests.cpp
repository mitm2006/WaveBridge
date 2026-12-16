#include "TestHarness.h"
#include "IPC/Json.h"
#include "IPC/Protocol.h"

using namespace wavebridge;

TEST(Json, ParseAndDumpRoundTripWithEscaping) {
    JsonValue obj = JsonValue::object();
    obj["name"] = "Chrome \"Main\"\nLine2";
    obj["pid"] = 1234;
    obj["gain"] = 0.75;
    obj["muted"] = false;
    JsonValue arr = JsonValue::array();
    arr.pushBack(1);
    arr.pushBack("two");
    obj["items"] = std::move(arr);

    std::string dumped = obj.dump();
    JsonValue parsed;
    EXPECT_TRUE(JsonValue::parse(dumped, parsed));
    EXPECT_TRUE(parsed.isObject());
    EXPECT_EQ(parsed.get("name").asString(), std::string("Chrome \"Main\"\nLine2"));
    EXPECT_EQ(parsed.get("pid").asUInt32(), uint32_t(1234));
    EXPECT_NEAR(parsed.get("gain").asDouble(), 0.75, 1e-6);
    EXPECT_FALSE(parsed.get("muted").asBool(true));
    EXPECT_EQ(parsed.get("items").asArray().size(), size_t(2));
}

TEST(Protocol, SnapshotAndCommandRoundTrip) {
    EngineSnapshot snap;
    snap.state = EngineState::Running;
    snap.apps.push_back({100, 1, L"chrome.exe", L"Chrome", L"C:\\chrome.exe", true, true, true, false});
    snap.devices.push_back({L"{dev1}", L"CABLE Input (VB-Audio)", AudioDeviceFlow::Render, false, true});
    snap.mixer.sampleRate = 48000;
    snap.mixer.masterVolume = 0.9f;

    std::string json = protocol::makeSnapshotEvent(snap, "req-1");
    JsonValue parsed;
    std::string type;
    std::string reqId;
    EXPECT_TRUE(protocol::parseCommand(json, parsed, type, reqId));
    EXPECT_EQ(type, std::string("snapshot"));
    EXPECT_EQ(reqId, std::string("req-1"));
    EXPECT_EQ(parsed.get("state").asString(), std::string("Running"));
    EXPECT_EQ(parsed.get("apps").asArray().size(), size_t(1));
    EXPECT_EQ(parsed.get("devices").asArray().size(), size_t(1));
}
