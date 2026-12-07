/**
 * @file configuration.h
 * @brief Exposes operating system configuration and terminal measurements.
 */

#ifndef NXR_OS_CONFIGURATION_H
#define NXR_OS_CONFIGURATION_H

#include "result.h"

#include <common/path/path.h>

#include <optional>
#include <string>
#include <utility>

namespace XOS::OS {

/**
 * @brief Query a numeric operating system setting (Python os.sysconf).
 * @param name Native _SC_* selector.
 * @return Value, minus one for an indeterminate setting, or an error.
 */
[[nodiscard]] Result<long> SysConf(int name);

/**
 * @brief Query a string operating system setting (Python os.confstr).
 * @param name Native _CS_* selector.
 * @return Owned value, an empty optional if unset, or an error.
 */
[[nodiscard]] Result<std::optional<std::string>> ConfStr(int name);

/**
 * @brief Query a numeric filesystem setting (Python os.pathconf).
 * @param path Borrowed path.
 * @param name Native _PC_* selector.
 * @return Value, minus one for an indeterminate setting, or an error.
 */
[[nodiscard]] Result<long> PathConf(XOS::Common::Path::PathView path, int name);

/**
 * @brief Query a numeric filesystem setting through a descriptor (Python os.fpathconf).
 * @param fd Borrowed descriptor.
 * @param name Native _PC_* selector.
 * @return Value, minus one for an indeterminate setting, or an error.
 */
[[nodiscard]] Result<long> FPathConf(int fd, int name);

/**
 * @brief Terminal dimensions in columns and lines.
 */
using TerminalSize = std::pair<unsigned, unsigned>;

/**
 * @brief Query the terminal attached to a descriptor (Python os.get_terminal_size).
 * @param fd Borrowed descriptor. Defaults to standard output.
 * @return Columns and lines, or an error when the descriptor is not a terminal.
 */
[[nodiscard]] Result<TerminalSize> GetTerminalSize(int fd = 1);

}  // namespace XOS::OS

#endif  // NXR_OS_CONFIGURATION_H
