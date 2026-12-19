/**
 * @file scalar.h
 * @brief Converts scalar values without exposing backend headers to host code.
 */

#ifndef COMPONENTS_INTERPRETER_PY_SCALAR_H
#define COMPONENTS_INTERPRETER_PY_SCALAR_H

#include "handle.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace XOS::Python::Detail {

/**
 * @brief A UTF-8 view pinned by the argument or an encoding retained on older runtimes.
 */
struct Text final {
    /**
     * @brief UTF-8 bytes, including any embedded nulls.
     */
    std::string_view view_;

    /**
     * @brief Temporary encoding for runtimes without a Unicode UTF-8 cache.
     */
    Owned encoding_;

    /**
     * @brief Borrow the decoded bytes for a synchronous native call.
     * @return Text valid until the input or this temporary is destroyed.
     */
    operator std::string_view() const noexcept {
        return view_;
    }
};

/**
 * @brief Test for the Python null singleton without invoking user code.
 * @param value Borrowed input.
 * @return True only for None.
 */
[[nodiscard]] bool IsNone(Handle value) noexcept;

/**
 * @brief Read a strict Boolean.
 * @param value Borrowed input.
 * @return Native Boolean.
 * @throws std::invalid_argument For a non-Boolean.
 */
[[nodiscard]] bool ReadBool(Handle value);

/**
 * @brief Read a signed integer without accepting Booleans or truncating fractions.
 * @param value Borrowed input.
 * @return Exact integer.
 * @throws std::invalid_argument For a non-integer.
 * @throws Error On overflow.
 */
[[nodiscard]] std::int64_t ReadSigned(Handle value);

/**
 * @brief Read the entire unsigned integer range.
 * @param value Borrowed input.
 * @return Exact integer.
 * @throws std::invalid_argument For a non-integer.
 * @throws Error For negative or overflowing inputs.
 */
[[nodiscard]] std::uint64_t ReadUnsigned(Handle value);

/**
 * @brief Read a Python float or integer.
 * @param value Borrowed input.
 * @return Double precision number.
 * @throws std::invalid_argument For a non-number or Boolean.
 * @throws Error For an integer too large to represent.
 */
[[nodiscard]] double ReadNumber(Handle value);

/**
 * @brief Borrow the cached UTF-8 encoding of a Python string when available.
 * @param value Borrowed input kept alive for the entire read.
 * @return Pinned UTF-8 bytes.
 * @throws std::invalid_argument For a non-string.
 * @throws Error On encoding failure.
 */
[[nodiscard]] Text ReadText(Handle value);

/**
 * @brief View immutable binary data without copying.
 * @param value Borrowed bytes object.
 * @return Span valid while the input remains alive.
 * @throws std::invalid_argument For other object types.
 */
[[nodiscard]] std::span<const std::byte> ReadBytes(Handle value);

/**
 * @brief Retain the null singleton.
 * @return A strong reference to None.
 */
[[nodiscard]] Owned None() noexcept;

/**
 * @brief Retain a Boolean singleton.
 * @param value Native Boolean.
 * @return Strong reference to the corresponding Boolean.
 */
[[nodiscard]] Owned WriteBool(bool value) noexcept;

/**
 * @brief Encode a signed integer.
 * @param value Exact host value.
 * @return New reference or null with the original Python allocation error.
 */
[[nodiscard]] Handle WriteSigned(std::int64_t value) noexcept;

/**
 * @brief Encode an unsigned integer.
 * @param value Exact host value.
 * @return New reference or null with the original Python allocation error.
 */
[[nodiscard]] Handle WriteUnsigned(std::uint64_t value) noexcept;

/**
 * @brief Encode a floating-point number.
 * @param value Native double.
 * @return New reference or null with the original Python allocation error.
 */
[[nodiscard]] Handle WriteNumber(double value) noexcept;

/**
 * @brief Decode a length-delimited UTF-8 string.
 * @param value Borrowed UTF-8 text.
 * @return New Unicode reference.
 * @throws Error For malformed UTF-8 or allocation failure.
 */
[[nodiscard]] Owned WriteText(std::string_view value);

/**
 * @brief Copy a host byte sequence into an immutable Python value.
 * @param value Borrowed bytes.
 * @return New bytes reference.
 * @throws Error On allocation failure.
 */
[[nodiscard]] Owned WriteBytes(std::span<const std::byte> value);

}

#endif
