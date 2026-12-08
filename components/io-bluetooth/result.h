/**
 * @file result.h
 * @brief Provides the checked result type shared by Bluetooth operations.
 */

#ifndef XOS_IO_BLUETOOTH_RESULT_H
#define XOS_IO_BLUETOOTH_RESULT_H

#include "error.h"

#include <utility>
#include <variant>

namespace XOS::Bluetooth {

/**
 * @brief Holds either an operation's value or its portable error code.
 * @tparam T Type of the successful value.
 */
template <typename T>
class [[nodiscard]] Result {
public:

    /**
     * @brief Copies a successful value into the result.
     * @param value Value to copy.
     */
    Result(const T& value) : value_(value) {
    }

    /**
     * @brief Moves a successful value into the result.
     * @param value Value to move.
     */
    Result(T&& value) : value_(std::move(value)) {
    }

    /**
     * @brief Constructs a failed result.
     * @param error Failure code. An accidental NONE maps to SYSTEM_ERROR.
     */
    Result(Error error) : value_(error == Error::NONE ? Error::SYSTEM_ERROR : error) {
    }

    /**
     * @brief Tests whether the operation succeeded.
     * @return Whether a value is available.
     */
    explicit operator bool() const noexcept {
        return std::holds_alternative<T>(value_);
    }

    /**
     * @brief Returns the stored value.
     * @return Reference valid for the lifetime of the result.
     * @throws std::bad_variant_access If the result contains an error.
     */
    [[nodiscard]] const T& Value() const& {
        return std::get<T>(value_);
    }

    /**
     * @brief Takes ownership of the stored value.
     * @return The successful value.
     * @throws std::bad_variant_access If the result contains an error.
     */
    [[nodiscard]] T Value() && {
        return std::get<T>(std::move(value_));
    }

    /**
     * @brief Reads the operation error without accessing its value.
     * @return NONE on success, otherwise the portable error.
     */
    [[nodiscard]] Error GetError() const noexcept {
        if (const auto* error = std::get_if<Error>(&value_)) {
            return *error;
        }
        return value_.valueless_by_exception() ? Error::SYSTEM_ERROR : Error::NONE;
    }

    /**
     * @brief Formats the result for diagnostics without allocating.
     * @return A human-readable description backed by static storage.
     */
    [[nodiscard]] std::string_view Message() const noexcept {
        return ErrorMessage(GetError());
    }

private:

    /**
     * @brief Exclusive storage for the result or error.
     */
    std::variant<T, Error> value_;
};

/**
 * @brief Result of an operation with no useful payload.
 */
using Action = Result<std::monostate>;

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_RESULT_H
