/**
 * @file entropy.cc
 * @brief Validation and copyout for native and compatibility entropy requests.
 */

#include "process/entropy.h"

#include "abi/syscall.h"
#include "drivers/virtio-rng.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Validates user memory, reads real entropy and copies only initialized bytes.
 * @param space Calling address space.
 * @param output User buffer address.
 * @param length Requested byte count.
 * @param wait Whether the entropy source can block.
 * @param exact Whether a partial read must fail without altering user memory.
 * @return Actual byte count, or a negated ABI error.
 */
int CopyEntropyToUser(
    AddressSpace& space,
    uintptr_t     output,
    size_t        length,
    bool          wait,
    bool          exact) noexcept {
    using namespace Abi;

    uint8_t bytes[256];
    if (exact && length > sizeof(bytes)) {
        return -kIo;
    }

    const size_t count = length < sizeof(bytes) ? length : sizeof(bytes);
    if (!space.Allows(output, count, MemoryAccess::READ_WRITE)) {
        return -kFault;
    }

    const int read = ReadEntropy(bytes, count, wait);
    if (read < 0) {
        return read;
    }
    if (exact && static_cast<size_t>(read) != count) {
        return -kIo;
    }

    return space.Write(output, bytes, read) ? read : -kFault;
}

}  // namespace XOS::MiniOS::Detail
