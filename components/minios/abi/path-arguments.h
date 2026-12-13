/**
 * @file path-arguments.h
 * @brief Extra arguments for directory-relative calls on three-register ports.
 */

#ifndef MINIOS_ABI_PATH_ARGUMENTS_H
#define MINIOS_ABI_PATH_ARGUMENTS_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief User parameters copied before resolving the pathname.
 */
struct PathArguments {
    /**
     * @brief Open flags, native stat destination or rename destination pathname.
     */
    uintptr_t value_;

    /**
     * @brief Creation permissions, lookup flags or destination directory descriptor.
     */
    unsigned options_;
};

}  // namespace XOS::MiniOS::Abi

#endif
