/**
 * @file value.h
 * @brief Defines word packing and by-value record identities for host calls.
 */

#ifndef XOS_ASM_HOST_VALUE_H
#define XOS_ASM_HOST_VALUE_H

#include "../instruction.h"

#include <array>
#include <bit>
#include <cstddef>
#include <cstring>
#include <memory>
#include <type_traits>
#include <utility>

namespace XOS::ASM {

/**
 * @brief Scalar types recognized by the expression translator.
 */
enum class Type {
    /**
     * @brief No value, used for effect-only function calls.
     */
    VOID_VALUE,
    /**
     * @brief Unsigned byte.
     */
    U8,
    /**
     * @brief Signed byte.
     */
    I8,
    /**
     * @brief Unsigned 16-bit integer.
     */
    U16,
    /**
     * @brief Signed 16-bit integer.
     */
    I16,
    /**
     * @brief Unsigned 32-bit integer.
     */
    U32,
    /**
     * @brief Signed 32-bit integer.
     */
    I32,
    /**
     * @brief Unsigned 64-bit integer and address representation.
     */
    U64,
    /**
     * @brief Signed 64-bit integer.
     */
    I64,
    /**
     * @brief Single-precision floating point.
     */
    F32,
    /**
     * @brief Double-precision floating point.
     */
    F64,
    /**
     * @brief Opaque trivially copyable value with a checked C++ type identity.
     */
    RECORD
};

/**
 * @brief Classifies supported C++ arithmetic types without exposing their platform names.
 * @return Matching scalar type.
 */
template <typename T>
[[nodiscard]] constexpr Type ScalarType() noexcept {
    using Value = std::remove_cv_t<T>;
    if constexpr (std::is_void_v<Value>) {
        return Type::VOID_VALUE;
    } else if constexpr (std::is_class_v<Value>) {
        static_assert(
            std::is_trivially_copyable_v<Value> && std::is_trivially_copy_constructible_v<Value>);
        return Type::RECORD;
    } else if constexpr (std::is_same_v<Value, float>) {
        return Type::F32;
    } else if constexpr (std::is_same_v<Value, double>) {
        return Type::F64;
    } else {
        static_assert(
            std::is_integral_v<Value> && !std::is_same_v<Value, bool> && sizeof(Value) <= 8);
        return static_cast<Type>(
            1 + 2 * std::countr_zero(static_cast<unsigned>(sizeof(Value))) +
            std::is_signed_v<Value>);
    }
}

/**
 * @brief Packs one numeric value into the word calling convention.
 * @param value Host value.
 * @return Preserved floating bit pattern or extended integer.
 */
template <typename T>
[[nodiscard]] constexpr Word ToWord(T value) noexcept {
    static_assert(ScalarType<T>() != Type::RECORD);
    if constexpr (ScalarType<T>() == Type::F32) {
        return std::bit_cast<std::uint32_t>(value);
    } else if constexpr (ScalarType<T>() == Type::F64) {
        return std::bit_cast<Word>(value);
    } else {
        return static_cast<Word>(value);
    }
}

/**
 * @brief Unpacks a word with the specified host type.
 * @param value Word returned by the entry or passed by a caller.
 * @return Scalar with matching bit representation.
 */
template <typename T>
[[nodiscard]] constexpr T FromWord(Word value) noexcept {
    if constexpr (ScalarType<T>() == Type::RECORD) {
        /*
         * A record can be more strictly aligned than a word. Copy its representation
         * before creating a typed value, without dereferencing an unaligned T pointer.
         */
        std::array<std::byte, sizeof(T)> copy;
        std::memcpy(copy.data(), reinterpret_cast<const void*>(value), sizeof(T));
        return std::bit_cast<T>(copy);
    } else if constexpr (ScalarType<T>() == Type::F32) {
        return std::bit_cast<float>(static_cast<std::uint32_t>(value));
    } else if constexpr (ScalarType<T>() == Type::F64) {
        return std::bit_cast<double>(value);
    } else {
        return static_cast<T>(value);
    }
}

namespace Detail {

/**
 * @brief Maximum simultaneous temporary words in the typed callback workspace.
 */
inline constexpr std::size_t kWorkspaceLimit = 8192;

/**
 * @brief Static type token. Distinct C++ record types have distinct object addresses.
 */
struct Record {
    /**
     * @brief Number of bytes copied by the call adapter.
     */
    std::size_t size_;
};

/**
 * @brief One addressable object per unqualified record type.
 */
template <typename T>
inline constexpr Record kRecord{sizeof(T)};

/**
 * @brief Returns an identity token only for supported record types.
 * @return Permanent record identity or null for scalar and void types.
 */
template <typename T>
[[nodiscard]] constexpr const Record* Identity() noexcept {
    if constexpr (ScalarType<T>() == Type::RECORD) {
        return &kRecord<std::remove_cv_t<T>>;
    }
    return nullptr;
}

/**
 * @brief Encodes a scalar or borrows a by-value argument for one synchronous call.
 * @param value Copy owned by the typed entry until decoding completes.
 * @return Scalar bits or the address of the live copy.
 */
template <typename T>
[[nodiscard]] Word Argument(const T& value) noexcept {
    if constexpr (ScalarType<T>() == Type::RECORD) {
        return reinterpret_cast<Word>(std::addressof(value));
    } else {
        return ToWord(value);
    }
}

}
}

#endif
