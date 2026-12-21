/**
 * @file gaussian-projection-cache.cc
 * @brief Project anisotropic covariance and evaluate higher-order color for visible Gaussian
 * splats.
 */

#include "gaussian-projection-cache.h"
#include "gaussian-splats.h"
#include "../core/parallel-work.h"
#include "../scene/geometry.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Cut off Gaussian coverage after three standard deviations.
 */
constexpr float kRadius = 3;

/**
 * @brief Decode authored channel data before the renderer blends in linear light.
 * @param value Authored channel including the spherical harmonic contribution when available.
 * @param colorSpace Source transfer function.
 * @return The nonnegative scene-linear channel.
 */
float LinearChannel(float value, TextureColorSpace colorSpace) {
    value = std::max(0.0f, value);
    if (colorSpace != TextureColorSpace::SRGB) {
        return value;
    }
    return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

/**
 * @brief Fit the projected ellipse and clip its conservative bounding rectangle.
 * @param point Homogeneous center in the cloud's local space.
 * @param color Authored base color or predecoded linear base color, including opacity.
 * @param axes Scaled local covariance axes prepared once for every view.
 * @param transform Adjusted local-to-clip transform.
 * @param pixels Physical pixels per unit of normalized device extent.
 * @return Packed quad or an empty result when the splat cannot contribute.
 */
std::optional<ProjectedGaussian> ProjectOne(
    const glm::vec4&      point,
    Color                 color,
    const glm::mat3&      axes,
    const Detail::Matrix& transform,
    const glm::vec2&      pixels) {
    const glm::vec4 center = transform * point;
    if (!(center.w > 0 && center.z >= 0 && center.z <= center.w) || color.a_ < 1.0f / 255) {
        return std::nullopt;
    }
    const glm::vec2 ndc = glm::vec2{center} / center.w;
    glm::dvec3      x;
    glm::dvec3      y;
    // The derivative of the perspective divide transfers all three covariance axes into pixels.
    for (int i = 0; i < 3; ++i) {
        const glm::vec4  tangent  = transform * glm::vec4{axes[i], 0};
        const glm::dvec2 gradient = (glm::dvec2(tangent) - glm::dvec2(ndc) * double(tangent.w)) *
                                    glm::dvec2(pixels) / double(center.w);
        x[i] = gradient.x;
        y[i] = gradient.y;
    }
    // Convolve with a unit-mass pixel filter so subpixel splats stay stable without gaining
    // opacity.
    constexpr double kPixelVariance = 0.3;
    const double     xx             = glm::dot(x, x);
    const double     yy             = glm::dot(y, y);
    const double     a              = xx + kPixelVariance;
    const double     b              = glm::dot(x, y);
    const double     c              = yy + kPixelVariance;
    const double     sx             = std::sqrt(a);
    const double     sy             = std::sqrt(c);
    if (!std::isfinite(sx) || !std::isfinite(sy) ||
        std::abs(ndc.x) > 1 + (kRadius * sx + 1) / pixels.x ||
        std::abs(ndc.y) > 1 + (kRadius * sy + 1) / pixels.y) {
        return std::nullopt;
    }
    // The cross product evaluates det(covariance) without subtracting nearly equal values.
    const glm::dvec3 area        = glm::cross(x, y);
    const double     determinant = glm::dot(area, area);
    const double     filtered    = determinant + kPixelVariance * (xx + yy + kPixelVariance);
    color.a_ *= static_cast<float>(std::sqrt(determinant / filtered));
    if (!(color.a_ >= 1.0f / 255)) {
        return std::nullopt;
    }

    // A Cholesky factor maps a unit circular kernel to the same covariance as its principal axes.
    const double shear    = b / sx;
    const double vertical = std::sqrt(std::max(0.0, c - shear * shear));
    const float  dx       = float(kRadius * sx / pixels.x);
    const float  dy       = float(kRadius * shear / pixels.y);
    const float  h        = float(kRadius * vertical / pixels.y);
    if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(h)) {
        return std::nullopt;
    }
    return ProjectedGaussian{
        {center.x, center.y, center.z, center.w},
        {      dx,       dy,        0,        h},
        color
    };
}

/**
 * @brief Decode the view-dependent color and convert it to scene-linear RGB.
 * @param color Base RGB and center opacity.
 * @param coefficients Channel-major higher-order coefficients.
 * @param direction Normalized local-space direction from the camera to the splat.
 * @param colorSpace Transfer function used by the exported values.
 * @return Linear straight color with its original opacity.
 */
Color ProjectColor(
    Color                  color,
    std::span<const float> coefficients,
    glm::vec3              direction,
    TextureColorSpace      colorSpace) {
    const float x  = direction.x;
    const float y  = direction.y;
    const float z  = direction.z;
    const float xx = x * x;
    const float yy = y * y;
    const float zz = z * z;
    // Real spherical harmonic basis, with the DC contribution already included in the base RGB.
    const std::array weights{
        -0.488602512f * y,
        0.488602512f * z,
        -0.488602512f * x,
        1.092548431f * x * y,
        -1.092548431f * y * z,
        0.315391565f * (2 * zz - xx - yy),
        -1.092548431f * x * z,
        0.546274215f * (xx - yy),
        -0.590043590f * y * (3 * xx - yy),
        2.890611442f * x * y * z,
        -0.457045799f * y * (4 * zz - xx - yy),
        0.373176333f * z * (2 * zz - 3 * xx - 3 * yy),
        -0.457045799f * x * (4 * zz - xx - yy),
        1.445305721f * z * (xx - yy),
        -0.590043590f * x * (xx - 3 * yy)};
    const auto       stride = coefficients.size() / 3;
    const std::array channels{&color.r_, &color.g_, &color.b_};
    for (std::size_t i = 0; i < channels.size(); ++i) {
        const auto channel = coefficients.subspan(i * stride, stride);
        *channels[i]       = LinearChannel(
            std::inner_product(channel.begin(), channel.end(), weights.begin(), *channels[i]),
            colorSpace);
    }
    return color;
}

}  // namespace

/**
 * @brief Cache the immutable work shared by every camera pose on this asset.
 * @param cloud Source data whose rotations have already been normalized.
 */
GaussianProjectionCache::GaussianProjectionCache(const GaussianSplats& cloud) {
    const auto count = cloud.splats_.size();
    axes_.reserve(count);
    if (cloud.harmonics_.empty()) {
        linear_colors_.reserve(count);
    }
    for (const auto& splat : cloud.splats_) {
        const auto& q    = splat.rotation_;
        auto        axes = glm::mat3_cast(glm::quat{q[0], q[1], q[2], q[3]});
        axes[0] *= splat.scale_.x_;
        axes[1] *= splat.scale_.y_;
        axes[2] *= splat.scale_.z_;
        axes_.push_back(axes);
        if (cloud.harmonics_.empty()) {
            const auto& color = splat.color_;
            linear_colors_.push_back(
                {LinearChannel(color.r_, cloud.color_space_),
                 LinearChannel(color.g_, cloud.color_space_),
                 LinearChannel(color.b_, cloud.color_space_),
                 color.a_});
        }
    }
}

/**
 * @brief Store an already-ordered instance stream without building intermediate mesh indices.
 * @param splats Camera-local packed vertices.
 * @param center Object-space sort center.
 */
Geometry::Geometry(std::vector<ProjectedGaussian>&& splats, Vec3 center)
    : topology_(PrimitiveTopology::GAUSSIAN_SPLATS),
      gaussians_(std::move(splats)),
      primitive_center_(center) {
}

/**
 * @brief Reuse a camera projection or prepare a new stream for the device upload caches.
 * @param cloud Source Gaussians and per-node cache.
 * @param clip Object-to-clip transform.
 * @param eye Object-to-camera transform.
 * @param extent Pixel dimensions of the render target.
 * @return Visible instances sorted farthest first, or null when none are visible.
 */
std::shared_ptr<const Geometry> GaussianProjectionCache::Project(
    const GaussianSplats& cloud,
    const Detail::Matrix& clip,
    const Detail::Matrix& eye,
    PixelSize             extent) {
    auto&                  cache = *cloud.projection_;
    const std::scoped_lock lock{cache.mutex_};
    for (std::size_t i = 0; i < cache.entries_.size(); ++i) {
        const auto& entry = cache.entries_[i];
        if (entry.extent_ == extent && entry.clip_ == clip && entry.eye_ == eye) {
            if (i != 0) {
                std::swap(cache.entries_[i], cache.entries_.front());
            }
            return cache.entries_.front().geometry_;
        }
    }
    const glm::vec2       pixels{0.5f * extent.width_, 0.5f * extent.height_};
    const auto            count       = cloud.splats_.size();
    const auto            stride      = cloud.harmonics_.size() / count;
    const glm::vec3       localCamera = stride ? glm::vec3(glm::inverse(eye)[3]) : glm::vec3(0);
    constexpr std::size_t kBlock      = 4096;
    const auto            blocks      = (count + kBlock - 1) / kBlock;
    cache.projected_.resize(count);
    cache.order_.resize(count);
    cache.ranges_.resize(blocks);

    // Each block writes disjoint slots, then reports the prefix it actually projected.
    const auto projectRange = [&](std::size_t block) {
        const auto              first = block * kBlock;
        const auto              end   = std::min(first + kBlock, count);
        GaussianProjectionRange range;
        for (auto i = first; i < end; ++i) {
            const auto&     splat = cloud.splats_[i];
            const glm::vec3 position{splat.position_.x_, splat.position_.y_, splat.position_.z_};
            const glm::vec4 point{position, 1};
            const auto&     color     = stride ? splat.color_ : cache.linear_colors_[i];
            auto            projected = ProjectOne(point, color, cache.axes_[i], clip, pixels);
            if (!projected) {
                continue;
            }
            const float depth = (eye * point).z;
            if (!std::isfinite(depth)) {
                continue;
            }
            if (stride) {
                const glm::vec3 ray    = position - localCamera;
                const float     length = glm::length(ray);
                const glm::vec3 direction =
                    length > 0 && std::isfinite(length) ? ray / length : glm::vec3{0, 0, -1};
                projected->color_ = ProjectColor(
                    projected->color_,
                    std::span{cloud.harmonics_}.subspan(i * stride, stride),
                    direction,
                    cloud.color_space_);
            }
            range.minimum_ = glm::min(range.minimum_, position);
            range.maximum_ = glm::max(range.maximum_, position);
            cache.order_[first + range.visible_++] =
                Detail::GaussianDepthOrder::Key(depth, static_cast<std::uint32_t>(i));
            cache.projected_[i] = *projected;
        }
        cache.ranges_[block] = range;
    };
    if (blocks == 1) {
        projectRange(0);
    } else {
        Detail::ParallelFor(std::size_t{0}, blocks, projectRange);
    }

    // Compact only the keys. The unique source index also resolves exact depth ties on every
    // worker.
    GaussianProjectionRange totals;
    const auto              begin = cache.order_.begin();
    for (std::size_t block = 0; block < blocks; ++block) {
        const auto& range  = cache.ranges_[block];
        const auto  offset = block * kBlock;
        if (totals.visible_ < offset) {
            std::move(begin + offset, begin + offset + range.visible_, begin + totals.visible_);
        }
        totals.visible_ += range.visible_;
        totals.minimum_ = glm::min(totals.minimum_, range.minimum_);
        totals.maximum_ = glm::max(totals.maximum_, range.maximum_);
    }

    std::shared_ptr<const Geometry> geometry;
    if (totals.visible_) {
        const auto order = cache.depth_order_.Sort(std::span{cache.order_}.first(totals.visible_));
        std::vector<ProjectedGaussian> sorted(totals.visible_);
        const auto                     gather = [&](std::size_t first, std::size_t end) {
            for (auto i = first; i < end; ++i) {
                sorted[i] = cache.projected_[static_cast<std::uint32_t>(order[i])];
            }
        };
        if (totals.visible_ < kBlock) {
            gather(0, totals.visible_);
        } else {
            Detail::ParallelForRanges(std::size_t{0}, totals.visible_, kBlock, gather);
        }
        const auto& lo = totals.minimum_;
        const auto& hi = totals.maximum_;
        geometry       = std::make_shared<Geometry>(
            std::move(sorted),
            Vec3{std::midpoint(lo.x, hi.x), std::midpoint(lo.y, hi.y), std::midpoint(lo.z, hi.z)});
    }
    cache.entries_.back() = std::exchange(cache.entries_.front(), {clip, eye, extent, geometry});
    return geometry;
}

}  // namespace XOS::Nerion
