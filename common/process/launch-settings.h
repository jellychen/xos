/**
 * @file launch-settings.h
 * @brief Defines prepared child settings shared with the process backends.
 */

#ifndef COMMON_PROCESS_LAUNCH_SETTINGS_H
#define COMMON_PROCESS_LAUNCH_SETTINGS_H

#include "subprocess-options.h"

#include <array>
#include <cstdint>

namespace XOS::Common::Detail {

/**
 * @brief Native standard stream handle or descriptor stored without a platform SDK dependency.
 */
using ProcessHandle = std::intptr_t;

/**
 * @brief Sentinel requesting inheritance of the corresponding standard stream.
 */
inline constexpr ProcessHandle kInheritProcessStream = -1;

/**
 * @brief Sentinel identifying standard error redirected to the child's standard output.
 */
inline constexpr ProcessHandle kMergeProcessStream = -2;

/**
 * @brief Validated options and native resources borrowed until child creation returns.
 */
struct ProcessLaunchSettings {
    /**
     * @brief Alternate working directory, or null to inherit.
     */
    const std::filesystem::path* directory_ = nullptr;
    /**
     * @brief Replacement environment, or null to inherit.
     */
    const Subprocess::Environment* environment_ = nullptr;
    /**
     * @brief Child endpoints in stdin, stdout, and stderr order.
     */
    std::array<ProcessHandle, 3> streams_{
        kInheritProcessStream,
        kInheritProcessStream,
        kInheritProcessStream};
    /**
     * @brief UTF-8 shell command supplied when the caller explicitly requests a shell.
     */
    std::optional<std::string_view> shell_command_;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_PROCESS_LAUNCH_SETTINGS_H
