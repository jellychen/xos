/**
 * @file prefiltered-environment.cc
 * @brief Bake all environment reflection levels once on an asset worker or during initialization.
 */

#include "prefiltered-environment.h"

#include "cube-level.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec4.hpp>
#include <oneapi/tbb/parallel_for.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <span>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Number of levels in the source mip chain, including its 256- and 1-texel faces.
 */
constexpr int kSourceLevels = 9;

/**
 * @brief The base source and three-band reference integration texture face sizes.
 */
constexpr int kBaseSize        = 1 << (kSourceLevels - 1);
constexpr int kIntegrationSize = 16;

/**
 * @brief Number of output levels. The last level has cosine-weighted 8×8 faces.
 */
constexpr int kEnvironmentLevels = 6;

/**
 * @brief Number of importance samples for each sharp radiance output texel.
 */
constexpr int kSamples = 256;

/**
 * @brief Two-column-band layout in pixels, shared with the lighting shaders.
 */
constexpr PixelSize kAtlasSize{3 * (kBaseSize + 2), 3 * kBaseSize + 8};

/**
 * @brief Tangent-space light direction, normalized weight and source mip for a GGX sample.
 */
struct EnvironmentTap {
    /**
     * @brief Incident direction about the surface normal.
     */
    glm::vec3 direction_;

    /**
     * @brief Cosine weight of this sample. Zero marks a ray below the surface.
     */
    float weight_;

    /**
     * @brief Source mip determined by the solid angle represented by this sample.
     */
    float mip_;
};

/**
 * @brief Encode linear radiance into the existing hardware-filterable RGBM texture format.
 * @param color Sampled radiance before the texture's representable-range clamp.
 * @return Four encoded bytes in RGBA order.
 */
std::array<std::uint8_t, 4> EncodeRadiance(glm::vec3 color) {
    color = glm::clamp(color, glm::vec3{0}, glm::vec3{16});
    const float multiplier =
        std::max(1.0f, std::ceil(std::max({color.r, color.g, color.b}) * (255.0f / 16)));
    const float scale = (255.0f * 255.0f / 16) / multiplier;
    return {
        static_cast<std::uint8_t>(std::lround(color.r * scale)),
        static_cast<std::uint8_t>(std::lround(color.g * scale)),
        static_cast<std::uint8_t>(std::lround(color.b * scale)),
        static_cast<std::uint8_t>(multiplier)};
}

/**
 * @brief Invert the perceptual roughness-to-mip relation.
 * @param level Prefiltered mip index.
 * @return Roughness in [0, 1] represented by the mip.
 */
float LevelRoughness(int level) {
    return 1.0f - std::sqrt(1.0f - static_cast<float>(level) / (kEnvironmentLevels - 1));
}

/**
 * @brief Create GGX VNDF taps for the case where the view aligns with the surface normal.
 * @param roughness Perceptual roughness of this output mip.
 * @return Reusable tangent-space directions, weights and source mip levels.
 */
std::array<EnvironmentTap, kSamples> ImportanceSamples(float roughness) {
    // Solid angle follows the inverse PDF, so broad tail samples use lower-frequency source
    // mips. Include a half-mip bias to reduce undersampling at bright HDR texels.
    const float alpha   = roughness * roughness;
    const float alpha2  = alpha * alpha;
    const float mipBias = std::log2(static_cast<float>(kBaseSize)) +
                          0.5f * std::log2(6.0f / (kSamples * alpha2)) + 0.5f;
    std::array<EnvironmentTap, kSamples> kernel{};
    float                                totalWeight = 0;

    // Hammersley samples stratify polar radius and azimuth with a deterministic bit reversal.
    for (unsigned i = 0; i < kSamples; ++i) {
        unsigned reversed   = ((i & 0x55u) << 1) | ((i & 0xAAu) >> 1);
        reversed            = ((reversed & 0x33u) << 2) | ((reversed & 0xCCu) >> 2);
        reversed            = ((reversed & 0x0Fu) << 4) | ((reversed & 0xF0u) >> 4);
        const float xi      = static_cast<float>(i) / kSamples;
        const float phi     = 2 * std::numbers::pi_v<float> * reversed / kSamples;
        const float inverse = 1.0f / (1.0f - xi + alpha2 * xi);
        const float cosine  = (1.0f - xi - alpha2 * xi) * inverse;
        const float sine    = 2.0f * alpha * std::sqrt(xi * (1.0f - xi)) * inverse;
        const float weight  = std::max(cosine, 0.0f);
        const float mip     = std::clamp(
            std::log2(alpha2 * inverse) + mipBias, 0.0f, static_cast<float>(kSourceLevels - 1));
        kernel[i] = {
            {sine * std::cos(phi), sine * std::sin(phi), cosine},
            weight, mip
        };
        totalWeight += weight;
    }
    for (auto& tap : kernel) {
        tap.weight_ /= totalWeight;
    }
    return kernel;
}

/**
 * @brief Resample equirectangular radiance into an antialiased cubemap and its source mips.
 * @param sample Thread-safe directional sampler of the authored environment.
 * @return Original cubemap and a box-filtered mip chain used by the prefilter.
 */
std::vector<CubeLevel> BakeSource(const std::function<glm::vec3(const glm::vec3&)>& sample) {
    std::vector<CubeLevel> mips;
    mips.reserve(kSourceLevels);
    auto& base = mips.emplace_back(kBaseSize);

    // Subpixel samples retain sharp sources during equirectangular-to-cube reprojection.
    oneapi::tbb::parallel_for(0, 6 * kBaseSize, [&](int row) {
        const int            face = row / kBaseSize;
        const int            y    = row % kBaseSize;
        constexpr std::array offsets{
            glm::vec2{0.25f, 0.25f},
            glm::vec2{0.75f, 0.25f},
            glm::vec2{0.25f, 0.75f},
            glm::vec2{0.75f, 0.75f},
        };
        for (int x = 0; x < kBaseSize; ++x) {
            glm::vec3 sum{};
            for (const auto& offset : offsets) {
                const auto uv = (glm::vec2{x, y} + offset) / static_cast<float>(kBaseSize);
                sum += sample(glm::normalize(CubeDirection(face, uv)));
            }
            base.At(face, x, y) = 0.25f * sum;
        }
    });
    base.FillGutters();

    // Each level reads its completed predecessor. All rows of one level can run in parallel.
    for (int level = 1; level < kSourceLevels; ++level) {
        const auto& previous = mips[level - 1];
        const int   size     = previous.Size() / 2;
        auto&       mip      = mips.emplace_back(size);
        oneapi::tbb::parallel_for(0, 6 * size, [&](int row) {
            const int face = row / size;
            const int y    = row % size;
            for (int x = 0; x < size; ++x) {
                mip.At(face, x, y) =
                    0.25f *
                    (previous.At(face, 2 * x, 2 * y) + previous.At(face, 2 * x + 1, 2 * y) +
                     previous.At(face, 2 * x, 2 * y + 1) + previous.At(face, 2 * x + 1, 2 * y + 1));
            }
        });
        mip.FillGutters();
    }
    return mips;
}

/**
 * @brief Bake one of the sharp reflection mips with importance sampling.
 * @param source Unfiltered cubemap mip chain for direction and footprint lookup.
 * @param normal Unit direction at the center of the destination texel.
 * @param kernel Precomputed tangent-space samples for the output roughness.
 * @return Filtered linear radiance along normal incidence.
 */
glm::vec3 PrefilterSharp(
    std::span<const CubeLevel>      source,
    const glm::vec3&                normal,
    std::span<const EnvironmentTap> kernel) {
    // Use a stable orthonormal frame near both poles.
    const auto up        = std::abs(normal.z) < 0.999f ? glm::vec3{0, 0, 1} : glm::vec3{1, 0, 0};
    const auto tangent   = glm::normalize(glm::cross(up, normal));
    const auto bitangent = glm::cross(normal, tangent);
    glm::vec3  color{};
    for (const auto& tap : kernel) {
        // Skip rays below the surface before projecting to a source face.
        if (tap.weight_ == 0) {
            continue;
        }
        const auto direction =
            normal * tap.direction_.z + tangent * tap.direction_.x + bitangent * tap.direction_.y;
        const auto  location = ProjectCube(direction);
        const int   level    = static_cast<int>(tap.mip_);
        const float fraction = tap.mip_ - level;
        const auto  near     = source[level].Sample(location);
        const auto  radiance =
            fraction == 0 ? near : glm::mix(near, source[level + 1].Sample(location), fraction);
        color += radiance * tap.weight_;
    }
    return color;
}

/**
 * @brief Bake one of the broad reflection mips by integrating the source cube's solid angles.
 * @param normal Unit direction at the center of the destination texel.
 * @param alpha2 Squared GGX distribution parameter of the destination mip.
 * @param directions Unit directions and solid-angle weights from three positive faces.
 * @param radiance Radiance at each direction and its opposite.
 * @return Filtered linear radiance, equal to cosine irradiance divided by pi at roughness one.
 */
glm::vec3 PrefilterRough(
    const glm::vec3&                          normal,
    float                                     alpha2,
    std::span<const glm::vec4>                directions,
    std::span<const std::array<glm::vec3, 2>> radiance) {
    // Only one member of each antipodal pair can reflect around the surface normal.
    glm::vec3 color{};
    float     totalWeight = 0;
    for (std::size_t i = 0; i < directions.size(); ++i) {
        const float projected   = glm::dot(normal, glm::vec3{directions[i]});
        const float cosine      = std::abs(projected);
        const float denominator = 1.0f + alpha2 + (alpha2 - 1.0f) * cosine;
        const float weight      = cosine * directions[i].w / (denominator * denominator);
        color += radiance[i][projected < 0] * weight;
        totalWeight += weight;
    }
    return color / totalWeight;
}

/**
 * @brief Pack an already prefiltered mip into tiles with sampling-safe cube borders.
 * @param atlas Preallocated RGBM texture image shared by all levels.
 * @param level Output level index.
 * @param cube Linear face texels and their populated gutters.
 */
void PackLevel(Image& atlas, int level, const CubeLevel& cube) {
    // Level zero uses the top band. Level one occupies the left of the lower band, and
    // levels two through five stack at its right to keep the texture compact.
    const int size        = cube.Size();
    const int tile        = size + 2;
    const int left        = level < 2 ? 0 : 3 * (kBaseSize / 2 + 2);
    const int lowerOffset = level < 2 ? 0 : 2 * (kBaseSize / 2 - 2 * size + 2 * (level - 2));
    const int top         = level == 0 ? 0 : 2 * (kBaseSize + 2) + lowerOffset;
    oneapi::tbb::parallel_for(0, 6 * tile, [&](int row) {
        const int  face    = row / tile;
        const int  y       = row % tile;
        const int  outputY = top + (face / 3) * tile + y;
        const int  outputX = left + (face % 3) * tile;
        const auto offset  = static_cast<std::size_t>(outputY * atlas.size_.width_ + outputX) * 4;
        for (int x = 0; x < tile; ++x) {
            const auto packed = EncodeRadiance(cube.At(face, x - 1, y - 1));
            std::ranges::copy(packed, atlas.pixels_.begin() + offset + x * 4);
        }
    });
}

}  // namespace

/**
 * @brief Bake the mirror, GGX reflections and diffuse irradiance into one portable texture.
 * @param sample Thread-safe sampler of linear radiance in a unit world-space direction.
 * @return Immutable atlas for all native graphics backends.
 */
std::shared_ptr<const Texture> BakeEnvironment(
    const std::function<glm::vec3(const glm::vec3&)>& sample) {
    const auto source = BakeSource(sample);
    Image      atlas{
        kAtlasSize,
        std::vector<std::uint8_t>(kAtlasSize.width_ * kAtlasSize.height_ * 4),
    };
    PackLevel(atlas, 0, source[0]);

    // Reuse the solid angle and the two radiance values for every pair of opposite texels in
    // the small source mip. A cube texel's solid angle is proportional to 1 / length(ray)^3.
    constexpr int integrationCount = 3 * kIntegrationSize * kIntegrationSize;
    std::array<glm::vec4, integrationCount>                directions;
    std::array<std::array<glm::vec3, 2>, integrationCount> radiance;
    constexpr int                                          integrationLevel =
        kSourceLevels - 1 - std::countr_zero(static_cast<unsigned>(kIntegrationSize));
    const auto& integrated = source[integrationLevel];
    for (int i = 0; i < integrationCount; ++i) {
        const int  face = 2 * (i / (kIntegrationSize * kIntegrationSize));
        const int  x    = i % kIntegrationSize;
        const int  y    = (i / kIntegrationSize) % kIntegrationSize;
        const auto ray =
            CubeDirection(face, (glm::vec2{x, y} + 0.5f) / static_cast<float>(kIntegrationSize));
        const float inverse = 1.0f / glm::length(ray);
        directions[i]       = {ray * inverse, inverse * inverse * inverse};
        radiance[i]         = {integrated.At(face, x, y), integrated.Sample(ProjectCube(-ray))};
    }

    // Importance sampling resolves the sharp lobes. Summing a small source mip avoids noise in
    // the broad tail, where every sample can cover many source texels.
    for (int level = 1; level < kEnvironmentLevels; ++level) {
        const bool  sharp     = level < kEnvironmentLevels - 3;
        const float roughness = LevelRoughness(level);
        const float alpha2    = roughness * roughness * roughness * roughness;
        const auto  kernel =
            sharp ? ImportanceSamples(roughness) : std::array<EnvironmentTap, kSamples>{};
        const int size = kBaseSize >> level;
        CubeLevel filtered{size};
        oneapi::tbb::parallel_for(0, 6 * size, [&](int row) {
            const int face = row / size;
            const int y    = row % size;
            for (int x = 0; x < size; ++x) {
                const auto uv     = (glm::vec2{x, y} + 0.5f) / static_cast<float>(size);
                const auto normal = glm::normalize(CubeDirection(face, uv));
                filtered.At(face, x, y) =
                    sharp ? PrefilterSharp(source, normal, kernel)
                          : PrefilterRough(normal, alpha2, directions, radiance);
            }
        });
        filtered.FillGutters();
        PackLevel(atlas, level, filtered);
    }
    return std::make_shared<const Texture>(std::move(atlas));
}

/**
 * @brief Encode a constant environment without any directional sample storage.
 * @param radiance Constant linear RGB across the entire environment.
 * @return Single-texel texture compatible with the regular lookup and roughness levels.
 */
std::shared_ptr<const Texture> BakeUniformEnvironment(const glm::vec3& radiance) {
    const auto pixel = EncodeRadiance(radiance);
    return std::make_shared<const Texture>(Image{
        {            1,           1},
        {pixel.begin(), pixel.end()}
    });
}

}  // namespace XOS::Nerion::Detail
