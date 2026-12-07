/**
 * @file json.h
 * @brief Parses UTF-8 JSON directly into interpreter transfer values.
 */

#ifndef COMPONENTS_INTERPRETER_JSON_H
#define COMPONENTS_INTERPRETER_JSON_H

#include "data-conversion.h"

namespace XOS::Interpreter {

/**
 * @brief Parse a JSON document without starting a JavaScript interpreter.
 * @param text Complete UTF-8 document borrowed for parsing.
 * @return Owned data. Integers retain their 64-bit value and duplicate keys use the last value.
 * @throws std::invalid_argument For invalid JSON, out-of-range numbers or transfer limits.
 */
[[nodiscard]] Value ParseJson(std::string_view text);

/**
 * @brief Parse JSON and convert it to a native C++ type.
 * @tparam T Type supported by FromValue.
 * @param text Complete UTF-8 document borrowed for parsing.
 * @return Owned C++ value.
 */
template <class T>
[[nodiscard]] T ParseJson(std::string_view text) {
    return FromValue<T>(ParseJson(text));
}

}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_JSON_H
