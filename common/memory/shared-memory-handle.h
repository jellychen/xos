/**
 * @file shared-memory-handle.h
 * @brief Owns a native shared-memory capability during transfer.
 */

#ifndef COMMON_MEMORY_SHARED_MEMORY_HANDLE_H
#define COMMON_MEMORY_SHARED_MEMORY_HANDLE_H

#include <cstdint>

namespace XOS::Common {

/**
 * @brief Move-only owner of a local shared-memory handle or descriptor.
 * @details Native values are process-local. Transfer a duplicate through an OS-supported
 *          channel before adopting the recipient's value.
 */
class SharedMemoryHandle final {
public:

    /**
     * @brief Integer representation of a POSIX descriptor or a Windows HANDLE.
     */
    using Native = std::intptr_t;

    /**
     * @brief Sentinel for an invalid or released handle.
     */
    static constexpr Native invalid_ = -1;

    /**
     * @brief Construct an empty owner.
     */
    SharedMemoryHandle() noexcept = default;

    /**
     * @brief Close any owned native handle.
     */
    ~SharedMemoryHandle();

    /**
     * @brief Transfer ownership from another handle.
     * @param other Owner to move from.
     */
    SharedMemoryHandle(SharedMemoryHandle&& other) noexcept;

    /**
     * @brief Close an existing handle and take ownership from another instance.
     * @param other Owner to move from.
     * @return This instance.
     */
    SharedMemoryHandle& operator=(SharedMemoryHandle&& other) noexcept;

    /**
     * @brief Adopt ownership of a descriptor or handle in this process.
     * @param handle Native value obtained from an OS creation or transfer operation.
     * @return New owner that closes the handle on destruction.
     * @pre A valid value refers to an owned handle appropriate for the platform's close API.
     */
    [[nodiscard]] static SharedMemoryHandle Adopt(Native handle) noexcept;

    /**
     * @brief Check whether this object owns a handle.
     * @return True when valid.
     */
    [[nodiscard]] explicit operator bool() const noexcept;

    /**
     * @brief Borrow the native value for a transfer or mapping operation.
     * @return Process-local value, or invalid_ when empty. The caller must not close it.
     */
    [[nodiscard]] Native Get() const noexcept;

    /**
     * @brief Give ownership of the native handle to the caller.
     * @return Former native value, or invalid_ when empty.
     */
    [[nodiscard]] Native Release() noexcept;

private:

    /**
     * @brief Store an already owned handle.
     * @param handle Native value to close on destruction.
     */
    explicit SharedMemoryHandle(Native handle) noexcept;

    /**
     * @brief Close the native handle if valid and reset this owner.
     */
    void Reset() noexcept;

    /**
     * @brief Locally owned handle or invalid_.
     */
    Native handle_ = invalid_;
};

}  // namespace XOS::Common

#endif  // COMMON_MEMORY_SHARED_MEMORY_HANDLE_H
