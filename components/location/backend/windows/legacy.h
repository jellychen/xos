/**
 * @file legacy.h
 * @brief Declares the Win32 COM location provider used when WinRT is unavailable.
 */

#ifndef XOS_LOCATION_BACKEND_WINDOWS_LEGACY_H
#define XOS_LOCATION_BACKEND_WINDOWS_LEGACY_H

#include "../backend.h"

namespace XOS::Location::Detail {

/**
 * @brief Read a position through the Win32 location provider.
 * @param options Accuracy and cache preferences.
 * @param deadline End of the total request budget.
 * @param stop Shared cancellation handle.
 * @return Fix or a Win32 provider failure.
 */
[[nodiscard]] PositionResult GetLegacyWindowsPosition(
    const RequestOptions& options,
    Deadline              deadline,
    const Cancellation&   stop);

/**
 * @brief Inspect the Win32 provider without requesting location permission.
 * @param status Runtime status snapshot.
 */
void QueryLegacyWindowsStatus(LocationStatus& status);

}  // namespace XOS::Location::Detail

#endif  // XOS_LOCATION_BACKEND_WINDOWS_LEGACY_H
