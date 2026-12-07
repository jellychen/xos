/**
 * @file posix-environment.cc
 * @brief Accesses POSIX environments as native byte strings.
 */

#include "environment.h"
#include "result.h"

#include <cstdlib>

#ifdef __APPLE__
#include <crt_externs.h>
#else
extern "C" char** environ;
#endif

namespace XOS::OS::Detail {

/**
 * @brief Snapshot the live environment block while the caller holds its lock.
 * @return Owned ordinary name and value entries.
 */
Result<Environment> ReadEnvironment() {
#ifdef __APPLE__
    // The accessor resolves the live environment from libraries on Darwin.
    const auto* entries = *_NSGetEnviron();
#else
    const auto* entries = environ;
#endif
    Environment snapshot;
    for (; entries && *entries; ++entries) {
        const std::string_view entry(*entries);
        const auto             split = entry.find('=');
        if (split != 0 && split != entry.npos) {
            snapshot.try_emplace(std::string(entry.substr(0, split)), entry.substr(split + 1));
        }
    }
    return Result<Environment>::Success(std::move(snapshot));
}

/**
 * @brief Copy the borrowed result before releasing the environment lock.
 * @param name Validated name.
 * @return Owned value or an empty optional if missing.
 */
Result<std::optional<std::string>> ReadEnv(std::string_view name) {
    const std::string key(name);
    const auto*       value = std::getenv(key.c_str());
    return Result<std::optional<std::string>>::Success(
        value ? std::optional<std::string>(value) : std::nullopt);
}

/**
 * @brief Apply an environment change through the POSIX runtime.
 * @param name Validated name.
 * @param value New value or null to erase it.
 * @return Success or the C runtime error.
 */
Result<void> WriteEnv(std::string_view name, const std::string_view* value) {
    const std::string key(name);
    if (!value) {
        return CheckStatus(::unsetenv(key.c_str()));
    }
    const std::string text(*value);
    return CheckStatus(::setenv(key.c_str(), text.c_str(), 1));
}

}  // namespace XOS::OS::Detail
