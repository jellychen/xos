/**
 * @file environment.cc
 * @brief Bake equirectangular diffuse irradiance and GGX radiance into a portable atlas.
 */

#include "environment.h"
#include "../../asset/image/decode-hdr.h"
#include "../cube-texture.h"
#include "prefiltered-environment.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Identify concentrated emitters once, while the linear panorama is CPU accessible.
 * @param size Dimensions of the top-down equirectangular image.
 * @param pixels Validated RGB triplets.
 * @param output Fixed shadow budget, ordered by integrated energy.
 * @return Number of significant sources. Diffuse skies retain their original shading.
 */
unsigned ExtractSources(
    PixelSize                          size,
    std::span<const float>             pixels,
    std::span<Detail::EnvironmentLobe> output) noexcept {
    /*
     * Aggregate solid-angle weighted radiance before selecting peaks. This retains
     * subpixel suns and prevents a bright polar row from dominating by texel count.
     */
    constexpr int                         columns = 64;
    constexpr int                         rows    = columns / 2;
    constexpr float                       pi      = std::numbers::pi_v<float>;
    constexpr glm::vec3                   luma{0.2126f, 0.7152f, 0.0722f};
    std::array<glm::vec3, columns * rows> flux{};
    std::array<glm::vec3, columns * rows> moments{};
    glm::dvec3                            integral{};
    /*
     * Integrate each row exactly in latitude. Accumulate the actual ray moment
     * within each cell so narrow emitters do not snap to the coarse grid.
     */
    for (int y = 0; y < size.height_; ++y) {
        const float  theta = (y + 0.5f) * pi / size.height_;
        const float  sine  = std::sin(theta);
        const float  area  = 4 * sine * std::sin(0.5f * pi / size.height_) / size.width_;
        const int    row   = int((y + 0.5) * rows / size.height_);
        const double step  = 2 * std::numbers::pi / size.width_;
        const double dx    = std::cos(step);
        const double dz    = std::sin(step);
        double       xRay  = -sine * std::cos(0.5 * step);
        double       zRay  = -sine * std::sin(0.5 * step);
        const float  yRay  = std::cos(theta);
        /*
         * A double precision rotation avoids a pair of transcendental operations
         * per texel without accumulating appreciable longitude drift.
         */
        for (int x = 0; x < size.width_; ++x) {
            const auto i    = (std::size_t(y) * size.width_ + x) * 3;
            const auto cell = row * columns + int((x + 0.5) * columns / size.width_);
            const auto rgb  = glm::min(
                                 glm::vec3{pixels[i], pixels[i + 1], pixels[i + 2]},
                                 glm::vec3{Detail::kHalfEnvironmentMaximum}) *
                             area;
            const float weight = glm::dot(rgb, luma);
            flux[cell] += rgb;
            moments[cell] += glm::vec3{float(xRay), yRay, float(zRay)} * weight;
            integral += glm::dvec3{rgb};
            const auto next = dx * xRay - dz * zRay;
            zRay            = dz * xRay + dx * zRay;
            xRay            = next;
        }
    }
    const float total = glm::dot(glm::vec3{integral}, luma);
    unsigned    count = 0;
    /*
     * Merge adjacent cells in direction space across the longitude seam and poles.
     * Ignore low contrast sources whose coverage does not justify another tile.
     */
    while (count < output.size() && total > 0) {
        const auto peak = std::ranges::max_element(
            flux, {}, [&](glm::vec3 term) { return glm::dot(term, luma); });
        if (!(glm::dot(*peak, luma) > total * 0.01f)) {
            break;
        }
        const auto center    = moments[peak - flux.begin()];
        const auto magnitude = glm::length(center);
        /*
         * Extremely dim subnormal input can underflow when squaring a direction.
         * Stop before normalization so every iteration either consumes a cell or exits.
         */
        if (!(magnitude > 0)) {
            break;
        }
        const auto axis = center / magnitude;
        glm::vec3  energy{};
        glm::vec3  moment{};
        /*
         * A two-cell cone resolves nearby peaks independently. Remove consumed
         * cells immediately so overlapping cones cannot subtract energy twice.
         */
        for (std::size_t i = 0; i < flux.size(); ++i) {
            const float power = glm::dot(flux[i], luma);
            if (flux.begin() + i == peak ||
                (power > 0 && glm::dot(axis, moments[i]) >= std::cos(2 * pi / rows) * power)) {
                energy += flux[i];
                moment += moments[i];
                flux[i] = {};
            }
        }
        const float power = glm::dot(energy, luma);
        /*
         * The mean cosine over a uniform disk is (1 + cos(radius)) / 2.
         * Reject weak clusters rather than introducing a shadow for sky fill.
         */
        if (power >= total * 0.05f) {
            const float cosine = std::clamp(2 * glm::length(moment) / power - 1, 0.0f, 1.0f);
            output[count++]    = {glm::normalize(moment), energy, std::acos(cosine)};
        }
    }
    std::sort(output.begin(), output.begin() + count, [&](const auto& left, const auto& right) {
        return glm::dot(left.energy_, luma) > glm::dot(right.energy_, luma);
    });
    /*
     * Convert the residual integral divided by pi into average sky radiance.
     * Bound each channel separately when a concentrated source dominates.
     */
    auto fill = glm::vec3{integral};
    for (const auto& source : output.first(count)) {
        fill -= source.energy_;
    }
    for (auto& source : output.first(count)) {
        source.fill_ = glm::max(fill, glm::vec3{}) * 0.25f;
    }
    return count;
}

}  // namespace

/**
 * @brief Retain the baked atlases for lazy upload by each device.
 * @param atlas Prefiltered linear environment, also usable as a compact background.
 * @param detailedSky Optional higher-resolution atlas used only by the sky.
 */
Environment::Environment(
    std::shared_ptr<const Texture> atlas,
    std::shared_ptr<const Texture> detailedSky)
    : atlas_(std::move(atlas)), background_binding_(new CubeTexture(atlas_)) {
    if (detailedSky) {
        detailed_background_binding_.reset(new CubeTexture(std::move(detailedSky)));
    }
}

/**
 * @brief Keep the GPU prefilter output addressable without owning its native allocations.
 * @param capture Logical name used to find the current renderer's published atlas.
 */
Environment::Environment(PostCapture capture)
    : capture_(std::move(capture)), background_binding_(new CubeTexture(*capture_)) {
}

/**
 * @brief Select the sharpest usable background or the reusable prefiltered atlas.
 * @param maximumTextureExtent Maximum sampled texture width and height in texels.
 * @param blurred True when the caller samples nonzero roughness bands.
 * @return Borrowed cube binding with stable texture identity.
 */
const std::shared_ptr<const CubeTexture>& Environment::Background(
    int  maximumTextureExtent,
    bool blurred) const noexcept {
    if (!blurred && detailed_background_binding_) {
        const auto size = detailed_background_binding_->Atlas()->GetImage().size_;
        if (std::max(size.width_, size.height_) <= maximumTextureExtent) {
            return detailed_background_binding_;
        }
    }
    return background_binding_;
}

/**
 * @brief Select an immutable atlas that can be sampled on the CPU.
 * @param blurred Whether the caller needs prefiltered roughness bands.
 * @return Texture retained by this environment, or an empty handle for live captures.
 */
const std::shared_ptr<const Texture>& Environment::RadianceAtlas(bool blurred) const noexcept {
    return Background(std::numeric_limits<int>::max(), blurred)->Atlas();
}

/**
 * @brief Load an HDR panorama and bake its diffuse and reflection lighting.
 * @param path Local path to a Radiance HDR or sRGB-base Ultra HDR JPEG image.
 * @param resolution Maximum face detail and texture footprint policy.
 * @return Environment ready to assign to a Scene.
 */
std::shared_ptr<const Environment> Environment::LoadHdr(
    const std::filesystem::path& path,
    Resolution                   resolution) {
    return LoadHdr(path, resolution, HdrDecoding::FULL_RADIANCE);
}

/**
 * @brief Decode HDR pixels in the caller's radiance convention before prefiltering.
 * @param path Local Radiance RGBE or Ultra HDR panorama.
 * @param resolution Face size and sky detail policy.
 * @param decoding Radiance convention applied before any texture filtering.
 * @return A reusable environment ready for lighting or background rendering.
 */
std::shared_ptr<const Environment> Environment::LoadHdr(
    const std::filesystem::path& path,
    Resolution                   resolution,
    HdrDecoding                  decoding) {
    const auto mode  = decoding == HdrDecoding::THREE_JS_R187 ? Detail::HdrDecodeMode::THREE_JS_R187
                                                              : Detail::HdrDecodeMode::FULL_HDR;
    const auto image = Detail::DecodeHdrImage(path, mode);
    const auto count = static_cast<std::size_t>(image.size_.width_) * image.size_.height_ * 3;
    return FromEquirectangular(image.size_, {image.pixels_.get(), count}, resolution);
}

/**
 * @brief Create and cache the built-in three-panel environment.
 * @return Shared studio environment, baked once across all devices.
 */
std::shared_ptr<const Environment> Environment::Studio() {
    static const auto environment = [] {
        // Broad studio fill and three directional panels, in linear scene-referred units.
        const auto key  = glm::normalize(glm::vec3{0.45f, 0.65f, 0.65f});
        const auto fill = glm::normalize(glm::vec3{-0.65f, 0.3f, 0.72f});
        const auto rim  = glm::normalize(glm::vec3{-0.2f, 0.65f, -0.8f});
        return std::shared_ptr<const Environment>{
            new Environment(Detail::BakeEnvironment([=](const glm::vec3& ray) {
                return glm::vec3{0.32f, 0.35f, 0.40f} * (0.72f + 0.28f * ray.y) +
                       glm::vec3{6.5f, 5.8f, 4.6f} * std::exp(13 * (glm::dot(key, ray) - 1)) +
                       glm::vec3{1.9f, 2.6f, 3.5f} * std::exp(9 * (glm::dot(fill, ray) - 1)) +
                       glm::vec3{3.5f, 4.1f, 5.0f} * std::exp(16 * (glm::dot(rim, ray) - 1));
            }))};
    }();
    return environment;
}

/**
 * @brief Bake an authored equirectangular environment for all PBR reflection roughness levels.
 * @param size Dimensions of the top-down source panorama.
 * @param linearRGB Contiguous finite, nonnegative RGB radiance samples.
 * @param resolution Maximum face detail and texture footprint policy.
 * @return Environment whose baked texture owns its radiance data.
 * @throws std::invalid_argument If the input dimensions or sample values are invalid.
 */
std::shared_ptr<const Environment> Environment::FromEquirectangular(
    PixelSize              size,
    std::span<const float> linearRGB,
    Resolution             resolution) {
    if (size.width_ <= 0 || size.height_ <= 0 ||
        static_cast<std::size_t>(size.width_) >
            std::numeric_limits<std::size_t>::max() / 3 / size.height_ ||
        linearRGB.size() != static_cast<std::size_t>(size.width_) * size.height_ * 3) {
        throw std::invalid_argument(
            "Environment requires a complete finite, nonnegative RGB panorama");
    }
    float peak = 0;
    // Determine whether the compact atlas can preserve the full range while validating the input.
    for (const auto value : linearRGB) {
        if (!std::isfinite(value) || value < 0) {
            throw std::invalid_argument(
                "Environment requires a complete finite, nonnegative RGB panorama");
        }
        peak = std::max(peak, value);
    }
    /*
     * A uniform panorama has only one radiance value, irrespective of
     * source resolution. Exact RGB equality preserves even a one-ULP
     * directional variation. Stop comparing at the first differing channel.
     * Keeping the original value avoids convolution, atlas quantization
     * and a redundant environment proposal on continuing paths.
     */
    if (std::equal(linearRGB.begin() + 3, linearRGB.end(), linearRGB.begin())) {
        const glm::vec3 radiance{linearRGB[0], linearRGB[1], linearRGB[2]};
        auto            result =
            std::shared_ptr<Environment>{new Environment(Detail::BakeUniformEnvironment(radiance))};
        result->uniform_radiance_ = radiance;
        return result;
    }
    // Add a sharp prefilter band only when both panorama axes can supply the detail.
    constexpr PixelSize kHighResolutionSource{2048, 1024};
    const bool          highResolution = resolution != Resolution::COMPACT &&
                                size.width_ >= kHighResolutionSource.width_ &&
                                size.height_ >= kHighResolutionSource.height_;
    const auto sample = [&](const glm::vec3& ray) {
        // Wrap longitude across the equirectangular seam and clamp latitude at the poles.
        constexpr float pi = std::numbers::pi_v<float>;
        const float     u  = std::atan2(ray.z, ray.x) / (2 * pi) + 0.5f;
        const float     v  = std::acos(std::clamp(ray.y, -1.0f, 1.0f)) / pi;
        const float     x  = u * size.width_ - 0.5f;
        const float     y =
            std::clamp(v * size.height_ - 0.5f, 0.0f, static_cast<float>(size.height_ - 1));
        const int  left   = static_cast<int>(std::floor(x));
        const int  top    = static_cast<int>(y);
        const int  bottom = std::min(top + 1, size.height_ - 1);
        const auto pixel  = [&](int px, int py) {
            const auto offset =
                (static_cast<std::size_t>(py) * size.width_ + (px + size.width_) % size.width_) * 3;
            // Bound extreme input radiance before accumulating it during the convolution.
            return glm::min(
                glm::vec3{linearRGB[offset], linearRGB[offset + 1], linearRGB[offset + 2]},
                glm::vec3{Detail::kHalfEnvironmentMaximum});
        };
        return glm::mix(
            glm::mix(pixel(left, top), pixel(left + 1, top), x - left),
            glm::mix(pixel(left, bottom), pixel(left + 1, bottom), x - left),
            y - top);
    };

    auto lighting =
        Detail::BakeEnvironment(sample, peak > Detail::kRgbmEnvironmentMaximum, highResolution);
    // The visible cube can use twice the lighting face size for a 2:1 panorama. Preserve
    // 512-texel sky detail for 1K panoramas as well, while smaller sources share the atlas.
    const bool detailed =
        resolution == Resolution::DETAILED_SKY || resolution == Resolution::MIPMAPPED_SKY;
    const bool useSky   = detailed && size.width_ >= 1024 && size.height_ >= 512;
    const int  faceSize = highResolution ? 1024 : 512;

    /*
     * The folded layout addresses down to eight texels per face. Smaller sources and
     * the sharp-only policy need no extra levels or temporary downsampling buffers.
     */
    const int lastMip =
        useSky && resolution == Resolution::MIPMAPPED_SKY ? (highResolution ? 7 : 6) : 0;
    auto sky = useSky ? Detail::BakeDetailedSky(sample, faceSize, lastMip) : nullptr;
    auto result =
        std::shared_ptr<Environment>{new Environment(std::move(lighting), std::move(sky))};
    result->sky_last_mip_ = lastMip;
    /*
     * Small probes undersample the angular extent of a source. They still
     * provide the full prefiltered radiance, with no additional shadow cost.
     */
    if (size.width_ >= 64 && size.height_ >= 32) {
        result->source_count_ = ExtractSources(size, linearRGB, result->sources_);
    }
    return result;
}

/**
 * @brief Reuse the authored roughness levels for both illumination and the background.
 * @param bytes Original KTX2 file, borrowed only for the duration of this call.
 * @return Environment owning one padded half-float atlas shared across views.
 */
std::shared_ptr<const Environment> Environment::FromPrefilteredKtx2(
    std::span<const std::uint8_t> bytes) {
#if defined(NXR_RENDER_DISABLE_KTX2)
    static_cast<void>(bytes);
    throw std::runtime_error("KTX2 support is disabled");
#else
    PixelSize size{};
    auto      pixels = Detail::DecodePrefilteredKtx2(bytes, size);
    return std::shared_ptr<const Environment>{
        new Environment(Texture::FromRgba16f(size, std::move(pixels)))};
#endif
}

}  // namespace XOS::Nerion
