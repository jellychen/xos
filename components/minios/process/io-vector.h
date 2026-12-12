/**
 * @file io-vector.h
 * @brief Kernel snapshot of a native or Linux AArch64 iovec entry.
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
 * @brief Copies one terminal record or datagram without consuming a second record.
 * @param space User address space.
 * @param vectors Borrowed kernel snapshot.
 * @param entries Number of vectors.
 * @param input Readable kernel record.
 * @param length Byte count to copy.
 * @return True if the destinations were usable.
 */
[[nodiscard]] bool ScatterInput(
    AddressSpace&   space,
    const IoVector* vectors,
    unsigned        entries,
    const uint8_t*  input,
    size_t          length) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
