/**
 * @file unsupported.cc
 * @brief Keeps modal requests callable on targets without a blocking dialog API.
 */

#include "native.h"

namespace XOS::FileSelector::Detail {

/**
 * @brief Report the absence of a synchronous picker without accessing the filesystem.
 * @param mode Unavailable selection mode.
 * @param options Unused validated settings.
 * @return An operation_not_supported error.
 */
Selection SelectNative(Mode mode, const Options& options) {
    static_cast<void>(mode);
    static_cast<void>(options);
    return Fail(std::errc::operation_not_supported);
}

}
