#pragma once

#include "Core/AudioTypes.h"
#include "Core/ComPtr.h"

#include <mmdeviceapi.h>

#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace wavebridge {

/**
 * @brief Enumerates active Windows render/capture audio devices and watches for hotplug/default changes.
 */
class DeviceEnumerator {
public:
    using DevicesChangedCallback = std::function<void()>;

    DeviceEnumerator();
    ~DeviceEnumerator();

    DeviceEnumerator(const DeviceEnumerator&) = delete;
    DeviceEnumerator& operator=(const DeviceEnumerator&) = delete;

    bool initialize(DevicesChangedCallback onChanged = nullptr);
    void shutdown();

    std::vector<AudioDeviceInfo> enumerateDevices(AudioDeviceFlow flow) const;
    std::vector<AudioDeviceInfo> enumerateAllDevices() const;

    bool getDeviceById(const std::wstring& id, ComPtr<IMMDevice>& outDevice) const;
    static bool isLikelyVirtualCable(const std::wstring& friendlyName);

private:
    class NotificationClient;

    mutable std::mutex mutex_;
    ComPtr<IMMDeviceEnumerator> enumerator_;
    ComPtr<NotificationClient> notificationClient_;
    DevicesChangedCallback onChanged_;
    bool initialized_ = false;
};

} // namespace wavebridge
