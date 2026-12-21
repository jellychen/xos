/**
 * @file address-space.h
 * @brief Checked access to the foreground mapping active during a serialized syscall.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_ADDRESS_SPACE_H
#define MINIOS_PROCESS_FOREGROUND_ADDRESS_SPACE_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Stateless view of the active user image. Never retain across a context switch.
 */
class AddressSpace {
public:

    /**
     * @brief Copies a complete range from the active address space.
     * @param target Kernel buffer.
     * @param source First user byte.
     * @param size Bytes to import.
     * @return False without copying if any page is inaccessible.
     */
    [[nodiscard]] bool Read(void* target, uintptr_t source, size_t size) const noexcept;

    /**
     * @brief Checks or writes a foreground output range before consuming a message.
     * @param target First user byte.
     * @param source Kernel buffer, or null to check only.
     * @param size Bytes to publish.
     * @return True when every destination page is writable.
     */
    [[nodiscard]] bool WriteDirect(uintptr_t target, const void* source, size_t size)
        const noexcept;

    /**
     * @brief Publishes a result into an already installed foreground image.
     * @param target First user byte.
     * @param source Kernel bytes to copy.
     * @param size Length of the complete record.
     * @return True when the destination was writable.
     */
    [[nodiscard]] bool Write(uintptr_t target, const void* source, size_t size) const noexcept {
        return WriteDirect(target, source, size);
    }

    /**
     * @brief Checks a whole user destination before a transfer commits.
     * @param target First user byte.
     * @param size Number of writable bytes.
     * @return True when all pages permit writing.
     */
    [[nodiscard]] bool PrepareWrite(uintptr_t target, size_t size) const noexcept {
        return WriteDirect(target, nullptr, size);
    }
};

}  // namespace XOS::MiniOS::Detail

#endif
