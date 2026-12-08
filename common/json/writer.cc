/**
 * @file writer.cc
 * @brief Writes compact JSON directly from borrowed Common values.
 */

#include "codec.h"
#include "limit.h"
#include "nlohmann/json.hpp"
#include "../strings/utf8.h"

#include <array>
#include <charconv>
#include <limits>
#include <utility>

namespace XOS::Common {
namespace {

/**
 * @brief Diagnostic for malformed UTF-8 in strings and object keys.
 */
constexpr std::string_view kInvalidText = "JSON strings must contain valid UTF-8";

/**
 * @brief Write one escaped ASCII byte using the same spelling for keys and values.
 * @param output Destination JSON text.
 * @param byte ASCII control byte, quotation mark or reverse solidus.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
void AppendEscape(std::string& output, unsigned char byte) {
    switch (byte) {
    case '\b': output += "\\b"; return;
    case '\f': output += "\\f"; return;
    case '\n': output += "\\n"; return;
    case '\r': output += "\\r"; return;
    case '\t': output += "\\t"; return;
    case '"':  output += "\\\""; return;
    case '\\': output += "\\\\"; return;
    default:   {
        constexpr std::string_view kHex = "0123456789abcdef";
        const char sequence[]{'\\', 'u', '0', '0', kHex[byte >> 4], kHex[byte & 15]};
        output.append(sequence, sizeof(sequence));
    }
    }
}

/**
 * @brief Validate UTF-8 while appending whole unescaped spans of a borrowed string.
 * @param output Destination JSON text.
 * @param text Borrowed string or object key.
 * @return True if the quoted string was completely written.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
bool AppendQuoted(std::string& output, std::string_view text) {
    output.push_back('"');
    std::size_t start = 0;
    for (std::size_t index = 0; index < text.size();) {
        const auto byte = static_cast<unsigned char>(text[index]);
        if (byte >= 0x80) {
            auto rest = text.substr(index);
            if (!ConsumeUtf8(rest)) {
                return false;
            }
            index = text.size() - rest.size();
            continue;
        }
        if (byte < 0x20 || byte == '"' || byte == '\\') {
            output.append(text.substr(start, index - start));
            AppendEscape(output, byte);
            start = index + 1;
        }
        ++index;
    }
    output.append(text.substr(start));
    output.push_back('"');
    return true;
}

/**
 * @brief Append a finite decimal with the codec's existing JSON number spelling.
 * @param output Destination JSON text.
 * @param number Finite decimal from a Common value.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
void AppendDecimal(std::string& output, double number) {
    if constexpr (
        std::numeric_limits<double>::is_iec559 && std::numeric_limits<double>::digits == 53 &&
        std::numeric_limits<double>::max_exponent == 1024) {
        // Reuse the same formatter as the bundled serializer to preserve decimal spelling.
        std::array<char, 64> buffer;
        auto* const          end =
            nlohmann::detail::to_chars(buffer.data(), buffer.data() + buffer.size(), number);
        output.append(buffer.data(), static_cast<std::size_t>(end - buffer.data()));
    } else {
        output += nlohmann::json(number).dump();
    }
}

/**
 * @brief Walk the immutable value tree and append one node to the output.
 * @param output Destination JSON text under construction.
 * @param value Borrowed node.
 * @param depth Number of enclosing containers.
 * @return Empty view on success or a static error message.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
std::string_view AppendJson(std::string& output, const Value& value, std::size_t depth) {
    if (value.IsNull()) {
        output += "null";
    } else if (const auto* boolean = value.GetScalar<bool>()) {
        output += *boolean ? "true" : "false";
    } else if (const auto* integer = value.GetScalar<std::int64_t>()) {
        // The buffer fits all base-ten digits, including the minimum value's sign.
        std::array<char, std::numeric_limits<std::int64_t>::digits10 + 2> buffer;
        const auto                                                        converted =
            std::to_chars(buffer.data(), buffer.data() + buffer.size(), *integer);
        output.append(buffer.data(), static_cast<std::size_t>(converted.ptr - buffer.data()));
    } else if (const auto* decimal = value.GetScalar<double>()) {
        AppendDecimal(output, *decimal);
    } else if (const auto* text = value.GetScalar<std::string>()) {
        if (!AppendQuoted(output, *text)) {
            return kInvalidText;
        }
    } else {
        if (depth == Detail::kJsonMaxDepth) {
            return "JSON nesting limit exceeded";
        }
        if (const auto* array = value.GetArray()) {
            output.push_back('[');
            bool first = true;
            for (const auto& entry : *array) {
                if (!std::exchange(first, false)) {
                    output.push_back(',');
                }
                if (const auto error = AppendJson(output, entry, depth + 1); !error.empty()) {
                    return error;
                }
            }
            output.push_back(']');
        } else {
            output.push_back('{');
            bool first = true;
            // The immutable object map already presents keys in deterministic order.
            for (const auto& [key, entry] : value.GetObject()->entries_) {
                if (!std::exchange(first, false)) {
                    output.push_back(',');
                }
                if (!AppendQuoted(output, key)) {
                    return kInvalidText;
                }
                output.push_back(':');
                if (const auto error = AppendJson(output, entry, depth + 1); !error.empty()) {
                    return error;
                }
            }
            output.push_back('}');
        }
    }
    return {};
}

}  // namespace

/**
 * @brief Serialize one complete value with strict UTF-8 validation.
 * @param value Borrowed immutable tree.
 * @return Compact JSON or a static diagnostic.
 * @throws std::bad_alloc If output storage cannot be allocated.
 */
Result<std::string, std::string_view> WriteJson(const Value& value) {
    using Written = Result<std::string, std::string_view>;
    std::string output;
    const auto  error = AppendJson(output, value, 0);
    return error.empty() ? Written::Success(std::move(output)) : Written::Failure(error);
}

}  // namespace XOS::Common
