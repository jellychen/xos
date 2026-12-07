/**
 * @file environment.cc
 * @brief Returns unsupported results on targets without a process environment backend.
 */

#include "../detail/environment.h"
#include "../detail/result.h"

namespace XOS::OS::Detail {

/**
 * @brief Report that environment enumeration is unavailable.
 * @return Unsupported.
 */
Result<Environment> ReadEnvironment() {
    return Unsupported<Environment>();
}

/**
 * @brief Report that environment lookup is unavailable.
 * @param name Validated name.
 * @return Unsupported.
 */
Result<std::optional<std::string>> ReadEnv([[maybe_unused]] std::string_view name) {
    return Unsupported<std::optional<std::string>>();
}

/**
 * @brief Report that environment updates are unavailable.
 * @param name Validated name.
 * @param value New value or null to erase it.
 * @return Unsupported.
 */
Result<void> WriteEnv(
    [[maybe_unused]] std::string_view        name,
    [[maybe_unused]] const std::string_view* value) {
    return Unsupported<void>();
}

}  // namespace XOS::OS::Detail
