/**
 * @file probe.cc
 * @brief Projects the original texels of a cube into world-space spherical harmonics.
 */

#include "probe.h"
#include "../cube-layout.h"
#include "../cube-texture.h"
#include "../../core/parallel-work.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <vector>

namespace XOS::Nerion {
namespace {

/**
 * @brief Accumulate a disjoint row range before the deterministic reduction.
 */
struct ProbeProjection {
    /**
     * @brief Solid-angle-weighted RGB radiance for each spherical harmonic basis term.
     */
    std::array<glm::dvec3, 9> coefficients_{};

    /**
     * @brief Sum of cube Jacobian weights for the row range.
     */
    double weight_{};
};

/**
 * @brief Decode RGB bytes once into linear radiance for the projection loops.
 * @param encoding Common color space of the six source faces.
 * @return Linear intensity at each possible byte code.
 */
std::array<double, 256> LinearRadianceTable(TextureColorSpace encoding) {
    std::array<double, 256> table;
    for (std::size_t i = 0; i < table.size(); ++i) {
        const double value = i / 255.0;
        table[i]           = encoding == TextureColorSpace::LINEAR ? value
                             : value <= 0.04045                    ? value / 12.92
                                                : std::pow((value + 0.055) / 1.055, 2.4);
    }
    return table;
}

/**
 * @brief Project one RGB radiance sample onto the three lowest real SH bands.
 * @param projection Accumulator for this row range.
 * @param ray Unnormalized cube ray before mapping to the unit sphere.
 * @param rgb Linear radiance in the sample's direction.
 */
void AccumulateSample(ProbeProjection& projection, const glm::dvec3& ray, const glm::dvec3& rgb) {
    // The differential solid angle of the cube tap is proportional to length(ray)^-3.
    const double reciprocal = 1 / std::sqrt(glm::dot(ray, ray));
    const double weight     = reciprocal * reciprocal * reciprocal;
    const auto [x, y, z] = std::array{ray.x * reciprocal, ray.y * reciprocal, ray.z * reciprocal};
    const std::array basis{
        0.282095,
        0.488603 * y,
        0.488603 * z,
        0.488603 * x,
        1.092548 * x * y,
        1.092548 * y * z,
        0.315392 * (3 * z * z - 1),
        1.092548 * x * z,
        0.546274 * (x * x - y * y)};
    for (std::size_t term = 0; term < basis.size(); ++term) {
        projection.coefficients_[term] += rgb * (basis[term] * weight);
    }
    projection.weight_ += weight;
}

}  // namespace

/**
 * @brief Integrate cube texel radiance over the sphere and normalize by its total solid angle.
 * @param cube Cube texture whose original face interiors are retained in the atlas.
 * @param intensity Gain applied in the scene after the bake.
 * @return Diffuse scene probe with no pending renderer work.
 * @throws std::invalid_argument If the cube only has renderer-local GPU faces.
 */
std::shared_ptr<LightProbe> LightProbe::FromCubeTexture(const CubeTexture& cube, float intensity) {
    if (!cube.Atlas()) {
        throw std::invalid_argument("LightProbe requires CPU-accessible cube faces");
    }
    const auto& source = *cube.Atlas();
    const auto& atlas  = source.GetImage();
    const int   stride = atlas.size_.width_ / Detail::kCubeColumns;
    const int   size   = stride - 2;
    const auto  colors = LinearRadianceTable(source.ColorSpace());

    // Independent work per face and row band keeps large bakes parallel without atomics.
    constexpr int                kRowsPerBlock = 32;
    const int                    blocksPerFace = (size + kRowsPerBlock - 1) / kRowsPerBlock;
    std::vector<ProbeProjection> blocks(Detail::kCubeFaceAxes.size() * blocksPerFace);
    const auto                   project = [&](std::size_t index) {
        // Keep writes local to the worker while the neighboring bands are also running.
        ProbeProjection  projection;
        const auto       face = static_cast<unsigned>(index / blocksPerFace);
        const int        firstRow = static_cast<int>(index % blocksPerFace) * kRowsPerBlock;
        const int        endRow = std::min(size, firstRow + kRowsPerBlock);
        const glm::dvec3 forward{Detail::kCubeFaceAxes[face]};
        const glm::dvec3 right{Detail::kCubeColumnAxes[face]};
        const glm::dvec3 down{Detail::kCubeRowAxes[face]};
        const double     step = 2.0 / size;
        for (int row = firstRow; row < endRow; ++row) {
            const auto* bytes =
                atlas.pixels_.data() + Detail::CubeAtlasOffset(stride, face, 0, row);
            const auto start = forward + down * ((row + 0.5) * step - 1);
            for (int col = 0; col < size; ++col, bytes += 4) {
                auto ray = start + right * ((col + 0.5) * step - 1);
                // Loaded cube sampling flips X before face selection. Apply its inverse here.
                ray.x = -ray.x;
                AccumulateSample(
                    projection, ray, {colors[bytes[0]], colors[bytes[1]], colors[bytes[2]]});
            }
        }
        blocks[index] = projection;
    };
    if (size > 64) {
        Detail::ParallelFor(std::size_t{0}, blocks.size(), project);
    } else {
        for (std::size_t index = 0; index < blocks.size(); ++index) {
            project(index);
        }
    }

    // Reduce in face/row order regardless of the worker schedule.
    ProbeProjection total;
    for (const auto& block : blocks) {
        total.weight_ += block.weight_;
        for (std::size_t term = 0; term < total.coefficients_.size(); ++term) {
            total.coefficients_[term] += block.coefficients_[term];
        }
    }
    const double        normalizer = 4 * std::numbers::pi / total.weight_;
    SphericalHarmonics3 sh;
    for (std::size_t term = 0; term < sh.coefficients_.size(); ++term) {
        const glm::vec3 rgb{total.coefficients_[term] * normalizer};
        sh.coefficients_[term] = {rgb.r, rgb.g, rgb.b};
    }
    return std::make_shared<LightProbe>(sh, intensity);
}

}  // namespace XOS::Nerion
