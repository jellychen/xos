/**
 * @file writer.cc
 * @brief Serializes a Common value with nlohmann/json's UTF-8 writer.
 */

#include "codec.h"
#include "limit.h"
#include "nlohmann/json.hpp"

#include <utility>

namespace XOS::Common {
namespace {

using Json = nlohmann::json;

/**
 * @brief Convert an immutable Common value to the serializable library representation.
 * @param value Borrowed value tree node.
 * @param depth Number of enclosing array and object nodes.
 * @return Converted node with the original type and key order.
 * @throws std::string_view If the nesting limit is exceeded.
 * @throws std::bad_alloc If the temporary tree cannot be allocated.
 */
Json MakeJson(const Value& value, std::size_t depth) {
    if (value.IsNull()) {
        return nullptr;
    }
    if (const auto* boolean = value.GetScalar<bool>()) {
        return *boolean;
    }
    if (const auto* integer = value.GetScalar<std::int64_t>()) {
        return *integer;
    }
    if (const auto* decimal = value.GetScalar<double>()) {
        return *decimal;
    }
    if (const auto* text = value.GetScalar<std::string>()) {
        return *text;
    }
    if (depth == Detail::kJsonMaxDepth) {
        throw std::string_view("JSON nesting limit exceeded");
    }
    if (const auto* array = value.GetArray()) {
        Json::array_t entries;
        entries.reserve(array->size());
        for (const auto& entry : *array) {
            entries.push_back(MakeJson(entry, depth + 1));
        }
        return Json(std::move(entries));
    }

    Json::object_t entries;
    // Common's object map is sorted, so each new key belongs at the end of the JSON object map.
    for (const auto& [key, entry] : value.GetObject()->entries_) {
        entries.emplace_hint(entries.end(), key, MakeJson(entry, depth + 1));
    }
    return Json(std::move(entries));
}

}  // namespace

/**
 * @brief Serialize a complete tree using strict UTF-8 validation.
 * @param value Borrowed value tree.
 * @return Compact JSON or a static diagnostic.
 * @throws std::bad_alloc If the temporary tree or serialized text cannot be allocated.
 */
Result<std::string, std::string_view> WriteJson(const Value& value) {
    using Written = Result<std::string, std::string_view>;
    try {
        return Written::Success(MakeJson(value, 0).dump());
    } catch (std::string_view message) {
        return Written::Failure(message);
    } catch (const Json::type_error&) {
        return Written::Failure("JSON strings must contain valid UTF-8");
    }
}

}  // namespace XOS::Common
