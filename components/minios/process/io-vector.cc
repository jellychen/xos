/**
 * @file io-vector.cc
 * @brief Transactional scatter copy for a single input record.
 */

#include "process/io-vector.h"

#include "abi/syscall.h"
#include "arch/arm64/mmu.h"
#include "kernel/frame-allocator.h"
#include "user/include/sys/uio.h"

namespace XOS::MiniOS::Detail {

static_assert(IOV_MAX == IoVectors::kLimit);

/**
 * @brief Copies ordinary vectors on the stack, growing to four metadata pages as needed.
 * @return Zero or a negative errno. The owner cleans up on every return path.
 */
int IoVectors::Import(const AddressSpace& space, uintptr_t address, unsigned count) noexcept {
    if (count > kLimit || used_) {
        return -Abi::kInvalid;
    }
    const auto bytes = count * sizeof(IoVector);
    if (bytes <= sizeof(local_)) {
        return space.Read(local_, address, bytes) ? 0 : -Abi::kFault;
    }
    if (!space.Allows(address, bytes, MemoryAccess::READ_ONLY)) {
        return -Abi::kFault;
    }
    while (count) {
        const auto frame = ClaimKernelFrame();
        if (!frame) {
            return -Abi::kNoMemory;
        }
        auto* page           = new (reinterpret_cast<void*>(frame)) IoVector[kEntries];
        pages_[used_++]      = page;
        const unsigned chunk = count < kEntries ? count : kEntries;
        if (!space.Read(page, address, chunk * sizeof(IoVector))) {
            return -Abi::kFault;
        }
        address += chunk * sizeof(IoVector);
        count -= chunk;
    }
    return 0;
}

/** @brief Returns borrowed frames after completing or parking a transfer. */
void IoVectors::Release() noexcept {
    while (used_) {
        ReleaseKernelFrame(reinterpret_cast<uintptr_t>(pages_[--used_]));
    }
}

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
