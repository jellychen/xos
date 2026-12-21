/**
 * @file color-lut.h
 * @brief Immutable RGB lookup volume for grading a View or a composed frame.
 */

#ifndef NXR_RENDER_POSTPROCESS_COLOR_LUT_H
#define NXR_RENDER_POSTPROCESS_COLOR_LUT_H

#include "../core/vec3.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace XOS::Nerion {

struct Image;

/**
 * @brief A cubic lookup ordered with red varying fastest, then green, then blue.
 * @details Create the volume once and share it with PostEffect::Lut. Every device uploads it
 * lazily and reuses its resident texture between Views and submissions.
 */
class ColorLut final {
public:

    /**
     * @brief Pack float RGB samples into a half-float volume with an optional input range.
     * @param size Number of samples on each axis, from 2 through 256.
     * @param samples Exactly size cubed RGB values, with finite components in half-float range.
     * @param minimum Smallest input RGB at the first lattice point.
     * @param maximum Largest input RGB at the final lattice point.
     * @return Shared lookup for creating any number of grading passes.
     */
    [[nodiscard]] static std::shared_ptr<const ColorLut> FromSamples(
        unsigned              size,
        std::span<const Vec3> samples,
        const Vec3&           minimum = {},
        const Vec3&           maximum = {1, 1, 1});

    /**
     * @brief Read a .cube, .3dl, or horizontal or vertical PNG/JPEG strip.
     * @param path Local file containing a three-dimensional color lookup.
     * @param flipVertical Flip an image strip vertically before unpacking its blue slices.
     * @return Shared volume. Text tables do not use the image flip option.
     */
    [[nodiscard]] static std::shared_ptr<const ColorLut> Load(
        const std::filesystem::path& path,
        bool                         flipVertical = false);

    /**
     * @brief Parse a standalone 3D .cube table and retain its RGB input domain.
     * @param text ASCII table with exactly size cubed RGB rows.
     * @return Shared lookup with half-float storage.
     */
    [[nodiscard]] static std::shared_ptr<const ColorLut> ParseCube(std::string_view text);

    /**
     * @brief Parse a uniform-grid .3dl table with the same byte normalization as Three.js.
     * @param text Grid positions followed by size cubed code-value triplets, blue varying first.
     * @return Shared lookup in RGBA8 storage.
     */
    [[nodiscard]] static std::shared_ptr<const ColorLut> Parse3dl(std::string_view text);

    /**
     * @brief Unpack a linear RGBA8 strip with successive square blue slices.
     * @param image Top-down RGBA8 image with extent N²×N or N×N².
     * @param flipVertical Whether the image is read from its last row first.
     * @return Shared lookup with exact RGB bytes. Any image alpha is ignored.
     */
    [[nodiscard]] static std::shared_ptr<const ColorLut> FromImageStrip(
        const Image& image,
        bool         flipVertical = false);

    /**
     * @brief Number of voxels on each lattice axis.
     */
    [[nodiscard]] unsigned Size() const noexcept {
        return size_;
    }

    /**
     * @brief First input color of the calibrated lattice.
     */
    [[nodiscard]] Vec3 DomainMinimum() const noexcept {
        return minimum_;
    }

    /**
     * @brief Reciprocal lengths used to normalize inputs to the volume.
     */
    [[nodiscard]] Vec3 InverseDomain() const noexcept {
        return inverse_domain_;
    }

    /**
     * @brief Sample straight RGB using the same clamped trilinear lattice as the GPU pass.
     * @param color Linear input in the calibrated domain.
     * @return Graded color. Finite out-of-range inputs clamp to the nearest boundary.
     */
    [[nodiscard]] glm::vec3 Sample(glm::vec3 color) const noexcept;

    /**
     * @brief Whether voxels use half-float rather than normalized byte storage.
     */
    [[nodiscard]] bool IsHalfFloat() const noexcept;

    /**
     * @brief Borrow tightly packed RGBA voxels for a native 3D texture upload.
     */
    [[nodiscard]] std::span<const std::byte> Texels() const noexcept;

private:

    /**
     * @brief Native-ready storage for both byte and half-float lookup sources.
     */
    using Storage = std::variant<std::vector<std::uint8_t>, std::vector<std::uint16_t>>;

    /**
     * @brief Construct a validated volume with ownership of the packed texels.
     */
    ColorLut(unsigned size, Vec3 minimum, Vec3 maximum, Storage texels);

    /**
     * @brief Side length of the cubic lattice.
     */
    unsigned size_;

    /**
     * @brief Source RGB domain origin and reciprocal extents.
     */
    Vec3 minimum_;
    Vec3 inverse_domain_;

    /**
     * @brief Immutable texel bytes shared by each graphics backend.
     */
    Storage texels_;
};

}  // namespace XOS::Nerion
#endif
