#include "Output/WasapiRenderSink.h"
#include "Core/AudioFormatUtil.h"
#include "Mixer/Resampler.h"

#include <audioclient.h>
#include <mmdeviceapi.h>

#include <algorithm>
#include <cstring>
#include <sstream>
#include <vector>

namespace wavebridge {

namespace {

constexpr size_t kRenderRingSamples = 65536;

std::string formatHr(const char* prefix, HRESULT hr) {
    std::ostringstream oss;
    oss << prefix << " (HRESULT=0x" << std::hex << static_cast<unsigned long>(hr) << ")";
    return oss.str();
}

} // namespace

WasapiRenderSink::WasapiRenderSink()
    : ringBuffer_(kRenderRingSamples) {}

WasapiRenderSink::~WasapiRenderSink() {
    stop();
}

bool WasapiRenderSink::start(const std::wstring& deviceId,
                             uint32_t engineSampleRate,
                             float initialGain,
                             ErrorCallback onError) {
    if (running_.load()) {
        stop();
    }

    deviceId_ = deviceId;
    engineSampleRate_.store(std::max<uint32_t>(engineSampleRate, 1));
    gain_.store(std::clamp(initialGain, 0.0f, 2.0f));
    onError_ = std::move(onError);
    ringBuffer_.clear();
    initOk_.store(false);

    stopEvent_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    readyEvent_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!stopEvent_ || !readyEvent_) {
        return false;
    }

    running_.store(true);
    thread_ = std::thread(&WasapiRenderSink::renderThreadMain, this);

    HANDLE handles[2] = {readyEvent_.get(), stopEvent_.get()};
    DWORD res = WaitForMultipleObjects(2, handles, FALSE, 5000);
    if (res != WAIT_OBJECT_0 || !initOk_.load()) {
        stop();
        return false;
    }
    return true;
}

void WasapiRenderSink::stop() {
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

void WasapiRenderSink::pushAudio(const float* stereoSamples, size_t frameCount) {
    if (!running_.load(std::memory_order_relaxed) || !stereoSamples || frameCount == 0) {
        return;
    }
    const size_t samples = frameCount * 2;
    if (ringBuffer_.availableWrite() < samples) {
        // Keep output latency bounded by dropping oldest frames on overflow.
        ringBuffer_.discard(samples - ringBuffer_.availableWrite());
    }
    ringBuffer_.write(stereoSamples, samples);
}

void WasapiRenderSink::setGain(float gain) noexcept {
    gain_.store(std::clamp(gain, 0.0f, 2.0f), std::memory_order_relaxed);
}

void WasapiRenderSink::renderThreadMain() {
    CoInitGuard coInit(COINIT_MULTITHREADED);
    MmcssThreadGuard mmcss(L"Pro Audio");

    ComPtr<IMMDeviceEnumerator> enumerator;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator),
                                  reinterpret_cast<void**>(enumerator.ReleaseAndGetAddressOf()));
    if (FAILED(hr) || !enumerator) {
        if (onError_) {
            onError_("OUTPUT_INIT_FAILED", formatHr("MMDeviceEnumerator creation failed", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    ComPtr<IMMDevice> device;
    if (deviceId_.empty()) {
        hr = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, &device);
    } else {
        hr = enumerator->GetDevice(deviceId_.c_str(), &device);
    }
    if (FAILED(hr) || !device) {
        if (onError_) {
            onError_("OUTPUT_NOT_FOUND", formatHr("Render output device not found", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    ComPtr<IAudioClient> audioClient;
    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                          reinterpret_cast<void**>(audioClient.ReleaseAndGetAddressOf()));
    if (FAILED(hr) || !audioClient) {
        if (onError_) {
            onError_("OUTPUT_ACTIVATE_FAILED", formatHr("Failed to activate render IAudioClient", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    CoTaskMemPtr<WAVEFORMATEX> mixFormat;
    hr = audioClient->GetMixFormat(mixFormat.put());
    if (FAILED(hr) || !mixFormat) {
        if (onError_) {
            onError_("OUTPUT_FORMAT_FAILED", formatHr("Failed to query render mix format", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    const SampleFormatKind formatKind = detectSampleFormat(mixFormat.get());
    if (formatKind == SampleFormatKind::Unknown) {
        if (onError_) {
            onError_("OUTPUT_UNSUPPORTED_FORMAT", "Unsupported output device sample format");
        }
        SetEvent(readyEvent_.get());
        return;
    }

    const uint32_t devRate = mixFormat->nSamplesPerSec;
    const uint16_t devChannels = mixFormat->nChannels;
    deviceSampleRate_.store(devRate);

    UniqueHandle renderEvent(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!renderEvent) {
        SetEvent(readyEvent_.get());
        return;
    }

    // 30 ms shared render buffer for glitch-free hardware/virtual cable feeding
    constexpr REFERENCE_TIME kBufferDuration = 300000;
    hr = audioClient->Initialize(
        AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
        kBufferDuration,
        0,
        mixFormat.get(),
        nullptr);
    if (FAILED(hr)) {
        if (onError_) {
            onError_("OUTPUT_INIT_FAILED", formatHr("IAudioClient::Initialize failed on render sink", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    UINT32 bufferFrames = 0;
    hr = audioClient->GetBufferSize(&bufferFrames);
    if (FAILED(hr) || bufferFrames == 0) {
        SetEvent(readyEvent_.get());
        return;
    }

    hr = audioClient->SetEventHandle(renderEvent.get());
    if (FAILED(hr)) {
        SetEvent(readyEvent_.get());
        return;
    }

    ComPtr<IAudioRenderClient> renderClient;
    hr = audioClient->GetService(__uuidof(IAudioRenderClient),
                                 reinterpret_cast<void**>(renderClient.ReleaseAndGetAddressOf()));
    if (FAILED(hr) || !renderClient) {
        if (onError_) {
            onError_("OUTPUT_INIT_FAILED", formatHr("GetService(IAudioRenderClient) failed", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    // Pre-fill buffer with silence before starting.
    {
        BYTE* initData = nullptr;
        if (SUCCEEDED(renderClient->GetBuffer(bufferFrames, &initData))) {
            renderClient->ReleaseBuffer(bufferFrames, AUDCLNT_BUFFERFLAGS_SILENT);
        }
    }

    hr = audioClient->Start();
    if (FAILED(hr)) {
        if (onError_) {
            onError_("OUTPUT_START_FAILED", formatHr("IAudioClient::Start failed on render sink", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    initOk_.store(true);
    SetEvent(readyEvent_.get());

    const uint32_t engRate = engineSampleRate_.load();
    PolyphaseResampler resampler(engRate, devRate);
    std::vector<float> pullScratch;
    std::vector<float> resampledQueue;
    std::vector<float> outDeviceFloat;
    pullScratch.reserve(4096);
    resampledQueue.reserve(4096);
    outDeviceFloat.reserve(bufferFrames * devChannels);

    bool primed = false;
    float lastL = 0.0f;
    float lastR = 0.0f;
    const size_t primeSamples = (static_cast<size_t>(engRate) * 20 / 1000) * 2;
    const double targetMs = 20.0;

    HANDLE handles[2] = {stopEvent_.get(), renderEvent.get()};
    while (running_.load()) {
        DWORD waitResult = WaitForMultipleObjects(2, handles, FALSE, 50);
        if (waitResult == WAIT_OBJECT_0) {
            break;
        }

        UINT32 padding = 0;
        hr = audioClient->GetCurrentPadding(&padding);
        if (FAILED(hr)) {
            if (onError_) {
                const char* code = (hr == AUDCLNT_E_DEVICE_INVALIDATED) ? "DEVICE_DISCONNECTED" : "OUTPUT_STREAM_ERROR";
                onError_(code, formatHr("Render endpoint disconnected or failed", hr));
            }
            break;
        }

        const UINT32 framesToWrite = (bufferFrames > padding) ? (bufferFrames - padding) : 0;
        if (framesToWrite == 0) {
            continue;
        }

        const size_t availNow = ringBuffer_.availableRead();
        if (!primed) {
            if (availNow < primeSamples) {
                BYTE* silData = nullptr;
                if (SUCCEEDED(renderClient->GetBuffer(framesToWrite, &silData))) {
                    renderClient->ReleaseBuffer(framesToWrite, AUDCLNT_BUFFERFLAGS_SILENT);
                }
                continue;
            }
            primed = true;
        }

        // Keep latency bounded and absorb mixer-vs-endpoint clock drift smoothly.
        const size_t maxRingSamples = (static_cast<size_t>(engRate) * 110 / 1000) * 2;
        if (availNow > maxRingSamples) {
            ringBuffer_.discard(availNow - primeSamples);
        }

        const size_t availAfterTrim = ringBuffer_.availableRead();
        const double availMs = (static_cast<double>(availAfterTrim) / 2.0) * 1000.0 / static_cast<double>(engRate);
        const double errMs = availMs - targetMs;
        if (std::abs(errMs) > 8.0) {
            resampler.setDriftCompensation(1.0 + std::clamp(errMs * 0.00012, -0.0025, 0.0025));
        } else {
            resampler.setDriftCompensation(1.0);
        }

        while ((resampledQueue.size() / 2) < framesToWrite && ringBuffer_.availableRead() >= 2) {
            const size_t needed = framesToWrite - (resampledQueue.size() / 2);
            const size_t inFramesWanted = std::max<size_t>(resampler.estimateInputFramesNeeded(needed), 64);
            const size_t samplesWanted = std::min<size_t>(inFramesWanted * 2, ringBuffer_.availableRead() & ~size_t(1));
            if (samplesWanted < 2) {
                break;
            }
            pullScratch.resize(samplesWanted);
            const size_t readSamples = ringBuffer_.read(pullScratch.data(), samplesWanted);
            if (readSamples < 2) {
                break;
            }
            resampler.process(pullScratch.data(), readSamples / 2, resampledQueue);
        }

        const size_t readyFrames = std::min<size_t>(framesToWrite, resampledQueue.size() / 2);
        const float gain = gain_.load(std::memory_order_relaxed);

        outDeviceFloat.assign(static_cast<size_t>(framesToWrite) * devChannels, 0.0f);
        for (size_t i = 0; i < readyFrames; ++i) {
            const float l = resampledQueue[i * 2] * gain;
            const float r = resampledQueue[i * 2 + 1] * gain;
            lastL = l;
            lastR = r;
            if (devChannels == 1) {
                outDeviceFloat[i] = 0.5f * (l + r);
            } else {
                outDeviceFloat[i * devChannels] = l;
                outDeviceFloat[i * devChannels + 1] = r;
            }
        }

        bool hasFadeSamples = false;
        if (readyFrames < framesToWrite) {
            const size_t missing = framesToWrite - readyFrames;
            const size_t fadeLen = std::min<size_t>(missing, 32);
            hasFadeSamples = (lastL != 0.0f || lastR != 0.0f);
            for (size_t k = 0; k < fadeLen; ++k) {
                const float fade = 1.0f - static_cast<float>(k + 1) / static_cast<float>(fadeLen);
                const float l = lastL * fade;
                const float r = lastR * fade;
                const size_t idx = readyFrames + k;
                if (devChannels == 1) {
                    outDeviceFloat[idx] = 0.5f * (l + r);
                } else {
                    outDeviceFloat[idx * devChannels] = l;
                    outDeviceFloat[idx * devChannels + 1] = r;
                }
            }
            lastL = 0.0f;
            lastR = 0.0f;
            if (readyFrames == 0) {
                primed = false;
            }
        }

        if (readyFrames > 0) {
            const size_t consumedSamples = readyFrames * 2;
            const size_t remaining = resampledQueue.size() - consumedSamples;
            if (remaining > 0) {
                std::memmove(resampledQueue.data(), resampledQueue.data() + consumedSamples, remaining * sizeof(float));
            }
            resampledQueue.resize(remaining);
        }

        BYTE* renderData = nullptr;
        hr = renderClient->GetBuffer(framesToWrite, &renderData);
        if (FAILED(hr)) {
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED && onError_) {
                onError_("DEVICE_DISCONNECTED", "Output audio device was disconnected");
            }
            break;
        }

        if (readyFrames == 0 && !hasFadeSamples) {
            renderClient->ReleaseBuffer(framesToWrite, AUDCLNT_BUFFERFLAGS_SILENT);
        } else {
            convertFloatToRenderPacket(outDeviceFloat.data(), framesToWrite, devChannels, formatKind, renderData);
            renderClient->ReleaseBuffer(framesToWrite, 0);
        }
    }

    audioClient->Stop();
}

} // namespace wavebridge
