/**
 * @file foreground-mapping.h
 * @brief Extra descriptor mapping arguments for the three-register foreground ABI.
 */

#ifndef MINIOS_ABI_FOREGROUND_MAPPING_H
#define MINIOS_ABI_FOREGROUND_MAPPING_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

/**
 * @brief Passed in place of the anonymous mapping mode for descriptor-backed views.
 */
struct ForegroundMapping {
    /**
     * @brief Page-aligned byte position within the open object.
     */
    uintptr_t offset_;

    /**
     * @brief Descriptor to resolve while the caller still owns its descriptor table.
     */
    int descriptor_;

    /**
     * @brief Shared view or private copy.
     */
    unsigned mode_;
};

}  // namespace XOS::MiniOS::Abi

#endif
