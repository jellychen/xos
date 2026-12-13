/**
 * @file positioned-io.h
 * @brief Extra arguments for native ports with three syscall argument registers.
 */

#ifndef MINIOS_ABI_POSITIONED_IO_H
#define MINIOS_ABI_POSITIONED_IO_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief Native-width transfer parameters copied before accessing the data buffer.
 */
struct PositionedIo {
    /**
     * @brief Requested number of bytes in the caller's buffer.
     */
    size_t count_;

    /**
     * @brief Absolute byte offset independent of the shared open description.
     */
    intptr_t offset_;
};

}  // namespace XOS::MiniOS::Abi

#endif
