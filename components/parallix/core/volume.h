/**
 * @file volume.h
 * @brief Own a portable dense volume with an invertible index-to-world transform.
 */

#ifndef PARALLIX_CORE_VOLUME_H
#define PARALLIX_CORE_VOLUME_H

#include "point.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Store one dense zero-based lattice for device sampling and bounded voxel writes.
 * Each element has a stable linear index (x * ny + y) * nz + z.
 */
class Volume final {
public:

    /**
     * @brief Copy a dense f32 field and prepare both affine transforms.
     * @param shape Positive xyz dimensions with product at most INT32_MAX.
     * @param values One voxel per cell, in increasing linear index order.
     * @param background Value of all voxels outside the lattice.
     * @param matrix Three rows mapping index displacements to world displacements.
     * @param translation World position of voxel (0, 0, 0).
     * @throws std::invalid_argument For invalid shape, length or transform.
     * @throws std::length_error For an unaddressable voxel count or table size.
     */
    Volume(
        std::array<std::uint32_t, 3> shape,
        std::span<const float>       values,
        float                        background  = 0.0f,
        const std::array<Point3, 3>& matrix      = identity_,
        const Point3&                translation = {});

    /**
     * @brief Copy a dense signed i32 field and prepare both affine transforms.
     * @param shape Positive xyz dimensions with product at most INT32_MAX.
     * @param values One voxel per cell, in increasing linear index order.
     * @param background Value of all voxels outside the lattice.
     * @param matrix Three rows mapping index displacements to world displacements.
     * @param translation World position of voxel (0, 0, 0).
     * @throws std::invalid_argument For invalid shape, length or transform.
     * @throws std::length_error For an unaddressable voxel count or table size.
     */
    Volume(
        std::array<std::uint32_t, 3>  shape,
        std::span<const std::int32_t> values,
        std::int32_t                  background  = 0,
        const std::array<Point3, 3>&  matrix      = identity_,
        const Point3&                 translation = {});

    /**
     * @brief Copy a dense vec3f field and prepare both affine transforms.
     * @param shape Positive xyz dimensions with product at most INT32_MAX.
     * @param values One voxel per cell, in increasing linear index order.
     * @param background Value of all voxels outside the lattice.
     * @param matrix Three rows mapping index displacements to world displacements.
     * @param translation World position of voxel (0, 0, 0).
     * @throws std::invalid_argument For invalid shape, length or transform.
     * @throws std::length_error For an unaddressable voxel count or table size.
     */
    Volume(
        std::array<std::uint32_t, 3> shape,
        std::span<const Point3>      values,
        const Point3&                background  = {},
        const std::array<Point3, 3>& matrix      = identity_,
        const Point3&                translation = {});

    /**
     * @brief Borrow packed storage for a Table binding through synchronous dispatch.
     * @return Read-only words valid until the volume is replaced or destroyed.
     */
    [[nodiscard]] std::span<const std::uint32_t> Words() const noexcept {
        return words_;
    }

    /**
     * @brief Get the exact word count required by an AtomicBuffer binding.
     * @return Header and voxel length in 32-bit words.
     */
    [[nodiscard]] std::uint32_t WordCount() const noexcept {
        return static_cast<std::uint32_t>(words_.size());
    }

    /**
     * @brief Borrow storage exclusively for a writable AtomicBuffer dispatch.
     * @return Words valid until replacement or destruction. Keep the header intact.
     * @details Bind AtomicBuffer("field", field.WordCount()) in the kernel and
     * pass field.MutableWords() in the matching Dispatch atomic slot. Do not
     * access the volume concurrently with the launch.
     */
    [[nodiscard]] std::span<std::uint32_t> MutableWords() noexcept {
        return words_;
    }

private:

    /**
     * @brief Default transform maps one lattice unit to one world unit.
     */
    static constexpr std::array<Point3, 3> identity_{
        {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}
    };

    /**
     * @brief Header, affine maps and contiguous voxel data.
     */
    std::vector<std::uint32_t> words_;
};

}  // namespace XOS::Parallix

#endif
