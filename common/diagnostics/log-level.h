/**
 * @file log-level.h
 * @brief Defines severity levels shared by diagnostics and host log sinks.
 */

#ifndef COMMON_DIAGNOSTICS_LOG_LEVEL_H
#define COMMON_DIAGNOSTICS_LOG_LEVEL_H

namespace XOS::Common {

/**
 * @brief Severity attached to a diagnostic message.
 */
enum class LogLevel {
    /**
     * @brief Detailed information used during troubleshooting.
     */
    DEBUG,

    /**
     * @brief Normal operation or noteworthy state change.
     */
    INFO,

    /**
     * @brief Recoverable condition that may need attention.
     */
    WARNING,

    /**
     * @brief Operation failure.
     */
    FAILURE,

    /**
     * @brief Unrecoverable condition. A direct Log() call only records the message.
     */
    FATAL,
};

}  // namespace XOS::Common

#endif  // COMMON_DIAGNOSTICS_LOG_LEVEL_H
