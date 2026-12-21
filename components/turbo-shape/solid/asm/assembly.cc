/**
 * @file assembly.cc
 * @brief Expands shared definitions with bounded recursive traversal and cycle detection.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "assembly.h"

#include "solid/topo/body.h"
#include "solid/topo/moments.h"

#include <algorithm>
#include <cmath>
#include <glm/matrix.hpp>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Bounds graph expansion independently of serialized input size.
 */
constexpr std::size_t kMaxVisits = 100000;
constexpr unsigned    kMaxDepth  = 32;

/**
 * @brief Checks all homogeneous coordinates and the invertibility of the linear part.
 * @param matrix Child-to-parent or accumulated placement.
 * @return True for a finite affine transform with a representable nonzero determinant.
 */
bool Regular(const glm::dmat4& matrix) noexcept {
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 3; ++j) {
            if (!std::isfinite(matrix[i][j])) {
                return false;
            }
        }
        if (matrix[i].w != double(i == 3)) {
            return false;
        }
    }
    const auto det = glm::determinant(glm::dmat3(matrix));
    return std::isfinite(det) && det != 0.;
}

/**
 * @brief Walks every definition without a parent, expanding shared descendants once per use.
 * @param parts Definitions in source order.
 * @param bodyCount Number of local solid definitions.
 * @param visit Synchronous visitor returning false to stop traversal.
 * @return True when all parts were reached and every placed solid was consumed.
 */
bool Traverse(std::span<const Part> parts, std::size_t bodyCount, const auto& visit) {
    if (bodyCount == 0 || bodyCount > kMaxVisits || parts.size() > kMaxVisits) {
        return false;
    }
    std::size_t placed = 0;
    if (parts.empty()) {
        for (std::size_t i = 0; i < bodyCount; ++i) {
            if (!visit(i, glm::dmat4(1.))) {
                return false;
            }
        }
        return true;
    }

    /*
     * A reference marks a non-root, even in a disconnected cycle. All definitions
     * must be reached. A completed subassembly may be visited through a second path.
     */
    std::vector<bool> child(parts.size()), active(parts.size()), reached(parts.size());
    std::vector<bool> used(bodyCount);
    std::size_t       links = 0;
    for (const auto& part : parts) {
        for (const auto& use : part.children_) {
            if (++links > kMaxVisits || use.part_ >= parts.size() || !Regular(use.transform_)) {
                return false;
            }
            child[use.part_] = true;
        }
    }
    std::size_t visits = 0;
    const auto  walk =
        [&](auto&& self, std::size_t id, const glm::dmat4& world, unsigned depth) -> bool {
        if (depth > kMaxDepth || active[id] || ++visits > kMaxVisits || !Regular(world)) {
            return false;
        }
        active[id] = reached[id] = true;
        const auto& part         = parts[id];
        for (const auto body : part.bodies_) {
            if (body >= bodyCount || ++placed > kMaxVisits || !visit(body, world)) {
                return false;
            }
            used[body] = true;
        }
        for (const auto& use : part.children_) {
            if (!self(self, use.part_, world * use.transform_, depth + 1)) {
                return false;
            }
        }
        active[id] = false;
        return true;
    };
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (!child[i] && !walk(walk, i, glm::dmat4(1.), 0)) {
            return false;
        }
    }
    if (std::ranges::find(reached, false) != reached.end() ||
        std::ranges::find(used, false) != used.end()) {
        return false;
    }
    return true;
}
}

/**
 * @brief Checks a placement graph without allocating an expanded array.
 * @param bodyCount Number of local solid definitions.
 * @return True when all occurrences have valid world transforms and every solid is used.
 */
bool Assembly::IsValid(std::size_t bodyCount) const {
    return Traverse(parts_, bodyCount, [](std::size_t, const glm::dmat4&) { return true; });
}

/**
 * @brief Expands shared descendants into separate placements.
 * @param bodyCount Number of local solid definitions.
 * @return Complete placements in depth-first order or no result on any error.
 */
std::vector<PlacedBody> Assembly::Instances(std::size_t bodyCount) const {
    std::vector<PlacedBody> placed;
    placed.reserve(std::min(bodyCount, kMaxVisits));
    if (!Traverse(parts_, bodyCount, [&](std::size_t body, const glm::dmat4& world) {
            placed.push_back({body, world});
            return true;
        })) {
        return {};
    }
    return placed;
}

/**
 * @brief Combines affine images of local mass integrals with the parallel-axis theorem.
 * @param bodies Immutable solid definitions in millimeters.
 * @param densities Optional g/cm³ per solid. An empty span means unit density.
 * @return World measurements about the combined centroid, empty on invalid data.
 */
std::optional<AssemblyMass> Assembly::Measure(
    std::span<const Body>   bodies,
    std::span<const double> densities) const {
    if (bodies.empty() || bodies.size() > kMaxVisits ||
        (!densities.empty() && densities.size() != bodies.size())) {
        return {};
    }
    std::vector<glm::dmat3> local;
    local.reserve(bodies.size());
    for (const auto& body : bodies) {
        const auto moments = body.CentralMoments();
        if (!moments) {
            return {};
        }
        local.push_back(*moments);
    }
    AssemblyMass result;
    glm::dmat3   combined(0.);
    glm::dvec3   anchor{};
    const auto   add = [&](std::size_t id, const glm::dmat4& world) {
        const auto&      body = bodies[id];
        const glm::dmat3 linear(world);
        const auto       jacobian = std::abs(glm::determinant(linear));
        const auto       volume   = body.Volume() * jacobian;
        const auto       density  = (densities.empty() ? 1. : densities[id]) * 1e-6;
        const auto       mass     = volume * density;
        const auto       total    = result.mass_kg_ + mass;
        if (!(mass > 0. && std::isfinite(total))) {
            return false;
        }

        /*
         * Keep coordinates near the first instance. Merging two mass centers
         * needs one shift by the reduced mass and avoids subtracting large
         * origin moments. Transform the covariance before forming inertia.
         */
        const auto center = glm::dvec3(world * glm::dvec4(body.Centroid(), 1.));
        if (result.mass_kg_ == 0.) {
            anchor = center;
        }
        const auto delta = (center - anchor) - result.center_mm_;
        const auto ratio = mass / total;
        combined += (linear * local[id] * glm::transpose(linear)) * (density * jacobian) +
                    glm::outerProduct(delta, delta) * (result.mass_kg_ * ratio);
        result.center_mm_ += delta * ratio;
        result.volume_mm3_ += volume;
        result.mass_kg_ = total;
        return true;
    };
    if (!Traverse(parts_, bodies.size(), add) || !std::isfinite(result.volume_mm3_)) {
        return {};
    }
    result.center_mm_ += anchor;
    const auto tensor = Detail::InertiaTensor(combined);
    if (!tensor || !std::isfinite(glm::length(result.center_mm_))) {
        return {};
    }
    result.inertia_kg_mm2_ = *tensor;
    return result;
}

}
