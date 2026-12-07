/**
 * @file shared-memory-handle.cc
 * @brief Releases native handles owned by shared-memory transfers.
 */

#include "shared-memory-handle.h"

#include <limits>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace XOS::Common {

/**
 * @brief Store an adopted native handle.
 * @param handle Native handle or invalid_.
 */
SharedMemoryHandle::SharedMemoryHandle(Native handle) noexcept : handle_(handle) {
}

/**
 * @brief Release acquired native resources.
 */
SharedMemoryHandle::~SharedMemoryHandle() {
    Reset();
}

/**
 * @brief Transfer the native handle, disarming the original owner.
 * @param other Handle to move from.
 */
SharedMemoryHandle::SharedMemoryHandle(SharedMemoryHandle&& other) noexcept
    : handle_(other.Release()) {
}

/**
 * @brief Release the previous handle and transfer ownership.
 * @param other Handle to move from.
 * @return This instance.
 */
SharedMemoryHandle& SharedMemoryHandle::operator=(SharedMemoryHandle&& other) noexcept {
    if (this != &other) {
        Reset();
        handle_ = other.Release();
    }
    return *this;
}

/**
 * @brief Normalize native invalid values and adopt a caller-owned handle.
 * @param handle Native descriptor or Windows handle.
 * @return New owner.
 */
SharedMemoryHandle SharedMemoryHandle::Adopt(Native handle) noexcept {
#ifdef _WIN32
    return SharedMemoryHandle(handle == 0 ? invalid_ : handle);
#else
    if (handle < 0 || handle > std::numeric_limits<int>::max()) {
        return {};
    }
    return SharedMemoryHandle(handle);
#endif
}

/**
 * @brief Check the handle sentinel.
 * @return True when this instance owns a native handle.
 */
SharedMemoryHandle::operator bool() const noexcept {
    return handle_ != invalid_;
}

/**
 * @brief Borrow the existing local native handle.
 * @return Process-local value, or invalid_.
 */
SharedMemoryHandle::Native SharedMemoryHandle::Get() const noexcept {
    return handle_;
}

/**
 * @brief Disarm the owner and transfer the close responsibility.
 * @return Former local handle.
 */
SharedMemoryHandle::Native SharedMemoryHandle::Release() noexcept {
    return std::exchange(handle_, invalid_);
}

/**
 * @brief Close an acquired native handle exactly once.
 */
void SharedMemoryHandle::Reset() noexcept {
    if (!*this) {
        return;
    }
    const auto handle = Release();
#ifdef _WIN32
    CloseHandle(reinterpret_cast<HANDLE>(handle));
#else
    close(static_cast<int>(handle));
#endif
}

}  // namespace XOS::Common
