#include "IPC/PipeServer.h"

#include <cstdint>
#include <cstring>
#include <vector>

#ifndef PIPE_REJECT_REMOTE_CLIENTS
#define PIPE_REJECT_REMOTE_CLIENTS 0x00000008
#endif

namespace wavebridge {

namespace {
constexpr DWORD kMaxFrameBytes = 4 * 1024 * 1024;
} // namespace

PipeServer::~PipeServer() {
    stop();
}

bool PipeServer::start(const std::wstring& pipeName,
                       MessageCallback onMessage,
                       DisconnectCallback onDisconnect) {
    if (running_.load()) {
        return true;
    }

    if (pipeName.rfind(L"\\\\.\\pipe\\", 0) == 0) {
        fullPipePath_ = pipeName;
    } else {
        fullPipePath_ = L"\\\\.\\pipe\\" + pipeName;
    }
    onMessage_ = std::move(onMessage);
    onDisconnect_ = std::move(onDisconnect);

    stopEvent_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    sendEvent_.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    if (!stopEvent_ || !sendEvent_) {
        return false;
    }

    running_.store(true);
    ioThread_ = std::thread(&PipeServer::ioThreadMain, this);
    return true;
}

void PipeServer::stop() {
    if (!running_.exchange(false)) {
        if (ioThread_.joinable()) {
            ioThread_.join();
        }
        return;
    }
    if (stopEvent_) {
        SetEvent(stopEvent_.get());
    }
    if (ioThread_.joinable()) {
        ioThread_.join();
    }
    connected_.store(false);
    stopEvent_.reset();
    sendEvent_.reset();
    std::lock_guard<std::mutex> lock(sendMutex_);
    sendQueue_.clear();
}

bool PipeServer::send(const std::string& payload) {
    if (!running_.load() || !connected_.load()) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(sendMutex_);
        if (sendQueue_.size() > 512) {
            // Drop oldest telemetry frame if client lags heavily.
            sendQueue_.pop_front();
        }
        sendQueue_.push_back(payload);
    }
    if (sendEvent_) {
        SetEvent(sendEvent_.get());
    }
    return true;
}

bool PipeServer::writeExactOverlapped(HANDLE pipe, const void* data, DWORD bytes, HANDLE writeEvent) {
    const BYTE* ptr = static_cast<const BYTE*>(data);
    DWORD writtenTotal = 0;

    while (writtenTotal < bytes && running_.load()) {
        OVERLAPPED ov{};
        ov.hEvent = writeEvent;
        ResetEvent(writeEvent);

        DWORD written = 0;
        BOOL ok = WriteFile(pipe, ptr + writtenTotal, bytes - writtenTotal, &written, &ov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING) {
                return false;
            }
            HANDLE waitHandles[2] = {stopEvent_.get(), writeEvent};
            DWORD w = WaitForMultipleObjects(2, waitHandles, FALSE, 3000);
            if (w != WAIT_OBJECT_0 + 1) {
                CancelIoEx(pipe, &ov);
                return false;
            }
            if (!GetOverlappedResult(pipe, &ov, &written, FALSE)) {
                return false;
            }
        }
        writtenTotal += written;
    }
    return writtenTotal == bytes;
}

bool PipeServer::readExactOverlapped(HANDLE pipe, void* data, DWORD bytes, HANDLE readEvent) {
    BYTE* ptr = static_cast<BYTE*>(data);
    DWORD readTotal = 0;

    while (readTotal < bytes && running_.load()) {
        OVERLAPPED ov{};
        ov.hEvent = readEvent;
        ResetEvent(readEvent);

        DWORD bytesRead = 0;
        BOOL ok = ReadFile(pipe, ptr + readTotal, bytes - readTotal, &bytesRead, &ov);
        if (!ok) {
            DWORD err = GetLastError();
            if (err != ERROR_IO_PENDING) {
                return false;
            }
            HANDLE waitHandles[2] = {stopEvent_.get(), readEvent};
            DWORD w = WaitForMultipleObjects(2, waitHandles, FALSE, INFINITE);
            if (w != WAIT_OBJECT_0 + 1) {
                CancelIoEx(pipe, &ov);
                return false;
            }
            if (!GetOverlappedResult(pipe, &ov, &bytesRead, FALSE)) {
                return false;
            }
        }
        if (bytesRead == 0) {
            return false;
        }
        readTotal += bytesRead;
    }
    return readTotal == bytes;
}

void PipeServer::ioThreadMain() {
    while (running_.load()) {
        UniqueHandle pipe(CreateNamedPipeW(
            fullPipePath_.c_str(),
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            1,
            65536,
            65536,
            0,
            nullptr));

        if (!pipe) {
            WaitForSingleObject(stopEvent_.get(), 500);
            continue;
        }

        UniqueHandle connectEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        OVERLAPPED ovConnect{};
        ovConnect.hEvent = connectEvent.get();

        BOOL connOk = ConnectNamedPipe(pipe.get(), &ovConnect);
        if (!connOk) {
            DWORD err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                HANDLE waitHandles[2] = {stopEvent_.get(), connectEvent.get()};
                DWORD w = WaitForMultipleObjects(2, waitHandles, FALSE, INFINITE);
                if (w != WAIT_OBJECT_0 + 1) {
                    CancelIoEx(pipe.get(), &ovConnect);
                    break;
                }
                DWORD dummy = 0;
                if (!GetOverlappedResult(pipe.get(), &ovConnect, &dummy, FALSE)) {
                    continue;
                }
            } else if (err != ERROR_PIPE_CONNECTED) {
                continue;
            }
        }

        connected_.store(true);

        // Writer thread runs while client is connected so reads & writes never block each other.
        std::atomic<bool> sessionAlive{true};
        UniqueHandle writeEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        std::thread writer([&]() {
            HANDLE waitHandles[2] = {stopEvent_.get(), sendEvent_.get()};
            while (running_.load() && sessionAlive.load()) {
                std::string nextMsg;
                {
                    std::lock_guard<std::mutex> lock(sendMutex_);
                    if (!sendQueue_.empty()) {
                        nextMsg = std::move(sendQueue_.front());
                        sendQueue_.pop_front();
                    }
                }
                if (nextMsg.empty()) {
                    DWORD w = WaitForMultipleObjects(2, waitHandles, FALSE, 100);
                    if (w == WAIT_OBJECT_0) {
                        break;
                    }
                    continue;
                }

                uint32_t len = static_cast<uint32_t>(nextMsg.size());
                if (!writeExactOverlapped(pipe.get(), &len, sizeof(len), writeEvent.get()) ||
                    (!nextMsg.empty() && !writeExactOverlapped(pipe.get(), nextMsg.data(), len, writeEvent.get()))) {
                    sessionAlive.store(false);
                    break;
                }
            }
        });

        UniqueHandle readEvent(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        while (running_.load() && sessionAlive.load()) {
            uint32_t frameLen = 0;
            if (!readExactOverlapped(pipe.get(), &frameLen, sizeof(frameLen), readEvent.get())) {
                break;
            }
            if (frameLen == 0 || frameLen > kMaxFrameBytes) {
                break;
            }
            std::string payload(frameLen, '\0');
            if (!readExactOverlapped(pipe.get(), payload.data(), frameLen, readEvent.get())) {
                break;
            }
            if (onMessage_) {
                onMessage_(payload);
            }
        }

        sessionAlive.store(false);
        SetEvent(sendEvent_.get());
        if (writer.joinable()) {
            writer.join();
        }

        connected_.store(false);
        DisconnectNamedPipe(pipe.get());
        if (onDisconnect_) {
            onDisconnect_();
        }
    }
}

} // namespace wavebridge
