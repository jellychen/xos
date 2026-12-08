/**
 * @file environment.cc
 * @brief Validates arguments and serializes access to the live process environment.
 */

#include "../../environment.h"
#include "environment.h"
#include "result.h"

#ifdef _WIN32
#include "common/strings/ascii.h"

#include <algorithm>
#endif

namespace XOS::OS {

#ifdef NXR_OS_HAS_ENVIRONMENT_MUTEX
/**
 * @brief Serialize calls that read from or mutate the process's environment storage.
 * @return Mutex shared by native environment callers in this component.
 */
std::mutex& Detail::EnvironmentMutex() noexcept {
    // Preference polling and static client cleanup can read the environment late in shutdown.
    static auto* const mutex = new std::mutex;
    return *mutex;
}
#endif

namespace {

/**
 * @brief Test whether an environment key can be passed to the native API.
 * @param name Candidate environment key.
 * @return True for a nonempty name without a separator or terminator.
 */
bool IsValidName(std::string_view name) noexcept {
    return !name.empty() && name.find('=') == name.npos && name.find('\0') == name.npos;
}

}  // namespace

/**
 * @brief Copy the current process environment through the backend.
 * @return Owned snapshot or a platform error.
 */
Result<Environment> GetEnvironment() {
#ifdef NXR_OS_HAS_ENVIRONMENT_MUTEX
    const std::scoped_lock lock(Detail::EnvironmentMutex());
#endif
    return Detail::ReadEnvironment();
}

/**
 * @brief Read one variable through the backend.
 * @param name Nonempty name without NUL or equal signs.
 * @return Owned value, an empty optional if missing, or an error.
 */
Result<std::optional<std::string>> GetEnv(std::string_view name) {
    if (!IsValidName(name)) {
        return Result<std::optional<std::string>>::Failure(
            std::make_error_code(std::errc::invalid_argument));
    }
#ifdef NXR_OS_HAS_ENVIRONMENT_MUTEX
    const std::scoped_lock lock(Detail::EnvironmentMutex());
#endif
    return Detail::ReadEnv(name);
}

/**
 * @brief Assign a variable through the backend.
 * @param name Nonempty name without NUL or equal signs.
 * @param value New value without NUL.
 * @return Success or an error.
 */
Result<void> PutEnv(std::string_view name, std::string_view value) {
    if (!IsValidName(name) || value.find('\0') != value.npos) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifdef NXR_OS_HAS_ENVIRONMENT_MUTEX
    const std::scoped_lock lock(Detail::EnvironmentMutex());
#endif
    return Detail::WriteEnv(name, &value);
}

/**
 * @brief Remove a variable through the backend.
 * @param name Nonempty name without NUL or equal signs.
 * @return Success or an error.
 */
Result<void> UnsetEnv(std::string_view name) {
    if (!IsValidName(name)) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifdef NXR_OS_HAS_ENVIRONMENT_MUTEX
    const std::scoped_lock lock(Detail::EnvironmentMutex());
#endif
    return Detail::WriteEnv(name, nullptr);
}

/**
 * @brief Identify backends whose environment is represented as native bytes.
 * @return True for a POSIX environment.
 */
bool SupportsBytesEnviron() noexcept {
#if defined(NXR_OS_HAS_POSIX) || defined(NXR_OS_HAS_LIBC_ENVIRONMENT)
    return true;
#else
    return false;
#endif
}

/**
 * @brief Copy the untranscoded POSIX environment bytes.
 * @return Owned byte entries, unsupported, or an error.
 */
Result<Environment> GetEnvironmentBytes() {
    return SupportsBytesEnviron() ? GetEnvironment() : Detail::Unsupported<Environment>();
}

/**
 * @brief Read one POSIX byte key without transcoding.
 * @param name Native byte key.
 * @return Owned byte value or an error.
 */
Result<std::optional<std::string>> GetEnvBytes(std::string_view name) {
    return SupportsBytesEnviron() ? GetEnv(name)
                                  : Detail::Unsupported<std::optional<std::string>>();
}

/**
 * @brief Split the live or supplied value of PATH using host path list conventions.
 * @param environment Custom environment or null to read the process environment.
 * @return Owned components or an environment lookup error.
 */
Result<std::vector<std::string>> GetExecPath(const Environment* environment) {
    using Return = Result<std::vector<std::string>>;
#ifdef _WIN32
    constexpr std::string_view kDefaultPath = ".;C:\\bin";
    constexpr char             kSeparator   = ';';
#else
    constexpr std::string_view kDefaultPath = "/bin:/usr/bin";
    constexpr char             kSeparator   = ':';
#endif
    std::string      value;
    std::string_view path = kDefaultPath;
    if (environment) {
        auto found = environment->find("PATH");
#ifdef _WIN32
        if (found == environment->end()) {
            // The snapshot preserves the spelling inherited from the Windows environment block.
            found = std::ranges::find_if(*environment, [](const auto& entry) {
                return XOS::Common::EqualsIgnoreAsciiCase(entry.first, "PATH");
            });
        }
#endif
        if (found != environment->end()) {
            path = found->second;
        }
    } else {
        auto processPath = GetEnv("PATH");
        if (!processPath) {
            return Return::Failure(processPath.GetError());
        }
        if (processPath.GetValue()) {
            value = std::move(*processPath.GetValue());
            path  = value;
        }
    }

    // A leading, trailing or adjacent separator represents an empty search path component.
    std::vector<std::string> entries;
    for (;;) {
        const auto separator = path.find(kSeparator);
        entries.emplace_back(path.substr(0, separator));
        if (separator == path.npos) {
            return Return::Success(std::move(entries));
        }
        path.remove_prefix(separator + 1);
    }
}

}  // namespace XOS::OS
