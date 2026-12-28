/**
 * @file hash-grid.cc
 * @brief Build a reusable spatial hash for device-side particle queries.
 */

#include "hash-grid.h"

#include "binary16.h"
#include "hash-grid-layout.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <type_traits>

namespace XOS::Parallix {

namespace {

using namespace Detail::Grid;

/**
 * @brief Wrap a floored virtual coordinate into a physical bucket.
 * @param value Scaled finite coordinate or overflow to infinity.
 * @param dimension Nonzero physical axis length.
 * @return Euclidean remainder after signed saturation.
 */
std::uint32_t Bucket(double value, std::uint32_t dimension) noexcept {
    /*
     * Reserve the last signed integer for traversal past the final cell.
     * The double conversion keeps both clamp limits exactly representable.
     */
    const auto cell  = std::clamp(std::floor(value), -2147483648.0, 2147483646.0);
    const auto index = static_cast<std::int32_t>(cell) % static_cast<std::int32_t>(dimension);
    return static_cast<std::uint32_t>(
        index < 0 ? index + static_cast<std::int32_t>(dimension) : index);
}

/**
 * @brief Build one typed table, rounding each host operation at the grid precision.
 * @param dimensions Checked nonzero physical bucket counts.
 * @param points Source positions in original point order.
 * @param cellWidth Positive width in world units.
 * @param groups Optional signed group labels.
 * @return Complete replacement table for the grid.
 * @throws std::invalid_argument For invalid widths, labels or coordinates.
 * @throws std::length_error For data exceeding 32-bit offsets.
 */
template <bool Half, typename T>
std::vector<std::uint32_t> PackGrid(
    const std::array<std::uint32_t, 3>& dimensions,
    std::span<const std::array<T, 3>>   points,
    T                                   cellWidth,
    std::span<const std::int32_t>       groups) {
    /*
     * Validate the reciprocal and all offsets before allocating a replacement.
     */
    constexpr bool kWide   = std::is_same_v<T, double>;
    constexpr auto kStart  = kWide ? kDoubleCells : kCells;
    constexpr auto kRecord = kWide ? kDoubleStride : kStride;
    const auto     round   = [](T value) {
        if constexpr (Half) {
            return static_cast<T>(Detail::DecodeHalf(Detail::EncodeHalf(value)));
        } else {
            return value;
        }
    };
    cellWidth = round(cellWidth);
    if (!(cellWidth > 0) || !std::isfinite(cellWidth) ||
        (!groups.empty() && groups.size() != points.size())) {
        throw std::invalid_argument("Invalid hash grid cell width or group count");
    }
    const auto [x, y, z] = dimensions;
    const auto cells     = x * y * z;
    const auto ids       = kStart + cells + 1;
    if (points.size() > (UINT32_MAX - ids) / (kRecord + 1)) {
        throw std::length_error("Hash grid table exceeds 32-bit offsets");
    }

    /*
     * Prefix sums address sorted IDs. Position records always keep input order.
     */
    const auto count   = static_cast<std::uint32_t>(points.size());
    const auto records = ids + count;
    const auto scale   = round(T(1) / cellWidth);
    if (!std::isfinite(scale)) {
        throw std::invalid_argument("Hash grid reciprocal exceeds the coordinate precision");
    }
    std::vector<std::uint32_t> data(records + count * kRecord);
    data[0]         = kWide ? kDoubleMagic : Half ? kHalfMagic : kMagic;
    data[kDimX]     = x;
    data[kDimY]     = y;
    data[kDimZ]     = z;
    const auto pack = [&](std::uint32_t offset, std::uint32_t high, T value) {
        if constexpr (kWide) {
            const auto bits = std::bit_cast<std::uint64_t>(value);
            data[offset]    = static_cast<std::uint32_t>(bits);
            data[high]      = static_cast<std::uint32_t>(bits >> 32);
        } else if constexpr (Half) {
            data[offset] = Detail::EncodeHalf(value);
        } else {
            data[offset] = std::bit_cast<std::uint32_t>(value);
        }
    };
    pack(kScale, kScaleHigh, scale);
    data[kSize]    = count;
    data[kGrouped] = !groups.empty();
    data[kIds]     = ids;

    /*
     * Count points by physical cell and place every record exactly once.
     */
    std::vector<std::uint32_t> buckets(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        std::array<T, 3> p{};
        const auto       base = records + i * kRecord;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            p[axis] = round(points[i][axis]);
            if (!std::isfinite(p[axis])) {
                throw std::invalid_argument("Hash grid needs finite coordinates");
            }
            const auto offset = base + static_cast<std::uint32_t>(axis) * (kWide ? 2u : 1u);
            pack(offset, offset + 1, p[axis]);
        }
        data[base + kRecord - 1] = groups.empty() ? 0u : static_cast<std::uint32_t>(groups[i]);
        buckets[i] = Bucket(round(p[0] * scale), x) +
                     x * (Bucket(round(p[1] * scale), y) + y * Bucket(round(p[2] * scale), z));
        ++data[kStart + buckets[i] + 1];
    }

    /*
     * Scatter in reverse into the end offsets to preserve original order.
     * Restore the shifted offsets before ordering each bucket by unsigned group bits.
     */
    auto first  = data.begin() + kStart;
    auto sorted = data.begin() + ids;
    std::partial_sum(first, sorted, first);
    for (auto i = count; i != 0; --i) {
        sorted[--first[buckets[i - 1] + 1]] = i - 1;
    }
    std::move(first + 1, sorted, first);
    first[cells] = count;
    if (!groups.empty()) {
        for (std::uint32_t i = 0; i < cells; ++i) {
            if (first[i + 1] - first[i] > 1) {
                std::stable_sort(sorted + first[i], sorted + first[i + 1], [&](auto a, auto b) {
                    return data[records + a * kRecord + kRecord - 1] <
                           data[records + b * kRecord + kRecord - 1];
                });
            }
        }
    }
    return data;
}

}

/**
 * @brief Choose fixed physical dimensions for the wrapping spatial hash.
 * @param x Positive number of cells along X.
 * @param y Positive number of cells along Y.
 * @param z Positive number of cells along Z.
 * @throws std::invalid_argument For zero dimensions or a product exceeding INT32_MAX.
 */
HashGrid::HashGrid(std::uint32_t x, std::uint32_t y, std::uint32_t z) : dimensions_{x, y, z} {
    /*
     * Validate before multiplying three potentially full-width integers.
     */
    if (!x || !y || !z || x > 0x7fffffffu / y / z) {
        throw std::invalid_argument("Invalid hash grid dimensions");
    }
}

/**
 * @brief Build a binary32 grid after validation.
 * @param points Borrowed finite positions in original ID order.
 * @param cellWidth Positive cell size with a finite reciprocal.
 * @param groups Optional borrowed group IDs, one per point. Empty disables filtering.
 * @throws std::invalid_argument For invalid coordinates, group count or cell size.
 * @throws std::length_error For data exceeding 32-bit addressing.
 */
void HashGrid::Build(
    std::span<const Point3>       points,
    float                         cellWidth,
    std::span<const std::int32_t> groups) {
    words_ = PackGrid<false>(dimensions_, points, cellWidth, groups);
}

/**
 * @brief Build a binary16 grid by rounding binary32 positions and the cell width.
 * @param points Borrowed finite positions in original ID order.
 * @param cellWidth Positive cell size with a finite reciprocal.
 * @param groups Optional borrowed group IDs, one per point. Empty disables filtering.
 * @throws std::invalid_argument For invalid coordinates, group count or cell size.
 * @throws std::length_error For data exceeding 32-bit addressing.
 */
void HashGrid::BuildHalf(
    std::span<const Point3>       points,
    float                         cellWidth,
    std::span<const std::int32_t> groups) {
    words_ = PackGrid<true>(dimensions_, points, cellWidth, groups);
}

/**
 * @brief Build a binary64 grid after validation.
 * @param points Borrowed finite positions in original ID order.
 * @param cellWidth Positive cell size with a finite reciprocal.
 * @param groups Optional borrowed group IDs, one per point. Empty disables filtering.
 * @throws std::invalid_argument For invalid coordinates, group count or cell size.
 * @throws std::length_error For data exceeding 32-bit addressing.
 */
void HashGrid::Build(
    std::span<const Point3d>      points,
    double                        cellWidth,
    std::span<const std::int32_t> groups) {
    words_ = PackGrid<false>(dimensions_, points, cellWidth, groups);
}

}  // namespace XOS::Parallix
