#include "Capture/AppCapture.h"
#include "Core/AudioFormatUtil.h"
#include "Core/ProcessLoopbackDefs.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <propidl.h>

#include <sstream>
#include <vector>

namespace wavebridge {

namespace {

// IID_IAgileObject = {94EA2B94-E9CC-49E0-C0FF-EE64CA8F5B90}
constexpr GUID kIidAgileObject = {
    0x94ea2b94, 0xe9cc, 0x49e0, {0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90}
};

class ActivationCompletionHandler final : public IActivateAudioInterfaceCompletionHandler {
public:
    ActivationCompletionHandler() {
        completedEvent_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return refCount_.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        ULONG count = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (count == 0) {
            delete this;
        }
        return count;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) {
            return E_POINTER;
        }
        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(IActivateAudioInterfaceCompletionHandler)) {
            *ppvObject = static_cast<IActivateAudioInterfaceCompletionHandler*>(this);
            AddRef();
            return S_OK;
        }
        if (IsEqualIID(riid, kIidAgileObject)) {
            *ppvObject = static_cast<IUnknown*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* operation) override {
        HRESULT hrActivate = E_FAIL;
        ComPtr<IUnknown> unknown;
        if (operation && SUCCEEDED(operation->GetActivateResult(&hrActivate, &unknown))) {
            activateResult_ = hrActivate;
            if (SUCCEEDED(hrActivate) && unknown) {
                unknown.As(&audioClient_);
            }
        } else {
            activateResult_ = E_FAIL;
        }
        if (completedEvent_) {
            SetEvent(completedEvent_.get());
        }
        return S_OK;
    }

    bool wait(DWORD timeoutMs) const {
        return completedEvent_ &&
               WaitForSingleObject(completedEvent_.get(), timeoutMs) == WAIT_OBJECT_0;
    }

    HRESULT activateResult() const noexcept { return activateResult_; }
    ComPtr<IAudioClient> audioClient() const noexcept { return audioClient_; }

private:
    std::atomic<ULONG> refCount_{1};
    UniqueHandle completedEvent_;
    HRESULT activateResult_ = E_FAIL;
    ComPtr<IAudioClient> audioClient_;
};

std::string formatHr(const char* prefix, HRESULT hr) {
    std::ostringstream oss;
    oss << prefix << " (HRESULT=0x" << std::hex << static_cast<unsigned long>(hr) << ")";
    return oss.str();
}

} // namespace

AppCapture::AppCapture(uint32_t processId, uint32_t sampleRate, uint16_t channels)
    : processId_(processId), sampleRate_(sampleRate), channels_(channels) {}

AppCapture::~AppCapture() {
    stop();
}

bool AppCapture::start(AudioDataCallback onData, ErrorCallback onError) {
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
    thread_ = std::thread(&AppCapture::captureThreadMain, this);

    HANDLE waitHandles[2] = {readyEvent_.get(), stopEvent_.get()};
    DWORD res = WaitForMultipleObjects(2, waitHandles, FALSE, 5000);
    if (res != WAIT_OBJECT_0 || !initOk_.load()) {
        stop();
        return false;
    }
    return true;
}

void AppCapture::stop() {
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

void AppCapture::captureThreadMain() {
    CoInitGuard coInit(COINIT_MULTITHREADED);
    MmcssThreadGuard mmcss(L"Pro Audio");

    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = processId_;
    params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;

    PROPVARIANT activateParams{};
    PropVariantInit(&activateParams);
    activateParams.vt = VT_BLOB;
    activateParams.blob.cbSize = sizeof(params);
    activateParams.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

    ComPtr<ActivationCompletionHandler> handler;
    handler.Attach(new ActivationCompletionHandler());

    ComPtr<IActivateAudioInterfaceAsyncOperation> asyncOp;
    HRESULT hr = ActivateAudioInterfaceAsync(
        VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK,
        __uuidof(IAudioClient),
        &activateParams,
        handler.Get(),
        &asyncOp);

    if (FAILED(hr) || !handler->wait(4000) || FAILED(handler->activateResult()) || !handler->audioClient()) {
        HRESULT errHr = FAILED(hr) ? hr : handler->activateResult();
        if (onError_) {
            onError_(processId_, formatHr("ActivateAudioInterfaceAsync failed for process loopback", errHr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    ComPtr<IAudioClient> audioClient = handler->audioClient();

    // Process loopback endpoints require an explicit WAVEFORMATEX (GetMixFormat is unsupported).
    WAVEFORMATEXTENSIBLE wfx = makeFloatWaveFormat(sampleRate_, channels_);
    UniqueHandle sampleEvent(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!sampleEvent) {
        SetEvent(readyEvent_.get());
        return;
    }

    hr = audioClient->Initialize(
        AUDCLNT_SHAREMODE_SHARED,
        AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
        0,
        0,
        reinterpret_cast<const WAVEFORMATEX*>(&wfx),
        nullptr);

    if (FAILED(hr)) {
        if (onError_) {
            onError_(processId_, formatHr("IAudioClient::Initialize failed for process loopback", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    hr = audioClient->SetEventHandle(sampleEvent.get());
    if (FAILED(hr)) {
        if (onError_) {
            onError_(processId_, formatHr("IAudioClient::SetEventHandle failed", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    ComPtr<IAudioCaptureClient> captureClient;
    hr = audioClient->GetService(__uuidof(IAudioCaptureClient),
                                 reinterpret_cast<void**>(captureClient.ReleaseAndGetAddressOf()));
    if (FAILED(hr) || !captureClient) {
        if (onError_) {
            onError_(processId_, formatHr("GetService(IAudioCaptureClient) failed", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    hr = audioClient->Start();
    if (FAILED(hr)) {
        if (onError_) {
            onError_(processId_, formatHr("IAudioClient::Start failed", hr));
        }
        SetEvent(readyEvent_.get());
        return;
    }

    initOk_.store(true);
    SetEvent(readyEvent_.get());

    std::vector<float> scratch;
    scratch.reserve(sampleRate_ / 20 * channels_);

    HANDLE waitHandles[2] = {stopEvent_.get(), sampleEvent.get()};
    while (running_.load()) {
        DWORD waitResult = WaitForMultipleObjects(2, waitHandles, FALSE, 25);
        if (waitResult == WAIT_OBJECT_0) {
            break;
        }

        UINT32 packetLength = 0;
        hr = captureClient->GetNextPacketSize(&packetLength);
        if (FAILED(hr)) {
            if (onError_) {
                onError_(processId_, formatHr("Process loopback stream lost", hr));
            }
            break;
        }

        while (packetLength > 0 && running_.load()) {
            BYTE* data = nullptr;
            UINT32 numFrames = 0;
            DWORD flags = 0;
            hr = captureClient->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr);
            if (FAILED(hr)) {
                break;
            }

            if (numFrames > 0 && onData_) {
                const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
                convertPacketToFloat(data, numFrames, channels_, SampleFormatKind::Float32, silent, scratch);
                onData_(scratch.data(), numFrames, sampleRate_, channels_);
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
