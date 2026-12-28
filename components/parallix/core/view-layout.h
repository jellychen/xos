/**
 * @file view-layout.h
 * @brief Share logical dimensions and physical array strides across execution targets.
 */

#ifndef PARALLIX_CORE_VIEW_LAYOUT_H
#define PARALLIX_CORE_VIEW_LAYOUT_H

#include "dispatch.h"

#include <array>

namespace XOS::Parallix::Detail {

/**
 * @brief Logical element count.
 */
inline constexpr std::uint32_t kViewSize = 0;

/**
 * @brief Number of dimensions.
 */
inline constexpr std::uint32_t kViewRank = 1;

/**
 * @brief First of four padded dimensions.
 */
inline constexpr std::uint32_t kViewExtent = 2;

/**
 * @brief First of four signed element strides encoded modulo 2^32.
 */
inline constexpr std::uint32_t kViewStride = 6;

/**
 * @brief Offset from the lowest physical address to the logical origin.
 */
inline constexpr std::uint32_t kViewOrigin = 10;

/**
 * @brief Nonzero when flat indices require remapping.
 */
inline constexpr std::uint32_t kViewStrided = 11;

/**
 * @brief One for a bound allocation, including an empty slice with a live base.
 */
inline constexpr std::uint32_t kViewPresent = 12;

/**
 * @brief Word count of a complete layout.
 */
inline constexpr std::uint32_t kViewWords = 13;

/**
 * @brief Runtime metadata shared by CPU execution and device argument packing.
 */
using ViewLayout = std::array<std::uint32_t, kViewWords>;

/**
 * @brief Count ordinary or explicitly strided arrays.
 * @param dispatch Borrowed launch.
 * @return Number of float bindings.
 */
[[nodiscard]] std::size_t ArrayCount(const Dispatch& dispatch) noexcept;

/**
 * @brief Select the physical interval to upload for one validated array.
 * @param dispatch Checked launch.
 * @param slot Float binding index.
 * @return Active span including any strided gaps.
 */
[[nodiscard]] std::span<float> ActiveStorage(const Dispatch& dispatch, std::size_t slot) noexcept;

/**
 * @brief Encode a shape independently of the launch domain.
 * @param dispatch Checked launch.
 * @param slot Float binding index.
 * @return Fixed-width descriptor for one array.
 */
[[nodiscard]] ViewLayout Describe(const Dispatch& dispatch, std::size_t slot) noexcept;

/**
 * @brief Locate an array field after the shape, scalar and table descriptors.
 * @param kernel Frozen program.
 * @param slot Binding index.
 * @param field Word index inside the array descriptor.
 * @return Word offset in the shared argument block.
 */
[[nodiscard]] std::uint32_t
ViewOffset(const Kernel& kernel, std::size_t slot, std::size_t field) noexcept;

}  // namespace XOS::Parallix::Detail

#endif
