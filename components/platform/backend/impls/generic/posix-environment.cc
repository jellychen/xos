/**
 * @file posix-environment.cc
 * @brief Reads the process environment on POSIX and supplies the portable unsupported result.
 */

#include "../../environment-native.h"
#include "../../backend-internal.h"

#include <cstdlib>

#if defined(__APPLE__) && defined(NXR_PLATFORM_HAS_POSIX_ENVIRONMENT)
#include <crt_externs.h>
#elif defined(NXR_PLATFORM_HAS_POSIX_ENVIRONMENT)
// POSIX exposes the process environment as a null-terminated array.
extern "C" char** environ;
#endif

namespace XOS::Platform::Internal {

/**
 * @brief Copies the value of one variable without translating its native bytes.
 * @param name Nonempty name without NUL bytes or equal signs.
 * @return Owned value, an empty optional for a missing variable, or an unsupported error.
 */
Result<std::optional<std::string>> ReadNativeEnvironmentValue(
    [[maybe_unused]] std::string_view name) {
#if defined(NXR_PLATFORM_HAS_POSIX_ENVIRONMENT)
    // getenv requires a terminated name and borrows storage from the process.
    const std::string key(name);
    if (const char* value = std::getenv(key.c_str())) {
        return std::optional<std::string>(value);
    }
    return std::nullopt;
#else
    return Unsupported();
#endif
}

/**
 * @brief Copies each well-formed entry from the live POSIX process environment.
 * @return Owned entries or an unsupported error on targets without a POSIX environment.
 */
Result<std::vector<EnvironmentVariable>> ListNativeEnvironmentVariables() {
#if defined(NXR_PLATFORM_HAS_POSIX_ENVIRONMENT)
#if defined(__APPLE__)
    // Darwin provides the live array through an accessor that also works from libraries.
    auto* entries = *_NSGetEnviron();
#else
    auto* entries = environ;
#endif
    std::vector<EnvironmentVariable> variables;
    for (; entries && *entries; ++entries) {
        const std::string_view entry(*entries);
        const auto             split = entry.find('=');
        // Preserve subsequent equal signs as part of the value.
        if (split != 0 && split != std::string_view::npos) {
            variables.push_back(
                {std::string(entry.substr(0, split)), std::string(entry.substr(split + 1))});
        }
    }
    return variables;
#else
    return Unsupported();
#endif
}

}  // namespace XOS::Platform::Internal
