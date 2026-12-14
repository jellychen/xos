/**
 * @file environment.h
 * @brief Declares the platform lookup used after name validation.
 */

#ifndef XOS_ENV_PLATFORM_ENVIRONMENT_H
#define XOS_ENV_PLATFORM_ENVIRONMENT_H

#include "../env.h"

namespace XOS::Env::Detail {

/**
 * @brief Publishes a status when requested and adapts it to a success flag.
 * @param status Optional borrowed output or null to discard the status.
 * @param result Outcome of the current operation.
 * @return True only on success.
 */
inline bool Report(Status* status, Status result) noexcept {
    if (status) {
        *status = result;
    }
    return result == Status::OK;
}

/**
 * @brief Reads a validated name while the process environment is stable.
 * @param name Borrowed name without NUL or '='.
 * @param status Optional output for the operation status. Null discards it.
 * @return Owned value or nullopt on lookup failure.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> Read(std::string_view name, Status* status);

/**
 * @brief Copies the native environment under the caller lock.
 * @param status Optional output for the operation status. Null discards it.
 * @return Owned entries or nullopt when unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<Environment> Snapshot(Status* status);

/**
 * @brief Applies a validated change under the caller lock.
 * @param name Borrowed nonempty variable name without NUL or equals signs.
 * @param value Borrowed text without NUL. Null removes the variable.
 * @param overwrite False to reject insertion when the key already exists.
 * @return Operation status including conflicts and native failures.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Status Write(std::string_view name, const std::string_view* value, bool overwrite);

}  // namespace XOS::Env::Detail

#endif  // XOS_ENV_PLATFORM_ENVIRONMENT_H
