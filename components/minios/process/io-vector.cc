/**
 * @file io-vector.cc
 * @brief Transactional scatter copy for a single input record.
 */

#include "process/io-vector.h"

#include "arch/arm64/mmu.h"

namespace XOS::MiniOS::Detail {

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
    AddressSpace&   space,
    const IoVector* vectors,
    unsigned        entries,
    const uint8_t*  input,
    size_t          length) noexcept {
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
