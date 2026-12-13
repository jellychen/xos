/**
 * @file io-vector.h
 * @brief Kernel snapshot of a native or compatibility iovec entry.
 */

#ifndef MINIOS_PROCESS_IO_VECTOR_H
#define MINIOS_PROCESS_IO_VECTOR_H

#include "abi/syscall.h"
#include "kernel/frame-allocator.h"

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

static_assert(sizeof(IoVector) == 2 * sizeof(uintptr_t));

class AddressSpace;

/**
 * @brief Stable scatter/gather metadata with a small inline path and noncontiguous overflow.
 */
class IoVectors {
public:

    /**
     * @brief Maximum vectors accepted in a single operation.
     */
    static constexpr unsigned kLimit       = 1024;
    IoVectors() noexcept                   = default;
    IoVectors(const IoVectors&)            = delete;
    IoVectors& operator=(const IoVectors&) = delete;

    /**
     * @brief Builds one range for the scalar and asynchronous I/O paths.
     */
    IoVectors(uintptr_t address, size_t size) noexcept {
        local_[0] = {address, size};
    }

    /**
     * @brief Releases all populated metadata frames, including partial imports.
     */
    ~IoVectors() noexcept {
        if (used_) {
            Release();
        }
    }

    /**
     * @brief Copies a checked user array before any descriptor state changes.
     */
    [[nodiscard]] int Import(const AddressSpace& space, uintptr_t address, unsigned count) noexcept;

    /**
     * @brief Retains native vector metadata before any user buffer can overwrite it.
     * @param address Start of the complete, range-checked array.
     * @param count Number of native-width entries.
     * @param read Checked copy from user memory into kernel storage.
     * @return Zero or a negative error. Partial allocations stay owned by this snapshot.
     */
    [[nodiscard]] int Capture(uintptr_t address, unsigned count, auto read) noexcept {
        if (count > kLimit || used_) {
            return -Abi::kInvalid;
        }

        const auto bytes = count * sizeof(IoVector);
        if (bytes <= sizeof(local_)) {
            return read(local_, address, bytes) ? 0 : -Abi::kFault;
        }
        while (count) {
            const auto frame = ClaimKernelFrame();
            if (!frame) {
                return -Abi::kNoMemory;
            }

            auto* page           = new (reinterpret_cast<void*>(frame)) IoVector[kEntries];
            pages_[used_++]      = page;
            const unsigned chunk = count < kEntries ? count : kEntries;
            if (!read(page, address, chunk * sizeof(IoVector))) {
                return -Abi::kFault;
            }
            address += chunk * sizeof(IoVector);
            count -= chunk;
        }
        return 0;
    }

    /**
     * @brief Advance a fresh receive snapshot past bytes already delivered to the caller.
     */
    void Skip(unsigned count, size_t bytes) noexcept {
        for (unsigned i = 0; i < count && bytes; ++i) {
            auto&        span = used_ ? pages_[i / kEntries][i % kEntries] : local_[i];
            const size_t part = span.size_ < bytes ? span.size_ : bytes;
            span.address_ += part;
            span.size_ -= part;
            bytes -= part;
        }
    }

    /**
     * @brief Returns one validated index in the retained snapshot.
     */
    [[nodiscard]] const IoVector& operator[](unsigned index) const noexcept {
        return used_ ? pages_[index / kEntries][index % kEntries] : local_[index];
    }

private:

    void Release() noexcept {
        while (used_) {
            ReleaseKernelFrame(reinterpret_cast<uintptr_t>(pages_[--used_]));
        }
    }

    /**
     * @brief Number of vector records fitting in one page.
     */
    static constexpr unsigned kEntries = 4096 / sizeof(IoVector);

    /**
     * @brief Inline storage avoiding allocation for short vector lists.
     */
    IoVector local_[8];

    /**
     * @brief Overflow pages used for larger vector lists.
     */
    IoVector* pages_[kLimit / kEntries];

    /**
     * @brief Number of allocated pages requiring release.
     */
    unsigned used_ = 0;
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
