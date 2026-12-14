/**
 * @file failure-tests.cc
 * @brief Simulates native failures without changing the host environment.
 */

#include "../../components/env/platform/environment.h"

namespace XOS::Env::Detail {

/**
 * @brief Number of successful removals allowed before the next simulated failure.
 */
static int remainingWrites = 0;

/**
 * @brief Simulates a failed native lookup.
 * @param name Unused validated name.
 * @param status Optional output or null to discard the status.
 * @return No value because the lookup failed.
 */
std::optional<std::string> Read([[maybe_unused]] std::string_view name, Status* status) {
    Report(status, Status::SYSTEM_ERROR);
    return std::nullopt;
}

/**
 * @brief Supplies two entries so the second deletion can fail independently.
 * @param status Optional output or null to discard the status.
 * @return Owned test entries.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
std::optional<Environment> Snapshot(Status* status) {
    Report(status, Status::OK);
    return Environment{
        {"A", "1"},
        {"B", "2"}
    };
}

/**
 * @brief Fails writes after the configured success count.
 * @param name Unused validated key.
 * @param value Unused borrowed value or null for deletion.
 * @param overwrite Unused replacement policy.
 * @return Success while writes remain or a simulated native error.
 */
Status Write(
    [[maybe_unused]] std::string_view        name,
    [[maybe_unused]] const std::string_view* value,
    [[maybe_unused]] bool                    overwrite) {
    if (remainingWrites == 0) {
        return Status::SYSTEM_ERROR;
    }
    --remainingWrites;
    return Status::OK;
}

}  // namespace XOS::Env::Detail

/**
 * @brief Distinguishes lookup failure, failed deletion and partial cleanup.
 * @return Zero if the public API retains the correct failure status.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
int main() {
    using namespace XOS::Env;

    /*
     * A fallback value must not hide a native failure.
     */
    Status status = Status::OK;
    if (GetOr("A", "default", &status) != "default" || status != Status::SYSTEM_ERROR ||
        Set("A", "1", &status) || status != Status::SYSTEM_ERROR || Clear(&status) ||
        status != Status::SYSTEM_ERROR) {
        return 1;
    }

    /*
     * Only a failure after a successful deletion counts as partial cleanup.
     */
    Detail::remainingWrites = 1;
    return Clear(&status) || status != Status::PARTIAL_CLEAR;
}
