/**
 * @file unsupported.cc
 * @brief Reports unavailable system clipboard access on targets without a provider.
 */

#include "native.h"

namespace XOS::Clipboard::Detail {

/**
 * @brief Report the absence of a system clipboard provider.
 * @param mime Unused requested format.
 * @return An operation_not_supported error.
 */
ReadResult ReadNative(std::string_view /*mime*/) {
    return ReadResult::Failure(std::make_error_code(std::errc::operation_not_supported));
}

/**
 * @brief Report that no provider can publish a system clipboard item.
 * @param data Unused clipboard data.
 * @return An operation_not_supported error.
 */
std::error_code WriteNative(const Data& /*data*/) {
    return std::make_error_code(std::errc::operation_not_supported);
}

}  // namespace XOS::Clipboard::Detail
