/**
 * @file shadow-culling.cc
 * @brief Retain shadow casters near clip boundaries and omit provably unreachable atlas faces.
 */

#include "shadow-culling.h"

#include "../core/parallel-work.h"
#include "camera/frustum.h"
#include "object-3d.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <new>
#include <optional>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Double-precision lower and upper corners used during conservative projection.
 */
using DoubleBounds = std::array<glm::dvec3, 2>;

/**
 * @brief Preserve the exact float extrema of a stored geometry bound.
 * @param bounds Immutable triangle positions or a captured positional Morph extent.
 * @return Lower and upper corners, widened before any arithmetic.
 */
[[nodiscard]] DoubleBounds Widen(const GeometryBounds& bounds) noexcept {
    const auto& lo = bounds.minimum_;
    const auto& hi = bounds.maximum_;
    return {
        glm::dvec3{lo.x_, lo.y_, lo.z_},
        glm::dvec3{hi.x_, hi.y_, hi.z_}
    };
}

/**
 * @brief Map a box through three affine rows and include the native float evaluation error.
 * @param source Lower and upper corners of a nonempty local bound.
 * @param transform Matrix sent to the GPU or one of the active skin matrices.
 * @param weightTolerance Additional relative error for weights that are nearly unit-sum.
 * @return A conservative mapped extent, or empty when it cannot be bounded safely.
 */
[[nodiscard]] std::optional<DoubleBounds> MapBounds(
    const DoubleBounds& source,
    const Matrix&       transform,
    double              weightTolerance = 0) noexcept {
    const glm::dvec3 extent = (source[1] - source[0]) * 0.5;
    const glm::dvec3 center = source[0] + extent;
    const glm::dvec3 bound  = glm::max(glm::abs(source[0]), glm::abs(source[1]));
    glm::dvec3       low;
    glm::dvec3       high;
    for (glm::length_t row = 0; row < 3; ++row) {
        const glm::dvec3 axis{transform[0][row], transform[1][row], transform[2][row]};
        const double     offset = transform[3][row];
        const double     magnitude =
            glm::dot(glm::abs(axis), glm::max(bound, glm::dvec3{1})) + std::abs(offset);
        if (!std::isfinite(magnitude) || magnitude >= std::numeric_limits<float>::max() / 64.0) {
            return std::nullopt;
        }
        // Skinning can accumulate four weighted rows before the dot product. Use an absolute
        // envelope even under cancellation, then cover near-zero and subnormal results.
        const double error =
            magnitude * (128 * std::numeric_limits<float>::epsilon() + weightTolerance) + 1e-6;
        const double mid   = glm::dot(axis, center) + offset;
        const double width = glm::dot(glm::abs(axis), extent) + error;
        low[row]           = mid - width;
        high[row]          = mid + width;
    }
    return DoubleBounds{low, high};
}

/**
 * @brief Find a conservative local extent for the caster's submitted vertex positions.
 * @param draw Authored shadow caster before any color-only material replacement.
 * @return Stable geometry bound, or null when the caster must stay in every face.
 */
[[nodiscard]] const GeometryBounds* ShadowBounds(const Draw& draw) noexcept {
    const auto& bounds = draw.geometry_->LocalBounds();
    // Skinning, displacement and wide primitives can escape the captured local bounds.
    if (!bounds || draw.Topology() != PrimitiveTopology::TRIANGLES ||
        (draw.object_ && !draw.object_->frustum_culled_) || !draw.Palette().empty()) {
        return nullptr;
    }
    const auto* surface = draw.Material().Surface();
    if (surface && surface->displacement_map_) {
        return nullptr;
    }
    if (draw.Morph().empty()) {
        return &*bounds;
    }
    const auto& morphed = draw.pose_->morph_bounds_;
    return morphed ? &*morphed : nullptr;
}

/**
 * @brief Bound the mesh-local positions that the shadow vertex shader can emit.
 * @param draw Authored caster packet with its immutable pose and original displacement policy.
 * @return Conservative deformed box, or empty to keep the receiving tile unrestricted.
 */
[[nodiscard]] std::optional<DoubleBounds> CasterSampleBounds(const Draw& draw) noexcept {
    const auto palette = draw.Palette();
    if (palette.empty()) {
        const auto* bounds = ShadowBounds(draw);
        return bounds ? std::optional{Widen(*bounds)} : std::nullopt;
    }
    const auto* material = draw.Material().Surface();
    const auto  joints   = draw.geometry_->SkinJointBounds();
    if (joints.empty() || joints.size() > palette.size() ||
        (draw.object_ && !draw.object_->frustum_culled_) ||
        (material && material->displacement_map_) || !draw.Morph().empty()) {
        return std::nullopt;
    }

    constexpr double kInfinity = std::numeric_limits<double>::infinity();
    DoubleBounds     combined{glm::dvec3{kInfinity}, glm::dvec3{-kInfinity}};
    for (std::size_t joint = 0; joint < joints.size(); ++joint) {
        // A zero weight still multiplies the matrix in the shader. Nonfinite inactive
        // matrices therefore make the resulting pose unsuitable for a conservative proof.
        for (glm::length_t column = 0; column < 4; ++column) {
            const auto& value = palette[joint][column];
            if (!std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.z)) {
                return std::nullopt;
            }
        }
        if (!joints[joint]) {
            continue;
        }
        const auto mapped =
            MapBounds(Widen(*joints[joint]), palette[joint], SkinVertex::weight_sum_tolerance_);
        if (!mapped) {
            return std::nullopt;
        }
        // Every vertex is a convex combination of only the joints influencing it.
        combined[0] = glm::min(combined[0], (*mapped)[0]);
        combined[1] = glm::max(combined[1], (*mapped)[1]);
    }
    return combined;
}

/**
 * @brief Test the exact composed shadow matrix against a local triangle extent.
 * @param draw Caster providing the world-space model transform.
 * @param bounds Finite geometry-local box containing every vertex used by this caster.
 * @param plan Shadow atlas providing the light-space matrices and pixel scale.
 * @return Faces that must be submitted, including numerically ambiguous projections.
 */
[[nodiscard]] ShadowPlan::FaceMask VisibleShadowFaces(
    const Draw&           draw,
    const GeometryBounds& bounds,
    const ShadowPlan&     plan) noexcept {
    using Coverage  = CameraFrustum::Coverage;
    auto candidates = plan.point_faces_ | plan.cascade_faces_;
    auto visible    = plan.AllFaces() & ~candidates;
    while (candidates) {
        const auto face = static_cast<unsigned>(std::countr_zero(candidates));
        candidates &= candidates - 1;
        const Matrix clip = plan.uniforms_.transforms_[face] * draw.model_;
        // Use the same rounded clip matrix as native shadow drawing. The borrowed frustum
        // helper evaluates its planes in geometry-local coordinates with guard pixels and a
        // roundoff bound that includes homogeneous W.
        bool finite = true;
        for (glm::length_t column = 0; column < 4; ++column) {
            for (glm::length_t row = 0; row < 4; ++row) {
                finite &= std::isfinite(clip[column][row]);
            }
        }
        if (!finite || CameraFrustum{clip, plan.Tile(face).Size()}.ClassifyWorld(
                           bounds, {0, 0, 0}) != Coverage::OUTSIDE) {
            visible |= ShadowPlan::FaceMask{1} << face;
        }
    }
    return visible;
}

}  // namespace

/**
 * @brief Fit distant environment shadows to the visible receivers and nearby casters.
 * @param visible Camera packets before material override.
 * @param hidden Off-screen packets that could cast onto a visible receiver.
 * @return World center and bounding radius, or empty when no valid caster is available.
 */
[[nodiscard]] std::optional<glm::vec4> EnvironmentShadowBounds(
    std::span<const Draw> visible,
    std::span<const Draw> hidden) noexcept {
    constexpr double infinity = std::numeric_limits<double>::infinity();
    glm::dvec3       low{infinity};
    glm::dvec3       high{-infinity};
    bool             caster = false;
    /*
     * Reuse the pose-aware shadow bounds. Only draws contributing to the shadow
     * query participate, so a sky dome cannot reduce the effective resolution.
     */
    for (const auto range : {visible, hidden}) {
        for (const auto& draw : range) {
            if (!draw.cast_shadow_ && !draw.receive_shadow_) {
                continue;
            }
            const auto local = CasterSampleBounds(draw);
            const auto world = local ? MapBounds(*local, draw.model_) : std::nullopt;
            if (world) {
                low  = glm::min(low, (*world)[0]);
                high = glm::max(high, (*world)[1]);
                caster |= draw.cast_shadow_;
            }
        }
    }
    /*
     * Leave a guard band for the soft filter; the empty case has no finite center.
     */
    if (!caster || !(glm::length(high - low) > 1e-7)) {
        return std::nullopt;
    }
    return glm::vec4{glm::vec3{(low + high) * 0.5}, float(glm::length(high - low) * 0.55)};
}

/**
 * @brief Compute caster visibility once before the backends record multiple atlas faces.
 * @param draws Original camera draw range, including candidate casters.
 * @param plan Multi-face configuration with final matrices and tile size.
 * @return One mask per input draw, or empty when full submission is preferable.
 */
std::vector<ShadowPlan::FaceMask> BuildShadowFaceMasks(
    std::span<const Draw> draws,
    const ShadowPlan&     plan) {
    // Cubes and camera-fitted cascades often reject whole caster groups. The older fixed
    // directional and spot faces keep their existing submission policy.
    if (!(plan.point_faces_ | plan.cascade_faces_) ||
        std::ranges::none_of(draws, &Draw::cast_shadow_)) {
        return {};
    }
    try {
        std::vector<ShadowPlan::FaceMask> masks(draws.size());
        const auto                        allFaces = plan.AllFaces();
        const auto                        classify = [&](std::size_t begin, std::size_t end) {
            for (auto index = begin; index < end; ++index) {
                const auto& draw = draws[index];
                if (!draw.cast_shadow_) {
                    continue;
                }
                const auto* bounds = ShadowBounds(draw);
                masks[index] = bounds ? VisibleShadowFaces(draw, *bounds, plan) : allFaces;
            }
        };
        constexpr std::size_t kParallelCasterThreshold = 1024;
        constexpr std::size_t kCasterGrain             = 128;
        if (draws.size() < kParallelCasterThreshold) {
            classify(0, draws.size());
        } else {
            ParallelForRanges(std::size_t{0}, draws.size(), kCasterGrain, classify);
        }
        return masks;
    } catch (const std::bad_alloc&) {
        // Dropping the optimization still yields a complete shadow pass without scratch masks.
        return {};
    }
}

/**
 * @brief Bound every relevant caster silhouette before enabling cheap receiver rejection.
 * @param draws Frame packets indexed by the final shadow plan, including offscreen casters.
 * @param plan Atlas faces and filters, updated only for orthographic faces with a finite proof.
 */
void PackShadowSampleBounds(std::span<const Draw> draws, ShadowPlan& plan) noexcept {
    auto&                                        uniforms = plan.uniforms_;
    auto                                         enabled  = ShadowPlan::FaceMask{};
    std::array<float, ShadowUniforms::capacity_> radius{};
    for (const auto& light : uniforms.lights_) {
        if (light.x <= 0.0f) {
            continue;
        }
        const auto first = static_cast<unsigned>(light.x) - 1;
        const auto count = (plan.cascade_faces_ & (1u << first)) ? 2u : 1u;
        for (unsigned face = first; face < first + count; ++face) {
            const auto& clip = uniforms.transforms_[face];
            // Point taps can cross faces and perspective lights require homogeneous bounds.
            if (clip[0].w == 0 && clip[1].w == 0 && clip[2].w == 0 && clip[3].w == 1) {
                enabled |= 1u << face;
                radius[face] = light.w;
            }
        }
    }
    constexpr std::size_t kProjectionBudget = 128;
    if (!enabled || plan.casters_.size() > kProjectionBudget / std::popcount(enabled)) {
        return;
    }
    // Initial limits describe an empty tile. Unknown casters invalidate the affected faces.
    std::array<glm::dvec4, ShadowUniforms::capacity_> bounds;
    bounds.fill({1, 1, -1, -1});
    for (std::size_t caster = 0; caster < plan.casters_.size() && enabled; ++caster) {
        auto faces =
            (plan.caster_faces_.empty() ? plan.AllFaces() : plan.caster_faces_[caster]) & enabled;
        if (!faces) {
            continue;
        }
        const auto& draw  = draws[plan.casters_[caster]];
        const auto  local = CasterSampleBounds(draw);
        if (!local) {
            enabled &= ~faces;
            continue;
        }
        while (faces) {
            const auto face = static_cast<unsigned>(std::countr_zero(faces));
            faces &= faces - 1;
            const Matrix clip = uniforms.transforms_[face] * draw.model_;
            if (clip[0].w != 0 || clip[1].w != 0 || clip[2].w != 0 || clip[3].w != 1) {
                enabled &= ~(1u << face);
                continue;
            }
            const auto mapped = MapBounds(*local, clip);
            if (!mapped) {
                enabled &= ~(1u << face);
                continue;
            }
            auto& extent = bounds[face];
            extent       = {
                std::min(extent.x, (*mapped)[0].x),
                std::min(extent.y, (*mapped)[0].y),
                std::max(extent.z, (*mapped)[1].x),
                std::max(extent.w, (*mapped)[1].y)};
        }
    }
    auto remaining = enabled;
    while (remaining) {
        const auto face = static_cast<unsigned>(std::countr_zero(remaining));
        remaining &= remaining - 1;
        // Reserve the full disk radius plus two texels for bilinear support and raster rounding.
        const double expand =
            2.0 * (static_cast<double>(radius[face]) + 2.0) / plan.Tile(face).width_;
        const auto limits = glm::clamp(
            bounds[face] + glm::dvec4{-expand, -expand, expand, expand},
            glm::dvec4{-2},
            glm::dvec4{2});
        if (limits.x <= -1.00002 && limits.y <= -1.00002 && limits.z >= 1.00002 &&
            limits.w >= 1.00002) {
            enabled &= ~(1u << face);
        } else {
            uniforms.sample_bounds_[face] = glm::vec4{limits};
        }
    }
    // The 24-bit face mask is represented exactly by a float on all three backends.
    uniforms.raster_.y = static_cast<float>(enabled);
    const auto atlas   = plan.Extent();
    // A nonexact reciprocal can move a clamped UV across the center of an edge texel.
    uniforms.raster_.z = !std::has_single_bit(static_cast<unsigned>(atlas.width_)) ||
                         !std::has_single_bit(static_cast<unsigned>(atlas.height_));
}

}  // namespace XOS::Nerion::Detail
