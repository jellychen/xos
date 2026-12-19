/**
 * @file conversion.h
 * @brief Selects Python conversions at compile time from the exact C++ value type.
 */

#ifndef COMPONENTS_INTERPRETER_PY_CONVERSION_H
#define COMPONENTS_INTERPRETER_PY_CONVERSION_H

#include "native-instance.h"
#include "scalar.h"
#include "sequence.h"

#include <array>
#include <cmath>
#include <concepts>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace XOS::Python::Detail {

/**
 * @brief False for values outside the requested template family.
 */
template <class T, template <class...> class Family>
inline constexpr bool kMemberOf = false;

/**
 * @brief Match a template family without constructing a value or erasing its type.
 */
template <template <class...> class Family, class... Args>
inline constexpr bool kMemberOf<Family<Args...>, Family> = true;

/**
 * @brief A fixed-size product that converts positionally.
 */
template <class T>
concept Product = requires { std::tuple_size<T>::value; };

/**
 * @brief Ordered or hashed key-value storage.
 */
template <class T>
concept Mapping = kMemberOf<T, std::map> || kMemberOf<T, std::unordered_map>;

/**
 * @brief Binary input that can be copied directly into a bytes object.
 */
template <class T>
concept Binary = requires(const T& value) { std::span<const std::byte>(value); };

/**
 * @brief Host numbers with a direct VM constructor.
 */
template <class T>
concept Number = (std::integral<T> && !std::same_as<T, bool>) || std::floating_point<T>;

/**
 * @brief Construct a number using the VM's native result convention.
 * @param value Exact integer or floating-point input.
 * @return New reference or null with an allocation error pending.
 */
template <Number T>
[[nodiscard]] Handle MakeNumber(T value) noexcept {
    if constexpr (std::signed_integral<T>) {
        return WriteSigned(value);
    } else if constexpr (std::unsigned_integral<T>) {
        return WriteUnsigned(value);
    } else {
        static_assert(sizeof(T) <= sizeof(double), "convert long double explicitly");
        return WriteNumber(value);
    }
}

/**
 * @brief Read a built-in scalar or a recursively typed container from a borrowed object.
 * @param value Non-null argument pinned by the enclosing call.
 * @return Owned value, including a new reference for Object results.
 * @throws std::exception On an incompatible type, out-of-range value or Python failure.
 */
template <class T>
T Read(Handle value) {
    static_assert(std::same_as<T, std::remove_cvref_t<T>>, "request an owned result type");
    if constexpr (std::same_as<T, Object>) {
        return T(Retain(value));
    } else if constexpr (std::same_as<T, std::nullptr_t>) {
        if (!IsNone(value)) {
            throw std::invalid_argument("expected None");
        }
        return nullptr;
    } else if constexpr (std::same_as<T, bool>) {
        return ReadBool(value);
    } else if constexpr (std::is_enum_v<T>) {
        return static_cast<T>(Read<std::underlying_type_t<T>>(value));
    } else if constexpr (std::integral<T>) {
        /*
         * Check the destination width before narrowing, including char and enum bases.
         */
        if constexpr (std::is_signed_v<T>) {
            const auto number = ReadSigned(value);
            if (number < std::numeric_limits<T>::min() || number > std::numeric_limits<T>::max())
                [[unlikely]] {
                throw std::overflow_error("signed integer out of range");
            }
            return static_cast<T>(number);
        } else {
            const auto number = ReadUnsigned(value);
            if (number > std::numeric_limits<T>::max()) [[unlikely]] {
                throw std::overflow_error("unsigned integer out of range");
            }
            return static_cast<T>(number);
        }
    } else if constexpr (std::floating_point<T>) {
        /*
         * Preserve Python infinities and NaNs but reject overflow of finite values.
         */
        const double number = ReadNumber(value);
        if constexpr (sizeof(T) < sizeof(double)) {
            if (std::isfinite(number) && std::abs(number) > std::numeric_limits<T>::max()) {
                throw std::overflow_error("floating-point value out of range");
            }
        }
        return static_cast<T>(number);
    } else if constexpr (std::same_as<T, std::string>) {
        return std::string(ReadText(value).view_);
    } else if constexpr (std::same_as<T, std::vector<std::byte>>) {
        /*
         * An owned result must survive deletion of the Python bytes object.
         */
        const auto bytes = ReadBytes(value);
        return T(bytes.begin(), bytes.end());
    } else if constexpr (kMemberOf<T, std::optional>) {
        return IsNone(value) ? T{} : T{Read<typename T::value_type>(value)};
    } else if constexpr (kMemberOf<T, std::shared_ptr>) {
        using ElementType = typename T::element_type;
        return std::static_pointer_cast<ElementType>(Instance(value, typeid(ElementType)));
    } else if constexpr (kMemberOf<T, std::vector>) {
        /*
         * Reserve once and construct each converted element in its final container.
         */
        const auto count = Count(value);
        T          result;
        result.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            result.emplace_back(Read<typename T::value_type>(Element(value, index)));
        }
        return result;
    } else if constexpr (Mapping<T>) {
        /*
         * Keep the dictionary pinned throughout iteration and reject key collisions.
         */
        T              result;
        std::ptrdiff_t position = 0;
        Handle         key      = nullptr;
        Handle         item     = nullptr;
        while (Next(value, position, key, item)) {
            if (!result
                     .emplace(Read<typename T::key_type>(key), Read<typename T::mapped_type>(item))
                     .second) {
                throw std::invalid_argument("duplicate converted dictionary key");
            }
        }
        return result;
    } else if constexpr (Product<T>) {
        if (Count(value) != std::tuple_size_v<T>) {
            throw std::invalid_argument("unexpected tuple length");
        }
        return [value]<std::size_t... I>(std::index_sequence<I...>) {
            return T{Read<std::tuple_element_t<I, T>>(Element(value, I))...};
        }(std::make_index_sequence<std::tuple_size_v<T>>{});
    } else {
        static_assert(std::is_void_v<T>, "unsupported result type, use an owning type or Object");
    }
}

/**
 * @brief Materialize a host value exactly once with no intermediate dynamic value model.
 * @param value Borrowed input, retained when it is already a Python object.
 * @return Owned Python value.
 * @throws std::exception On invalid input or Python allocation failure.
 */
template <class T>
Owned Write(T&& value) {
    using U = std::remove_cvref_t<T>;
    if constexpr (std::same_as<U, Object>) {
        return Retain(Borrow(value));
    } else if constexpr (std::same_as<U, std::nullptr_t>) {
        return None();
    } else if constexpr (std::same_as<U, bool>) {
        return WriteBool(value);
    } else if constexpr (std::is_enum_v<U>) {
        return Write(static_cast<std::underlying_type_t<U>>(value));
    } else if constexpr (Number<U>) {
        return Check(MakeNumber(value));
    } else if constexpr (std::is_array_v<U> && std::same_as<std::remove_extent_t<U>, char>) {
        /*
         * Preserve embedded nulls but omit the terminator of a string literal.
         */
        constexpr std::size_t kSize = std::extent_v<U>;
        return WriteText({value, kSize - (value[kSize - 1] == '\0')});
    } else if constexpr (std::convertible_to<T, std::string_view>) {
        if constexpr (std::is_pointer_v<U>) {
            if (!value) {
                return None();
            }
        }
        return WriteText(value);
    } else if constexpr (Binary<U>) {
        return WriteBytes(value);
    } else if constexpr (kMemberOf<U, std::optional>) {
        return value ? Write(*value) : None();
    } else if constexpr (kMemberOf<U, std::vector>) {
        /*
         * Fill the preallocated list in order. A partial list owns all completed slots.
         */
        auto list = NewSequence(value.size(), false);
        for (std::size_t index = 0; index < value.size(); ++index) {
            Fill(list.Get(), index, Write(std::as_const(value)[index]));
        }
        return list;
    } else if constexpr (Mapping<U>) {
        /*
         * Each assignment retains its key and value before the temporaries expire.
         */
        auto dict = Dictionary();
        for (const auto& [key, item] : value) {
            SetItem(dict.Get(), Write(key).Get(), Write(item).Get());
        }
        return dict;
    } else if constexpr (Product<U>) {
        /*
         * Expand heterogeneous fields at compile time without an iterator allocation.
         */
        auto tuple = NewSequence(std::tuple_size_v<U>, true);
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            (Fill(tuple.Get(), I, Write(std::get<I>(value))), ...);
        }(std::make_index_sequence<std::tuple_size_v<U>>{});
        return tuple;
    } else {
        static_assert(!std::same_as<U, U>, "unsupported input type, wrap native instances first");
    }
}

}

#endif
