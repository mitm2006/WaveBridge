#include "Capture/AppCapture.h"
#include "Capture/MicCapture.h"
#include "Core/AudioTypes.h"
#include "Core/ComPtr.h"
#include "Core/StringUtil.h"
#include "Core/WavWriter.h"
#include "Discovery/DeviceEnumerator.h"
#include "Discovery/SessionEnumerator.h"
#include "EngineController.h"
#include "Mixer/AudioMixer.h"
#include "Output/MonitorOutput.h"
#include "Output/VirtualOutput.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace wavebridge;

std::wstring toWideArg(const char* arg) {
    return utf8ToWide(arg ? arg : "");
}

std::vector<uint32_t> parsePidList(const std::string& csv) {
    std::vector<uint32_t> pids;
    std::stringstream ss(csv);
    std::string item;
    while (std::getline(ss, item, ',')) {
        if (!item.empty()) {
            pids.push_back(static_cast<uint32_t>(std::strtoul(item.c_str(), nullptr, 10)));
        }
    }
    return pids;
}

int runListSessions() {
    CoInitGuard coInit(COINIT_MULTITHREADED);
    auto apps = SessionEnumerator::enumerateOnce();
    std::cout << "Discovered audio sessions (" << apps.size() << "):\n";
    for (const auto& app : apps) {
        std::cout << "  PID=" << app.processId
                  << " Parent=" << app.parentProcessId
                  << " State=" << (app.isPlaying ? "PLAYING" : "INACTIVE")
                  << " Name=\"" << wideToUtf8(app.appName) << "\""
                  << " Display=\"" << wideToUtf8(app.displayName) << "\"\n";
    }
    return 0;
}

int runWatchSessions() {
    CoInitGuard coInit(COINIT_MULTITHREADED);
    SessionEnumerator watcher;
    watcher.start([](const std::vector<AppSourceInfo>& apps) {
        std::cout << "[Sessions Updated] count=" << apps.size() << "\n";
        for (const auto& app : apps) {
            std::cout << "  PID=" << app.processId
                      << " [" << (app.isPlaying ? "PLAYING" : "IDLE") << "] "
                      << wideToUtf8(app.appName) << "\n";
        }
    });
    std::cout << "Watching audio sessions. Press Enter to stop...\n";
    std::cin.get();
    watcher.stop();
    return 0;
}

int runListDevices() {
    CoInitGuard coInit(COINIT_MULTITHREADED);
    DeviceEnumerator devEnum;
    devEnum.initialize();
    auto devices = devEnum.enumerateAllDevices();
    std::cout << "Audio devices (" << devices.size() << "):\n";
    for (const auto& d : devices) {
        std::cout << "  [" << (d.flow == AudioDeviceFlow::Render ? "RENDER" : "CAPTURE") << "]"
                  << (d.isDefault ? " [DEFAULT]" : "")
                  << (d.isVirtualCable ? " [VIRTUAL]" : "")
                  << " Name=\"" << wideToUtf8(d.friendlyName) << "\""
                  << " ID=\"" << wideToUtf8(d.id) << "\"\n";
    }
    return 0;
}

int runCapturePid(uint32_t pid, const std::wstring& outPath, int seconds) {
    CoInitGuard coInit(COINIT_MULTITHREADED);
    WavWriter wav;
    if (!wav.open(outPath, 48000, 2)) {
        std::cerr << "Failed to open output WAV file\n";
        return 1;
    }

    AppCapture cap(pid, 48000, 2);
    if (!cap.start(
            [&wav](const float* samples, uint32_t frames, uint32_t, uint16_t) {
                wav.writeSamples(samples, frames);
            },
            [](uint32_t p, const std::string& err) {
                std::cerr << "Capture error PID " << p << ": " << err << "\n";
            })) {
        std::cerr << "Failed to start process loopback capture for PID " << pid << "\n";
        return 1;
    }

    std::cout << "Capturing PID " << pid << " for " << seconds << "s...\n";
    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    cap.stop();
    wav.close();
    std::cout << "Wrote " << wav.framesWritten() << " frames to " << wideToUtf8(outPath) << "\n";
    return 0;
}

int runCaptureMic(const std::wstring& devId, float gain, const std::wstring& outPath, int seconds) {
    CoInitGuard coInit(COINIT_MULTITHREADED);
    WavWriter wav;
    bool opened = false;
    std::vector<float> scaled;

    MicCapture mic(devId);
    if (!mic.start(
            [&](const float* samples, uint32_t frames, uint32_t sr, uint16_t ch) {
                if (!opened) {
                    opened = wav.open(outPath, sr, ch);
                }
                if (opened) {
                    scaled.resize(static_cast<size_t>(frames) * ch);
                    for (size_t i = 0; i < scaled.size(); ++i) {
                        scaled[i] = samples[i] * gain;
                    }
                    wav.writeSamples(scaled.data(), frames);
                }
            },
            [](const std::string& code, const std::string& msg) {
                std::cerr << "Mic error [" << code << "]: " << msg << "\n";
            })) {
        std::cerr << "Failed to start microphone capture\n";
        return 1;
    }

    std::cout << "Capturing mic (" << mic.sampleRate() << " Hz, " << mic.channels()
              << " ch) for " << seconds << "s...\n";
    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    mic.stop();
    wav.close();
    std::cout << "Wrote " << wav.framesWritten() << " frames to " << wideToUtf8(outPath) << "\n";
    return 0;
}

int runMixTest(const std::vector<uint32_t>& pids,
               bool useMic,
               const std::wstring& micDevId,
               const std::wstring& outWav,
               const std::wstring& renderDevId,
               int seconds) {
    CoInitGuard coInit(COINIT_MULTITHREADED);
    constexpr uint32_t kRate = 48000;

    AudioMixer mixer;
    std::vector<std::unique_ptr<AppCapture>> appCaptures;
    for (uint32_t pid : pids) {
        auto src = mixer.addOrGetSource(pid, kRate);
        auto cap = std::make_unique<AppCapture>(pid, kRate, 2);
        if (cap->start([src](const float* s, uint32_t f, uint32_t sr, uint16_t ch) {
                src->pushAudio(s, f, sr, ch);
            })) {
            appCaptures.push_back(std::move(cap));
        } else {
            std::cerr << "Warning: failed to start capture for PID " << pid << "\n";
        }
    }

    std::unique_ptr<MicCapture> mic;
    if (useMic) {
        auto micSrc = mixer.addOrGetSource(kMicMeterId, kRate);
        mic = std::make_unique<MicCapture>(micDevId);
        if (!mic->start([micSrc](const float* s, uint32_t f, uint32_t sr, uint16_t ch) {
                micSrc->pushAudio(s, f, sr, ch);
            })) {
            std::cerr << "Warning: failed to start mic capture\n";
            mic.reset();
        }
    }

    WavWriter wav;
    bool writeWav = !outWav.empty() && wav.open(outWav, kRate, 2);
    VirtualOutput vout;
    bool useRender = !renderDevId.empty() && vout.start(renderDevId, kRate);

    mixer.start(kRate, [&](const float* stereo, size_t frames, uint32_t) {
        if (writeWav) {
            wav.writeSamples(stereo, frames);
        }
        if (useRender) {
            vout.pushAudio(stereo, frames);
        }
    });

    std::cout << "Mixing for " << seconds << "s...\n";
    std::this_thread::sleep_for(std::chrono::seconds(seconds));

    mixer.stop();
    if (mic) mic->stop();
    for (auto& c : appCaptures) c->stop();
    vout.stop();
    wav.close();
    return 0;
}

void printUsage() {
    std::cout << "WaveBridge.Engine usage:\n"
              << "  --pipe <name>                    Run IPC server on \\\\.\\pipe\\<name>\n"
              << "  --list-sessions                  List active audio application sessions\n"
              << "  --watch-sessions                 Watch dynamic audio sessions until Enter\n"
              << "  --list-devices                   List audio render and capture endpoints\n"
              << "  --capture-pid <pid> --out <wav>  Capture one app PID to WAV\n"
              << "  --capture-mic --out <wav>        Capture default/specified mic to WAV\n"
              << "  --mix-test --pids <p1,p2> ...    Mix apps (+ --mic) to --out <wav> or --render <id>\n";
}

} // namespace

int main(int argc, char* argv[]) {
    std::wstring pipeName = L"WaveBridge_IPC";
    bool listSessions = false;
    bool watchSessions = false;
    bool listDevices = false;
    uint32_t capturePid = 0;
    bool captureMic = false;
    bool mixTest = false;
    bool useMic = false;
    std::wstring outPath;
    std::wstring deviceId;
    std::wstring renderId;
    std::vector<uint32_t> pids;
    float gain = 1.0f;
    int seconds = 5;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--pipe" && i + 1 < argc) {
            pipeName = toWideArg(argv[++i]);
        } else if (arg == "--list-sessions") {
            listSessions = true;
        } else if (arg == "--watch-sessions") {
            watchSessions = true;
        } else if (arg == "--list-devices") {
            listDevices = true;
        } else if (arg == "--capture-pid" && i + 1 < argc) {
            capturePid = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--capture-mic") {
            captureMic = true;
        } else if (arg == "--mix-test") {
            mixTest = true;
        } else if (arg == "--mic") {
            useMic = true;
        } else if (arg == "--device" && i + 1 < argc) {
            deviceId = toWideArg(argv[++i]);
        } else if (arg == "--render" && i + 1 < argc) {
            renderId = toWideArg(argv[++i]);
        } else if (arg == "--out" && i + 1 < argc) {
            outPath = toWideArg(argv[++i]);
        } else if (arg == "--pids" && i + 1 < argc) {
            pids = parsePidList(argv[++i]);
        } else if (arg == "--gain" && i + 1 < argc) {
            gain = static_cast<float>(std::atof(argv[++i]));
        } else if (arg == "--seconds" && i + 1 < argc) {
            seconds = std::max(1, std::atoi(argv[++i]));
        } else if (arg == "--help" || arg == "-h") {
            printUsage();
            return 0;
        }
    }

    if (listSessions) return runListSessions();
    if (watchSessions) return runWatchSessions();
    if (listDevices) return runListDevices();
    if (capturePid != 0 && !outPath.empty()) return runCapturePid(capturePid, outPath, seconds);
    if (captureMic && !outPath.empty()) return runCaptureMic(deviceId, gain, outPath, seconds);
    if (mixTest) return runMixTest(pids, useMic, deviceId, outPath, renderId, seconds);

    CoInitGuard coInit(COINIT_MULTITHREADED);
    EngineController controller;
    if (!controller.startIpcServer(pipeName)) {
        std::cerr << "Failed to start WaveBridge IPC server\n";
        return 1;
    }

    std::cout << "WaveBridge.Engine listening on \\\\.\\pipe\\" << wideToUtf8(pipeName) << std::endl;
    controller.waitForShutdown();
    controller.stop();
    return 0;
}
