/**
 * @file io-vector.h
 * @brief Kernel snapshot of a native or compatibility AArch64 iovec entry.
 */

#ifndef MINIOS_PROCESS_IO_VECTOR_H
#define MINIOS_PROCESS_IO_VECTOR_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief One untrusted user memory range copied before descriptor side effects.
 */
struct IoVector {
    /**
     * @brief First user byte, ignored for an empty range.
     */
    uintptr_t address_;
    /**
     * @brief Requested byte count.
     */
    size_t size_;
};

static_assert(sizeof(IoVector) == 16);

class AddressSpace;

/**
 * @brief Stable scatter/gather metadata with a small inline path and noncontiguous overflow.
 */
class IoVectors {
public:

    static constexpr unsigned kLimit       = 1024;
    IoVectors() noexcept                   = default;
    IoVectors(const IoVectors&)            = delete;
    IoVectors& operator=(const IoVectors&) = delete;

    /** @brief Builds one range for the scalar and asynchronous I/O paths. */
    IoVectors(uintptr_t address, size_t size) noexcept {
        local_[0] = {address, size};
    }

    /** @brief Releases all populated metadata frames, including partial imports. */
    ~IoVectors() noexcept {
        if (used_) {
            Release();
        }
    }

    /** @brief Copies a checked user array before any descriptor state changes. */
    [[nodiscard]] int Import(const AddressSpace& space, uintptr_t address, unsigned count) noexcept;

    /** @brief Returns one validated index in the retained snapshot. */
    [[nodiscard]] const IoVector& operator[](unsigned index) const noexcept {
        return used_ ? pages_[index / kEntries][index % kEntries] : local_[index];
    }

private:

    void                      Release() noexcept;
    static constexpr unsigned kEntries = 4096 / sizeof(IoVector);
    IoVector                  local_[8];
    IoVector*                 pages_[kLimit / kEntries];
    unsigned                  used_ = 0;
};

/**
 * @brief Copies one terminal record or datagram without consuming a second record.
 * @param space User address space.
 * @param vectors Borrowed kernel snapshot.
 * @param entries Number of vectors.
 * @param input Readable kernel record.
 * @param length Byte count to copy.
 * @return True if the destinations were usable.
 */
[[nodiscard]] bool ScatterInput(
    AddressSpace&    space,
    const IoVectors& vectors,
    unsigned         entries,
    const uint8_t*   input,
    size_t           length) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
