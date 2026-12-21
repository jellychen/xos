/**
 * @file lit-material-binding.h
 * @brief Compare the effective forward material uniform payload at its native binding scope.
 */

#ifndef NXR_RENDER_ADAPTER_LIT_MATERIAL_BINDING_H
#define NXR_RENDER_ADAPTER_LIT_MATERIAL_BINDING_H

#include "lit-draw.h"

#include <array>
#include <cassert>
#include <cstddef>
#include <cstring>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Remember an uploaded material array for one program or render encoder.
 * @details Use after applying per-draw differences such as shadow reception and instancing.
 */
class LitMaterialBinding final {
public:

    /**
     * @brief Record the exact bytes that the backend is about to bind.
     * @param values Effective uniform range consumed by the native shader variant.
     * @pre The range is a nonempty prefix of the packed forward material array.
     * @return True if this shader input needs another upload at the current binding scope.
     */
    [[nodiscard]] bool Update(std::span<const glm::vec4> values) noexcept {
        const auto bytes = values.size_bytes();
        assert(bytes > 0 && bytes <= data_.size());
        // Comparing the payload avoids guessing whether two mutable scene materials still match.
        if (size_ == bytes && std::memcmp(data_.data(), values.data(), bytes) == 0) {
            return false;
        }
        std::memcpy(data_.data(), values.data(), bytes);
        size_ = bytes;
        return true;
    }

    /**
     * @brief Invalidate the cached payload when an unrelated shader writes the same binding.
     */
    void Reset() noexcept {
        size_ = 0;
    }

private:

    /**
     * @brief Native float bytes, initialized by the first binding of a nonempty material range.
     */
    std::array<std::byte, sizeof(decltype(LitDraw::parameters_))> data_;

    /**
     * @brief Number of valid bytes in the last issued binding, zero until the first upload.
     */
    std::size_t size_{};
};

}  // namespace XOS::Nerion::Detail
#endif
