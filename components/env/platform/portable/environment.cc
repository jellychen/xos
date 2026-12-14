/**
 * @file environment.cc
 * @brief Reads runtime environment values and enumerates exported name-value pairs.
 */

#include "../environment.h"

#include <cstdlib>

#if defined(XOS_ENV_HAS_ENVIRON)
#if defined(XOS_ENV_DARWIN)
#include <crt_externs.h>
#else
#include <unistd.h>

#ifndef environ
extern "C" char** environ;
#endif
#endif
#endif

namespace XOS::Env {

/**
 * @brief Copies the runtime's borrowed result before returning.
 * @param name Validated name which may lack a trailing NUL.
 * @param status Optional output for the operation status. Null discards it.
 * @return Owned native bytes or nullopt for a missing value.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
std::optional<std::string> Detail::Read(std::string_view name, Status* status) {
    /*
     * The terminated key bounds the lookup to the caller's view.
     */
    const std::string key(name);
    const auto*       value = std::getenv(key.c_str());
    Detail::Report(status, value ? Status::OK : Status::NOT_FOUND);
    return value ? std::optional<std::string>(value) : std::nullopt;
}

/**
 * @brief Copies entries from runtimes that expose the environment array.
 * @param status Optional output for the operation status. Null discards it.
 * @return Owned snapshot or nullopt on runtimes limited to single lookups.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
std::optional<Environment> Detail::Snapshot(Status* status) {
#if defined(XOS_ENV_HAS_ENVIRON)
    /*
     * Darwin libraries access the current array through the runtime accessor.
     */
#if defined(XOS_ENV_DARWIN)
    const auto* entries = *_NSGetEnviron();
#else
    const auto* entries = environ;
#endif

    /*
     * A cleared environment may have a null array instead of a null first entry.
     */
    Environment result;
    for (; entries && *entries; ++entries) {
        /*
         * Split only at the first delimiter because values can contain '='.
         */
        const std::string_view entry(*entries);
        const auto             split = entry.find('=');
        if (split != 0 && split != entry.npos) {
            result.try_emplace(std::string(entry.substr(0, split)), entry.substr(split + 1));
        }
    }
    Detail::Report(status, Status::OK);
    return result;
#else
    Detail::Report(status, Status::UNSUPPORTED);
    return std::nullopt;
#endif
}

/**
 * @brief Applies a validated change under the caller lock.
 * @param name Borrowed nonempty variable name without NUL or equals signs.
 * @param value Borrowed text without NUL. Null removes the variable.
 * @param overwrite False to reject insertion when the key already exists.
 * @return Operation status including conflicts and native failures.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
Status Detail::Write(std::string_view name, const std::string_view* value, bool overwrite) {
#if defined(XOS_ENV_HAS_ENVIRON)
    /*
     * Native calls require terminated strings even for sliced input views.
     */
    const std::string key(name);
    if (!value) {
        return ::unsetenv(key.c_str()) == 0 ? Status::OK : Status::SYSTEM_ERROR;
    }

    /*
     * setenv reports success for a skipped insertion, so check presence first.
     */
    if (!overwrite && std::getenv(key.c_str())) {
        return Status::ALREADY_EXISTS;
    }
    return ::setenv(key.c_str(), std::string(*value).c_str(), overwrite ? 1 : 0) == 0
               ? Status::OK
               : Status::SYSTEM_ERROR;
#else
    /*
     * Standard C++ does not expose environment mutation.
     */
    (void)name;
    (void)value;
    (void)overwrite;
    return Status::UNSUPPORTED;
#endif
}

}  // namespace XOS::Env
