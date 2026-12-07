/**
 * @file environment.h
 * @brief Provides live access to the current process environment.
 */

#ifndef NXR_OS_ENVIRONMENT_H
#define NXR_OS_ENVIRONMENT_H

#include "result.h"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::OS {

/**
 * @brief Owns a snapshot of ordinary process environment entries.
 * @details Windows keys retain their original spelling and lookup through GetEnv() is
 *          case-insensitive. Windows text uses UTF-8. POSIX text preserves native bytes.
 */
using Environment = std::map<std::string, std::string, std::less<>>;

/**
 * @brief Copy the live process environment (Python os.environ).
 * @return Owned snapshot, unsupported, or a native error.
 * @details Concurrent environment access through this API is serialized. The host must
 *          coordinate other code that directly changes the native process environment.
 */
[[nodiscard]] Result<Environment> GetEnvironment();

/**
 * @brief Copy the current value of one process variable (Python os.getenv).
 * @param name Nonempty name without NUL or equal signs.
 * @return Owned value, an empty optional for a missing variable, or an error.
 */
[[nodiscard]] Result<std::optional<std::string>> GetEnv(std::string_view name);

/**
 * @brief Set or replace a process variable (Python os.putenv).
 * @param name Nonempty name without NUL or equal signs.
 * @param value Value without NUL. An empty value is retained.
 * @return Success, unsupported, or a native error.
 */
[[nodiscard]] Result<void> PutEnv(std::string_view name, std::string_view value);

/**
 * @brief Remove a process variable if present (Python os.unsetenv).
 * @param name Nonempty name without NUL or equal signs.
 * @return Success, unsupported, or a native error.
 */
[[nodiscard]] Result<void> UnsetEnv(std::string_view name);

/**
 * @brief Report whether the process exposes an environment in native bytes.
 * @return True for POSIX environments.
 */
[[nodiscard]] bool SupportsBytesEnviron() noexcept;

/**
 * @brief Copy a native byte environment (Python os.environb).
 * @return Owned byte entries, unsupported, or an error.
 */
[[nodiscard]] Result<Environment> GetEnvironmentBytes();

/**
 * @brief Read a byte environment key (Python os.getenvb).
 * @param name Native byte key without NUL or equal signs.
 * @return Owned byte value, an empty optional if missing, or an error.
 */
[[nodiscard]] Result<std::optional<std::string>> GetEnvBytes(std::string_view name);

/**
 * @brief Split the executable search path (Python os.get_exec_path).
 * @param environment Borrowed custom environment or null to read the live process environment.
 * @return An owned list preserving empty path segments, or an error.
 * @details Windows accepts a case-insensitive PATH key from an environment snapshot.
 */
[[nodiscard]] Result<std::vector<std::string>> GetExecPath(
    const Environment* environment = nullptr);

}  // namespace XOS::OS

#endif  // NXR_OS_ENVIRONMENT_H
