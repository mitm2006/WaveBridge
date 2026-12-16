#include "Discovery/SessionEnumerator.h"
#include "Core/StringUtil.h"

#include <algorithm>
#include <map>

namespace wavebridge {

namespace {

bool appListsEqual(const std::vector<AppSourceInfo>& a, const std::vector<AppSourceInfo>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].processId != b[i].processId ||
            a[i].parentProcessId != b[i].parentProcessId ||
            a[i].isPlaying != b[i].isPlaying ||
            a[i].appName != b[i].appName) {
            return false;
        }
    }
    return true;
}

void sortApps(std::vector<AppSourceInfo>& apps) {
    std::sort(apps.begin(), apps.end(), [](const AppSourceInfo& a, const AppSourceInfo& b) {
        if (a.isPlaying != b.isPlaying) {
            return a.isPlaying > b.isPlaying;
        }
        if (!equalsIgnoreCase(a.displayName, b.displayName)) {
            return toLowerWide(a.displayName) < toLowerWide(b.displayName);
        }
        return a.processId < b.processId;
    });
}

} // namespace

class SessionEnumerator::SessionNotification final : public IAudioSessionNotification {
public:
    explicit SessionNotification(HANDLE refreshEvent) : refreshEvent_(refreshEvent) {}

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
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioSessionNotification)) {
            *ppvObject = static_cast<IAudioSessionNotification*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnSessionCreated(IAudioSessionControl*) override {
        HANDLE ev = refreshEvent_.load(std::memory_order_acquire);
        if (ev) {
            SetEvent(ev);
        }
        return S_OK;
    }

    void detach() {
        refreshEvent_.store(nullptr, std::memory_order_release);
    }

private:
    std::atomic<ULONG> refCount_{1};
    std::atomic<HANDLE> refreshEvent_{nullptr};
};

class SessionEnumerator::SessionEvents final : public IAudioSessionEvents {
public:
    explicit SessionEvents(HANDLE refreshEvent) : refreshEvent_(refreshEvent) {}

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
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioSessionEvents)) {
            *ppvObject = static_cast<IAudioSessionEvents*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDisplayNameChanged(LPCWSTR, LPCGUID) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnIconPathChanged(LPCWSTR, LPCGUID) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnSimpleVolumeChanged(float, BOOL, LPCGUID) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnChannelVolumeChanged(DWORD, float[], DWORD, LPCGUID) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnGroupingParamChanged(LPCGUID, LPCGUID) override { return S_OK; }

    HRESULT STDMETHODCALLTYPE OnStateChanged(AudioSessionState) override {
        signal();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnSessionDisconnected(AudioSessionDisconnectReason) override {
        signal();
        return S_OK;
    }

    void detach() {
        refreshEvent_.store(nullptr, std::memory_order_release);
    }

private:
    void signal() {
        HANDLE ev = refreshEvent_.load(std::memory_order_acquire);
        if (ev) {
            SetEvent(ev);
        }
    }

    std::atomic<ULONG> refCount_{1};
    std::atomic<HANDLE> refreshEvent_{nullptr};
};

SessionEnumerator::~SessionEnumerator() {
    stop();
}

bool SessionEnumerator::start(AppsChangedCallback onChanged) {
    if (running_.load()) {
        return true;
    }
    onChanged_ = std::move(onChanged);
    stopEvent_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    refreshEvent_.reset(CreateEventW(nullptr, FALSE, TRUE, nullptr));
    if (!stopEvent_ || !refreshEvent_) {
        return false;
    }

    running_.store(true);
    worker_ = std::thread(&SessionEnumerator::workerLoop, this);
    return true;
}

void SessionEnumerator::stop() {
    if (!running_.exchange(false)) {
        return;
    }
    if (stopEvent_) {
        SetEvent(stopEvent_.get());
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    stopEvent_.reset();
    refreshEvent_.reset();
}

void SessionEnumerator::triggerRefresh() {
    if (running_.load() && refreshEvent_) {
        SetEvent(refreshEvent_.get());
    }
}

std::vector<AppSourceInfo> SessionEnumerator::getCurrentApps() const {
    std::lock_guard<std::mutex> lock(appsMutex_);
    return currentApps_;
}

std::vector<AppSourceInfo> SessionEnumerator::enumerateOnce(ProcessTree* outTree) {
    ComPtr<IMMDeviceEnumerator> enumerator;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator),
                                  reinterpret_cast<void**>(enumerator.ReleaseAndGetAddressOf()));
    if (FAILED(hr) || !enumerator) {
        return {};
    }

    std::vector<AppSourceInfo> result;
    collectApps(enumerator.Get(), nullptr, nullptr, nullptr, outTree, result);
    return result;
}

void SessionEnumerator::workerLoop() {
    CoInitGuard coInit(COINIT_MULTITHREADED);

    ComPtr<IMMDeviceEnumerator> enumerator;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                     __uuidof(IMMDeviceEnumerator),
                     reinterpret_cast<void**>(enumerator.ReleaseAndGetAddressOf()));

    std::vector<EndpointSubscription> endpointSubs;
    std::vector<SessionEventSubscription> sessionSubs;

    HANDLE handles[2] = {stopEvent_.get(), refreshEvent_.get()};
    while (running_.load()) {
        // Periodic fallback refresh every 1500 ms catches process exits/new render endpoints.
        DWORD waitResult = WaitForMultipleObjects(2, handles, FALSE, 1500);
        if (waitResult == WAIT_OBJECT_0) {
            break;
        }
        if (waitResult == WAIT_OBJECT_0 + 1) {
            // Brief debounce so rapid session creation bursts collapse into one refresh.
            if (WaitForSingleObject(stopEvent_.get(), 50) == WAIT_OBJECT_0) {
                break;
            }
        }

        if (!enumerator) {
            continue;
        }

        clearSubscriptions(endpointSubs, sessionSubs);
        std::vector<AppSourceInfo> freshApps;
        collectApps(enumerator.Get(), refreshEvent_.get(), &endpointSubs, &sessionSubs, nullptr, freshApps);

        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(appsMutex_);
            if (!appListsEqual(currentApps_, freshApps)) {
                currentApps_ = freshApps;
                changed = true;
            }
        }
        if (changed && onChanged_) {
            onChanged_(freshApps);
        }
    }

    clearSubscriptions(endpointSubs, sessionSubs);
}

void SessionEnumerator::collectApps(IMMDeviceEnumerator* enumerator,
                                    HANDLE refreshEvent,
                                    std::vector<EndpointSubscription>* endpointSubs,
                                    std::vector<SessionEventSubscription>* sessionSubs,
                                    ProcessTree* outTree,
                                    std::vector<AppSourceInfo>& outApps) {
    outApps.clear();
    if (!enumerator) {
        return;
    }

    ProcessTree localTree;
    ProcessTree* tree = outTree ? outTree : &localTree;
    tree->captureLiveSnapshot();
    std::map<uint32_t, AppSourceInfo> byPid;

    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection)) || !collection) {
        return;
    }

    UINT endpointCount = 0;
    collection->GetCount(&endpointCount);
    for (UINT e = 0; e < endpointCount; ++e) {
        ComPtr<IMMDevice> device;
        if (FAILED(collection->Item(e, &device)) || !device) {
            continue;
        }
        ComPtr<IAudioSessionManager2> mgr;
        if (FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                    reinterpret_cast<void**>(mgr.ReleaseAndGetAddressOf()))) || !mgr) {
            continue;
        }

        if (endpointSubs != nullptr && refreshEvent != nullptr) {
            ComPtr<SessionNotification> notif;
            notif.Attach(new SessionNotification(refreshEvent));
            if (SUCCEEDED(mgr->RegisterSessionNotification(notif.Get()))) {
                endpointSubs->push_back({mgr, notif});
            }
        }

        ComPtr<IAudioSessionEnumerator> sessionEnum;
        if (FAILED(mgr->GetSessionEnumerator(&sessionEnum)) || !sessionEnum) {
            continue;
        }

        int sessionCount = 0;
        sessionEnum->GetCount(&sessionCount);
        for (int s = 0; s < sessionCount; ++s) {
            ComPtr<IAudioSessionControl> ctrl;
            if (FAILED(sessionEnum->GetSession(s, &ctrl)) || !ctrl) {
                continue;
            }
            ComPtr<IAudioSessionControl2> ctrl2;
            if (FAILED(ctrl.As(&ctrl2)) || !ctrl2) {
                continue;
            }
            if (ctrl2->IsSystemSoundsSession() == S_OK) {
                continue;
            }
            DWORD pid = 0;
            if (FAILED(ctrl2->GetProcessId(&pid)) || pid == 0) {
                continue;
            }
            AudioSessionState state = AudioSessionStateInactive;
            ctrl->GetState(&state);
            if (state == AudioSessionStateExpired) {
                continue;
            }

            if (sessionSubs != nullptr && refreshEvent != nullptr) {
                ComPtr<SessionEvents> ev;
                ev.Attach(new SessionEvents(refreshEvent));
                if (SUCCEEDED(ctrl->RegisterAudioSessionNotification(ev.Get()))) {
                    sessionSubs->push_back({ctrl, ev});
                }
            }

            auto& info = byPid[pid];
            if (info.processId == 0) {
                info.processId = pid;
                info.parentProcessId = tree->getParentPid(pid);
                if (const auto* node = tree->find(pid)) {
                    info.appName = node->exeName;
                }
                info.executablePath = ProcessTree::queryExecutablePath(pid);
                if (info.appName.empty() && !info.executablePath.empty()) {
                    info.appName = fileNameFromPath(info.executablePath);
                }
                info.displayName = ProcessTree::deriveDisplayName(info.executablePath, info.appName);
            }
            if (state == AudioSessionStateActive) {
                info.isPlaying = true;
            }
        }
    }

    outApps.reserve(byPid.size());
    for (auto& [pid, info] : byPid) {
        outApps.push_back(std::move(info));
    }
    sortApps(outApps);
}

void SessionEnumerator::clearSubscriptions(std::vector<EndpointSubscription>& endpointSubs,
                                           std::vector<SessionEventSubscription>& sessionSubs) {
    for (auto& sub : sessionSubs) {
        if (sub.events) {
            sub.events->detach();
        }
        if (sub.control && sub.events) {
            sub.control->UnregisterAudioSessionNotification(sub.events.Get());
        }
    }
    sessionSubs.clear();

    for (auto& sub : endpointSubs) {
        if (sub.notification) {
            sub.notification->detach();
        }
        if (sub.manager && sub.notification) {
            sub.manager->UnregisterSessionNotification(sub.notification.Get());
        }
    }
    endpointSubs.clear();
}

} // namespace wavebridge
