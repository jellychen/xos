/**
 * @file buffer-owner.h
 * @brief Stores an adopted allocation and its binary payload offset.
 */

#ifndef COMPONENTS_VAL_BUFFER_OWNER_H
#define COMPONENTS_VAL_BUFFER_OWNER_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace XOS::Val::Detail {

/** @brief Owns a received byte allocation whose Val payload can begin after its prefix. */
struct BufferOwner {
    /** @brief Original byte allocation. */
    std::vector<std::uint8_t> bytes_;
    /** @brief Offset of the first logical buffer byte. */
    std::size_t offset_;
};

}  // namespace XOS::Val::Detail

#endif  // COMPONENTS_VAL_BUFFER_OWNER_H
