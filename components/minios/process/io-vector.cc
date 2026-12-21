/**
 * @file io-vector.cc
 * @brief Transactional scatter copy for a single input record.
 */

#include "process/io-vector.h"

#include "abi/syscall.h"
#if defined(MINIOS_FOREGROUND_USER)
#include "process/foreground/address-space.h"
#else
#include "arch/arm64/mmu.h"
#endif
#include "kernel/frame-allocator.h"
#include "user/include/sys/uio.h"

namespace XOS::MiniOS::Detail {

static_assert(IOV_MAX == IoVectors::kLimit);

#if defined(MINIOS_FOREGROUND_USER)
/**
 * @brief Captures native-width vectors before touching any receive buffer.
 * @param space Installed user mapping.
 * @param address Start of the vector table.
 * @param count Number of entries, bounded before calculating the array size.
 * @return Zero or a negative error with partial allocations retained by this snapshot.
 */
int IoVectors::Import(const AddressSpace& space, uintptr_t address, unsigned count) noexcept {
    if (count > kLimit || count * sizeof(IoVector) > UINTPTR_MAX - address) {
        return -Abi::kInvalid;
    }
    return Capture(address, count, [&](void* target, uintptr_t source, size_t size) {
        return space.Read(target, source, size);
    });
}
#else
/**
 * @brief Copies ordinary vectors on the stack, growing to four metadata pages as needed.
 * @return Zero or a negative errno. The owner cleans up on every return path.
 */
int IoVectors::Import(const AddressSpace& space, uintptr_t address, unsigned count) noexcept {
    if (count > kLimit || used_) {
        return -Abi::kInvalid;
    }
    const auto bytes = count * sizeof(IoVector);
    if (bytes > sizeof(local_) && !space.Allows(address, bytes, MemoryAccess::READ_ONLY)) {
        return -Abi::kFault;
    }
    return Capture(address, count, [&](void* output, uintptr_t source, size_t length) {
        return space.Read(output, source, length);
    });
}

#endif

/**
 * @brief Validates and resolves all destination pages before copying any bytes.
 * @param space Owner of the destination addresses.
 * @param vectors Stable vector snapshot.
 * @param entries Array length.
 * @param input Kernel source bytes.
 * @param length Valid record prefix, capped at the aggregate request size.
 * @return True when the entire prefix reached user memory.
 */
bool ScatterInput(
    AddressSpace&    space,
    const IoVectors& vectors,
    unsigned         entries,
    const uint8_t*   input,
    size_t           length) noexcept {
    for (unsigned phase = 0; phase < 2; ++phase) {
        size_t offset = 0;
        for (unsigned i = 0; i < entries && offset < length; ++i) {
            const auto&  vector = vectors[i];
            const size_t part   = vector.size_ < length - offset ? vector.size_ : length - offset;
            if (!part) {
                continue;
            }
            if (phase == 0 ? !space.PrepareWrite(vector.address_, part)
                           : !space.WriteDirect(vector.address_, input + offset, part)) {
                return false;
            }
            offset += part;
        }
        if (offset != length) {
            return false;
        }
    }
    return true;
}

}  // namespace XOS::MiniOS::Detail
