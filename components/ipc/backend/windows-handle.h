/**
 * @file windows-handle.h
 * @brief Owns a Win32 handle used by the local IPC backend.
 */

#ifndef XOS_IPC_BACKEND_WINDOWS_HANDLE_H
#define XOS_IPC_BACKEND_WINDOWS_HANDLE_H

#include <utility>

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif
#include <windows.h>

namespace XOS::Ipc::Detail {

/**
 * @brief Move-only owner of a handle released with CloseHandle.
 */
class Handle final {
public:

    /**
     * @brief Takes ownership of a Win32 handle.
     * @param handle Object handle, or a null or invalid sentinel.
     */
    explicit Handle(HANDLE handle = nullptr) noexcept
        : handle_(handle == INVALID_HANDLE_VALUE ? nullptr : handle) {
    }

    /**
     * @brief Transfers a handle.
     * @param other Source, left empty.
     */
    Handle(Handle&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {
    }

    /**
     * @brief Replaces a handle.
     * @param other Source, left empty when distinct.
     * @return This owner.
     */
    Handle& operator=(Handle&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    /**
     * @brief Closes the owned handle.
     */
    ~Handle() {
        Reset();
    }

    /**
     * @brief Borrows the handle.
     * @return Native handle, or null if empty.
     */
    [[nodiscard]] HANDLE Get() const noexcept {
        return handle_;
    }

    /**
     * @brief Closes the handle and leaves this owner empty.
     */
    void Reset() noexcept {
        if (handle_) {
            CloseHandle(std::exchange(handle_, nullptr));
        }
    }

private:

    /**
     * @brief Owned native handle or null.
     */
    HANDLE handle_;
};

}  // namespace XOS::Ipc::Detail

#endif  // XOS_IPC_BACKEND_WINDOWS_HANDLE_H
