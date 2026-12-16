#include "Capture/MicCapture.h"
#include "Core/AudioFormatUtil.h"

#include <audioclient.h>
#include <mmdeviceapi.h>

#include <sstream>
#include <vector>

namespace wavebridge {

namespace {

std::string formatHr(const char* prefix, HRESULT hr) {
    std::ostringstream oss;
    oss << prefix << " (HRESULT=0x" << std::hex << static_cast<unsigned long>(hr) << ")";
    return oss.str();
}

} // namespace

MicCapture::MicCapture(std::wstring deviceId) : deviceId_(std::move(deviceId)) {}

MicCapture::~MicCapture() {
    stop();
}

bool MicCapture::start(AudioDataCallback onData, ErrorCallback onError) {
    if (running_.load()) {
        return true;
    }
    onData_ = std::move(onData);
    onError_ = std::move(onError);
    initOk_.store(false);

    stopEvent_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    readyEvent_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!stopEvent_ || !readyEvent_) {
        return false;
    }

    running_.store(true);
    thread_ = std::thread(&MicCapture::captureThreadMain, this);

    HANDLE handles[2] = {readyEvent_.get(), stopEvent_.get()};
    DWORD res = WaitForMultipleObjects(2, handles, FALSE, 5000);
    if (res != WAIT_OBJECT_0 || !initOk_.load()) {
        stop();
        return false;
    }
    return true;
}

void MicCapture::stop() {
    if (!running_.exchange(false)) {
        if (thread_.joinable()) {
            thread_.join();
        }
        return;
    }
    if (stopEvent_) {
        SetEvent(stopEvent_.get());
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    stopEvent_.reset();
    readyEvent_.reset();
}

void MicCapture::captureThreadMain() {
    CoInitGuard coInit(COINIT_MULTITHREADED);
    MmcssThreadGuard mmcss(L"Pro Audio");

    ComPtr<IMMDeviceEnumerator> enumerator;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator),
                                  reinterpret_cast<void**>(enumerator.ReleaseAndGetAddressOf()));
    if (FAILED(hr) || !enumerator) {
        if (onError_) {
            onError_("MIC_INIT_FAILED", formatHr("Failed to create MMDeviceEnumerator", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    ComPtr<IMMDevice> device;
    if (deviceId_.empty()) {
        hr = enumerator->GetDefaultAudioEndpoint(eCapture, eCommunications, &device);
        if (FAILED(hr)) {
            hr = enumerator->GetDefaultAudioEndpoint(eCapture, eMultimedia, &device);
        }
    } else {
        hr = enumerator->GetDevice(deviceId_.c_str(), &device);
    }

    if (FAILED(hr) || !device) {
        if (onError_) {
            onError_("MIC_NOT_FOUND", formatHr("Microphone endpoint not found", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    ComPtr<IAudioClient> audioClient;
    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                          reinterpret_cast<void**>(audioClient.ReleaseAndGetAddressOf()));
    if (FAILED(hr) || !audioClient) {
        if (onError_) {
            onError_("MIC_ACTIVATE_FAILED", formatHr("Failed to activate microphone IAudioClient", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    CoTaskMemPtr<WAVEFORMATEX> mixFormat;
    hr = audioClient->GetMixFormat(mixFormat.put());
    if (FAILED(hr) || !mixFormat) {
        if (onError_) {
            onError_("MIC_FORMAT_FAILED", formatHr("Failed to query microphone mix format", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    const SampleFormatKind formatKind = detectSampleFormat(mixFormat.get());
    if (formatKind == SampleFormatKind::Unknown) {
        if (onError_) {
            onError_("MIC_UNSUPPORTED_FORMAT", "Unsupported microphone audio sample format");
        }
        SetEvent(readyEvent_.get());
        return;
    }

    const uint32_t rate = mixFormat->nSamplesPerSec;
    const uint16_t channels = mixFormat->nChannels;
    sampleRate_.store(rate);
    channels_.store(channels);

    UniqueHandle sampleEvent(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!sampleEvent) {
        SetEvent(readyEvent_.get());
        return;
    }

    // Request ~20ms shared buffer (200,000 * 100ns = 20ms) for steady mic capture.
    constexpr REFERENCE_TIME kBufferDuration = 200000;
    hr = audioClient->Initialize(
        AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
        kBufferDuration,
        0,
        mixFormat.get(),
        nullptr);
    if (FAILED(hr)) {
        if (onError_) {
            onError_("MIC_INIT_FAILED", formatHr("Failed to initialize microphone IAudioClient", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    hr = audioClient->SetEventHandle(sampleEvent.get());
    if (FAILED(hr)) {
        if (onError_) {
            onError_("MIC_INIT_FAILED", formatHr("SetEventHandle failed on microphone", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    ComPtr<IAudioCaptureClient> captureClient;
    hr = audioClient->GetService(__uuidof(IAudioCaptureClient),
                                 reinterpret_cast<void**>(captureClient.ReleaseAndGetAddressOf()));
    if (FAILED(hr) || !captureClient) {
        if (onError_) {
            onError_("MIC_INIT_FAILED", formatHr("GetService(IAudioCaptureClient) failed on mic", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    hr = audioClient->Start();
    if (FAILED(hr)) {
        if (onError_) {
            onError_("MIC_START_FAILED", formatHr("IAudioClient::Start failed on mic", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    initOk_.store(true);
    SetEvent(readyEvent_.get());

    std::vector<float> scratch;
    scratch.reserve(rate / 20 * channels);

    HANDLE waitHandles[2] = {stopEvent_.get(), sampleEvent.get()};
    while (running_.load()) {
        DWORD waitResult = WaitForMultipleObjects(2, waitHandles, FALSE, 50);
        if (waitResult == WAIT_OBJECT_0) {
            break;
        }

        UINT32 packetLength = 0;
        hr = captureClient->GetNextPacketSize(&packetLength);
        if (FAILED(hr)) {
            if (onError_) {
                const char* code = (hr == AUDCLNT_E_DEVICE_INVALIDATED) ? "DEVICE_DISCONNECTED" : "MIC_STREAM_ERROR";
                onError_(code, formatHr("Microphone capture stopped unexpectedly", hr));
            }
            break;
        }

        while (packetLength > 0 && running_.load()) {
            BYTE* data = nullptr;
            UINT32 numFrames = 0;
            DWORD flags = 0;
            hr = captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr);
            if (FAILED(hr)) {
                if (hr == AUDCLNT_E_DEVICE_INVALIDATED && onError_) {
                    onError_("DEVICE_DISCONNECTED", "Microphone device was disconnected");
                }
                running_.store(false);
                break;
            }

            if (numFrames > 0 && onData_) {
                const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
                convertPacketToFloat(data, numFrames, channels, formatKind, silent, scratch);
                onData_(scratch.data(), numFrames, rate, channels);
            }

            captureClient->ReleaseBuffer(numFrames);
            hr = captureClient->GetNextPacketSize(&packetLength);
            if (FAILED(hr)) {
                break;
            }
        }
    }

    audioClient->Stop();
}

} // namespace wavebridge
