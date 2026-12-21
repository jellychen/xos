/**
 * @file material-data-layout.h
 * @brief Describes additional PBR maps that share one texture binding.
 */

#ifndef NXR_RENDER_ADAPTER_MATERIAL_DATA_LAYOUT_H
#define NXR_RENDER_ADAPTER_MATERIAL_DATA_LAYOUT_H

#include "../scene/material/standard-parameters.h"

#include <glm/vec4.hpp>

#include <array>
#include <cstddef>
#include <memory>

namespace XOS::Nerion::Detail {

/**
 * @brief Borrow the data-map sources and describe their independently sampled mip chains.
 * @details Construct from the same material snapshot for uniform and texture preparation.
 */
class MaterialDataLayout final {
public:

    /**
     * @brief Binding order of ancillary PBR maps in the fragment shader.
     */
    enum Slot : unsigned {
        ANISOTROPY,
        FILM,
        FILM_THICKNESS,
        SHEEN_COLOR,
        SHEEN_ROUGHNESS,
        /**
         * @brief Linear red-channel multiplier for the rough diffuse lobe.
         */
        DIFFUSE_ROUGHNESS,
        /**
         * @brief Green-channel coverage, independent of the PBR occlusion sampler.
         */
        ALPHA,
        COUNT,
    };

    /**
     * @brief One region per map, followed by the atlas row shift and each sampler's flags.
     */
    static constexpr unsigned row_count_ = COUNT + (COUNT + 4) / 4;

    /**
     * @brief Borrow the material's active sources and compute any required packed layout.
     * @param material Standard material whose textures remain valid while this layout is used.
     */
    explicit MaterialDataLayout(const MeshStandardParameters* material);

    /**
     * @brief Check whether any texel can contribute thin-film interference.
     * @param material Authored immutable Standard material.
     * @return True for positive coverage and potentially nonzero thickness.
     */
    [[nodiscard]] static bool UsesFilm(const MeshStandardParameters& material) noexcept;

    /**
     * @brief Check whether any fiber color channel is visible.
     * @param material Authored immutable Standard material.
     * @return True for a positive sheen color component.
     */
    [[nodiscard]] static bool UsesSheen(const MeshStandardParameters& material) noexcept;

    /**
     * @brief Return the canonical texture owner for a map, if the material samples it.
     * @param slot Material map slot to retrieve.
     * @return Borrowed source without per-use UV transforms, or null.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>* Source(unsigned slot) const noexcept {
        return sources_[slot];
    }

    /**
     * @brief Return the first source if all occupied slots can share its native sampler.
     * @return Texture owner for direct sampling, or null when absent or packed.
     */
    [[nodiscard]] const std::shared_ptr<const Texture>* Direct() const noexcept {
        return direct_;
    }

    /**
     * @brief Tell whether the film can contribute at any texel of its thickness map.
     */
    [[nodiscard]] bool FilmEnabled() const noexcept {
        return film_enabled_;
    }

    /**
     * @brief Tell whether the material enables a visible fiber layer.
     */
    [[nodiscard]] bool SheenEnabled() const noexcept {
        return sheen_enabled_;
    }

    /**
     * @brief Return per-source origins, base extents and packed sampler states.
     * @return Shader rows. The first row following the regions is negative without maps, zero for a
     * native binding, and the atlas row-width shift for packed maps.
     */
    [[nodiscard]] const std::array<glm::vec4, row_count_>& Rows() const noexcept {
        return rows_;
    }

    /**
     * @brief Return the immutable atlas dimensions, or zero when using a native binding.
     */
    [[nodiscard]] PixelSize Extent() const noexcept {
        return extent_;
    }

    /**
     * @brief Return the linear texel offset of a packed source's base level.
     * @param slot Material map slot to locate within the atlas.
     * @return Offset for construction of the atlas image.
     */
    [[nodiscard]] std::size_t Offset(unsigned slot) const noexcept {
        return offsets_[slot];
    }

private:

    /**
     * @brief Active canonical source handles borrowed from the material's bindings.
     */
    std::array<const std::shared_ptr<const Texture>*, COUNT> sources_{};

    /**
     * @brief Native binding when one source and sampler satisfy all occupied slots.
     */
    const std::shared_ptr<const Texture>* direct_{};

    /**
     * @brief Whether some film thickness can be positive at nonzero coverage.
     */
    bool film_enabled_{};

    /**
     * @brief Whether at least one channel has positive fiber reflectance.
     */
    bool sheen_enabled_{};

    /**
     * @brief Metadata rows consumed by the fragment shader's optional packed sampler.
     */
    std::array<glm::vec4, row_count_> rows_{};

    /**
     * @brief Base texel locations before row conversion.
     */
    std::array<std::size_t, COUNT> offsets_{};

    /**
     * @brief Dimensions of the combined image.
     */
    PixelSize extent_{};
};

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_MATERIAL_DATA_LAYOUT_H
