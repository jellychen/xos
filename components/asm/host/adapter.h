/**
 * @file adapter.h
 * @brief Expands a portable call into a statically typed C++ function or method.
 */

#ifndef XOS_ASM_HOST_ADAPTER_H
#define XOS_ASM_HOST_ADAPTER_H

#include "value.h"

#include <functional>

namespace XOS::ASM::Detail {

/**
 * @brief Non-owning callback adapter. C++ performs the actual platform ABI call.
 */
template <auto Target, typename T, typename R, typename... Args>
struct Adapter {
    /**
     * @brief A receiver occupies one direct argument. Record results need caller storage.
     */
    static constexpr bool member_ = !std::is_void_v<T>;
    static constexpr bool packed_ = sizeof...(Args) + member_ > 4 ||
                                    ScalarType<R>() == Type::RECORD;

    /**
     * @brief Decodes arguments and calls the bound function without dynamic lookup.
     * @param context Receiver or zero.
     * @param inputs Contiguous argument words.
     * @param indices Indices of all declared parameters.
     * @return Native result, including void.
     */
    template <std::size_t... I>
    static R Call(
        Word                                       context,
        const Word*                                inputs,
        [[maybe_unused]] std::index_sequence<I...> indices) noexcept {
        if constexpr (member_) {
            static_assert(std::is_nothrow_invocable_v<decltype(Target), T&, Args...>);
            return std::invoke(
                Target, *reinterpret_cast<T*>(context), FromWord<Args>(inputs[I])...);
        } else {
            return Target(FromWord<Args>(inputs[I])...);
        }
    }

    /**
     * @brief Implements the existing four-word entry convention.
     * @param a First direct argument, receiver, or address of the input array.
     * @param b Second direct word or record output address.
     * @param c Third direct word or packed receiver.
     * @param d Last direct word.
     * @return Scalar bits, address of the copied record, or zero for void.
     */
    static Word Invoke(Word a, Word b, Word c, Word d) noexcept {
        const Word     words[]  = {a, b, c, d};
        const auto*    inputs   = packed_ ? reinterpret_cast<const Word*>(a) : words + member_;
        const Word     context  = packed_ ? c : a;
        constexpr auto kIndices = std::index_sequence_for<Args...>{};
        if constexpr (std::is_void_v<R>) {
            Call(context, inputs, kIndices);
            return 0;
        } else if constexpr (ScalarType<R>() == Type::RECORD) {
            const R value = Call(context, inputs, kIndices);
            std::memcpy(reinterpret_cast<void*>(b), std::addressof(value), sizeof(R));
            return b;
        } else {
            return ToWord(Call(context, inputs, kIndices));
        }
    }
};

}

#endif
