/**
 * @file completed-process.h
 * @brief Owns the completed status and any captured standard streams.
 */

#ifndef COMMON_PROCESS_COMPLETED_PROCESS_H
#define COMMON_PROCESS_COMPLETED_PROCESS_H

#include "process.h"

#include <optional>
#include <string>

namespace XOS::Common::Subprocess {

/**
 * @brief Results of successful communication with a completed child.
 */
struct CompletedProcess {
    /**
     * @brief Native exit or termination status.
     */
    Process::ExitStatus status_{};
    /**
     * @brief Captured output bytes, absent when stdout was not piped.
     */
    std::optional<std::string> stdout_;
    /**
     * @brief Captured error bytes, absent when stderr was not piped separately.
     */
    std::optional<std::string> stderr_;

    /**
     * @brief Convert the status to the subprocess return code convention.
     * @return Exit code, or a negative POSIX signal number.
     */
    [[nodiscard]] std::int64_t ReturnCode() const noexcept {
        const auto code = static_cast<std::int64_t>(status_.code_);
        return status_.kind_ == Process::ExitKind::SIGNALED ? -code : code;
    }
};

}  // namespace XOS::Common::Subprocess

#endif  // COMMON_PROCESS_COMPLETED_PROCESS_H
