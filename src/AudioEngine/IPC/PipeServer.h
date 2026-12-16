#pragma once

#include "Core/ComPtr.h"

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace wavebridge {

/**
 * @brief Local-only overlapped Named Pipe server using 4-byte LE length-prefixed UTF-8 frames.
 */
class PipeServer {
public:
    using MessageCallback = std::function<void(const std::string& payload)>;
    using DisconnectCallback = std::function<void()>;

    PipeServer() = default;
    ~PipeServer();

    PipeServer(const PipeServer&) = delete;
    PipeServer& operator=(const PipeServer&) = delete;

    bool start(const std::wstring& pipeName,
               MessageCallback onMessage,
               DisconnectCallback onDisconnect = nullptr);
    void stop();

    bool send(const std::string& payload);
    bool isConnected() const noexcept { return connected_.load(); }

private:
    void ioThreadMain();
    bool writeExactOverlapped(HANDLE pipe, const void* data, DWORD bytes, HANDLE writeEvent);
    bool readExactOverlapped(HANDLE pipe, void* data, DWORD bytes, HANDLE readEvent);

    std::wstring fullPipePath_;
    MessageCallback onMessage_;
    DisconnectCallback onDisconnect_;

    UniqueHandle stopEvent_;
    UniqueHandle sendEvent_;
    std::thread ioThread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> connected_{false};

    std::mutex sendMutex_;
    std::deque<std::string> sendQueue_;
};

} // namespace wavebridge
