/**
 * @file subprocess-error.h
 * @brief Records a subprocess failure and any output observed before it.
 */

#ifndef COMMON_PROCESS_SUBPROCESS_ERROR_H
#define COMMON_PROCESS_SUBPROCESS_ERROR_H

#include "completed-process.h"

namespace XOS::Common::Subprocess {

/**
 * @brief Errors specific to the subprocess convenience API.
 */
enum class Errc {
    /**
     * @brief A checked command exited nonzero or was terminated by a signal.
     */
    CHILD_FAILED = 1,
};

/**
 * @brief Construct a typed error for a subprocess-specific condition.
 * @param error Subprocess error selector.
 * @return Error code in the subprocess category.
 */
[[nodiscard]] std::error_code MakeError(Errc error) noexcept;

/**
 * @brief Failure returned by the synchronous subprocess helpers.
 */
struct RunError {
    /**
     * @brief Launch, communication, timeout or checked-exit error.
     */
    std::error_code code_;
    /**
     * @brief Status when available, including for a checked nonzero exit.
     */
    std::optional<Process::ExitStatus> status_;
    /**
     * @brief Captured stdout up to the failure, when requested.
     */
    std::optional<std::string> stdout_;
    /**
     * @brief Captured stderr up to the failure, when requested separately.
     */
    std::optional<std::string> stderr_;
};

}  // namespace XOS::Common::Subprocess

#endif  // COMMON_PROCESS_SUBPROCESS_ERROR_H
