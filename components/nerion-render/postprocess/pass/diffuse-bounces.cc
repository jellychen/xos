/**
 * @file diffuse-bounces.cc
 * @brief Integrates successive diffuse light bounces before the GPU gathers the final reflection.
 */

#include "diffuse-bounces.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Shared world-space biases corresponding to the GPU visibility segment.
 */
constexpr float kOriginOffset = 0.006f, kStartBias = 0.001f, kEndBias = 0.003f;

/**
 * @brief Ignore contributions below this form factor or linear radiance.
 */
constexpr float kMinimumTransfer = 1e-5f;

/**
 * @brief Angular tolerance below which a ray is parallel to an AABB slab.
 */
constexpr float kParallelTolerance = 1e-8f;

/**
 * @brief Return a unit direction for an incident ray, or zero for a degenerate corner.
 * @param ray Direction from the receiver toward an emitter's clipped vertex.
 * @return Unit direction or zero.
 */
glm::vec3 Unit(const glm::vec3& ray) noexcept {
    const float lengthSquared = glm::dot(ray, ray);
    return lengthSquared > 1e-20f ? ray / std::sqrt(lengthSquared) : glm::vec3{0};
}

}  // namespace

/**
 * @brief Compute a diffuse form factor from a triangle to a receiving point.
 * @param corners Oriented source vertices expressed relative to the receiver.
 * @param normal Unit normal at the receiver.
 * @return Cosine-weighted solid angle divided by pi.
 */
float DiffuseFormFactor(const std::array<glm::vec3, 3>& corners, const glm::vec3& normal) noexcept {
    std::array<glm::vec3, 4> polygon;
    std::size_t              count          = 0;
    glm::vec3                previous       = corners.back();
    float                    previousHeight = glm::dot(previous, normal);

    // Clip before projecting onto the unit sphere to preserve sources crossing the horizon.
    for (const auto& corner : corners) {
        const float height = glm::dot(corner, normal);
        if ((previousHeight > 0) != (height > 0)) {
            const float fraction = previousHeight / (previousHeight - height);
            polygon[count++]     = Unit(glm::mix(previous, corner, fraction));
        }
        if (height > 0) {
            polygon[count++] = Unit(corner);
        }
        previous       = corner;
        previousHeight = height;
    }
    if (count < 3) {
        return 0;
    }

    // Sum the projected spherical edges, matching the final GPU diffuse integral.
    glm::vec3 sum{0};
    for (std::size_t i = 0; i < count; ++i) {
        const auto& a    = polygon[i];
        const auto& b    = polygon[(i + 1) % count];
        const auto  edge = glm::cross(a, b);
        const float sine = glm::length(edge);
        sum += edge * (std::atan2(sine, glm::dot(a, b)) / std::max(sine, 1e-7f));
    }
    return std::clamp(
        std::abs(glm::dot(normal, sum)) / (2 * std::numbers::pi_v<float>), 0.0f, 1.0f);
}

namespace {

/**
 * @brief Check a bounded ray against one AABB in the visibility hierarchy.
 * @param origin Ray start in world coordinates.
 * @param inverseDirection Per-axis reciprocal of the ray direction, or zero on parallel axes.
 * @param end Maximum ray distance after excluding the emitter itself.
 * @param low Lower AABB corner.
 * @param high Upper AABB corner.
 * @return True if any part of the segment crosses the bounds.
 */
bool OverlapsBounds(
    const glm::vec3& origin,
    const glm::vec3& inverseDirection,
    float            end,
    const glm::vec4& low,
    const glm::vec4& high) noexcept {
    float start = kStartBias;
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        // A parallel ray is either outside the slab or unconstrained by that axis.
        if (inverseDirection[axis] == 0.0f) {
            if (origin[axis] < low[axis] || origin[axis] > high[axis]) {
                return false;
            }
            continue;
        }
        const float a = (low[axis] - origin[axis]) * inverseDirection[axis];
        const float b = (high[axis] - origin[axis]) * inverseDirection[axis];
        start         = std::max(start, std::min(a, b));
        end           = std::min(end, std::max(a, b));
        if (end < start) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Test a ray segment against either side of a packed occluder triangle.
 * @param origin Ray start in world coordinates.
 * @param direction Unit direction toward the sampled emitter.
 * @param end Maximum hit distance after applying the source endpoint bias.
 * @param triangle Three consecutive world-space corners in the shared blocker list.
 * @return True when the intersection lies strictly between the endpoints.
 */
bool HitsTriangle(
    const glm::vec3&              origin,
    const glm::vec3&              direction,
    float                         end,
    std::span<const glm::vec4, 3> triangle) noexcept {
    const glm::vec3 a{triangle[0]};
    const auto      ab          = glm::vec3{triangle[1]} - a;
    const auto      ac          = glm::vec3{triangle[2]} - a;
    const auto      p           = glm::cross(direction, ac);
    const float     determinant = glm::dot(ab, p);
    if (std::abs(determinant) < 1e-7f) {
        return false;
    }
    const auto  s       = origin - a;
    const auto  q       = glm::cross(s, ab);
    const float inverse = 1.0f / determinant;
    const float u       = glm::dot(s, p) * inverse;
    const float v       = glm::dot(direction, q) * inverse;
    const float hit     = glm::dot(ac, q) * inverse;
    return u >= 0 && v >= 0 && u + v <= 1 && hit > kStartBias && hit < end;
}

/**
 * @brief Traverse the same world-space visibility tree consumed by the GPU.
 * @param origin Ray start, offset away from the receiving triangle.
 * @param point Jitter-free point on an emitting triangle.
 * @param nodes Encoded stackless visibility hierarchy.
 * @param occluders Packed blocker vertices.
 * @return True when no rigid visibility triangle blocks the sample.
 */
bool IsVisible(
    const glm::vec3&           origin,
    const glm::vec3&           point,
    std::span<const glm::vec4> nodes,
    std::span<const glm::vec4> occluders) noexcept {
    const auto  ray      = point - origin;
    const float distance = glm::length(ray);
    if (distance <= kStartBias + kEndBias) {
        return true;
    }
    const auto direction = ray / distance;
    glm::vec3  inverse{0};
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        if (std::abs(direction[axis]) >= kParallelTolerance) {
            inverse[axis] = 1.0f / direction[axis];
        }
    }
    const float end = distance - kEndBias;
    for (std::size_t node = 0; node < nodes.size() / 2;) {
        const auto& low    = nodes[node * 2];
        const auto& high   = nodes[node * 2 + 1];
        const bool  branch = low.w < 0;
        if (!OverlapsBounds(origin, inverse, end, low, high)) {
            node = branch ? static_cast<std::size_t>(-low.w - 1) : node + 1;
            continue;
        }
        ++node;
        if (branch) {
            continue;
        }
        const auto first = static_cast<std::size_t>(low.w) * 3;
        const auto count = static_cast<std::size_t>(high.w) * 3;
        // Stop at the first blocker and never test triangles outside a crossed leaf.
        for (std::size_t i = first; i < first + count; i += 3) {
            if (HitsTriangle(
                    origin,
                    direction,
                    end,
                    std::span<const glm::vec4, 3>{occluders.data() + i, 3})) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Compute transfer from one emitting triangle to the center of a reflecting patch.
 * @param origin Receiving patch centroid offset along its normal.
 * @param normal Unit receiving normal.
 * @param source Oriented world-space corners of the immediate donor.
 * @param twoSided Whether both faces of an authored emitter can radiate.
 * @param nodes Encoded rigid visibility hierarchy.
 * @param occluders Packed blocker vertices.
 * @param radius Distance cutoff for this leg of the light path.
 * @return Visibility- and distance-weighted diffuse form factor.
 */
float Transfer(
    const glm::vec3&                origin,
    const glm::vec3&                normal,
    const std::array<glm::vec3, 3>& source,
    bool                            twoSided,
    std::span<const glm::vec4>      nodes,
    std::span<const glm::vec4>      occluders,
    float                           radius) noexcept {
    const glm::vec3 center          = (source[0] + source[1] + source[2]) / 3.0f;
    const auto      ray             = center - origin;
    const float     squaredDistance = glm::dot(ray, ray);
    const auto      donorNormal     = glm::cross(source[1] - source[0], source[2] - source[0]);
    if (squaredDistance >= radius * radius || (!twoSided && glm::dot(donorNormal, ray) >= 0)) {
        return 0;
    }
    const float factor =
        DiffuseFormFactor({source[0] - origin, source[1] - origin, source[2] - origin}, normal);
    if (factor < kMinimumTransfer) {
        return 0;
    }

    // Fixed inset samples match the spatial gather and make moving blockers deterministic.
    unsigned visible = 0;
    for (const auto& corner : source) {
        visible += IsVisible(origin, glm::mix(center, corner, 0.5f), nodes, occluders);
    }
    const float fade = 1 - glm::smoothstep(radius * 0.65f, radius, std::sqrt(squaredDistance));
    return factor * (static_cast<float>(visible) / 3.0f) * fade;
}

/**
 * @brief Check for a finite light contribution above the shared threshold.
 * @param value Linear reflected RGB.
 * @return True if any channel contributes usable radiance.
 */
bool HasRadiance(const glm::vec3& value) noexcept {
    return std::isfinite(value.r) && std::isfinite(value.g) && std::isfinite(value.b) &&
           std::max({value.r, value.g, value.b}) > kMinimumTransfer;
}

/**
 * @brief Partition the largest relay triangles while preserving every original surface.
 * @param patches Coarse oriented triangles participating in diffuse light transport.
 * @param radius World-space trace radius of one diffuse leg.
 * @param budget Maximum number of output patches, including unrefined triangles.
 * @return Refined triangles, or an empty array when no subdivision is needed.
 */
std::vector<DiffusePatch>
RefinePatches(std::span<const DiffusePatch> patches, float radius, std::size_t budget) {
    constexpr std::size_t kAdditionalPatches = 3;
    if (budget < patches.size() + kAdditionalPatches) {
        return {};
    }

    // Compare edge length with the trace radius so refinement follows the scene's units.
    const float                                minimumEdge = radius * 0.25f;
    std::vector<std::pair<float, std::size_t>> candidates;
    candidates.reserve(patches.size());
    for (std::size_t i = 0; i < patches.size(); ++i) {
        const auto& corners = patches[i].corners_;
        const auto  ab      = corners[1] - corners[0];
        const auto  bc      = corners[2] - corners[1];
        const auto  ca      = corners[0] - corners[2];
        const auto  longest = std::max({glm::dot(ab, ab), glm::dot(bc, bc), glm::dot(ca, ca)});
        if (longest > minimumEdge * minimumEdge) {
            candidates.emplace_back(longest, i);
        }
    }
    if (candidates.empty()) {
        return {};
    }

    // Keep the partition independent of view projection and lighting visibility. A moving
    // blocker changes the radiance that reaches a child without moving the subdivision.
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.first == b.first ? a.second < b.second : a.first > b.first;
    });
    const auto count = std::min(candidates.size(), (budget - patches.size()) / kAdditionalPatches);
    std::vector<unsigned char> split(patches.size());
    for (std::size_t i = 0; i < count; ++i) {
        split[candidates[i].second] = true;
    }
    std::vector<DiffusePatch> refined;
    refined.reserve(patches.size() + count * kAdditionalPatches);
    for (std::size_t i = 0; i < patches.size(); ++i) {
        const auto& patch = patches[i];
        if (!split[i]) {
            refined.push_back(patch);
            continue;
        }
        // Midpoints partition the original area into four equally sized, consistently wound
        // triangles. Only the lighting representation changes. The blockers stay intact.
        const auto& [a, b, c] = patch.corners_;
        const auto ab         = (a + b) * 0.5f;
        const auto bc         = (b + c) * 0.5f;
        const auto ca         = (c + a) * 0.5f;
        refined.push_back({
            {a, ab, ca},
            patch.normal_, patch.reflectance_
        });
        refined.push_back({
            {ab, b, bc},
            patch.normal_, patch.reflectance_
        });
        refined.push_back({
            {ca, bc, c},
            patch.normal_, patch.reflectance_
        });
        refined.push_back({
            {ab, bc, ca},
            patch.normal_, patch.reflectance_
        });
    }
    return refined;
}

}  // namespace

/**
 * @brief Append the sum of the higher bounce orders as ordinary light records for the shaders.
 * @param emitters Direct light records, extended after all transport iterations finish.
 * @param patches Oriented receivers eligible for the world-space diffuse approximation.
 * @param nodes Read-only stackless visibility hierarchy.
 * @param occluders Packed blocker triangle vertices referenced by the hierarchy.
 * @param radius World-space trace radius for each leg of the path.
 * @param bounces Number of reflections, with the last reflection evaluated on the GPU.
 * @param patchBudget Maximum number of relays to encode after spatial refinement.
 */
void AppendDiffuseBounces(
    std::vector<glm::vec4>&       emitters,
    std::span<const DiffusePatch> patches,
    std::span<const glm::vec4>    nodes,
    std::span<const glm::vec4>    occluders,
    float                         radius,
    unsigned                      bounces,
    std::size_t                   patchBudget) {
    const auto refined = RefinePatches(patches, radius, patchBudget);
    if (!refined.empty()) {
        patches = refined;
    }

    // These arrays store an immutable previous order, the current order, and their sum.
    std::vector<glm::vec3> previous(patches.size(), glm::vec3{0});
    std::vector<glm::vec3> current(patches.size(), glm::vec3{0});
    std::vector<glm::vec3> reflected(patches.size(), glm::vec3{0});
    for (unsigned order = 1; order < bounces; ++order) {
        for (std::size_t i = 0; i < patches.size(); ++i) {
            const auto& patch   = patches[i];
            const auto& corners = patch.corners_;
            const auto  origin =
                (corners[0] + corners[1] + corners[2]) / 3.0f + patch.normal_ * kOriginOffset;
            glm::vec3 incoming{0};
            if (order == 1) {
                for (std::size_t donor = 0; donor < emitters.size(); donor += 4) {
                    const std::array source{
                        glm::vec3{emitters[donor]},
                        glm::vec3{emitters[donor + 1]},
                        glm::vec3{emitters[donor + 2]}};
                    incoming += glm::vec3{emitters[donor + 3]} * Transfer(
                                                                     origin,
                                                                     patch.normal_,
                                                                     source,
                                                                     emitters[donor].w > 0,
                                                                     nodes,
                                                                     occluders,
                                                                     radius);
                }
            } else {
                // Each order reads only the preceding order, so a transported term enters once.
                for (std::size_t donor = 0; donor < patches.size(); ++donor) {
                    if (donor != i && HasRadiance(previous[donor])) {
                        incoming += previous[donor] * Transfer(
                                                          origin,
                                                          patch.normal_,
                                                          patches[donor].corners_,
                                                          false,
                                                          nodes,
                                                          occluders,
                                                          radius);
                    }
                }
            }
            current[i] = incoming * patch.reflectance_;
            reflected[i] += current[i];
        }
        previous.swap(current);
    }

    // A source is one-sided because this patch's reflected energy belongs to its lit hemisphere.
    for (std::size_t i = 0; i < patches.size(); ++i) {
        if (HasRadiance(reflected[i])) {
            for (const auto& corner : patches[i].corners_) {
                emitters.emplace_back(corner, 0);
            }
            emitters.emplace_back(reflected[i], 0);
        }
    }
}

}  // namespace XOS::Nerion::Detail
