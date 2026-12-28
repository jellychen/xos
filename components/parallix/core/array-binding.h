/**
 * @file array-binding.h
 * @brief Normalize contiguous C++20 ranges for a synchronous launch.
 */

#ifndef PARALLIX_CORE_ARRAY_BINDING_H
#define PARALLIX_CORE_ARRAY_BINDING_H

#include <array>
#include <concepts>
#include <span>
#include <utility>

namespace XOS::Parallix::Detail {

/**
 * @brief Accept mutable float ranges or borrowed sequences of mutable spans.
 */
template <typename T>
concept ArrayBinding = std::convertible_to<T, std::span<float>> ||
                       std::convertible_to<T, std::span<const std::span<float>>>;

/**
 * @brief Borrow one dense buffer or a dynamic argument list without heap allocation.
 * @param arrays Live storage through the synchronous call.
 * @return One inline span or the caller's existing span list.
 */
template <ArrayBinding Arrays>
[[nodiscard]] auto BindArrays(Arrays&& arrays) {
    if constexpr (std::convertible_to<Arrays, std::span<float>>) {
        return std::array{std::span<float>(std::forward<Arrays>(arrays))};
    } else {
        return std::span<const std::span<float>>(std::forward<Arrays>(arrays));
    }
}

}  // namespace XOS::Parallix::Detail

#endif
