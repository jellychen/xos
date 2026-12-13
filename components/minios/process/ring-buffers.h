/**
 * @file ring-buffers.h
 * @brief Process-scoped ownership of registered I/O pages.
 */

#ifndef MINIOS_PROCESS_RING_BUFFERS_H
#define MINIOS_PROCESS_RING_BUFFERS_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

struct Process;
struct BufferPins;

/**
 * @brief Two sparse index pages address up to 1024 registered vectors per ring.
 */
class RingBuffers {
public:

    /**
     * @brief Pins an entire vector set, rolling back all pins on failure.
     * @param owner Process supplying writable mappings.
     * @param address User iovec array.
     * @param count Number of vectors.
     * @return Zero or negative error.
     */
    [[nodiscard]] int Register(Process& owner, uintptr_t address, size_t count) noexcept;

    /**
     * @brief Checks both the selected byte range and its original frame identities.
     * @param owner Submitting process.
     * @param index Registration index.
     * @param address Start of requested subrange.
     * @param length Number of bytes.
     * @return True only for a valid subrange of the original writable mapping.
     */
    [[nodiscard]] bool
    Contains(const Process& owner, unsigned index, uintptr_t address, size_t length) const noexcept;

    /**
     * @brief Drops the owner link, frame references and index pages.
     */
    void Release() noexcept;

    /**
     * @brief Returns the registration owner or null for an empty table.
     */
    [[nodiscard]] Process* Owner() const noexcept {
        return owner_;
    }

private:

    /**
     * @brief Registration owner and reverse index for exit and image replacement.
     */
    Process* owner_;

    /**
     * @brief Next registration in the owner list.
     */
    RingBuffers* next_;

    /**
     * @brief Slot referencing this registration in the owner list.
     */
    RingBuffers** link_;

    /**
     * @brief Lazily allocated index pages pointing to the first pin chunk of each buffer.
     */
    BufferPins** pages_[2];

    /**
     * @brief Number of registered buffer ranges.
     */
    unsigned count_;
};

}  // namespace XOS::MiniOS::Detail

#endif
