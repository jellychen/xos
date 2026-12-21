/**
 * @file layers.h
 * @brief A 32-channel visibility mask shared by scene nodes and cameras.
 */

#ifndef NXR_RENDER_SCENE_LAYERS_H
#define NXR_RENDER_SCENE_LAYERS_H

#include <cstdint>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Add a node to layers with Enable and choose a camera's layers with Set or Enable.
 * @details A camera and a drawable or light must share at least one layer. The default is layer 0.
 */
struct Layers {
    /**
     * @brief Bit mask in which bit zero is layer 0 and bit 31 is layer 31.
     */
    std::uint32_t mask_{1};

    /**
     * @brief Replace membership with one layer.
     * @param layer Layer index in [0, 31].
     * @throws std::out_of_range If the index exceeds 31.
     */
    constexpr void Set(unsigned layer) {
        mask_ = Bit(layer);
    }

    /**
     * @brief Add membership in one layer.
     * @param layer Layer index in [0, 31].
     * @throws std::out_of_range If the index exceeds 31.
     */
    constexpr void Enable(unsigned layer) {
        mask_ |= Bit(layer);
    }

    /**
     * @brief Enable all 32 layers.
     */
    constexpr void EnableAll() noexcept {
        mask_ = 0xffffffffu;
    }

    /**
     * @brief Invert membership in one layer.
     * @param layer Layer index in [0, 31].
     * @throws std::out_of_range If the index exceeds 31.
     */
    constexpr void Toggle(unsigned layer) {
        mask_ ^= Bit(layer);
    }

    /**
     * @brief Remove membership in one layer.
     * @param layer Layer index in [0, 31].
     * @throws std::out_of_range If the index exceeds 31.
     */
    constexpr void Disable(unsigned layer) {
        mask_ &= ~Bit(layer);
    }

    /**
     * @brief Remove membership in all layers.
     */
    constexpr void DisableAll() noexcept {
        mask_ = 0;
    }

    /**
     * @brief Test whether one layer is enabled.
     * @param layer Layer index in [0, 31].
     * @return Whether the layer belongs to this mask.
     * @throws std::out_of_range If the index exceeds 31.
     */
    [[nodiscard]] constexpr bool IsEnabled(unsigned layer) const {
        return (mask_ & Bit(layer)) != 0;
    }

    /**
     * @brief Compare membership with another layer mask.
     * @param other Camera or scene-node mask.
     * @return Whether any layer belongs to both masks.
     */
    [[nodiscard]] constexpr bool Test(Layers other) const noexcept {
        return (mask_ & other.mask_) != 0;
    }

private:

    /**
     * @brief Check the index before using it as a shift count.
     * @param layer Requested channel.
     * @return Single-bit mask of that layer.
     * @throws std::out_of_range If the shift is outside the 32-bit range.
     */
    [[nodiscard]] static constexpr std::uint32_t Bit(unsigned layer) {
        if (layer >= 32) {
            throw std::out_of_range("NXR layer indices must be between 0 and 31");
        }
        return std::uint32_t{1} << layer;
    }
};

}  // namespace XOS::Nerion
#endif
