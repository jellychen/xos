/**
 * @file position.cc
 * @brief Reports the absence of a default service on portable-only builds.
 */

#include "../backend.h"

namespace XOS::Location::Detail {

/**
 * @brief Report that the build needs a caller-supplied position source.
 * @param options Unused system preferences.
 * @param deadline Unused waiting budget.
 * @param stop Unused cancellation observer.
 * @return An unsupported source error.
 */
PositionResult
GetSystemPosition(const RequestOptions& options, Deadline deadline, const Cancellation& stop) {
    static_cast<void>(options);
    static_cast<void>(deadline);
    static_cast<void>(stop);
    return PositionResult::Failure(Error::UNSUPPORTED);
}

/**
 * @brief Leave runtime system status unknown on portable-only builds.
 * @param status Snapshot without any native runtime state.
 */
void QuerySystemStatus(LocationStatus& status) {
    static_cast<void>(status);
}

}  // namespace XOS::Location::Detail
