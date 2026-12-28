/**
 * @file hash-grid.h
 * @brief Build a reusable spatial hash for device-side particle queries.
 */

#ifndef PARALLIX_CORE_HASH_GRID_H
#define PARALLIX_CORE_HASH_GRID_H

#include "point.h"

#include <cstdint>
#include <span>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Own a fixed-resolution grid. Rebuild exclusively between synchronous launches.
 */
class HashGrid final {
public:

    /**
     * @brief Choose fixed physical dimensions for the wrapping spatial hash.
     * @param x Positive number of cells along X.
     * @param y Positive number of cells along Y.
     * @param z Positive number of cells along Z.
     * @throws std::invalid_argument For zero dimensions or a product exceeding INT32_MAX.
     */
    HashGrid(std::uint32_t x, std::uint32_t y, std::uint32_t z);

    /**
     * @brief Build a binary32 grid after validation.
     * @param points Borrowed finite positions in original ID order.
     * @param cellWidth Positive cell size with a finite reciprocal.
     * @param groups Optional borrowed group IDs, one per point. Empty disables filtering.
     * @throws std::invalid_argument For invalid coordinates, group count or cell size.
     * @throws std::length_error For data exceeding 32-bit addressing.
     */
    void Build(
        std::span<const Point3>       points,
        float                         cellWidth,
        std::span<const std::int32_t> groups = {});

    /**
     * @brief Build a binary16 grid by rounding binary32 positions and the cell width.
     * @param points Borrowed finite positions in original ID order.
     * @param cellWidth Positive cell size with a finite reciprocal.
     * @param groups Optional borrowed group IDs, one per point. Empty disables filtering.
     * @throws std::invalid_argument For invalid coordinates, group count or cell size.
     * @throws std::length_error For data exceeding 32-bit addressing.
     */
    void BuildHalf(
        std::span<const Point3>       points,
        float                         cellWidth,
        std::span<const std::int32_t> groups = {});

    /**
     * @brief Build a binary64 grid after validation.
     * @param points Borrowed finite positions in original ID order.
     * @param cellWidth Positive cell size with a finite reciprocal.
     * @param groups Optional borrowed group IDs, one per point. Empty disables filtering.
     * @throws std::invalid_argument For invalid coordinates, group count or cell size.
     * @throws std::length_error For data exceeding 32-bit addressing.
     */
    void Build(
        std::span<const Point3d>      points,
        double                        cellWidth,
        std::span<const std::int32_t> groups = {});

    /**
     * @brief Borrow the packed table until the next successful build or destruction.
     * @return Read-only words for synchronous dispatch. Empty before the first build.
     */
    [[nodiscard]] std::span<const std::uint32_t> Words() const noexcept {
        return words_;
    }

private:

    /**
     * @brief Validated bucket counts in X, Y, Z order.
     */
    std::array<std::uint32_t, 3> dimensions_;

    /**
     * @brief Header, cell prefix sums, sorted IDs, and original position and group records.
     */
    std::vector<std::uint32_t> words_;
};

}  // namespace XOS::Parallix

#endif
