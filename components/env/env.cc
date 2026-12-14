/**
 * @file env.cc
 * @brief Validates process variable names and implements shared lookup policies.
 */

#include "env.h"

#include "platform/environment.h"

#if !defined(__wasi__) || defined(__wasm_threads__)
#include <mutex>
#endif
#include <utility>

namespace XOS::Env {
namespace {

#if !defined(__wasi__) || defined(__wasm_threads__)
/**
 * @brief Serializes native reads and writes, including snapshot-based operations.
 */
std::mutex environmentMutex;
#endif

/**
 * @brief Holds the process lock for a complete operation, including read-modify-write.
 * @details Single-threaded WASI needs no synchronization and may lack std::mutex.
 */
class EnvironmentLock {
#if !defined(__wasi__) || defined(__wasm_threads__)
    /**
     * @brief Releases the shared mutex automatically at scope exit.
     */
    std::lock_guard<std::mutex> guard_{environmentMutex};
#endif
};

/**
 * @brief Checks names before passing them to native APIs.
 * @param name Borrowed candidate name.
 * @return True when the entire name can be represented as one key.
 */
[[nodiscard]] bool IsValidName(std::string_view name) noexcept {
    return !name.empty() && name.find('=') == name.npos && name.find('\0') == name.npos;
}

/**
 * @brief Validates a change before acquiring the process lock.
 * @param name Borrowed variable name.
 * @param value Borrowed value or null to remove the entry.
 * @param overwrite False to preserve an existing entry.
 * @return Validation or native operation status.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] Status Change(std::string_view name, const std::string_view* value, bool overwrite) {
    /*
     * Reject invalid text before a native call can truncate the key or value.
     */
    if (!IsValidName(name)) {
        return Status::INVALID_NAME;
    }
    if (value && value->find('\0') != value->npos) {
        return Status::INVALID_VALUE;
    }

    /*
     * Keep insertion checks and writes in one critical section.
     */
    [[maybe_unused]] const EnvironmentLock lock{};
    return Detail::Write(name, value, overwrite);
}

}  // namespace

/**
 * @brief Rejects malformed keys before calling native string APIs.
 * @param name Borrowed variable name.
 * @param status Optional output for the operation status. Null discards it.
 * @return Owned value or nullopt if the lookup fails.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
std::optional<std::string> Get(std::string_view name, Status* status) {
    /*
     * Embedded NUL would silently query a prefix. Equals separates names from values.
     */
    if (!IsValidName(name)) {
        Detail::Report(status, Status::INVALID_NAME);
        return std::nullopt;
    }

    /*
     * Hold the lock until all borrowed native data has been consumed.
     */
    [[maybe_unused]] const EnvironmentLock lock{};
    return Detail::Read(name, status);
}

/**
 * @brief Selects the default only when the variable could not be read.
 * @param name Borrowed variable name.
 * @param fallback Borrowed default text.
 * @param status Optional output for the operation status. Null discards it.
 * @return Owned value or a copy of the default.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
std::string GetOr(std::string_view name, std::string_view fallback, Status* status) {
    /*
     * Moving the result avoids copying long values on successful lookups.
     */
    auto value = Get(name, status);
    return value ? std::move(*value) : std::string(fallback);
}

/**
 * @brief Checks presence independently of value length.
 * @param name Borrowed variable name.
 * @param status Optional output for the operation status. Null discards it.
 * @return True when the lookup succeeded.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
bool Has(std::string_view name, Status* status) {
    return Get(name, status).has_value();
}

/**
 * @brief Copies all ordinary process variables under one lock.
 * @param status Optional output for the operation status. Null discards it.
 * @return Owned snapshot or nullopt when unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
std::optional<Environment> All(Status* status) {
    /*
     * Hold the lock until all borrowed native data has been consumed.
     */
    [[maybe_unused]] const EnvironmentLock lock{};
    return Detail::Snapshot(status);
}

/**
 * @brief Creates or replaces a variable, preserving empty values.
 * @param name Borrowed nonempty variable name without NUL or equals signs.
 * @param value Borrowed text without NUL.
 * @param status Optional output for the operation status. Null discards it.
 * @return True on success, false for invalid input or a failed write.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
bool Set(std::string_view name, std::string_view value, Status* status) {
    return Detail::Report(status, Change(name, &value, true));
}

/**
 * @brief Creates a variable only if its name is absent.
 * @param name Borrowed nonempty variable name without NUL or equals signs.
 * @param value Borrowed text without NUL.
 * @param status Optional output for the operation status. Null discards it.
 * @return True if inserted, false if already present, invalid or unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
bool Add(std::string_view name, std::string_view value, Status* status) {
    return Detail::Report(status, Change(name, &value, false));
}

/**
 * @brief Deletes one variable from the current process.
 * @param name Borrowed nonempty variable name without NUL or equals signs.
 * @param status Optional output for the operation status. Null discards it.
 * @return True for success or an absent key, false on failure.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
bool Remove(std::string_view name, Status* status) {
    return Detail::Report(status, Change(name, nullptr, true));
}

/**
 * @brief Removes all ordinary variables from the current process.
 * @param status Optional output for the operation status. Null discards it.
 * @return True on success. Failure may leave some variables removed.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
bool Clear(Status* status) {
    /*
     * Hold the lock until all borrowed native data has been consumed.
     */
    [[maybe_unused]] const EnvironmentLock lock{};

    /*
     * Native deletion may invalidate the live array, so iterate an owned snapshot.
     */
    const auto entries = Detail::Snapshot(status);
    if (!entries) {
        return false;
    }

    /*
     * Stop on the first error to limit partial changes.
     */
    bool removed = false;
    for (const auto& entry : *entries) {
        /*
         * Preserve the original failure until the first successful removal.
         */
        const auto result = Detail::Write(entry.first, nullptr, true);
        if (result != Status::OK) {
            return Detail::Report(status, removed ? Status::PARTIAL_CLEAR : result);
        }
        removed = true;
    }
    return Detail::Report(status, Status::OK);
}

}  // namespace XOS::Env
