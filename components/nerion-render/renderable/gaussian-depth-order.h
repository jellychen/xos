/**
 * @file gaussian-depth-order.h
 * @brief Depth ordering for visible Gaussian instances.
 */

#ifndef NXR_RENDER_RENDERABLE_GAUSSIAN_DEPTH_ORDER_H
#define NXR_RENDER_RENDERABLE_GAUSSIAN_DEPTH_ORDER_H

#include <bit>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Sort far-to-near Gaussian depth without reducing its floating-point precision.
 */
class GaussianDepthOrder final {
public:

    /**
     * @brief Pack depth and source order into one sortable key.
     * @param depth Finite Z coordinate in right-handed camera space.
     * @param index Source position used to break ties deterministically.
     * @return Key whose high 32 bits sort by depth and low 32 bits hold the source index.
     */
    [[nodiscard]] static std::uint64_t Key(float depth, std::uint32_t index) noexcept {
        static_assert(
            std::numeric_limits<float>::is_iec559 && sizeof(float) == sizeof(std::uint32_t));

        // Both signs of zero compare equally. Flip or complement the sign/magnitude bits
        // so unsigned comparison follows increasing numeric depth across the sign boundary.
        const auto bits    = std::bit_cast<std::uint32_t>(depth == 0.0f ? 0.0f : depth);
        const auto ordered = bits ^ ((bits >> 31) != 0 ? 0xffffffffu : 0x80000000u);
        return std::uint64_t{ordered} << 32 | index;
    }

    /**
     * @brief Sort compacted keys whose source indices are initially ascending.
     * @param keys Visible keys in source order. This storage may be overwritten.
     * @return Ordered keys borrowed until the next sort or modification of the input storage.
     */
    [[nodiscard]] std::span<const std::uint64_t> Sort(std::span<std::uint64_t> keys);

private:

    /**
     * @brief Alternate key storage and one writable histogram per contiguous block.
     */
    std::vector<std::uint64_t> scratch_;
    std::vector<std::uint32_t> offsets_;
};

}  // namespace XOS::Nerion::Detail
#endif
