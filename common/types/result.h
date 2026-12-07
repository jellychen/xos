/**
 * @file result.h
 * @brief Holds either a successful value or a typed error.
 */

#ifndef COMMON_TYPES_RESULT_H
#define COMMON_TYPES_RESULT_H

#include <cstddef>
#include <type_traits>
#include <utility>
#include <variant>

namespace XOS::Common {

/**
 * @brief A tagged value or error constructed by Success() or Failure().
 * @tparam T Owned value type, or void for operations without a payload.
 * @tparam E Owned error type.
 * @details Construction and moving preserve the active alternative. Assignment is disabled
 *          so a throwing payload cannot leave a live result without either alternative.
 */
template <class T, class E>
class [[nodiscard]] Result final {
public:

    /**
     * @brief Payload used to represent success, including a unit type for void.
     */
    using ValueType = std::conditional_t<std::is_void_v<T>, std::monostate, T>;

    /**
     * @brief Own a successful value.
     * @tparam Payload Input type used to construct the success payload.
     * @param value Payload forwarded into result storage.
     * @return Result holding the value.
     * @throws Any exception from constructing the payload.
     */
    template <class Payload = ValueType>
        requires(!std::is_void_v<T> && std::is_constructible_v<ValueType, Payload &&>)
    [[nodiscard]] static constexpr Result Success(Payload&& value) {
        return Result(std::in_place_index<0>, std::forward<Payload>(value));
    }

    /**
     * @brief Represent success without a payload.
     * @return Successful result.
     */
    [[nodiscard]] static constexpr Result Success()
        requires std::is_void_v<T>
    {
        return Result(std::in_place_index<0>, std::monostate{});
    }

    /**
     * @brief Own an error.
     * @tparam Error Input type used to construct the error payload.
     * @param error Error forwarded into result storage.
     * @return Result holding the error.
     * @throws Any exception from constructing the error.
     */
    template <class Error = E>
        requires std::is_constructible_v<E, Error&&>
    [[nodiscard]] static constexpr Result Failure(Error&& error) {
        return Result(std::in_place_index<1>, std::forward<Error>(error));
    }

    /**
     * @brief Copy the active alternative when both payload types are copyable.
     * @param other Result to copy.
     * @throws Any exception from copying the active payload.
     */
    constexpr Result(const Result& other) = default;

    /**
     * @brief Move the active alternative, leaving its source payload moved from.
     * @param other Result to move from.
     * @throws Any exception from moving the active payload.
     */
    constexpr Result(Result&& other) = default;

    /**
     * @brief Check which alternative is active.
     * @return True when the operation succeeded.
     */
    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return storage_.index() == 0;
    }

    /**
     * @brief Borrow a mutable success payload or check a void success.
     * @return Payload reference valid for the lifetime of this result, or void.
     * @throws std::bad_variant_access If the result holds an error.
     */
    constexpr decltype(auto) GetValue() & {
        if constexpr (std::is_void_v<T>) {
            static_cast<void>(std::get<0>(storage_));
        } else {
            return std::get<0>(storage_);
        }
    }

    /**
     * @brief Borrow an immutable success payload or check a void success.
     * @return Payload reference valid for the lifetime of this result, or void.
     * @throws std::bad_variant_access If the result holds an error.
     */
    constexpr decltype(auto) GetValue() const& {
        if constexpr (std::is_void_v<T>) {
            static_cast<void>(std::get<0>(storage_));
        } else {
            return std::get<0>(storage_);
        }
    }

    /**
     * @brief Access the success payload for moving or check a void success.
     * @return Rvalue reference to the owned payload, or void.
     * @throws std::bad_variant_access If the result holds an error.
     */
    constexpr decltype(auto) GetValue() && {
        if constexpr (std::is_void_v<T>) {
            static_cast<void>(std::get<0>(storage_));
        } else {
            return std::get<0>(std::move(storage_));
        }
    }

    /**
     * @brief Borrow a mutable error.
     * @return Error reference valid for the lifetime of this result.
     * @throws std::bad_variant_access If the result succeeded.
     */
    [[nodiscard]] constexpr E& GetError() & {
        return std::get<1>(storage_);
    }

    /**
     * @brief Borrow an immutable error.
     * @return Error reference valid for the lifetime of this result.
     * @throws std::bad_variant_access If the result succeeded.
     */
    [[nodiscard]] constexpr const E& GetError() const& {
        return std::get<1>(storage_);
    }

    /**
     * @brief Access the error payload for moving.
     * @return Rvalue reference to the owned error.
     * @throws std::bad_variant_access If the result succeeded.
     */
    [[nodiscard]] constexpr E&& GetError() && {
        return std::get<1>(std::move(storage_));
    }

private:

    /**
     * @brief Initialize the chosen alternative directly, even when both types match.
     * @tparam Index Variant alternative index.
     * @tparam Payload Type of the supplied payload.
     * @param index Tag selecting value or error storage.
     * @param payload Object used to initialize that storage.
     * @throws Any exception from constructing the active payload.
     */
    template <std::size_t Index, class Payload>
    constexpr Result(std::in_place_index_t<Index> index, Payload&& payload)
        : storage_(index, std::forward<Payload>(payload)) {
    }

    /**
     * @brief Inline storage for the value at index zero or the error at index one.
     */
    std::variant<ValueType, E> storage_;
};

}  // namespace XOS::Common

#endif  // COMMON_TYPES_RESULT_H
