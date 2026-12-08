/**
 * @file shadow-culling.cc
 * @brief Retain shadow casters near clip boundaries and omit provably unreachable atlas faces.
 */

#include "shadow-culling.h"

#include "../core/parallel-work.h"
#include "camera/frustum.h"
#include "object-3d.h"

#include <algorithm>
#include <cmath>
#include <new>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Find the unchanged local extent that a rigid caster sends to its vertex shader.
 * @param draw Authored shadow caster before any color-only material replacement.
 * @return Stable geometry bound, or null when the caster must stay in every face.
 */
[[nodiscard]] const GeometryBounds* RigidShadowBounds(const Draw& draw) noexcept {
    const auto& bounds = draw.geometry_->LocalBounds();
    // Deformation and displacement can escape the base geometry extent. Wide or edge primitives
    // can also generate coverage beyond the projected triangle positions.
    if (!bounds || draw.Topology() != PrimitiveTopology::TRIANGLES ||
        (draw.object_ && !draw.object_->frustum_culled_) || !draw.Palette().empty() ||
        !draw.Morph().empty()) {
        return nullptr;
    }
    const auto* surface = draw.Material().Surface();
    return surface && surface->displacement_map_ ? nullptr : &*bounds;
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
    using Coverage = CameraFrustum::Coverage;
    const PixelSize tile{plan.tile_size_, plan.tile_size_};
    auto            candidates = plan.point_faces_;
    auto            visible    = plan.AllFaces() & ~candidates;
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
        if (!finite ||
            CameraFrustum{clip, tile}.ClassifyWorld(bounds, {0, 0, 0}) != Coverage::OUTSIDE) {
            visible |= ShadowPlan::FaceMask{1} << face;
        }
    }
    return visible;
}

}  // namespace

/**
 * @brief Compute caster visibility once before the backends record multiple atlas faces.
 * @param draws Original camera draw range, including candidate casters.
 * @param plan Multi-face configuration with final matrices and tile size.
 * @return One mask per input draw, or empty when full submission is preferable.
 */
std::vector<ShadowPlan::FaceMask> BuildShadowFaceMasks(
    std::span<const Draw> draws,
    const ShadowPlan&     plan) {
    // Cube faces commonly exclude most casters. Leave directional and spot faces on their
    // established path, including scenes whose atlas only contains those lights.
    if (!plan.point_faces_ || std::ranges::none_of(draws, &Draw::cast_shadow_)) {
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
                const auto* bounds = RigidShadowBounds(draw);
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

}  // namespace XOS::Nerion::Detail
