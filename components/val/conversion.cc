/**
 * @file conversion.cc
 * @brief Implements checked, locale-independent scalar conversions.
 */

#include "value.h"

#include <charconv>
#include <cmath>
#include <istream>
#include <locale>
#include <ostream>
#include <streambuf>
#include <system_error>

// Some libc++ deployment targets ship integer charconv years before floating charconv.
#if defined(__APPLE__) && defined(_LIBCPP_VERSION)
#if !defined(_LIBCPP_AVAILABILITY_HAS_FROM_CHARS_FLOATING_POINT) || \
    !_LIBCPP_AVAILABILITY_HAS_FROM_CHARS_FLOATING_POINT
#define XOS_VAL_PORTABLE_FLOAT_PARSE
#endif
#if !defined(_LIBCPP_AVAILABILITY_HAS_TO_CHARS_FLOATING_POINT) || \
    !_LIBCPP_AVAILABILITY_HAS_TO_CHARS_FLOATING_POINT
#define XOS_VAL_PORTABLE_FLOAT_FORMAT
#endif
#endif

namespace XOS::Val {
namespace {

/**
 * @brief Makes caller-owned character buffers available to the classic-locale numeric facets.
 */
class NumberBuffer final : public std::streambuf {
public:

    /**
     * @brief Wrap bytes for read-only extraction without duplicating the input.
     * @param text Borrowed nonempty input.
     */
    explicit NumberBuffer(std::string_view text) {
        // The extraction stream only reads its get area. setg takes mutable pointers.
        auto* first = const_cast<char*>(text.data());
        setg(first, first, first + text.size());
    }

    /**
     * @brief Wrap mutable output storage for number formatting.
     * @param output Buffer for the full formatted number.
     */
    explicit NumberBuffer(std::span<char> output) {
        setp(output.data(), output.data() + output.size());
    }

    /**
     * @brief Return the end of formatted data.
     * @return Pointer within the caller's output buffer.
     */
    [[nodiscard]] const char* WrittenEnd() const noexcept {
        return pptr();
    }
};

/** @brief ASCII whitespace accepted around convertible text. */
constexpr std::string_view kWhitespace = " \t\n\r\f\v";

/**
 * @brief Trim surrounding ASCII whitespace.
 * @param text Borrowed input.
 * @return Borrowed trimmed view.
 */
std::string_view Trim(std::string_view text) noexcept {
    const auto first = text.find_first_not_of(kWhitespace);
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(kWhitespace);
    return text.substr(first, last - first + 1);
}

/**
 * @brief Check an ASCII boolean word, folding uppercase letters only.
 * @param input Trimmed input.
 * @param lower Expected lowercase word.
 * @return True when the words match.
 */
bool MatchesWord(std::string_view input, std::string_view lower) noexcept {
    if (input.size() != lower.size()) {
        return false;
    }
    for (std::size_t index = 0; index < input.size(); ++index) {
        const char letter = input[index];
        if (letter != lower[index] && letter != lower[index] - ('a' - 'A')) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Normalize an optional leading plus without accepting two signs.
 * @param text Trimmed numeric input.
 * @return View accepted by charconv, or empty on malformed input.
 */
std::string_view RemovePlus(std::string_view text) noexcept {
    if (!text.empty() && text.front() == '+') {
        text.remove_prefix(1);
        if (!text.empty() && (text.front() == '-' || text.front() == '+')) {
            return {};
        }
    }
    return text;
}

/**
 * @brief Parse an exact base-ten integer with the destination's bounds.
 * @tparam T Destination integer type.
 * @param text Trimmed input.
 * @return Integer or no value if any byte is invalid or the value is out of range.
 */
template <class T>
std::optional<T> ParseInteger(std::string_view text) noexcept {
    text = RemovePlus(text);
    if (text.empty()) {
        return std::nullopt;
    }
    T           number;
    const auto* end    = text.data() + text.size();
    const auto  parsed = std::from_chars(text.data(), end, number);
    if (parsed.ec == std::errc{} && parsed.ptr == end) {
        return number;
    }
    return std::nullopt;
}

/**
 * @brief Parse a decimal with the classic locale when floating charconv is unavailable.
 * @tparam T Destination floating-point type.
 * @param text Normalized nonempty input.
 * @return Finite number or no value on invalid input, overflow or underflow to zero.
 */
template <class T>
std::optional<T> ParseWithFacet(std::string_view text) noexcept {
    // Some facets accept hex and locale-specific spellings that decimal charconv rejects.
    if (text.find_first_not_of("0123456789-.eE+") != std::string_view::npos) {
        return std::nullopt;
    }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try
#endif
    {
        NumberBuffer buffer(text);
        std::istream stream(&buffer);
        stream.imbue(std::locale::classic());
        T number = 0;
        stream >> std::noskipws >> number;
        if (stream.bad() || !stream.eof() || !std::isfinite(number)) {
            return std::nullopt;
        }
        // A classic facet may flag ERANGE for representable subnormals. Failed syntax sets zero.
        if (stream.fail() && (number == 0 || std::abs(number) > std::numeric_limits<T>::min())) {
            return std::nullopt;
        }
        // Some facets report underflow as a successful zero. Preserve charconv's range behavior.
        if (number == 0 && text.substr(0, text.find_first_of("eE")).find_first_of("123456789") !=
                               std::string_view::npos) {
            return std::nullopt;
        }
        return number;
    }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    catch (...) {
        return std::nullopt;
    }
#endif
}

/**
 * @brief Parse finite decimal or scientific notation, consuming the entire text.
 * @tparam T Destination floating-point type.
 * @param text Trimmed input.
 * @return Number or no value on invalid text or range failure.
 */
template <class T>
std::optional<T> ParseFloat(std::string_view text) noexcept {
    text = RemovePlus(text);
    if (text.empty()) {
        return std::nullopt;
    }

#ifndef XOS_VAL_PORTABLE_FLOAT_PARSE
    if constexpr (requires(T& number) { std::from_chars(text.data(), text.data(), number); }) {
        T           number;
        const auto* end    = text.data() + text.size();
        const auto  parsed = std::from_chars(text.data(), end, number);
        if (parsed.ec == std::errc{} && parsed.ptr == end && std::isfinite(number)) {
            return number;
        }
        return std::nullopt;
    }
#endif
    return ParseWithFacet<T>(text);
}

/**
 * @brief Format a numeric scalar into stack storage before creating the owned string.
 * @tparam T Stored numeric type.
 * @param number Finite number or integer to format.
 * @return Locale-independent round-trippable representation.
 * @throws std::bad_alloc If formatting or allocating the returned string fails.
 */
template <class T>
std::optional<std::string> FormatNumber(T number) {
    char output[64];
    if constexpr (
        std::integral<T>
#ifndef XOS_VAL_PORTABLE_FLOAT_FORMAT
        || requires { std::to_chars(output, output + sizeof(output), number); }
#endif
    ) {
        const auto formatted = std::to_chars(output, output + sizeof(output), number);
        if (formatted.ec == std::errc{}) {
            return std::string(output, formatted.ptr);
        }
    } else {
        NumberBuffer buffer{std::span<char>(output)};
        std::ostream stream(&buffer);
        stream.imbue(std::locale::classic());
        stream.precision(std::numeric_limits<T>::max_digits10);
        stream << number;
        if (stream) {
            return std::string(output, static_cast<std::size_t>(buffer.WrittenEnd() - output));
        }
    }
    return std::nullopt;
}

/**
 * @brief Convert a finite whole number without an out-of-range floating-point cast.
 * @tparam T Destination integer type.
 * @param number Finite source number.
 * @param lower Inclusive lower bound.
 * @param upper Exclusive power-of-two upper bound.
 * @return Whole number in range or no value.
 */
template <class T>
std::optional<T> WholeNumber(double number, double lower, double upper) noexcept {
    if (number < lower || number >= upper) {
        return std::nullopt;
    }
    const auto integer = static_cast<T>(number);
    if (static_cast<double>(integer) == number) {
        return integer;
    }
    return std::nullopt;
}

}  // namespace

/**
 * @brief Interpret finite numbers and recognized text as a boolean.
 * @return Converted flag or no value.
 */
std::optional<bool> Value::ConvertBool() const noexcept {
    switch (type_) {
    case Type::INT64:  return data_.signed_ != 0;
    case Type::UINT64: return data_.unsigned_ != 0;
    case Type::DOUBLE: return data_.number_ != 0;
    case Type::STRING: {
        const auto text = Trim(*GetString());
        if (MatchesWord(text, "true")) {
            return true;
        }
        if (MatchesWord(text, "false")) {
            return false;
        }
        if (const auto number = ParseFloat<double>(text)) {
            return *number != 0;
        }
        return std::nullopt;
    }
    default: return std::nullopt;
    }
}

/**
 * @brief Convert compatible scalars to a signed 64-bit integer.
 * @return Integer or no value on mismatch, fractional input or overflow.
 */
std::optional<std::int64_t> Value::ConvertInt64() const noexcept {
    switch (type_) {
    case Type::BOOL: return data_.boolean_;
    case Type::UINT64:
        if (data_.unsigned_ <=
            static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            return static_cast<std::int64_t>(data_.unsigned_);
        }
        return std::nullopt;
    case Type::DOUBLE: return WholeNumber<std::int64_t>(data_.number_, -0x1p63, 0x1p63);
    case Type::STRING: return ParseInteger<std::int64_t>(Trim(*GetString()));
    default:           return std::nullopt;
    }
}

/**
 * @brief Convert compatible scalars to an unsigned 64-bit integer.
 * @return Integer or no value on mismatch, fractional input or overflow.
 */
std::optional<std::uint64_t> Value::ConvertUInt64() const noexcept {
    switch (type_) {
    case Type::BOOL: return data_.boolean_;
    case Type::INT64:
        if (data_.signed_ >= 0) {
            return static_cast<std::uint64_t>(data_.signed_);
        }
        return std::nullopt;
    case Type::DOUBLE: return WholeNumber<std::uint64_t>(data_.number_, 0.0, 0x1p64);
    case Type::STRING: return ParseInteger<std::uint64_t>(Trim(*GetString()));
    default:           return std::nullopt;
    }
}

/**
 * @brief Convert compatible scalars to double with normal floating-point rounding.
 * @return Number or no value.
 */
std::optional<double> Value::ConvertDouble() const noexcept {
    switch (type_) {
    case Type::BOOL:   return data_.boolean_;
    case Type::INT64:  return static_cast<double>(data_.signed_);
    case Type::UINT64: return static_cast<double>(data_.unsigned_);
    case Type::STRING: return ParseFloat<double>(Trim(*GetString()));
    default:           return std::nullopt;
    }
}

/**
 * @brief Convert compatible scalars directly to float and reject double overflow.
 * @return Number or no value.
 */
std::optional<float> Value::ConvertFloat() const noexcept {
    switch (type_) {
    case Type::BOOL:   return data_.boolean_;
    case Type::INT64:  return static_cast<float>(data_.signed_);
    case Type::UINT64: return static_cast<float>(data_.unsigned_);
    case Type::DOUBLE:
        if (std::abs(data_.number_) <= std::numeric_limits<float>::max()) {
            return static_cast<float>(data_.number_);
        }
        return std::nullopt;
    case Type::STRING: return ParseFloat<float>(Trim(*GetString()));
    default:           return std::nullopt;
    }
}

/**
 * @brief Format compatible scalars or own a copy of existing text.
 * @return Owned text or no value for null and containers.
 * @throws std::bad_alloc If string formatting or allocation fails.
 */
std::optional<std::string> Value::ConvertString() const {
    switch (type_) {
    case Type::BOOL:   return std::string(data_.boolean_ ? "true" : "false");
    case Type::INT64:  return FormatNumber(data_.signed_);
    case Type::UINT64: return FormatNumber(data_.unsigned_);
    case Type::DOUBLE: return FormatNumber(data_.number_);
    case Type::STRING: return std::string(*GetString());
    default:           return std::nullopt;
    }
}

}  // namespace XOS::Val
