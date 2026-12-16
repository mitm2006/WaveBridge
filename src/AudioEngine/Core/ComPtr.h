#pragma once

#include <windows.h>
#include <objbase.h>
#include <avrt.h>
#include <wrl/client.h>

#include <utility>

namespace wavebridge {

using Microsoft::WRL::ComPtr;

/**
 * @brief RAII wrapper for Win32 HANDLEs.
 */
class UniqueHandle {
public:
    UniqueHandle() noexcept = default;
    explicit UniqueHandle(HANDLE handle) noexcept : handle_(handle) {}
    ~UniqueHandle() { reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) noexcept : handle_(other.release()) {}
    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }

    HANDLE get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }

    HANDLE release() noexcept {
        HANDLE h = handle_;
        handle_ = nullptr;
        return h;
    }

    void reset(HANDLE newHandle = nullptr) noexcept {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
        handle_ = newHandle;
    }

private:
    HANDLE handle_ = nullptr;
};

/**
 * @brief RAII wrapper for CoInitializeEx / CoUninitialize.
 */
class CoInitGuard {
public:
    explicit CoInitGuard(DWORD coInit = COINIT_MULTITHREADED) noexcept {
        hr_ = CoInitializeEx(nullptr, coInit);
        needsUninit_ = SUCCEEDED(hr_);
    }

    ~CoInitGuard() {
        if (needsUninit_) {
            CoUninitialize();
        }
    }

    CoInitGuard(const CoInitGuard&) = delete;
    CoInitGuard& operator=(const CoInitGuard&) = delete;

    HRESULT result() const noexcept { return hr_; }
    bool succeeded() const noexcept { return SUCCEEDED(hr_) || hr_ == RPC_E_CHANGED_MODE; }

private:
    HRESULT hr_ = E_FAIL;
    bool needsUninit_ = false;
};

/**
 * @brief RAII wrapper for CoTaskMemFree-allocated buffers (e.g. WAVEFORMATEX*).
 */
template <typename T>
class CoTaskMemPtr {
public:
    CoTaskMemPtr() noexcept = default;
    explicit CoTaskMemPtr(T* ptr) noexcept : ptr_(ptr) {}
    ~CoTaskMemPtr() { reset(); }

    CoTaskMemPtr(const CoTaskMemPtr&) = delete;
    CoTaskMemPtr& operator=(const CoTaskMemPtr&) = delete;

    CoTaskMemPtr(CoTaskMemPtr&& other) noexcept : ptr_(other.release()) {}
    CoTaskMemPtr& operator=(CoTaskMemPtr&& other) noexcept {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }

    T* get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    T** put() noexcept {
        reset();
        return &ptr_;
    }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

    T* release() noexcept {
        T* p = ptr_;
        ptr_ = nullptr;
        return p;
    }

    void reset(T* p = nullptr) noexcept {
        if (ptr_) {
            CoTaskMemFree(ptr_);
        }
        ptr_ = p;
    }

private:
    T* ptr_ = nullptr;
};

/**
 * @brief RAII wrapper for MMCSS "Pro Audio" real-time thread priority boost.
 */
class MmcssThreadGuard {
public:
    explicit MmcssThreadGuard(const wchar_t* taskName = L"Pro Audio") noexcept {
        DWORD taskIndex = 0;
        avrtHandle_ = AvSetMmThreadCharacteristicsW(taskName, &taskIndex);
    }

    ~MmcssThreadGuard() {
        if (avrtHandle_ != nullptr) {
            AvRevertMmThreadCharacteristics(avrtHandle_);
        }
    }

    MmcssThreadGuard(const MmcssThreadGuard&) = delete;
    MmcssThreadGuard& operator=(const MmcssThreadGuard&) = delete;

    bool active() const noexcept { return avrtHandle_ != nullptr; }

private:
    HANDLE avrtHandle_ = nullptr;
};

} // namespace wavebridge
