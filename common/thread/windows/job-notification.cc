/**
 * @file job-notification.cc
 * @brief Interprets process values in known Win32 job messages.
 */

#include "job-notification.h"

#include <limits>

#include <windows.h>

namespace XOS::Common {

/**
 * @brief Identify job messages whose value is a Windows process identifier.
 * @return Valid nonzero process ID, or empty if the message does not carry one.
 */
std::optional<std::uint32_t> WindowsJobNotification::ProcessId() const noexcept {
    switch (message_) {
    case JOB_OBJECT_MSG_ABNORMAL_EXIT_PROCESS:
    case JOB_OBJECT_MSG_END_OF_PROCESS_TIME:
    case JOB_OBJECT_MSG_EXIT_PROCESS:
    case JOB_OBJECT_MSG_JOB_MEMORY_LIMIT:
    case JOB_OBJECT_MSG_NEW_PROCESS:
    case JOB_OBJECT_MSG_NOTIFICATION_LIMIT:
    case JOB_OBJECT_MSG_PROCESS_MEMORY_LIMIT:
        if (value_ != 0 && value_ <= std::numeric_limits<std::uint32_t>::max()) {
            return static_cast<std::uint32_t>(value_);
        }
        break;
    default: break;
    }
    return std::nullopt;
}

}  // namespace XOS::Common
