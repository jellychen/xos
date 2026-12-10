/**
 * @file element.cc
 * @brief Access FBX fields consistently across the two encodings.
 */

#include "element.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace XOS::Nerion::Detail::fbx {
namespace {

/**
 * @brief Decode an array without narrowing object IDs, indices or animation ticks.
 * @return The decoded numeric elements in file order.
 */
template <class Number>
std::vector<Number> ReadArray(const Element& element) {
    const Element* ascii  = element.Find("a");
    const auto&    fields = ascii ? ascii->values_ : element.values_;
    if (fields.size() == 1) {
        if (const auto* values = std::get_if<std::vector<Number>>(&fields.front())) {
            return *values;
        }
        if constexpr (std::is_same_v<Number, double>) {
            if (const auto* integers = std::get_if<std::vector<std::int64_t>>(&fields.front())) {
                return {integers->begin(), integers->end()};
            }
        }
    }
    const auto&         record = ascii ? *ascii : element;
    std::vector<Number> values;
    values.reserve(fields.size());
    for (std::size_t index = 0; index < fields.size(); ++index) {
        if constexpr (std::is_same_v<Number, std::int64_t>) {
            values.push_back(record.Integer(index));
        } else {
            values.push_back(record.Number(index));
        }
    }
    return values;
}

}  // namespace

/**
 * @brief Find the first nested record with the supplied name.
 * @param key Name used to locate the FBX record or property.
 * @return Borrowed nested record, or null when no child has the requested name.
 */
const Element* Element::Find(std::string_view key) const noexcept {
    const auto child = std::ranges::find(children_, key, &Element::name_);
    return child == children_.end() ? nullptr : &*child;
}

/**
 * @brief Return a string field, or empty for a missing/non-string field.
 * @param field Zero-based index of the field in the FBX record.
 * @return Borrowed string view, or an empty view when the field is absent or not a string.
 */
std::string_view Element::String(std::size_t field) const noexcept {
    if (field < values_.size()) {
        if (const auto* result = std::get_if<std::string_view>(&values_[field])) {
            return *result;
        }
    }
    return {};
}

/**
 * @brief Read an integer field such as an object ID without floating-point conversion.
 * @param field Zero-based index of the field in the FBX record.
 * @return Exact integer field value.
 * @throws std::invalid_argument When the field is absent or is not an integer.
 */
std::int64_t Element::Integer(std::size_t field) const {
    if (field < values_.size()) {
        if (const auto* result = std::get_if<std::int64_t>(&values_[field])) {
            return *result;
        }
    }
    throw std::invalid_argument("FBX record requires an integer: " + std::string(name_));
}

/**
 * @brief Read a floating-point or integral field, using fallback for absent fields.
 * @param field Zero-based index of the field in the FBX record.
 * @param fallback Value used when the authored field is absent or unusable.
 * @return Field value converted to a double, or the supplied fallback when the field is absent.
 * @throws std::invalid_argument When the present field is not a finite number.
 */
double Element::Number(std::size_t field, double fallback) const {
    if (field >= values_.size()) {
        return fallback;
    }
    if (const auto* integral = std::get_if<std::int64_t>(&values_[field])) {
        return static_cast<double>(*integral);
    }
    if (const auto* result = std::get_if<double>(&values_[field]);
        result && std::isfinite(*result)) {
        return *result;
    }
    throw std::invalid_argument("FBX record requires a finite number: " + std::string(name_));
}

/**
 * @brief Read an array of real values from either FBX encoding.
 * @return Decoded real array, in source order.
 */
std::vector<double> Element::Numbers() const {
    return ReadArray<double>(*this);
}

/**
 * @brief Read an array of exact integer values from either FBX encoding.
 * @return Decoded integer array, in source order.
 */
std::vector<std::int64_t> Element::Integers() const {
    return ReadArray<std::int64_t>(*this);
}

}  // namespace XOS::Nerion::Detail::fbx
