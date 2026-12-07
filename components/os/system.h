/**
 * @file system.h
 * @brief Exposes the selected operating system, process identity and CPU count.
 */

#ifndef NXR_OS_SYSTEM_H
#define NXR_OS_SYSTEM_H

#include "result.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace XOS::OS {

/**
 * @brief Identify the backend selected by the build.
 * @return Lowercase backend directory name.
 */
[[nodiscard]] std::string_view GetBackend() noexcept;

/**
 * @brief Identify the native Python module family (Python os.name).
 * @return "nt", "posix", or unsupported.
 */
[[nodiscard]] Result<std::string_view> GetName() noexcept;

/**
 * @brief Get the current process identifier (Python os.getpid).
 * @return Process ID or unsupported.
 */
[[nodiscard]] Result<std::int64_t> GetPid() noexcept;

/**
 * @brief Get the current process's parent identifier (Python os.getppid).
 * @return Parent process ID or unsupported.
 */
[[nodiscard]] Result<std::int64_t> GetPpid() noexcept;

/**
 * @brief Query the number of logical CPUs (Python os.cpu_count).
 * @return Logical CPU count, an empty optional when indeterminate, or unsupported.
 */
[[nodiscard]] Result<std::optional<unsigned>> GetCpuCount() noexcept;

/**
 * @brief Read cryptographically secure system bytes (Python os.urandom).
 * @param size Number of requested bytes.
 * @return Owned bytes, unsupported, or a random source error.
 */
[[nodiscard]] Result<std::vector<std::byte>> Urandom(std::size_t size);

}  // namespace XOS::OS

#endif  // NXR_OS_SYSTEM_H
