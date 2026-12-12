/**
 * @file environment-native.h
 * @brief Declares native process environment readers and their compile-time availability.
 */

#ifndef NXR_PLATFORM_BACKEND_ENVIRONMENT_NATIVE_H
#define NXR_PLATFORM_BACKEND_ENVIRONMENT_NATIVE_H

#include "result.h"
#include "system/environment-variable.h"

#include <optional>
#include <string_view>
#include <vector>

#if !defined(NXR_PLATFORM_GENERIC_ONLY) &&                                                 \
    (defined(__unix__) || defined(__unix) || defined(__APPLE__) || defined(__ANDROID__) || \
     defined(__OHOS__) || defined(__CYGWIN__) || defined(_AIX) || defined(__sun) ||        \
     defined(__HAIKU__) || defined(__EMSCRIPTEN__) || defined(__wasi__))
#define NXR_PLATFORM_HAS_POSIX_ENVIRONMENT
#endif

namespace XOS::Platform::Internal {

/**
 * @brief Reports whether this target exposes a native process environment.
 */
inline constexpr Availability kEnvironmentAvailability =
#if (defined(_WIN32) && !defined(NXR_PLATFORM_GENERIC_ONLY)) || \
    defined(NXR_PLATFORM_HAS_POSIX_ENVIRONMENT)
    Availability::AVAILABLE;
#else
    Availability::UNSUPPORTED;
#endif

/**
 * @brief Reads an entry from the native process environment.
 * @param name Nonempty name without NUL bytes or equal signs.
 * @return Owned value, an empty optional for a missing name, or an error.
 */
[[nodiscard]] Result<std::optional<std::string>> ReadNativeEnvironmentValue(std::string_view name);

/**
 * @brief Copies ordinary entries from the native process environment.
 * @return Owned snapshot or an error.
 */
[[nodiscard]] Result<std::vector<EnvironmentVariable>> ListNativeEnvironmentVariables();

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_ENVIRONMENT_NATIVE_H
