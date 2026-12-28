/**
 * @file volume.cc
 * @brief Validate and pack one immutable dense lattice.
 */

#include "volume.h"
#include "volume-layout.h"

#include <bit>
#include <concepts>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace XOS::Parallix {

namespace {

/**
 * @brief Copy a dense volume and cache its inverse transform.
 * @param shape Positive xyz dimensions.
 * @param values Borrowed voxel data with z advancing fastest.
 * @param background Value returned for out-of-range voxels.
 * @param matrix Row-major linear map from index to world coordinates.
 * @param translation World position of voxel (0, 0, 0).
 * @return Complete word storage including the affine header.
 * @throws std::invalid_argument For invalid shape, length or transform.
 * @throws std::length_error For an unaddressable voxel count.
 */
template <typename T>
std::vector<std::uint32_t> Pack(
    std::array<std::uint32_t, 3> shape,
    std::span<const T>           values,
    const T&                     background,
    const std::array<Point3, 3>& matrix,
    const Point3&                translation) {
    using namespace Detail::VolumeLayout;
    /*
     * Check each product before multiplying. Reserve the upper half of the u32
     * domain for signed coordinates and the missing-voxel sentinel.
     */
    std::uint32_t count = 1;
    for (auto extent : shape) {
        if (!extent) {
            throw std::invalid_argument("Volume dimensions must be positive");
        }
        if (extent > INT32_MAX / count) {
            throw std::length_error("Volume exceeds signed 32-bit indexing");
        }
        count *= extent;
    }
    constexpr bool          kIsVector = std::same_as<T, Point3>;
    constexpr std::uint32_t kWidth    = kIsVector ? 3 : 1;
    if (count > (UINT32_MAX - kData) / kWidth) {
        throw std::length_error("Volume exceeds 32-bit table addressing");
    }
    if (values.size() != count) {
        throw std::invalid_argument("Expected one value per voxel");
    }

    /*
     * Compute cofactors in double precision so intermediate products of
     * finite f32 components cannot overflow for large or anisotropic grids.
     */
    std::array<std::array<double, 3>, 3> cofactors{};
    double                               determinant = 0;
    for (unsigned i = 0; i < 3; ++i) {
        if (!std::isfinite(translation[i])) {
            throw std::invalid_argument("Expected a finite volume translation");
        }
        const auto& a = matrix[(i + 1) % 3];
        const auto& b = matrix[(i + 2) % 3];
        for (unsigned j = 0; j < 3; ++j) {
            const auto k = (j + 1) % 3, l = (j + 2) % 3;
            cofactors[i][j] = double(a[k]) * b[l] - double(a[l]) * b[k];
        }
        determinant += matrix[i][0] * cofactors[i][0];
    }
    if (!std::isfinite(determinant) || determinant == 0) {
        throw std::invalid_argument("Expected a finite invertible volume transform");
    }

    /*
     * Serialize raw floating bits so all backends observe identical coefficients.
     * Inversion transposes the cofactor matrix before scaling by the determinant.
     */
    std::vector<std::uint32_t> words;
    words.reserve(kData + count * kWidth);
    words.resize(kData);
    words[0]      = kIsVector ? kVector : (std::same_as<T, float> ? kFloat : kInt);
    words[kCount] = count;
    if constexpr (kIsVector) {
        for (unsigned j = 0; j < 3; ++j) {
            words[kBackground + j] = std::bit_cast<std::uint32_t>(background[j]);
        }
    } else {
        words[kBackground] = std::bit_cast<std::uint32_t>(background);
    }
    for (unsigned i = 0; i < 3; ++i) {
        words[kShape + i]       = shape[i];
        words[kTranslation + i] = std::bit_cast<std::uint32_t>(translation[i]);
        for (unsigned j = 0; j < 3; ++j) {
            const auto coefficient = cofactors[j][i] / determinant;
            if (std::abs(coefficient) > std::numeric_limits<float>::max()) {
                throw std::invalid_argument("Inverse volume transform exceeds f32 range");
            }
            words[kForward + i * 3 + j] = std::bit_cast<std::uint32_t>(matrix[i][j]);
            words[kInverse + i * 3 + j] =
                std::bit_cast<std::uint32_t>(static_cast<float>(coefficient));
        }
    }

    /*
     * Emit contiguous scalar words or interleaved xyz triplets without
     * depending on the object representation of the host vector type.
     */
    for (const auto& value : values) {
        if constexpr (kIsVector) {
            for (float component : value) {
                words.push_back(std::bit_cast<std::uint32_t>(component));
            }
        } else {
            words.push_back(std::bit_cast<std::uint32_t>(value));
        }
    }
    return words;
}

}  // namespace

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
Volume::Volume(
    std::array<std::uint32_t, 3> shape,
    std::span<const float>       values,
    float                        background,
    const std::array<Point3, 3>& matrix,
    const Point3&                translation)
    : words_(Pack(shape, values, background, matrix, translation)) {
}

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
Volume::Volume(
    std::array<std::uint32_t, 3>  shape,
    std::span<const std::int32_t> values,
    std::int32_t                  background,
    const std::array<Point3, 3>&  matrix,
    const Point3&                 translation)
    : words_(Pack(shape, values, background, matrix, translation)) {
}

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
Volume::Volume(
    std::array<std::uint32_t, 3> shape,
    std::span<const Point3>      values,
    const Point3&                background,
    const std::array<Point3, 3>& matrix,
    const Point3&                translation)
    : words_(Pack(shape, values, background, matrix, translation)) {
}

}  // namespace XOS::Parallix
