/**
 * @file data-conversion.h
 * @brief Converts between native C++ types and owned interpreter values.
 */

#ifndef COMPONENTS_INTERPRETER_DATA_CONVERSION_H
#define COMPONENTS_INTERPRETER_DATA_CONVERSION_H

#include "../val/value.h"

#include <array>
#include <concepts>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace XOS::Interpreter {

/**
 * @brief Owns a scalar, text, array or object transferred across the JavaScript boundary.
 */
using Value = Val::Value;

/**
 * @brief Exact storage type returned by Value::GetType(), independent of the selected engine.
 */
using ValueType = Val::Type;

/**
 * @brief Host specialization point for converting a native type to or from owned values.
 * @details Specialize ValueConverter<T> with a static constexpr Fields() returning a tuple built
 * with Field(), or with static Value ToValue(const T&) and/or static T FromValue(const Value&).
 */
template <class T>
struct ValueConverter;

/**
 * @brief Describe one C++ data member in both directions of object conversion.
 * @param name JavaScript property name with storage lasting as long as the descriptor.
 * @param member Pointer to the corresponding C++ data member.
 * @return Descriptor suitable for a ValueConverter Fields tuple.
 */
template <class T, class M>
    requires std::is_member_object_pointer_v<M T::*>
[[nodiscard]] constexpr auto Field(std::string_view name, M T::* member) noexcept {
    return std::pair{name, member};
}

namespace Detail {

/**
 * @brief Maximum number of nested containers in a transferred document.
 */
inline constexpr std::size_t kMaxTransferDepth = 64;

/**
 * @brief Maximum number of nodes in one value read from JavaScript or JSON.
 */
inline constexpr std::size_t kMaxTransferNodes = 1'000'000;

/**
 * @brief Identifies a native record with a declarative mapping to JavaScript properties.
 */
template <class T>
concept FieldMappedValue = requires { ValueConverter<T>::Fields(); };

/**
 * @brief Property names to read from a JavaScript object, or no selection for a full snapshot.
 */
using FieldSelection = const std::span<const std::string_view>*;

/**
 * @brief Static property names from a record's field mapping, in declaration order.
 */
template <FieldMappedValue T>
inline constexpr auto kMappedNames = std::apply(
    [](const auto&... field) {
        return std::array<std::string_view, sizeof...(field)>{field.first...};
    },
    ValueConverter<T>::Fields());

/**
 * @brief Stable view of the property names used while entering V8.
 */
template <FieldMappedValue T>
inline constexpr std::span<const std::string_view> kMappedSelection(kMappedNames<T>);

/**
 * @brief Identifies standard optional values.
 */
template <class T>
concept OptionalValue =
    requires { typename T::value_type; } && std::same_as<T, std::optional<typename T::value_type>>;

/**
 * @brief Select mapped properties for a native result or parameter.
 * @tparam T Native type requested by the caller.
 * @return Declared property names, or no selection for ordinary or custom conversions.
 */
template <class T>
[[nodiscard]] constexpr FieldSelection SelectFields() noexcept {
    if constexpr (requires(const Value& value) { ValueConverter<T>::FromValue(value); }) {
        return nullptr;
    } else if constexpr (FieldMappedValue<T>) {
        return &kMappedSelection<T>;
    } else if constexpr (OptionalValue<T>) {
        return SelectFields<typename T::value_type>();
    }
    return nullptr;
}

/**
 * @brief Identifies standard dynamically sized arrays.
 */
template <class T>
concept ArrayValue = requires {
    typename T::value_type;
    typename T::allocator_type;
} && std::same_as<T, std::vector<typename T::value_type, typename T::allocator_type>>;

/**
 * @brief Identifies fixed-size standard arrays.
 */
template <class T>
concept FixedArrayValue = requires {
    typename T::value_type;
    std::tuple_size<T>::value;
} && std::same_as<T, std::array<typename T::value_type, std::tuple_size_v<T>>>;

/**
 * @brief Identifies byte spans that transfer data as binary memory.
 */
template <class T>
concept ByteSpan =
    requires {
        typename T::element_type;
        T::extent;
    } && std::same_as<T, std::span<typename T::element_type, T::extent>> &&
    (std::same_as<std::remove_cv_t<typename T::element_type>, std::byte> ||
     std::same_as<std::remove_cv_t<typename T::element_type>, std::uint8_t>);

/**
 * @brief Identifies a vector of a specific binary element type.
 */
template <class T, class Byte>
concept ByteVector = ArrayValue<T> && std::same_as<typename T::value_type, Byte>;

/**
 * @brief Identifies standard ordered or unordered maps with owned string keys.
 */
template <class T>
concept ObjectValue =
    requires {
        typename T::key_type;
        typename T::mapped_type;
        typename T::allocator_type;
    } && std::same_as<typename T::key_type, std::string> &&
    ((requires { typename T::key_compare; } && std::same_as<
                                                   T,
                                                   std::map<
                                                       std::string,
                                                       typename T::mapped_type,
                                                       typename T::key_compare,
                                                       typename T::allocator_type>>) ||
     (requires {
         typename T::hasher;
         typename T::key_equal;
     } &&
      std::same_as<
          T,
          std::unordered_map<
              std::string,
              typename T::mapped_type,
              typename T::hasher,
              typename T::key_equal,
              typename T::allocator_type>>));

/**
 * @brief Identifies owning C++ data types that are eligible for transfer.
 */
template <class T>
concept StructuredValue =
    OptionalValue<T> || ArrayValue<T> || FixedArrayValue<T> || ByteSpan<T> || ObjectValue<T> ||
    FieldMappedValue<T> || std::is_enum_v<T> || requires(const T& value) {
        { ValueConverter<T>::ToValue(value) } -> std::same_as<Value>;
    };

/**
 * @brief Identifies binary binding inputs that can be copied directly into V8.
 */
template <class T>
concept DirectBuffer = (ByteSpan<T> || ByteVector<T, std::byte>) &&
                       !requires(const T& value) { ValueConverter<T>::ToValue(value); };

/**
 * @brief Identifies rvalue data with storage that can be moved into a transfer value.
 */
template <class T>
concept MovableValue =
    std::same_as<T, Value> || std::same_as<T, std::string> || std::same_as<T, std::vector<Value>>;

}  // namespace Detail

/**
 * @brief Create a transferable value from a scalar, UTF-8 string or standard container.
 * @param data Data borrowed while it is converted recursively.
 * @return Owned data for the JavaScript boundary.
 */
template <class T>
[[nodiscard]] Value ToValue(const T& data) {
    if constexpr (requires { ValueConverter<T>::ToValue(data); }) {
        return ValueConverter<T>::ToValue(data);
    } else if constexpr (Detail::FieldMappedValue<T>) {
        return std::apply(
            [&data](const auto&... field) {
                return Value::Object({
                    Val::Member{field.first, ToValue(data.*field.second)}
                    ...
                });
            },
            ValueConverter<T>::Fields());
    } else if constexpr (Detail::OptionalValue<T>) {
        return data ? ToValue(*data) : Value{};
    } else if constexpr (Detail::ByteSpan<T> || Detail::ByteVector<T, std::byte>) {
        return Value::Buffer(std::as_bytes(std::span(data)));
    } else if constexpr (Detail::ArrayValue<T> || Detail::FixedArrayValue<T>) {
        /** @brief Converted items in native array order. */
        std::vector<Value> items;
        items.reserve(data.size());
        for (const auto& item : data) {
            items.push_back(ToValue(item));
        }
        return Value::TakeArray(std::move(items));
    } else if constexpr (Detail::ObjectValue<T>) {
        /** @brief Converted fields with keys borrowed from the input map until packed. */
        std::vector<Val::Member> members;
        members.reserve(data.size());
        for (const auto& [key, item] : data) {
            members.push_back({key, ToValue(item)});
        }
        return Value::TakeObject(std::move(members));
    } else if constexpr (std::is_enum_v<T>) {
        return Value(static_cast<std::underlying_type_t<T>>(data));
    } else {
        return Value(data);
    }
}

/**
 * @brief Reuse storage from a value, string or prepared array being transferred by ownership.
 * @param data Source moved into the transfer value unless it defines a custom converter.
 * @return Owned data for the JavaScript boundary.
 */
template <Detail::MovableValue T>
[[nodiscard]] Value ToValue(T&& data) {
    if constexpr (requires { ValueConverter<T>::ToValue(std::as_const(data)); }) {
        return ToValue(std::as_const(data));
    } else if constexpr (std::same_as<T, std::vector<Value>>) {
        return Value::TakeArray(std::move(data));
    } else {
        return Value(std::move(data));
    }
}

/**
 * @brief Read a value into an owned C++ type without string or boolean coercion.
 * @tparam T Owned result type. For callback-only borrowed text use std::string_view as a parameter.
 * @param value Transfer value borrowed during recursive conversion.
 * @return Converted value. Null maps to an empty optional.
 * @throws std::invalid_argument If a type, array length or numeric range is incompatible.
 */
template <class T>
[[nodiscard]] T FromValue(const Value& value) {
    /** @brief Exact type used to keep the boundary free of implicit JS coercion. */
    const auto type = value.GetType();
    if constexpr (requires { ValueConverter<T>::FromValue(value); }) {
        return ValueConverter<T>::FromValue(value);
    } else if constexpr (std::same_as<T, Value>) {
        return value;
    } else if constexpr (Detail::FieldMappedValue<T>) {
        if (type == Val::Type::OBJECT) {
            /**
             * @brief Native record populated from the declared fields.
             */
            T          result{};
            const auto readField = [&](const auto& field) {
                auto& member = result.*field.second;
                using Member = std::remove_cvref_t<decltype(member)>;
                if (const auto* item = value.Find(field.first)) {
                    try {
                        member = FromValue<Member>(*item);
                    } catch (const std::invalid_argument& error) {
                        throw std::invalid_argument(
                            "object field " + std::string(field.first) + ": " + error.what());
                    }
                } else if constexpr (Detail::OptionalValue<Member>) {
                    member.reset();
                } else {
                    throw std::invalid_argument(
                        "missing object field: " + std::string(field.first));
                }
            };
            std::apply(
                [&](const auto&... field) { (readField(field), ...); },
                ValueConverter<T>::Fields());
            return result;
        }
    } else if constexpr (Detail::OptionalValue<T>) {
        if (type == Val::Type::NULL_VALUE) {
            return std::nullopt;
        }
        return T{FromValue<typename T::value_type>(value)};
    } else if constexpr (Detail::ArrayValue<T> || Detail::FixedArrayValue<T>) {
        if constexpr (Detail::ByteVector<T, std::byte>) {
            if (const auto bytes = value.GetBuffer()) {
                const auto data = std::as_bytes(*bytes);
                return T(data.begin(), data.end());
            }
        } else if constexpr (Detail::ByteVector<T, std::uint8_t>) {
            if (const auto bytes = value.GetBuffer()) {
                return T(bytes->begin(), bytes->end());
            }
        }
        if (type == Val::Type::ARRAY) {
            /** @brief Source elements and destination array in matching order. */
            const auto items = value.GetArray();
            T          result;
            if constexpr (Detail::ArrayValue<T>) {
                result.reserve(items.size());
                for (const auto& item : items) {
                    result.push_back(FromValue<typename T::value_type>(item));
                }
            } else {
                if (items.size() != result.size()) {
                    throw std::invalid_argument("native array has an incompatible length");
                }
                for (std::size_t index = 0; index < items.size(); ++index) {
                    result[index] = FromValue<typename T::value_type>(items[index]);
                }
            }
            return result;
        }
    } else if constexpr (Detail::ObjectValue<T>) {
        if (type == Val::Type::OBJECT) {
            /** @brief Result map with keys and values copied from the transfer value. */
            T result;
            for (const auto& member : value.GetMembers()) {
                result.emplace(member.key_, FromValue<typename T::mapped_type>(member.value_));
            }
            return result;
        }
    } else if constexpr (std::is_enum_v<T>) {
        return static_cast<T>(FromValue<std::underlying_type_t<T>>(value));
    } else if constexpr (std::same_as<T, std::nullptr_t>) {
        if (type == Val::Type::NULL_VALUE) {
            return nullptr;
        }
    } else if constexpr (std::same_as<T, bool>) {
        if (type == Val::Type::BOOL) {
            return *value.As<bool>();
        }
    } else if constexpr (std::same_as<T, std::string>) {
        if (const auto text = value.GetString()) {
            return std::string(*text);
        }
    } else {
        static_assert(
            std::integral<T> || std::same_as<T, float> || std::same_as<T, double>,
            "unsupported native result type");
        if (type == Val::Type::INT64 || type == Val::Type::UINT64 || type == Val::Type::DOUBLE) {
            if (const auto number = value.As<T>()) {
                return *number;
            }
        }
    }
    throw std::invalid_argument("native value has an incompatible type or range");
}

/**
 * @brief Move an already-owned result to the caller without retaining its payload again.
 * @param value Transfer value being returned by the interpreter.
 * @return The original value, or its custom representation.
 */
template <std::same_as<Value> T>
[[nodiscard]] T FromValue(Value&& value) {
    if constexpr (requires { ValueConverter<T>::FromValue(std::as_const(value)); }) {
        return FromValue<T>(std::as_const(value));
    } else {
        return std::move(value);
    }
}

}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_DATA_CONVERSION_H
