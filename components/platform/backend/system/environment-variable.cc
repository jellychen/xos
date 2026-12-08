/**
 * @file environment-variable.cc
 * @brief Implements the portable process environment API.
 */

#include "environment-variable.h"
#include "../backend.h"
#include "../backend-internal.h"
#include "../environment-native.h"

namespace XOS::Platform {

/**
 * @brief Validates an environment variable name before reading its value.
 * @param name Nonempty name without NUL bytes or equal signs.
 * @return Owned value, an empty optional for an absent variable, or an error.
 */
Result<std::optional<std::string>> Backend::GetEnvironmentValue(std::string_view name) const {
    if (name.empty() || name.find('=') != std::string_view::npos ||
        name.find('\0') != std::string_view::npos) {
        return Error{
            ErrorCode::INVALID_ARGUMENT,
            "Environment variable names cannot be empty or contain NUL or ="};
    }
    return Internal::InvokeNative(Internal::ReadNativeEnvironmentValue, name);
}

/**
 * @brief Copies the environment visible to the current process.
 * @return Owned entries or an error from the native provider.
 */
Result<std::vector<EnvironmentVariable>> Backend::ListEnvironmentVariables() const {
    return Internal::InvokeNative(Internal::ListNativeEnvironmentVariables);
}

}  // namespace XOS::Platform
