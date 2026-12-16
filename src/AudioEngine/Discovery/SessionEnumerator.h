#pragma once

#include "Core/AudioTypes.h"
#include "Core/ComPtr.h"
#include "Discovery/ProcessTree.h"

#include <audiopolicy.h>
#include <mmdeviceapi.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace wavebridge {

/**
 * @brief Discovers active audio-producing applications via WASAPI IAudioSessionManager2
 *        across all active render endpoints and watches for session lifecycle changes.
 */
class SessionEnumerator {
public:
    using AppsChangedCallback = std::function<void(const std::vector<AppSourceInfo>&)>;

    SessionEnumerator() = default;
    ~SessionEnumerator();

    SessionEnumerator(const SessionEnumerator&) = delete;
    SessionEnumerator& operator=(const SessionEnumerator&) = delete;

    /**
     * @brief Starts background MTA discovery/notification thread.
     */
    bool start(AppsChangedCallback onChanged = nullptr);
    void stop();

    /**
     * @brief Triggers an immediate asynchronous refresh on the watcher thread.
     */
    void triggerRefresh();

    /**
     * @brief Returns the latest cached snapshot of discovered apps.
     */
    std::vector<AppSourceInfo> getCurrentApps() const;

    /**
     * @brief Performs a one-shot enumeration on the caller's MTA thread.
     */
    static std::vector<AppSourceInfo> enumerateOnce(ProcessTree* outTree = nullptr);

private:
    class SessionNotification;
    class SessionEvents;

    struct EndpointSubscription {
        ComPtr<IAudioSessionManager2> manager;
        ComPtr<SessionNotification> notification;
    };

    struct SessionEventSubscription {
        ComPtr<IAudioSessionControl> control;
        ComPtr<SessionEvents> events;
    };

    void workerLoop();
    static void collectApps(IMMDeviceEnumerator* enumerator,
                            HANDLE refreshEvent,
                            std::vector<EndpointSubscription>* endpointSubs,
                            std::vector<SessionEventSubscription>* sessionSubs,
                            ProcessTree* outTree,
                            std::vector<AppSourceInfo>& outApps);
    void clearSubscriptions(std::vector<EndpointSubscription>& endpointSubs,
                            std::vector<SessionEventSubscription>& sessionSubs);

    AppsChangedCallback onChanged_;
    mutable std::mutex appsMutex_;
    std::vector<AppSourceInfo> currentApps_;

    UniqueHandle stopEvent_;
    UniqueHandle refreshEvent_;
    std::thread worker_;
    std::atomic<bool> running_{false};
};

} // namespace wavebridge
