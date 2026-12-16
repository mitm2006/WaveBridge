#include "Discovery/DeviceEnumerator.h"
#include "Core/StringUtil.h"

#include <functiondiscoverykeys_devpkey.h>
#include <propidl.h>

#include <atomic>

namespace wavebridge {

namespace {

std::wstring readDeviceFriendlyName(IMMDevice* device) {
    if (!device) {
        return {};
    }
    ComPtr<IPropertyStore> props;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &props)) || !props) {
        return {};
    }
    PROPVARIANT varName;
    PropVariantInit(&varName);
    std::wstring result;
    if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &varName))) {
        if (varName.vt == VT_LPWSTR && varName.pwszVal != nullptr) {
            result = varName.pwszVal;
        }
    }
    PropVariantClear(&varName);
    return result;
}

std::wstring readDeviceId(IMMDevice* device) {
    if (!device) {
        return {};
    }
    CoTaskMemPtr<wchar_t> idPtr;
    if (FAILED(device->GetId(idPtr.put())) || !idPtr) {
        return {};
    }
    return std::wstring(idPtr.get());
}

} // namespace

class DeviceEnumerator::NotificationClient final : public IMMNotificationClient {
public:
    explicit NotificationClient(DevicesChangedCallback cb) : callback_(std::move(cb)) {}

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
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
            *ppvObject = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override {
        notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override {
        notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override {
        notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override {
        notify();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override {
        return S_OK;
    }

    void detach() {
        std::lock_guard<std::mutex> lock(cbMutex_);
        callback_ = nullptr;
    }

private:
    void notify() {
        DevicesChangedCallback cbCopy;
        {
            std::lock_guard<std::mutex> lock(cbMutex_);
            cbCopy = callback_;
        }
        if (cbCopy) {
            cbCopy();
        }
    }

    std::atomic<ULONG> refCount_{1};
    std::mutex cbMutex_;
    DevicesChangedCallback callback_;
};

DeviceEnumerator::DeviceEnumerator() = default;

DeviceEnumerator::~DeviceEnumerator() {
    shutdown();
}

bool DeviceEnumerator::initialize(DevicesChangedCallback onChanged) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (initialized_) {
        return true;
    }

    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator),
                                  reinterpret_cast<void**>(enumerator_.ReleaseAndGetAddressOf()));
    if (FAILED(hr) || !enumerator_) {
        return false;
    }

    onChanged_ = std::move(onChanged);
    if (onChanged_) {
        notificationClient_.Attach(new NotificationClient(onChanged_));
        enumerator_->RegisterEndpointNotificationCallback(notificationClient_.Get());
    }

    initialized_ = true;
    return true;
}

void DeviceEnumerator::shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!initialized_) {
        return;
    }
    if (enumerator_ && notificationClient_) {
        notificationClient_->detach();
        enumerator_->UnregisterEndpointNotificationCallback(notificationClient_.Get());
    }
    notificationClient_.Reset();
    enumerator_.Reset();
    onChanged_ = nullptr;
    initialized_ = false;
}

std::vector<AudioDeviceInfo> DeviceEnumerator::enumerateDevices(AudioDeviceFlow flow) const {
    std::vector<AudioDeviceInfo> result;

    ComPtr<IMMDeviceEnumerator> enumeratorCopy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        enumeratorCopy = enumerator_;
    }
    if (!enumeratorCopy) {
        return result;
    }

    const EDataFlow dataFlow = (flow == AudioDeviceFlow::Render) ? eRender : eCapture;
    const ERole defaultRole = (flow == AudioDeviceFlow::Render) ? eMultimedia : eCommunications;

    std::wstring defaultId;
    ComPtr<IMMDevice> defaultDev;
    if (SUCCEEDED(enumeratorCopy->GetDefaultAudioEndpoint(dataFlow, defaultRole, &defaultDev)) && defaultDev) {
        defaultId = readDeviceId(defaultDev.Get());
    }

    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumeratorCopy->EnumAudioEndpoints(dataFlow, DEVICE_STATE_ACTIVE, &collection)) || !collection) {
        return result;
    }

    UINT count = 0;
    if (FAILED(collection->GetCount(&count))) {
        return result;
    }

    result.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> dev;
        if (FAILED(collection->Item(i, &dev)) || !dev) {
            continue;
        }
        AudioDeviceInfo info;
        info.id = readDeviceId(dev.Get());
        info.friendlyName = readDeviceFriendlyName(dev.Get());
        info.flow = flow;
        info.isDefault = !defaultId.empty() && equalsIgnoreCase(info.id, defaultId);
        info.isVirtualCable = isLikelyVirtualCable(info.friendlyName);
        if (!info.id.empty()) {
            result.push_back(std::move(info));
        }
    }

    return result;
}

std::vector<AudioDeviceInfo> DeviceEnumerator::enumerateAllDevices() const {
    auto render = enumerateDevices(AudioDeviceFlow::Render);
    auto capture = enumerateDevices(AudioDeviceFlow::Capture);
    render.insert(render.end(),
                  std::make_move_iterator(capture.begin()),
                  std::make_move_iterator(capture.end()));
    return render;
}

bool DeviceEnumerator::getDeviceById(const std::wstring& id, ComPtr<IMMDevice>& outDevice) const {
    outDevice.Reset();
    if (id.empty()) {
        return false;
    }
    ComPtr<IMMDeviceEnumerator> enumeratorCopy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        enumeratorCopy = enumerator_;
    }
    if (!enumeratorCopy) {
        return false;
    }
    return SUCCEEDED(enumeratorCopy->GetDevice(id.c_str(), &outDevice)) && outDevice;
}

bool DeviceEnumerator::isLikelyVirtualCable(const std::wstring& friendlyName) {
    return containsIgnoreCase(friendlyName, L"VB-Audio") ||
           containsIgnoreCase(friendlyName, L"CABLE Input") ||
           containsIgnoreCase(friendlyName, L"CABLE Output") ||
           containsIgnoreCase(friendlyName, L"Virtual Audio Cable") ||
           containsIgnoreCase(friendlyName, L"WaveBridge Virtual");
}

} // namespace wavebridge
