/**
 * @file runtime-error.h
 * @brief Distinguishes invalid input, refusals and recovered exceptions.
 * @details C++20 adaptation of SolidCraft runtime and SolidCore sessions. See solid/NOTICE.
 */

#ifndef TS_SOLID_RUNTIME_RUNTIME_ERROR_H
#define TS_SOLID_RUNTIME_RUNTIME_ERROR_H

#include <string>

namespace XOS::TS::Solid {

/**
 * @brief Error variants retained by the guarded runtime and its translation adapters.
 */
enum class RuntimeErrorKind {
    /**
     * @brief Input rejected by an adapter.
     */
    INVALID,

    /**
     * @brief The requested size exceeds the implementation limits.
     */
    TOO_LARGE,

    /**
     * @brief The operation failed or was stopped.
     */
    FAILED,

    /**
     * @brief A guarded callable threw an exception.
     */
    INTERNAL
};

/**
 * @brief Error category and owned detail before the display prefix is applied.
 */
struct RuntimeError {
    /**
     * @brief The category and its raw, unprefixed message.
     */
    RuntimeErrorKind kind_;
    std::string      message_;

    /**
     * @brief Returns the application-facing error text for matching a native failure.
     * @return Owned display string.
     */
    [[nodiscard]] std::string Text() const;

    /**
     * @brief Compares both the error category and its detail.
     * @param other Error to compare.
     * @return True when the translated errors are identical.
     */
    [[nodiscard]] bool operator==(const RuntimeError& other) const = default;
};

}

#endif
