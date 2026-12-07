/**
 * @file codec.h
 * @brief Parses and writes strict UTF-8 JSON.
 */

#ifndef COMMON_JSON_CODEC_H
#define COMMON_JSON_CODEC_H

#include "../types/result.h"
#include "../types/value.h"

#include <cstddef>
#include <string>
#include <string_view>

namespace XOS::Common {

/**
 * @brief Details about a rejected JSON input.
 */
struct JsonError {
    /**
     * @brief Zero-based byte offset where parsing stopped.
     */
    std::size_t offset_;

    /**
     * @brief Static diagnostic describing the invalid syntax or value.
     */
    std::string_view message_;
};

/**
 * @brief Parse one complete UTF-8 JSON value.
 * @param text Complete document. Embedded NUL units must be escaped in JSON string literals.
 * @return Owned value tree or error. Duplicate keys, non-finite numbers, malformed UTF-8 and
 *         more than 128 nested containers are rejected.
 * @throws std::bad_alloc If storage for the parsed values cannot be allocated.
 * @details Integers in the int64 range are preserved exactly. Other numbers are finite doubles.
 */
[[nodiscard]] Result<Value, JsonError> ParseJson(std::string_view text);

/**
 * @brief Serialize a value tree as compact UTF-8 JSON with deterministic key ordering.
 * @param value Tree to serialize.
 * @return Complete JSON or a static error describing invalid strings or excessive nesting.
 * @throws std::bad_alloc If the serialized text cannot be allocated.
 */
[[nodiscard]] Result<std::string, std::string_view> WriteJson(const Value& value);

}  // namespace XOS::Common

#endif  // COMMON_JSON_CODEC_H
