/**
 * @file subprocess-run-options.h
 * @brief Controls synchronous subprocess execution and capture.
 */

#ifndef COMMON_PROCESS_SUBPROCESS_RUN_OPTIONS_H
#define COMMON_PROCESS_SUBPROCESS_RUN_OPTIONS_H

#include "subprocess-options.h"
#include "../time/deadline.h"

#include <optional>
#include <string_view>

namespace XOS::Common::Subprocess {

/**
 * @brief Options used by Run and its convenience wrappers.
 */
struct RunOptions {
    /**
     * @brief Options applied when launching the child.
     */
    Options launch_;
    /**
     * @brief Borrowed bytes sent to standard input. Presence requests a pipe, even when empty.
     */
    std::optional<std::string_view> input_;
    /**
     * @brief Maximum communication time after starting the child, or no limit.
     */
    std::optional<Deadline::Duration> timeout_;
    /**
     * @brief Capture both output streams separately.
     */
    bool capture_output_ = false;
    /**
     * @brief Report a nonzero exit or signal termination as a child failure.
     */
    bool check_ = false;
    /**
     * @brief Validate UTF-8 input and output and translate platform line endings.
     * @details Captured text uses LF. In binary mode bytes are carried unchanged.
     */
    bool text_ = false;
};

}  // namespace XOS::Common::Subprocess

#endif  // COMMON_PROCESS_SUBPROCESS_RUN_OPTIONS_H
