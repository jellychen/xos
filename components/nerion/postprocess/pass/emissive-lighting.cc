/**
 * @file emissive-lighting.cc
 * @brief Extracts world-space emitter triangles and bounded visibility geometry.
 */

#include "emissive-lighting.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Explicit work limits for the opaque view's optional world-space gather.
 */
constexpr std::size_t maxEmitters = 48, maxOccluderTriangles = 384, maxOccluderMeshes = 48;

/**
 * @brief Lower and upper corners with the first triangle and inclusive count in W.
 */
using OccluderBounds = std::array<glm::vec4, 2>;

/**
 * @brief Pack a preorder bounding hierarchy. A missed internal node skips its whole subtree.
 * @param leaves Mesh bounds with triangle spans that stay fixed as leaves are reordered.
 * @param nodes Flat GPU records, two vec4 values per node.
 */
void PackVisibilityTree(std::span<OccluderBounds> leaves, std::vector<glm::vec4>& nodes) {
    if (leaves.size() == 1) {
        nodes.insert(nodes.end(), leaves.front().begin(), leaves.front().end());
        return;
    }
    glm::vec3 low{leaves.front()[0]};
    glm::vec3 high{leaves.front()[1]};
    for (const auto& bounds : leaves.subspan(1)) {
        low  = glm::min(low, glm::vec3(bounds[0]));
        high = glm::max(high, glm::vec3(bounds[1]));
    }
    const auto          extent = high - low;
    const glm::length_t axis   = extent.x >= extent.y && extent.x >= extent.z ? 0
                                 : extent.y >= extent.z                       ? 1
                                                                              : 2;
    const auto          middle = leaves.size() / 2;
    std::ranges::nth_element(leaves, leaves.begin() + middle, [&](const auto& a, const auto& b) {
        const float first  = std::midpoint(a[0][axis], a[1][axis]);
        const float second = std::midpoint(b[0][axis], b[1][axis]);
        return first != second ? first < second : a[0].w < b[0].w;
    });

    // W is negative only for a branch and encodes the first node after both children.
    const auto branch = nodes.size();
    nodes.emplace_back(low, 0);
    nodes.emplace_back(high, 0);
    PackVisibilityTree(leaves.first(middle), nodes);
    PackVisibilityTree(leaves.subspan(middle), nodes);
    nodes[branch].w = -static_cast<float>(nodes.size() / 2 + 1);
}

/**
 * @brief Borrow a draw's shared Phong or PBR parameters when present.
 * @param draw Recorded draw item to encode.
 */
const MeshLitParameters* Surface(const Draw& draw) noexcept {
    const auto* standard = draw.Material().Standard();
    return standard ? static_cast<const MeshLitParameters*>(standard) : draw.Material().Phong();
}

/**
 * @brief Identify draws whose triangles match the positions and coverage sent to the GPU.
 * @param draw Recorded draw item to encode.
 * @param surface Native presentation surface supplied by the host.
 * @return True when this draw can contribute rigid opaque emissive geometry.
 */
bool RigidOpaque(const Draw& draw, const MeshLitParameters* surface) noexcept {
    const auto& unlit = draw.Material().unlit_;
    // A wireframe has no triangle area for world-space radiance or occlusion.
    return !draw.environment_background_ && draw.Topology() == PrimitiveTopology::TRIANGLES &&
           draw.geometry_->LocalBounds() &&
           draw.Palette().empty() && draw.Morph().empty() &&
           (surface ? !surface->displacement_map_ && surface->alpha_test_ <= 0
                    : unlit.alpha_mode_ != MeshBasicOptions::AlphaMode::MASK ||
                          unlit.alpha_cutoff_ <= 0);
}

/**
 * @brief Return the number of indexed or expanded triangles in a draw.
 * @param draw Recorded draw item to encode.
 * @return Number of triangles represented by the supplied geometry.
 */
std::size_t TriangleCount(const Draw& draw) noexcept {
    return draw.NativeRange().count_ / 3;
}

/**
 * @brief Transform the three corners of a triangle with the visible draw's model matrix.
 * @param draw Recorded draw item to encode.
 * @param index Index of the selected item or resource.
 * @return The three source vertices transformed into world space.
 */
std::array<glm::vec3, 3> WorldTriangle(const Draw& draw, std::size_t index) {
    const auto               vertices = draw.geometry_->Vertices();
    const auto               indices  = draw.geometry_->Indices();
    const auto               first    = draw.NativeRange().first_;
    std::array<glm::vec3, 3> points;
    for (std::size_t corner = 0; corner < points.size(); ++corner) {
        const auto  offset = first + index * 3 + corner;
        const auto& p      = vertices[indices.empty() ? offset : indices[offset]].position_;
        points[corner]     = glm::vec3(draw.model_ * glm::vec4{p.x_, p.y_, p.z_, 1});
    }
    return points;
}

}  // namespace

/**
 * @brief Collect complete eligible emitters, then the rigid geometry used for visibility.
 * @param opaque Opaque draws used to build the visibility inputs.
 */
EmissiveLighting::EmissiveLighting(std::span<const Draw> opaque) {
    emitter_draws_.resize(opaque.size());
    std::vector<glm::vec4> emission;
    // Keep all triangles of each selected emitter together. Partially registering a mesh would
    // arbitrarily remove some of its light.
    for (std::size_t index = 0; index < opaque.size(); ++index) {
        const auto& draw    = opaque[index];
        const auto* surface = Surface(draw);
        // Masked color can still block visibility but must not seed indirect radiance.
        if (!draw.Material().color_write_ || !surface || surface->emissive_map_ ||
            !RigidOpaque(draw, surface)) {
            continue;
        }
        const auto& color    = surface->emissive_;
        const auto  radiance = glm::max(
            glm::vec3{color.r_, color.g_, color.b_} * surface->emissive_intensity_, glm::vec3{0});
        const auto intensity = std::max({radiance.r, radiance.g, radiance.b});
        const auto count     = TriangleCount(draw);
        if (!(intensity > 0) || !std::isfinite(intensity) || count == 0 ||
            count > maxEmitters - emission.size() / 4) {
            continue;
        }
        const bool mirrored = glm::determinant(glm::mat3{draw.model_}) < 0;
        const auto first    = emission.size();
        for (std::size_t triangle = 0; triangle < count; ++triangle) {
            auto points = WorldTriangle(draw, triangle);
            // Match the front-face winding used by the color pass under negative scale.
            if (mirrored) {
                std::swap(points[1], points[2]);
            }
            const auto normal    = glm::cross(points[1] - points[0], points[2] - points[0]);
            const auto magnitude = glm::dot(normal, normal);
            if (!(magnitude > 0) || !std::isfinite(magnitude)) {
                continue;
            }
            emission.emplace_back(points[0], surface->double_sided_ ? 1.0f : 0.0f);
            emission.emplace_back(points[1], 0);
            emission.emplace_back(points[2], 0);
            emission.emplace_back(radiance, 0);
        }
        emitter_draws_[index] = emission.size() != first;
    }
    if (emission.empty()) {
        return;
    }

    std::vector<OccluderBounds> bounds;
    std::vector<glm::vec4>      triangles;
    // Group rigid blocker triangles by mesh bounds so the GPU skips entire groups when a ray misses
    // their volume.
    for (const auto& draw : opaque) {
        const auto count = TriangleCount(draw);
        if (!RigidOpaque(draw, draw.Material().Surface()) || count == 0 ||
            count > maxOccluderTriangles - triangles.size() / 3 ||
            bounds.size() == maxOccluderMeshes) {
            continue;
        }
        auto       minimum = glm::vec3{std::numeric_limits<float>::infinity()};
        auto       maximum = -minimum;
        const auto first   = triangles.size() / 3;
        for (std::size_t triangle = 0; triangle < count; ++triangle) {
            for (const auto& point : WorldTriangle(draw, triangle)) {
                minimum = glm::min(minimum, point);
                maximum = glm::max(maximum, point);
                triangles.emplace_back(point, 0);
            }
        }
        bounds.push_back(
            {glm::vec4(minimum, static_cast<float>(first)),
             glm::vec4(maximum, static_cast<float>(count))});
    }
    // Small scenes avoid the cost of building and visiting branch nodes. The same shader
    // consumes their flat leaves and the hierarchy used for larger visibility lists.
    std::vector<glm::vec4> nodes;
    if (bounds.size() > 8) {
        nodes.reserve(4 * bounds.size() - 2);
        PackVisibilityTree(bounds, nodes);
    } else {
        nodes.reserve(2 * bounds.size());
        for (const auto& leaf : bounds) {
            nodes.insert(nodes.end(), leaf.begin(), leaf.end());
        }
    }
    // Triangle spans are relative to the triangle block, independent of the order of leaves.
    packed_.reserve(1 + emission.size() + nodes.size() + triangles.size());
    packed_.emplace_back(
        static_cast<float>(emission.size() / 4), static_cast<float>(nodes.size() / 2), 0, 0);
    packed_.insert(packed_.end(), emission.begin(), emission.end());
    packed_.insert(packed_.end(), nodes.begin(), nodes.end());
    packed_.insert(packed_.end(), triangles.begin(), triangles.end());
}

}  // namespace XOS::Nerion::Detail
