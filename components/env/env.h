/**
 * @file env.h
 * @brief Reads and modifies the current process environment.
 * @details Operations use UTF-8 on Windows and native bytes elsewhere. This module
 *          serializes its calls. Synchronize other environment access separately.
 */

#ifndef XOS_ENV_ENV_H
#define XOS_ENV_ENV_H

#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace XOS::Env {

/**
 * @brief Describes the outcome of a single environment operation.
 */
enum class Status {
    /**
     * @brief The operation succeeded.
     */
    OK,

    /**
     * @brief The requested variable is absent.
     */
    NOT_FOUND,

    /**
     * @brief Insertion would overwrite an existing variable.
     */
    ALREADY_EXISTS,

    /**
     * @brief The key is empty or contains NUL or an equals sign.
     */
    INVALID_NAME,

    /**
     * @brief The value contains NUL.
     */
    INVALID_VALUE,

    /**
     * @brief Native text conversion failed.
     */
    ENCODING_ERROR,

    /**
     * @brief The runtime lacks this operation.
     */
    UNSUPPORTED,

    /**
     * @brief The native environment operation failed.
     */
    SYSTEM_ERROR,

    /**
     * @brief Deletion failed after at least one variable was removed.
     */
    PARTIAL_CLEAR,
};

/**
 * @brief Owns a snapshot keyed by original name spelling with exact byte comparisons.
 */
using Environment = std::map<std::string, std::string, std::less<>>;

/**
 * @brief Reads one variable using native name matching.
 * @param name Nonempty name without NUL or '=' borrowed for this call.
 * @param status Optional output for the operation status. Null discards it.
 * @return Owned value including an empty string, or nullopt for missing or invalid input
 *         or a native read failure.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<std::string> Get(std::string_view name, Status* status = nullptr);

/**
 * @brief Reads a variable with a default for unsuccessful lookups.
 * @param name Variable name borrowed as in Get().
 * @param fallback Text borrowed for this call and copied only when lookup fails.
 * @param status Optional output for the operation status. Null discards it.
 * @return Owned value preserving empty strings, or a copy of the default.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::string
GetOr(std::string_view name, std::string_view fallback, Status* status = nullptr);

/**
 * @brief Checks whether a variable is readable.
 * @param name Variable name borrowed as in Get().
 * @param status Optional output for the operation status. Null discards it.
 * @return True for any readable value including an empty string.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool Has(std::string_view name, Status* status = nullptr);

/**
 * @brief Copies the ordinary variables visible to this process under the Get() access rules.
 * @param status Optional output for the operation status. Null discards it.
 * @return Owned snapshot, or nullopt if enumeration is unavailable or fails.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] std::optional<Environment> All(Status* status = nullptr);

/**
 * @brief Creates or replaces a variable, preserving empty values.
 * @param name Borrowed nonempty variable name without NUL or equals signs.
 * @param value Borrowed text without NUL.
 * @param status Optional output for the operation status. Null discards it.
 * @return True on success, false for invalid input or a failed write.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool Set(std::string_view name, std::string_view value, Status* status = nullptr);

/**
 * @brief Creates a variable only if its name is absent.
 * @param name Borrowed nonempty variable name without NUL or equals signs.
 * @param value Borrowed text without NUL.
 * @param status Optional output for the operation status. Null discards it.
 * @return True if inserted, false if already present, invalid or unavailable.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool Add(std::string_view name, std::string_view value, Status* status = nullptr);

/**
 * @brief Deletes one variable from the current process.
 * @param name Borrowed nonempty variable name without NUL or equals signs.
 * @param status Optional output for the operation status. Null discards it.
 * @return True for success or an absent key, false on failure.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool Remove(std::string_view name, Status* status = nullptr);

/**
 * @brief Removes all ordinary variables from the current process.
 * @param status Optional output for the operation status. Null discards it.
 * @return True on success. Failure may leave some variables removed.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool Clear(Status* status = nullptr);

}  // namespace XOS::Env

#endif  // XOS_ENV_ENV_H
